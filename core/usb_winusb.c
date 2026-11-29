#ifdef _WIN32
#include "internal.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <winusb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Standard USB Device Interface GUID {A5DCBF10-6530-11D2-901F-00C04FB951ED} */
static const GUID GUID_DEVINTERFACE_USB_DEVICE_LOCAL = {
    0xA5DCBF10, 0x6530, 0x11D2, {0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED}
};

struct capiodata_usb_winusb {
    int is_winusb;
    HANDLE dev_handle;
    WINUSB_INTERFACE_HANDLE winusb_handle;
};

static int find_usb_device_path(uint16_t vid, uint16_t pid, char *out_path, size_t out_len)
{
    char needle[32];
    snprintf(needle, sizeof(needle), "vid_%04x&pid_%04x", vid, pid);

    HDEVINFO info = SetupDiGetClassDevsA(
        &GUID_DEVINTERFACE_USB_DEVICE_LOCAL, NULL, NULL,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (info == INVALID_HANDLE_VALUE)
        return -1;

    SP_DEVICE_INTERFACE_DATA ifdata;
    ifdata.cbSize = sizeof(ifdata);
    int found = -1;

    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(info, NULL, &GUID_DEVINTERFACE_USB_DEVICE_LOCAL, i, &ifdata); i++) {
        DWORD req_size = 0;
        SetupDiGetDeviceInterfaceDetailA(info, &ifdata, NULL, 0, &req_size, NULL);
        if (req_size == 0)
            continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_A *detail = malloc(req_size);
        if (!detail)
            continue;
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);
        if (SetupDiGetDeviceInterfaceDetailA(info, &ifdata, detail, req_size, NULL, NULL)) {
            char lower[512];
            size_t n = strlen(detail->DevicePath);
            if (n >= sizeof(lower))
                n = sizeof(lower) - 1;
            for (size_t k = 0; k < n; k++) {
                char c = detail->DevicePath[k];
                lower[k] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
            }
            lower[n] = '\0';
            if (strstr(lower, needle)) {
                snprintf(out_path, out_len, "%s", detail->DevicePath);
                found = 0;
                free(detail);
                break;
            }
        }
        free(detail);
    }

    SetupDiDestroyDeviceInfoList(info);
    return found;
}

capiodata_usb_t *cap_usb_open_winusb(uint16_t vid, uint16_t pid, char *errbuf, size_t errbuf_len)
{
    char path[512];
    if (find_usb_device_path(vid, pid, path, sizeof(path)) < 0) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "WinUSB device %04x:%04x not found (install WinUSB via Zadig)", vid, pid);
        return NULL;
    }

    struct capiodata_usb_winusb *u = calloc(1, sizeof(*u));
    if (!u)
        return NULL;
    u->is_winusb = 1;
    u->dev_handle = CreateFileA(path, GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
    if (u->dev_handle == INVALID_HANDLE_VALUE) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "CreateFile failed for %04x:%04x (err=%lu)", vid, pid, GetLastError());
        free(u);
        return NULL;
    }

    if (!WinUsb_Initialize(u->dev_handle, &u->winusb_handle)) {
        if (errbuf && errbuf_len)
            snprintf(errbuf, errbuf_len, "WinUsb_Initialize failed (err=%lu)", GetLastError());
        CloseHandle(u->dev_handle);
        free(u);
        return NULL;
    }

    return (capiodata_usb_t *)u;
}

void cap_winusb_close(capiodata_usb_t *usb)
{
    struct capiodata_usb_winusb *u = (struct capiodata_usb_winusb *)usb;
    if (u->winusb_handle)
        WinUsb_Free(u->winusb_handle);
    if (u->dev_handle && u->dev_handle != INVALID_HANDLE_VALUE)
        CloseHandle(u->dev_handle);
    free(u);
}

int cap_winusb_set_alt(capiodata_usb_t *usb, int iface, int alt)
{
    (void)iface;
    struct capiodata_usb_winusb *u = (struct capiodata_usb_winusb *)usb;
    return WinUsb_SetCurrentAlternateSetting(u->winusb_handle, (UCHAR)alt) ? 0 : -1;
}

int cap_winusb_ctrl(capiodata_usb_t *usb, uint8_t bmRequestType, uint8_t bRequest,
                    uint16_t wValue, uint16_t wIndex, uint8_t *data, uint16_t len,
                    unsigned int timeout_ms)
{
    (void)timeout_ms;
    struct capiodata_usb_winusb *u = (struct capiodata_usb_winusb *)usb;
    WINUSB_SETUP_PACKET pkt;
    pkt.RequestType = bmRequestType;
    pkt.Request = bRequest;
    pkt.Value = wValue;
    pkt.Index = wIndex;
    pkt.Length = len;
    ULONG transferred = 0;
    if (!WinUsb_ControlTransfer(u->winusb_handle, pkt, data, len, &transferred, NULL))
        return -1;
    return (int)transferred;
}

int cap_winusb_bulk_read(capiodata_usb_t *usb, uint8_t ep, uint8_t *buf, int len,
                         int *transferred, unsigned int timeout_ms)
{
    struct capiodata_usb_winusb *u = (struct capiodata_usb_winusb *)usb;
    ULONG t = timeout_ms;
    WinUsb_SetPipePolicy(u->winusb_handle, ep, PIPE_TRANSFER_TIMEOUT, sizeof(t), &t);
    ULONG got = 0;
    if (!WinUsb_ReadPipe(u->winusb_handle, ep, buf, (ULONG)len, &got, NULL))
        return -1;
    if (transferred)
        *transferred = (int)got;
    return 0;
}

int cap_winusb_isoch_loop(capiodata_usb_t *usb, uint8_t ep, int packet_size,
                          int num_packets, volatile int *running,
                          capiodata_isoch_packet_cb_t cb, void *userdata)
{
    struct capiodata_usb_winusb *u = (struct capiodata_usb_winusb *)usb;
    ULONG buf_len = (ULONG)(packet_size * num_packets);
    uint8_t *buf = malloc(buf_len);
    USBD_ISO_PACKET_DESCRIPTOR *descs = calloc((size_t)num_packets, sizeof(*descs));
    if (!buf || !descs) {
        free(buf);
        free(descs);
        return -1;
    }

    WINUSB_ISOCH_BUFFER_HANDLE iso_handle = NULL;
    if (!WinUsb_RegisterIsochBuffer(u->winusb_handle, ep, buf, buf_len, &iso_handle)) {
        free(buf);
        free(descs);
        return -1;
    }

    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    ov.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
    BOOL continue_stream = FALSE;

    while (*running) {
        ResetEvent(ov.hEvent);
        BOOL ok = WinUsb_ReadIsochPipeAsap(
            iso_handle, 0, buf_len, continue_stream,
            (ULONG)num_packets, descs, &ov);
        if (!ok && GetLastError() != ERROR_IO_PENDING) {
            continue_stream = FALSE;
            continue;
        }
        if (WaitForSingleObject(ov.hEvent, 500) == WAIT_OBJECT_0) {
            ULONG got = 0;
            if (WinUsb_GetOverlappedResult(u->winusb_handle, &ov, &got, FALSE)) {
                continue_stream = TRUE;
                for (int i = 0; i < num_packets; i++) {
                    if (descs[i].Status == 0 && descs[i].Length > 0 && cb)
                        cb(buf + descs[i].Offset, descs[i].Length, userdata);
                }
            }
        } else {
            WinUsb_AbortPipe(u->winusb_handle, ep);
            continue_stream = FALSE;
        }
    }

    CloseHandle(ov.hEvent);
    WinUsb_UnregisterIsochBuffer(iso_handle);
    free(descs);
    free(buf);
    return 0;
}
#endif
