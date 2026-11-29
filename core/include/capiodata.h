#ifndef CAPIODATA_H
#define CAPIODATA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CAPIODATA_VID_IODATA 0x04BB
#define CAPIODATA_PID_GVUSB2 0x0532
#define CAPIODATA_PID_GVMCTZ 0x0518

typedef enum {
    CAPIODATA_DEV_AUTO = 0,
    CAPIODATA_DEV_GVUSB2 = 1,
    CAPIODATA_DEV_GVMCTZ = 2,
} capiodata_device_type_t;

typedef enum {
    CAPIODATA_INPUT_COMPOSITE = 0,
    CAPIODATA_INPUT_SVIDEO = 1,
} capiodata_input_t;

typedef enum {
    CAPIODATA_PIXFMT_YUY2 = 0,     /* Packed YUYV 4:2:2 (GV-USB2 native) */
    CAPIODATA_PIXFMT_NV12 = 1,     /* Semi-planar NV12 (GV-MC/TZ decoded) */
    CAPIODATA_PIXFMT_MPEG2_RAW = 2 /* Raw MPEG-2 byte stream when FFmpeg is disabled */
} capiodata_pixfmt_t;

typedef struct {
    const uint8_t *data[4];
    uint32_t linesize[4];
    uint32_t width;
    uint32_t height;
    capiodata_pixfmt_t format;
    uint64_t timestamp_ns;
    size_t raw_size; /* Set when format == CAPIODATA_PIXFMT_MPEG2_RAW */
} capiodata_video_frame_t;

typedef struct {
    const uint8_t *data;
    uint32_t frames;
    uint32_t sample_rate;
    uint32_t channels;
    uint64_t timestamp_ns;
} capiodata_audio_frame_t;

typedef void (*capiodata_video_cb_t)(const capiodata_video_frame_t *frame, void *userdata);
typedef void (*capiodata_audio_cb_t)(const capiodata_audio_frame_t *frame, void *userdata);

typedef struct {
    capiodata_device_type_t device_type;
    capiodata_input_t input;
    const char *fw_sys_path; /* Path to AvFrontUSB.sys (required for GV-MC/TZ) */
    uint32_t bitrate_kbps;   /* GV-MC/TZ target bitrate (default 6000) */
    int enable_audio_adc;    /* GV-USB2: initialize CS5340 I2S ADC */
    capiodata_video_cb_t on_video;
    capiodata_audio_cb_t on_audio;
    void *userdata;
} capiodata_config_t;

typedef struct capiodata_ctx capiodata_ctx_t;

capiodata_ctx_t *capiodata_open(const capiodata_config_t *cfg, char *errbuf, size_t errbuf_len);
int capiodata_set_input(capiodata_ctx_t *ctx, capiodata_input_t input);
int capiodata_start(capiodata_ctx_t *ctx);
void capiodata_stop(capiodata_ctx_t *ctx);
void capiodata_close(capiodata_ctx_t *ctx);

#ifdef __cplusplus
}
#endif

#endif /* CAPIODATA_H */
