#!/usr/bin/env python3
"""
GV-MC/TZ (04bb:0518) userspace USB probe via libusb-1.0 (Linux / Windows Zadig WinUSB).
Extracts firmware/tables from AvFrontUSB.sys at runtime, initializes NEC uPD6115x,
and optionally starts MPEG-2 stream reception on EP 0x82 (Bulk IN).
"""
import argparse
import ctypes
import ctypes.util
import platform
import struct
import sys
import time

VID = 0x04BB
PID = 0x0518
EP_STREAM_IN = 0x82

LIBUSB_ENDPOINT_IN = 0x80
LIBUSB_ENDPOINT_OUT = 0x00
LIBUSB_REQUEST_TYPE_VENDOR = 0x40
LIBUSB_RECIPIENT_DEVICE = 0x00

# Offsets inside AvFrontUSB.sys (x64, DriverVer 10/16/2006 6.0.11.0): file_off = VMA - 0x10000
VMA_DELTA = 0x10000
FW1_VMA, FW1_LEN = 0x65F50, 0x1A8C2
FW2_VMA, FW2_LEN = 0x80820, 0x2F80
TBL_INIT_VMA = 0x649D0
TBL_POST_VMA = 0x649B0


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
    lib.libusb_bulk_transfer.argtypes = [
        ctypes.c_void_p,
        ctypes.c_uint8,
        ctypes.c_void_p,
        ctypes.c_int,
        ctypes.POINTER(ctypes.c_int),
        ctypes.c_uint,
    ]
    lib.libusb_bulk_transfer.restype = ctypes.c_int
    lib.libusb_error_name.argtypes = [ctypes.c_int]
    lib.libusb_error_name.restype = ctypes.c_char_p
    return lib


def parse_reg_table(sys_data: bytes, vma: int):
    off = vma - VMA_DELTA
    entries = []
    while True:
        reg, _, val = struct.unpack_from("<HHI", sys_data, off)
        if reg == 0:
            break
        entries.append((reg & 0xFFFC, val))
        off += 8
    return entries


class GVMCTZ:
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
                f"Cannot open GV-MC/TZ ({VID:04x}:{PID:04x}). Check connection or permissions (sudo/udev/Zadig)."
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

    def _ctrl(self, direction: int, req: int, wval: int, widx: int, data: bytes | bytearray, timeout=2000):
        buf = (ctypes.c_uint8 * len(data)).from_buffer(bytearray(data))
        rc = self.lib.libusb_control_transfer(
            self.dev,
            direction | LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE,
            req,
            wval & 0xFFFF,
            widx & 0xFFFF,
            buf,
            len(data),
            timeout,
        )
        if rc < 0:
            name = self.lib.libusb_error_name(rc).decode(errors="replace")
            raise RuntimeError(
                f"ctrl req=0x{req:02x} wVal=0x{wval:04x} wIdx=0x{widx:04x} len={len(data)} failed: {name} ({rc})"
            )
        return bytes(buf[:rc])

    def fx2_reset(self, hold: bool) -> None:
        self._ctrl(LIBUSB_ENDPOINT_OUT, 0xA0, 0xE600, 0x0000, bytes([1 if hold else 0]))

    def board_read8(self, reg: int) -> int:
        res = self._ctrl(LIBUSB_ENDPOINT_IN, 0xD1, reg, 0, b"\x00\x00\x00\x00")
        return res[2] if len(res) >= 3 else res[0]

    def board_write8(self, reg: int, val: int) -> None:
        self._ctrl(LIBUSB_ENDPOINT_OUT, 0xD2, reg, val & 0xFF, b"\x00\x00\x00\x00")

    def nec_read8(self, reg: int) -> int:
        res = self._ctrl(LIBUSB_ENDPOINT_IN, 0xB1, reg, 0, b"\x00\x00\x00\x00")
        return res[2] if len(res) >= 3 else res[0]

    def nec_write8(self, reg: int, val: int) -> None:
        self._ctrl(LIBUSB_ENDPOINT_OUT, 0xB2, reg, val & 0xFF, b"\x00\x00\x00\x00")

    def nec_write16(self, reg: int, val: int) -> None:
        self._ctrl(LIBUSB_ENDPOINT_OUT, 0xB4, reg, val & 0xFFFF, b"\x00\x00\x00\x00")

    def nec_write32(self, reg: int, val: int) -> None:
        self.nec_write16(reg + 2, (val >> 16) & 0xFFFF)
        self.nec_write16(reg, val & 0xFFFF)

    def nec_block_write(self, payload: bytes) -> None:
        self._ctrl(LIBUSB_ENDPOINT_OUT, 0xC2, 0x006C, 0x0000, payload, timeout=5000)

    def init_and_load_fw(self, sys_path: str) -> None:
        sys_data = open(sys_path, "rb").read()
        fw1 = sys_data[FW1_VMA - VMA_DELTA : FW1_VMA - VMA_DELTA + FW1_LEN]
        fw2 = sys_data[FW2_VMA - VMA_DELTA : FW2_VMA - VMA_DELTA + FW2_LEN]
        tbl_init = parse_reg_table(sys_data, TBL_INIT_VMA)
        tbl_post = parse_reg_table(sys_data, TBL_POST_VMA)

        print("1. Resetting board GPIO...")
        self.board_write8(0x0A, 0x96)
        time.sleep(0.05)
        self.board_write8(0x0E, 0x80)
        time.sleep(0.05)
        self.board_write8(0x0A, 0x92)
        time.sleep(0.05)
        self.board_write8(0x0A, 0x96)
        time.sleep(0.05)

        print("2. Soft-resetting NEC encoder (bRequest 0xB0) & writing init table...")
        self._ctrl(LIBUSB_ENDPOINT_OUT, 0xB0, 0, 0, b"\x00\x00\x00\x00")
        time.sleep(0.2)
        self.nec_write8(0x1A3, 0x05)
        time.sleep(0.1)
        for reg, val in [
            (0x00BE, 0x0606),
            (0x00BC, 0x0A08),
            (0x0076, 0x5023),
            (0x0074, 0xAA6E),
            (0x007A, 0x0000),
            (0x0078, 0x0020),
            (0x007A, 0x2000),
            (0x0078, 0x0004),
            (0x007A, 0x0002),
            (0x0078, 0x0002),
            (0x007A, 0x0B10),
            (0x0078, 0x0002),
        ]:
            self.nec_write16(reg, val)
        time.sleep(0.01)
        for reg, val in [
            (0x007A, 0x2000),
            (0x0078, 0x0004),
            (0x007A, 0x0000),
            (0x0078, 0x0001),
            (0x007A, 0x0000),
            (0x0078, 0x0001),
            (0x007A, 0x0310),
            (0x0078, 0x0002),
            (0x007E, 0x0000),
            (0x007C, 0x014E),
        ]:
            self.nec_write16(reg, val)
        self.nec_write8(0x0069, 0x01)
        for reg, val32 in tbl_init:
            self.nec_write32(reg, val32)

        print(f"3. Uploading FW1 ({len(fw1)} bytes) to 0x000000...")
        for reg, val in [
            (0x0069, 0x01), (0x0068, 0x00), (0x0042, 0xA0), (0x0043, 0x08),
            (0x0052, 0x00), (0x0053, 0x00), (0x005A, 0x80), (0x005B, 0x00),
            (0x0062, 0x80), (0x0063, 0x04), (0x0066, 0x80), (0x0067, 0x06),
            (0x006A, 0x00), (0x006B, 0x00), (0x00B0, 0x00), (0x00B1, 0x00),
            (0x00B2, 0x47), (0x01BE, 0x00), (0x01BF, 0x00), (0x01BC, 0xB8),
            (0x01C0, 0x10), (0x01D5, 0x07), (0x01C8, 0x00), (0x01CB, 0x01),
        ]:
            self.nec_write8(reg, val)
        self.nec_write16(0x1CE, 0x0110)
        self.nec_write16(0x1CC, 0x5050)
        for reg, val in [(0x1D4, 0x08), (0x1D5, 0x01), (0x1D6, 0x02)]:
            self.nec_write8(reg, val)

        padded_len = (len(fw1) + 3) & ~3
        words = padded_len >> 2
        self.nec_write8(0x0068, 0x02)
        self.nec_write8(0x004A, 0x00)
        self.nec_write8(0x0049, 0x00)
        self.nec_write8(0x0048, 0x00)
        self.nec_write8(0x004E, (words >> 16) & 0xFF)
        self.nec_write8(0x004D, (words >> 8) & 0xFF)
        self.nec_write8(0x004C, words & 0xFF)
        self.nec_write8(0x0040, 0x80)
        for off in range(0, len(fw1), 0x1000):
            self.nec_block_write(fw1[off : off + 0x1000])
        for _ in range(padded_len - len(fw1)):
            self.nec_write8(0x006C, 0x00)

        print(f"4. Uploading FW2 ({len(fw2)} bytes) to 0x440000 & clearing 0xc00380...")
        for off in range(0, len(fw2), 0x80):
            chunk = fw2[off : off + 0x80].ljust(0x80, b"\x00")
            addr = (0x440000 + off) >> 7
            self.nec_write16(0x004A, (addr >> 16) & 0xFFFF)
            self.nec_write16(0x0048, addr & 0xFFFF)
            self.nec_write16(0x004E, 0x0000)
            self.nec_write16(0x004C, 0x0080)
            self.nec_write8(0x0040, 0x02)
            self.nec_block_write(chunk)
        for off in (0, 0x80):
            addr = (0xC00380 + off) >> 7
            self.nec_write16(0x004A, (addr >> 16) & 0xFFFF)
            self.nec_write16(0x0048, addr & 0xFFFF)
            self.nec_write16(0x004E, 0x0000)
            self.nec_write16(0x004C, 0x0080)
            self.nec_write8(0x0040, 0x02)
            self.nec_block_write(b"\x00" * 0x80)

        # Clear status / DMA regs and kick NEC encoder boot (0x9af6a..0x9b126)
        for reg in (0x005E, 0x005C, 0x006A, 0x0068):
            self.nec_write16(reg, 0x0000)
        v1e0 = self.nec_read8(0x01E0)
        self.nec_write8(0x01E0, v1e0 & 0x0F)
        self.nec_write8(0x01E1, 0x0F)
        self.nec_write8(0x01E8, 0x00)
        self.nec_write8(0x01EC, 0x00)
        self.nec_write8(0x01E6, 0x03)
        self.nec_write8(0x0001, 0x00)
        _ = self.nec_read8(0x0001)

        self.nec_write8(0x0000, 0x01)
        time.sleep(0.1)
        # 0x98960: encode params (mode=3, CBR, bitrate, 48kHz audio, GOP/format)
        for reg, val in [
            (0x0005, 0x03), (0x000B, 0x80), (0x000C, 0x20),
            (0x0006, 0x3C), (0x0007, 0x00), (0x000D, 0x33),
            (0x000E, 0x41), (0x000F, 0x00), (0x01D4, 0x88),
            (0x01D5, 0x01), (0x01D6, 0x02), (0x001D, 0x3A),
            (0x0016, 0x2A), (0x01F1, 0x01), (0x01F4, 0x64),
            (0x01F5, 0x00),
        ]:
            self.nec_write8(reg, val)
        time.sleep(0.1)

        # Poll reg 0x0002 == 0x02 (firmware ready)
        r02 = self.nec_read8(0x0002)
        if r02 != 0x02:
            self.nec_write8(0x0000, 0x02)
            for _ in range(50):
                time.sleep(0.02)
                r02 = self.nec_read8(0x0002)
                if r02 == 0x02:
                    break
        print(f"5. NEC FW boot poll: reg 0x0002 = 0x{r02:02x} (expected 0x02)")

        st = self.nec_read8(0x005C)
        self.nec_write8(0x005C, st)
        self.nec_write8(0x0000, 0x01)
        for reg, val32 in tbl_post:
            self.nec_write32(reg, val32)

        # 0x9ab10: enable analog front-end & board stream path
        self.nec_write8(0x011E, 0xFE)
        self.nec_write8(0x0120, 0x10)
        self.board_write8(0x0A, self.board_read8(0x0A) & 0x1F)
        self.board_write8(0x0E, (self.board_read8(0x0E) & 0xFD) | 0x01)
        time.sleep(0.1)
        self.nec_write8(0x01D6, 0x3F)

        r11e = self.nec_read8(0x011E)
        print(f"6. Post-FW status: reg 0x011e = 0x{r11e:02x}, reg 0x0002 = 0x{self.nec_read8(0x0002):02x}")

    def probe_stream(self, packets: int = 4) -> None:
        print("Starting MPEG-2 stream gate & reading EP 0x82 (Bulk IN)...")
        self.nec_write8(0x01E8, 0x00)
        self.nec_write8(0x0000, 0x03)
        g = self.board_read8(0x0A)
        self.board_write8(0x0A, g | 0x40)

        buf = (ctypes.c_uint8 * 16384)()
        transferred = ctypes.c_int(0)
        for i in range(packets):
            rc = self.lib.libusb_bulk_transfer(
                self.dev, EP_STREAM_IN, buf, len(buf), ctypes.byref(transferred), 2000
            )
            if rc < 0:
                name = self.lib.libusb_error_name(rc).decode(errors="replace")
                print(f"  packet {i}: {name} ({rc})")
                break
            n = transferred.value
            head = bytes(buf[: min(n, 16)]).hex()
            print(f"  packet {i}: {n} bytes, head={head}")

        self.board_write8(0x0A, g & ~0x40)
        self.nec_write8(0x0000, 0x00)


def main():
    ap = argparse.ArgumentParser(description="Probe GV-MC/TZ (04bb:0518) over libusb")
    ap.add_argument("--load-fw", metavar="AvFrontUSB.sys", help="Extract & upload NEC firmware")
    ap.add_argument("--stream", action="store_true", help="Try reading bulk MPEG-2 packets on EP 0x82")
    args = ap.parse_args()

    dev = GVMCTZ()
    try:
        print("Opened GV-MC/TZ (04bb:0518), claimed Interface 0.")
        print(f"  Board reg 0x0a = 0x{dev.board_read8(0x0A):02x}, 0x0e = 0x{dev.board_read8(0x0E):02x}")
        for reg in (0x0000, 0x005C, 0x011E, 0x01D6):
            print(f"  NEC   reg 0x{reg:04x} = 0x{dev.nec_read8(reg):02x}")
        if args.load_fw:
            dev.init_and_load_fw(args.load_fw)
        if args.stream:
            dev.probe_stream()
    finally:
        dev.close()


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(f"ERROR: {e}", file=sys.stderr)
        sys.exit(1)
