#!/usr/bin/env python3
"""
GV-USB2 (04bb:0532) userspace USB probe via libusb-1.0 (Linux / Windows Zadig).
Reads STK1150 bridge registers and TW9910 video decoder I2C registers without kernel driver.
"""
import argparse
import ctypes
import ctypes.util
import platform
import sys

VID = 0x04BB
PID = 0x0532
TW9910_I2C_ADDR = 0x44

LIBUSB_ENDPOINT_IN = 0x80
LIBUSB_ENDPOINT_OUT = 0x00
LIBUSB_REQUEST_TYPE_VENDOR = 0x40
LIBUSB_RECIPIENT_DEVICE = 0x00


def load_libusb():
    candidates = (
        ["libusb-1.0.dll"]
        if platform.system() == "Windows"
        else ["libusb-1.0.so.0", ctypes.util.find_library("usb-1.0")]
    )
    for name in candidates:
        if not name:
            continue
        try:
            lib = ctypes.CDLL(name)
            break
        except OSError:
            continue
    else:
        raise RuntimeError("libusb-1.0 not found")

    lib.libusb_init.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
    lib.libusb_init.restype = ctypes.c_int
    lib.libusb_exit.argtypes = [ctypes.c_void_p]
    lib.libusb_open_device_with_vid_pid.argtypes = [
        ctypes.c_void_p,
        ctypes.c_uint16,
        ctypes.c_uint16,
    ]
    lib.libusb_open_device_with_vid_pid.restype = ctypes.c_void_p
    lib.libusb_close.argtypes = [ctypes.c_void_p]
    lib.libusb_claim_interface.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.libusb_claim_interface.restype = ctypes.c_int
    lib.libusb_release_interface.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.libusb_release_interface.restype = ctypes.c_int
    lib.libusb_control_transfer.argtypes = [
        ctypes.c_void_p,
        ctypes.c_uint8,
        ctypes.c_uint8,
        ctypes.c_uint16,
        ctypes.c_uint16,
        ctypes.c_void_p,
        ctypes.c_uint16,
        ctypes.c_uint,
    ]
    lib.libusb_control_transfer.restype = ctypes.c_int
    lib.libusb_error_name.argtypes = [ctypes.c_int]
    lib.libusb_error_name.restype = ctypes.c_char_p
    return lib


class GVUSB2:
    def __init__(self):
        self.lib = load_libusb()
        self.ctx = ctypes.c_void_p()
        rc = self.lib.libusb_init(ctypes.byref(self.ctx))
        if rc < 0:
            raise RuntimeError(f"libusb_init failed: {rc}")
        self.dev = self.lib.libusb_open_device_with_vid_pid(self.ctx, VID, PID)
        if not self.dev:
            self.lib.libusb_exit(self.ctx)
            raise RuntimeError(
                f"Cannot open GV-USB2 ({VID:04x}:{PID:04x}). Check connection or permissions (sudo/udev/Zadig)."
            )
        rc = self.lib.libusb_claim_interface(self.dev, 0)
        if rc < 0:
            name = self.lib.libusb_error_name(rc).decode(errors="replace")
            self.close()
            raise RuntimeError(f"claim_interface(0) failed: {name} ({rc})")

    def close(self):
        if self.dev:
            self.lib.libusb_release_interface(self.dev, 0)
            self.lib.libusb_close(self.dev)
            self.dev = None
        if self.ctx:
            self.lib.libusb_exit(self.ctx)
            self.ctx = None

    def read_reg(self, reg: int) -> int:
        buf = (ctypes.c_uint8 * 1)()
        rc = self.lib.libusb_control_transfer(
            self.dev,
            LIBUSB_ENDPOINT_IN | LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE,
            0x00,
            0x0000,
            reg,
            buf,
            1,
            1000,
        )
        if rc < 0:
            name = self.lib.libusb_error_name(rc).decode(errors="replace")
            raise RuntimeError(f"read_reg(0x{reg:04x}) failed: {name} ({rc})")
        return buf[0]

    def write_reg(self, reg: int, val: int) -> None:
        rc = self.lib.libusb_control_transfer(
            self.dev,
            LIBUSB_ENDPOINT_OUT | LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE,
            0x01,
            val & 0xFF,
            reg,
            None,
            0,
            1000,
        )
        if rc < 0:
            name = self.lib.libusb_error_name(rc).decode(errors="replace")
            raise RuntimeError(f"write_reg(0x{reg:04x}, 0x{val:02x}) failed: {name} ({rc})")

    def i2c_read(self, addr: int, reg: int) -> int:
        self.write_reg(0x0203, (addr << 1) | 1)
        self.write_reg(0x0208, reg)
        self.write_reg(0x0200, 0x60)
        for _ in range(100):
            if self.read_reg(0x0201) & 0x01:
                return self.read_reg(0x0209)
        raise TimeoutError(f"I2C read timeout addr=0x{addr:02x} reg=0x{reg:02x}")

    def init_stk1150(self) -> None:
        # Reset GPIO and release TW9910 video decoder from reset, then configure I2C clock
        v = self.read_reg(0x0002)
        self.write_reg(0x0002, (v & ~0x08) | 0x08)
        v = self.read_reg(0x0000)
        self.write_reg(0x0000, v & 0xF7)
        import time
        time.sleep(0.02)
        self.write_reg(0x0000, (v & 0xF7) | 0x08)
        time.sleep(0.02)
        for reg, val in [
            (0x000D, 0x00), (0x000F, 0x00), (0x0018, 0x10), (0x001B, 0x0E),
            (0x001C, 0x46), (0x001A, 0x14), (0x0019, 0x00), (0x0300, 0x12),
            (0x0350, 0x41), (0x0351, 0x00), (0x0352, 0x00), (0x0353, 0x00),
            (0x0300, 0x80), (0x0018, 0x10), (0x0103, 0x00), (0x0100, 0x33),
            (0x0202, 0x08),
        ]:
            self.write_reg(reg, val)

    def enable_audio_adc(self) -> None:
        v = self.read_reg(0x0002)
        self.write_reg(0x0002, (v & ~0x30) | 0x30)
        v = self.read_reg(0x0000)
        self.write_reg(0x0000, (v & ~0x30) | 0x10)
        self.write_reg(0x0500, 0x00)
        self.write_reg(0x050C, 0x01)


def main():
    ap = argparse.ArgumentParser(description="Probe GV-USB2 (04bb:0532) over libusb")
    ap.add_argument("--init-audio", action="store_true", help="Enable CS5340 I2S audio ADC")
    args = ap.parse_args()

    dev = GVUSB2()
    try:
        print("Opened GV-USB2 (04bb:0532), claimed Interface 0.")
        dev.init_stk1150()
        print("  Initialized STK1150 GPIO & I2C clock (TW9910 reset released).")
        for reg in (0x0000, 0x0002, 0x0100, 0x0500, 0x050C):
            print(f"  STK1150 reg 0x{reg:04x} = 0x{dev.read_reg(reg):02x}")

        chip_id = dev.i2c_read(TW9910_I2C_ADDR, 0x00)
        status = dev.i2c_read(TW9910_I2C_ADDR, 0x01)
        print(f"  TW9910 (I2C 0x{TW9910_I2C_ADDR:02x}) ChipID(0x00) = 0x{chip_id:02x}")
        print(
            f"  TW9910 Status(0x01) = 0x{status:02x} "
            f"(VDLOSS={'yes' if status & 0x80 else 'no'}, "
            f"HLOCK={'yes' if status & 0x40 else 'no'}, "
            f"VLOCK={'yes' if status & 0x08 else 'no'})"
        )
        if args.init_audio:
            dev.enable_audio_adc()
            print("  Enabled audio ADC (I2S).")
    finally:
        dev.close()


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(f"ERROR: {e}", file=sys.stderr)
        sys.exit(1)
