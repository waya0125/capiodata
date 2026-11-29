#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

uint64_t cap_now_ns(void)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (freq.QuadPart == 0)
        QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (uint64_t)((now.QuadPart * 1000000000ULL) / (uint64_t)freq.QuadPart);
}

void cap_sleep_ms(unsigned int ms)
{
    Sleep(ms);
}
#else
#include <time.h>
#include <unistd.h>

uint64_t cap_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

void cap_sleep_ms(unsigned int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}
#endif

static void set_err(char *buf, size_t len, const char *msg)
{
    if (buf && len > 0)
        snprintf(buf, len, "%s", msg ? msg : "unknown error");
}

capiodata_ctx_t *capiodata_open(const capiodata_config_t *cfg, char *errbuf, size_t errbuf_len)
{
    if (!cfg) {
        set_err(errbuf, errbuf_len, "config is NULL");
        return NULL;
    }

    capiodata_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        set_err(errbuf, errbuf_len, "out of memory");
        return NULL;
    }

    if (cfg->device_type == CAPIODATA_DEV_GVUSB2 || cfg->device_type == CAPIODATA_DEV_AUTO) {
        ctx->impl = cap_gvusb2_open(cfg, &ctx->ops, errbuf, errbuf_len);
        if (ctx->impl) {
            ctx->type = CAPIODATA_DEV_GVUSB2;
            return ctx;
        }
        if (cfg->device_type == CAPIODATA_DEV_GVUSB2) {
            free(ctx);
            return NULL;
        }
    }

    if (cfg->device_type == CAPIODATA_DEV_GVMCTZ || cfg->device_type == CAPIODATA_DEV_AUTO) {
        ctx->impl = cap_gvmctz_open(cfg, &ctx->ops, errbuf, errbuf_len);
        if (ctx->impl) {
            ctx->type = CAPIODATA_DEV_GVMCTZ;
            return ctx;
        }
    }

    free(ctx);
    return NULL;
}

int capiodata_set_input(capiodata_ctx_t *ctx, capiodata_input_t input)
{
    if (!ctx || !ctx->ops || !ctx->ops->set_input)
        return -1;
    return ctx->ops->set_input(ctx->impl, input);
}

int capiodata_start(capiodata_ctx_t *ctx)
{
    if (!ctx || !ctx->ops || !ctx->ops->start)
        return -1;
    return ctx->ops->start(ctx->impl);
}

void capiodata_stop(capiodata_ctx_t *ctx)
{
    if (ctx && ctx->ops && ctx->ops->stop)
        ctx->ops->stop(ctx->impl);
}

void capiodata_close(capiodata_ctx_t *ctx)
{
    if (!ctx)
        return;
    if (ctx->ops && ctx->ops->close)
        ctx->ops->close(ctx->impl);
    free(ctx);
}
