#include "internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HANDLE cap_thread_t;
#else
#include <pthread.h>
typedef pthread_t cap_thread_t;
#endif

#define GVUSB2_TW9910_ADDR 0x44
#define GVUSB2_EP_VIDEO_IN 0x82
#define GVUSB2_ALT_VIDEO   5
#define GVUSB2_PKT_SIZE    3072
#define GVUSB2_NUM_PKTS    32
#define GVUSB2_WIDTH       720
#define GVUSB2_HEIGHT      480

typedef struct {
    capiodata_usb_t *usb;
    capiodata_config_t cfg;
    volatile int running;
    int thread_started;
    cap_thread_t thread;

    uint8_t *frame_buf;
    size_t frame_size;
    size_t buf_pos;
    size_t line_pos;
    int field;
} gvusb2_t;

static int reg_read(gvusb2_t *d, uint16_t reg, uint8_t *val)
{
    uint8_t b = 0;
    int rc = cap_usb_ctrl(d->usb, 0xC0, 0x00, 0x0000, reg, &b, 1, 1000);
    if (rc < 0)
        return rc;
    *val = b;
    return 0;
}

static int reg_write(gvusb2_t *d, uint16_t reg, uint8_t val)
{
    return cap_usb_ctrl(d->usb, 0x40, 0x01, val, reg, NULL, 0, 1000);
}

static int reg_mask(gvusb2_t *d, uint16_t reg, uint8_t mask, uint8_t val)
{
    uint8_t cur = 0;
    if (reg_read(d, reg, &cur) < 0)
        return -1;
    return reg_write(d, reg, (uint8_t)((cur & ~mask) | val));
}

static int i2c_wait(gvusb2_t *d, uint8_t mask)
{
    uint8_t flag = 0;
    for (int i = 0; i < 100; i++) {
        if (reg_read(d, 0x0201, &flag) == 0 && (flag & mask))
            return 0;
    }
    return -1;
}

static int i2c_read(gvusb2_t *d, uint8_t addr, uint8_t reg, uint8_t *val)
{
    if (reg_write(d, 0x0203, (uint8_t)((addr << 1) | 1)) < 0) return -1;
    if (reg_write(d, 0x0208, reg) < 0) return -1;
    if (reg_write(d, 0x0200, 0x60) < 0) return -1;
    if (i2c_wait(d, 0x01) < 0) return -1;
    return reg_read(d, 0x0209, val);
}

static int i2c_write(gvusb2_t *d, uint8_t addr, uint8_t reg, uint8_t val)
{
    if (reg_write(d, 0x0203, (uint8_t)(addr << 1)) < 0) return -1;
    if (reg_write(d, 0x0204, reg) < 0) return -1;
    if (reg_write(d, 0x0205, val) < 0) return -1;
    if (reg_write(d, 0x0200, 0x05) < 0) return -1;
    return i2c_wait(d, 0x04);
}

static int gvusb2_hw_init(gvusb2_t *d)
{
    /* STK1150 GPIO & TW9910 reset release */
    reg_mask(d, 0x0002, 0x08, 0x08);
    reg_mask(d, 0x0000, 0x08, 0x00);
    cap_sleep_ms(20);
    reg_mask(d, 0x0000, 0x08, 0x08);
    cap_sleep_ms(20);

    static const uint16_t stk_init[][2] = {
        {0x000D, 0x00}, {0x000F, 0x00}, {0x0018, 0x10}, {0x001B, 0x0E},
        {0x001C, 0x46}, {0x001A, 0x14}, {0x0019, 0x00}, {0x0300, 0x12},
        {0x0350, 0x41}, {0x0351, 0x00}, {0x0352, 0x00}, {0x0353, 0x00},
        {0x0300, 0x80}, {0x0018, 0x10}, {0x0103, 0x00}, {0x0100, 0x33},
        {0x0202, 0x08},
    };
    for (size_t i = 0; i < sizeof(stk_init) / sizeof(stk_init[0]); i++) {
        if (reg_write(d, stk_init[i][0], (uint8_t)stk_init[i][1]) < 0)
            return -1;
    }

    if (d->cfg.enable_audio_adc) {
        reg_mask(d, 0x0002, 0x30, 0x30);
        reg_mask(d, 0x0000, 0x30, 0x10);
        reg_write(d, 0x0500, 0x00);
        reg_write(d, 0x050C, 0x01);
    }

    /* TW9910 baseline setup */
    static const uint8_t tw_init[][2] = {
        {0x06, 0x00}, {0x03, 0xA2}, {0x05, 0x01}, {0x19, 0xDE},
        {0x1A, 0x0F}, {0x1B, 0x00}, {0x6E, 0x28}, {0x06, 0x80},
    };
    for (size_t i = 0; i < sizeof(tw_init) / sizeof(tw_init[0]); i++)
        i2c_write(d, GVUSB2_TW9910_ADDR, tw_init[i][0], tw_init[i][1]);

    return 0;
}

static int gvusb2_set_input_impl(void *impl, capiodata_input_t input)
{
    gvusb2_t *d = (gvusb2_t *)impl;
    uint8_t r02 = 0;
    if (i2c_read(d, GVUSB2_TW9910_ADDR, 0x02, &r02) < 0)
        return -1;
    uint8_t val = (input == CAPIODATA_INPUT_SVIDEO) ? 0x14 : 0x00;
    return i2c_write(d, GVUSB2_TW9910_ADDR, 0x02, (uint8_t)((r02 & 0xC3) | val));
}

static void emit_frame(gvusb2_t *d)
{
    if (d->cfg.on_video) {
        capiodata_video_frame_t f;
        memset(&f, 0, sizeof(f));
        f.data[0] = d->frame_buf;
        f.linesize[0] = GVUSB2_WIDTH * 2;
        f.width = GVUSB2_WIDTH;
        f.height = GVUSB2_HEIGHT;
        f.format = CAPIODATA_PIXFMT_YUY2;
        f.timestamp_ns = cap_now_ns();
        d->cfg.on_video(&f, d->cfg.userdata);
    }
    d->buf_pos = 0;
    d->line_pos = 0;
    d->field = 0;
}

static void on_isoch_packet(const uint8_t *buf, size_t len, void *userdata)
{
    gvusb2_t *d = (gvusb2_t *)userdata;
    if (len < 4)
        return;

    const size_t stride = GVUSB2_WIDTH * 2;
    if (buf[0] & 0x80) {
        if (buf[0] & 0x40) {
            emit_frame(d);
        } else {
            d->buf_pos = stride;
            d->line_pos = 0;
            if (d->field == 1)
                emit_frame(d);
            else
                d->field = 1;
        }
        return;
    }

    const uint8_t *src = buf + 4;
    size_t rem = len - 4;
    while (rem > 0) {
        size_t chunk = stride - d->line_pos;
        if (rem < chunk)
            chunk = rem;
        if (d->buf_pos + chunk > d->frame_size)
            break;
        memcpy(d->frame_buf + d->buf_pos, src, chunk);
        d->buf_pos += chunk;
        d->line_pos += chunk;
        src += chunk;
        rem -= chunk;
        if (d->line_pos == stride) {
            d->buf_pos += stride; /* skip alternate interlaced line */
            d->line_pos = 0;
        }
    }
}

#ifdef _WIN32
static DWORD WINAPI gvusb2_thread_fn(LPVOID arg)
#else
static void *gvusb2_thread_fn(void *arg)
#endif
{
    gvusb2_t *d = (gvusb2_t *)arg;
    cap_usb_isoch_loop(d->usb, GVUSB2_EP_VIDEO_IN, GVUSB2_PKT_SIZE,
                       GVUSB2_NUM_PKTS, &d->running, on_isoch_packet, d);
    return 0;
}

static int gvusb2_start_impl(void *impl)
{
    gvusb2_t *d = (gvusb2_t *)impl;
    if (d->running)
        return 0;

    uint8_t r07 = 0;
    if (i2c_read(d, GVUSB2_TW9910_ADDR, 0x07, &r07) == 0)
        i2c_write(d, GVUSB2_TW9910_ADDR, 0x07, (uint8_t)(r07 & 0x0F));
    i2c_write(d, GVUSB2_TW9910_ADDR, 0x08, 0x13);
    i2c_write(d, GVUSB2_TW9910_ADDR, 0x09, 0xF4);
    i2c_write(d, GVUSB2_TW9910_ADDR, 0x0A, 0x12);
    i2c_write(d, GVUSB2_TW9910_ADDR, 0x0B, 0xD2);

    if (cap_usb_set_alt(d->usb, 0, GVUSB2_ALT_VIDEO) < 0)
        return -1;
    reg_write(d, 0x0100, 0xB3);
    reg_write(d, 0x0103, 0x00);

    d->buf_pos = 0;
    d->line_pos = 0;
    d->field = 0;
    d->running = 1;

#ifdef _WIN32
    d->thread = CreateThread(NULL, 0, gvusb2_thread_fn, d, 0, NULL);
    if (!d->thread) {
        d->running = 0;
        return -1;
    }
#else
    if (pthread_create(&d->thread, NULL, gvusb2_thread_fn, d) != 0) {
        d->running = 0;
        return -1;
    }
#endif
    d->thread_started = 1;
    return 0;
}

static void gvusb2_stop_impl(void *impl)
{
    gvusb2_t *d = (gvusb2_t *)impl;
    if (!d->running)
        return;
    d->running = 0;
    if (d->thread_started) {
#ifdef _WIN32
        WaitForSingleObject(d->thread, INFINITE);
        CloseHandle(d->thread);
#else
        pthread_join(d->thread, NULL);
#endif
        d->thread_started = 0;
    }
    reg_write(d, 0x0100, 0x33);
    cap_usb_set_alt(d->usb, 0, 0);
}

static void gvusb2_close_impl(void *impl)
{
    gvusb2_t *d = (gvusb2_t *)impl;
    gvusb2_stop_impl(d);
    cap_usb_close(d->usb);
    free(d->frame_buf);
    free(d);
}

static const capiodata_backend_ops_t GVUSB2_OPS = {
    .set_input = gvusb2_set_input_impl,
    .start = gvusb2_start_impl,
    .stop = gvusb2_stop_impl,
    .close = gvusb2_close_impl,
};

void *cap_gvusb2_open(const capiodata_config_t *cfg, const capiodata_backend_ops_t **ops_out,
                      char *errbuf, size_t errbuf_len)
{
    gvusb2_t *d = calloc(1, sizeof(*d));
    if (!d)
        return NULL;
    d->cfg = *cfg;
    d->frame_size = (size_t)GVUSB2_WIDTH * (size_t)GVUSB2_HEIGHT * 2;
    d->frame_buf = calloc(1, d->frame_size);
    if (!d->frame_buf) {
        free(d);
        return NULL;
    }

#ifdef _WIN32
    d->usb = cap_usb_open_winusb(CAPIODATA_VID_IODATA, CAPIODATA_PID_GVUSB2, errbuf, errbuf_len);
#else
    d->usb = cap_usb_open_libusb(CAPIODATA_VID_IODATA, CAPIODATA_PID_GVUSB2, 0, errbuf, errbuf_len);
#endif
    if (!d->usb) {
        free(d->frame_buf);
        free(d);
        return NULL;
    }

    if (gvusb2_hw_init(d) < 0) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "GV-USB2 hardware init failed");
        gvusb2_close_impl(d);
        return NULL;
    }
    gvusb2_set_input_impl(d, cfg->input);

    *ops_out = &GVUSB2_OPS;
    return d;
}
