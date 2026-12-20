# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-20
#
# Allwinner FEL flash backend.
#
# The board is expected to be in BROM FEL mode (1f3a:efe8).  The backend:
#   1. speaks the Allwinner FEL USB protocol (AWUC/AWUS, FEL version/read/
#      write/exec) to upload the eGON SPL with the T113 SRAM swap thunk;
#   2. lets SPL initialize DRAM and returns to FEL, then uploads the main
#      U-Boot uImage payload and a uEnv payload into DRAM;
#   3. patches the SPL header's fel_script_address/fel_uEnv_length fields and
#      executes U-Boot.  The prebuilt T113 U-Boot gets two runtime patches in
#      RAM: its verbose USB debug printf() is silenced (it otherwise blocks
#      EP0 enumeration on the 115200 UART) and the UMS interface class is set
#      to vendor-specific 0xff so host mass-storage drivers do not claim it;
#   4. U-Boot imports the uEnv with `bootcmd=ums 0 mmc 0` and exposes the
#      microSD card as a USB Mass Storage BOT device (1f3a:1010);
#   5. writes the whole sdcard.img with SCSI WRITE(10), optionally verifies
#      selected LBA ranges with READ(10), and ejects the LUN.

from __future__ import annotations

import ctypes
import struct
import time
from typing import Callable

from ..base import FlashBackend, FlashContext, FlashError, register_backend
from ...uboot_script import crc32
from .rockchip_maskrom import (
    Libusb,
    UsbError,
    _UsbConfigDescriptor,
    _UsbDeviceDescriptor,
    _UsbInterface,
    find_libusb_path,
)

AW_USB_VENDOR_ID = 0x1F3A
AW_USB_PRODUCT_ID = 0xEFE8  # BROM FEL
AW_UBOOT_PRODUCT_ID = 0x1010  # Allwinner U-Boot g_dnl gadget

SECTOR_SIZE = 512
MAX_USB_CHUNK = 128 * 1024

# FEL protocol framing.
AW_USB_REQUEST = struct.Struct("<8sIIHI10s")
AW_FEL_REQUEST = struct.Struct("<IIII")
AW_FEL_VERSION = 0x001
AW_FEL_1_WRITE = 0x101
AW_FEL_1_EXEC = 0x102
AW_FEL_1_READ = 0x103
AW_USB_READ = 0x11
AW_USB_WRITE = 0x12

# T113-S3 / R528 FEL SoC parameters (same as sunxi-tools soc_info.c).
T113_SOC_ID = 0x1859
T113_SPL_ADDR = 0x20000
T113_SCRATCH_ADDR = 0x21000
T113_THUNK_ADDR = 0x3A200
T113_THUNK_SIZE = 0x200
T113_SRAM_SIZE = 160 * 1024
T113_SWAP_BUFFERS = ((0x21000, 0x38000, 0x1000),)
T113_WATCHDOG_REG = 0x020500B8
T113_WATCHDOG_VALUE = 0x16AA0001

SPL_MIN_OFFSET = 0x8000

# Prebuilt T113 U-Boot runtime patches (offsets inside the legacy uImage
# payload loaded at 0x42e00000).
UBOOT_PRINTF_OFFSET = 0x4B370
UBOOT_PRINTF_ORIG_BYTES = b"\x0f\xb4\x07\xb5"  # push {r0-r3}; push {r0-r2,lr}
UBOOT_PRINTF_SILENT_BYTES = b"\x00\x20\x70\x47"  # movs r0,#0; bx lr
UBOOT_USB_DEBUG_STRINGS = (
    b"** IRQ %s usb%04x tx%04x rx%04x\n",
    b"<== Power=%02x, DevCtl=%02x, int_usb=0x%x\n",
)
# struct usb_interface_descriptor fsg_intf_desc:
# bLength=9, bDescriptorType=4, bInterfaceNumber=0, bAlternateSetting=0,
# bNumEndpoints=2, bInterfaceClass=8, bInterfaceSubClass=6, bProtocol=0x50.
UBOOT_FSG_INTF_DESC_PATTERN = bytes([9, 4, 0, 0, 2, 8, 6, 0x50])
UBOOT_UMS_VENDOR_CLASS = 0xFF
UENV_MAGIC = b"#=uEnv"

# thunks/fel-to-spl-thunk.h from sunxi-tools (69 words, 0x114 bytes).
FEL_TO_SPL_THUNK = (
    0xEA000015, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xE1A00000,
    0xE28F40E8, 0xE4940004, 0xE4941004, 0xE4946004, 0xE3560000,
    0x012FFF1E, 0xE5902000, 0xE5913000, 0xE2566004, 0xE4812004,
    0xE4803004, 0x1AFFFFF9, 0xEAFFFFF3, 0xE59F80B0, 0xE24F0044,
    0xE520D004, 0xE1A0D000, 0xE10F2000, 0xE92D4004, 0xE38220C0,
    0xE121F002, 0xEE112F10, 0xE3120004, 0x03120A01, 0x1A000013,
    0xEBFFFFE5, 0xE59F706C, 0xE1A00008, 0xE5905010, 0xE4902004,
    0xE2555004, 0xE0877002, 0x1AFFFFFB, 0xE598200C, 0xE0577082,
    0x1A00000B, 0xE59F2048, 0xE5882008, 0xEE072F9A, 0xEE102F10,
    0xE202280F, 0xE3520806, 0xCE072F95, 0xE12FFF38, 0xEA000004,
    0xE59F2028, 0xE5882008, 0xEA000002, 0xE59F2020, 0xE5882008,
    0xEBFFFFCC, 0xE8BD4004, 0xE121F002, 0xE59DD000, 0xE12FFF1E,
    0x5F0A6C39, 0x4C45462E, 0x3F3F3F2E, 0x4441422E,
)

FEL_USB_HEADER_SIZE = AW_USB_REQUEST.size
assert FEL_USB_HEADER_SIZE == 32


class FelError(FlashError):
    pass


class AllwinnerUsb:
    """Bulk endpoint wrapper shared by the FEL and UMS protocols."""

    def __init__(
        self,
        usb: "_AllwinnerLibusb",
        handle: ctypes.c_void_p,
        interface: int,
        ep_in: int,
        ep_out: int,
        info: dict,
    ) -> None:
        self.usb = usb
        self.lib = usb.lib
        self.handle = handle
        self.interface = interface
        self.ep_in = ep_in
        self.ep_out = ep_out
        self.info = info

    def close(self) -> None:
        if self.handle:
            try:
                self.lib.libusb_release_interface(self.handle, self.interface)
            except Exception:
                pass
            try:
                self.lib.libusb_close(self.handle)
            except Exception:
                pass
            self.handle = ctypes.c_void_p()

    def _bulk_transfer(
        self,
        endpoint: int,
        buf: ctypes.Array,
        length: int,
        timeout_ms: int,
    ) -> int:
        transferred = ctypes.c_int(0)
        rc = self.lib.libusb_bulk_transfer(
            self.handle,
            endpoint,
            buf,
            length,
            ctypes.byref(transferred),
            timeout_ms,
        )
        if rc != 0:
            raise UsbError(
                f"bulk transfer ep=0x{endpoint:02x} len={length} failed: rc={rc}"
            )
        return transferred.value

    def bulk_write(
        self,
        data: bytes,
        *,
        timeout_ms: int = 10000,
        chunk_size: int = MAX_USB_CHUNK,
        progress: Callable[[int, int], None] | None = None,
    ) -> None:
        if not data:
            return
        total = len(data)
        offset = 0
        while offset < total:
            chunk = min(chunk_size, total - offset)
            part = data[offset : offset + chunk]
            buf = (ctypes.c_ubyte * chunk).from_buffer_copy(part)
            sent = self._bulk_transfer(self.ep_out, buf, chunk, timeout_ms)
            if sent <= 0:
                raise UsbError("bulk write returned no progress")
            offset += sent
            if progress and (offset == total or chunk >= 64 * 1024):
                progress(offset, total)

    def bulk_read(
        self,
        size: int,
        *,
        timeout_ms: int = 10000,
        chunk_size: int = 16 * 1024,
    ) -> bytes:
        if size <= 0:
            return b""
        out = bytearray()
        while len(out) < size:
            want = min(chunk_size, size - len(out))
            buf = (ctypes.c_ubyte * want)()
            got = self._bulk_transfer(self.ep_in, buf, want, timeout_ms)
            if got <= 0:
                raise UsbError("bulk read returned no data")
            out.extend(bytes(buf[:got]))
        return bytes(out)


class _AllwinnerLibusb(Libusb):
    """Libusb wrapper with Allwinner FEL/UMS interface discovery."""

    def _open_one(
        self,
        dev: ctypes.c_void_p,
        desc: _UsbDeviceDescriptor,
        purpose: str,
    ) -> AllwinnerUsb | None:
        handle = ctypes.c_void_p()
        rc = self.lib.libusb_open(dev, ctypes.byref(handle))
        if rc != 0:
            return None
        config_ptr = ctypes.POINTER(_UsbConfigDescriptor)()
        config_loaded = False
        try:
            if self._has_auto_detach:
                try:
                    self.lib.libusb_set_auto_detach_kernel_driver(handle, 1)
                except Exception:
                    pass
            rc = self.lib.libusb_get_active_config_descriptor(
                dev, ctypes.byref(config_ptr)
            )
            if rc != 0:
                self.lib.libusb_close(handle)
                return None
            config_loaded = True
            config = config_ptr.contents
            for i in range(config.bNumInterfaces):
                iface = config.interface[i]
                for j in range(iface.num_altsetting):
                    alt = iface.altsetting[j]
                    if purpose == "ums":
                        is_mass_storage = (
                            alt.bInterfaceClass == 0x08
                            and alt.bInterfaceSubClass == 0x06
                            and alt.bInterfaceProtocol == 0x50
                        )
                        # The T113 FEL flow patches the U-Boot UMS interface
                        # class to vendor-specific (0xff) so host OS mass
                        # storage drivers do not claim it before libusb.
                        is_t113_vendor_ums = alt.bInterfaceClass == 0xFF
                        if not (is_mass_storage or is_t113_vendor_ums):
                            continue
                    ep_in = 0
                    ep_out = 0
                    for k in range(alt.bNumEndpoints):
                        ep = alt.endpoint[k]
                        # Bulk transfer type is encoded in bmAttributes[1:0]=2.
                        if (ep.bmAttributes & 0x03) != 0x02:
                            continue
                        if ep.bEndpointAddress & 0x80:
                            ep_in = ep_in or ep.bEndpointAddress
                        else:
                            ep_out = ep_out or ep.bEndpointAddress
                    if not (ep_in and ep_out):
                        continue
                    iface_num = alt.bInterfaceNumber
                    rc = self.lib.libusb_claim_interface(handle, iface_num)
                    if rc != 0:
                        continue
                    info = {
                        "vid": desc.idVendor,
                        "pid": desc.idProduct,
                        "bus": self.lib.libusb_get_bus_number(dev),
                        "address": self.lib.libusb_get_device_address(dev),
                    }
                    usb = AllwinnerUsb(
                        self, handle, iface_num, ep_in, ep_out, info
                    )
                    # Ownership of handle moved to AllwinnerUsb.
                    handle = ctypes.c_void_p()
                    return usb
            self.lib.libusb_close(handle)
            return None
        except UsbError:
            if handle:
                self.lib.libusb_close(handle)
            return None
        finally:
            if config_loaded:
                self.lib.libusb_free_config_descriptor(config_ptr)

    def open_wait(
        self,
        *,
        purpose: str,
        timeout: float,
        product_id: int | None = None,
        progress: Callable[[str], None] | None = None,
    ) -> AllwinnerUsb | None:
        deadline = time.monotonic() + max(0.0, timeout)
        while True:
            plist = ctypes.POINTER(ctypes.c_void_p)()
            count = self.lib.libusb_get_device_list(
                self._ctx, ctypes.byref(plist)
            )
            if count < 0:
                raise UsbError(f"libusb_get_device_list failed: {count}")
            try:
                for index in range(count):
                    dev = plist[index]
                    desc = _UsbDeviceDescriptor()
                    if self.lib.libusb_get_device_descriptor(
                        dev, ctypes.byref(desc)
                    ) != 0:
                        continue
                    if desc.idVendor != AW_USB_VENDOR_ID:
                        continue
                    if product_id is not None and desc.idProduct != product_id:
                        continue
                    usb = self._open_one(dev, desc, purpose)
                    if usb is not None:
                        return usb
            finally:
                self.lib.libusb_free_device_list(plist, 1)
            if time.monotonic() >= deadline:
                return None
            time.sleep(0.1)


class FelDevice:
    """Allwinner BROM FEL protocol implementation for T113-S3."""

    def __init__(self, usb: AllwinnerUsb) -> None:
        self.usb = usb
        self.icache_hacked = False
        self.soc_id = 0
        self.version = {}

    def close(self) -> None:
        self.usb.close()

    # -- AWUC/AWUS framing -------------------------------------------------
    def _send_usb_request(self, req_type: int, length: int) -> None:
        header = AW_USB_REQUEST.pack(
            b"AWUC",
            length & 0xFFFFFFFF,
            0x0C000000,
            req_type & 0xFFFF,
            length & 0xFFFFFFFF,
            b"\0" * 10,
        )
        self.usb.bulk_write(header, timeout_ms=10000)

    def _read_usb_response(self) -> None:
        resp = self.usb.bulk_read(13, timeout_ms=10000)
        if resp[:4] != b"AWUS":
            raise FelError(f"bad FEL USB response: {resp!r}")

    def _usb_write(
        self,
        data: bytes,
        progress: Callable[[int, int], None] | None = None,
    ) -> None:
        self._send_usb_request(AW_USB_WRITE, len(data))
        self.usb.bulk_write(data, timeout_ms=10000, progress=progress)
        self._read_usb_response()

    def _usb_read(self, length: int) -> bytes:
        self._send_usb_request(AW_USB_READ, length)
        data = self.usb.bulk_read(length, timeout_ms=10000)
        self._read_usb_response()
        return data

    def _fel_request(self, req_type: int, address: int, length: int) -> None:
        payload = AW_FEL_REQUEST.pack(
            req_type & 0xFFFFFFFF,
            address & 0xFFFFFFFF,
            length & 0xFFFFFFFF,
            0,
        )
        self._usb_write(payload)

    def _read_status(self) -> bytes:
        return self._usb_read(8)

    # -- FEL commands ------------------------------------------------------
    def get_version(self) -> dict:
        self._fel_request(AW_FEL_VERSION, 0, 0)
        raw = self._usb_read(32)
        self._read_status()
        if len(raw) != 32:
            raise FelError(f"short FEL version response: {len(raw)}")
        signature = raw[:8]
        soc_id_raw, unknown_0a = struct.unpack_from("<II", raw, 8)
        protocol, unknown_12, unknown_13 = struct.unpack_from("<HBB", raw, 16)
        scratchpad = struct.unpack_from("<I", raw, 20)[0]
        pad0, pad1 = struct.unpack_from("<II", raw, 24)
        soc_id = (soc_id_raw >> 8) & 0xFFFF
        self.soc_id = soc_id
        self.version = {
            "signature": signature.split(b"\0", 1)[0].decode("ascii", "replace"),
            "soc_id": soc_id,
            "soc_id_raw": soc_id_raw,
            "unknown_0a": unknown_0a,
            "protocol": protocol,
            "unknown_12": unknown_12,
            "unknown_13": unknown_13,
            "scratchpad": scratchpad & 0xFFFF,
            "pad0": pad0,
            "pad1": pad1,
        }
        return self.version

    def read_mem(self, address: int, length: int) -> bytes:
        if length == 0:
            return b""
        self._fel_request(AW_FEL_1_READ, address, length)
        data = self._usb_read(length)
        self._read_status()
        return data

    def write_mem_raw(
        self,
        address: int,
        data: bytes,
        progress: Callable[[int, int], None] | None = None,
    ) -> None:
        if not data:
            return
        self._fel_request(AW_FEL_1_WRITE, address, len(data))
        self._usb_write(data, progress=progress)
        self._read_status()

    def execute(self, address: int) -> None:
        self._fel_request(AW_FEL_1_EXEC, address, 0)
        self._read_status()

    def _disable_icache(self) -> None:
        code = struct.pack(
            "<6I",
            0xEE110F10,  # mrc p15, 0, r0, c1, c0, 0
            0xE3C00A01,  # bic r0, r0, #0x1000 (I)
            0xEE010F10,  # mcr p15, 0, r0, c1, c0, 0
            0xEE070F15,  # mcr p15, 0, r0, c7, c5, 0 (ICIALLU)
            0xF57FF06F,  # isb sy
            0xE12FFF1E,  # bx lr
        )
        self.write_mem_raw(T113_SCRATCH_ADDR, code)
        self.execute(T113_SCRATCH_ADDR)

    def write_mem(
        self,
        address: int,
        data: bytes,
        progress: Callable[[int, int], None] | None = None,
    ) -> None:
        if not self.icache_hacked:
            self._disable_icache()
            self.icache_hacked = True
        self.write_mem_raw(address, data, progress)

    def _cp_reg_opcode(
        self,
        *,
        read: bool,
        coproc: int,
        opc1: int,
        crn: int,
        crm: int,
        opc2: int,
    ) -> int:
        return (
            0xEE000000
            | ((1 if read else 0) << 20)
            | (1 << 4)
            | ((opc1 & 0x7) << 21)
            | ((crn & 0xF) << 16)
            | ((coproc & 0xF) << 8)
            | ((opc2 & 0x7) << 5)
            | (crm & 0xF)
        )

    def read_cp_reg(
        self, coproc: int, opc1: int, crn: int, crm: int, opc2: int
    ) -> int:
        opcode = self._cp_reg_opcode(
            read=True,
            coproc=coproc,
            opc1=opc1,
            crn=crn,
            crm=crm,
            opc2=opc2,
        )
        code = struct.pack("<3I", opcode, 0xE58F0000, 0xE12FFF1E)
        self.write_mem(T113_SCRATCH_ADDR, code)
        self.execute(T113_SCRATCH_ADDR)
        raw = self.read_mem(T113_SCRATCH_ADDR + 12, 4)
        return struct.unpack("<I", raw)[0]

    def write_cp_reg(
        self,
        coproc: int,
        opc1: int,
        crn: int,
        crm: int,
        opc2: int,
        value: int,
    ) -> None:
        opcode = self._cp_reg_opcode(
            read=False,
            coproc=coproc,
            opc1=opc1,
            crn=crn,
            crm=crm,
            opc2=opc2,
        )
        code = struct.pack(
            "<6I",
            0xE59F000C,
            opcode,
            0xF57FF04F,
            0xF57FF06F,
            0xE12FFF1E,
            value & 0xFFFFFFFF,
        )
        self.write_mem(T113_SCRATCH_ADDR, code)
        self.execute(T113_SCRATCH_ADDR)

    # -- MMU backup/restore (BROM FEL has MMU enabled on some SoCs) --------
    def backup_and_disable_mmu(self) -> tuple[list[int] | None, int]:
        sctlr = self.read_cp_reg(15, 0, 1, 0, 0)
        if not (sctlr & 1):
            return None, 0
        dacr = self.read_cp_reg(15, 0, 3, 0, 0)
        ttbcr = self.read_cp_reg(15, 0, 2, 0, 2)
        ttbr0 = self.read_cp_reg(15, 0, 2, 0, 0)
        if dacr != 0x55555555 or ttbcr != 0 or (ttbr0 & 0x3FFF):
            raise FelError(
                f"unexpected BROM MMU state: DACR={dacr:08x} "
                f"TTBCR={ttbcr:08x} TTBR0={ttbr0:08x}"
            )
        raw = self.read_mem(ttbr0, 16 * 1024)
        if len(raw) != 16 * 1024:
            raise FelError("short read of BROM MMU translation table")
        tt = list(struct.unpack("<4096I", raw))
        for index, entry in enumerate(tt):
            if ((entry >> 1) & 1) != 1 or ((entry >> 18) & 1) != 0:
                raise FelError("BROM MMU: not a section descriptor")
            if (entry >> 20) != index:
                raise FelError("BROM MMU: not a direct mapping")
        disable_code = struct.pack(
            "<5I",
            0xEE110F10,  # mrc p15, 0, r0, c1, c0, 0
            0xE3C00001,  # bic r0, r0, #1 (M)
            0xE3C00B06,  # bic r0, r0, #0x1800 (I/A)
            0xEE010F10,  # mcr p15, 0, r0, c1, c0, 0
            0xE12FFF1E,  # bx lr
        )
        self.write_mem(T113_SCRATCH_ADDR, disable_code)
        self.execute(T113_SCRATCH_ADDR)
        return tt, ttbr0

    def restore_and_enable_mmu(self, tt: list[int], ttbr0: int) -> None:
        # DRAM 0x40000000..0xc0000000: write-combine (normal uncached).
        for index in range(0x400, 0xC00):
            tt[index] &= ~((7 << 12) | (1 << 3) | (1 << 2))
            tt[index] |= 1 << 12
        # BROM at 0xfff00000: normal write-back cached.
        tt[0xFFF] &= ~((7 << 12) | (1 << 3) | (1 << 2))
        tt[0xFFF] |= (1 << 12) | (1 << 3) | (1 << 2)
        table = struct.pack("<4096I", *tt)
        self.write_mem(ttbr0, table)
        enable_code = struct.pack(
            "<11I",
            0xE3A00000,  # mov r0, #0
            0xEE080F17,  # mcr p15, 0, r0, c8, c7, 0 (TLBIALL)
            0xEE070F15,  # mcr p15, 0, r0, c7, c5, 0 (ICIALLU)
            0xEE070FD5,  # mcr p15, 0, r0, c7, c5, 6 (BPIALL)
            0xF57FF04F,  # dsb sy
            0xF57FF06F,  # isb sy
            0xEE110F10,  # mrc p15, 0, r0, c1, c0, 0
            0xE3800001,  # orr r0, r0, #1 (M)
            0xE3800B06,  # orr r0, r0, #0x1800 (I/A)
            0xEE010F10,  # mcr p15, 0, r0, c1, c0, 0
            0xE12FFF1E,  # bx lr
        )
        self.write_mem(T113_SCRATCH_ADDR, enable_code)
        self.execute(T113_SCRATCH_ADDR)

    # -- SPL upload --------------------------------------------------------
    @staticmethod
    def parse_spl_header(data: bytes) -> int:
        if len(data) < 32 or data[4:12] != b"eGON.BT0":
            raise FelError("SPL: eGON.BT0 header not found in U-Boot image")
        word3, word4 = struct.unpack_from("<II", data, 12)
        checksum = (2 * word3 - 0x5F0A6C39) & 0xFFFFFFFF
        spl_len = word4
        if spl_len > len(data) or (spl_len % 4) != 0 or spl_len == 0:
            raise FelError("SPL: bad length in eGON header")
        words = struct.unpack_from(f"<{spl_len // 4}I", data, 0)
        total = sum(words) & 0xFFFFFFFF
        # eGON checksum: sum of words = 2*checksum_field - seed (mod 2^32)
        expected = checksum
        if total != expected:
            raise FelError(
                f"SPL: checksum check failed (sum={total:08x} expected={expected:08x})"
            )
        return spl_len

    def write_and_execute_spl(self, loader: bytes) -> tuple[int, dict]:
        spl_len = self.parse_spl_header(loader)
        tt, ttbr0 = self.backup_and_disable_mmu()
        data = bytes(loader[:spl_len])
        cur_addr = T113_SPL_ADDR
        offset = 0
        remaining = spl_len
        limit = T113_SRAM_SIZE
        swaps = list(T113_SWAP_BUFFERS)
        for buf1, buf2, size in swaps:
            if T113_SPL_ADDR <= buf2 < T113_SPL_ADDR + limit:
                limit = buf2 - T113_SPL_ADDR
            if remaining > 0 and cur_addr < buf1:
                chunk = min(buf1 - cur_addr, remaining)
                self.write_mem(cur_addr, data[offset : offset + chunk])
                cur_addr += chunk
                offset += chunk
                remaining -= chunk
            if remaining > 0 and cur_addr == buf1:
                chunk = min(size, remaining)
                self.write_mem(buf2, data[offset : offset + chunk])
                cur_addr += chunk
                offset += chunk
                remaining -= chunk
        limit = min(limit, T113_THUNK_ADDR - T113_SPL_ADDR)
        if spl_len > limit:
            raise FelError(f"SPL: too large (need {spl_len}, have {limit})")
        if remaining > 0:
            self.write_mem(cur_addr, data[offset : offset + remaining])

        thunk_words = list(FEL_TO_SPL_THUNK)
        thunk_words.append(T113_SPL_ADDR)
        for buf1, buf2, size in swaps:
            thunk_words.extend((buf1, buf2, size))
        thunk_words.extend((0, 0, 0))
        thunk_buf = struct.pack(f"<{len(thunk_words)}I", *thunk_words)
        if len(thunk_buf) > T113_THUNK_SIZE:
            raise FelError(
                f"SPL: bad thunk size (need {len(thunk_buf)}, have {T113_THUNK_SIZE})"
            )
        self.write_mem(T113_THUNK_ADDR, thunk_buf)
        self.execute(T113_THUNK_ADDR)
        time.sleep(0.25)
        signature = self.read_mem(T113_SPL_ADDR + 4, 8)
        if signature != b"eGON.FEL":
            raise FelError(
                f"SPL execution failed, header signature={signature!r}"
            )
        if tt is not None:
            self.restore_and_enable_mmu(tt, ttbr0)
        return spl_len, {
            "spl_len": spl_len,
            "mmu": tt is not None,
            "signature": signature.decode("ascii", "replace"),
        }

    def write_and_start_uboot(
        self,
        loader: bytes,
        *,
        script_image: bytes,
        script_addr: int,
        log: Callable[[str], None] | None = None,
    ) -> dict:
        spl_len, spl_info = self.write_and_execute_spl(loader)
        main_offset = max(spl_len, SPL_MIN_OFFSET)
        if main_offset >= len(loader):
            raise FelError("U-Boot main image not found after SPL")
        uboot_entry, uboot_payload = parse_legacy_uboot_image(
            loader[main_offset:]
        )
        uboot_payload, patch_info = apply_uboot_ums_patches(uboot_payload, log)
        if log:
            log(
                f"[osa] SPL 已运行（{spl_len} B），上传 U-Boot "
                f"{len(uboot_payload)} B -> 0x{uboot_entry:08x}"
            )
        self.write_mem_raw(uboot_entry, uboot_payload)
        is_uenv = script_image.startswith(UENV_MAGIC)
        if log:
            kind = "FEL uEnv 配置" if is_uenv else "FEL 启动脚本"
            log(
                f"[osa] 上传 {kind} {len(script_image)} B "
                f"-> 0x{script_addr:08x}"
            )
        self.write_mem_raw(script_addr, script_image)
        self.pass_fel_information(
            script_addr, len(script_image) if is_uenv else 0
        )
        if log:
            log(f"[osa] 启动 U-Boot 0x{uboot_entry:08x} ...")
        self.execute(uboot_entry)
        return {
            "spl_len": spl_len,
            "uboot_entry": uboot_entry,
            "uboot_size": len(uboot_payload),
            "script_addr": script_addr,
            "uenv_len": len(script_image) if is_uenv else 0,
            "uboot_printf_patched": patch_info["printf_patched"],
            "ums_interface_class": patch_info["ums_interface_class"],
            **spl_info,
        }

    def pass_fel_information(
        self, script_addr: int, uenv_length: int = 0
    ) -> None:
        raw = self.read_mem(T113_SPL_ADDR + 0x14, 4)
        if raw[:3] != b"SPL":
            raise FelError("SPL header signature missing; cannot pass script address")
        version = raw[3]
        if version < 0x01 or version > 0x1F:
            raise FelError(f"unsupported SPL header version {version:#x}")
        self.write_mem(
            T113_SPL_ADDR + 0x18,
            struct.pack(
                "<II",
                script_addr & 0xFFFFFFFF,
                uenv_length & 0xFFFFFFFF,
            ),
        )


def parse_legacy_uboot_image(blob: bytes) -> tuple[int, bytes]:
    """Validate a U-Boot legacy uImage (IH_TYPE_FIRMWARE) and return
    (load_address, payload).  Matches sunxi-tools aw_fel_write_uboot_image()."""
    if len(blob) < 64:
        raise FelError("U-Boot legacy image header truncated")
    (
        magic,
        hcrc,
        _timestamp,
        data_size,
        load_addr,
        _entry,
        dcrc,
        os_type,
        arch,
        image_type,
        _comp,
        _name,
    ) = struct.unpack_from(">IIIIIIIBBBB32s", blob, 0)
    if magic != 0x27051956:
        raise FelError(f"U-Boot image bad magic: {magic:08x}")
    header = bytearray(blob[:64])
    struct.pack_into(">I", header, 4, 0)
    if crc32(bytes(header)) != hcrc:
        raise FelError("U-Boot image header CRC mismatch")
    if data_size > len(blob) - 64:
        raise FelError("U-Boot image payload truncated")
    payload = bytes(blob[64 : 64 + data_size])
    if crc32(payload) != dcrc:
        raise FelError("U-Boot image data CRC mismatch")
    if arch != 2:
        raise FelError(f"U-Boot image is not ARM (arch={arch})")
    if image_type != 5:
        raise FelError(f"U-Boot image is not firmware (type={image_type})")
    if load_addr == 0:
        raise FelError("U-Boot image has zero load address")
    return load_addr, payload


def apply_uboot_ums_patches(
    payload: bytes, log: Callable[[str], None] | None = None
) -> tuple[bytes, dict]:
    """Apply the runtime patches needed by the prebuilt T113 U-Boot UMS flow.

    The binary matches the expected layout only when recognized; otherwise it
    is left untouched so custom/mock loaders can still be exercised.
    """
    data = bytearray(payload)
    printf_patched = False
    if (
        len(data) >= UBOOT_PRINTF_OFFSET + len(UBOOT_PRINTF_ORIG_BYTES)
        and bytes(
            data[
                UBOOT_PRINTF_OFFSET :
                UBOOT_PRINTF_OFFSET + len(UBOOT_PRINTF_ORIG_BYTES)
            ]
        )
        == UBOOT_PRINTF_ORIG_BYTES
    ):
        data[
            UBOOT_PRINTF_OFFSET :
            UBOOT_PRINTF_OFFSET + len(UBOOT_PRINTF_SILENT_BYTES)
        ] = UBOOT_PRINTF_SILENT_BYTES
        printf_patched = True

    for marker in UBOOT_USB_DEBUG_STRINGS:
        index = data.find(marker)
        if index >= 0:
            data[index] = 0

    descriptor_offsets: list[int] = []
    start = 0
    while True:
        index = data.find(UBOOT_FSG_INTF_DESC_PATTERN, start)
        if index < 0:
            break
        descriptor_offsets.append(index)
        start = index + 1
    interface_class: int | None = None
    if len(descriptor_offsets) == 1:
        data[descriptor_offsets[0] + 5] = UBOOT_UMS_VENDOR_CLASS
        interface_class = UBOOT_UMS_VENDOR_CLASS

    if log and (printf_patched or interface_class is not None):
        parts = []
        if printf_patched:
            parts.append("静默 U-Boot printf")
        if interface_class is not None:
            parts.append(f"UMS 接口类=0x{interface_class:02x}")
        log(f"[osa] U-Boot UMS 运行时补丁已应用: {'，'.join(parts)}")
    elif log:
        log("[osa] 未识别 U-Boot 二进制布局，跳过 UMS 运行时补丁")
    return bytes(data), {
        "printf_patched": printf_patched,
        "ums_interface_class": interface_class,
    }


class UmsDevice:
    """USB Mass Storage BOT client for U-Boot's `ums 0 mmc 0`."""

    CBW_SIGN = 0x43425355
    CSW_SIGN = 0x53425355

    def __init__(self, usb: AllwinnerUsb) -> None:
        self.usb = usb
        self.tag = 1
        self.last_sense = b""

    def close(self) -> None:
        self.usb.close()

    def _next_tag(self) -> int:
        self.tag = (self.tag + 1) & 0xFFFFFFFF or 1
        return self.tag

    def _csw(self, tag: int) -> None:
        raw = self.usb.bulk_read(13, timeout_ms=10000)
        signature, csw_tag, residue, status = struct.unpack("<IIIB", raw)
        if signature != self.CSW_SIGN:
            raise UsbError(f"bad UMS CSW signature: {signature:08x}")
        if csw_tag != tag:
            raise UsbError(
                f"UMS CSW tag mismatch: {csw_tag} != {tag}"
            )
        if status != 0:
            raise UsbError(
                f"UMS SCSI command failed: status={status} residue={residue}"
            )

    def _command(
        self,
        cdb: bytes,
        *,
        data: bytes | None = None,
        data_len: int = 0,
        direction_in: bool = False,
        timeout_ms: int = 10000,
    ) -> bytes:
        if len(cdb) > 16:
            raise UsbError("SCSI CDB too long")
        if data is not None and len(data) != data_len:
            raise UsbError("UMS data length mismatch")
        tag = self._next_tag()
        flags = 0x80 if direction_in else 0x00
        cbw = struct.pack(
            "<IIIBBB",
            self.CBW_SIGN,
            tag,
            data_len,
            flags,
            0,  # LUN 0
            len(cdb),
        ) + cdb.ljust(16, b"\0")
        if len(cbw) != 31:
            raise UsbError("internal error: bad CBW size")
        self.usb.bulk_write(cbw, timeout_ms=timeout_ms)
        received = b""
        if direction_in and data_len:
            received = self.usb.bulk_read(
                data_len,
                timeout_ms=timeout_ms,
                chunk_size=128 * 1024,
            )
        elif data:
            self.usb.bulk_write(
                data,
                timeout_ms=timeout_ms,
                chunk_size=128 * 1024,
            )
        self._csw(tag)
        return received

    def test_unit_ready(self) -> None:
        self._command(b"\x00" * 6, timeout_ms=5000)

    def read_capacity(self) -> tuple[int, int]:
        raw = self._command(
            bytes([0x25]) + b"\x00" * 9,
            data_len=8,
            direction_in=True,
        )
        last_lba, block_size = struct.unpack(">II", raw)
        return last_lba + 1, block_size

    def write10(self, lba: int, data: bytes) -> None:
        if len(data) % SECTOR_SIZE:
            raise UsbError("WRITE(10) data is not sector aligned")
        blocks = len(data) // SECTOR_SIZE
        if blocks <= 0 or blocks > 0xFFFF:
            raise UsbError(f"WRITE(10) invalid block count {blocks}")
        cdb = bytearray(10)
        cdb[0] = 0x2A
        struct.pack_into(">I", cdb, 2, lba)
        struct.pack_into(">H", cdb, 7, blocks)
        self._command(
            bytes(cdb),
            data=data,
            data_len=len(data),
            timeout_ms=15000,
        )

    def read10(self, lba: int, blocks: int) -> bytes:
        if blocks <= 0 or blocks > 0xFFFF:
            raise UsbError(f"READ(10) invalid block count {blocks}")
        cdb = bytearray(10)
        cdb[0] = 0x28
        struct.pack_into(">I", cdb, 2, lba)
        struct.pack_into(">H", cdb, 7, blocks)
        return self._command(
            bytes(cdb),
            data_len=blocks * SECTOR_SIZE,
            direction_in=True,
            timeout_ms=15000,
        )

    def synchronize_cache(self) -> None:
        cdb = bytearray(10)
        cdb[0] = 0x35
        self._command(bytes(cdb), timeout_ms=10000)

    def eject(self) -> None:
        # START STOP UNIT: LoEj=1, Start=0.
        self._command(b"\x1b\x00\x00\x00\x02\x00", timeout_ms=3000)


def _resolve_loader(ctx: FlashContext) -> Path:
    loader = ctx.options.get("loader")
    if loader:
        path = ctx.resolve_path(str(loader))
    else:
        boot = str((ctx.platform.get("boot") or ""))
        candidate = ctx.root / "components" / "boot" / boot / "assets" / (
            "u-boot-sunxi-with-spl.bin"
        )
        path = candidate
    if not path.is_file():
        raise FlashError(
            "Allwinner FEL loader not found; pass --loader <u-boot-sunxi-with-spl.bin> "
            f"or configure flash.loader in the platform profile (tried {path})"
        )
    return path


def _parse_verify_ranges(ctx: FlashContext, total_sectors: int) -> list[tuple[int, int]]:
    ranges_cfg = ctx.options.get("verify_ranges")
    ranges: list[tuple[int, int]] = []
    if isinstance(ranges_cfg, list) and ranges_cfg:
        for item in ranges_cfg:
            if isinstance(item, dict):
                lba = int(item.get("lba", 0))
                sectors = int(item.get("sectors", 0))
            elif isinstance(item, (list, tuple)) and len(item) >= 2:
                lba = int(item[0])
                sectors = int(item[1])
            else:
                continue
            if sectors > 0:
                ranges.append((lba, sectors))
    elif ctx.options.get("verify_full"):
        ranges.append((0, total_sectors))
    else:
        lba = int(ctx.options.get("verify_lba", 0))
        sectors = int(ctx.options.get("verify_sectors", 2048))
        if sectors > 0:
            ranges.append((lba, sectors))
    cleaned: list[tuple[int, int]] = []
    for lba, sectors in ranges:
        if lba < 0:
            raise FlashError(f"invalid verify LBA {lba}")
        if lba >= total_sectors:
            continue
        sectors = min(sectors, total_sectors - lba)
        if sectors > 0:
            cleaned.append((lba, sectors))
    return cleaned


class AllwinnerFelBackend(FlashBackend):
    method = "allwinner-fel"
    aliases = ("fel",)
    description = (
        "Allwinner BROM FEL USB loader + U-Boot UMS direct sdcard.img flash"
    )

    def doctor(self) -> list[dict]:
        return [
            {
                "name": "libusb",
                "required": False,
                "path": find_libusb_path(),
            }
        ]

    def flash(self, ctx: FlashContext) -> dict:
        image_path = ctx.image_path
        loader_path = _resolve_loader(ctx)
        timeout = float(ctx.options.get("timeout", 10.0))
        ums_timeout = float(
            ctx.options.get("ums_timeout", max(20.0, timeout))
        )
        verify_enabled = bool(ctx.options.get("verify", True))
        reset_enabled = bool(ctx.options.get("reset", True))
        script_addr = int(str(ctx.options.get("script_addr", "0x41900000")), 0)
        expected_soc = int(str(ctx.options.get("soc_id", hex(T113_SOC_ID))), 0)
        write_chunk_sectors = int(ctx.options.get("write_chunk_sectors", 128))
        write_chunk_sectors = max(1, min(write_chunk_sectors, 4096))
        verify_chunk_sectors = int(
            ctx.options.get("verify_chunk_sectors", 128)
        )
        verify_chunk_sectors = max(1, min(verify_chunk_sectors, 4096))

        image_bytes = image_path.read_bytes()
        loader_bytes = loader_path.read_bytes()
        if not image_bytes:
            raise FlashError(f"image is empty: {image_path}")
        if not loader_bytes:
            raise FlashError(f"loader is empty: {loader_path}")
        if len(image_bytes) % SECTOR_SIZE:
            image_bytes += b"\0" * (
                SECTOR_SIZE - len(image_bytes) % SECTOR_SIZE
            )
        sectors = len(image_bytes) // SECTOR_SIZE

        bootcmd = "ums 0 mmc 0"
        if reset_enabled:
            bootcmd += "; reset"
        uenv_lines = [
            "#=uEnv",
            f"bootcmd={bootcmd}",
            "preboot=",
            "bootdelay=0",
        ]
        script_image = ("\n".join(uenv_lines) + "\n").encode("ascii")

        libusb = _AllwinnerLibusb()
        fel: FelDevice | None = None
        ums: UmsDevice | None = None
        verified = False
        soc_info: dict = {}
        verified_ranges: list[dict] = []
        ums_capacity = None
        try:
            ctx.log(
                f"[osa] 等待 Allwinner FEL 设备 "
                f"({AW_USB_VENDOR_ID:04x}:{AW_USB_PRODUCT_ID:04x}) ..."
            )
            usb = libusb.open_wait(
                purpose="fel",
                timeout=timeout,
                product_id=AW_USB_PRODUCT_ID,
            )
            if usb is None:
                raise FelError(
                    "未检测到 Allwinner FEL 设备 (1f3a:efe8)；请让板子进入 FEL"
                    "（按住 FEL/BOOT 上电，或拔掉可启动 SD 卡后复位）"
                )
            fel = FelDevice(usb)
            version = fel.get_version()
            soc_info = dict(version)
            ctx.log(
                f"[osa] FEL {version.get('signature', '?')} "
                f"soc=0x{version['soc_id']:04x} "
                f"protocol=0x{version['protocol']:04x} "
                f"scratchpad=0x{version['scratchpad']:04x}"
            )
            if version["soc_id"] != expected_soc:
                raise FelError(
                    f"不支持的 FEL SoC ID 0x{version['soc_id']:04x}，"
                    f"期望 T113-S3 0x{expected_soc:04x}（可用 --option soc_id=0x... 覆盖）"
                )
            if not (loader_path.name == "u-boot-sunxi-with-spl.bin"):
                ctx.log(f"[osa] 使用 loader {loader_path}")
            upload_info = fel.write_and_start_uboot(
                loader_bytes,
                script_image=script_image,
                script_addr=script_addr,
                log=ctx.log,
            )
            soc_info.update(upload_info)
            try:
                fel.close()
            except Exception:
                pass
            fel = None

            ctx.log("[osa] 等待 U-Boot UMS 设备 (Allwinner 1f3a:1010) ...")
            ums_usb = libusb.open_wait(
                purpose="ums",
                timeout=ums_timeout,
                product_id=AW_UBOOT_PRODUCT_ID,
            )
            if ums_usb is None:
                raise FelError(
                    "U-Boot 未枚举 USB Mass Storage 设备；请检查 U-Boot 是否"
                    "支持 `ums 0 mmc 0` 以及 USB 线是否连接"
                )
            ums = UmsDevice(ums_usb)
            ready_deadline = time.monotonic() + 5.0
            last_error: Exception | None = None
            while True:
                try:
                    ums.test_unit_ready()
                    break
                except Exception as exc:
                    last_error = exc
                    if time.monotonic() >= ready_deadline:
                        raise FelError(f"UMS 设备未就绪: {last_error}")
                    time.sleep(0.1)
            try:
                ums_capacity = ums.read_capacity()
                ctx.log(
                    f"[osa] UMS 就绪: {ums_capacity[0]} sectors x "
                    f"{ums_capacity[1]} B"
                )
            except Exception as exc:
                ctx.log(f"[osa] UMS READ CAPACITY 失败（继续）: {exc}")
            ctx.log(
                f"[osa] 写入 {image_path} -> LBA 0 ({sectors} sectors / "
                f"{len(image_bytes)} B) ..."
            )
            total_chunks = (
                sectors + write_chunk_sectors - 1
            ) // write_chunk_sectors
            last_report = -1
            for index in range(0, sectors, write_chunk_sectors):
                blocks = min(write_chunk_sectors, sectors - index)
                data = image_bytes[
                    index * SECTOR_SIZE : (index + blocks) * SECTOR_SIZE
                ]
                ums.write10(index, data)
                done_chunks = index // write_chunk_sectors + 1
                percent = done_chunks * 100 // total_chunks
                if percent != last_report and (
                    percent == 100 or percent >= last_report + 10
                ):
                    ctx.log(f"[osa] 写入进度 {percent}%")
                    last_report = percent

            try:
                ums.synchronize_cache()
            except Exception:
                pass

            if verify_enabled:
                ranges = _parse_verify_ranges(ctx, sectors)
                if ranges:
                    ctx.log("[osa] 回读校验镜像切片 ...")
                    for lba, count in ranges:
                        ctx.log(
                            f"[osa]   verify LBA {lba} sectors {count} ..."
                        )
                        remaining = count
                        current = lba
                        while remaining > 0:
                            blocks = min(verify_chunk_sectors, remaining)
                            actual = ums.read10(current, blocks)
                            expected = image_bytes[
                                current * SECTOR_SIZE :
                                (current + blocks) * SECTOR_SIZE
                            ]
                            if actual != expected:
                                for offset in range(blocks):
                                    a = actual[
                                        offset * SECTOR_SIZE :
                                        (offset + 1) * SECTOR_SIZE
                                    ]
                                    e = expected[
                                        offset * SECTOR_SIZE :
                                        (offset + 1) * SECTOR_SIZE
                                    ]
                                    if a != e:
                                        raise FlashError(
                                            "回读校验失败: LBA "
                                            f"{current + offset} 内容不一致"
                                        )
                                raise FlashError(
                                    f"回读校验失败: LBA {current} 内容不一致"
                                )
                            current += blocks
                            remaining -= blocks
                        verified_ranges.append(
                            {"lba": lba, "sectors": count}
                        )
                    verified = True
                    ctx.log("[osa] 回读校验通过")

            ctx.log("[osa] 结束 FEL 烧录，发送 UMS eject ...")
            try:
                ums.eject()
            except Exception as exc:
                ctx.log(f"[osa] UMS eject 响应异常（设备可能已复位）: {exc}")
        finally:
            if fel is not None:
                fel.close()
            if ums is not None:
                ums.close()
            libusb.close()

        return {
            "bytes": len(image_bytes),
            "sectors": sectors,
            "verified": verified,
            "verified_ranges": verified_ranges,
            "reset": reset_enabled,
            "soc_id": soc_info.get("soc_id"),
            "soc_name": "R528/T113-S3",
            "fel_protocol": soc_info.get("protocol"),
            "loader": str(loader_path),
            "uboot_entry": soc_info.get("uboot_entry"),
            "uboot_size": soc_info.get("uboot_size"),
            "ums_capacity": list(ums_capacity) if ums_capacity else None,
            "device": f"{AW_USB_VENDOR_ID:04x}:{AW_USB_PRODUCT_ID:04x}",
            "ums_device": f"{AW_USB_VENDOR_ID:04x}:{AW_UBOOT_PRODUCT_ID:04x}",
        }


register_backend(AllwinnerFelBackend())
