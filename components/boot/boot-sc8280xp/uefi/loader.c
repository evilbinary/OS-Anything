/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * BOOTAA64.EFI for SC8280XP / MateBook E Go (gaokun3).
 *
 * Responsibilities:
 *   1. reserve the fixed kernel window at 0xF1000000 before any pool data
 *      can occupy it,
 *   2. query GOP (using the 0xC6200000 fallback when FrameBufferBase is 0),
 *   3. read /kernel.elf from the ESP SimpleFileSystem volume and load its
 *      PT_LOAD segments,
 *   4. copy the final UEFI memory map into the loader block, exit Boot
 *      Services, flush the loaded image to PoC and branch to the kernel with
 *      MMU/caches off and x0 = &sc8280xp_boot_desc_t.
 *
 * No firmware services are called after ExitBootServices().
 */

#include "efi.h"
#include "boot_desc.h"

#define MAX_KERNEL_FILE (64ULL * 1024ULL * 1024ULL)
#define LOADER_MMAP_CAPACITY 32768u

/* SC8280XP APSS watchdog (qcom,kpss-wdt): SBL/UEFI can leave it armed.
 * Left running, it resets the whole tablet about ten seconds into the
 * kernel boot (observed right after the WCN6855 reset).  Disable it while
 * UEFI still identity-maps the always-on MMIO block.  Layout from
 * drivers/watchdog/qcom-wdt.c (kpss): RST 0x04, EN 0x08. */
#define SC8280XP_APSS_WDT_BASE 0x17C10000ULL

typedef EFI_STATUS(EFIAPI *efi_set_watchdog_timer_t)(
    UINTN Timeout, UINT64 WatchdogCode, UINTN DataSize,
    CHAR16 *WatchdogData);

static void efi_disable_apss_watchdog(void) {
    volatile UINT32 *wdt =
        (volatile UINT32 *)(UINTN)SC8280XP_APSS_WDT_BASE;
    wdt[2] = 0; /* WDT_EN: disable */
    wdt[1] = 1; /* WDT_RST: clear/pet */
    __asm__ volatile("dsb sy" ::: "memory");
}

typedef struct {
    sc8280xp_boot_desc_t desc;
    UINT8 mmap[LOADER_MMAP_CAPACITY] __attribute__((aligned(16)));
} loader_block_t;

static loader_block_t g_block __attribute__((aligned(4096)));

static EFI_SYSTEM_TABLE *g_st;
static EFI_BOOT_SERVICES *g_bs;

/* PE/COFF targets reference _fltused when FP helpers are emitted. */
int _fltused = 0;

static UINT16 rd16(const UINT8 *p) {
    return (UINT16)((UINT16)p[0] | ((UINT16)p[1] << 8));
}

static UINT32 rd32(const UINT8 *p) {
    return (UINT32)p[0] | ((UINT32)p[1] << 8) | ((UINT32)p[2] << 16) |
           ((UINT32)p[3] << 24);
}

static UINT64 rd64(const UINT8 *p) {
    return (UINT64)rd32(p) | ((UINT64)rd32(p + 4) << 32);
}

static void copy_bytes(void *dst, const void *src, UINTN n) {
    UINT8 *d = (UINT8 *)dst;
    const UINT8 *s = (const UINT8 *)src;
    while (n--) {
        *d++ = *s++;
    }
}

static void zero_bytes(void *dst, UINTN n) {
    UINT8 *d = (UINT8 *)dst;
    while (n--) {
        *d++ = 0;
    }
}

static int guid_eq(const EFI_GUID *a, const EFI_GUID *b) {
    const UINT8 *x = (const UINT8 *)a;
    const UINT8 *y = (const UINT8 *)b;
    for (int i = 0; i < 16; i++) {
        if (x[i] != y[i]) {
            return 0;
        }
    }
    return 1;
}

static void efi_puts(const CHAR16 *s) {
    if (g_st && g_st->ConOut && g_st->ConOut->OutputString && s) {
        g_st->ConOut->OutputString(g_st->ConOut, (CHAR16 *)s);
    }
}

static void efi_puthex(UINT64 v) {
    static const CHAR16 hex[] = u"0123456789ABCDEF";
    CHAR16 buf[19];
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 16; i++) {
        buf[2 + i] = hex[(v >> (60 - i * 4)) & 0xF];
    }
    buf[18] = 0;
    efi_puts(buf);
}

static void efi_putdec(UINT64 v) {
    CHAR16 buf[24];
    int i = 23;
    buf[i] = 0;
    if (v == 0) {
        buf[--i] = '0';
    } else {
        while (v > 0 && i > 0) {
            buf[--i] = (CHAR16)('0' + (v % 10));
            v /= 10;
        }
    }
    efi_puts(&buf[i]);
}

static void efi_print_status(EFI_STATUS st) {
    efi_puts(u" status=");
    efi_puthex(st);
}

static void dcache_clean_range(UINT64 start, UINT64 end) {
    UINT64 p = start & ~63ULL;
    for (; p < end; p += 64) {
        __asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void icache_invalidate_all(void) {
    __asm__ volatile("dsb sy\nic iallu\ndsb sy\nisb" ::: "memory");
}

static void __attribute__((noreturn)) jump_no_mmu(UINT64 entry, UINT64 desc) {
    register UINT64 x0 __asm__("x0") = desc;
    register UINT64 x1 __asm__("x1") = entry;
    __asm__ volatile(
        "msr daifset, #0xf\n"
        "mrs x2, sctlr_el1\n"
        "bic x2, x2, #1\n"
        "bic x2, x2, #(1 << 2)\n"
        "bic x2, x2, #(1 << 12)\n"
        "msr sctlr_el1, x2\n"
        "isb\n"
        "dsb sy\n"
        "br x1\n"
        : "+r"(x0), "+r"(x1)
        :
        : "x2", "memory");
    for (;;) {
        __asm__ volatile("wfi");
    }
}

static EFI_STATUS reserve_kernel_window(UINT64 *size_out) {
    static const UINT64 sizes[] = {
        SC8280XP_KERNEL_RESERVE, 0x02000000ULL, 0x01000000ULL,
        0x00800000ULL, 0x00400000ULL, 0x00200000ULL,
    };
    for (UINTN i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        EFI_PHYSICAL_ADDRESS addr = (EFI_PHYSICAL_ADDRESS)SC8280XP_KERNEL_LOAD_ADDR;
        EFI_STATUS st = g_bs->AllocatePages(
            AllocateAddress, EfiLoaderCode,
            (UINTN)(sizes[i] / EFI_PAGE_SIZE), &addr);
        if (!EFI_ERROR(st) && addr == (EFI_PHYSICAL_ADDRESS)SC8280XP_KERNEL_LOAD_ADDR) {
            *size_out = sizes[i];
            return EFI_SUCCESS;
        }
    }
    return EFI_OUT_OF_RESOURCES;
}

static EFI_GRAPHICS_OUTPUT_PROTOCOL *locate_gop(void) {
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;
    EFI_STATUS st = g_bs->LocateProtocol(
        (EFI_GUID *)&gop_guid, NULL, (VOID **)&gop);
    if (EFI_ERROR(st)) {
        return NULL;
    }
    return gop;
}

static UINT64 find_rsdp(void) {
    if (!g_st || !g_st->ConfigurationTable) {
        return 0;
    }
    for (UINTN i = 0; i < g_st->NumberOfTableEntries; i++) {
        EFI_GUID *guid = &g_st->ConfigurationTable[i].VendorGuid;
        if (guid_eq(guid, &acpi20_guid) || guid_eq(guid, &acpi10_guid)) {
            return (UINT64)(UINTN)g_st->ConfigurationTable[i].VendorTable;
        }
    }
    return 0;
}

static EFI_FILE_PROTOCOL *open_root_device(EFI_HANDLE dev) {
    if (!dev) {
        return NULL;
    }
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    EFI_STATUS st = g_bs->HandleProtocol(
        dev, (EFI_GUID *)&simple_fs_guid, (VOID **)&sfs);
    if (EFI_ERROR(st) || !sfs) {
        return NULL;
    }
    EFI_FILE_PROTOCOL *root = NULL;
    st = sfs->OpenVolume(sfs, &root);
    if (EFI_ERROR(st) || !root) {
        return NULL;
    }
    return root;
}

static int read_kernel_from_root(EFI_FILE_PROTOCOL *root, VOID **out_buf,
                                 UINTN *out_size) {
    EFI_FILE_PROTOCOL *file = NULL;
    EFI_STATUS st = root->Open(root, &file, (CHAR16 *)u"\\kernel.elf",
                               EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(st) || !file) {
        st = root->Open(root, &file, (CHAR16 *)u"kernel.elf",
                        EFI_FILE_MODE_READ, 0);
    }
    if (EFI_ERROR(st) || !file) {
        return -1;
    }

    UINTN info_size = sizeof(EFI_FILE_INFO) + 256;
    EFI_FILE_INFO *info = NULL;
    st = g_bs->AllocatePool(EfiLoaderData, info_size, (VOID **)&info);
    if (EFI_ERROR(st) || !info) {
        file->Close(file);
        return -2;
    }
    zero_bytes(info, info_size);
    st = file->GetInfo(file, (EFI_GUID *)&file_info_guid, &info_size, info);
    UINT64 file_size = (!EFI_ERROR(st)) ? info->FileSize : 0;
    g_bs->FreePool(info);
    if (file_size == 0 || file_size > MAX_KERNEL_FILE) {
        file->Close(file);
        return -3;
    }

    VOID *buf = NULL;
    st = g_bs->AllocatePool(EfiLoaderData, (UINTN)file_size, &buf);
    if (EFI_ERROR(st) || !buf) {
        file->Close(file);
        return -4;
    }
    UINTN total = 0;
    while (total < (UINTN)file_size) {
        UINTN chunk = (UINTN)file_size - total;
        st = file->Read(file, &chunk, (UINT8 *)buf + total);
        if (chunk == 0) {
            break;
        }
        if (EFI_ERROR(st)) {
            g_bs->FreePool(buf);
            file->Close(file);
            return -5;
        }
        total += chunk;
    }
    file->Close(file);
    if (total != (UINTN)file_size) {
        g_bs->FreePool(buf);
        return -6;
    }
    *out_buf = buf;
    *out_size = total;
    return 0;
}

static int find_and_read_kernel(EFI_HANDLE image_handle, VOID **out_buf,
                                UINTN *out_size) {
    EFI_LOADED_IMAGE_PROTOCOL *li = NULL;
    EFI_STATUS st = g_bs->HandleProtocol(
        image_handle, (EFI_GUID *)&loaded_image_guid, (VOID **)&li);
    if (!EFI_ERROR(st) && li && li->DeviceHandle) {
        EFI_FILE_PROTOCOL *root = open_root_device(li->DeviceHandle);
        if (root) {
            int rc = read_kernel_from_root(root, out_buf, out_size);
            root->Close(root);
            if (rc == 0) {
                return 0;
            }
        }
    }

    EFI_HANDLE *handles = NULL;
    UINTN count = 0;
    st = g_bs->LocateHandleBuffer(
        ByProtocol, (EFI_GUID *)&simple_fs_guid, NULL, &count, &handles);
    if (!EFI_ERROR(st) && handles) {
        for (UINTN i = 0; i < count; i++) {
            EFI_FILE_PROTOCOL *root = open_root_device(handles[i]);
            if (!root) {
                continue;
            }
            int rc = read_kernel_from_root(root, out_buf, out_size);
            root->Close(root);
            if (rc == 0) {
                g_bs->FreePool(handles);
                return 0;
            }
        }
        g_bs->FreePool(handles);
    }
    return -1;
}

static int elf_load(const UINT8 *data, UINTN size, UINT64 rsv_base,
                    UINT64 rsv_size, UINT64 *entry_out, UINT64 *span_out) {
    if (!data || size < 64) {
        return -1;
    }
    if (data[0] != 0x7f || data[1] != 'E' || data[2] != 'L' || data[3] != 'F') {
        return -2;
    }
    if (data[4] != 2 || data[5] != 1) { /* ELFCLASS64, ELFDATA2LSB */
        return -3;
    }
    if (rd16(data + 18) != 183) { /* EM_AARCH64 */
        return -4;
    }
    UINT64 entry = rd64(data + 24);
    UINT64 phoff = rd64(data + 32);
    UINT16 phentsize = rd16(data + 54);
    UINT16 phnum = rd16(data + 56);
    if (phentsize < 56 || phnum == 0 || phoff > size ||
        (UINT64)phnum > (size - phoff) / phentsize) {
        return -5;
    }
    if (rsv_base + rsv_size < rsv_base) {
        return -6;
    }
    UINT64 rsv_end = rsv_base + rsv_size;
    UINT64 max_end = rsv_base;
    int segments = 0;
    int entry_covered = 0;

    for (UINT16 i = 0; i < phnum; i++) {
        const UINT8 *ph = data + phoff + (UINT64)i * phentsize;
        UINT32 ptype = rd32(ph);
        if (ptype != 1) { /* PT_LOAD */
            continue;
        }
        UINT32 flags = rd32(ph + 4);
        UINT64 off = rd64(ph + 8);
        UINT64 vaddr = rd64(ph + 16);
        UINT64 filesz = rd64(ph + 32);
        UINT64 memsz = rd64(ph + 40);
        if (memsz == 0) {
            continue;
        }
        if (filesz > memsz || off > size || filesz > size - off) {
            return -7;
        }
        if (vaddr < rsv_base || vaddr > rsv_end ||
            memsz > rsv_end - vaddr) {
            return -8;
        }
        UINT8 *dst = (UINT8 *)(UINTN)vaddr;
        for (UINT64 j = 0; j < filesz; j++) {
            dst[j] = data[off + j];
        }
        for (UINT64 j = filesz; j < memsz; j++) {
            dst[j] = 0;
        }
        if ((flags & 1u) && entry >= vaddr && entry < vaddr + memsz) {
            entry_covered = 1;
        }
        if (vaddr + memsz > max_end) {
            max_end = vaddr + memsz;
        }
        segments++;
    }

    if (segments == 0 || !entry_covered || entry < rsv_base ||
        entry >= rsv_end) {
        return -9;
    }
    *entry_out = entry;
    *span_out = max_end - rsv_base;
    return 0;
}

/* Fill the loader block with GOP/ACPI fields, then copy the final UEFI map
 * and exit Boot Services.  On success returns with Boot Services gone. */
static int collect_boot_info_and_exit(EFI_HANDLE image_handle,
                                      EFI_GRAPHICS_OUTPUT_PROTOCOL *gop,
                                      UINT64 kernel_entry, UINT64 kernel_size,
                                      UINT64 kernel_reserve,
                                      UINT64 *out_entry) {
    sc8280xp_boot_desc_t *d = &g_block.desc;

    d->magic = SC8280XP_BOOT_MAGIC;
    d->version = SC8280XP_BOOT_VERSION;

    /* The real MateBook E Go firmware always exposes a GOP (even when
     * FrameBufferBase is reported as 0 and the 0xC6200000 fallback is used).
     * The QEMU virt smoke test runs with no display device and no GOP; its
     * cortex-a53 reports ARM MIDR implementer 0x41.  Do not identify the
     * board by MIDR alone: licensed Cortex-X1C/A78C cores on SC8280XP can
     * report ARM MIDR values too. */
    UINT64 midr;
    __asm__ volatile("mrs %0, midr_el1" : "=r"(midr));
    unsigned int implementer = (unsigned int)((midr >> 24) & 0xFFu);

    d->fb_valid = 0;
    d->fb_width = SC8280XP_FB_WIDTH;
    d->fb_height = SC8280XP_FB_HEIGHT;
    d->fb_stride = SC8280XP_FB_WIDTH * 4u;
    d->fb_bpp = 32u;
    d->fb_format = 1u;
    d->fb_addr = SC8280XP_FB_ADDR;
    d->fb_size = SC8280XP_FB_SIZE;

    UINT64 fallback_fb = 0;
    if (gop && gop->Mode && gop->Mode->Info) {
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info = gop->Mode->Info;
        UINT32 w = info->HorizontalResolution;
        UINT32 h = info->VerticalResolution;
        UINT64 reported = gop->Mode->FrameBufferBase;
        UINT64 base = reported;
        UINT64 fb_size = gop->Mode->FrameBufferSize;
        int fallback = 0;
        if (base == 0 && (UINT64)w * h == 2560ULL * 1600ULL) {
            base = SC8280XP_FB_ADDR;
            fb_size = SC8280XP_FB_SIZE;
            fallback = 1;
            fallback_fb = base;
        }
        if (base != 0 && w != 0 && h != 0) {
            d->fb_valid = 1;
            d->fb_addr = base;
            d->fb_size = fb_size ? fb_size : SC8280XP_FB_SIZE;
            d->fb_bpp = 32u;
            d->fb_format = 1u;
            if (fallback) {
                /* GOP reports the rotated 2560x1600 mode while the linear
                 * memory window is the DTS-portrait 1600x2560@6400 surface. */
                d->fb_width = SC8280XP_FB_WIDTH;
                d->fb_height = SC8280XP_FB_HEIGHT;
                d->fb_stride = SC8280XP_FB_WIDTH * 4u;
            } else {
                d->fb_width = w;
                d->fb_height = h;
                d->fb_stride = info->PixelsPerScanLine
                                   ? info->PixelsPerScanLine * 4u
                                   : w * 4u;
            }
        }
    }
    if (fallback_fb != 0) {
        efi_puts(u"FB fallback: ");
        efi_puthex(fallback_fb);
        efi_puts(u" 1600x2560 stride=6400\r\n");
    }

    if (d->fb_valid) {
        d->board_kind = SC8280XP_BOARD_METAL;
    } else {
        d->board_kind = (implementer == 0x41u) ? SC8280XP_BOARD_QEMU
                                               : SC8280XP_BOARD_METAL;
    }

    d->rsdp_addr = find_rsdp();
    d->kernel_entry = kernel_entry;
    d->kernel_base = SC8280XP_KERNEL_LOAD_ADDR;
    d->kernel_size = kernel_size;
    d->kernel_reserve = kernel_reserve;
    d->mmap_addr = (UINT64)(UINTN)&g_block.mmap;
    d->mmap_size = 0;
    d->mmap_desc_size = 0;
    d->mmap_desc_count = 0;
    d->block_addr = (UINT64)(UINTN)&g_block;
    d->block_size = (UINT64)sizeof(loader_block_t);

    UINTN map_size = 0;
    UINTN map_key = 0;
    UINTN desc_size = 0;
    UINT32 desc_ver = 0;
    EFI_STATUS st = g_bs->GetMemoryMap(&map_size, NULL, &map_key,
                                       &desc_size, &desc_ver);
    if (st != EFI_BUFFER_TOO_SMALL || map_size > sizeof(g_block.mmap) ||
        desc_size < sizeof(EFI_MEMORY_DESCRIPTOR)) {
        efi_puts(u"GetMemoryMap size failed");
        efi_print_status(st);
        efi_puts(u"\r\n");
        return -1;
    }
    efi_puts(u"kernel.elf entry=");
    efi_puthex(kernel_entry);
    efi_puts(u" mmap_entries=");
    efi_putdec(map_size / desc_size);
    efi_puts(u"\r\njumping to kernel\r\n");
    for (int attempt = 0; attempt < 4; attempt++) {
        map_size = sizeof(g_block.mmap);
        st = g_bs->GetMemoryMap(
            &map_size, (EFI_MEMORY_DESCRIPTOR *)g_block.mmap, &map_key,
            &desc_size, &desc_ver);
        if (EFI_ERROR(st)) {
            efi_puts(u"GetMemoryMap failed");
            efi_print_status(st);
            efi_puts(u"\r\n");
            return -1;
        }
        d->mmap_size = (UINT32)map_size;
        d->mmap_desc_size = (UINT32)desc_size;
        d->mmap_desc_count =
            desc_size ? (UINT32)(map_size / desc_size) : 0u;
        /* Firmware/QHEE hands over PCIe endpoint DMA at this boundary. */
        st = g_bs->ExitBootServices(image_handle, map_key);
        if (!EFI_ERROR(st)) {
            *out_entry = kernel_entry;
            return 0;
        }
    }
    efi_puts(u"ExitBootServices failed");
    efi_puts(u"\r\n");
    return -1;
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *st) {
    g_st = st;
    g_bs = st ? st->BootServices : NULL;
    zero_bytes(&g_block, sizeof(g_block));

    efi_puts(u"\r\n[uefi] OS-Anything SC8280XP loader\r\n");
    if (!st || !g_bs) {
        return EFI_LOAD_ERROR;
    }
    if (g_bs->SetWatchdogTimer) {
        ((efi_set_watchdog_timer_t)g_bs->SetWatchdogTimer)(0, 0, 0, NULL);
    }
    efi_disable_apss_watchdog();

    UINT64 rsv_size = 0;
    EFI_STATUS rsv_st = reserve_kernel_window(&rsv_size);
    if (EFI_ERROR(rsv_st)) {
        efi_puts(u"reserve kernel window failed");
        efi_print_status(rsv_st);
        efi_puts(u"\r\n");
        return rsv_st;
    }
    efi_puts(u"kernel window ");
    efi_puthex(SC8280XP_KERNEL_LOAD_ADDR);
    efi_puts(u" size ");
    efi_puthex(rsv_size);
    efi_puts(u"\r\n");

    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = locate_gop();
    if (gop && gop->Mode && gop->Mode->Info) {
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info = gop->Mode->Info;
        efi_puts(u"GOP: ");
        efi_putdec(info->HorizontalResolution);
        efi_puts(u"x");
        efi_putdec(info->VerticalResolution);
        efi_puts(u" format=");
        efi_putdec(info->PixelFormat);
        efi_puts(u" ppsl=");
        efi_putdec(info->PixelsPerScanLine);
        efi_puts(u"\r\nFB: ");
        efi_puthex(gop->Mode->FrameBufferBase);
        efi_puts(u" size=");
        efi_putdec(gop->Mode->FrameBufferSize);
        efi_puts(u"\r\n");
    } else {
        efi_puts(u"GOP: none\r\n");
    }

    VOID *kernel_buf = NULL;
    UINTN kernel_size = 0;
    int read_rc = find_and_read_kernel(image_handle, &kernel_buf, &kernel_size);
    if (read_rc != 0 || !kernel_buf || kernel_size == 0) {
        efi_puts(u"kernel.elf read failed\r\n");
        return EFI_LOAD_ERROR;
    }
    efi_puts(u"kernel.elf size=");
    efi_putdec(kernel_size);
    efi_puts(u"\r\n");

    UINT64 entry = 0;
    UINT64 span = 0;
    int elf_rc = elf_load((const UINT8 *)kernel_buf, kernel_size,
                          SC8280XP_KERNEL_LOAD_ADDR, rsv_size, &entry, &span);
    g_bs->FreePool(kernel_buf);
    if (elf_rc != 0) {
        efi_puts(u"kernel.elf load failed rc=");
        efi_putdec((UINT64)(-elf_rc));
        efi_puts(u"\r\n");
        return EFI_LOAD_ERROR;
    }

    UINT64 jump_entry = 0;
    if (collect_boot_info_and_exit(image_handle, gop, entry, span, rsv_size,
                                   &jump_entry) != 0) {
        return EFI_LOAD_ERROR;
    }

    /* Boot Services are gone.  Make the loaded ELF, boot descriptor and
     * final memory map visible with MMU/caches off, then transfer control. */
    dcache_clean_range(SC8280XP_KERNEL_LOAD_ADDR,
                       SC8280XP_KERNEL_LOAD_ADDR + span);
    dcache_clean_range((UINT64)(UINTN)&g_block,
                       (UINT64)(UINTN)&g_block + sizeof(g_block));
    icache_invalidate_all();
    jump_no_mmu(jump_entry, (UINT64)(UINTN)&g_block.desc);
}
