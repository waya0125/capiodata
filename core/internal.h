#ifndef CAPIODATA_INTERNAL_H
#define CAPIODATA_INTERNAL_H

#include "capiodata.h"
#include <stdint.h>

typedef struct capiodata_usb capiodata_usb_t;

typedef void (*capiodata_isoch_packet_cb_t)(const uint8_t *data, size_t len, void *userdata);

/* USB transport abstraction (libusb-1.0 on Linux/Windows, WinUSB for Windows Isochronous) */
capiodata_usb_t *cap_usb_open_libusb(uint16_t vid, uint16_t pid, int iface,
                                     char *errbuf, size_t errbuf_len);
void cap_usb_close(capiodata_usb_t *usb);
int cap_usb_set_alt(capiodata_usb_t *usb, int iface, int alt);
int cap_usb_ctrl(capiodata_usb_t *usb, uint8_t bmRequestType, uint8_t bRequest,
                 uint16_t wValue, uint16_t wIndex, uint8_t *data, uint16_t len,
                 unsigned int timeout_ms);
int cap_usb_bulk_read(capiodata_usb_t *usb, uint8_t ep, uint8_t *buf, int len,
                      int *transferred, unsigned int timeout_ms);

/* Blocking Isochronous receive loop (exits when *running becomes 0) */
int cap_usb_isoch_loop(capiodata_usb_t *usb, uint8_t ep, int packet_size,
                       int num_packets, volatile int *running,
                       capiodata_isoch_packet_cb_t cb, void *userdata);

#ifdef _WIN32
capiodata_usb_t *cap_usb_open_winusb(uint16_t vid, uint16_t pid,
                                     char *errbuf, size_t errbuf_len);
#endif

/* Backend vtable */
typedef struct {
    int (*set_input)(void *impl, capiodata_input_t input);
    int (*start)(void *impl);
    void (*stop)(void *impl);
    void (*close)(void *impl);
} capiodata_backend_ops_t;

struct capiodata_ctx {
    capiodata_device_type_t type;
    const capiodata_backend_ops_t *ops;
    void *impl;
};

void *cap_gvusb2_open(const capiodata_config_t *cfg, const capiodata_backend_ops_t **ops_out,
                      char *errbuf, size_t errbuf_len);
void *cap_gvmctz_open(const capiodata_config_t *cfg, const capiodata_backend_ops_t **ops_out,
                      char *errbuf, size_t errbuf_len);

#ifdef CAPIODATA_HAVE_FFMPEG
int cap_gvmctz_decode_loop(capiodata_usb_t *usb, uint8_t ep, volatile int *running,
                           capiodata_video_cb_t on_video, capiodata_audio_cb_t on_audio,
                           void *userdata);
#endif

uint64_t cap_now_ns(void);
void cap_sleep_ms(unsigned int ms);

#endif /* CAPIODATA_INTERNAL_H */
