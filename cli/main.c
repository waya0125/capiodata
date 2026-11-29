#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "capiodata.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
static void sleep_short(void) { Sleep(100); }
#else
#include <time.h>
static void sleep_short(void)
{
    struct timespec ts = {0, 100000000L};
    nanosleep(&ts, NULL);
}
#endif

static volatile int g_stop = 0;

static void on_sigint(int sig)
{
    (void)sig;
    g_stop = 1;
}

typedef struct {
    FILE *out;
    uint64_t frames;
    uint64_t bytes;
} cli_state_t;

static void on_video(const capiodata_video_frame_t *frame, void *userdata)
{
    cli_state_t *st = (cli_state_t *)userdata;
    st->frames++;
    if (frame->format == CAPIODATA_PIXFMT_MPEG2_RAW) {
        st->bytes += frame->raw_size;
        if (st->out)
            fwrite(frame->data[0], 1, frame->raw_size, st->out);
    } else if (frame->format == CAPIODATA_PIXFMT_YUY2) {
        size_t sz = (size_t)frame->linesize[0] * (size_t)frame->height;
        st->bytes += sz;
        if (st->out)
            fwrite(frame->data[0], 1, sz, st->out);
    }
    if ((st->frames % 30) == 1) {
        fprintf(stderr, "\rframes=%llu bytes=%llu",
                (unsigned long long)st->frames, (unsigned long long)st->bytes);
        fflush(stderr);
    }
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "Usage: %s [--device auto|gvusb2|gvmctz] [--input composite|svideo]\n"
            "          [--fw /path/to/AvFrontUSB.sys] [--bitrate 6000] [--out -|file]\n",
            prog);
}

int main(int argc, char **argv)
{
    capiodata_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.device_type = CAPIODATA_DEV_AUTO;
    cfg.input = CAPIODATA_INPUT_COMPOSITE;
    cfg.bitrate_kbps = 6000;
    cfg.enable_audio_adc = 1;

    const char *out_path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--device") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "gvusb2") == 0) cfg.device_type = CAPIODATA_DEV_GVUSB2;
            else if (strcmp(v, "gvmctz") == 0) cfg.device_type = CAPIODATA_DEV_GVMCTZ;
            else cfg.device_type = CAPIODATA_DEV_AUTO;
        } else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc) {
            cfg.input = (strcmp(argv[++i], "svideo") == 0)
                            ? CAPIODATA_INPUT_SVIDEO
                            : CAPIODATA_INPUT_COMPOSITE;
        } else if (strcmp(argv[i], "--fw") == 0 && i + 1 < argc) {
            cfg.fw_sys_path = argv[++i];
        } else if (strcmp(argv[i], "--bitrate") == 0 && i + 1 < argc) {
            cfg.bitrate_kbps = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else {
            usage(argv[0]);
            return 1;
        }
    }

    cli_state_t st = {0};
    if (out_path) {
        if (strcmp(out_path, "-") == 0) {
#ifdef _WIN32
            _setmode(_fileno(stdout), _O_BINARY);
#endif
            st.out = stdout;
        } else {
            st.out = fopen(out_path, "wb");
            if (!st.out) {
                perror("fopen");
                return 1;
            }
        }
    }

    cfg.on_video = on_video;
    cfg.userdata = &st;

    char err[256] = {0};
    capiodata_ctx_t *ctx = capiodata_open(&cfg, err, sizeof(err));
    if (!ctx) {
        fprintf(stderr, "capiodata_open failed: %s\n", err);
        if (st.out && st.out != stdout) fclose(st.out);
        return 1;
    }

    signal(SIGINT, on_sigint);
    if (capiodata_start(ctx) < 0) {
        fprintf(stderr, "capiodata_start failed\n");
        capiodata_close(ctx);
        if (st.out && st.out != stdout) fclose(st.out);
        return 1;
    }

    fprintf(stderr, "Capturing... Press Ctrl+C to stop.\n");
    while (!g_stop)
        sleep_short();

    fprintf(stderr, "\nStopping...\n");
    capiodata_stop(ctx);
    capiodata_close(ctx);
    if (st.out && st.out != stdout)
        fclose(st.out);
    return 0;
}
