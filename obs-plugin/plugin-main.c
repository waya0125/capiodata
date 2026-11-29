#include <obs-module.h>
#include "capiodata.h"
#include <string.h>

OBS_DECLARE_MODULE()

struct capiodata_obs_src {
    obs_source_t *source;
    capiodata_ctx_t *cap;
};

static void on_video_frame(const capiodata_video_frame_t *frame, void *userdata)
{
    struct capiodata_obs_src *s = (struct capiodata_obs_src *)userdata;
    if (frame->format == CAPIODATA_PIXFMT_MPEG2_RAW)
        return; /* Raw MPEG-2 requires FFmpeg decode step before obs_source_output_video */

    struct obs_source_frame obs_frame;
    memset(&obs_frame, 0, sizeof(obs_frame));
    obs_frame.width = frame->width;
    obs_frame.height = frame->height;
    obs_frame.timestamp = frame->timestamp_ns;
    obs_frame.format = (frame->format == CAPIODATA_PIXFMT_NV12)
                           ? VIDEO_FORMAT_NV12
                           : VIDEO_FORMAT_YUY2;

    for (int i = 0; i < 4; i++) {
        obs_frame.data[i] = (uint8_t *)frame->data[i];
        obs_frame.linesize[i] = frame->linesize[i];
    }

    video_format_get_parameters(VIDEO_CS_601, VIDEO_RANGE_PARTIAL,
                                obs_frame.color_matrix,
                                obs_frame.color_range_min,
                                obs_frame.color_range_max);
    obs_source_output_video(s->source, &obs_frame);
}

static void on_audio_frame(const capiodata_audio_frame_t *audio, void *userdata)
{
    struct capiodata_obs_src *s = (struct capiodata_obs_src *)userdata;
    struct obs_source_audio obs_audio;
    memset(&obs_audio, 0, sizeof(obs_audio));
    obs_audio.data[0] = audio->data;
    obs_audio.frames = audio->frames;
    obs_audio.speakers = (audio->channels == 1) ? SPEAKERS_MONO : SPEAKERS_STEREO;
    obs_audio.format = AUDIO_FORMAT_16BIT;
    obs_audio.samples_per_sec = audio->sample_rate;
    obs_audio.timestamp = audio->timestamp_ns;
    obs_source_output_audio(s->source, &obs_audio);
}

static const char *src_get_name(void *unused)
{
    (void)unused;
    return "I-O DATA Capture (GV-USB2 / GV-MC/TZ)";
}

static void src_stop_and_close(struct capiodata_obs_src *s)
{
    if (s->cap) {
        capiodata_stop(s->cap);
        capiodata_close(s->cap);
        s->cap = NULL;
    }
}

static void src_update(void *data, obs_data_t *settings)
{
    struct capiodata_obs_src *s = (struct capiodata_obs_src *)data;
    src_stop_and_close(s);

    capiodata_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.device_type = (capiodata_device_type_t)obs_data_get_int(settings, "device_type");
    cfg.input = (capiodata_input_t)obs_data_get_int(settings, "input_type");
    cfg.fw_sys_path = obs_data_get_string(settings, "fw_sys_path");
    cfg.bitrate_kbps = (uint32_t)obs_data_get_int(settings, "bitrate_kbps");
    cfg.enable_audio_adc = obs_data_get_bool(settings, "enable_audio_adc") ? 1 : 0;
    cfg.on_video = on_video_frame;
    cfg.on_audio = on_audio_frame;
    cfg.userdata = s;

    char err[256] = {0};
    s->cap = capiodata_open(&cfg, err, sizeof(err));
    if (!s->cap) {
        blog(LOG_WARNING, "[capiodata] open failed: %s", err);
        return;
    }
    if (capiodata_start(s->cap) < 0) {
        blog(LOG_WARNING, "[capiodata] start failed");
        src_stop_and_close(s);
    }
}

static void *src_create(obs_data_t *settings, obs_source_t *source)
{
    struct capiodata_obs_src *s = bzalloc(sizeof(*s));
    s->source = source;
    src_update(s, settings);
    return s;
}

static void src_destroy(void *data)
{
    struct capiodata_obs_src *s = (struct capiodata_obs_src *)data;
    src_stop_and_close(s);
    bfree(s);
}

static void src_defaults(obs_data_t *settings)
{
    obs_data_set_default_int(settings, "device_type", CAPIODATA_DEV_AUTO);
    obs_data_set_default_int(settings, "input_type", CAPIODATA_INPUT_COMPOSITE);
    obs_data_set_default_int(settings, "bitrate_kbps", 6000);
    obs_data_set_default_bool(settings, "enable_audio_adc", true);
}

static obs_properties_t *src_properties(void *unused)
{
    (void)unused;
    obs_properties_t *p = obs_properties_create();

    obs_property_t *dev = obs_properties_add_list(
        p, "device_type", "Device", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(dev, "Auto", CAPIODATA_DEV_AUTO);
    obs_property_list_add_int(dev, "GV-USB2 (04bb:0532)", CAPIODATA_DEV_GVUSB2);
    obs_property_list_add_int(dev, "GV-MC/TZ (04bb:0518)", CAPIODATA_DEV_GVMCTZ);

    obs_property_t *inp = obs_properties_add_list(
        p, "input_type", "Video Input", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(inp, "Composite (RCA)", CAPIODATA_INPUT_COMPOSITE);
    obs_property_list_add_int(inp, "S-Video", CAPIODATA_INPUT_SVIDEO);

    obs_properties_add_path(
        p, "fw_sys_path", "AvFrontUSB.sys (GV-MC/TZ only)",
        OBS_PATH_FILE, "Driver (*.sys);;All Files (*.*)", NULL);
    obs_properties_add_int(p, "bitrate_kbps", "GV-MC/TZ Bitrate (kbps)", 1500, 15000, 500);
    obs_properties_add_bool(p, "enable_audio_adc", "GV-USB2 Enable Audio ADC (I2S)");
    return p;
}

static struct obs_source_info capiodata_source_info = {
    .id = "capiodata_source",
    .type = OBS_SOURCE_TYPE_INPUT,
    .output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO,
    .get_name = src_get_name,
    .create = src_create,
    .destroy = src_destroy,
    .update = src_update,
    .get_defaults = src_defaults,
    .get_properties = src_properties,
};

bool obs_module_load(void)
{
    obs_register_source(&capiodata_source_info);
    return true;
}
