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

#define GVMCTZ_EP_STREAM_IN 0x82
#define GVMCTZ_VMA_DELTA    0x10000
#define GVMCTZ_FW1_OFF      (0x65F50 - GVMCTZ_VMA_DELTA)
#define GVMCTZ_FW1_LEN      0x1A8C2
#define GVMCTZ_FW2_OFF      (0x80820 - GVMCTZ_VMA_DELTA)
#define GVMCTZ_FW2_LEN      0x2F80
#define GVMCTZ_TBL_INIT_OFF (0x649D0 - GVMCTZ_VMA_DELTA)
#define GVMCTZ_TBL_POST_OFF (0x649B0 - GVMCTZ_VMA_DELTA)

typedef struct {
    capiodata_usb_t *usb;
    capiodata_config_t cfg;
    volatile int running;
    int thread_started;
    cap_thread_t thread;
} gvmctz_t;

static uint16_t rd_le16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int board_read8(gvmctz_t *d, uint16_t reg, uint8_t *val)
{
    uint8_t buf[4] = {0};
    int rc = cap_usb_ctrl(d->usb, 0xC0, 0xD1, reg, 0, buf, 4, 2000);
    if (rc < 0) return rc;
    *val = (rc >= 3) ? buf[2] : buf[0];
    return 0;
}

static int board_write8(gvmctz_t *d, uint16_t reg, uint8_t val)
{
    uint8_t buf[4] = {0};
    return cap_usb_ctrl(d->usb, 0x40, 0xD2, reg, val, buf, 4, 2000);
}

static int nec_read8(gvmctz_t *d, uint16_t reg, uint8_t *val)
{
    uint8_t buf[4] = {0};
    int rc = cap_usb_ctrl(d->usb, 0xC0, 0xB1, reg, 0, buf, 4, 2000);
    if (rc < 0) return rc;
    *val = (rc >= 3) ? buf[2] : buf[0];
    return 0;
}

static int nec_write8(gvmctz_t *d, uint16_t reg, uint8_t val)
{
    uint8_t buf[4] = {0};
    return cap_usb_ctrl(d->usb, 0x40, 0xB2, reg, val, buf, 4, 2000);
}

static int nec_write16(gvmctz_t *d, uint16_t reg, uint16_t val)
{
    uint8_t buf[4] = {0};
    return cap_usb_ctrl(d->usb, 0x40, 0xB4, reg, val, buf, 4, 2000);
}

static int nec_write32(gvmctz_t *d, uint16_t reg, uint32_t val)
{
    if (nec_write16(d, (uint16_t)(reg + 2), (uint16_t)(val >> 16)) < 0) return -1;
    return nec_write16(d, reg, (uint16_t)(val & 0xFFFF));
}

static int nec_block_write(gvmctz_t *d, const uint8_t *data, uint16_t len)
{
    return cap_usb_ctrl(d->usb, 0x40, 0xC2, 0x006C, 0, (uint8_t *)data, len, 5000);
}

static int write_reg_table(gvmctz_t *d, const uint8_t *sys_data, size_t sys_len, size_t off)
{
    while (off + 8 <= sys_len) {
        uint16_t reg = rd_le16(sys_data + off);
        if (reg == 0)
            break;
        uint32_t val = rd_le32(sys_data + off + 4);
        if (nec_write32(d, (uint16_t)(reg & 0xFFFC), val) < 0)
            return -1;
        off += 8;
    }
    return 0;
}

static int gvmctz_load_fw(gvmctz_t *d, const char *sys_path, char *errbuf, size_t errbuf_len)
{
    FILE *fp = fopen(sys_path, "rb");
    if (!fp) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "cannot open AvFrontUSB.sys: %s", sys_path);
        return -1;
    }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz < (long)(GVMCTZ_FW2_OFF + GVMCTZ_FW2_LEN)) {
        fclose(fp);
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "invalid AvFrontUSB.sys size (%ld)", sz);
        return -1;
    }
    uint8_t *sys_data = malloc((size_t)sz);
    if (!sys_data || fread(sys_data, 1, (size_t)sz, fp) != (size_t)sz) {
        free(sys_data);
        fclose(fp);
        return -1;
    }
    fclose(fp);

    /* 1. Board GPIO reset */
    board_write8(d, 0x0A, 0x96); cap_sleep_ms(50);
    board_write8(d, 0x0E, 0x80); cap_sleep_ms(50);
    board_write8(d, 0x0A, 0x92); cap_sleep_ms(50);
    board_write8(d, 0x0A, 0x96); cap_sleep_ms(50);

    /* 2. Soft reset + SDRAM init (0x97f80) */
    uint8_t z4[4] = {0};
    cap_usb_ctrl(d->usb, 0x40, 0xB0, 0, 0, z4, 4, 2000);
    cap_sleep_ms(200);
    nec_write8(d, 0x1A3, 0x05);
    cap_sleep_ms(100);

    static const uint16_t sdram1[][2] = {
        {0x00BE, 0x0606}, {0x00BC, 0x0A08}, {0x0076, 0x5023}, {0x0074, 0xAA6E},
        {0x007A, 0x0000}, {0x0078, 0x0020}, {0x007A, 0x2000}, {0x0078, 0x0004},
        {0x007A, 0x0002}, {0x0078, 0x0002}, {0x007A, 0x0B10}, {0x0078, 0x0002},
    };
    for (size_t i = 0; i < sizeof(sdram1) / sizeof(sdram1[0]); i++)
        nec_write16(d, sdram1[i][0], sdram1[i][1]);
    cap_sleep_ms(10);

    static const uint16_t sdram2[][2] = {
        {0x007A, 0x2000}, {0x0078, 0x0004}, {0x007A, 0x0000}, {0x0078, 0x0001},
        {0x007A, 0x0000}, {0x0078, 0x0001}, {0x007A, 0x0310}, {0x0078, 0x0002},
        {0x007E, 0x0000}, {0x007C, 0x014E},
    };
    for (size_t i = 0; i < sizeof(sdram2) / sizeof(sdram2[0]); i++)
        nec_write16(d, sdram2[i][0], sdram2[i][1]);
    nec_write8(d, 0x0069, 0x01);
    write_reg_table(d, sys_data, (size_t)sz, GVMCTZ_TBL_INIT_OFF);

    /* 3. DMA/TS setup & FW1 upload */
    static const uint16_t dma_init[][2] = {
        {0x0069, 0x01}, {0x0068, 0x00}, {0x0042, 0xA0}, {0x0043, 0x08},
        {0x0052, 0x00}, {0x0053, 0x00}, {0x005A, 0x80}, {0x005B, 0x00},
        {0x0062, 0x80}, {0x0063, 0x04}, {0x0066, 0x80}, {0x0067, 0x06},
        {0x006A, 0x00}, {0x006B, 0x00}, {0x00B0, 0x00}, {0x00B1, 0x00},
        {0x00B2, 0x47}, {0x01BE, 0x00}, {0x01BF, 0x00}, {0x01BC, 0xB8},
        {0x01C0, 0x10}, {0x01D5, 0x07}, {0x01C8, 0x00}, {0x01CB, 0x01},
    };
    for (size_t i = 0; i < sizeof(dma_init) / sizeof(dma_init[0]); i++)
        nec_write8(d, dma_init[i][0], (uint8_t)dma_init[i][1]);
    nec_write16(d, 0x01CE, 0x0110);
    nec_write16(d, 0x01CC, 0x5050);
    nec_write8(d, 0x01D4, 0x08);
    nec_write8(d, 0x01D5, 0x01);
    nec_write8(d, 0x01D6, 0x02);

    uint32_t padded = (GVMCTZ_FW1_LEN + 3) & ~3u;
    uint32_t words = padded >> 2;
    nec_write8(d, 0x0068, 0x02);
    nec_write8(d, 0x004A, 0x00);
    nec_write8(d, 0x0049, 0x00);
    nec_write8(d, 0x0048, 0x00);
    nec_write8(d, 0x004E, (uint8_t)((words >> 16) & 0xFF));
    nec_write8(d, 0x004D, (uint8_t)((words >> 8) & 0xFF));
    nec_write8(d, 0x004C, (uint8_t)(words & 0xFF));
    nec_write8(d, 0x0040, 0x80);
    for (uint32_t off = 0; off < GVMCTZ_FW1_LEN; off += 0x1000) {
        uint16_t chunk = (GVMCTZ_FW1_LEN - off > 0x1000) ? 0x1000 : (uint16_t)(GVMCTZ_FW1_LEN - off);
        if (nec_block_write(d, sys_data + GVMCTZ_FW1_OFF + off, chunk) < 0) {
            free(sys_data);
            return -1;
        }
    }
    for (uint32_t i = GVMCTZ_FW1_LEN; i < padded; i++)
        nec_write8(d, 0x006C, 0x00);

    /* 4. FW2 upload (0x440000) & 0xC00380 zero-clear */
    uint8_t blk128[0x80];
    for (uint32_t off = 0; off < GVMCTZ_FW2_LEN; off += 0x80) {
        memset(blk128, 0, sizeof(blk128));
        uint32_t n = (GVMCTZ_FW2_LEN - off > 0x80) ? 0x80 : (GVMCTZ_FW2_LEN - off);
        memcpy(blk128, sys_data + GVMCTZ_FW2_OFF + off, n);
        uint32_t addr = (0x440000u + off) >> 7;
        nec_write16(d, 0x004A, (uint16_t)(addr >> 16));
        nec_write16(d, 0x0048, (uint16_t)(addr & 0xFFFF));
        nec_write16(d, 0x004E, 0x0000);
        nec_write16(d, 0x004C, 0x0080);
        nec_write8(d, 0x0040, 0x02);
        nec_block_write(d, blk128, 0x80);
    }
    memset(blk128, 0, sizeof(blk128));
    for (uint32_t off = 0; off < 0x100; off += 0x80) {
        uint32_t addr = (0xC00380u + off) >> 7;
        nec_write16(d, 0x004A, (uint16_t)(addr >> 16));
        nec_write16(d, 0x0048, (uint16_t)(addr & 0xFFFF));
        nec_write16(d, 0x004E, 0x0000);
        nec_write16(d, 0x004C, 0x0080);
        nec_write8(d, 0x0040, 0x02);
        nec_block_write(d, blk128, 0x80);
    }

    /* 5. Boot NEC CPU & configure encode params */
    nec_write16(d, 0x005E, 0); nec_write16(d, 0x005C, 0);
    nec_write16(d, 0x006A, 0); nec_write16(d, 0x0068, 0);
    uint8_t v = 0;
    if (nec_read8(d, 0x01E0, &v) == 0) nec_write8(d, 0x01E0, (uint8_t)(v & 0x0F));
    nec_write8(d, 0x01E1, 0x0F); nec_write8(d, 0x01E8, 0x00);
    nec_write8(d, 0x01EC, 0x00); nec_write8(d, 0x01E6, 0x03);
    nec_write8(d, 0x0001, 0x00); nec_write8(d, 0x0000, 0x01);
    cap_sleep_ms(100);

    uint32_t br = d->cfg.bitrate_kbps ? d->cfg.bitrate_kbps : 6000;
    uint8_t br_reg = (uint8_t)(br / 100);
    if (br_reg < 15) br_reg = 15;
    if (br_reg > 150) br_reg = 150;

    static const uint16_t enc_regs[][2] = {
        {0x0005, 0x03}, {0x000B, 0x80}, {0x000C, 0x20}, {0x0007, 0x00},
        {0x000D, 0x33}, {0x000E, 0x41}, {0x000F, 0x00}, {0x01D4, 0x88},
        {0x01D5, 0x01}, {0x01D6, 0x02}, {0x001D, 0x3A}, {0x0016, 0x2A},
        {0x01F1, 0x01}, {0x01F4, 0x64}, {0x01F5, 0x00},
    };
    for (size_t i = 0; i < sizeof(enc_regs) / sizeof(enc_regs[0]); i++)
        nec_write8(d, enc_regs[i][0], (uint8_t)enc_regs[i][1]);
    nec_write8(d, 0x0006, br_reg);
    cap_sleep_ms(100);

    uint8_t r02 = 0;
    nec_read8(d, 0x0002, &r02);
    if (r02 != 0x02) {
        nec_write8(d, 0x0000, 0x02);
        for (int i = 0; i < 30; i++) {
            cap_sleep_ms(20);
            if (nec_read8(d, 0x0002, &r02) == 0 && r02 == 0x02)
                break;
        }
    }

    uint8_t st = 0;
    if (nec_read8(d, 0x005C, &st) == 0) nec_write8(d, 0x005C, st);
    nec_write8(d, 0x0000, 0x01);
    write_reg_table(d, sys_data, (size_t)sz, GVMCTZ_TBL_POST_OFF);
    free(sys_data);

    nec_write8(d, 0x011E, 0xFE);
    nec_write8(d, 0x0120, 0x10);
    uint8_t ga = 0, ge = 0;
    if (board_read8(d, 0x0A, &ga) == 0) board_write8(d, 0x0A, (uint8_t)(ga & 0x1F));
    if (board_read8(d, 0x0E, &ge) == 0) board_write8(d, 0x0E, (uint8_t)((ge & 0xFD) | 0x01));
    cap_sleep_ms(100);
    nec_write8(d, 0x01D6, 0x3F);
    return 0;
}

static int gvmctz_set_input_impl(void *impl, capiodata_input_t input)
{
    gvmctz_t *d = (gvmctz_t *)impl;
    uint8_t mux = (input == CAPIODATA_INPUT_SVIDEO) ? 0x40 : 0x04;
    nec_write8(d, 0x011D, mux);
    nec_write8(d, 0x011F, 0x0B);
    nec_write8(d, 0x0121, 0x20);
    nec_write8(d, 0x0122, 0x00);
    nec_write8(d, 0x0123, 0xC0);
    return nec_write8(d, 0x011D, mux);
}

#ifdef _WIN32
static DWORD WINAPI gvmctz_thread_fn(LPVOID arg)
#else
static void *gvmctz_thread_fn(void *arg)
#endif
{
    gvmctz_t *d = (gvmctz_t *)arg;
#ifdef CAPIODATA_HAVE_FFMPEG
    if (d->cfg.on_audio || d->cfg.on_video) {
        cap_gvmctz_decode_loop(d->usb, GVMCTZ_EP_STREAM_IN, &d->running,
                               d->cfg.on_video, d->cfg.on_audio, d->cfg.userdata);
        return 0;
    }
#endif
    uint8_t *buf = malloc(16384);
    if (!buf)
        return 0;

    while (d->running) {
        int got = 0;
        int rc = cap_usb_bulk_read(d->usb, GVMCTZ_EP_STREAM_IN, buf, 16384, &got, 500);
        if (rc == 0 && got > 0 && d->cfg.on_video) {
            capiodata_video_frame_t f;
            memset(&f, 0, sizeof(f));
            f.data[0] = buf;
            f.raw_size = (size_t)got;
            f.format = CAPIODATA_PIXFMT_MPEG2_RAW;
            f.timestamp_ns = cap_now_ns();
            d->cfg.on_video(&f, d->cfg.userdata);
        }
    }

    free(buf);
    return 0;
}

static int gvmctz_start_impl(void *impl)
{
    gvmctz_t *d = (gvmctz_t *)impl;
    if (d->running)
        return 0;

    nec_write8(d, 0x01E8, 0x00);
    nec_write8(d, 0x0000, 0x03);
    uint8_t ga = 0;
    if (board_read8(d, 0x0A, &ga) == 0)
        board_write8(d, 0x0A, (uint8_t)(ga | 0x40));

    d->running = 1;
#ifdef _WIN32
    d->thread = CreateThread(NULL, 0, gvmctz_thread_fn, d, 0, NULL);
    if (!d->thread) {
        d->running = 0;
        return -1;
    }
#else
    if (pthread_create(&d->thread, NULL, gvmctz_thread_fn, d) != 0) {
        d->running = 0;
        return -1;
    }
#endif
    d->thread_started = 1;
    return 0;
}

static void gvmctz_stop_impl(void *impl)
{
    gvmctz_t *d = (gvmctz_t *)impl;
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
    uint8_t ga = 0, r01 = 0, r1e1 = 0;
    if (board_read8(d, 0x0A, &ga) == 0) board_write8(d, 0x0A, (uint8_t)(ga & ~0x40));
    nec_write8(d, 0x0000, 0x00);
    if (nec_read8(d, 0x0001, &r01) == 0) nec_write8(d, 0x0001, (uint8_t)(r01 & 0xEE));
    nec_write8(d, 0x01EC, 0x00);
    if (nec_read8(d, 0x01E1, &r1e1) == 0) nec_write8(d, 0x01E1, (uint8_t)(r1e1 & 0xF5));
}

static void gvmctz_close_impl(void *impl)
{
    gvmctz_t *d = (gvmctz_t *)impl;
    gvmctz_stop_impl(d);
    cap_usb_close(d->usb);
    free(d);
}

static const capiodata_backend_ops_t GVMCTZ_OPS = {
    .set_input = gvmctz_set_input_impl,
    .start = gvmctz_start_impl,
    .stop = gvmctz_stop_impl,
    .close = gvmctz_close_impl,
};

void *cap_gvmctz_open(const capiodata_config_t *cfg, const capiodata_backend_ops_t **ops_out,
                      char *errbuf, size_t errbuf_len)
{
    if (!cfg->fw_sys_path || !cfg->fw_sys_path[0]) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "GV-MC/TZ requires fw_sys_path (AvFrontUSB.sys)");
        return NULL;
    }

    gvmctz_t *d = calloc(1, sizeof(*d));
    if (!d)
        return NULL;
    d->cfg = *cfg;

    d->usb = cap_usb_open_libusb(CAPIODATA_VID_IODATA, CAPIODATA_PID_GVMCTZ, 0, errbuf, errbuf_len);
    if (!d->usb) {
        free(d);
        return NULL;
    }

    if (gvmctz_load_fw(d, cfg->fw_sys_path, errbuf, errbuf_len) < 0) {
        gvmctz_close_impl(d);
        return NULL;
    }
    gvmctz_set_input_impl(d, cfg->input);

    *ops_out = &GVMCTZ_OPS;
    return d;
}
