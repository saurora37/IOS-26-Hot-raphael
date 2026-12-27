#!/usr/bin/env python3
"""Add the Phase 1 thin FigCapture bridge over raphael_camera_hal.

The legacy worker stays in camera_device.c and remains the default so an
unmarked image cannot regress. Presence of /redwood/fw/raphael-camera-hal
selects the HAL path (sensor/3A/ISP/render in raphael_camera_hal.c; this file
keeps only FigCapture properties, graph pools, handlers and metadata).
"""
import io
import sys

PATH = "src/camera_device.c"
MARKER = "raphael_camera_hal_enabled"


def sub(text, old, new, count=1):
    n = text.count(old)
    if n != count:
        raise SystemExit(f"fix_hal_bridge: anchor count {n} != {count}: {old[:70]!r}")
    return text.replace(old, new, count)


def main():
    with io.open(PATH, "r", encoding="utf-8") as f:
        code = f.read()
    if MARKER in code:
        print("fix_hal_bridge: already applied")
        return

    code = sub(code,
        '#include "camera_prefetch.h"\n',
        '#include "camera_prefetch.h"\n#include "raphael_camera_hal.h"\n')

    code = sub(code,
        '\tint             torch;\n',
        '\tint             torch;\n'
        '\tstruct rch_hal  *hal;           /* Phase 1 camera HAL (opt-in via marker) */\n'
        '\tstruct rch_stream *hal_stream;\n')

    bridge = r'''
/* ---- Phase 1: thin FigCapture bridge over raphael_camera_hal ------------------------------------ */

static bool
raphael_camera_hal_enabled(void)
{
	return access("/redwood/fw/raphael-camera-hal", F_OK) == 0;
}

static void
hal_control_i(struct stream *s, uint32_t id, int64_t v)
{
	struct rch_control c;
	int32_t rc;

	if (s->hal_stream == NULL) {
		return;
	}
	memset(&c, 0, sizeof(c));
	c.struct_size = sizeof(c);
	c.id = id;
	c.v.i64 = v;
	rc = rch_stream_set_control(s->hal_stream, &c);
	if (rc != RCH_OK) {
		say("HAL: control %u failed: %d (%s)", id, rc, rch_status_string(rc));
	}
}

static void
hal_control_f(struct stream *s, uint32_t id, double v)
{
	struct rch_control c;
	int32_t rc;

	if (s->hal_stream == NULL) {
		return;
	}
	memset(&c, 0, sizeof(c));
	c.struct_size = sizeof(c);
	c.id = id;
	c.v.f64 = v;
	rc = rch_stream_set_control(s->hal_stream, &c);
	if (rc != RCH_OK) {
		say("HAL: control %u failed: %d (%s)", id, rc, rch_status_string(rc));
	}
}

static void
hal_control_rect(struct stream *s, uint32_t id, float x, float y, float w, float h)
{
	struct rch_control c;
	int32_t rc;

	if (s->hal_stream == NULL) {
		return;
	}
	memset(&c, 0, sizeof(c));
	c.struct_size = sizeof(c);
	c.id = id;
	c.v.rect.x = x;
	c.v.rect.y = y;
	c.v.rect.w = w;
	c.v.rect.h = h;
	rc = rch_stream_set_control(s->hal_stream, &c);
	if (rc != RCH_OK) {
		say("HAL: control %u failed: %d (%s)", id, rc, rch_status_string(rc));
	}
}

/* Neutral HAL metadata -> the FigCapture stream metadata dictionary H10ISP gives. */
static CFDictionaryRef
frame_metadata_rch(const struct rch_frame *rf, CFStringRef port)
{
	CFMutableDictionaryRef m;
	double exposure = rf->exposure_ns / 1e9;
	double analog = rf->gain_unity ? ((double)rf->analog_gain_q16 / 65536.0) / rf->gain_unity : 1;
	double digital = (double)rf->digital_gain_q16 / 65536.0;
	double total = analog * digital;
	double fps = rf->frame_lines && rf->line_ns ? 1e9 / ((double)rf->frame_lines * rf->line_ns) : 30;
	double lux = rf->scene_lux;

	if (md_attachment == NULL) {
		return NULL;
	}
	m = (CFMutableDictionaryRef)new_dict();
	md_put(m, MD_PORT, CFRetain(port));
	md_put(m, MD_PTS, CMTimeCopyAsDictionary(CMClockMakeHostTimeFromSystemUnits(rf->timestamp_host), NULL));
	md_put(m, MD_EXPOSURE, number_f(exposure));
	md_put(m, MD_AGC, number_i((int64_t)(analog * 256 + 0.5)));
	md_put(m, MD_ISP_DGAIN, number_i((int64_t)(digital * 256 + 0.5)));
	md_put(m, MD_SENSOR_DGAIN, number_i(256));
	md_put(m, MD_ISO_BASE, number_f(32));
	md_put(m, MD_FRAME_RATE, number_f(fps));
	md_put(m, MD_LUX, number_i((int64_t)(lux + 0.5)));
	md_put(m, MD_SNR, number_f(40 - 10 * log10(total < 1 ? 1 : total)));
	md_put(m, MD_AF_STATUS, number_i(0));
	md_put(m, MD_FOCUSING, number_i(0));
	md_put(m, MD_AE_STABLE, CFRetain(kCFBooleanTrue));
	md_put(m, MD_AE_LOCKED, CFRetain(kCFBooleanFalse));
	md_put(m, MD_AWB_STABLE, CFRetain(kCFBooleanTrue));
	md_put(m, MD_AWB_LOCKED, CFRetain(kCFBooleanFalse));
	md_put(m, MD_AF_LOCKED, CFRetain(kCFBooleanFalse));
	md_put(m, MD_ZOOM, number_f(rf->zoom));
	return m;
}

/*
 * Pull graph-owned buffers for the HAL worker. Same selection rules as the
 * legacy worker loop: preview scalers, StillImage only while asked, and
 * PrimaryScaler skipped while SecondaryScaler preview is active.
 */
static int32_t
hal_acquire_buffers(void *ctx, struct rch_stream *hs, uint32_t request_id, rch_pixel_buffer_t *buffers)
{
	struct stream *s = ctx;
	(void)hs;
	(void)request_id;

	for (int i = 0; i < RCH_MAX_OUTPUTS; i++) {
		buffers[i] = NULL;
	}
	pthread_mutex_lock(&s->lock);
	s->frames++;
	if (s->frames <= 3) {
		say("frame %llu output gate: graph=%u (hal)", (unsigned long long)s->frames, s->graph_running);
		for (int i = 0; i < OUTPUTS; i++) {
			output_state("frame output", &s->out[i]);
		}
	}
	if (!s->graph_running) {
		pthread_mutex_unlock(&s->lock);
		return RCH_OK;
	}
	bool preview_secondary = s->out[1].handler != NULL && s->out[1].config != NULL && s->out[1].enabled;

	for (int i = 0; i < OUTPUTS; i++) {
		struct output *out = &s->out[i];
		bool still = strcmp(out->name, "StillImage") == 0;

		if (out->handler == NULL || out->config == NULL || !(out->enabled || i == 0)) {
			continue;
		}
		if (still && s->stills_wanted == 0) {
			continue;
		}
		if (i == 0 && preview_secondary) {
			static bool said_skip_primary;

			if (!said_skip_primary) {
				said_skip_primary = true;
				say("Raphael fps: skipping PrimaryScaler while SecondaryScaler preview is active");
			}
			continue;
		}
		CVPixelBufferRef pb = output_buffer(out);

		if (pb != NULL) {
			buffers[i] = (rch_pixel_buffer_t)pb;
		} else if (still) {
			static unsigned still_wait;

			if (still_wait++ % 30 == 0) {
				say("StillImage: frame held back until the graph pool is usable (%u)", still_wait);
			}
		}
	}
	pthread_mutex_unlock(&s->lock);
	return RCH_OK;
}

/* HAL on_frame: attach FigCapture metadata, call the graph handler, keep preview buffers. */
static void
hal_on_frame(void *ctx, struct rch_stream *hs, const struct rch_frame *rf)
{
	struct stream *s = ctx;
	struct output *out;
	CVPixelBufferRef pb;
	CFDictionaryRef metadata;
	bool still, trace;
	uint32_t pf, width, height;
	CMTime pts;
	uint64_t callback_begin, delivery_begin;

	(void)hs;
	if (rf == NULL || rf->pixel_buffer == NULL || rf->output_index >= OUTPUTS) {
		return;
	}
	out = &s->out[rf->output_index];
	if (strcmp(out->name, "StillImage") == 0) {
		still = true;
	} else if (rf->flags & RCH_FRAME_FLAG_STILL) {
		still = true;
	} else {
		still = false;
	}
	pb = (CVPixelBufferRef)rf->pixel_buffer;
	pf = CVPixelBufferGetPixelFormatType(pb);
	width = (uint32_t)CVPixelBufferGetWidth(pb);
	height = (uint32_t)CVPixelBufferGetHeight(pb);
	metadata = frame_metadata_rch(rf, s->port);
	pts = CMClockMakeHostTimeFromSystemUnits(rf->timestamp_host);
	trace = raphael_rear_only() && (out->delivered < 8 || out->delivered % 30 == 0);
	delivery_begin = mach_absolute_time();

	if (metadata != NULL) {
		pthread_mutex_lock(&s->metadata_lock);
		if (s->metadata != NULL) {
			CFRelease(s->metadata);
		}
		s->metadata = CFRetain(metadata);
		pthread_mutex_unlock(&s->metadata_lock);
	}

	pthread_mutex_lock(&s->lock);
	/* A stop between buffer acquisition and this callback must not reach the torn-down graph. */
	if (!s->graph_running) {
		pthread_mutex_unlock(&s->lock);
		if (metadata != NULL) {
			CFRelease(metadata);
		}
		return;
	}
	CVBufferSetAttachment(pb, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_601_4,
	    kCVAttachmentMode_ShouldPropagate);
	CVBufferSetAttachment(pb, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2,
	    kCVAttachmentMode_ShouldPropagate);
	CVBufferSetAttachment(pb, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2,
	    kCVAttachmentMode_ShouldPropagate);
	{
		CFMutableDictionaryRef m = metadata != NULL ? CFDictionaryCreateMutableCopy(NULL, 0, metadata) : NULL;

		if (m == NULL && still) {
			m = (CFMutableDictionaryRef)new_dict();
		}
		if (m != NULL) {
			if (still) {
				add_still_metadata(s, m, width, height);
			}
			CVBufferSetAttachment(pb, md_attachment, m, kCVAttachmentMode_ShouldPropagate);
			CFRelease(m);
		}
	}
	if (trace) {
		say("Raphael delivery enter: frame=%llu output=%s graph=%u hal=1",
		    (unsigned long long)rf->sequence, out->name, s->graph_running);
	}
	callback_begin = mach_absolute_time();
	if (out->handler != NULL) {
		((pixel_buffer_handler)out->handler)(pb, pts);
	}
	if (raphael_rear_only()) {
		out->rate_last = mach_absolute_time();
		if (out->rate_frames++ == 0) out->rate_first = out->rate_last;
		if (out->rate_frames % 300 == 0) output_rate(out);
	}
	if (trace) {
		say("Raphael delivery exit: frame=%llu output=%s callback=%.2f ms",
		    (unsigned long long)rf->sequence, out->name,
		    camera_interval_ms(callback_begin, mach_absolute_time()));
	}
	if (!still) {
		/* HAL releases its reference when on_frame returns; keep the graph buffer for HELD frames. */
		if (out->held[out->held_next] != NULL) {
			CVPixelBufferRelease(out->held[out->held_next]);
		}
		CVPixelBufferRetain(pb);
		out->held[out->held_next] = pb;
		out->held_next = (out->held_next + 1) % HELD;
	}
	if (out->delivered++ == 0) {
		say("%s: the first picture given (%ux%u %c%c%c%c)", out->name, width, height, pf >> 24, pf >> 16 & 255,
		    pf >> 8 & 255, pf & 255);
	}
	if (still && s->stills_wanted > 0) {
		s->still_index++;
		s->stills_wanted--;
		say("the photograph is given (%llu so far, %u still wanted) hal=1", (unsigned long long)++s->stills_given,
		    s->stills_wanted);
	}
	(void)delivery_begin;
	pthread_mutex_unlock(&s->lock);
	if (metadata != NULL) {
		CFRelease(metadata);
	}
}

'''
    anchor = '/*\n * The scene\'s light as the cameras\' tuning measures it'
    code = sub(code, anchor, bridge + anchor)

    # property hooks need the control helpers declared before stream_set_property
    code = sub(code,
        'static OSStatus\nstream_set_property(CMBaseObjectRef o, CFStringRef key, CFTypeRef value)\n',
        'static void hal_control_i(struct stream *s, uint32_t id, int64_t v);\n'
        'static void hal_control_f(struct stream *s, uint32_t id, double v);\n'
        'static void hal_control_rect(struct stream *s, uint32_t id, float x, float y, float w, float h);\n\n'
        'static OSStatus\nstream_set_property(CMBaseObjectRef o, CFStringRef key, CFTypeRef value)\n')

    # property hooks: zoom
    code = sub(code,
        '\t\ts->zoom = (float)zoom;\n\t\treturn 0;\n',
        '\t\ts->zoom = (float)zoom;\n'
        '\t\thal_control_f(s, RCH_CTRL_ZOOM, zoom);\n'
        '\t\treturn 0;\n')

    # property hooks: AF block (after state updated, before return 0)
    code = sub(code,
        '\t\tif (key_is(key, "AFWindowParams")) {\n'
        '\t\t\taf_window(s, value);\n'
        '\t\t} else if (key_is(key, "LockAFNow")) {\n'
        '\t\t\ts->af_locked = true;\n'
        '\t\t} else if (key_is(key, "AutoFocusNow") || key_is(key, "ContinuousAutoFocusNow") || key_is(key, "FocusNow") ||\n'
        '\t\t    key_is(key, "PeakTrackingFocusNow")) {\n'
        '\t\t\ts->af_locked = false;\n'
        '\t\t\ts->af_now = true;\n'
        '\t\t}\n'
        '\t\treturn 0;\n',
        '\t\tif (key_is(key, "AFWindowParams")) {\n'
        '\t\t\taf_window(s, value);\n'
        '\t\t\thal_control_rect(s, RCH_CTRL_AF_WINDOW, s->af_window[0], s->af_window[1],\n'
        '\t\t\t    s->af_window[2] - s->af_window[0], s->af_window[3] - s->af_window[1]);\n'
        '\t\t} else if (key_is(key, "LockAFNow")) {\n'
        '\t\t\ts->af_locked = true;\n'
        '\t\t\thal_control_i(s, RCH_CTRL_FOCUS_MODE, RCH_FOCUS_LOCKED);\n'
        '\t\t} else if (key_is(key, "AutoFocusNow") || key_is(key, "ContinuousAutoFocusNow") || key_is(key, "FocusNow") ||\n'
        '\t\t    key_is(key, "PeakTrackingFocusNow")) {\n'
        '\t\t\ts->af_locked = false;\n'
        '\t\t\ts->af_now = true;\n'
        '\t\t\thal_control_i(s, RCH_CTRL_FOCUS_MODE, RCH_FOCUS_AUTO);\n'
        '\t\t}\n'
        '\t\treturn 0;\n')

    # stream_begin: insert HAL branch before pthread_create
    hal_begin = r'''	if (raphael_camera_hal_enabled()) {
		if (s->hal_stream != NULL) {
			(void)rch_stream_stop(s->hal_stream);
			rch_stream_destroy(s->hal_stream);
			s->hal_stream = NULL;
		}
		if (s->hal == NULL) {
			int32_t hrc = rch_hal_open("/redwood/fw/camera", &s->hal);

			if (hrc != RCH_OK) {
				say("HAL: rch_hal_open failed: %d (%s)", hrc, rch_status_string(hrc));
				s->running = false;
				return ERR_UNSUPPORTED;
			}
		}
		struct rch_output_cfg outs[OUTPUTS];
		for (int i = 0; i < OUTPUTS; i++) {
			memset(&outs[i], 0, sizeof(outs[i]));
			outs[i].struct_size = sizeof(outs[i]);
			outs[i].usage = i == 2 ? RCH_OUTPUT_STILL : i == 4 ? RCH_OUTPUT_DEPTH :
			    i == 3 ? RCH_OUTPUT_ANALYSIS : RCH_OUTPUT_PREVIEW;
			outs[i].width = s->camera->formats[s->format_index].sensor_w;
			outs[i].height = s->camera->formats[s->format_index].sensor_h;
			outs[i].format = RCH_PIXEL_420F;
			outs[i].buffer_count = 2;
		}
		struct rch_stream_cfg cfg;
		memset(&cfg, 0, sizeof(cfg));
		cfg.struct_size = sizeof(cfg);
		cfg.sensor_id = s->camera->sensor;
		cfg.mode_id = 1;
		cfg.rotation_deg = s->camera->turned ? 180 : 0;
		cfg.mirror = 0;
		cfg.output_count = OUTPUTS;
		cfg.outputs = outs;
		cfg.max_inflight = 1;
		cfg.on_frame = hal_on_frame;
		cfg.callback_ctx = s;
		cfg.acquire_buffers = hal_acquire_buffers;
		int32_t hrc = rch_stream_create(s->hal, &cfg, &s->hal_stream);
		if (hrc != RCH_OK) {
			say("HAL: rch_stream_create failed: %d (%s)", hrc, rch_status_string(hrc));
			rch_hal_close(s->hal);
			s->hal = NULL;
			s->running = false;
			return ERR_UNSUPPORTED;
		}
		hal_control_f(s, RCH_CTRL_ZOOM, s->zoom);
		hal_control_i(s, RCH_CTRL_ORIENTATION, s->camera->turned ? 180 : 0);
		hal_control_rect(s, RCH_CTRL_AF_WINDOW, s->af_window[0], s->af_window[1],
		    s->af_window[2] - s->af_window[0], s->af_window[3] - s->af_window[1]);
		if (s->af_locked) {
			hal_control_i(s, RCH_CTRL_FOCUS_MODE, RCH_FOCUS_LOCKED);
		}
		hrc = rch_stream_start(s->hal_stream);
		if (hrc != RCH_OK) {
			say("HAL: rch_stream_start failed: %d (%s)", hrc, rch_status_string(hrc));
			rch_stream_destroy(s->hal_stream);
			s->hal_stream = NULL;
			rch_hal_close(s->hal);
			s->hal = NULL;
			s->running = false;
			return ERR_UNSUPPORTED;
		}
		say("stream: HAL path active (sensor %u, mode 1)", s->camera->sensor);
		return 0;
	}
'''
    code = sub(code,
        '\tsay("stream: frames begin (format %d)", s->format_index);\n'
        '\tif (pthread_create(&s->worker, NULL, worker, o) != 0) {\n',
        '\tsay("stream: frames begin (format %d)", s->format_index);\n' + hal_begin +
        '\tif (pthread_create(&s->worker, NULL, worker, o) != 0) {\n')

    # stream_stop: stop HAL stream and close HAL
    code = sub(code,
        '\ts->running = false;\n'
        '\tif (s->worker_started) {\n',
        '\ts->running = false;\n'
        '\tif (s->hal_stream != NULL) {\n'
        '\t\t(void)rch_stream_stop(s->hal_stream);\n'
        '\t\trch_stream_destroy(s->hal_stream);\n'
        '\t\ts->hal_stream = NULL;\n'
        '\t}\n'
        '\tif (s->hal != NULL) {\n'
        '\t\trch_hal_close(s->hal);\n'
        '\t\ts->hal = NULL;\n'
        '\t}\n'
        '\tif (s->worker_started) {\n')

    with io.open(PATH, "w", encoding="utf-8") as f:
        f.write(code)
    print("fix_hal_bridge: applied")


if __name__ == "__main__":
    try:
        main()
    except SystemExit as e:
        print(str(e), file=sys.stderr)
        raise