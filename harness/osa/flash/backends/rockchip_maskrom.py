from __future__ import annotations

import ctypes
import ctypes.util
import os
import struct
import sys
import time
from pathlib import Path
from typing import Callable


from ..base import FlashBackend, FlashContext, FlashError, register_backend

ROCKCHIP_VID = 0x2207
ROCKCHIP_MASKROM_PID = 0x110C
RKLOADER_DEFAULT = "rkloader.img"

SECTOR_SIZE = 512
WRITE_CHUNK_SECTORS = 128
WRITE_CHUNK_BYTES = WRITE_CHUNK_SECTORS * SECTOR_SIZE

CBW_SIGN = 0x43425355
CSW_SIGN = 0x53425355

OP_READ_LBA = 0x14
OP_WRITE_LBA = 0x15
OP_CHANGE_STORAGE = 0x2A
OP_READ_STORAGE = 0x2B
OP_DEVICE_RESET = 0xFF

DIRECTION_OUT = 0x00
DIRECTION_IN = 0x80

RWMETHOD_IMAGE = 0


class UsbError(FlashError):
    pass


def find_libusb_path() -> str | None:
    """Return a loadable libusb-1.0 shared library path, if available."""
    candidates: list[str] = []
    env = os.environ.get("OSA_LIBUSB")
    if env:
        candidates.append(env)
    found = ctypes.util.find_library("usb-1.0")
    if found:
        candidates.append(found)
    if sys.platform == "darwin":
        candidates.extend(
            [
                "/usr/local/opt/libusb/lib/libusb-1.0.0.dylib",
                "/usr/local/opt/libusb/lib/libusb-1.0.dylib",
                "/opt/homebrew/opt/libusb/lib/libusb-1.0.dylib",
                "/usr/local/lib/libusb-1.0.0.dylib",
                "/opt/homebrew/lib/libusb-1.0.0.dylib",
            ]
        )
    else:
        candidates.extend(["libusb-1.0.so.0", "libusb-1.0.so"])
    for candidate in candidates:
        if Path(candidate).is_absolute() and not Path(candidate).exists():
            continue
        try:
            ctypes.CDLL(candidate)
            return candidate
        except OSError:
            continue
    return None


class _UsbDeviceDescriptor(ctypes.Structure):
    _fields_ = [
        ("bLength", ctypes.c_uint8),
        ("bDescriptorType", ctypes.c_uint8),
        ("bcdUSB", ctypes.c_uint16),
        ("bDeviceClass", ctypes.c_uint8),
        ("bDeviceSubClass", ctypes.c_uint8),
        ("bDeviceProtocol", ctypes.c_uint8),
        ("bMaxPacketSize0", ctypes.c_uint8),
        ("idVendor", ctypes.c_uint16),
        ("idProduct", ctypes.c_uint16),
        ("bcdDevice", ctypes.c_uint16),
        ("iManufacturer", ctypes.c_uint8),
        ("iProduct", ctypes.c_uint8),
        ("iSerialNumber", ctypes.c_uint8),
        ("bNumConfigurations", ctypes.c_uint8),
    ]


class _EndpointDescriptor(ctypes.Structure):
    _fields_ = [
        ("bLength", ctypes.c_uint8),
        ("bDescriptorType", ctypes.c_uint8),
        ("bEndpointAddress", ctypes.c_uint8),
        ("bmAttributes", ctypes.c_uint8),
        ("wMaxPacketSize", ctypes.c_uint16),
        ("bInterval", ctypes.c_uint8),
        ("bRefresh", ctypes.c_uint8),
        ("bSynchAddress", ctypes.c_uint8),
        ("extra", ctypes.c_void_p),
        ("extra_length", ctypes.c_int),
    ]


class _InterfaceDescriptor(ctypes.Structure):
    pass


_InterfaceDescriptor._fields_ = [
    ("bLength", ctypes.c_uint8),
    ("bDescriptorType", ctypes.c_uint8),
    ("bInterfaceNumber", ctypes.c_uint8),
    ("bAlternateSetting", ctypes.c_uint8),
    ("bNumEndpoints", ctypes.c_uint8),
    ("bInterfaceClass", ctypes.c_uint8),
    ("bInterfaceSubClass", ctypes.c_uint8),
    ("bInterfaceProtocol", ctypes.c_uint8),
    ("iInterface", ctypes.c_uint8),
    ("endpoint", ctypes.POINTER(_EndpointDescriptor)),
    ("extra", ctypes.c_void_p),
    ("extra_length", ctypes.c_int),
]


class _UsbInterface(ctypes.Structure):
    pass


_UsbInterface._fields_ = [
    ("altsetting", ctypes.POINTER(_InterfaceDescriptor)),
    ("num_altsetting", ctypes.c_int),
]


class _UsbConfigDescriptor(ctypes.Structure):
    pass


_UsbConfigDescriptor._fields_ = [
    ("bLength", ctypes.c_uint8),
    ("bDescriptorType", ctypes.c_uint8),
    ("wTotalLength", ctypes.c_uint16),
    ("bNumInterfaces", ctypes.c_uint8),
    ("bConfigurationValue", ctypes.c_uint8),
    ("iConfiguration", ctypes.c_uint8),
    ("bmAttributes", ctypes.c_uint8),
    ("MaxPower", ctypes.c_uint8),
    ("interface", ctypes.POINTER(_UsbInterface)),
    ("extra", ctypes.c_void_p),
    ("extra_length", ctypes.c_int),
]


class Libusb:
    def __init__(self) -> None:
        path = find_libusb_path()
        if not path:
            raise UsbError(
                "libusb-1.0 not found; install libusb (macOS: brew install libusb, "
                "Linux: libusb-1.0-0) or set OSA_LIBUSB"
            )
        self.path = path
        self.lib = ctypes.CDLL(path)
        self._bind()
        self._ctx = ctypes.c_void_p()
        rc = self.lib.libusb_init(ctypes.byref(self._ctx))
        if rc != 0:
            raise UsbError(f"libusb_init failed: {rc}")

    def _bind(self) -> None:
        lib = self.lib
        lib.libusb_init.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
        lib.libusb_init.restype = ctypes.c_int
        lib.libusb_exit.argtypes = [ctypes.c_void_p]
        lib.libusb_exit.restype = None
        lib.libusb_get_device_list.argtypes = [
            ctypes.c_void_p,
            ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p)),
        ]
        lib.libusb_get_device_list.restype = ctypes.c_ssize_t
        lib.libusb_free_device_list.argtypes = [
            ctypes.POINTER(ctypes.c_void_p),
            ctypes.c_int,
        ]
        lib.libusb_free_device_list.restype = None
        lib.libusb_get_device_descriptor.argtypes = [
            ctypes.c_void_p,
            ctypes.POINTER(_UsbDeviceDescriptor),
        ]
        lib.libusb_get_device_descriptor.restype = ctypes.c_int
        lib.libusb_open.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
        lib.libusb_open.restype = ctypes.c_int
        lib.libusb_close.argtypes = [ctypes.c_void_p]
        lib.libusb_close.restype = None
        lib.libusb_get_active_config_descriptor.argtypes = [
            ctypes.c_void_p,
            ctypes.POINTER(ctypes.POINTER(_UsbConfigDescriptor)),
        ]
        lib.libusb_get_active_config_descriptor.restype = ctypes.c_int
        lib.libusb_free_config_descriptor.argtypes = [
            ctypes.POINTER(_UsbConfigDescriptor)
        ]
        lib.libusb_free_config_descriptor.restype = None
        lib.libusb_claim_interface.argtypes = [ctypes.c_void_p, ctypes.c_int]
        lib.libusb_claim_interface.restype = ctypes.c_int
        lib.libusb_release_interface.argtypes = [ctypes.c_void_p, ctypes.c_int]
        lib.libusb_release_interface.restype = ctypes.c_int
        lib.libusb_bulk_transfer.argtypes = [
            ctypes.c_void_p,
            ctypes.c_ubyte,
            ctypes.POINTER(ctypes.c_ubyte),
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.c_uint,
        ]
        lib.libusb_bulk_transfer.restype = ctypes.c_int
        lib.libusb_control_transfer.argtypes = [
            ctypes.c_void_p,
            ctypes.c_uint8,
            ctypes.c_uint8,
            ctypes.c_uint16,
            ctypes.c_uint16,
            ctypes.POINTER(ctypes.c_ubyte),
            ctypes.c_uint16,
            ctypes.c_uint,
        ]
        lib.libusb_control_transfer.restype = ctypes.c_int
        lib.libusb_get_bus_number.argtypes = [ctypes.c_void_p]
        lib.libusb_get_bus_number.restype = ctypes.c_uint8
        lib.libusb_get_port_number.argtypes = [ctypes.c_void_p]
        lib.libusb_get_port_number.restype = ctypes.c_uint8
        lib.libusb_get_device_address.argtypes = [ctypes.c_void_p]
        lib.libusb_get_device_address.restype = ctypes.c_uint8
        self._has_auto_detach = hasattr(lib, "libusb_set_auto_detach_kernel_driver")
        if self._has_auto_detach:
            lib.libusb_set_auto_detach_kernel_driver.argtypes = [
                ctypes.c_void_p,
                ctypes.c_int,
            ]
            lib.libusb_set_auto_detach_kernel_driver.restype = ctypes.c_int

    def close(self) -> None:
        if self._ctx:
            self.lib.libusb_exit(self._ctx)
            self._ctx = ctypes.c_void_p()

    def list_devices(self) -> list[dict]:
        plist = ctypes.POINTER(ctypes.c_void_p)()
        count = self.lib.libusb_get_device_list(
            self._ctx, ctypes.byref(plist)
        )
        if count < 0:
            raise UsbError(f"libusb_get_device_list failed: {count}")
        devices: list[dict] = []
        try:
            for index in range(count):
                dev = plist[index]
                desc = _UsbDeviceDescriptor()
                if self.lib.libusb_get_device_descriptor(
                    dev, ctypes.byref(desc)
                ) != 0:
                    continue
                devices.append(
                    {
                        "vid": desc.idVendor,
                        "pid": desc.idProduct,
                        "bcdUSB": desc.bcdUSB,
                        "loader": bool(desc.bcdUSB & 1),
                        "bus": self.lib.libusb_get_bus_number(dev),
                        "port": self.lib.libusb_get_port_number(dev),
                        "address": self.lib.libusb_get_device_address(dev),
                    }
                )
        finally:
            self.lib.libusb_free_device_list(plist, 1)
        return devices

    def open_rockchip(
        self,
        *,
        loader_mode: bool,
        timeout: float,
        progress: Callable[[str], None] | None = None,
    ) -> "RockchipUsb | None":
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
                    if (
                        desc.idVendor != ROCKCHIP_VID
                        or desc.idProduct != ROCKCHIP_MASKROM_PID
                    ):
                        continue
                    if (
                        loader_mode is not None
                        and bool(desc.bcdUSB & 1) != loader_mode
                    ):
                        continue
                    handle = ctypes.c_void_p()
                    rc = self.lib.libusb_open(dev, ctypes.byref(handle))
                    if rc != 0:
                        continue
                    try:
                        usb = self._prepare_handle(
                            handle,
                            dev,
                            desc.idVendor,
                            desc.idProduct,
                            desc.bcdUSB,
                            self.lib.libusb_get_bus_number(dev),
                            self.lib.libusb_get_port_number(dev),
                            self.lib.libusb_get_device_address(dev),
                        )
                    except UsbError:
                        self.lib.libusb_close(handle)
                        continue
                    return usb
            finally:
                self.lib.libusb_free_device_list(plist, 1)
            if time.monotonic() >= deadline:
                return None
            time.sleep(0.1)

    def _prepare_handle(
        self,
        handle: ctypes.c_void_p,
        dev: ctypes.c_void_p,
        vid: int,
        pid: int,
        bcd_usb: int,
        bus: int,
        port: int,
        address: int,
    ) -> "RockchipUsb":
        if self._has_auto_detach:
            try:
                self.lib.libusb_set_auto_detach_kernel_driver(handle, 1)
            except Exception:
                pass
        config_ptr = ctypes.POINTER(_UsbConfigDescriptor)()
        rc = self.lib.libusb_get_active_config_descriptor(
            dev, ctypes.byref(config_ptr)
        )
        if rc != 0:
            raise UsbError(f"get active config descriptor failed: {rc}")
        try:
            config = config_ptr.contents
            for i in range(config.bNumInterfaces):
                iface = config.interface[i]
                for j in range(iface.num_altsetting):
                    alt = iface.altsetting[j]
                    if (
                        alt.bInterfaceClass != 0xFF
                        or alt.bInterfaceSubClass != 6
                        or alt.bInterfaceProtocol != 5
                    ):
                        continue
                    ep_in = 0
                    ep_out = 0
                    for k in range(alt.bNumEndpoints):
                        ep = alt.endpoint[k]
                        if ep.bEndpointAddress & 0x80:
                            ep_in = ep_in or ep.bEndpointAddress
                        else:
                            ep_out = ep_out or ep.bEndpointAddress
                    if ep_in and ep_out:
                        iface_num = alt.bInterfaceNumber
                        rc = self.lib.libusb_claim_interface(handle, iface_num)
                        if rc != 0:
                            raise UsbError(f"claim interface {iface_num} failed: {rc}")
                        return RockchipUsb(
                            self,
                            handle,
                            iface_num,
                            ep_in,
                            ep_out,
                            {
                                "vid": vid,
                                "pid": pid,
                                "bcdUSB": bcd_usb,
                                "loader": bool(bcd_usb & 1),
                                "bus": bus,
                                "port": port,
                                "address": address,
                            },
                        )
            raise UsbError("Rockchip interface (ff/06/05) not found")
        finally:
            self.lib.libusb_free_config_descriptor(config_ptr)


class RockchipUsb:
    def __init__(
        self,
        usb: Libusb,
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
        self._tag = int.from_bytes(os.urandom(4), "little") or 1

    def close(self) -> None:
        if self.handle:
            try:
                self.lib.libusb_release_interface(self.handle, self.interface)
            except Exception:
                pass
            self.lib.libusb_close(self.handle)
            self.handle = ctypes.c_void_p()

    def _next_tag(self) -> int:
        self._tag = (self._tag + 1) & 0xFFFFFFFF or 1
        return self._tag

    def _bulk_write(self, data: bytes, timeout_ms: int = 0) -> None:
        if not data:
            return
        buf = (ctypes.c_ubyte * len(data)).from_buffer_copy(data)
        transferred = ctypes.c_int(0)
        rc = self.lib.libusb_bulk_transfer(
            self.handle,
            self.ep_out,
            buf,
            len(data),
            ctypes.byref(transferred),
            timeout_ms,
        )
        if rc != 0:
            raise UsbError(f"bulk write failed: rc={rc}")
        if transferred.value != len(data):
            raise UsbError(
                f"bulk write short: {transferred.value}/{len(data)}"
            )

    def _bulk_read(
        self, size: int, timeout_ms: int = 0, allow_short: bool = False
    ) -> bytes:
        buf = (ctypes.c_ubyte * max(size, 1))()
        transferred = ctypes.c_int(0)
        rc = self.lib.libusb_bulk_transfer(
            self.handle,
            self.ep_in,
            buf,
            size,
            ctypes.byref(transferred),
            timeout_ms,
        )
        if rc != 0:
            raise UsbError(f"bulk read failed: rc={rc}")
        n = transferred.value
        if not allow_short and n != size:
            raise UsbError(f"bulk read short: {n}/{size}")
        if n <= 0:
            raise UsbError("bulk read returned no data")
        return bytes(buf[:n])

    def _control_out(
        self, request: int, data: bytes, timeout_ms: int = 0
    ) -> int:
        if data:
            buf = (ctypes.c_ubyte * len(data)).from_buffer_copy(data)
            ptr = buf
        else:
            ptr = None
        return self.lib.libusb_control_transfer(
            self.handle,
            0x40,
            0x0C,
            0,
            request,
            ptr,
            len(data),
            timeout_ms,
        )

    def _cbw(
        self,
        opcode: int,
        *,
        flags: int,
        cbwcb_len: int,
        transfer_len: int,
        address: int = 0,
        length: int = 0,
        subcode: int = 0,
    ) -> int:
        tag = self._next_tag()
        body = bytearray(16)
        body[0] = opcode
        body[1] = subcode & 0xFF
        # Rockchip's CBWCB uses big-endian dwAddress/usLength
        # (rkdeveloptool's EndianU32_LtoB/EndianU16_LtoB always swap).
        struct.pack_into(">I", body, 2, address & 0xFFFFFFFF)
        struct.pack_into(">H", body, 7, length & 0xFFFF)
        cbw = (
            struct.pack(
                "<IIIBBB",
                CBW_SIGN,
                tag,
                transfer_len & 0xFFFFFFFF,
                flags,
                0,
                cbwcb_len,
            )
            + bytes(body)
        )
        self._bulk_write(cbw, timeout_ms=0)
        return tag

    def _read_csw(self, tag: int, timeout_ms: int = 0) -> tuple[int, int]:
        raw = self._bulk_read(13, timeout_ms=timeout_ms)
        if len(raw) != 13:
            raise UsbError(f"short CSW: {len(raw)}")
        sig, ctag, residue, status = struct.unpack("<IIIB", raw)
        if sig != CSW_SIGN or ctag != tag:
            raise UsbError(
                f"invalid CSW: sig=0x{sig:08x} tag=0x{ctag:08x} "
                f"expected=0x{tag:08x}"
            )
        return residue, status

    def _csw_ok(self, tag: int, timeout_ms: int = 0) -> int:
        residue, status = self._read_csw(tag, timeout_ms=timeout_ms)
        if status != 0:
            raise UsbError(f"device command failed (status={status})")
        return residue

    def download_loader(
        self, loader: bytes, progress: Callable[[str], None] | None = None
    ) -> None:
        entries_471, entries_472 = parse_rk_boot(loader)
        for request, entries in ((0x0471, entries_471), (0x0472, entries_472)):
            for entry in entries:
                data = entry["data"]
                if not data:
                    continue
                if progress:
                    progress(f"[osa] 下载 loader 条目 {entry['name']} ({len(data)} B)")
                self._vendor_request(request, data)
                delay = entry["delay"]
                if delay:
                    time.sleep(delay / 1000.0)
        time.sleep(1.0)

    def _vendor_request(self, request: int, data: bytes) -> None:
        payload = bytearray(data)
        pend_packet = False
        size = len(payload)
        mod = size % 4096
        if mod == 4095:
            payload.append(0)
            size += 1
        elif mod == 4094:
            pend_packet = True
        crc = crc_ccitt(bytes(payload[:size]))
        payload.extend([(crc >> 8) & 0xFF, crc & 0xFF])
        offset = 0
        while offset < len(payload):
            chunk = bytes(payload[offset : offset + 4096])
            ret = self._control_out(request, chunk)
            if ret != len(chunk):
                raise UsbError(
                    f"vendor request 0x{request:04x} failed: rc={ret}"
                )
            offset += len(chunk)
        if pend_packet:
            ret = self._control_out(request, b"\x00")
            if ret < 0:
                raise UsbError(
                    f"vendor request 0x{request:04x} padding failed: rc={ret}"
                )

    def read_lba(self, lba: int, count: int, subcode: int = RWMETHOD_IMAGE) -> bytes:
        total = count * SECTOR_SIZE
        tag = self._cbw(
            OP_READ_LBA,
            flags=DIRECTION_IN,
            cbwcb_len=0x0A,
            transfer_len=total,
            address=lba,
            length=count,
            subcode=subcode,
        )
        data = self._bulk_read(total, timeout_ms=0)
        self._csw_ok(tag, timeout_ms=0)
        return data

    def write_lba(
        self, lba: int, data: bytes, subcode: int = RWMETHOD_IMAGE
    ) -> None:
        if len(data) % SECTOR_SIZE != 0:
            raise UsbError("write_lba data is not sector aligned")
        count = len(data) // SECTOR_SIZE
        tag = self._cbw(
            OP_WRITE_LBA,
            flags=DIRECTION_OUT,
            cbwcb_len=0x0A,
            transfer_len=len(data),
            address=lba,
            length=count,
            subcode=subcode,
        )
        self._bulk_write(data, timeout_ms=0)
        self._csw_ok(tag, timeout_ms=0)

    def read_storage(self) -> int | None:
        tag = self._cbw(
            OP_READ_STORAGE,
            flags=DIRECTION_IN,
            cbwcb_len=0x06,
            transfer_len=4,
        )
        raw = self._bulk_read(4, timeout_ms=3000, allow_short=True)
        if len(raw) < 4:
            raise UsbError("short storage response")
        self._csw_ok(tag, timeout_ms=0)
        bits = struct.unpack("<I", raw[:4])[0]
        if bits == 0:
            return None
        return (bits & -bits).bit_length() - 1

    def reset(self, subcode: int = 0) -> None:
        tag = self._cbw(
            OP_DEVICE_RESET,
            flags=DIRECTION_OUT,
            cbwcb_len=0x06,
            transfer_len=0,
            subcode=subcode,
        )
        try:
            self._csw_ok(tag, timeout_ms=2000)
        except UsbError:
            # A reset can disconnect the device before the CSW arrives.
            pass


def crc_ccitt(data: bytes) -> int:
    """Rockchip usbplug CRC-CCITT (poly 0x1021, init 0xffff)."""
    crc = 0xFFFF
    for ch in data:
        for bit in range(7, -1, -1):
            if crc & 0x8000:
                crc = ((crc << 1) & 0xFFFF) ^ 0x1021
            else:
                crc = (crc << 1) & 0xFFFF
            if ch & (1 << bit):
                crc ^= 0x1021
    return crc & 0xFFFF


def parse_rk_boot(blob: bytes) -> tuple[list[dict], list[dict]]:
    """Parse a legacy RKBOOT loader image (BOOT magic, entries 471/472)."""
    if len(blob) < 102 or blob[:4] != b"BOOT":
        raise UsbError("invalid Rockchip loader image (missing BOOT header)")
    header_size = struct.unpack_from("<H", blob, 4)[0]
    if header_size < 102 or header_size > len(blob):
        raise UsbError("invalid Rockchip loader header size")
    count_471 = blob[25]
    offset_471 = struct.unpack_from("<I", blob, 26)[0]
    size_471 = blob[30] or 57
    count_472 = blob[31]
    offset_472 = struct.unpack_from("<I", blob, 32)[0]
    size_472 = blob[36] or 57

    def parse_entries(count: int, offset: int, entry_size: int) -> list[dict]:
        entries: list[dict] = []
        for index in range(count):
            base = offset + index * entry_size
            if base + 57 > len(blob):
                raise UsbError("truncated Rockchip loader entry table")
            name_raw = blob[base + 5 : base + 45]
            name = (
                name_raw.decode("utf-16-le", errors="ignore")
                .split("\x00", 1)[0]
            )
            data_offset, data_size, delay = struct.unpack_from(
                "<III", blob, base + 45
            )
            if data_offset + data_size > len(blob):
                raise UsbError("truncated Rockchip loader entry data")
            entries.append(
                {
                    "name": name,
                    "data": blob[data_offset : data_offset + data_size],
                    "delay": delay,
                }
            )
        return entries

    return (
        parse_entries(count_471, offset_471, size_471),
        parse_entries(count_472, offset_472, size_472),
    )




def _resolve_loader(ctx: FlashContext) -> Path:
    explicit = ctx.options.get("loader")
    if explicit:
        path = ctx.resolve_path(str(explicit))
        if not path.is_file():
            raise FlashError(f"loader not found: {path}")
        return path
    boot = ctx.platform.get("boot")
    if boot:
        candidates = [
            ctx.root / "components" / "boot" / str(boot) / "assets" / RKLOADER_DEFAULT,
            ctx.root / "components" / "boot" / str(boot) / "assets" / "rkloader.bin",
            ctx.root / "components" / "boot" / str(boot) / "assets" / "download.bin",
        ]
        for path in candidates:
            if path.is_file():
                return path
    raise FlashError(
        "flash loader not found; pass --loader <rkloader.img> or configure "
        f"flash.loader in the platform profile (expected {RKLOADER_DEFAULT})"
    )


class RockchipMaskromBackend(FlashBackend):
    method = "rockchip-maskrom"
    aliases = ("rockchip-usb", "rockchip")
    description = "Rockchip USB Maskrom/Loader (rkdeveloptool protocol via libusb)"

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
        verify_enabled = bool(ctx.options.get("verify", True))
        reset_enabled = bool(ctx.options.get("reset", True))
        verify_lba = int(ctx.options.get("verify_lba", 1088))
        verify_sectors = int(ctx.options.get("verify_sectors", 16))

        image_bytes = image_path.read_bytes()
        loader_bytes = loader_path.read_bytes()
        if not image_bytes:
            raise FlashError(f"image is empty: {image_path}")
        parse_rk_boot(loader_bytes)

        libusb = Libusb()
        device: RockchipUsb | None = None
        storage: int | None = None
        verified = False
        try:
            device = libusb.open_rockchip(
                loader_mode=True, timeout=0.2, progress=ctx.log
            )
            if device is not None:
                ctx.log("[osa] 检测到已处于 Loader 模式，跳过 loader 下载")
            if device is None:
                ctx.log(
                    "[osa] 等待 Rockchip Maskrom 设备 "
                    f"({ROCKCHIP_VID:04x}:{ROCKCHIP_MASKROM_PID:04x}) ..."
                )
                device = libusb.open_rockchip(
                    loader_mode=False, timeout=timeout, progress=ctx.log
                )
            if device is None:
                raise UsbError(
                    "未检测到 Rockchip Maskrom/Loader 设备 (2207:110c)；"
                    "请确认已进入 Maskrom（注意 USB-TTL VCC 反供电问题）"
                )
            if device.info.get("loader") is False:
                ctx.log(
                    f"[osa] 已连接 Maskrom，下载 loader {loader_path.name} "
                    f"({len(loader_bytes)} B) ..."
                )
                device.download_loader(loader_bytes, progress=ctx.log)
                device.close()
                device = None
                ctx.log("[osa] 等待 Loader 模式重新枚举 ...")
                deadline = time.monotonic() + max(timeout, 10.0)
                while device is None and time.monotonic() < deadline:
                    candidate = libusb.open_rockchip(
                        loader_mode=None, timeout=0.2, progress=None
                    )
                    if candidate is None:
                        time.sleep(0.1)
                        continue
                    try:
                        candidate.read_storage()
                        device = candidate
                    except UsbError:
                        candidate.close()
                        time.sleep(0.1)
                if device is None:
                    raise UsbError("loader 下载后未发现可用 Loader 设备")
            else:
                ctx.log("[osa] 使用已枚举的 Loader 模式设备")

            try:
                storage = device.read_storage()
                if storage is not None:
                    ctx.log(f"[osa] Loader 就绪，storage={storage}")
            except UsbError:
                storage = None

            sectors = (len(image_bytes) + SECTOR_SIZE - 1) // SECTOR_SIZE
            if len(image_bytes) % SECTOR_SIZE:
                image_bytes += b"\x00" * (
                    sectors * SECTOR_SIZE - len(image_bytes)
                )
            ctx.log(
                f"[osa] 写入 {image_path} -> LBA 0 ({sectors} sectors / "
                f"{len(image_bytes)} B) ..."
            )
            total_chunks = (
                sectors + WRITE_CHUNK_SECTORS - 1
            ) // WRITE_CHUNK_SECTORS
            last_report = -1
            for index in range(total_chunks):
                lba = index * WRITE_CHUNK_SECTORS
                chunk = image_bytes[
                    lba * SECTOR_SIZE : (lba + WRITE_CHUNK_SECTORS) * SECTOR_SIZE
                ]
                device.write_lba(lba, chunk)
                percent = (index + 1) * 100 // total_chunks
                if percent != last_report and (
                    percent == 100 or percent >= last_report + 10
                ):
                    ctx.log(f"[osa] 写入进度 {percent}%")
                    last_report = percent

            if verify_enabled and verify_sectors > 0:
                expected = image_bytes[
                    verify_lba * SECTOR_SIZE :
                    (verify_lba + verify_sectors) * SECTOR_SIZE
                ]
                ctx.log("[osa] 回读校验 U-Boot 分区切片 ...")
                actual = device.read_lba(verify_lba, verify_sectors)
                if actual != expected:
                    raise UsbError("U-Boot 回读校验失败：镜像内容不一致")
                verified = True
                ctx.log("[osa] U-Boot 回读校验通过")

            if reset_enabled:
                ctx.log("[osa] 复位设备 ...")
                device.reset(0)
        finally:
            if device is not None:
                device.close()
            libusb.close()

        return {
            "bytes": len(image_bytes),
            "sectors": sectors,
            "verified": verified,
            "reset": reset_enabled,
            "storage": storage,
            "device": f"{ROCKCHIP_VID:04x}:{ROCKCHIP_MASKROM_PID:04x}",
        }


register_backend(RockchipMaskromBackend())
