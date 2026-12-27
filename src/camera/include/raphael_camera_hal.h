/*
 * raphael_camera_hal.h - stable C ABI between the raphael camera HAL and its
 * consumers (the FigCapture bridge, capture/session clients, diagnostics).
 *
 * Design goals:
 *   - no Apple CMCapture / FigCapture types in this boundary
 *   - request/result model, all per-frame controls live in rch_request
 *   - buffers are caller-owned CVPixelBufferRef objects passed as opaque handles
 *   - ABI is versioned and extensible: every public struct starts with
 *     struct_size; new fields are appended, never reordered
 *
 * Threading:
 *   - HAL object calls are thread-safe unless noted otherwise
 *   - on_frame/on_error run on the stream's worker queue, never on the caller's
 *     thread; callbacks must not block
 *
 * Buffer ownership:
 *   - the caller supplies one retained CVPixelBufferRef per output in a request
 *   - HAL retains it while queued/rendering and releases it before returning
 *     from on_frame; the callback only borrows frame->pixel_buffer
 */
#ifndef RAPHAEL_CAMERA_HAL_H
#define RAPHAEL_CAMERA_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RCH_HAL_ABI_VERSION 0x00010000u /* 1.0 */
#define RCH_MAX_SENSORS 8
#define RCH_MAX_OUTPUTS 8
#define RCH_MAX_NAME 64
#define RCH_MAX_PATH 256

enum rch_status {
	RCH_OK = 0,
	RCH_ERR_INVALID_ARGUMENT = -1,
	RCH_ERR_NOT_SUPPORTED = -2,
	RCH_ERR_NOT_FOUND = -3,
	RCH_ERR_BUSY = -4,
	RCH_ERR_IO = -5,
	RCH_ERR_TIMEOUT = -6,
	RCH_ERR_NO_MEMORY = -7,
	RCH_ERR_DEVICE = -8,
	RCH_ERR_STALE = -9,
	RCH_ERR_PERMISSION = -10,
	RCH_ERR_ABI = -11,
};

enum rch_sensor_position {
	RCH_POSITION_BACK_WIDE = 0,
	RCH_POSITION_BACK_ULTRAWIDE = 1,
	RCH_POSITION_BACK_TELE = 2,
	RCH_POSITION_BACK_DEPTH = 3,
	RCH_POSITION_BACK_MACRO = 4,
	RCH_POSITION_FRONT = 5,
};

enum rch_bayer_order {
	RCH_BAYER_RGGB = 0,
	RCH_BAYER_GRBG = 1,
	RCH_BAYER_GBRG = 2,
	RCH_BAYER_BGGR = 3,
};

enum rch_capture_format {
	RCH_CAPTURE_RAW10 = 0, /* MIPI RAW10, 4 pixels in 5 bytes */
	RCH_CAPTURE_RAW12 = 1,
};

/* Output pixel formats offered by HAL streams. */
enum rch_pixel_format {
	RCH_PIXEL_420F = 0, /* NV12, full range (CoreVideo 420f) */
	RCH_PIXEL_420V = 1, /* NV12, video range */
	RCH_PIXEL_BGRA8 = 2,
	RCH_PIXEL_RAW10 = 3, /* packed RAW10, for diagnostics/raw paths */
};

enum rch_output_usage {
	RCH_OUTPUT_PREVIEW = 0,
	RCH_OUTPUT_STILL = 1,
	RCH_OUTPUT_VIDEO = 2,
	RCH_OUTPUT_ANALYSIS = 3,
	RCH_OUTPUT_DEPTH = 4,
	RCH_OUTPUT_RAW = 5,
};

/* rch_sensor_info.capabilities */
#define RCH_SENSOR_CAP_AE (1u << 0)
#define RCH_SENSOR_CAP_AWB (1u << 1)
#define RCH_SENSOR_CAP_AF (1u << 2)
#define RCH_SENSOR_CAP_OIS (1u << 3)
#define RCH_SENSOR_CAP_TORCH (1u << 4)
#define RCH_SENSOR_CAP_FLASH (1u << 5)
#define RCH_SENSOR_CAP_POPUP_MOTOR (1u << 6)
#define RCH_SENSOR_CAP_RAW10 (1u << 7)
#define RCH_SENSOR_CAP_RAW12 (1u << 8)

/* rch_frame.flags */
#define RCH_FRAME_FLAG_STILL (1u << 0)
#define RCH_FRAME_FLAG_DROPPED (1u << 1)
#define RCH_FRAME_FLAG_ERROR (1u << 2)

/* rch_request.flags */
#define RCH_REQUEST_FLAG_STILL (1u << 0)
#define RCH_REQUEST_FLAG_ONE_SHOT (1u << 1)
#define RCH_REQUEST_FLAG_FLUSH (1u << 2)

/* Control ids. Unknown ids are ignored by a HAL and reported in error events. */
enum rch_control_id {
	RCH_CTRL_EXPOSURE_LINES = 1,      /* i64: sensor integration in lines */
	RCH_CTRL_ANALOG_GAIN_Q16 = 2,     /* u64: analog gain * 65536 */
	RCH_CTRL_DIGITAL_GAIN_Q16 = 3,    /* u64: digital gain * 65536 */
	RCH_CTRL_FRAME_LINES = 4,         /* i64: frame length in lines (0 = auto) */
	RCH_CTRL_AE_ENABLE = 5,           /* bool */
	RCH_CTRL_AWB_ENABLE = 6,          /* bool */
	RCH_CTRL_FOCUS_MODE = 7,          /* enum rch_focus_mode */
	RCH_CTRL_FOCUS_POSITION = 8,      /* i64: 0 (far) .. 1023 (near) */
	RCH_CTRL_ZOOM = 9,                /* f64: 1.0 = full sensor field of view */
	RCH_CTRL_TORCH_LEVEL = 10,        /* f64: 0.0 .. 1.0 */
	RCH_CTRL_AF_WINDOW = 11,          /* rect: normalized 0..1 fractions {x, y, w, h} */
	RCH_CTRL_ORIENTATION = 12,        /* i64: degrees clockwise: 0/90/180/270 */
	RCH_CTRL_MIRROR = 13,             /* bool */
	RCH_CTRL_STILL_CAPTURE = 14,      /* bool/one-shot: ask for a still frame */
	RCH_CTRL_EXPOSURE_BIAS = 15,      /* f64: EV bias */
};

enum rch_focus_mode {
	RCH_FOCUS_AUTO = 0,
	RCH_FOCUS_CONTINUOUS = 1,
	RCH_FOCUS_LOCKED = 2,
	RCH_FOCUS_MANUAL = 3,
};

struct rch_hal;
struct rch_stream;

/* Opaque CVPixelBufferRef. Retain/release rules are described at the top. */
typedef void *rch_pixel_buffer_t;

struct rch_sensor_info {
	uint32_t struct_size;
	uint32_t abi_version;
	uint32_t sensor_id;             /* runtime id, stable for one HAL instance */
	uint32_t position;              /* enum rch_sensor_position */
	uint32_t capabilities;          /* RCH_SENSOR_CAP_* */
	uint32_t orientation_deg;       /* physical mount, clockwise */
	uint32_t mirror;                /* physical mount mirror, 0/1 */
	uint32_t physical_width;
	uint32_t physical_height;
	uint32_t bayer;
	uint32_t bit_depth;
	uint32_t mode_count;
	char     name[RCH_MAX_NAME];    /* "imx586", "s5k3t2", ... */
	char     display_name[RCH_MAX_NAME];
	char     tuning_path[RCH_MAX_PATH];
	uint32_t reserved[4];
};

struct rch_mode_info {
	uint32_t struct_size;
	uint32_t mode_id;
	char     name[RCH_MAX_NAME];
	uint32_t width;                 /* active sensor readout */
	uint32_t height;
	uint32_t capture_format;        /* enum rch_capture_format */
	uint32_t bayer;
	uint32_t bit_depth;
	double   max_fps;
	uint32_t line_ns;               /* 0 if unknown */
	uint32_t frame_lines_min;
	uint32_t frame_lines_max;
	uint32_t exposure_margin;
	uint32_t gain_unity;            /* analog gain register value for 1x */
	uint32_t gain_max;
	uint32_t exposure_max_lines;
	uint32_t crop_x, crop_y, crop_w, crop_h;
	uint32_t reserved[4];
};

struct rch_output_cfg {
	uint32_t struct_size;
	uint32_t usage;                 /* enum rch_output_usage */
	uint32_t width;
	uint32_t height;
	uint32_t format;                /* enum rch_pixel_format */
	uint32_t buffer_count;          /* >= 2 for streaming outputs */
	uint32_t reserved[4];
};

struct rch_frame {
	uint32_t struct_size;
	uint32_t request_id;
	uint32_t output_index;          /* index into rch_stream_cfg.outputs */
	uint32_t width;
	uint32_t height;
	uint32_t format;                /* enum rch_pixel_format */
	rch_pixel_buffer_t pixel_buffer;/* borrowed, valid only during on_frame */
	uint64_t sequence;              /* monotonic per stream */
	uint64_t timestamp_ns;          /* capture completion, ns since boot */
	uint64_t exposure_ns;
	uint32_t exposure_lines;
	uint32_t frame_lines;
	uint64_t analog_gain_q16;       /* analog gain register value * 65536 */
	uint64_t digital_gain_q16;
	float    lux_index;
	float    cct;
	uint32_t focus_position;        /* 0..1023 or 0xffffffff */
	uint32_t flags;                 /* RCH_FRAME_FLAG_* */
	double   zoom;
	uint64_t timestamp_host;        /* mach_absolute_time() units for bit-exact CMTime */
	uint32_t line_ns;
	uint32_t gain_unity;            /* analog gain register value at 1x */
	float    scene_lux;             /* rough scene light estimate for metadata */
	uint32_t reserved[4];
};

struct rch_control {
	uint32_t struct_size;
	uint32_t id;                    /* enum rch_control_id */
	uint32_t flags;
	union {
		int64_t  i64;
		uint64_t u64;
		double   f64;
		struct {
			float x, y, w, h;
		} rect;
	} v;
};

struct rch_request {
	uint32_t struct_size;
	uint32_t request_id;            /* caller-selected, echoed in rch_frame */
	uint32_t flags;                 /* RCH_REQUEST_FLAG_* */
	uint32_t control_count;
	const struct rch_control *controls;
	uint32_t output_count;          /* must match rch_stream_cfg.output_count */
	rch_pixel_buffer_t *output_buffers; /* one retained CVPixelBufferRef each,
	                                       NULL skips that output for this request */
};

typedef void (*rch_frame_cb)(void *ctx, struct rch_stream *stream, const struct rch_frame *frame);
typedef void (*rch_error_cb)(void *ctx, struct rch_stream *stream, int32_t status, uint32_t code, const char *message);

/*
 * Optional pull-style buffer acquisition (the FigCapture bridge uses this so
 * graph-owned CVPixelBufferPools stay where they are). The HAL calls it on the
 * stream worker once per sensor frame when no submitted request is queued.
 * The callback fills output_buffers[0..cfg.output_count-1] with retained
 * CVPixelBufferRef handles (NULL skips that output). HAL releases each returned
 * handle after rendering and on_frame; on_frame only borrows it.
 */
typedef int32_t (*rch_acquire_buffers_cb)(void *ctx, struct rch_stream *stream, uint32_t request_id,
                                          rch_pixel_buffer_t *output_buffers);

struct rch_stream_cfg {
	uint32_t struct_size;
	uint32_t sensor_id;
	uint32_t mode_id;
	uint32_t rotation_deg;          /* 0/90/180/270, applied in HAL */
	uint32_t mirror;                /* 0/1 */
	uint32_t output_count;          /* RCH_MAX_OUTPUTS */
	const struct rch_output_cfg *outputs;
	uint32_t max_inflight;          /* 1..4, default 2 */
	uint32_t reserved[2];
	rch_frame_cb on_frame;
	rch_error_cb on_error;
	void *callback_ctx;
	rch_acquire_buffers_cb acquire_buffers; /* optional; used when request queue is empty */
};

/* ---- global API -------------------------------------------------------------------------------- */

uint32_t rch_get_abi_version(void);

/*
 * Opens the HAL. config_dir points at the directory holding the JSON sensor
 * descriptors (usually /redwood/fw/camera or the build-tree config/sensors).
 */
int32_t rch_hal_open(const char *config_dir, struct rch_hal **out_hal);
void    rch_hal_close(struct rch_hal *hal);
const char *rch_status_string(int32_t status);

int32_t rch_hal_get_sensor_count(struct rch_hal *hal, uint32_t *out_count);
int32_t rch_hal_get_sensor_info(struct rch_hal *hal, uint32_t sensor_index, struct rch_sensor_info *out_info);
int32_t rch_hal_find_sensor(struct rch_hal *hal, const char *name, uint32_t *out_sensor_id);
int32_t rch_hal_get_mode_count(struct rch_hal *hal, uint32_t sensor_id, uint32_t *out_count);
int32_t rch_hal_get_mode_info(struct rch_hal *hal, uint32_t sensor_id, uint32_t mode_index, struct rch_mode_info *out_info);

/* ---- stream API ------------------------------------------------------------------------------- */

int32_t rch_stream_create(struct rch_hal *hal, const struct rch_stream_cfg *cfg, struct rch_stream **out_stream);
void    rch_stream_destroy(struct rch_stream *stream);

int32_t rch_stream_start(struct rch_stream *stream);
int32_t rch_stream_stop(struct rch_stream *stream);
int32_t rch_stream_flush(struct rch_stream *stream);

/* Non-blocking enqueue. HAL retains output buffers until on_frame/on_error. */
int32_t rch_stream_submit(struct rch_stream *stream, const struct rch_request *request);

/*
 * Apply one persistent control immediately (ZoomFactor, AF window / trigger,
 * AE/AWB lock, torch, ...). Equivalent to submitting a control-only request;
 * the convenience exists so a bridge property setter does not need buffers.
 */
int32_t rch_stream_set_control(struct rch_stream *stream, const struct rch_control *control);

/* Query the latest frame metadata without a buffer, e.g. for AF/AE status UI. */
int32_t rch_stream_get_metadata(struct rch_stream *stream, struct rch_frame *out_frame);

#ifdef __cplusplus
}
#endif

#endif /* RAPHAEL_CAMERA_HAL_H */