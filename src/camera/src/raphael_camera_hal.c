/*
 * raphael_camera_hal.c - userspace camera HAL for Redmi K20 Pro (raphael).
 *
 * Owns everything between the kernel's generic /dev/hakios-camera frames and
 * rendered CVPixelBufferRef outputs: sensor/mode selection, prefetched RAW10
 * reads, the software ISP (AE/AWB/AF/tuning/rendering) and persistent camera
 * controls. It knows nothing about FigCapture/CMCapture; the bridge in
 * camera_device.c supplies graph-owned pools and turns frames into metadata.
 *
 * Phase 1 note: the sensor table below mirrors config/sensors JSON descriptors
 * (checked by tools/check_sensor_descriptors.py). Kernel-side sensor descriptors stay
 * compiled-in on raphael; loading JSON at runtime is a Phase 2 step.
 */
#include "raphael_camera_hal.h"

#include <CoreVideo/CoreVideo.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach_time.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "camera_isp.h"
#include "camera_prefetch.h"
#include "hakios.camera.h"

/* camera_device.c owns the shared "hakios: camera:" logger. */
void hakios_camera_say(const char *format, ...) __attribute__((format(printf, 1, 2)));
#define hal_say hakios_camera_say

#ifndef PF_420F
#define PF_420F 0x34323066u
#define PF_420V 0x34323076u
#define PF_BGRA 0x42475241u
#define PF_PF20 0x50463230u
#define PF_XF20 0x58463230u
#define PF_X420 0x58343230u
#endif

#define RCH_QUEUE_DEPTH 4
#define RCH_TORCH_DEVICE "/dev/hakios-torch"

struct rch_sensor_def {
	struct rch_sensor_info info;
	struct rch_mode_info mode;
	uint32_t raw_stride;
	bool     turned;
	bool     front;
};

struct rch_hal {
	struct rch_sensor_def sensors[2];
	uint32_t sensor_count;
	char config_dir[256];
};

struct rch_queued_request {
	bool used;
	uint32_t request_id;
	uint32_t flags;
	uint32_t output_count;
	rch_pixel_buffer_t buffers[RCH_MAX_OUTPUTS];
};

struct rch_stream {
	struct rch_hal *hal;
	const struct rch_sensor_def *sensor;
	struct rch_stream_cfg cfg;
	struct rch_output_cfg outputs[RCH_MAX_OUTPUTS];

	pthread_mutex_t lock;
	pthread_t worker;
	bool worker_started;
	volatile bool running;

	/* persistent controls (guarded by lock) */
	float zoom;
	bool  ae_enable, awb_enable;
	bool  af_now, af_locked;
	bool  af_window_set;
	float af_window[4];
	bool  manual_focus_pending;
	uint32_t manual_focus;
	uint32_t rotation_deg;
	bool  mirror;
	float exposure_bias;
	int   torch_fd;

	/* queued requests (guarded by lock) */
	struct rch_queued_request queue[RCH_QUEUE_DEPTH];

	/* latest frame metadata (guarded by lock) */
	struct rch_frame latest;
	bool has_latest;
	uint64_t frames;
};

/* ---- focus state shared across rear stream restarts -------------------------------------------- */

enum { AF_WATCH, AF_STEADY, AF_CLIMB, AF_SWEEP, AF_FINE_SEARCH, AF_SETTLE, AF_HOLD };
#define AF_NEAR         16
#define AF_FAR          768
#define AF_STEP         48
#define AF_FINE         12
/* 0362: stop the low-contrast focus churn the 385 trace showed: eight full sweeps in 32 s, each one
 * run off single-frame sharpness noise (0.001..0.02) in a flat/dim scene. A sweep is only trusted
 * when its peak clears AF_HOLD_CONF and a neighbouring sample backs it up; otherwise the lens parks
 * (AF_HOLD) until the scene really changes or the app asks for focus. A short cooldown after any
 * sweep also lets AE settle instead of reading post-sweep exposure drift as a new decision. */
#define AF_HOLD_CONF    0.08f
#define AF_COOLDOWN_MS  3000
/* 0364: the sensor's AE jumps exactly 2x between 32.8 ms/30 fps and 65.9 ms/15 fps, so a
 * 2.0x level band re-armed immediately after every low-confidence hold (388 log lines
 * 3237/3471/4186/4204/4658/4713: level ratio 2.03-2.33x). Widen to 3x. */
#define AF_REARM_LEVEL  3.0f
#define AF_REARM_SHARP  4.0f

struct rch_af {
	int             state;
	uint32_t        minimum, maximum;
	uint32_t        at, target;
	unsigned        wait;
	int             way;
	bool            turned;
	unsigned        worse;
	uint32_t        start, best, fine_to;
	float           best_sharpness;
	float           sharpness, level;
	float           last_sharpness, last_level;
	unsigned        unlike, steady, steps;
	bool            now;
	bool            sweep;
	float           sum_sharpness, sum_level;
	unsigned        measured;
	uint64_t        unlike_since, steady_since;
	uint64_t        last_sweep;
	uint16_t        probe_at[24];
	float           probe_value[24];
	unsigned        probes;
	bool            warm_check;
	bool            bounded_driver_ramp;
};

static uint32_t rch_saved_focus;
static float rch_saved_sharpness, rch_saved_level;

static bool
rch_marker_exists(const char *path)
{
	return access(path, F_OK) == 0;
}

static bool
rch_raphael_rear_only(void)
{
	return rch_marker_exists("/redwood/fw/raphael-camera-rear-only");
}

static bool
rch_raphael_front_enabled(void)
{
	return rch_marker_exists("/redwood/fw/raphael-camera-front-ready");
}

static double
rch_interval_ms(uint64_t begin, uint64_t end)
{
	static mach_timebase_info_data_t tb;

	if (tb.denom == 0) {
		mach_timebase_info(&tb);
	}
	return (double)(end - begin) * tb.numer / tb.denom / 1e6;
}

static uint64_t
rch_mach_to_ns(uint64_t host)
{
	static mach_timebase_info_data_t tb;

	if (tb.denom == 0) {
		mach_timebase_info(&tb);
	}
	return host * tb.numer / tb.denom;
}

/* ---- AF helpers (ported from camera_device.c so the HAL is self-contained) --------------------- */

static void
rch_af_go(int device, struct rch_af *af, uint32_t target)
{
	struct hakios_camera_command c = { .command = HAKIOS_CAMERA_FOCUS };

	af->target = target < af->minimum ? af->minimum : target > af->maximum ? af->maximum : target;
	c.a = af->bounded_driver_ramp ? af->target :
	    af->at < af->target ? (af->target - af->at > AF_STEP ? af->at + AF_STEP : af->target) :
	    (af->at - af->target > AF_STEP ? af->at - AF_STEP : af->target);
	if (write(device, &c, sizeof(c)) != (ssize_t)sizeof(c)) {
		return;
	}
	af->at = c.a;
	af->wait = af->at == af->target ? 1 : 0;
	af->steps++;
	af->sum_sharpness = af->sum_level = 0;
	af->measured = 0;
}

static void
rch_af_probe(struct rch_af *af, uint32_t at, float sharpness)
{
	if (af->probes < sizeof(af->probe_at) / sizeof(af->probe_at[0])) {
		af->probe_at[af->probes] = (uint16_t)at;
		af->probe_value[af->probes] = sharpness;
		af->probes++;
	}
}

static void
rch_af_sweep_start(int device, struct rch_af *af, uint64_t time)
{
	/* 0362: full-range sweep from the nearer end; every measured sample is kept (rch_af_probe) so
	 * AF_SETTLE can tell a real peak from a lone noise spike. */
	af->state = AF_SWEEP;
	af->best_sharpness = -1;
	af->worse = 0;
	af->steps = 0;
	af->probes = 0;
	af->last_sweep = time;
	af->way = af->at - af->minimum < af->maximum - af->at ? 1 : -1;
	rch_af_go(device, af, af->way > 0 ? af->minimum : af->maximum);
}

static void
rch_af_frame(int device, struct rch_af *af, const struct hakios_camera_frame *f, const uint8_t *raw,
    const float window[4], bool locked)
{
	float level, sharpness;
	unsigned needed = f->gain >= 16 * f->gain_unity ? 2 : 1;
	bool position_feedback = f->sensor == 1 && f->reserved[0] == HAKIOS_CAMERA_FOCUS_RANGE_MAGIC &&
	    f->reserved[1] == 180 && f->reserved[2] == 579;

	af->bounded_driver_ramp = position_feedback;
	if (f->focus == HAKIOS_CAMERA_NO_FOCUS) {
		return;
	}
	if (position_feedback) {
		static bool said364;

		if (!said364) {
			said364 = true;
			hal_say("fix_364: AF_HOLD re-arm level band 0.33..3x");
		}
	}
	af->minimum = AF_NEAR;
	af->maximum = AF_FAR;
	if (f->reserved[0] == HAKIOS_CAMERA_FOCUS_RANGE_MAGIC && f->reserved[1] < f->reserved[2] &&
	    f->reserved[2] <= 1023) {
		af->minimum = f->reserved[1];
		af->maximum = f->reserved[2];
	}
	if (af->at == 0 && af->target == 0) {
		af->at = af->target = f->focus;
	}
	if (position_feedback) {
		if (f->focus != af->at) {
			return;
		}
		af->wait = 0;
	}
	if (af->wait > 0) {
		af->wait--;
		return;
	}
	if (af->at != af->target) {
		rch_af_go(device, af, af->target);
		return;
	}
	sharpness = isp_sharpness(f, raw, window[0], window[1], window[2], window[3], &level);
	af->sum_sharpness += sharpness;
	af->sum_level += level;
	if (++af->measured < needed) {
		return;
	}
	sharpness = af->sum_sharpness / af->measured;
	level = af->sum_level / af->measured;
	af->sum_sharpness = af->sum_level = 0;
	af->measured = 0;
	if (position_feedback && af->warm_check) {
		af->warm_check = false;
		if (af->sharpness > 0 && sharpness >= af->sharpness * 0.85f && sharpness <= af->sharpness * 1.5f &&
		    level > af->level * 0.5f && level < af->level * 2.0f) {
			af->state = AF_WATCH;
			af->now = af->sweep = false;
			af->sharpness = sharpness;
			af->level = level;
			hal_say("Raphael focus warm position validated: DAC=%u sharpness=%.4f", af->at, sharpness);
			return;
		}
		hal_say("Raphael focus warm position needs fresh local search: DAC=%u sharpness=%.4f", af->at, sharpness);
	}
	switch (af->state) {
	case AF_WATCH:
		if (locked || (af->sharpness > 0 && sharpness > af->sharpness * 0.6f && level > af->level * 0.5f &&
		    level < af->level * 2.0f)) {
			af->unlike = 0;
			af->unlike_since = 0;
			return;
		}
		if (position_feedback && af->last_sweep && rch_interval_ms(af->last_sweep, f->time) < AF_COOLDOWN_MS) {
			/* 0362: AE/AGC settling right after a sweep moves sharpness and level around; follow
			 * the new baseline for a moment instead of reading it as a reason for another sweep. */
			af->sharpness = sharpness;
			af->level = level;
			af->unlike = 0;
			af->unlike_since = 0;
			return;
		}
		if (af->sharpness > 0) {
			if (!af->unlike_since) {
				af->unlike_since = f->time;
			}
			if (position_feedback ? rch_interval_ms(af->unlike_since, f->time) < 250 : ++af->unlike < 30) {
				return;
			}
		}
		af->state = AF_STEADY;
		af->steady = 0;
		af->steady_since = 0;
		af->last_sharpness = sharpness;
		af->last_level = level;
		return;
	case AF_STEADY:
		if (locked) {
			/* 0361: a manual/locked focus holds where it is and never starts a search. */
			af->state = AF_WATCH;
			af->sharpness = sharpness;
			af->level = level;
			af->unlike = 0;
			af->unlike_since = af->steady_since = 0;
			return;
		}
		if (fabsf(sharpness - af->last_sharpness) < 0.15f * af->last_sharpness &&
		    fabsf(level - af->last_level) < 0.1f * af->last_level) {
			af->steady++;
			if (!af->steady_since) {
				af->steady_since = f->time;
			}
		} else {
			af->steady = 0;
			af->steady_since = 0;
		}
		af->last_sharpness = sharpness;
		af->last_level = level;
		if ((position_feedback ? !af->steady_since || rch_interval_ms(af->steady_since, f->time) < 150 :
		    af->steady < 10) && !af->now) {
			return;
		}
		af->now = false;
		af->sweep = false;
		/*
		 * 0361: every refocus is a full sweep of the range, like the 382 trace's
		 * AutoFocusNow sweep. The dark-scene curve is unimodal and its peak is
		 * far above the noise floor, while the local climb -- started from a
		 * noisy single-frame dip -- walked onto noise (504, 0.186; 408, 0.103)
		 * and parked the lens there. A full scan is ~9 samples at AF_STEP; the
		 * fine search then refines around the best one.
		 */
		rch_af_sweep_start(device, af, f->time);
		return;
	case AF_CLIMB: {
		int next = (int)af->at + af->way * AF_STEP;
		bool end = next < (int)af->minimum || next > (int)af->maximum;

		if (sharpness > af->best_sharpness * 1.02f) {
			af->best = af->at;
			af->best_sharpness = sharpness;
			af->worse = 0;
		} else {
			af->worse++;
		}
		if (af->worse < 2 && !end) {
			rch_af_go(device, af, (uint32_t)next);
			return;
		}
		next = (int)af->best - af->way * AF_STEP;
		if (!af->turned && af->best == af->start && next >= (int)af->minimum && next <= (int)af->maximum) {
			af->turned = true;
			af->way = -af->way;
			af->worse = 0;
			rch_af_go(device, af, (uint32_t)next);
			return;
		}
		af->state = AF_FINE_SEARCH;
		af->fine_to = af->best + 2 * AF_FINE > af->maximum ? af->maximum : af->best + 2 * AF_FINE;
		rch_af_go(device, af, af->best > 2 * AF_FINE + af->minimum ? af->best - 2 * AF_FINE : af->minimum);
		return;
	}
	case AF_SWEEP:
		hal_say("focus: sweep: %u %.4f", af->at, sharpness);
		rch_af_probe(af, af->at, sharpness);
		if (sharpness > af->best_sharpness) {
			af->best = af->at;
			af->best_sharpness = sharpness;
		}
		/* 0361: no early stop -- finish the range so one noise spike cannot end it. */
		if ((int)af->at + af->way * AF_STEP >= (int)af->minimum &&
		    (int)af->at + af->way * AF_STEP <= (int)af->maximum) {
			rch_af_go(device, af, (uint32_t)((int)af->at + af->way * AF_STEP));
			return;
		}
		af->state = AF_FINE_SEARCH;
		af->fine_to = af->best + 2 * AF_FINE > af->maximum ? af->maximum : af->best + 2 * AF_FINE;
		rch_af_go(device, af, af->best > 2 * AF_FINE + af->minimum ? af->best - 2 * AF_FINE : af->minimum);
		return;
	case AF_FINE_SEARCH:
		rch_af_probe(af, af->at, sharpness);
		if (sharpness > af->best_sharpness) {
			af->best = af->at;
			af->best_sharpness = sharpness;
		}
		if (af->at + AF_FINE <= af->fine_to) {
			rch_af_go(device, af, af->at + AF_FINE);
			return;
		}
		af->state = AF_SETTLE;
		rch_af_go(device, af, af->best);
		return;
	case AF_SETTLE: {
		unsigned support = 0, i;

		for (i = 0; i < af->probes; i++) {
			int d = (int)af->probe_at[i] - (int)af->best;

			if (d != 0 && d >= -2 * AF_STEP && d <= 2 * AF_STEP &&
			    af->probe_value[i] >= af->best_sharpness * 0.5f) {
				support++;
			}
		}
		if (af->best_sharpness < AF_HOLD_CONF || support == 0) {
			/* 0362: dim or textureless: this peak is noise (or a lone spike); park the lens and
			 * do not keep the last confident focus overwritten by a noise position. */
			af->state = AF_HOLD;
			af->sharpness = sharpness;
			af->level = level;
			af->unlike = 0;
			af->unlike_since = af->steady_since = 0;
			hal_say("fix_362: focus: low confidence peak %.4f at %u (%u support) -- holding at %u, no auto hunt",
			    af->best_sharpness, af->best, support, af->at);
			return;
		}
		af->state = AF_WATCH;
		af->sharpness = sharpness;
		af->level = level;
		af->unlike = 0;
		af->unlike_since = af->steady_since = 0;
		if (position_feedback) {
			rch_saved_focus = af->at;
			rch_saved_sharpness = sharpness;
			rch_saved_level = level;
		}
		hal_say("focus: the lens at %u after %u moves (sharpness %.3f)", af->at, af->steps, sharpness);
		return;
	}
	case AF_HOLD: {
		/* 0362: parked after a low-confidence sweep. Only real scene change wakes it:
		 * AutoFocusNow/zoom (af->now), a big brightness move, or sharpness arriving above
		 * both the confidence floor and 4x the parked floor -- and holding for 300 ms, so a
		 * single noise spike (385: one 0.095 sample in a flat field) cannot restart the hunt. */
		bool light_changed = af->level > 0 ? level > af->level * AF_REARM_LEVEL || level < af->level / AF_REARM_LEVEL
		    : level > 1.0f;
		bool sharp_enough = sharpness >= AF_HOLD_CONF && sharpness >= af->sharpness * AF_REARM_SHARP;

		if (locked) {
			return;
		}
		if (!af->now && !light_changed) {
			if (!sharp_enough) {
				af->unlike_since = 0;
				return;
			}
			if (!af->unlike_since) {
				af->unlike_since = f->time;
				return;
			}
			if (rch_interval_ms(af->unlike_since, f->time) < 300) {
				return;
			}
		}
		af->unlike_since = 0;
		hal_say("fix_362: focus: re-arm at %u (sharpness %.4f level %.1f, parked %.4f/%.1f)%s", af->at, sharpness,
		    level, af->sharpness, af->level, af->now ? " [requested]" : "");
		af->now = false;
		af->sweep = false;
		rch_af_sweep_start(device, af, f->time);
		return;
	}
	default:
		return;
	}
}

/* ---- colour helpers ----------------------------------------------------------------------------- */

static float
rch_lux_index(const struct isp *isp, const struct hakios_camera_frame *f)
{
	double exposure = f->exposure_lines * (double)f->line_ns / 1e9 * f->gain / f->gain_unity * isp->digital;

	return (float)(197 + 46 * log2(exposure > 1e-6 ? exposure / 0.0333 : 1e-6 / 0.0333));
}

static float
rch_colour_temperature(const struct isp *isp)
{
	static const float ratio[3] = { 0.8f, 1.3f, 2.0f }, kelvin[3] = { 6500, 4000, 2850 };
	float r = isp->wb[0] > 0 ? isp->wb[2] / isp->wb[0] : 1, cct = isp_cct(isp);

	if (cct > 0) {
		return cct;
	}
	if (r <= ratio[0]) {
		return kelvin[0];
	}
	for (int i = 1; i < 3; i++) {
		if (r <= ratio[i]) {
			float t = logf(r / ratio[i - 1]) / logf(ratio[i] / ratio[i - 1]);

			return kelvin[i - 1] + t * (kelvin[i] - kelvin[i - 1]);
		}
	}
	return kelvin[2];
}

static void
rch_load_tuning(struct isp *isp, const struct rch_sensor_def *sensor)
{
	char path[128];

	snprintf(path, sizeof(path), "/redwood/fw/camera-%s.isp",
	    sensor->front ? "s5k3t2" : "imx586");
	if (isp_load_tuning(isp, path)) {
		hal_say("the %s's colour tuning from %s: %u colour matrices' lights, %u lens shadings'",
		    sensor->info.name, path, isp->tuning->ccm.lights, isp->tuning->lsc.lights);
	} else {
		hal_say("no colour tuning for the %s (%s): no colour matrix, no lens shading", sensor->info.name, path);
		isp_set_ccm(isp, (const float[9]){ 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		isp->lsc.on = false;
	}
}

/* ---- rendering ---------------------------------------------------------------------------------- */

struct rch_render_job {
	const struct isp *isp;
	const struct hakios_camera_frame *f;
	const uint8_t *raw;
	CVPixelBufferRef pb;
	uint32_t format, width, height, pieces;
	bool still;
	uint8_t *y8, *uv8;
	size_t row8;
};

static void
rch_pack_x420_row(const uint8_t *in, uint8_t *out, size_t samples)
{
	uint16_t *w = (uint16_t *)out;

	for (size_t i = 0; i < samples; i++) {
		w[i] = (uint16_t)(((uint32_t)in[i] << 2 | in[i] >> 6) << 6);
	}
}

static void
rch_pack_pf20_row(const uint8_t *in, uint8_t *out, size_t samples)
{
	uint32_t *w = (uint32_t *)out;
	size_t i = 0;

	for (; i + 3 <= samples; i += 3) {
		uint32_t a = (uint32_t)in[i] << 2 | in[i] >> 6, b = (uint32_t)in[i + 1] << 2 | in[i + 1] >> 6,
		    c = (uint32_t)in[i + 2] << 2 | in[i + 2] >> 6;
		*w++ = a | b << 10 | c << 20;
	}
	if (i < samples) {
		uint32_t word = 0;
		for (int k = 0; i < samples; i++, k++) {
			word |= ((uint32_t)in[i] << 2 | in[i] >> 6) << (10 * k);
		}
		*w = word;
	}
}

static void
rch_render_piece(void *context, size_t i)
{
	struct rch_render_job *j = context;
	uint32_t rows = (j->height + j->pieces - 1) / j->pieces, first = (uint32_t)i * rows, end = first + rows;

	first &= ~1u;
	end = i + 1 == j->pieces ? j->height : end & ~1u;
	if (j->format == PF_BGRA) {
		isp_render_bgra(j->isp, j->f, j->raw, CVPixelBufferGetBaseAddress(j->pb),
		    CVPixelBufferGetBytesPerRow(j->pb), j->width, j->height, first, end);
	} else if (j->format == PF_PF20 || j->format == PF_XF20 || j->format == PF_X420) {
		void (*pack)(const uint8_t *, uint8_t *, size_t) = j->format == PF_PF20 ? rch_pack_pf20_row : rch_pack_x420_row;
		uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(j->pb, 0), *uv = CVPixelBufferGetBaseAddressOfPlane(j->pb, 1);
		size_t yr = CVPixelBufferGetBytesPerRowOfPlane(j->pb, 0), uvr = CVPixelBufferGetBytesPerRowOfPlane(j->pb, 1);

		isp_render_still_nv12(j->isp, j->f, j->raw, j->y8, j->row8, j->uv8, j->row8, j->width, j->height,
		    first, end, j->format == PF_X420);
		for (uint32_t r = first; r < end; r++) {
			pack(j->y8 + (size_t)r * j->row8, y + (size_t)r * yr, j->width);
		}
		for (uint32_t r = first / 2; r < (end + 1) / 2; r++) {
			pack(j->uv8 + (size_t)r * j->row8, uv + (size_t)r * uvr, j->width & ~1u);
		}
	} else if (j->still) {
		isp_render_still_nv12(j->isp, j->f, j->raw, CVPixelBufferGetBaseAddressOfPlane(j->pb, 0),
		    CVPixelBufferGetBytesPerRowOfPlane(j->pb, 0), CVPixelBufferGetBaseAddressOfPlane(j->pb, 1),
		    CVPixelBufferGetBytesPerRowOfPlane(j->pb, 1), j->width, j->height, first, end, j->format == PF_420V);
	} else {
		isp_render_nv12(j->isp, j->f, j->raw, CVPixelBufferGetBaseAddressOfPlane(j->pb, 0),
		    CVPixelBufferGetBytesPerRowOfPlane(j->pb, 0), CVPixelBufferGetBaseAddressOfPlane(j->pb, 1),
		    CVPixelBufferGetBytesPerRowOfPlane(j->pb, 1), j->width, j->height, first, end, j->format == PF_420V);
	}
}

/* Render one frame into a caller-owned CVPixelBufferRef. Returns false if the buffer shape is unusable. */
static bool
rch_render_into(CVPixelBufferRef pb, const struct isp *isp, const struct hakios_camera_frame *f, const uint8_t *raw,
    bool still, const char *out_name)
{
	uint32_t pf = CVPixelBufferGetPixelFormatType(pb);
	uint32_t width = (uint32_t)CVPixelBufferGetWidth(pb);
	uint32_t height = (uint32_t)CVPixelBufferGetHeight(pb);

	if (width == 0 || height == 0 || (pf != PF_420F && pf != PF_420V && pf != PF_BGRA &&
	    !((pf == PF_PF20 || pf == PF_XF20 || pf == PF_X420) && still))) {
		hal_say("%s: %ux%u %c%c%c%c buffers are not for this ISP", out_name, width, height,
		    pf >> 24, pf >> 16 & 255, pf >> 8 & 255, pf & 255);
		return false;
	}
	CVPixelBufferLockBaseAddress(pb, 0);
	struct isp frame_isp = *isp;

	frame_isp.preview = !still;
	struct rch_render_job job = { &frame_isp, f, raw, pb, pf, width, height, 32, still && pf != PF_BGRA, NULL, NULL, 0 };
	uint8_t *picture8 = NULL;

	{
		/* fix_366: 8 coarse chunks let the four little cores set the tail; 32 chunks let the
		 * big cores steal work and cut the preview render (median ~20 ms) comfortably under
		 * the 33 ms sensor frame boundary. */
		static bool said_pieces;

		if (!said_pieces) {
			said_pieces = true;
			hal_say("fix_366: preview render pieces=%u build=-O3", job.pieces);
		}
	}

	if (pf == PF_PF20 || pf == PF_XF20 || pf == PF_X420) {
		job.row8 = ((size_t)width + 63) & ~(size_t)63;
		picture8 = malloc(job.row8 * (height + (height + 1) / 2));
		if (picture8 == NULL) {
			hal_say("%s: no memory for the 8-bit picture (%ux%u)", out_name, width, height);
			CVPixelBufferUnlockBaseAddress(pb, 0);
			return false;
		}
		job.y8 = picture8;
		job.uv8 = picture8 + job.row8 * height;
	}
	uint64_t began = mach_absolute_time();
	bool lsc_cached = isp_preview_lsc_prepare(&frame_isp, f, width, height);
	uint64_t prepared = mach_absolute_time();

	dispatch_apply_f(job.pieces, dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), &job, rch_render_piece);
	free(picture8);
	isp_preview_lsc_release(&frame_isp);
	if (lsc_cached && !still) {
		static unsigned said_lsc;

		if (said_lsc < 4) {
			said_lsc++;
			hal_say("Raphael preview LSC cache: width=%u height=%u prepare=%.2f ms", width, height,
			    rch_interval_ms(began, prepared));
		}
	}
	CVPixelBufferUnlockBaseAddress(pb, 0);
	return true;
}

static uint32_t
rch_pf_to_pixel_format(uint32_t pf, bool still)
{
	if (pf == PF_420V) return RCH_PIXEL_420V;
	if (pf == PF_BGRA) return RCH_PIXEL_BGRA8;
	if (pf == PF_420F || !still) return RCH_PIXEL_420F;
	return RCH_PIXEL_RAW10; /* packed 10-bit still; bridge inspects the actual buffer */
}

/* ---- stream worker ------------------------------------------------------------------------------ */

static ssize_t
rch_read_complete_frame(void *context, void *buffer, size_t bytes)
{
	return read(*(const int *)context, buffer, bytes);
}

static void
rch_report_error(struct rch_stream *s, int32_t status, uint32_t code, const char *message)
{
	if (s->cfg.on_error != NULL) {
		s->cfg.on_error(s->cfg.callback_ctx, s, status, code, message);
	}
}

static bool
rch_take_queued(struct rch_stream *s, rch_pixel_buffer_t *buffers, uint32_t *request_id, uint32_t *flags)
{
	bool found = false;

	pthread_mutex_lock(&s->lock);
	for (int q = 0; q < RCH_QUEUE_DEPTH; q++) {
		struct rch_queued_request *req = &s->queue[q];

		if (!req->used) {
			continue;
		}
		for (uint32_t i = 0; i < s->cfg.output_count && i < RCH_MAX_OUTPUTS; i++) {
			buffers[i] = i < req->output_count ? req->buffers[i] : NULL;
		}
		*request_id = req->request_id;
		*flags = req->flags;
		req->used = false;
		found = true;
		break;
	}
	pthread_mutex_unlock(&s->lock);
	return found;
}

static void
rch_release_buffers(rch_pixel_buffer_t *buffers, uint32_t count)
{
	for (uint32_t i = 0; i < count && i < RCH_MAX_OUTPUTS; i++) {
		if (buffers[i] != NULL) {
			CVPixelBufferRelease((CVPixelBufferRef)buffers[i]);
			buffers[i] = NULL;
		}
	}
}

static void
rch_store_latest(struct rch_stream *s, const struct rch_frame *rf)
{
	pthread_mutex_lock(&s->lock);
	s->latest = *rf;
	s->latest.struct_size = sizeof(s->latest);
	s->latest.pixel_buffer = NULL;
	s->has_latest = true;
	pthread_mutex_unlock(&s->lock);
}

static void *
rch_worker(void *context)
{
	struct rch_stream *s = context;
	const struct rch_sensor_def *sensor = s->sensor;
	struct hakios_camera_frame head;
	struct isp isp;
	struct isp_stats st;
	uint8_t *buffer = NULL;
	size_t bytes = 0;
	uint32_t tuned_for = ~0u;
	bool switched = false;
	bool rear_only = rch_raphael_rear_only();
	bool complete_frame = rear_only && (sensor->info.sensor_id == 1 ||
	    (sensor->info.sensor_id == 2 && rch_raphael_front_enabled()));
	bool front = sensor->front;
	bool rear_warm_pending = complete_frame && !front && rch_saved_focus >= 180 && rch_saved_focus <= 579;
	bool rear_warm_starting = false;
	uint32_t raw_width = sensor->mode.width, raw_height = sensor->mode.height;
	uint32_t raw_stride = sensor->raw_stride;
	float lux = -1, cct = -1;
	struct rch_af af = { 0 };
	int device = open(HAKIOS_CAMERA_DEVICE, O_RDWR), failures = 0;

	pthread_setname_np("hakios-camera-hal");
	if (device < 0) {
		hal_say("no %s (%s): no frames", HAKIOS_CAMERA_DEVICE, strerror(errno));
		rch_report_error(s, RCH_ERR_DEVICE, errno, "cannot open /dev/hakios-camera");
		return NULL;
	}
	if (complete_frame) {
		struct hakios_camera_command select = { .command = HAKIOS_CAMERA_SENSOR, .a = sensor->info.sensor_id, .b = ~0u };

		if (write(device, &select, sizeof(select)) != (ssize_t)sizeof(select)) {
			hal_say("Raphael sensor %u selection failed: %s", sensor->info.sensor_id, strerror(errno));
			rch_report_error(s, RCH_ERR_DEVICE, errno, "sensor selection failed");
			close(device);
			return NULL;
		}
	}
	struct camera_prefetch prefetch;
	bool prefetched = false;

	if (complete_frame) {
		bytes = sizeof(head) + (size_t)raw_stride * raw_height;
		int error = camera_prefetch_start(&prefetch, bytes, rch_read_complete_frame, &device, mach_absolute_time);

		prefetched = error == 0;
		hal_say("Raphael HAL complete-frame prefetch: enabled=%u bytes=%zu error=%d", prefetched, bytes, error);
	}
	isp_init(&isp);
	hal_say("raphael_camera_hal: stream started sensor=%u (%s) mode=%u %ux%u", sensor->info.sensor_id,
	    sensor->info.name, sensor->mode.mode_id, raw_width, raw_height);

	while (s->running && failures < 5) {
		ssize_t n;
		uint64_t loop_begin = mach_absolute_time();
		bool trace;

		pthread_mutex_lock(&s->lock);
		uint64_t frame_no = s->frames;
		pthread_mutex_unlock(&s->lock);
		trace = rear_only && (frame_no < 8 || frame_no % 30 == 0);

		if (!prefetched && buffer == NULL && complete_frame) {
			bytes = sizeof(head) + (size_t)raw_stride * raw_height;
			buffer = malloc(bytes);
			if (buffer == NULL) {
				hal_say("cannot allocate %zu bytes for a complete Raphael frame", bytes);
				break;
			}
			hal_say("reading a complete Raphael frame in one cdev read (%zu bytes)", bytes);
		} else if (!prefetched && buffer == NULL) {
			n = read(device, &head, sizeof(head));
			if (n != (ssize_t)sizeof(head)) {
				failures += n < 0 && errno == EAGAIN ? 0 : 1;
				if (n < 0 && errno == EIO) {
					hal_say("the kernel's camera has had a fault: header read returned %zd errno=%d (%s)",
					    n, errno, strerror(errno));
					rch_report_error(s, RCH_ERR_IO, errno, "camera header read EIO");
					break;
				}
				continue;
			}
			if (head.sensor != sensor->info.sensor_id) {
				if (!switched) {
					struct hakios_camera_command c = { .command = HAKIOS_CAMERA_SENSOR,
					    .a = sensor->info.sensor_id, .b = ~0u };

					switched = true;
					hal_say("the kernel's frames are camera %u's: to %u, the %s", head.sensor,
					    sensor->info.sensor_id, sensor->info.display_name);
					(void)write(device, &c, sizeof(c));
				}
				continue;
			}
			bytes = sizeof(head) + (size_t)head.stride * head.height;
			buffer = malloc(bytes);
			if (buffer == NULL) {
				hal_say("cannot allocate %zu bytes for a camera frame", bytes);
				break;
			}
			hal_say("frames of %ux%u from the kernel (the %s)", head.width, head.height,
			    sensor->info.display_name);
			continue;
		}
		uint64_t read_begin = mach_absolute_time();
		uint64_t capture_begin = read_begin, capture_end = read_begin;

		if (prefetched) {
			const struct camera_prefetch_frame *next = camera_prefetch_take(&prefetch);

			if (next == NULL) {
				break;
			}
			buffer = next->data;
			n = next->length;
			errno = next->error;
			capture_begin = next->began;
			capture_end = next->ended;
		} else {
			n = read(device, buffer, bytes);
		}
		uint64_t read_end = mach_absolute_time();

		if (n != (ssize_t)bytes) {
			if (n < 0 && errno == EIO) {
				hal_say("the kernel's camera has had a fault: frame read returned %zd errno=%d (%s)",
				    n, errno, strerror(errno));
				rch_report_error(s, RCH_ERR_IO, errno, "camera frame read EIO");
				break;
			}
			failures += n < 0 && errno == EAGAIN ? 0 : 1;
			continue;
		}
		failures = 0;
		if (!s->running) {
			break;
		}
		const struct hakios_camera_frame *f = (const void *)buffer;

		if (complete_frame && (f->header_bytes != sizeof(*f) || f->width != raw_width ||
		    f->height != raw_height || f->stride != raw_stride || f->sensor != sensor->info.sensor_id ||
		    memcmp(f->magic, HAKIOS_CAMERA_MAGIC, sizeof(f->magic)) != 0)) {
			hal_say("Raphael HAL frame header rejected: header=%u size=%ux%u stride=%u sensor=%u",
			    f->header_bytes, f->width, f->height, f->stride, f->sensor);
			rch_report_error(s, RCH_ERR_DEVICE, 0, "invalid frame header");
			break;
		}
		const uint8_t *raw = buffer + f->header_bytes;
		struct hakios_camera_command c;

		if (complete_frame && !front) {
			isp.gain_min = 288;
			isp.max_frame_lines = f->frame_lines_max;
		}

		/* snapshot persistent controls once per frame */
		pthread_mutex_lock(&s->lock);
		float zoom = s->zoom;
		bool ae_enable = s->ae_enable;
		bool awb_enable = s->awb_enable;
		bool af_now = s->af_now;
		bool af_locked = s->af_locked;
		float af_window[4] = { s->af_window[0], s->af_window[1], s->af_window[2], s->af_window[3] };
		bool manual_pending = s->manual_focus_pending;
		uint32_t manual_position = s->manual_focus;
		s->af_now = false;
		s->manual_focus_pending = false;
		uint32_t rotation_deg = s->rotation_deg;
		s->frames++;
		uint64_t this_frame = s->frames;
		pthread_mutex_unlock(&s->lock);

		isp_measure(&isp, f, raw, &st);
		if (awb_enable) {
			isp_awb(&isp, &st);
		}
		uint64_t measured = mach_absolute_time();

		if (f->sensor != tuned_for) {
			tuned_for = f->sensor;
			rch_load_tuning(&isp, sensor);
		}
		lux = lux < 0 ? rch_lux_index(&isp, f) : lux * 0.9f + rch_lux_index(&isp, f) * 0.1f;
		cct = cct < 0 ? rch_colour_temperature(&isp) : cct * 0.97f + rch_colour_temperature(&isp) * 0.03f;
		isp_tune(&isp, lux, cct);
		isp.zoom = zoom;
		uint32_t rotation = rotation_deg ? rotation_deg : (sensor->turned ? 180u : 0u);

		isp.turned = (rotation % 360u) == 180u;
		if (ae_enable && isp_ae(&isp, f, &st, &c)) {
			ssize_t accepted = write(device, &c, sizeof(c));

			if (complete_frame && !front && trace) {
				hal_say("Raphael AE: seq=%llu actual=%u/%u/%u request=%u/%u/%u accepted=%u mean=%.2f bright=%.2f",
				    f->sequence, f->exposure_lines, f->gain, f->frame_lines, c.a, c.b, c.c,
				    accepted == (ssize_t)sizeof(c), st.mean[1], st.bright);
			}
		}
		if (rear_warm_pending && f->focus != HAKIOS_CAMERA_NO_FOCUS &&
		    f->reserved[0] == HAKIOS_CAMERA_FOCUS_RANGE_MAGIC && f->reserved[1] == 180 && f->reserved[2] == 579) {
			rear_warm_pending = false;
			rear_warm_starting = true;
			af.minimum = 180;
			af.maximum = 579;
			af.at = af.target = f->focus;
			af.state = AF_STEADY;
			af.now = true;
			af.warm_check = true;
			af.bounded_driver_ramp = true;
			af.sharpness = rch_saved_sharpness;
			af.level = rch_saved_level;
			rch_af_go(device, &af, rch_saved_focus);
			hal_say("Raphael focus warm start: parked=%u last-focused=%u; bounded steps then fresh local search",
			    f->focus, rch_saved_focus);
		}
		if (manual_pending) {
			af.state = AF_STEADY;
			af.now = false;
			af.sweep = false;
			af_locked = true;
			rch_af_go(device, &af, manual_position);
		}
		if (af_now) {
			af.state = AF_STEADY;
			af.now = true;
			af.sweep = !rear_warm_starting && !manual_pending;
		}
		rch_af_frame(device, &af, f, raw, af_window, af_locked);
		if (rear_warm_starting && (af.state == AF_WATCH || af.state == AF_HOLD) && af.sharpness > 0) {
			rear_warm_starting = false;
		}
		uint64_t controlled = mach_absolute_time();

		uint64_t exposure_ns = (uint64_t)f->exposure_lines * f->line_ns;
		double exposure = exposure_ns / 1e9;
		double analog = f->gain_unity ? (double)f->gain / f->gain_unity : 1;
		double total = analog * isp.digital;
		double scene_lux = exposure > 0 && total > 0 ? st.mean[1] / (exposure * total) / 4 : 0;

		struct rch_frame rf;
		memset(&rf, 0, sizeof(rf));
		rf.struct_size = sizeof(rf);
		rf.width = (uint32_t)f->width;
		rf.height = (uint32_t)f->height;
		rf.format = RCH_PIXEL_RAW10;
		rf.sequence = f->sequence;
		rf.timestamp_ns = rch_mach_to_ns(f->time);
		rf.timestamp_host = f->time;
		rf.exposure_ns = exposure_ns;
		rf.exposure_lines = f->exposure_lines;
		rf.frame_lines = f->frame_lines;
		rf.analog_gain_q16 = (uint64_t)f->gain << 16;
		rf.digital_gain_q16 = (uint64_t)(isp.digital * 65536.0 + 0.5);
		rf.lux_index = lux;
		rf.cct = cct;
		rf.focus_position = f->focus;
		rf.zoom = isp.zoom;
		rf.line_ns = f->line_ns;
		rf.gain_unity = f->gain_unity;
		rf.scene_lux = (float)scene_lux;
		rch_store_latest(s, &rf);

		/* Acquire buffers: queued explicit request first, else bridge's graph pools. */
		rch_pixel_buffer_t bufs[RCH_MAX_OUTPUTS];
		for (uint32_t i = 0; i < RCH_MAX_OUTPUTS; i++) {
			bufs[i] = NULL;
		}
		uint32_t request_id = 0, request_flags = 0;
		bool from_queue = rch_take_queued(s, bufs, &request_id, &request_flags);

		if (!from_queue && s->cfg.acquire_buffers != NULL) {
			int32_t rc = s->cfg.acquire_buffers(s->cfg.callback_ctx, s, 0, bufs);

			if (rc != RCH_OK) {
				hal_say("raphael_camera_hal: acquire_buffers failed: %d (%s)", rc, rch_status_string(rc));
			}
		}
		uint64_t acquired = mach_absolute_time();
		bool any = false;
		for (uint32_t i = 0; i < s->cfg.output_count && i < RCH_MAX_OUTPUTS; i++) {
			if (bufs[i] != NULL) {
				any = true;
				break;
			}
		}
		(void)any;
		for (uint32_t i = 0; i < s->cfg.output_count && i < RCH_MAX_OUTPUTS; i++) {
			CVPixelBufferRef pb = (CVPixelBufferRef)bufs[i];
			if (pb == NULL) {
				continue;
			}
			bool still = s->outputs[i].usage == RCH_OUTPUT_STILL || (request_flags & RCH_REQUEST_FLAG_STILL);

			if (!rch_render_into(pb, &isp, f, raw, still, i < 5 ? (const char *[]){ "PrimaryScaler",
			    "SecondaryScaler", "StillImage", "IntermediateTap", "Depth" }[i] : "Output")) {
				CVPixelBufferRelease(pb);
				bufs[i] = NULL;
				continue;
			}
			struct rch_frame out_frame = rf;

			out_frame.request_id = request_id;
			out_frame.output_index = i;
			out_frame.width = (uint32_t)CVPixelBufferGetWidth(pb);
			out_frame.height = (uint32_t)CVPixelBufferGetHeight(pb);
			out_frame.format = rch_pf_to_pixel_format(CVPixelBufferGetPixelFormatType(pb), still);
			out_frame.pixel_buffer = (rch_pixel_buffer_t)pb;
			out_frame.flags = still ? RCH_FRAME_FLAG_STILL : 0;
			if (still) {
				out_frame.flags |= request_flags & RCH_REQUEST_FLAG_STILL;
			}
			if (s->cfg.on_frame != NULL) {
				s->cfg.on_frame(s->cfg.callback_ctx, s, &out_frame);
			}
			CVPixelBufferRelease(pb);
			bufs[i] = NULL;
		}
		rch_release_buffers(bufs, s->cfg.output_count);

		uint64_t outputs_done = mach_absolute_time();
		if (trace) {
			if (prefetched) {
				hal_say("Raphael HAL prefetch timing: sequence=%llu capture=%.2f wait=%.2f queued=%.2f ms",
				    (unsigned long long)f->sequence, rch_interval_ms(capture_begin, capture_end),
				    rch_interval_ms(read_begin, read_end), rch_interval_ms(capture_end, read_end));
			}
			hal_say("Raphael HAL frame timing: sequence=%llu read=%.2f stats=%.2f control=%.2f acquire=%.2f outputs=%.2f total=%.2f ms",
			    (unsigned long long)f->sequence, rch_interval_ms(read_begin, read_end),
			    rch_interval_ms(read_end, measured), rch_interval_ms(measured, controlled),
			    rch_interval_ms(controlled, acquired), rch_interval_ms(acquired, outputs_done),
			    rch_interval_ms(loop_begin, outputs_done));
		}
		if (this_frame == 1 || this_frame % 300 == 0) {
			hal_say("frame %llu: exposure %.1f ms, gain %.1fx, digital %.2fx, green %.0f above black; white balance R %.2f B %.2f, lux index %.0f, about %.0f K",
			    f->sequence, f->exposure_lines * (double)f->line_ns / 1e6, (double)f->gain / f->gain_unity,
			    isp.digital, st.mean[1], isp.wb[0], isp.wb[2], lux, cct);
		}
	}
	if (prefetched) {
		camera_prefetch_finish(&prefetch);
	} else {
		free(buffer);
	}
	close(device);
	pthread_mutex_lock(&s->lock);
	uint64_t frames = s->frames;
	pthread_mutex_unlock(&s->lock);
	hal_say("the frames stopped (%llu)", frames);
	return NULL;
}

/* ---- HAL lifecycle / enumeration --------------------------------------------------------------- */

uint32_t
rch_get_abi_version(void)
{
	return RCH_HAL_ABI_VERSION;
}

const char *
rch_status_string(int32_t status)
{
	switch (status) {
	case RCH_OK: return "ok";
	case RCH_ERR_INVALID_ARGUMENT: return "invalid argument";
	case RCH_ERR_NOT_SUPPORTED: return "not supported";
	case RCH_ERR_NOT_FOUND: return "not found";
	case RCH_ERR_BUSY: return "busy";
	case RCH_ERR_IO: return "io error";
	case RCH_ERR_TIMEOUT: return "timeout";
	case RCH_ERR_NO_MEMORY: return "no memory";
	case RCH_ERR_DEVICE: return "device error";
	case RCH_ERR_STALE: return "stale";
	case RCH_ERR_PERMISSION: return "permission denied";
	case RCH_ERR_ABI: return "abi mismatch";
	default: return "unknown";
	}
}

static void
rch_fill_sensor_def(struct rch_sensor_def *d, uint32_t id, const char *name, const char *display, uint32_t position,
    uint32_t caps, uint32_t orientation, uint32_t width, uint32_t height, uint32_t bayer, const char *mode_name,
    double max_fps, uint32_t raw_stride, bool turned, bool front)
{
	memset(d, 0, sizeof(*d));
	d->info.struct_size = sizeof(d->info);
	d->info.abi_version = RCH_HAL_ABI_VERSION;
	d->info.sensor_id = id;
	d->info.position = position;
	d->info.capabilities = caps;
	d->info.orientation_deg = orientation;
	d->info.mirror = 0;
	d->info.physical_width = width;
	d->info.physical_height = height;
	d->info.bayer = bayer;
	d->info.bit_depth = 10;
	d->info.mode_count = 1;
	snprintf(d->info.name, sizeof(d->info.name), "%s", name);
	snprintf(d->info.display_name, sizeof(d->info.display_name), "%s", display);
	snprintf(d->info.tuning_path, sizeof(d->info.tuning_path), "/redwood/fw/camera-%s.isp", name);

	d->mode.struct_size = sizeof(d->mode);
	d->mode.mode_id = 1;
	snprintf(d->mode.name, sizeof(d->mode.name), "%s", mode_name);
	d->mode.width = width;
	d->mode.height = height;
	d->mode.capture_format = RCH_CAPTURE_RAW10;
	d->mode.bayer = bayer;
	d->mode.bit_depth = 10;
	d->mode.max_fps = max_fps;
	d->mode.line_ns = 0;
	d->mode.frame_lines_min = 0;
	d->mode.frame_lines_max = id == 1 ? 6112 : 0;
	d->mode.exposure_margin = 0;
	d->mode.gain_unity = id == 1 ? 1024 : 0;
	d->mode.gain_max = 0;
	d->mode.exposure_max_lines = 0;
	d->mode.crop_x = 0;
	d->mode.crop_y = 0;
	d->mode.crop_w = width;
	d->mode.crop_h = height;
	d->raw_stride = raw_stride;
	d->turned = turned;
	d->front = front;
}

int32_t
rch_hal_open(const char *config_dir, struct rch_hal **out_hal)
{
	struct rch_hal *hal;

	if (out_hal == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	*out_hal = NULL;
	hal = calloc(1, sizeof(*hal));
	if (hal == NULL) {
		return RCH_ERR_NO_MEMORY;
	}
	if (config_dir != NULL) {
		snprintf(hal->config_dir, sizeof(hal->config_dir), "%s", config_dir);
	}
	rch_fill_sensor_def(&hal->sensors[0], 1, "imx586", "Back Wide 48MP (Sony IMX586)", RCH_POSITION_BACK_WIDE,
	    RCH_SENSOR_CAP_AE | RCH_SENSOR_CAP_AWB | RCH_SENSOR_CAP_AF | RCH_SENSOR_CAP_TORCH |
	    RCH_SENSOR_CAP_FLASH | RCH_SENSOR_CAP_RAW10, 0, 4000, 3000, RCH_BAYER_RGGB,
	    "full-4000x3000-raw10", 30.0, 5008, false, false);
	rch_fill_sensor_def(&hal->sensors[1], 2, "s5k3t2", "Front Popup 20MP (Samsung S5K3T2)", RCH_POSITION_FRONT,
	    RCH_SENSOR_CAP_AE | RCH_SENSOR_CAP_AWB | RCH_SENSOR_CAP_POPUP_MOTOR | RCH_SENSOR_CAP_RAW10,
	    180, 2592, 1940, RCH_BAYER_GRBG, "full-2592x1940-raw10", 30.0, 3248, true, true);
	hal->sensor_count = 2;
	hal_say("raphael_camera_hal: ABI %#x, %u sensor(s) built-in (config_dir=%s)", RCH_HAL_ABI_VERSION,
	    hal->sensor_count, hal->config_dir[0] ? hal->config_dir : "(none)");
	*out_hal = hal;
	return RCH_OK;
}

void
rch_hal_close(struct rch_hal *hal)
{
	free(hal);
}

int32_t
rch_hal_get_sensor_count(struct rch_hal *hal, uint32_t *out_count)
{
	if (hal == NULL || out_count == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	*out_count = hal->sensor_count;
	return RCH_OK;
}

int32_t
rch_hal_get_sensor_info(struct rch_hal *hal, uint32_t sensor_index, struct rch_sensor_info *out_info)
{
	if (hal == NULL || out_info == NULL || sensor_index >= hal->sensor_count) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	*out_info = hal->sensors[sensor_index].info;
	return RCH_OK;
}

int32_t
rch_hal_find_sensor(struct rch_hal *hal, const char *name, uint32_t *out_sensor_id)
{
	if (hal == NULL || name == NULL || out_sensor_id == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	for (uint32_t i = 0; i < hal->sensor_count; i++) {
		if (strcmp(hal->sensors[i].info.name, name) == 0) {
			*out_sensor_id = hal->sensors[i].info.sensor_id;
			return RCH_OK;
		}
	}
	return RCH_ERR_NOT_FOUND;
}

int32_t
rch_hal_get_mode_count(struct rch_hal *hal, uint32_t sensor_id, uint32_t *out_count)
{
	if (hal == NULL || out_count == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	for (uint32_t i = 0; i < hal->sensor_count; i++) {
		if (hal->sensors[i].info.sensor_id == sensor_id) {
			*out_count = 1;
			return RCH_OK;
		}
	}
	return RCH_ERR_NOT_FOUND;
}

int32_t
rch_hal_get_mode_info(struct rch_hal *hal, uint32_t sensor_id, uint32_t mode_index, struct rch_mode_info *out_info)
{
	if (hal == NULL || out_info == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	for (uint32_t i = 0; i < hal->sensor_count; i++) {
		if (hal->sensors[i].info.sensor_id == sensor_id) {
			if (mode_index != 0) {
				return RCH_ERR_NOT_FOUND;
			}
			*out_info = hal->sensors[i].mode;
			return RCH_OK;
		}
	}
	return RCH_ERR_NOT_FOUND;
}

/* ---- persistent controls ----------------------------------------------------------------------- */

static int32_t
rch_apply_control_locked(struct rch_stream *s, const struct rch_control *ctrl)
{
	if (ctrl == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	switch (ctrl->id) {
	case RCH_CTRL_EXPOSURE_LINES:
	case RCH_CTRL_ANALOG_GAIN_Q16:
	case RCH_CTRL_DIGITAL_GAIN_Q16:
	case RCH_CTRL_FRAME_LINES:
		/* Manual exposure is accepted for API compatibility; AE stays in charge in Phase 1. */
		return RCH_OK;
	case RCH_CTRL_AE_ENABLE:
		s->ae_enable = ctrl->v.i64 != 0;
		return RCH_OK;
	case RCH_CTRL_AWB_ENABLE:
		s->awb_enable = ctrl->v.i64 != 0;
		return RCH_OK;
	case RCH_CTRL_FOCUS_MODE:
		if (ctrl->v.i64 == RCH_FOCUS_LOCKED) {
			s->af_locked = true;
			s->af_now = false;
		} else if (ctrl->v.i64 == RCH_FOCUS_MANUAL) {
			s->af_locked = true;
			s->af_now = false;
		} else if (ctrl->v.i64 == RCH_FOCUS_AUTO || ctrl->v.i64 == RCH_FOCUS_CONTINUOUS) {
			s->af_locked = false;
			if (ctrl->v.i64 == RCH_FOCUS_AUTO) {
				s->af_now = true;
			}
		}
		return RCH_OK;
	case RCH_CTRL_FOCUS_POSITION: {
		int64_t p = ctrl->v.i64;

		if (p < 0) p = 0;
		if (p > 1023) p = 1023;
		s->manual_focus = (uint32_t)p;
		s->manual_focus_pending = true;
		s->af_locked = true;
		return RCH_OK;
	}
	case RCH_CTRL_ZOOM: {
		double z = ctrl->v.f64;

		if (z < 1.0) z = 1.0;
		if (z > 16.0) z = 16.0;
		s->zoom = (float)z;
		return RCH_OK;
	}
	case RCH_CTRL_TORCH_LEVEL: {
		double level = ctrl->v.f64;
		uint32_t thousandths;

		if (level < 0) level = 0;
		if (level > 1) level = 1;
		thousandths = (uint32_t)(level * 1000.0 + 0.5);
		if (s->torch_fd < 0) {
			s->torch_fd = open(RCH_TORCH_DEVICE, O_WRONLY);
		}
		if (s->torch_fd < 0 || write(s->torch_fd, &thousandths, sizeof(thousandths)) != (ssize_t)sizeof(thousandths)) {
			hal_say("the flashlight at %u of 1000 NOT TAKEN (no %s)", thousandths, RCH_TORCH_DEVICE);
			return RCH_ERR_IO;
		}
		hal_say("the flashlight at %u of 1000", thousandths);
		return RCH_OK;
	}
	case RCH_CTRL_AF_WINDOW:
		s->af_window[0] = ctrl->v.rect.x;
		s->af_window[1] = ctrl->v.rect.y;
		s->af_window[2] = ctrl->v.rect.x + ctrl->v.rect.w;
		s->af_window[3] = ctrl->v.rect.y + ctrl->v.rect.h;
		s->af_window_set = true;
		return RCH_OK;
	case RCH_CTRL_ORIENTATION:
		s->rotation_deg = (uint32_t)((ctrl->v.i64 % 360 + 360) % 360);
		return RCH_OK;
	case RCH_CTRL_MIRROR:
		s->mirror = ctrl->v.i64 != 0;
		return RCH_OK;
	case RCH_CTRL_STILL_CAPTURE:
		/* Still capture scheduling lives in the FigCapture bridge. */
		return RCH_OK;
	case RCH_CTRL_EXPOSURE_BIAS:
		s->exposure_bias = (float)ctrl->v.f64;
		return RCH_OK;
	default:
		return RCH_ERR_NOT_SUPPORTED;
	}
}

int32_t
rch_stream_set_control(struct rch_stream *stream, const struct rch_control *control)
{
	int32_t rc;

	if (stream == NULL || control == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	pthread_mutex_lock(&stream->lock);
	rc = rch_apply_control_locked(stream, control);
	pthread_mutex_unlock(&stream->lock);
	return rc;
}

/* ---- stream lifecycle -------------------------------------------------------------------------- */

int32_t
rch_stream_create(struct rch_hal *hal, const struct rch_stream_cfg *cfg, struct rch_stream **out_stream)
{
	struct rch_stream *s;
	const struct rch_sensor_def *sensor = NULL;

	if (hal == NULL || cfg == NULL || out_stream == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	*out_stream = NULL;
	if (cfg->struct_size < offsetof(struct rch_stream_cfg, on_frame)) {
		return RCH_ERR_ABI;
	}
	if (cfg->output_count == 0 || cfg->output_count > RCH_MAX_OUTPUTS || cfg->outputs == NULL || cfg->on_frame == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	for (uint32_t i = 0; i < hal->sensor_count; i++) {
		if (hal->sensors[i].info.sensor_id == cfg->sensor_id) {
			sensor = &hal->sensors[i];
			break;
		}
	}
	if (sensor == NULL) {
		return RCH_ERR_NOT_FOUND;
	}
	if (cfg->mode_id != 0 && cfg->mode_id != sensor->mode.mode_id) {
		return RCH_ERR_NOT_FOUND;
	}
	s = calloc(1, sizeof(*s));
	if (s == NULL) {
		return RCH_ERR_NO_MEMORY;
	}
	s->hal = hal;
	s->sensor = sensor;
	s->cfg = *cfg;
	s->cfg.outputs = s->outputs;
	for (uint32_t i = 0; i < cfg->output_count; i++) {
		s->outputs[i] = cfg->outputs[i];
		if (s->outputs[i].struct_size == 0) {
			s->outputs[i].struct_size = sizeof(s->outputs[i]);
		}
	}
	pthread_mutex_init(&s->lock, NULL);
	s->zoom = 1.0f;
	s->ae_enable = true;
	s->awb_enable = true;
	s->af_window[0] = s->af_window[1] = 0.3f;
	s->af_window[2] = s->af_window[3] = 0.7f;
	s->rotation_deg = cfg->rotation_deg;
	s->mirror = cfg->mirror != 0;
	s->torch_fd = -1;
	s->latest.struct_size = sizeof(s->latest);
	*out_stream = s;
	return RCH_OK;
}

void
rch_stream_destroy(struct rch_stream *stream)
{
	if (stream == NULL) {
		return;
	}
	(void)rch_stream_stop(stream);
	if (stream->torch_fd >= 0) {
		close(stream->torch_fd);
	}
	pthread_mutex_destroy(&stream->lock);
	free(stream);
}

int32_t
rch_stream_start(struct rch_stream *stream)
{
	if (stream == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	if (stream->running) {
		return RCH_OK;
	}
	stream->running = true;
	if (pthread_create(&stream->worker, NULL, rch_worker, stream) != 0) {
		stream->running = false;
		return RCH_ERR_DEVICE;
	}
	stream->worker_started = true;
	return RCH_OK;
}

int32_t
rch_stream_stop(struct rch_stream *stream)
{
	if (stream == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	stream->running = false;
	if (stream->worker_started) {
		pthread_join(stream->worker, NULL);
		stream->worker_started = false;
	}
	pthread_mutex_lock(&stream->lock);
	for (int q = 0; q < RCH_QUEUE_DEPTH; q++) {
		if (stream->queue[q].used) {
			rch_release_buffers(stream->queue[q].buffers, stream->queue[q].output_count);
			stream->queue[q].used = false;
		}
	}
	pthread_mutex_unlock(&stream->lock);
	return RCH_OK;
}

int32_t
rch_stream_flush(struct rch_stream *stream)
{
	if (stream == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	pthread_mutex_lock(&stream->lock);
	for (int q = 0; q < RCH_QUEUE_DEPTH; q++) {
		if (stream->queue[q].used) {
			rch_release_buffers(stream->queue[q].buffers, stream->queue[q].output_count);
			stream->queue[q].used = false;
		}
	}
	pthread_mutex_unlock(&stream->lock);
	return RCH_OK;
}

int32_t
rch_stream_submit(struct rch_stream *stream, const struct rch_request *request)
{
	int32_t rc = RCH_OK;

	if (stream == NULL || request == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	if (request->struct_size < sizeof(*request)) {
		return RCH_ERR_ABI;
	}
	/* control-only requests are allowed */
	if (request->output_count != 0 && request->output_count != stream->cfg.output_count) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	for (uint32_t i = 0; i < request->control_count; i++) {
		int32_t crc = rch_stream_set_control(stream, &request->controls[i]);

		if (crc != RCH_OK && rc == RCH_OK) {
			rc = crc;
		}
	}
	if (request->output_buffers == NULL) {
		return rc;
	}
	pthread_mutex_lock(&stream->lock);
	struct rch_queued_request *slot = NULL;

	for (int q = 0; q < RCH_QUEUE_DEPTH; q++) {
		if (!stream->queue[q].used) {
			slot = &stream->queue[q];
			break;
		}
	}
	if (slot == NULL) {
		pthread_mutex_unlock(&stream->lock);
		return RCH_ERR_BUSY;
	}
	slot->used = true;
	slot->request_id = request->request_id;
	slot->flags = request->flags;
	slot->output_count = request->output_count;
	for (uint32_t i = 0; i < request->output_count; i++) {
		slot->buffers[i] = request->output_buffers[i];
		if (slot->buffers[i] != NULL) {
			CVPixelBufferRetain((CVPixelBufferRef)slot->buffers[i]);
		}
	}
	pthread_mutex_unlock(&stream->lock);
	return rc;
}

int32_t
rch_stream_get_metadata(struct rch_stream *stream, struct rch_frame *out_frame)
{
	if (stream == NULL || out_frame == NULL) {
		return RCH_ERR_INVALID_ARGUMENT;
	}
	pthread_mutex_lock(&stream->lock);
	if (!stream->has_latest) {
		pthread_mutex_unlock(&stream->lock);
		return RCH_ERR_NOT_FOUND;
	}
	*out_frame = stream->latest;
	pthread_mutex_unlock(&stream->lock);
	return RCH_OK;
}