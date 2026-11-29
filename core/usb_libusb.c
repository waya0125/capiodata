#include "internal.h"
#include <libusb-1.0/libusb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
extern int cap_winusb_set_alt(capiodata_usb_t *usb, int iface, int alt);
extern int cap_winusb_ctrl(capiodata_usb_t *usb, uint8_t bmRequestType, uint8_t bRequest,
                           uint16_t wValue, uint16_t wIndex, uint8_t *data, uint16_t len,
                           unsigned int timeout_ms);
extern int cap_winusb_bulk_read(capiodata_usb_t *usb, uint8_t ep, uint8_t *buf, int len,
                                int *transferred, unsigned int timeout_ms);
extern int cap_winusb_isoch_loop(capiodata_usb_t *usb, uint8_t ep, int packet_size,
                                 int num_packets, volatile int *running,
                                 capiodata_isoch_packet_cb_t cb, void *userdata);
extern void cap_winusb_close(capiodata_usb_t *usb);
#endif

struct capiodata_usb {
    int is_winusb;
    libusb_context *ctx;
    libusb_device_handle *handle;
    int iface;
};

capiodata_usb_t *cap_usb_open_libusb(uint16_t vid, uint16_t pid, int iface,
                                     char *errbuf, size_t errbuf_len)
{
    capiodata_usb_t *u = calloc(1, sizeof(*u));
    if (!u)
        return NULL;
    u->iface = iface;

    int rc = libusb_init(&u->ctx);
    if (rc < 0) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "libusb_init failed: %s", libusb_error_name(rc));
        free(u);
        return NULL;
    }

    u->handle = libusb_open_device_with_vid_pid(u->ctx, vid, pid);
    if (!u->handle) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "device %04x:%04x not found or permission denied", vid, pid);
        libusb_exit(u->ctx);
        free(u);
        return NULL;
    }

    rc = libusb_claim_interface(u->handle, iface);
    if (rc < 0) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "claim_interface(%d) failed: %s", iface, libusb_error_name(rc));
        libusb_close(u->handle);
        libusb_exit(u->ctx);
        free(u);
        return NULL;
    }

    return u;
}

void cap_usb_close(capiodata_usb_t *usb)
{
    if (!usb)
        return;
#ifdef _WIN32
    if (usb->is_winusb) {
        cap_winusb_close(usb);
        return;
    }
#endif
    if (usb->handle) {
        libusb_release_interface(usb->handle, usb->iface);
        libusb_close(usb->handle);
    }
    if (usb->ctx)
        libusb_exit(usb->ctx);
    free(usb);
}

int cap_usb_set_alt(capiodata_usb_t *usb, int iface, int alt)
{
#ifdef _WIN32
    if (usb->is_winusb)
        return cap_winusb_set_alt(usb, iface, alt);
#endif
    return libusb_set_interface_alt_setting(usb->handle, iface, alt);
}

int cap_usb_ctrl(capiodata_usb_t *usb, uint8_t bmRequestType, uint8_t bRequest,
                 uint16_t wValue, uint16_t wIndex, uint8_t *data, uint16_t len,
                 unsigned int timeout_ms)
{
#ifdef _WIN32
    if (usb->is_winusb)
        return cap_winusb_ctrl(usb, bmRequestType, bRequest, wValue, wIndex, data, len, timeout_ms);
#endif
    return libusb_control_transfer(usb->handle, bmRequestType, bRequest, wValue, wIndex,
                                   data, len, timeout_ms);
}

int cap_usb_bulk_read(capiodata_usb_t *usb, uint8_t ep, uint8_t *buf, int len,
                      int *transferred, unsigned int timeout_ms)
{
#ifdef _WIN32
    if (usb->is_winusb)
        return cap_winusb_bulk_read(usb, ep, buf, len, transferred, timeout_ms);
#endif
    return libusb_bulk_transfer(usb->handle, ep, buf, len, transferred, timeout_ms);
}

typedef struct {
    volatile int *running;
    int active_transfers;
    capiodata_isoch_packet_cb_t cb;
    void *userdata;
} isoch_ctx_t;

static void LIBUSB_CALL isoch_transfer_cb(struct libusb_transfer *xfr)
{
    isoch_ctx_t *ictx = (isoch_ctx_t *)xfr->user_data;

    if (xfr->status == LIBUSB_TRANSFER_COMPLETED) {
        for (int i = 0; i < xfr->num_iso_packets; i++) {
            struct libusb_iso_packet_descriptor *desc = &xfr->iso_packet_desc[i];
            if (desc->status == LIBUSB_TRANSFER_COMPLETED && desc->actual_length > 0) {
                const uint8_t *pkt = libusb_get_iso_packet_buffer_simple(xfr, (unsigned int)i);
                if (pkt && ictx->cb)
                    ictx->cb(pkt, desc->actual_length, ictx->userdata);
            }
        }
    }

    if (*ictx->running && libusb_submit_transfer(xfr) == 0)
        return;

    ictx->active_transfers--;
}

int cap_usb_isoch_loop(capiodata_usb_t *usb, uint8_t ep, int packet_size,
                       int num_packets, volatile int *running,
                       capiodata_isoch_packet_cb_t cb, void *userdata)
{
#ifdef _WIN32
    if (usb->is_winusb)
        return cap_winusb_isoch_loop(usb, ep, packet_size, num_packets, running, cb, userdata);
#endif
    enum { NUM_XFRS = 8 };
    struct libusb_transfer *xfrs[NUM_XFRS] = {0};
    uint8_t *bufs[NUM_XFRS] = {0};
    isoch_ctx_t ictx = {running, 0, cb, userdata};
    size_t buf_len = (size_t)packet_size * (size_t)num_packets;

    for (int i = 0; i < NUM_XFRS; i++) {
        bufs[i] = malloc(buf_len);
        xfrs[i] = libusb_alloc_transfer(num_packets);
        if (!bufs[i] || !xfrs[i])
            goto cleanup;
        libusb_fill_iso_transfer(xfrs[i], usb->handle, ep, bufs[i], (int)buf_len,
                                 num_packets, isoch_transfer_cb, &ictx, 1000);
        libusb_set_iso_packet_lengths(xfrs[i], (unsigned int)packet_size);
        if (libusb_submit_transfer(xfrs[i]) == 0)
            ictx.active_transfers++;
    }

    while (*running && ictx.active_transfers > 0) {
        struct timeval tv = {0, 100000};
        libusb_handle_events_timeout_completed(usb->ctx, &tv, NULL);
    }

    for (int i = 0; i < NUM_XFRS; i++) {
        if (xfrs[i])
            libusb_cancel_transfer(xfrs[i]);
    }
    while (ictx.active_transfers > 0) {
        struct timeval tv = {0, 50000};
        libusb_handle_events_timeout_completed(usb->ctx, &tv, NULL);
    }

cleanup:
    for (int i = 0; i < NUM_XFRS; i++) {
        if (xfrs[i])
            libusb_free_transfer(xfrs[i]);
        free(bufs[i]);
    }
    return 0;
}
