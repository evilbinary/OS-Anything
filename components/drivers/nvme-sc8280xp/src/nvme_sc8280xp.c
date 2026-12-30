/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Polled NVMe block driver for the SC8280XP PCIe2A M.2 slot.
 *
 * PCIe2A power, link training, CFG0 and BAR assignment belong to the
 * pcie-sc8280xp host component.  This driver maps BAR0, runs one admin
 * queue pair and one I/O queue pair with synchronous polling, and exposes
 * the namespace through block.v1.  Queues, PRP lists and the bounce buffer
 * are non-cacheable identity-mapped DMA memory from rt_dma_alloc().
 */

#include "block_ops.h"
#include "pcie_sc8280xp.h"
#include "runtime.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define NVME_BAR_SIZE       0x4000u
#define NVME_CTRL_SIZE      0x8000u
#define NVME_BOUNCE_SIZE    0x40000u
#define NVME_ADMIN_QSIZE    16u
#define NVME_IO_QSIZE       64u
#define NVME_PRP_WORDS      64u
#define NVME_MAX_XFER       NVME_BOUNCE_SIZE
#define NVME_DMA_LIMIT      0x100000000ULL

#define NVME_REG_CAP        0x0000u
#define NVME_REG_VS         0x0008u
#define NVME_REG_INTMS      0x000cu
#define NVME_REG_CC         0x0014u
#define NVME_REG_CSTS       0x001cu
#define NVME_REG_NSSR       0x0020u
#define NVME_REG_AQA        0x0024u
#define NVME_REG_ASQ        0x0028u
#define NVME_REG_ACQ        0x0030u

#define NVME_CAP_MQES_SHIFT   0u
#define NVME_CAP_TO_SHIFT     24u
#define NVME_CAP_DSTRD_SHIFT  32u
#define NVME_CAP_NSS          (1ULL << 36)
#define NVME_CAP_MPSMIN_SHIFT 48u
#define NVME_CAP_MPSMAX_SHIFT 52u

#define NVME_CC_EN            (1u << 0)
#define NVME_CC_IOSQES_SHIFT  16u
#define NVME_CC_IOCQES_SHIFT  20u

#define NVME_CSTS_RDY         (1u << 0)
#define NVME_CSTS_CFS         (1u << 1)

#define NVME_ADMIN_SQID       0u
#define NVME_IO_SQID          1u
#define NVME_IO_CQID          1u

#define NVME_ADMIN_CREATE_SQ    0x01u
#define NVME_ADMIN_CREATE_CQ    0x05u
#define NVME_ADMIN_IDENTIFY     0x06u
#define NVME_ADMIN_SET_FEATURES 0x09u
#define NVME_ADMIN_GET_FEATURES 0x0au

#define NVME_NVM_FLUSH       0x00u
#define NVME_NVM_WRITE       0x01u
#define NVME_NVM_READ        0x02u

#define NVME_IDENTIFY_NS     0x00u
#define NVME_IDENTIFY_CTRL   0x01u
#define NVME_FEAT_APST       0x0cu
#define NVME_ID_APSTA        265u

#define NVME_OFF_ASQ         0x0000u
#define NVME_OFF_ACQ         0x1000u
#define NVME_OFF_IOCQ        0x2000u
#define NVME_OFF_IOSQ        0x3000u
#define NVME_OFF_SCRATCH     0x4000u
#define NVME_OFF_PRP         0x5000u

#define NVME_SECTOR_SIZE     512ULL

typedef struct {
    uint8_t opcode;
    uint8_t flags;
    uint16_t cid;
    uint32_t nsid;
    uint64_t rsvd;
    uint64_t mptr;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
} __attribute__((packed)) nvme_sqe_t;

typedef struct {
    uint32_t result;
    uint32_t rsvd;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t cid;
    uint16_t status;
} __attribute__((packed)) nvme_cqe_t;

typedef struct {
    bool initialized;
    uintptr_t bar;
    uint32_t bar_size;
    uint32_t dstrd;
    uint32_t mqes;

    uint8_t *ctrl;
    uint64_t ctrl_pa;
    uint8_t *bounce;
    uint64_t bounce_pa;

    nvme_sqe_t *asq;
    nvme_cqe_t *acq;
    nvme_sqe_t *iosq;
    nvme_cqe_t *iocq;
    uint8_t *scratch;
    uint64_t scratch_pa;
    uint64_t *prp_list;
    uint64_t prp_pa;

    uint16_t asq_tail;
    uint16_t acq_head;
    uint8_t acq_phase;
    uint16_t iosq_tail;
    uint16_t iocq_head;
    uint8_t iocq_phase;
    uint16_t cid;

    uint64_t nsze;
    uint32_t block_size;
    uint32_t lba_shift;
    uint32_t max_xfer;
    uint32_t mdts;
    char model[41];
    char serial[21];
    char fw_rev[9];
} nvme_state_t;

static nvme_state_t g_nvme;

static void nvme_log(const char *text) {
    if (text && text[0]) {
        (void)rt_console_write_async(text, strlen(text));
    }
}

static void nvme_logf(const char *format, ...) {
    char line[256];
    va_list ap;
    va_start(ap, format);
    int used = vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    if (used > 0) {
        nvme_log(line);
    }
}

static inline void nvme_dmb(void) {
    __asm__ volatile("dmb sy" ::: "memory");
}

static inline void nvme_dsb(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline unsigned long long nvme_counter_value(void) {
    unsigned long long value;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

static inline unsigned long long nvme_counter_freq(void) {
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

static uint64_t nvme_now_ms(void) {
    unsigned long long freq = nvme_counter_freq();
    if (freq) {
        return (uint64_t)((nvme_counter_value() * 1000ULL) / freq);
    }
    long ms = rt_monotonic_ms();
    return ms > 0 ? (uint64_t)ms : 0u;
}

static void nvme_delay_ms(uint32_t ms) {
    if (ms) {
        (void)rt_sleep_ticks(ms);
    }
}

static inline uint32_t nvme_rd32(uint32_t off) {
    uint32_t value = *(volatile uint32_t *)(uint64_t)(g_nvme.bar + off);
    nvme_dmb();
    return value;
}

static inline void nvme_wr32(uint32_t off, uint32_t value) {
    *(volatile uint32_t *)(uint64_t)(g_nvme.bar + off) = value;
    nvme_dsb();
}

static inline uint64_t nvme_rd64(uint32_t off) {
    uint64_t lo = nvme_rd32(off);
    uint64_t hi = nvme_rd32(off + 4u);
    return lo | (hi << 32);
}

static inline void nvme_wr64(uint32_t off, uint64_t value) {
    nvme_wr32(off, (uint32_t)value);
    nvme_wr32(off + 4u, (uint32_t)(value >> 32));
}

static bool nvme_dma_valid(const char *name, const void *va, uint64_t pa,
                           uint32_t size) {
    if (!va || !pa || (pa & 0xfffu) != 0 || pa + size < pa ||
        pa + size > NVME_DMA_LIMIT) {
        nvme_logf("[nvme] dma %s invalid va=%x pa=%llx size=%x\n", name,
                  (unsigned)(uintptr_t)va, (unsigned long long)pa, size);
        return false;
    }
    return true;
}

static int nvme_dma_setup(void) {
    long ctrl_va = rt_dma_alloc(NVME_CTRL_SIZE, 4096u);
    if (ctrl_va <= 0) {
        nvme_logf("[nvme] ctrl dma alloc failed rc=%ld\n", ctrl_va);
        return -1;
    }
    long ctrl_pa = rt_phys((const void *)(uintptr_t)ctrl_va);
    if (!nvme_dma_valid("ctrl", (void *)(uintptr_t)ctrl_va,
                        (uint64_t)ctrl_pa, NVME_CTRL_SIZE)) {
        (void)rt_unmap_phys((unsigned long)ctrl_va, NVME_CTRL_SIZE);
        return -1;
    }
    long bounce_va = rt_dma_alloc(NVME_BOUNCE_SIZE, 4096u);
    if (bounce_va <= 0) {
        nvme_logf("[nvme] bounce dma alloc failed rc=%ld\n", bounce_va);
        (void)rt_unmap_phys((unsigned long)ctrl_va, NVME_CTRL_SIZE);
        return -1;
    }
    long bounce_pa = rt_phys((const void *)(uintptr_t)bounce_va);
    if (!nvme_dma_valid("bounce", (void *)(uintptr_t)bounce_va,
                        (uint64_t)bounce_pa, NVME_BOUNCE_SIZE)) {
        (void)rt_unmap_phys((unsigned long)bounce_va, NVME_BOUNCE_SIZE);
        (void)rt_unmap_phys((unsigned long)ctrl_va, NVME_CTRL_SIZE);
        return -1;
    }

    g_nvme.ctrl = (uint8_t *)(uintptr_t)ctrl_va;
    g_nvme.ctrl_pa = (uint64_t)ctrl_pa;
    g_nvme.bounce = (uint8_t *)(uintptr_t)bounce_va;
    g_nvme.bounce_pa = (uint64_t)bounce_pa;
    /* Clean stale cache lines from PMM-reused pages before initializing the
     * non-cacheable DMA buffers; otherwise a later writeback can clobber the
     * admin/IO queues with old contents. */
    (void)rt_cache_flush((unsigned long)g_nvme.ctrl, NVME_CTRL_SIZE);
    (void)rt_cache_flush((unsigned long)g_nvme.bounce, NVME_BOUNCE_SIZE);
    memset(g_nvme.ctrl, 0, NVME_CTRL_SIZE);
    memset(g_nvme.bounce, 0, NVME_BOUNCE_SIZE);
    nvme_dsb();

    g_nvme.asq = (nvme_sqe_t *)(g_nvme.ctrl + NVME_OFF_ASQ);
    g_nvme.acq = (nvme_cqe_t *)(g_nvme.ctrl + NVME_OFF_ACQ);
    g_nvme.iocq = (nvme_cqe_t *)(g_nvme.ctrl + NVME_OFF_IOCQ);
    g_nvme.iosq = (nvme_sqe_t *)(g_nvme.ctrl + NVME_OFF_IOSQ);
    g_nvme.scratch = g_nvme.ctrl + NVME_OFF_SCRATCH;
    g_nvme.scratch_pa = g_nvme.ctrl_pa + NVME_OFF_SCRATCH;
    g_nvme.prp_list = (uint64_t *)(g_nvme.ctrl + NVME_OFF_PRP);
    g_nvme.prp_pa = g_nvme.ctrl_pa + NVME_OFF_PRP;
    /* Both completion queues start empty (phase tag 0); the first entry
     * written by the controller carries phase tag 1. */
    g_nvme.asq_tail = 0;
    g_nvme.acq_head = 0;
    g_nvme.acq_phase = 1;
    g_nvme.iosq_tail = 0;
    g_nvme.iocq_head = 0;
    g_nvme.iocq_phase = 1;
    nvme_logf("[nvme] dma ctrl=%llx bounce=%llx size=%x\n",
              (unsigned long long)g_nvme.ctrl_pa,
              (unsigned long long)g_nvme.bounce_pa, NVME_BOUNCE_SIZE);
    return 0;
}

static void nvme_sq_doorbell(uint16_t qid, uint16_t tail) {
    uint32_t stride = 4u << g_nvme.dstrd;
    uintptr_t addr = g_nvme.bar + 0x1000u + 2u * qid * stride;
    *(volatile uint32_t *)(uint64_t)addr = tail;
    nvme_dsb();
}

static void nvme_cq_doorbell(uint16_t qid, uint16_t head) {
    uint32_t stride = 4u << g_nvme.dstrd;
    uintptr_t addr = g_nvme.bar + 0x1000u + (2u * qid + 1u) * stride;
    *(volatile uint32_t *)(uint64_t)addr = head;
    nvme_dsb();
}

static int nvme_wait_ready(int expected, uint32_t timeout_ms) {
    uint64_t cap_to = (nvme_rd64(NVME_REG_CAP) >> NVME_CAP_TO_SHIFT) & 0xffu;
    uint32_t to = timeout_ms ? timeout_ms
                             : (cap_to ? (uint32_t)(cap_to * 500u) : 60000u);
    uint64_t start = nvme_now_ms();
    for (;;) {
        uint32_t csts = nvme_rd32(NVME_REG_CSTS);
        if (((csts & NVME_CSTS_RDY) != 0u) == (expected != 0)) {
            return 0;
        }
        if (csts & NVME_CSTS_CFS) {
            return -1;
        }
        if (nvme_now_ms() - start > to) {
            return -1;
        }
        nvme_delay_ms(1);
    }
}

static int nvme_submit_cmd(nvme_sqe_t *sq, uint16_t *sq_tail,
                           nvme_cqe_t *cq, uint16_t *cq_head,
                           uint8_t *cq_phase, uint16_t qid, uint16_t qsize,
                           uint32_t timeout_ms, nvme_sqe_t *cmd,
                           uint32_t *result) {
    uint16_t cid = ++g_nvme.cid;
    if (cid == 0) {
        cid = ++g_nvme.cid;
    }
    cmd->cid = cid;
    uint16_t tail = *sq_tail;
    memcpy(&sq[tail], cmd, sizeof(*cmd));
    tail++;
    if (tail >= qsize) {
        tail = 0;
    }
    nvme_dsb();
    nvme_sq_doorbell(qid, tail);
    *sq_tail = tail;

    uint64_t start = nvme_now_ms();
    for (uint32_t spins = 0;; spins++) {
        nvme_dmb();
        uintptr_t entry =
            (uintptr_t)cq + (uint32_t)(*cq_head) * sizeof(nvme_cqe_t);
        uint16_t status = *(volatile uint16_t *)(entry + 14u);
        if ((status & 1u) == *cq_phase) {
            /* Order the phase-tag observation before reading the rest of the
             * completion entry and before consuming DMA payload bytes. */
            nvme_dmb();
            uint16_t rsp_cid = *(volatile uint16_t *)(entry + 12u);
            uint32_t rsp_result = *(volatile uint32_t *)(entry + 0u);
            if (result) {
                *result = rsp_result;
            }
            uint16_t head = (uint16_t)(*cq_head + 1u);
            if (head >= qsize) {
                head = 0;
                *cq_phase ^= 1u;
            }
            *cq_head = head;
            nvme_dmb();
            nvme_cq_doorbell(qid, head);
            if ((status >> 1) != 0u) {
                nvme_logf("[nvme] cmd op=%x cid=%u/%u status=%x\n",
                          cmd->opcode, cid, rsp_cid, status >> 1);
                return -1;
            }
            nvme_dsb();
            return 0;
        }
        if ((spins & 0xfffffu) == 0u &&
            nvme_now_ms() - start > timeout_ms) {
            nvme_logf("[nvme] cmd op=%x cid=%u timeout csts=%x\n",
                      cmd->opcode, cid, nvme_rd32(NVME_REG_CSTS));
            return -1;
        }
    }
}

static int nvme_admin(nvme_sqe_t *cmd, uint32_t *result) {
    return nvme_submit_cmd(g_nvme.asq, &g_nvme.asq_tail, g_nvme.acq,
                           &g_nvme.acq_head, &g_nvme.acq_phase,
                           NVME_ADMIN_SQID, NVME_ADMIN_QSIZE, 5000u, cmd,
                           result);
}

static int nvme_io(nvme_sqe_t *cmd, uint32_t *result) {
    return nvme_submit_cmd(g_nvme.iosq, &g_nvme.iosq_tail, g_nvme.iocq,
                           &g_nvme.iocq_head, &g_nvme.iocq_phase,
                           NVME_IO_SQID, NVME_IO_QSIZE, 5000u, cmd, result);
}

static int nvme_admin_identify(uint32_t nsid, uint32_t cns, void *out,
                               uint32_t len) {
    if (!out || len == 0 || len > 4096u) {
        return -1;
    }
    memset(g_nvme.scratch, 0, 4096u);
    nvme_dsb();
    nvme_sqe_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_ADMIN_IDENTIFY;
    cmd.nsid = nsid;
    cmd.prp1 = g_nvme.scratch_pa;
    cmd.cdw10 = cns;
    if (nvme_admin(&cmd, 0) != 0) {
        return -1;
    }
    memcpy(out, g_nvme.scratch, len);
    return 0;
}

static uint64_t nvme_le64(const uint8_t *p) {
    uint64_t value = 0;
    for (int i = 7; i >= 0; i--) {
        value = (value << 8) | p[i];
    }
    return value;
}

static uint32_t nvme_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int nvme_controller_disable(void) {
    uint64_t cap = nvme_rd64(NVME_REG_CAP);
    uint32_t cc = nvme_rd32(NVME_REG_CC);
    if (cc & NVME_CC_EN) {
        nvme_wr32(NVME_REG_CC, cc & ~NVME_CC_EN);
        if (nvme_wait_ready(0, 10000u) != 0) {
            if (cap & NVME_CAP_NSS) {
                nvme_wr32(NVME_REG_NSSR, 0x4e564d65u);
                nvme_delay_ms(100);
            }
            if (nvme_wait_ready(0, 5000u) != 0) {
                nvme_logf("[nvme] disable stuck csts=%x\n",
                          nvme_rd32(NVME_REG_CSTS));
                return -1;
            }
        }
    }
    return 0;
}

static int nvme_controller_enable(void) {
    uint64_t cap = nvme_rd64(NVME_REG_CAP);
    if (cap == 0 || cap == ~0ULL) {
        nvme_logf("[nvme] bad cap=%llx\n", (unsigned long long)cap);
        return -1;
    }
    g_nvme.mqes = (uint32_t)((cap >> NVME_CAP_MQES_SHIFT) & 0xffffu);
    g_nvme.dstrd = (uint32_t)((cap >> NVME_CAP_DSTRD_SHIFT) & 0xfu);
    uint32_t mpsmin = (uint32_t)((cap >> NVME_CAP_MPSMIN_SHIFT) & 0xfu);
    uint32_t mpsmax = (uint32_t)((cap >> NVME_CAP_MPSMAX_SHIFT) & 0xfu);
    nvme_logf("[nvme] caps mqes=%u dstrd=%u mps=%u..%u vs=%x\n",
              g_nvme.mqes, g_nvme.dstrd, mpsmin, mpsmax,
              nvme_rd32(NVME_REG_VS));
    if (g_nvme.dstrd > 7u || g_nvme.mqes + 1u < NVME_ADMIN_QSIZE ||
        mpsmin > 0u) {
        nvme_logf("[nvme] unsupported geometry mqes=%u dstrd=%u mpsmin=%u\n",
                  g_nvme.mqes, g_nvme.dstrd, mpsmin);
        return -1;
    }
    uint32_t csts = nvme_rd32(NVME_REG_CSTS);
    if (csts & NVME_CSTS_CFS) {
        if (cap & NVME_CAP_NSS) {
            nvme_wr32(NVME_REG_NSSR, 0x4e564d65u);
            nvme_delay_ms(100);
        }
        csts = nvme_rd32(NVME_REG_CSTS);
        if (csts & NVME_CSTS_CFS) {
            nvme_logf("[nvme] fatal status cannot clear csts=%x\n", csts);
            return -1;
        }
    }
    if (nvme_controller_disable() != 0) {
        return -1;
    }

    nvme_wr32(NVME_REG_CC, 0);
    nvme_delay_ms(10);
    nvme_wr32(NVME_REG_INTMS, 0xffffffffu);
    uint32_t aqa = ((NVME_ADMIN_QSIZE - 1u) << 16) |
                   (NVME_ADMIN_QSIZE - 1u);
    nvme_wr32(NVME_REG_AQA, aqa);
    nvme_wr64(NVME_REG_ASQ, g_nvme.ctrl_pa + NVME_OFF_ASQ);
    nvme_wr64(NVME_REG_ACQ, g_nvme.ctrl_pa + NVME_OFF_ACQ);
    if (nvme_rd32(NVME_REG_AQA) != aqa ||
        nvme_rd64(NVME_REG_ASQ) != g_nvme.ctrl_pa + NVME_OFF_ASQ ||
        nvme_rd64(NVME_REG_ACQ) != g_nvme.ctrl_pa + NVME_OFF_ACQ) {
        nvme_logf("[nvme] admin queue write failed aqa=%x asq=%llx acq=%llx\n",
                  nvme_rd32(NVME_REG_AQA),
                  (unsigned long long)nvme_rd64(NVME_REG_ASQ),
                  (unsigned long long)nvme_rd64(NVME_REG_ACQ));
        return -1;
    }
    uint32_t cc = NVME_CC_EN | (6u << NVME_CC_IOSQES_SHIFT) |
                  (4u << NVME_CC_IOCQES_SHIFT);
    nvme_wr32(NVME_REG_CC, cc);
    if (nvme_rd32(NVME_REG_CC) != cc) {
        nvme_logf("[nvme] CC write failed want=%x got=%x\n", cc,
                  nvme_rd32(NVME_REG_CC));
        return -1;
    }
    if (nvme_wait_ready(1, 60000u) != 0) {
        nvme_logf("[nvme] enable timeout cap=%llx cc=%x csts=%x\n",
                  (unsigned long long)nvme_rd64(NVME_REG_CAP),
                  nvme_rd32(NVME_REG_CC), nvme_rd32(NVME_REG_CSTS));
        return -1;
    }
    return 0;
}

static void nvme_disable_apst(const uint8_t *id) {
    if (!(id[NVME_ID_APSTA] & 1u)) {
        nvme_log("[nvme] apst unsupported\n");
        return;
    }
    memset(g_nvme.scratch, 0, 4096u);
    nvme_dsb();
    nvme_sqe_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_ADMIN_SET_FEATURES;
    cmd.prp1 = g_nvme.scratch_pa;
    cmd.cdw10 = NVME_FEAT_APST;
    cmd.cdw11 = 0;
    int rc = nvme_admin(&cmd, 0);
    uint32_t feat = 0;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_ADMIN_GET_FEATURES;
    cmd.prp1 = g_nvme.scratch_pa;
    cmd.cdw10 = NVME_FEAT_APST;
    int grc = nvme_admin(&cmd, &feat);
    nvme_logf("[nvme] apst disable rc=%d get=%d feat=%x\n", rc, grc, feat);
}

static int nvme_create_io_queues(void) {
    nvme_sqe_t cmd;
    uint32_t result = 0;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_ADMIN_SET_FEATURES;
    cmd.cdw10 = 0x07u;
    cmd.cdw11 = 0;
    if (nvme_admin(&cmd, &result) != 0) {
        nvme_log("[nvme] set number of queues failed\n");
        return -1;
    }
    nvme_logf("[nvme] queues available=%u\n", result + 1u);

    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_ADMIN_CREATE_CQ;
    cmd.prp1 = g_nvme.ctrl_pa + NVME_OFF_IOCQ;
    cmd.cdw10 = ((NVME_IO_QSIZE - 1u) << 16) | NVME_IO_CQID;
    cmd.cdw11 = 1u;
    if (nvme_admin(&cmd, 0) != 0) {
        nvme_log("[nvme] create io cq failed\n");
        return -1;
    }

    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_ADMIN_CREATE_SQ;
    cmd.prp1 = g_nvme.ctrl_pa + NVME_OFF_IOSQ;
    cmd.cdw10 = ((NVME_IO_QSIZE - 1u) << 16) | NVME_IO_SQID;
    cmd.cdw11 = 1u | ((uint32_t)NVME_IO_CQID << 16);
    if (nvme_admin(&cmd, 0) != 0) {
        nvme_log("[nvme] create io sq failed\n");
        return -1;
    }
    return 0;
}

static int nvme_fill_prp(nvme_sqe_t *cmd, uint64_t pa, uint32_t bytes) {
    uint32_t pages = (bytes + 4095u) / 4096u;
    cmd->prp1 = pa;
    cmd->prp2 = 0;
    if (pages <= 1u) {
        return 0;
    }
    if (pages == 2u) {
        cmd->prp2 = pa + 4096u;
        return 0;
    }
    if (pages - 1u > NVME_PRP_WORDS) {
        return -1;
    }
    cmd->prp2 = g_nvme.prp_pa;
    for (uint32_t i = 0; i < pages - 1u; i++) {
        g_nvme.prp_list[i] = pa + (uint64_t)(i + 1u) * 4096u;
    }
    nvme_dsb();
    return 0;
}

static int nvme_io_bounce(uint8_t opcode, uint64_t lba, uint32_t bytes) {
    if (!g_nvme.initialized || bytes == 0 || bytes > g_nvme.max_xfer ||
        bytes > NVME_BOUNCE_SIZE || (bytes % g_nvme.block_size) != 0) {
        return -1;
    }
    uint64_t blocks = bytes / g_nvme.block_size;
    if (lba >= g_nvme.nsze || blocks > g_nvme.nsze - lba) {
        return -1;
    }
    nvme_sqe_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = opcode;
    cmd.nsid = 1;
    if (opcode == NVME_NVM_READ || opcode == NVME_NVM_WRITE) {
        if (nvme_fill_prp(&cmd, g_nvme.bounce_pa, bytes) != 0) {
            return -1;
        }
        cmd.cdw10 = (uint32_t)lba;
        cmd.cdw11 = (uint32_t)(lba >> 32);
        cmd.cdw12 = (uint32_t)(blocks - 1u);
    }
    nvme_dsb();
    return nvme_io(&cmd, 0);
}

static int nvme_init_driver(void) {
    if (g_nvme.initialized) {
        return 0;
    }
    memset(&g_nvme, 0, sizeof(g_nvme));

    sc8280xp_pcie_device_t pdev;
    memset(&pdev, 0, sizeof(pdev));
    if (sc8280xp_pcie_nvme_probe(&pdev) != 0) {
        nvme_log("[nvme] PCIe2A NVMe probe failed\n");
        return -1;
    }
    if (!pdev.bar_phys[0] || pdev.bar_size[0] < 0x2000u) {
        nvme_logf("[nvme] invalid BAR0 phys=%llx size=%x\n",
                  (unsigned long long)pdev.bar_phys[0], pdev.bar_size[0]);
        return -1;
    }
    uint32_t map_size = pdev.bar_size[0] < NVME_BAR_SIZE
                            ? pdev.bar_size[0]
                            : NVME_BAR_SIZE;
    uintptr_t bar = 0;
    if (sc8280xp_pcie_map_bar(&pdev, 0, map_size, &bar) != 0) {
        nvme_logf("[nvme] BAR0 map failed phys=%llx size=%x\n",
                  (unsigned long long)pdev.bar_phys[0], map_size);
        return -1;
    }
    g_nvme.bar = bar;
    g_nvme.bar_size = map_size;
    nvme_logf("[nvme] BAR0 %02x:%02x.%u %04x:%04x phys=%llx size=%x\n",
              pdev.bus, pdev.device, pdev.function, pdev.vendor_id,
              pdev.device_id, (unsigned long long)pdev.bar_phys[0], map_size);

    if (nvme_dma_setup() != 0) {
        return -1;
    }
    if (nvme_controller_enable() != 0) {
        return -1;
    }
    uint8_t idbuf[4096];
    if (nvme_admin_identify(0, NVME_IDENTIFY_CTRL, idbuf, sizeof(idbuf)) != 0) {
        nvme_log("[nvme] identify controller failed\n");
        return -1;
    }
    uint32_t nn = nvme_le32(idbuf + 0x204);
    g_nvme.mdts = idbuf[0x4d];
    memcpy(g_nvme.model, idbuf + 0x18, 40);
    g_nvme.model[40] = 0;
    memcpy(g_nvme.serial, idbuf + 0x04, 20);
    g_nvme.serial[20] = 0;
    memcpy(g_nvme.fw_rev, idbuf + 0x40, 8);
    g_nvme.fw_rev[8] = 0;
    for (int i = 39; i >= 0 && (g_nvme.model[i] == ' ' || !g_nvme.model[i]);
         i--) {
        g_nvme.model[i] = 0;
    }
    for (int i = 19; i >= 0 && (g_nvme.serial[i] == ' ' || !g_nvme.serial[i]);
         i--) {
        g_nvme.serial[i] = 0;
    }
    for (int i = 7; i >= 0 && (g_nvme.fw_rev[i] == ' ' || !g_nvme.fw_rev[i]);
         i--) {
        g_nvme.fw_rev[i] = 0;
    }
    if (nn == 0) {
        nvme_log("[nvme] controller reports no namespaces\n");
        return -1;
    }
    nvme_disable_apst(idbuf);

    if (nvme_admin_identify(1, NVME_IDENTIFY_NS, idbuf, sizeof(idbuf)) != 0) {
        nvme_log("[nvme] identify namespace failed\n");
        return -1;
    }
    uint64_t nsze = nvme_le64(idbuf);
    uint8_t flbas = (uint8_t)(idbuf[0x1a] & 0x0fu);
    uint8_t lbads = idbuf[0x80u + (uint32_t)flbas * 4u + 2u];
    if (lbads < 9u || lbads > 16u) {
        nvme_logf("[nvme] unsupported lba shift=%u flbas=%u\n", lbads, flbas);
        return -1;
    }
    g_nvme.nsze = nsze;
    g_nvme.lba_shift = lbads;
    g_nvme.block_size = 1u << lbads;

    uint32_t max_xfer = NVME_MAX_XFER;
    if (g_nvme.mdts) {
        uint32_t steps = g_nvme.mdts > 8u ? 8u : g_nvme.mdts;
        uint32_t by_mdts = (1u << steps) * 4096u;
        if (by_mdts < max_xfer) {
            max_xfer = by_mdts;
        }
    }
    if (max_xfer > NVME_MAX_XFER) {
        max_xfer = NVME_MAX_XFER;
    }
    max_xfer = (max_xfer / g_nvme.block_size) * g_nvme.block_size;
    if (max_xfer < g_nvme.block_size) {
        max_xfer = g_nvme.block_size;
    }
    g_nvme.max_xfer = max_xfer;

    if (nvme_create_io_queues() != 0) {
        return -1;
    }
    g_nvme.initialized = true;
    nvme_logf("[nvme] ready model=%s sn=%s fw=%s nsze=%llu bs=%u "
              "max_xfer=%u mdts=%u\n",
              g_nvme.model, g_nvme.serial, g_nvme.fw_rev,
              (unsigned long long)g_nvme.nsze, g_nvme.block_size,
              g_nvme.max_xfer, g_nvme.mdts);
    return 0;
}

static int nvme_read_bytes(uint64_t offset, void *dst, uint64_t bytes) {
    if (!g_nvme.initialized || (!dst && bytes != 0)) {
        return -1;
    }
    uint64_t total = g_nvme.nsze * (uint64_t)g_nvme.block_size;
    if (offset > total || bytes > total - offset) {
        return -1;
    }
    uint8_t *out = (uint8_t *)dst;
    uint32_t bs = g_nvme.block_size;
    while (bytes > 0) {
        uint32_t in_block = (uint32_t)(offset % bs);
        if (in_block == 0 && bytes >= bs) {
            uint64_t chunk = bytes;
            if (chunk > g_nvme.max_xfer) {
                chunk = g_nvme.max_xfer;
            }
            chunk = (chunk / bs) * bs;
            if (chunk == 0) {
                chunk = bs;
            }
            if (nvme_io_bounce(NVME_NVM_READ, offset / bs,
                               (uint32_t)chunk) != 0) {
                return -1;
            }
            memcpy(out, g_nvme.bounce, (size_t)chunk);
            out += chunk;
            offset += chunk;
            bytes -= chunk;
        } else {
            uint64_t lba = offset / bs;
            uint32_t take = bs - in_block;
            if ((uint64_t)take > bytes) {
                take = (uint32_t)bytes;
            }
            if (nvme_io_bounce(NVME_NVM_READ, lba, bs) != 0) {
                return -1;
            }
            memcpy(out, g_nvme.bounce + in_block, take);
            out += take;
            offset += take;
            bytes -= take;
        }
    }
    return 0;
}

static int nvme_write_bytes(uint64_t offset, const void *src, uint64_t bytes) {
    if (!g_nvme.initialized || (!src && bytes != 0)) {
        return -1;
    }
    uint64_t total = g_nvme.nsze * (uint64_t)g_nvme.block_size;
    if (offset > total || bytes > total - offset) {
        return -1;
    }
    const uint8_t *in = (const uint8_t *)src;
    uint32_t bs = g_nvme.block_size;
    while (bytes > 0) {
        uint32_t in_block = (uint32_t)(offset % bs);
        if (in_block == 0 && bytes >= bs) {
            uint64_t chunk = bytes;
            if (chunk > g_nvme.max_xfer) {
                chunk = g_nvme.max_xfer;
            }
            chunk = (chunk / bs) * bs;
            if (chunk == 0) {
                chunk = bs;
            }
            memcpy(g_nvme.bounce, in, (size_t)chunk);
            if (nvme_io_bounce(NVME_NVM_WRITE, offset / bs,
                               (uint32_t)chunk) != 0) {
                return -1;
            }
            in += chunk;
            offset += chunk;
            bytes -= chunk;
        } else {
            uint64_t lba = offset / bs;
            uint32_t take = bs - in_block;
            if ((uint64_t)take > bytes) {
                take = (uint32_t)bytes;
            }
            if (nvme_io_bounce(NVME_NVM_READ, lba, bs) != 0) {
                return -1;
            }
            memcpy(g_nvme.bounce + in_block, in, take);
            nvme_dsb();
            if (nvme_io_bounce(NVME_NVM_WRITE, lba, bs) != 0) {
                return -1;
            }
            in += take;
            offset += take;
            bytes -= take;
        }
    }
    return 0;
}

static int nvme_flush_driver(void) {
    if (!g_nvme.initialized) {
        return -1;
    }
    nvme_sqe_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.opcode = NVME_NVM_FLUSH;
    cmd.nsid = 1;
    return nvme_io(&cmd, 0);
}

/* The generated direct block binding passes the provider's interface-wide
 * instance index (NVMe is the second block provider in this profile), so the
 * single controller driver accepts any non-negative instance. */
static int nvme_ops_init(int instance) {
    if (instance < 0) {
        return -22;
    }
    return nvme_init_driver();
}

static unsigned long long nvme_ops_capacity(int instance) {
    if (instance < 0 || !g_nvme.initialized || g_nvme.block_size < 512u) {
        return 0;
    }
    return g_nvme.nsze * (g_nvme.block_size / 512u);
}

static int nvme_ops_read(int instance, unsigned long long lba,
                         unsigned int count, unsigned char *buf) {
    if (instance < 0 || !buf || count == 0 ||
        lba > UINT64_MAX / NVME_SECTOR_SIZE) {
        return -22;
    }
    uint64_t bytes = (uint64_t)count * NVME_SECTOR_SIZE;
    return nvme_read_bytes(lba * NVME_SECTOR_SIZE, buf, bytes) == 0 ? 0 : -5;
}

static int nvme_ops_write(int instance, unsigned long long lba,
                          unsigned int count, const unsigned char *buf) {
    if (instance < 0 || !buf || count == 0 ||
        lba > UINT64_MAX / NVME_SECTOR_SIZE) {
        return -22;
    }
    uint64_t bytes = (uint64_t)count * NVME_SECTOR_SIZE;
    return nvme_write_bytes(lba * NVME_SECTOR_SIZE, buf, bytes) == 0 ? 0 : -5;
}

static int nvme_ops_flush(int instance) {
    if (instance < 0) {
        return -22;
    }
    return nvme_flush_driver() == 0 ? 0 : -5;
}

const oa_block_ops_t nvme_sc8280xp_ops = {
    .init = nvme_ops_init,
    .capacity = nvme_ops_capacity,
    .read = nvme_ops_read,
    .write = nvme_ops_write,
    .flush = nvme_ops_flush,
};

#ifndef OA_BLOCK_OPS_ONLY
#define NVME_BLOCK_HANDLES 2

static int g_nvme_block_handles[NVME_BLOCK_HANDLES];

static int nvme_block_handle_valid(int dev) {
    return dev >= 0 && dev < NVME_BLOCK_HANDLES && g_nvme_block_handles[dev];
}

int block_open(const char *name) {
    (void)name;
    if (nvme_ops_init(0) != 0) {
        return -2;
    }
    for (int i = 0; i < NVME_BLOCK_HANDLES; i++) {
        if (!g_nvme_block_handles[i]) {
            g_nvme_block_handles[i] = 1;
            return i;
        }
    }
    return -12;
}

int block_close(int dev) {
    if (!nvme_block_handle_valid(dev)) {
        return -22;
    }
    g_nvme_block_handles[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    return nvme_block_handle_valid(dev) ? nvme_ops_capacity(0) : 0;
}

int block_read(int dev, unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    if (!nvme_block_handle_valid(dev)) {
        return -22;
    }
    return nvme_ops_read(0, lba, count, buf);
}

int block_write(int dev, unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    if (!nvme_block_handle_valid(dev)) {
        return -22;
    }
    return nvme_ops_write(0, lba, count, buf);
}

int block_flush(int dev) {
    if (!nvme_block_handle_valid(dev)) {
        return -22;
    }
    return nvme_ops_flush(0);
}
#endif /* OA_BLOCK_OPS_ONLY */
