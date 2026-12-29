/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * SC8280XP / Adreno 690 (A690) EL0 GPU stage-1 driver.
 *
 * Bring-up:
 *   1. RPMh vote cx.lvl / gfx.lvl;
 *   2. GCC enable GPUCC parent clocks and GMU NoC branches;
 *   3. GPUCC CX GDSC on, configure GMU/HUB RCGs, enable leaf branches/CB_CLK;
 *   4. allocate GMU DMA buffers, map GMU SMMU CB1 (StreamID 5), parse
 *      a660_gmu.bin from /fat/etc/firmware, initialize RSCC/PDC and bus
 *      votes, cold-boot the GMU CM3, start HFI, vote initial perf and send
 *      the GPU_SET OOB handshake to raise the GX rail.
 * A690 identity comes from the SC8280XP platform/catalog (0x06090000) and is
 * reported only after the GMU HFI handshake succeeds; a6xx has no readable
 * RBBM_IDENT at core offset 0.  Failures are logged and degrade gracefully.
 * The GMU PDC window is write-only here (reading its offset 0 triggers a
 * warm reset before GMU init).
 */

#include "gpu_ops.h"
#include "gpu_internal.h"
#include "fs.h"
#include "libuser.h"
#include "mk.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- SC8280XP physical blocks (sc8280xp.dtsi) --------------------------- */
#define ADRENO_CORE_PHY 0x03d00000UL
#define ADRENO_WIN_SIZE 0x00100000UL
#define ADRENO_PDC_PHY 0x0b290000UL
#define ADRENO_PDC_SIZE 0x00010000UL
#define ADRENO_GCC_PHY 0x00100000UL
#define ADRENO_GCC_SIZE 0x00100000UL
#define ADRENO_CMD_DB_PHY 0x80860000UL
#define ADRENO_CMD_DB_SIZE 0x00020000UL
#define ADRENO_RSC_PHY 0x18220000UL
#define ADRENO_RSC_SIZE 0x00010000UL

/* GPU window block offsets. */
#define ADRENO_CORE_OFF 0x00000000u
#define ADRENO_GMU_OFF 0x0006a000u
#define ADRENO_GPUCC_OFF 0x00090000u
#define ADRENO_RSCC_OFF 0x000e0000u

/* GMU register word indices (a6xx_gmu_regs.h). */
#define GMU_GPU_GMU_GX_SPTPRAC_CLOCK_CONTROL 0x00000080u
#define GMU_CM3_ITCM_START 0x00000c00u
#define GMU_CM3_DTCM_START 0x00001c00u
#define GMU_SYS_BUS_CONFIG 0x00004c0fu
#define GMU_ICACHE_CONFIG 0x00004c00u
#define GMU_DCACHE_CONFIG 0x00004c01u
#define GMU_CM3_SYSRESET 0x00005000u
#define GMU_CM3_BOOT_CONFIG 0x00005001u
#define GMU_CM3_FW_BUSY 0x0000501au
#define GMU_CM3_FW_INIT_RESULT 0x0000501cu
#define GMU_CM3_CFG 0x0000502du
#define GMU_CX_GMU_POWER_COUNTER_ENABLE 0x00005040u
#define GMU_CX_GMU_POWER_COUNTER_SELECT_0 0x00005041u
#define GMU_PWR_COL_INTER_FRAME_CTRL 0x000050c0u
#define GMU_SPTPRAC_PWR_CLK_STATUS 0x000050d0u
#define GMU_RPMH_CTRL 0x000050e8u
#define GMU_RPMH_CTRL_VOTES 0x00000f11u
#define GMU_FAL_INTF 0x000050f0u
#define GMU_FALNEXT_INTF 0x000050f1u
#define GMU_PWR_COL_CP_MSG 0x00005100u
#define GMU_PWR_COL_CP_RESP 0x00005101u
#define GMU_HFI_CTRL_STATUS 0x00005180u
#define GMU_HFI_VERSION_INFO 0x00005181u
#define GMU_HFI_SFR_ADDR 0x00005182u
#define GMU_HFI_QTBL_INFO 0x00005184u
#define GMU_HFI_QTBL_ADDR 0x00005185u
#define GMU_HFI_CTRL_INIT 0x00005186u
#define GMU_GMU2HOST_INTR_SET 0x00005190u
#define GMU_GMU2HOST_INTR_CLR 0x00005191u
#define GMU_GMU2HOST_INTR_INFO 0x00005192u
#define GMU_GMU2HOST_INTR_MASK 0x00005193u
#define GMU_HOST2GMU_INTR_SET 0x00005194u
#define GMU_HOST2GMU_INTR_CLR 0x00005195u
#define GMU_GENERAL_7 0x000051ccu
#define GMU_CORE_FW_VERSION 0x000074feu
#define GMU_AO_HOST_INTR_CLR 0x00009304u
#define GMU_AO_HOST_INTR_STATUS 0x00009305u
#define GMU_AO_HOST_INTR_MASK 0x00009306u
#define GMU_RSCC_CONTROL_REQ 0x00009307u
#define GMU_RSCC_CONTROL_ACK 0x00009308u
#define GMU_GPU_GMU_AO_GMU_CGC_MODE_CNTL 0x00009309u
#define GMU_GPU_GMU_AO_GMU_CGC_DELAY_CNTL 0x0000930au
#define GMU_GPU_GMU_AO_GMU_CGC_HYST_CNTL 0x0000930bu
#define GMU_GPU_GMU_AO_GPU_CX_BUSY_MASK 0x0000930eu
#define GMU_AHB_FENCE_RANGE_0 0x00009311u
#define GMU_GMU2HOST_INFO_MSGQ (1u << 0)

/* GMU RSCC register word indices. */
#define RSCC_RSC_STATUS0_DRV0 0x00000004u
#define RSCC_PDC_SEQ_START_ADDR 0x00000008u
#define RSCC_PDC_MATCH_VALUE_LO 0x00000009u
#define RSCC_PDC_MATCH_VALUE_HI 0x0000000au
#define RSCC_PDC_SLAVE_ID_DRV0 0x0000000bu
#define RSCC_HIDDEN_TCS_CMD0_ADDR 0x0000000du
#define RSCC_HIDDEN_TCS_CMD0_DATA 0x0000000eu
#define RSCC_OVERRIDE_START_ADDR 0x00000100u
#define RSCC_SEQ_BUSY_DRV0 0x00000101u
#define RSCC_SEQ_MEM_0_DRV0 0x00000180u
#define PDC_GPU_ENABLE_PDC_BYTE (0x1140u * 4u)
#define PDC_GPU_SEQ_START_ADDR_BYTE (0x1148u * 4u)

#define GMU_FW_SIZE 55252u
#define GMU_FW_PATH "/fat/etc/firmware/a660_gmu.bin"
#define SQE_FW_SIZE 43292u
#define SQE_FW_PATH "/fat/etc/firmware/a660_sqe.fw"
#define ZAP_FW_PATH "/fat/etc/firmware/qcdxkmsuc8280.mbn"
#define ZAP_FW_MAX 0x10000u
#define ZAP_META_SIZE 0x4000u
#define ZAP_PAYLOAD_SIZE 0x4000u
#define GPU_PAS_ID 13u
#define SCM_PAS_INIT_IMAGE 0x201u
#define SCM_PAS_MEM_SETUP 0x202u
#define SCM_PAS_AUTH_RESET 0x205u
#define CORE_CP_SET_SECURE_MODE 0x66u

/* GPU core / CP register word offsets (Mesa a6xx.xml). */
#define CORE_RBBM_GBIF_HALT 0x00000016u
#define CORE_RBBM_SW_RESET_CMD 0x00000043u
#define CORE_GBIF_HALT 0x00003c45u
#define CORE_RBBM_SECVID_TSB_CNTL 0x0000f803u
#define CORE_RBBM_SECVID_TRUST_CNTL 0x0000f400u
#define CORE_RBBM_SECVID_TSB_TRUSTED_BASE 0x0000f800u
#define CORE_RBBM_SECVID_TSB_TRUSTED_SIZE 0x0000f802u
#define CORE_RBBM_SECVID_TSB_ADDR_MODE 0x0000f810u
#define CORE_CP_ADDR_MODE_CNTL 0x00000842u
#define CORE_VSC_ADDR_MODE_CNTL 0x00000c01u
#define CORE_GRAS_ADDR_MODE_CNTL 0x00008601u
#define CORE_RB_ADDR_MODE_CNTL 0x00008e05u
#define CORE_PC_ADDR_MODE_CNTL 0x00009e01u
#define CORE_VFD_ADDR_MODE_CNTL 0x0000a601u
#define CORE_VPC_ADDR_MODE_CNTL 0x00009601u
#define CORE_UCHE_ADDR_MODE_CNTL 0x00000e00u
#define CORE_SP_ADDR_MODE_CNTL 0x0000ae01u
#define CORE_TPL1_ADDR_MODE_CNTL 0x0000b601u
#define CORE_HLSQ_ADDR_MODE_CNTL 0x0000be05u
#define CORE_GBIF_QSB_SIDE0 0x00003c03u
#define CORE_RBBM_GBIF_CLIENT_QOS_CNTL 0x00000011u
#define CORE_CP_RB_BASE 0x00000800u
#define CORE_CP_RB_BASE_HI 0x00000801u
#define CORE_CP_RB_CNTL 0x00000802u
#define CORE_CP_RB_RPTR_ADDR 0x00000804u
#define CORE_CP_RB_RPTR_ADDR_HI 0x00000805u
#define CORE_CP_RB_RPTR 0x00000806u
#define CORE_CP_RB_WPTR 0x00000807u
#define CORE_CP_SQE_CNTL 0x00000808u
#define CORE_CP_HW_FAULT 0x00000821u
#define CORE_CP_INTERRUPT_STATUS 0x00000823u
#define CORE_CP_PROTECT_STATUS 0x00000824u
#define CORE_CP_STATUS_1 0x00000825u
#define CORE_CP_PROTECT_CNTL 0x0000084fu
#define CORE_CP_PROTECT 0x00000850u
#define CORE_CP_SQE_INSTR_BASE 0x00000830u
#define CORE_CP_SQE_INSTR_BASE_HI 0x00000831u
#define CORE_CP_CHICKEN_DBG 0x00000841u
#define CORE_CP_MEM_POOL_SIZE 0x000008c3u
#define CORE_CP_ROQ_THRESHOLDS_1 0x000008c1u
#define CORE_CP_ROQ_THRESHOLDS_2 0x000008c2u
#define CORE_CP_PERFCTR_CP_SEL0 0x000008d0u
#define CORE_CP_AHB_CNTL 0x0000098du
#define CORE_CP_LPAC_PROG_FIFO_SIZE 0x00000b34u
#define CORE_UCHE_MODE_CNTL 0x00000e01u
#define CORE_UCHE_CMDQ_CONFIG 0x00000e3cu
#define CORE_PC_DBG_ECO_CNTL 0x00009e00u
#define CORE_RB_NC_MODE_CNTL 0x00008e08u
#define CORE_SP_NC_MODE_CNTL 0x0000ae02u
#define CORE_TPL1_NC_MODE_CNTL 0x0000b604u
#define CORE_SP_UNKNOWN_AAF2 0x0000aaf2u
#define CORE_PC_MODE_CNTL 0x00009804u
#define CORE_PC_POWER_CNTL 0x00009805u
#define CORE_VFD_POWER_CNTL 0x0000a0f8u
#define CORE_TPL1_DBG_ECO_CNTL 0x0000b600u
#define CORE_GRAS_DBG_ECO_CNTL 0x00008600u
#define CORE_SP_CHICKEN_BITS 0x0000ae03u
#define CORE_SP_DBG_ECO_CNTL 0x0000ae00u
#define CORE_HLSQ_DBG_ECO_CNTL 0x0000be04u
#define CORE_VPC_DBG_ECO_CNTL 0x00009600u
#define CORE_UCHE_UNKNOWN_0E12 0x00000e12u
#define CORE_RB_DBG_ECO_CNTL 0x00008e04u
#define CORE_RB_RBP_CNTL 0x00008e01u
#define CORE_RBBM_INT_0_STATUS 0x00000201u
#define CORE_RBBM_STATUS 0x00000210u
#define CORE_RBBM_CLOCK_CNTL 0x000000aeu
#define CORE_RBBM_CLOCK_CNTL_SP0 0x000000b0u
#define CORE_RBBM_CLOCK_CNTL2_SP0 0x000000b4u
#define CORE_RBBM_CLOCK_DELAY_SP0 0x000000b8u
#define CORE_RBBM_CLOCK_HYST_SP0 0x000000bcu
#define CORE_RBBM_CLOCK_CNTL_TP0 0x000000c0u
#define CORE_RBBM_CLOCK_CNTL2_TP0 0x000000c4u
#define CORE_RBBM_CLOCK_CNTL3_TP0 0x000000c8u
#define CORE_RBBM_CLOCK_CNTL4_TP0 0x000000ccu
#define CORE_RBBM_CLOCK_DELAY_TP0 0x000000d0u
#define CORE_RBBM_CLOCK_DELAY2_TP0 0x000000d4u
#define CORE_RBBM_CLOCK_DELAY3_TP0 0x000000d8u
#define CORE_RBBM_CLOCK_DELAY4_TP0 0x000000dcu
#define CORE_RBBM_CLOCK_HYST_TP0 0x000000e0u
#define CORE_RBBM_CLOCK_HYST2_TP0 0x000000e4u
#define CORE_RBBM_CLOCK_HYST3_TP0 0x000000e8u
#define CORE_RBBM_CLOCK_HYST4_TP0 0x000000ecu
#define CORE_RBBM_CLOCK_CNTL_RB0 0x000000f0u
#define CORE_RBBM_CLOCK_CNTL2_RB0 0x000000f4u
#define CORE_RBBM_CLOCK_CNTL_CCU0 0x000000f8u
#define CORE_RBBM_CLOCK_HYST_RB_CCU0 0x00000100u
#define CORE_RBBM_CLOCK_CNTL_RAC 0x00000104u
#define CORE_RBBM_CLOCK_CNTL2_RAC 0x00000105u
#define CORE_RBBM_CLOCK_DELAY_RAC 0x00000106u
#define CORE_RBBM_CLOCK_HYST_RAC 0x00000107u
#define CORE_RBBM_CLOCK_CNTL_TSE_RAS_RBBM 0x00000108u
#define CORE_RBBM_CLOCK_DELAY_TSE_RAS_RBBM 0x00000109u
#define CORE_RBBM_CLOCK_HYST_TSE_RAS_RBBM 0x0000010au
#define CORE_RBBM_CLOCK_CNTL_UCHE 0x0000010bu
#define CORE_RBBM_CLOCK_DELAY_UCHE 0x0000010fu
#define CORE_RBBM_CLOCK_HYST_UCHE 0x00000110u
#define CORE_RBBM_CLOCK_MODE_VFD 0x00000111u
#define CORE_RBBM_CLOCK_DELAY_VFD 0x00000112u
#define CORE_RBBM_CLOCK_HYST_VFD 0x00000113u
#define CORE_RBBM_CLOCK_MODE_GPC 0x00000114u
#define CORE_RBBM_CLOCK_DELAY_GPC 0x00000115u
#define CORE_RBBM_CLOCK_HYST_GPC 0x00000116u
#define CORE_RBBM_CLOCK_DELAY_HLSQ_2 0x00000117u
#define CORE_RBBM_CLOCK_CNTL_GMU_GX 0x00000118u
#define CORE_RBBM_CLOCK_DELAY_GMU_GX 0x00000119u
#define CORE_RBBM_CLOCK_HYST_GMU_GX 0x0000011au
#define CORE_RBBM_CLOCK_MODE_HLSQ 0x0000011bu
#define CORE_RBBM_CLOCK_DELAY_HLSQ 0x0000011cu
#define CORE_RBBM_CLOCK_HYST_HLSQ 0x0000011du
#define CORE_RBBM_CLOCK_CNTL_TEX_FCHE 0x00000120u
#define CORE_RBBM_CLOCK_DELAY_TEX_FCHE 0x00000121u
#define CORE_RBBM_CLOCK_HYST_TEX_FCHE 0x00000122u
#define CORE_RBBM_ISDB_CNT 0x00000533u
#define CORE_RBBM_RAC_THRESHOLD_CNT 0x00000044u
#define CORE_RBBM_SP_HYST_CNT 0x00000042u
#define CORE_RBBM_INT_0_MASK 0x00000038u
#define CORE_RBBM_INTERFACE_HANG_INT_CNTL 0x0000001fu
#define CORE_RBBM_PERFCTR_CNTL 0x00000500u
#define CORE_RBBM_PERFCTR_GPU_BUSY_MASKED 0x0000050bu
#define CORE_CP_APRIV_CNTL 0x00000844u
#define CORE_UCHE_WRITE_RANGE_MAX 0x00000e05u
#define CORE_UCHE_WRITE_THRU_BASE 0x00000e07u
#define CORE_UCHE_TRAP_BASE 0x00000e09u
#define CORE_UCHE_CACHE_WAYS 0x00000e17u
#define CORE_UCHE_FILTER_CNTL 0x00000e18u
#define CORE_UCHE_CLIENT_PF 0x00000e19u
#define CORE_TPL1_BICUBIC_WEIGHTS0 0x0000b608u
#define CORE_CP_RB_CNTL_DEFAULT 0x0000020cu
#define CORE_CP_SQE_FETCHED_SIZE 0x000003c0u
#define CORE_CP_ME_INIT 0x48u
#define CORE_CP_NOP 0x10u
#define CORE_CP_INDIRECT_BUFFER 0x3fu
#define CORE_CP_MEM_WRITE 0x3du
#define CORE_CP_EVENT_WRITE 0x46u
#define CORE_EVENT_CACHE_FLUSH_TS 0x04u
#define CORE_RING_SIZE 0x8000u
#define CORE_RING_WORDS (CORE_RING_SIZE / 4u)
#define CORE_SCRATCH_SIZE 4096u
#define CORE_SELFTEST_OFF 64u
#define GMU_ICACHE_LOAD_ADDR 0x00004000u
#define GMU_ITCM_BASE 0x00000000u
#define GMU_DTCM_BASE 0x10004000u

#define ADRENO_A690_CHIP_ID 0x06090000u

#if defined(OA_USER_MODE)
#define ADRENO_CORE_VA 0x48600000UL
#else
#define ADRENO_CORE_VA ADRENO_CORE_PHY
#endif

/* ---- cmd-db ------------------------------------------------------------- */
#define CMD_DB_MAGIC 0x0c0330dbu
#define CMD_DB_DATA_OFFSET 144u
#define CMD_DB_RSC_OFFSET 8u
#define CMD_DB_RSC_SIZE 16u
#define CMD_DB_ENTRY_SIZE 24u
#define CMD_DB_MAX_SLAVES 8u
#define CMD_DB_SIZE ADRENO_CMD_DB_SIZE

/* ---- APPS RSC drv-2 / RPMh TCS ------------------------------------------ */
#define RSC_TCS_OFFSET 0x0d00u
#define RSC_IRQ_ENABLE 0x00u
#define RSC_IRQ_STATUS 0x04u
#define RSC_IRQ_CLEAR 0x08u
#define RPMH_AMC_EN (1u << 16)
#define RPMH_AMC_TRIG (1u << 24)
#define RPMH_WRITE_RESP_MSGID 0x00010108u

/* ---- GPUCC (offsets from GPUCC base = GPU + 0x90000) -------------------- */
#define GPUCC_GMU_RCG_CMD 0x1120u
#define GPUCC_GMU_RCG_CFG 0x1124u
#define GPUCC_HUB_RCG_CMD 0x117cu
#define GPUCC_HUB_RCG_CFG 0x1180u

#define GPUCC_CXO_CLK 0x109cu
#define GPUCC_AHB_CLK 0x1078u
#define GPUCC_HUB_AON_CLK 0x1178u
#define GPUCC_HUB_CX_INT_CLK 0x1204u
#define GPUCC_CX_GMU_CLK 0x1098u
#define GPUCC_SMMU_VOTE 0x5000u
#define GPUCC_CB_CLK 0x1170u

#define GPUCC_CX_GDSCR 0x106cu
#define GPUCC_CX_GDSC_HW 0x1540u

#define GDSC_SW_COLLAPSE (1u << 0)
#define GDSC_RETAIN_FF (1u << 11)
#define GDSC_RETAIN_PERIPH (1u << 13)
#define GDSC_RETAIN_MEM (1u << 14)
#define GDSC_PWR_ON (1u << 31)

/* ---- GCC GPU branches --------------------------------------------------- */
#define GCC_GPU_GPLL0 0x052000u
#define GCC_GPU_GPLL0_EN (1u << 15)
#define GCC_GPU_GPLL0_DIV (1u << 16)
#define GCC_DDRSS_GPU_AXI 0x07115cu
#define GCC_GPU_MEMNOC 0x071010u
#define GCC_GPU_SNOC_DVM 0x071020u

#define BRANCH_EN (1u << 0)
#define BRANCH_OFF (1u << 31)
#define FSM_SHIFT 28
#define FSM_MASK 0x7u
#define FSM_ON 2u

#define GPU_LOG_LINE 224

static uintptr_t g_gpu_va = ADRENO_CORE_VA;
static uintptr_t g_gpucc_va;
static uintptr_t g_gcc_va;
static uintptr_t g_pdc_va;
static uintptr_t g_cmd_db_va;
static uintptr_t g_rsc_va;
static bool g_inited;
static uint32_t g_power_state;
static gpu_info_t g_info;

static gpu_dma_buf_t g_gmu_icache;
static gpu_dma_buf_t g_gmu_dummy;
static gpu_dma_buf_t g_gmu_debug;
static gpu_dma_buf_t g_gmu_log;
static gpu_dma_buf_t g_gmu_hfi;
static bool g_core_ready;
static bool g_cp_ready;
static gpu_dma_buf_t g_rptr_shadow;
static gpu_dma_buf_t g_gpu_ring;
static gpu_dma_buf_t g_gpu_scratch;
static gpu_dma_buf_t g_gpu_ib;
static gpu_dma_buf_t g_sqe_bo;
static uint8_t g_sqe_fw[SQE_FW_SIZE];
static bool g_sqe_loaded;
static gpu_dma_buf_t g_zap_meta;
static gpu_dma_buf_t g_zap_payload;
static uint8_t g_zap_fw[ZAP_FW_MAX];
static uint32_t g_ring_wptr;
static uint32_t g_fence_seq;
static uint8_t g_gmu_fw[GMU_FW_SIZE];
typedef struct {
    uint32_t addr;
    uint32_t size;
    const uint8_t *data;
} gmu_fw_block_t;
static gmu_fw_block_t g_gmu_fw_blocks[4];
static uint32_t g_gmu_fw_block_count;
static bool g_gmu_fw_loaded;
static bool g_gmu_rpmh_ready;
static bool g_gmu_booted;

typedef struct {
    uint32_t version;
    uint32_t size;
    uint32_t qhdr0_offset;
    uint32_t qhdr_size;
    uint32_t num_queues;
    uint32_t active_queues;
} hfi_qtbl_t;

typedef struct {
    uint32_t status;
    uint32_t iova;
    uint32_t type;
    uint32_t size;
    uint32_t msg_size;
    uint32_t dropped;
    uint32_t rx_watermark;
    uint32_t tx_watermark;
    uint32_t rx_request;
    uint32_t tx_request;
    uint32_t read_index;
    uint32_t write_index;
} hfi_qhdr_t;

static volatile hfi_qhdr_t *g_hfi_cmd_hdr;
static volatile hfi_qhdr_t *g_hfi_rsp_hdr;
static volatile uint32_t *g_hfi_cmd_data;
static volatile uint32_t *g_hfi_rsp_data;
static uint32_t g_hfi_seq;

typedef struct {
    uint32_t control;
    uint32_t status;
    uint32_t cmd_enable;
    uint32_t msg;
} rpmh_layout_t;

static rpmh_layout_t g_rpmh;

/* ---- register / time helpers ------------------------------------------- */

static inline uint32_t rd32(uintptr_t address) {
    return *(volatile uint32_t *)address;
}

static inline void wr32(uintptr_t address, uint32_t value) {
    *(volatile uint32_t *)address = value;
}

static inline void update32(uintptr_t address, uint32_t mask, uint32_t value) {
    wr32(address, (rd32(address) & ~mask) | (value & mask));
}

void gpu_dmb(void) {
    __asm__ volatile("dmb sy" ::: "memory");
}

uintptr_t gpu_mmio_base(void) {
    return g_gpu_va;
}

uint32_t gpu_mmio_read(uintptr_t address) {
    return rd32(address);
}

void gpu_mmio_write(uintptr_t address, uint32_t value) {
    wr32(address, value);
}

static inline uintptr_t gpu_reg(uint32_t offset) {
    return g_gpu_va + offset;
}

static inline uintptr_t gpucc_reg(uint32_t offset) {
    return g_gpu_va + ADRENO_GPUCC_OFF + offset;
}

static inline uintptr_t gmu_reg(uint32_t word) {
    return g_gpu_va + ADRENO_GMU_OFF + ((uintptr_t)word << 2);
}

static inline uintptr_t core_reg(uint32_t word) {
    return g_gpu_va + ADRENO_CORE_OFF + ((uintptr_t)word << 2);
}

static inline uint32_t core_rd(uint32_t word) {
    return rd32(core_reg(word));
}

static inline void core_wr(uint32_t word, uint32_t value) {
    wr32(core_reg(word), value);
}

static inline void core_wr64(uint32_t word, uint64_t value) {
    core_wr(word, (uint32_t)value);
    core_wr(word + 1u, (uint32_t)(value >> 32));
}

static inline uintptr_t rscc_reg(uint32_t word) {
    return g_gpu_va + ADRENO_RSCC_OFF + ((uintptr_t)word << 2);
}

static inline unsigned long long gpu_counter_value(void) {
    unsigned long long value;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

static inline unsigned long long gpu_counter_freq(void) {
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq;
}

void gpu_delay_us(unsigned microseconds) {
    if (microseconds == 0) {
        return;
    }
    if (microseconds >= 1000u) {
        unsigned long ticks = (microseconds + 999u) / 1000u;
        if (mk_sleep_ticks(ticks) == 0) {
            return;
        }
    }
    unsigned long long freq = gpu_counter_freq();
    if (freq) {
        unsigned long long want =
            (freq * (unsigned long long)microseconds + 999999ULL) / 1000000ULL;
        if (!want) {
            want = 1;
        }
        unsigned long long start = gpu_counter_value();
        while ((gpu_counter_value() - start) < want) {
            __asm__ volatile("nop");
        }
        return;
    }
    if (microseconds >= 1000u) {
        (void)mk_sleep_ticks((unsigned long)((microseconds + 999u) / 1000u));
    }
}

static char g_log_buf[16384];
static unsigned long g_log_len;
static int g_log_dirty;

void gpu_log_flush(void) {
    /* Logs are delivered through console; no direct filesystem writes. */
}

void gpu_log(const char *format, ...) {
    char line[GPU_LOG_LINE];
    int used = snprintf(line, sizeof(line), "[gpu] ");
    va_list ap;

    if (used < 0) {
        return;
    }
    if (used > (int)sizeof(line) - 1) {
        used = (int)sizeof(line) - 1;
    }
    va_start(ap, format);
    int add = vsnprintf(line + used, sizeof(line) - (size_t)used, format, ap);
    va_end(ap);
    if (add > 0) {
        int room = (int)sizeof(line) - used - 1;
        if (add > room) {
            add = room;
        }
        used += add;
    }
    if (used > 0) {
        (void)mk_console_write(line, (unsigned long)used);
        for (int i = 0; i < used && g_log_len < sizeof(g_log_buf); i++) {
            g_log_buf[g_log_len++] = line[i];
        }
        g_log_dirty = 1;
    }
}

/* ---- cmd-db ------------------------------------------------------------- */

static uint32_t cmd_db_word(uint32_t offset) {
    return rd32(g_cmd_db_va + (offset & ~3u));
}

static unsigned char cmd_db8(uint32_t offset) {
    uint32_t value = cmd_db_word(offset);
    return (unsigned char)((value >> ((offset & 3u) * 8u)) & 0xffu);
}

static uint16_t cmd_db16(uint32_t offset) {
    uint32_t value = cmd_db_word(offset);
    return (uint16_t)((value >> ((offset & 2u) * 8u)) & 0xffffu);
}

static uint32_t cmd_db32(uint32_t offset) {
    return cmd_db_word(offset);
}

static int cmd_db_find(const char *id, uint32_t *addr, uint32_t *aux_off,
                       uint32_t *aux_len) {
    size_t name_len = strlen(id);
    if (name_len > 8) {
        return -1;
    }
    if (cmd_db32(4) != CMD_DB_MAGIC) {
        return -1;
    }
    for (unsigned bank = 0; bank < CMD_DB_MAX_SLAVES; bank++) {
        uint32_t rsc = CMD_DB_RSC_OFFSET + bank * CMD_DB_RSC_SIZE;
        if (!cmd_db16(rsc)) {
            break;
        }
        uint32_t hoff = cmd_db16(rsc + 2u);
        uint32_t doff = cmd_db16(rsc + 4u);
        uint32_t count = cmd_db16(rsc + 6u);
        uint32_t start = CMD_DB_DATA_OFFSET + hoff;
        if (start >= CMD_DB_SIZE ||
            count > (CMD_DB_SIZE - start) / CMD_DB_ENTRY_SIZE) {
            return -1;
        }
        for (uint32_t i = 0; i < count; i++) {
            uint32_t entry = start + i * CMD_DB_ENTRY_SIZE;
            unsigned j;
            for (j = 0; j < 8; j++) {
                unsigned char expected =
                    j < name_len ? (unsigned char)id[j] : (unsigned char)0;
                if (cmd_db8(entry + j) != expected) {
                    break;
                }
            }
            if (j == 8) {
                if (addr) {
                    *addr = cmd_db32(entry + 16u);
                }
                if (aux_off) {
                    *aux_off = CMD_DB_DATA_OFFSET + doff + cmd_db16(entry + 22u);
                }
                if (aux_len) {
                    *aux_len = cmd_db16(entry + 20u);
                }
                return 0;
            }
        }
    }
    return -1;
}

/* ---- RPMh / APPS RSC ---------------------------------------------------- */

static int rpmh_init_layout(void) {
    uint32_t id = rd32(g_rsc_va);
    unsigned major = (id >> 16) & 0xffu;
    unsigned minor = (id >> 8) & 0xffu;
    if (major == 2) {
        g_rpmh.control = 0x14;
        g_rpmh.status = 0x18;
        g_rpmh.cmd_enable = 0x1c;
        g_rpmh.msg = 0x30;
    } else if (major == 3) {
        g_rpmh.control = 0x24;
        g_rpmh.status = 0x28;
        g_rpmh.cmd_enable = 0x2c;
        g_rpmh.msg = 0x34;
    } else {
        gpu_log("unsupported RPMh RSC id=0x%08x\n", id);
        return -1;
    }
    gpu_log("rpmh rsc id=0x%08x v%u.%u\n", id, major, minor);
    return 0;
}

static int rpmh_sync_reg(uintptr_t address, uint32_t value) {
    wr32(address, value);
    for (unsigned i = 0; i < 1000; i++) {
        if (rd32(address) == value) {
            return 0;
        }
        gpu_delay_us(10);
    }
    return -1;
}

static int rpmh_write_owned(uint32_t address, uint32_t value) {
    uintptr_t tcs = g_rsc_va + RSC_TCS_OFFSET;
    uintptr_t msg = tcs + g_rpmh.msg;
    uintptr_t irq_enable = g_rsc_va + RSC_TCS_OFFSET + RSC_IRQ_ENABLE;
    uintptr_t irq_status = g_rsc_va + RSC_TCS_OFFSET + RSC_IRQ_STATUS;
    uintptr_t irq_clear = g_rsc_va + RSC_TCS_OFFSET + RSC_IRQ_CLEAR;
    uint32_t saved_msg[3] = {rd32(msg), rd32(msg + 4), rd32(msg + 8)};
    uint32_t saved_irq = rd32(irq_enable);
    uint32_t control = rd32(tcs + g_rpmh.control);
    uint32_t status = rd32(tcs + g_rpmh.status);
    uint32_t cmd_enable = rd32(tcs + g_rpmh.cmd_enable);
    uint32_t stale_irq;

    if (!(status & 1u)) {
        gpu_log("RPMh TCS not idle status=0x%08x addr=0x%08x\n", status,
                address);
        return -1;
    }
    /* UEFI may hand off TCS0 with the AMC enable/trigger latch still set
     * even though the TCS is idle (status bit 0).  Normalize before submit. */
    if (control & (RPMH_AMC_EN | RPMH_AMC_TRIG)) {
        gpu_log("RPMh stale control=0x%08x addr=0x%08x, normalizing\n",
                control, address);
        if (control & RPMH_AMC_TRIG) {
            control &= ~RPMH_AMC_TRIG;
            if (rpmh_sync_reg(tcs + g_rpmh.control, control)) {
                gpu_log("RPMh cannot clear trigger control=0x%08x\n",
                        rd32(tcs + g_rpmh.control));
                return -1;
            }
        }
        if (control & RPMH_AMC_EN) {
            control &= ~RPMH_AMC_EN;
            if (rpmh_sync_reg(tcs + g_rpmh.control, control)) {
                gpu_log("RPMh cannot clear enable control=0x%08x\n",
                        rd32(tcs + g_rpmh.control));
                return -1;
            }
        }
    }
    uint32_t idle_control = control & ~(RPMH_AMC_EN | RPMH_AMC_TRIG);
    stale_irq = rd32(irq_status);
    if (stale_irq & 1u) {
        wr32(irq_clear, 1u);
        for (unsigned i = 0; i < 1000 && (rd32(irq_status) & 1u); i++) {
            gpu_delay_us(10);
        }
        if (rd32(irq_status) & 1u) {
            gpu_log("RPMh stale IRQ cannot clear status=0x%08x\n",
                    rd32(irq_status));
            return -1;
        }
    }
    if (cmd_enable && rpmh_sync_reg(tcs + g_rpmh.cmd_enable, 0)) {
        return -1;
    }
    if (rpmh_sync_reg(tcs + g_rpmh.control, idle_control)) {
        return -1;
    }
    wr32(irq_clear, 1u);
    wr32(irq_enable, saved_irq | 1u);
    wr32(msg, RPMH_WRITE_RESP_MSGID);
    wr32(msg + 4, address);
    wr32(msg + 8, value);
    gpu_dmb();
    if (rpmh_sync_reg(tcs + g_rpmh.cmd_enable, 1) ||
        rpmh_sync_reg(tcs + g_rpmh.control, idle_control | RPMH_AMC_EN)) {
        gpu_log("RPMh vote command sync failed addr=0x%08x\n", address);
        return -1;
    }
    wr32(tcs + g_rpmh.control, idle_control | RPMH_AMC_EN | RPMH_AMC_TRIG);
    gpu_dmb();
    for (unsigned i = 0; i < 2000 && !(rd32(irq_status) & 1u); i++) {
        gpu_delay_us(1000);
    }
    if (!(rd32(irq_status) & 1u)) {
        gpu_log("RPMh vote IRQ timeout addr=0x%08x value=%u irq_status=0x%08x "
                "cmd_status=0x%08x\n",
                address, value, rd32(irq_status), rd32(msg + 12));
        return -1;
    }
    if (rpmh_sync_reg(tcs + g_rpmh.control, idle_control | RPMH_AMC_EN) ||
        rpmh_sync_reg(tcs + g_rpmh.control, idle_control) ||
        rpmh_sync_reg(tcs + g_rpmh.cmd_enable, 0)) {
        gpu_log("RPMh cleanup failed addr=0x%08x\n", address);
        return -1;
    }
    wr32(msg, saved_msg[0]);
    wr32(msg + 4, saved_msg[1]);
    wr32(msg + 8, saved_msg[2]);
    wr32(irq_enable, saved_irq);
    wr32(irq_clear, 1u);
    for (unsigned i = 0; i < 1000; i++) {
        if (!(rd32(irq_status) & 1u) && (rd32(tcs + g_rpmh.status) & 1u)) {
            return 0;
        }
        gpu_delay_us(10);
    }
    return -1;
}

static int vote_pd(const char *id) {
    uint32_t addr = 0, aux = 0, len = 0;
    if (cmd_db_find(id, &addr, &aux, &len) != 0 || addr == 0 ||
        aux >= CMD_DB_SIZE) {
        gpu_log("rpmh %s not in cmd-db\n", id);
        return -1;
    }
    if (len > CMD_DB_SIZE - aux) {
        len = CMD_DB_SIZE - aux;
    }
    uint32_t n = len / 2u;
    uint32_t count = n;
    for (uint32_t i = 1; i < n; i++) {
        if (cmd_db16(aux + i * 2u) == 0) {
            count = i;
            break;
        }
    }
    if (count == 0) {
        count = 1;
    }
    uint32_t corner = count - 1;
    int rc = rpmh_write_owned(addr, corner);
    gpu_log("rpmh %s addr=0x%08x levels=%u corner=%u %s\n", id, addr, count,
            corner, rc == 0 ? "ok" : "FAIL");
    return rc;
}

/* ---- GCC / GPUCC power -------------------------------------------------- */

static int gcc_gpu_clocks(void) {
    if (!g_gcc_va) {
        return -1;
    }
    update32(g_gcc_va + GCC_GPU_GPLL0,
             GCC_GPU_GPLL0_EN | GCC_GPU_GPLL0_DIV,
             GCC_GPU_GPLL0_EN | GCC_GPU_GPLL0_DIV);
    update32(g_gcc_va + GCC_DDRSS_GPU_AXI, BRANCH_EN, BRANCH_EN);
    update32(g_gcc_va + GCC_GPU_MEMNOC, BRANCH_EN, BRANCH_EN);
    update32(g_gcc_va + GCC_GPU_SNOC_DVM, BRANCH_EN, BRANCH_EN);
    gpu_delay_us(10000);
    uint32_t gpll0 = rd32(g_gcc_va + GCC_GPU_GPLL0);
    gpu_log("gcc gpll0=0x%08x axi=0x%08x memnoc=0x%08x dvm=0x%08x\n", gpll0,
            rd32(g_gcc_va + GCC_DDRSS_GPU_AXI),
            rd32(g_gcc_va + GCC_GPU_MEMNOC),
            rd32(g_gcc_va + GCC_GPU_SNOC_DVM));
    if ((gpll0 & (GCC_GPU_GPLL0_EN | GCC_GPU_GPLL0_DIV)) !=
        (GCC_GPU_GPLL0_EN | GCC_GPU_GPLL0_DIV)) {
        return -1;
    }
    return 0;
}

static int branch_on(uint32_t value) {
    if (!(value & BRANCH_OFF)) {
        return 1;
    }
    return ((value >> FSM_SHIFT) & FSM_MASK) == FSM_ON;
}

static int branch_enable(uint32_t offset) {
    uintptr_t reg = gpucc_reg(offset);
    update32(reg, BRANCH_EN, BRANCH_EN);
    for (unsigned i = 0; i < 1000; i++) {
        if (branch_on(rd32(reg))) {
            return 0;
        }
        gpu_delay_us(1);
    }
    gpu_log("gpucc branch 0x%04x not on (0x%08x)\n", offset, rd32(reg));
    return -1;
}

static int cx_gdsc_on(void) {
    uintptr_t gdscr = gpucc_reg(GPUCC_CX_GDSCR);
    uintptr_t gdsc_hw = gpucc_reg(GPUCC_CX_GDSC_HW);

    update32(gdscr, GDSC_SW_COLLAPSE, 0);
    gpu_delay_us(1);
    for (unsigned i = 0; i < 1000; i++) {
        if (rd32(gdsc_hw) & GDSC_PWR_ON) {
            break;
        }
        gpu_delay_us(1);
    }
    if (!(rd32(gdsc_hw) & GDSC_PWR_ON)) {
        gpu_log("gpucc cx_gdsc not on (0x%08x)\n", rd32(gdsc_hw));
        return -1;
    }
    update32(gdscr, GDSC_RETAIN_MEM | GDSC_RETAIN_PERIPH,
             GDSC_RETAIN_MEM | GDSC_RETAIN_PERIPH);
    gpu_delay_us(1);
    update32(gdscr, GDSC_RETAIN_FF, GDSC_RETAIN_FF);
    gpu_log("gpucc cx_gdsc=0x%08x hw=0x%08x\n", rd32(gdscr), rd32(gdsc_hw));
    return 0;
}

static int rcg_enable(uint32_t cmd_off, uint32_t cfg_off, uint32_t value) {
    uintptr_t cmd = gpucc_reg(cmd_off);
    uintptr_t cfg = gpucc_reg(cfg_off);

    update32(cmd, 1u << 1, 1u << 1); /* CMD_ROOT_EN */
    for (unsigned i = 0; i < 1000; i++) {
        if (!(rd32(cmd) & (1u << 31))) { /* CMD_ROOT_OFF */
            break;
        }
        gpu_delay_us(1);
    }
    if (rd32(cmd) & (1u << 31)) {
        gpu_log("gpucc rcg 0x%04x root off (0x%08x)\n", cmd_off, rd32(cmd));
        return -1;
    }
    wr32(cfg, value);
    update32(cmd, 1u, 1u); /* CMD_UPDATE */
    for (unsigned i = 0; i < 1000; i++) {
        if (!(rd32(cmd) & 1u)) {
            break;
        }
        gpu_delay_us(1);
    }
    if (rd32(cmd) & 1u) {
        gpu_log("gpucc rcg 0x%04x update stuck\n", cmd_off);
        return -1;
    }
    return 0;
}

static uint32_t gpu_power_up(void) {
    uint32_t state = 0;

    if (g_cmd_db_va && g_rsc_va) {
        if (rpmh_init_layout() == 0) {
            if (vote_pd("cx.lvl") == 0) {
                state |= GPU_POWER_RPMH_CX;
            }
            if (vote_pd("gfx.lvl") == 0) {
                state |= GPU_POWER_RPMH_GFX;
            }
        }
    } else {
        gpu_log("rpmh cmd-db/RSC unavailable, skipping cx/gfx votes\n");
    }
    /* GPUCC/core live in the gfx power domain; touching them before both
     * RPMh votes succeed can stall the interconnect.  Degrade to a probe
     * that only records the failed stages. */
    if ((state & (GPU_POWER_RPMH_CX | GPU_POWER_RPMH_GFX)) !=
        (GPU_POWER_RPMH_CX | GPU_POWER_RPMH_GFX)) {
        gpu_log("power: rpmh votes missing, skipping gcc/gpucc/core\n");
        return state;
    }

    if (gcc_gpu_clocks() == 0) {
        state |= GPU_POWER_GCC;
    } else {
        gpu_log("gcc GPU parents not ready, skipping gpucc\n");
        return state;
    }

    if (cx_gdsc_on() == 0) {
        state |= GPU_POWER_CX_GDSC;
    } else {
        gpu_log("cx GDSC power up failed\n");
    }

    if (rcg_enable(GPUCC_GMU_RCG_CMD, GPUCC_GMU_RCG_CFG, (6u << 8) | 2u) == 0) {
        state |= GPU_POWER_GMU_RCG;
    } else {
        gpu_log("gmu rcg failed\n");
    }
    if (rcg_enable(GPUCC_HUB_RCG_CMD, GPUCC_HUB_RCG_CFG, (5u << 8) | 5u) == 0) {
        state |= GPU_POWER_HUB_RCG;
    } else {
        gpu_log("hub rcg failed\n");
    }

    int leaves_ok = 1;
    static const uint32_t leaves[] = {
        GPUCC_CXO_CLK, GPUCC_AHB_CLK, GPUCC_HUB_AON_CLK,
        GPUCC_HUB_CX_INT_CLK, GPUCC_CX_GMU_CLK, GPUCC_SMMU_VOTE,
    };
    for (unsigned i = 0; i < sizeof(leaves) / sizeof(leaves[0]); i++) {
        if (branch_enable(leaves[i]) != 0) {
            leaves_ok = 0;
        }
    }
    update32(gpucc_reg(GPUCC_CB_CLK), BRANCH_EN, BRANCH_EN);
    gpu_dmb();
    if (leaves_ok) {
        state |= GPU_POWER_LEAVES;
        if (branch_on(rd32(gpucc_reg(GPUCC_CB_CLK)))) {
            state |= GPU_POWER_CB_CLK;
        }
    }
    gpu_log("pwr gmu_rcg=0x%08x/0x%08x hub_rcg=0x%08x/0x%08x "
            "leaves cxo=0x%08x ahb=0x%08x aon=0x%08x int=0x%08x "
            "cxgmu=0x%08x smmu=0x%08x cb=0x%08x\n",
            rd32(gpucc_reg(GPUCC_GMU_RCG_CMD)),
            rd32(gpucc_reg(GPUCC_GMU_RCG_CFG)),
            rd32(gpucc_reg(GPUCC_HUB_RCG_CMD)),
            rd32(gpucc_reg(GPUCC_HUB_RCG_CFG)),
            rd32(gpucc_reg(GPUCC_CXO_CLK)),
            rd32(gpucc_reg(GPUCC_AHB_CLK)),
            rd32(gpucc_reg(GPUCC_HUB_AON_CLK)),
            rd32(gpucc_reg(GPUCC_HUB_CX_INT_CLK)),
            rd32(gpucc_reg(GPUCC_CX_GMU_CLK)),
            rd32(gpucc_reg(GPUCC_SMMU_VOTE)),
            rd32(gpucc_reg(GPUCC_CB_CLK)));
    return state;
}

static void gpu_probe(void) {
    memset(&g_info, 0, sizeof(g_info));
    if ((g_power_state &
         (GPU_POWER_RPMH_CX | GPU_POWER_RPMH_GFX | GPU_POWER_GCC |
          GPU_POWER_CX_GDSC)) !=
        (GPU_POWER_RPMH_CX | GPU_POWER_RPMH_GFX | GPU_POWER_GCC |
         GPU_POWER_CX_GDSC)) {
        g_info.power_state = g_power_state;
        gpu_log("probe skipped: GPU power not ready\n");
        return;
    }
    g_power_state |= GPU_POWER_PROBED;
    if (g_gmu_booted) {
        g_power_state |= GPU_POWER_GMU_BOOT | GPU_POWER_CHIP_MATCH;
        g_info.chip_id = ADRENO_A690_CHIP_ID;
    }
    if (g_cp_ready) {
        g_power_state |= GPU_POWER_CP_READY;
    }
    g_info.gmu_rcg_cfg = rd32(gpucc_reg(GPUCC_GMU_RCG_CFG));
    g_info.hub_rcg_cfg = rd32(gpucc_reg(GPUCC_HUB_RCG_CFG));
    g_info.cx_gdsc = rd32(gpucc_reg(GPUCC_CX_GDSCR));
    g_info.cx_gdsc_hw = rd32(gpucc_reg(GPUCC_CX_GDSC_HW));
    g_info.power_state = g_power_state;

    uint32_t hfi_ver =
        g_gmu_booted ? rd32(gmu_reg(GMU_HFI_VERSION_INFO)) : 0;
    uint32_t vbif_ver =
        g_gmu_booted ? rd32(gpu_reg(0x3000u * 4u)) : 0;
    uint32_t gcc_gpll0 = g_gcc_va ? rd32(g_gcc_va + GCC_GPU_GPLL0) : 0;
    uint32_t gcc_axi = g_gcc_va ? rd32(g_gcc_va + GCC_DDRSS_GPU_AXI) : 0;
    uint32_t gcc_memnoc = g_gcc_va ? rd32(g_gcc_va + GCC_GPU_MEMNOC) : 0;
    gpu_log("probe chip=0x%08x power=0x%03x gmu_rcg=0x%08x hub_rcg=0x%08x "
            "cx_gdsc=0x%08x/0x%08x\n",
            g_info.chip_id, g_info.power_state, g_info.gmu_rcg_cfg,
            g_info.hub_rcg_cfg, g_info.cx_gdsc, g_info.cx_gdsc_hw);
    gpu_log("state hfi_ver=0x%08x vbif_ver=0x%08x gpucc=0x%08x/0x%08x/0x%08x "
            "gcc=0x%08x/0x%08x/0x%08x\n",
            hfi_ver, vbif_ver, g_info.cx_gdsc, g_info.cx_gdsc_hw,
            rd32(gpucc_reg(GPUCC_CB_CLK)), gcc_gpll0, gcc_axi, gcc_memnoc);
    if (!g_gmu_booted) {
        gpu_log("gmu boot incomplete; running degraded (chip_id unknown)\n");
    }
}

/* ---- DMA buffers -------------------------------------------------------- */

#define GPU_DMA_ARENA_SIZE (16u * 1024u * 1024u)
static gpu_dma_buf_t g_gpu_dma_arena;
static uint32_t g_gpu_dma_arena_used;

static int gpu_dma_alloc_direct(gpu_dma_buf_t *buf, uint32_t rounded,
                                unsigned long align, const char *name) {
    long va = mk_dma_alloc(rounded, align);
    if (va <= 0) {
        gpu_log("dma %s alloc 0x%x failed (%ld)\n", name, rounded, va);
        return -1;
    }
    long pa = mk_phys((const void *)(uintptr_t)va);
    if (pa <= 0) {
        gpu_log("dma %s phys failed (%ld)\n", name, pa);
        return -1;
    }
    memset((void *)(uintptr_t)va, 0, rounded);
    buf->va = (uint8_t *)(uintptr_t)va;
    buf->pa = (uint64_t)pa;
    buf->size = rounded;
    gpu_log("dma %s va=0x%lx pa=0x%llx size=0x%x\n", name,
            (unsigned long)va, (unsigned long long)buf->pa, rounded);
    return 0;
}

static int gpu_dma_arena_ensure(void) {
    if (g_gpu_dma_arena.va) {
        return 0;
    }
    long va = mk_dma_alloc(GPU_DMA_ARENA_SIZE, 1024u * 1024u);
    if (va <= 0) {
        gpu_log("dma arena alloc failed (%ld)\n", va);
        return -1;
    }
    long pa = mk_phys((const void *)(uintptr_t)va);
    if (pa <= 0) {
        gpu_log("dma arena phys failed (%ld)\n", pa);
        return -1;
    }
    g_gpu_dma_arena.va = (uint8_t *)(uintptr_t)va;
    g_gpu_dma_arena.pa = (uint64_t)pa;
    g_gpu_dma_arena.size = GPU_DMA_ARENA_SIZE;
    g_gpu_dma_arena_used = 0;
    gpu_log("dma arena va=0x%lx pa=0x%llx size=0x%x\n",
            (unsigned long)va, (unsigned long long)g_gpu_dma_arena.pa,
            (unsigned)GPU_DMA_ARENA_SIZE);
    return 0;
}

int gpu_dma_alloc(gpu_dma_buf_t *buf, uint32_t size,
                  const char *name) {
    uint32_t rounded = (size + 4095u) & ~4095u;
    if (rounded == 0 || rounded > 16u * 1024u * 1024u) {
        gpu_log("dma %s bad size 0x%x\n", name, size);
        return -1;
    }
    if (name && name[0] == 'g' && name[1] == 'm' && name[2] == 'u' &&
        name[3] == '-' && name[4] == 'i') {
        return gpu_dma_alloc_direct(buf, rounded, 1024u * 1024u, name);
    }
    if (gpu_dma_arena_ensure() == 0 &&
        rounded <= g_gpu_dma_arena.size - g_gpu_dma_arena_used) {
        uint8_t *va = g_gpu_dma_arena.va + g_gpu_dma_arena_used;
        uint64_t pa = g_gpu_dma_arena.pa + g_gpu_dma_arena_used;
        g_gpu_dma_arena_used += rounded;
        memset(va, 0, rounded);
        buf->va = va;
        buf->pa = pa;
        buf->size = rounded;
        gpu_log("dma %s va=0x%lx pa=0x%llx size=0x%x\n", name,
                (unsigned long)(uintptr_t)va, (unsigned long long)pa, rounded);
        return 0;
    }
    return gpu_dma_alloc_direct(buf, rounded, 1024u * 1024u, name);
}

static int gpu_gmu_memory_alloc(void) {
    if (g_gmu_icache.va) {
        return 0;
    }
    if (gpu_dma_alloc(&g_gmu_icache, ADRENO_GMU_ICACHE_SIZE, "gmu-icache") != 0 ||
        gpu_dma_alloc(&g_gmu_dummy, ADRENO_GMU_DUMMY_SIZE, "gmu-dummy") != 0 ||
        gpu_dma_alloc(&g_gmu_debug, ADRENO_GMU_DEBUG_SIZE, "gmu-debug") != 0 ||
        gpu_dma_alloc(&g_gmu_log, ADRENO_GMU_LOG_SIZE, "gmu-log") != 0 ||
        gpu_dma_alloc(&g_gmu_hfi, ADRENO_GMU_HFI_SIZE, "gmu-hfi") != 0) {
        return -1;
    }
    return 0;
}

static uint32_t fw_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int gpu_gmu_fw_read(void) {
    if (g_gmu_fw_loaded) {
        return 0;
    }
    oa_stat_t st;
    memset(&st, 0, sizeof(st));
    if (oa_stat(GMU_FW_PATH, &st) != 0 || st.size != GMU_FW_SIZE) {
        gpu_log("gmu fw stat failed (%s size=%u)\n", GMU_FW_PATH,
                (unsigned)st.size);
        return -1;
    }
    long fd = oa_open(GMU_FW_PATH, OA_O_RDONLY, 0);
    if (fd < 0) {
        gpu_log("gmu fw open failed (%ld)\n", fd);
        return -1;
    }
    uint32_t done = 0;
    while (done < GMU_FW_SIZE) {
        long n = oa_read((int)fd, g_gmu_fw + done, GMU_FW_SIZE - done);
        if (n <= 0) {
            break;
        }
        done += (uint32_t)n;
    }
    (void)oa_close((int)fd);
    if (done != GMU_FW_SIZE) {
        gpu_log("gmu fw short read %u/%u\n", done, GMU_FW_SIZE);
        return -1;
    }

    g_gmu_fw_block_count = 0;
    uint32_t off = 0;
    while (off + 16u <= GMU_FW_SIZE) {
        uint32_t addr = fw_rd32(g_gmu_fw + off);
        uint32_t size = fw_rd32(g_gmu_fw + off + 4);
        if (size > GMU_FW_SIZE - off - 16u) {
            break;
        }
        if (size != 0) {
            if (g_gmu_fw_block_count >= 4u) {
                gpu_log("gmu fw too many blocks\n");
                return -1;
            }
            gmu_fw_block_t *b = &g_gmu_fw_blocks[g_gmu_fw_block_count++];
            b->addr = addr;
            b->size = size;
            b->data = g_gmu_fw + off + 16u;
        }
        off += 16u + size;
    }
    static const uint32_t exp_addr[4] = {
        GMU_ITCM_BASE, GMU_ICACHE_LOAD_ADDR, 0x10007f98u, 0x10007fdcu,
    };
    static const uint32_t exp_size[4] = {
        0x1dcu, 0xd4c8u, 0x28u, 0x18u,
    };
    if (g_gmu_fw_block_count != 4u) {
        gpu_log("gmu fw bad block count %u\n", g_gmu_fw_block_count);
        return -1;
    }
    for (uint32_t i = 0; i < 4u; i++) {
        if (g_gmu_fw_blocks[i].addr != exp_addr[i] ||
            g_gmu_fw_blocks[i].size != exp_size[i]) {
            gpu_log("gmu fw block %u mismatch %x/%x\n", i,
                    g_gmu_fw_blocks[i].addr, g_gmu_fw_blocks[i].size);
            return -1;
        }
    }
    g_gmu_fw_loaded = true;
    gpu_log("gmu fw parsed: %s size=%u blocks=4\n", GMU_FW_PATH,
            GMU_FW_SIZE);
    return 0;
}

static int gpu_bcm_vote_peak(const char *name, uint32_t peak_kbps,
                             uint32_t buswidth) {
    uint32_t addr = 0, aux = 0, len = 0;
    if (cmd_db_find(name, &addr, &aux, &len) != 0 || addr == 0 ||
        len < 8u || buswidth == 0) {
        gpu_log("bcm %s missing in cmd-db\n", name);
        return -1;
    }
    uint32_t unit = cmd_db32(aux);
    uint32_t width = cmd_db16(aux + 4u);
    if (!unit || !width) {
        gpu_log("bcm %s invalid aux unit=%u width=%u\n", name, unit, width);
        return -1;
    }
    uint64_t scaled = (uint64_t)peak_kbps * width;
    scaled /= buswidth;
    scaled *= 1000u;
    scaled /= unit;
    if (!scaled) {
        scaled = 1;
    }
    uint32_t vote = scaled > 0x3fffu ? 0x3fffu : (uint32_t)scaled;
    uint32_t data = 0x60000000u | vote;
    int rc = rpmh_write_owned(addr, data);
    gpu_log("bcm %s addr=0x%08x unit=%u width=%u vote=0x%x %s\n", name,
            addr, unit, width, data, rc == 0 ? "ok" : "FAIL");
    return rc;
}

static int gpu_bcm_vote_acv(void) {
    uint32_t addr = 0, aux = 0, len = 0;
    if (cmd_db_find("ACV", &addr, &aux, &len) != 0 || addr == 0) {
        gpu_log("bcm ACV missing in cmd-db\n");
        return -1;
    }
    uint32_t data = 0x60000000u | (1u << 3);
    int rc = rpmh_write_owned(addr, data);
    gpu_log("bcm ACV addr=0x%08x vote=0x%x %s\n", addr, data,
            rc == 0 ? "ok" : "FAIL");
    return rc;
}

static int gpu_rpmh_interconnect_vote(void) {
    int rc = 0;
    if (gpu_bcm_vote_peak("SH0", 2736000u, 16u) != 0) {
        rc = -1;
    }
    if (gpu_bcm_vote_acv() != 0) {
        rc = -1;
    }
    if (gpu_bcm_vote_peak("MC0", 2736000u, 4u) != 0) {
        rc = -1;
    }
    return rc;
}

static int gpu_rscc_poll(uint32_t word, uint32_t mask, uint32_t want,
                         unsigned tries) {
    for (unsigned i = 0; i < tries; i++) {
        if ((rd32(rscc_reg(word)) & mask) == want) {
            return 0;
        }
        gpu_delay_us(10);
    }
    return -1;
}

static int gpu_gmu_rpmh_init(void) {
    if (g_gmu_rpmh_ready) {
        return 0;
    }
    if (!g_pdc_va) {
        gpu_log("rscc: pdc window unavailable\n");
        return -1;
    }
    wr32(rscc_reg(RSCC_RSC_STATUS0_DRV0), 1u << 24);
    wr32(rscc_reg(RSCC_PDC_SLAVE_ID_DRV0), 1);
    wr32(rscc_reg(RSCC_HIDDEN_TCS_CMD0_DATA), 0);
    wr32(rscc_reg(RSCC_HIDDEN_TCS_CMD0_ADDR), 0);
    wr32(rscc_reg(RSCC_HIDDEN_TCS_CMD0_DATA + 2u), 0);
    wr32(rscc_reg(RSCC_HIDDEN_TCS_CMD0_ADDR + 2u), 0);
    wr32(rscc_reg(RSCC_HIDDEN_TCS_CMD0_DATA + 4u), 0x80000000u);
    wr32(rscc_reg(RSCC_HIDDEN_TCS_CMD0_ADDR + 4u), 0);
    wr32(rscc_reg(RSCC_OVERRIDE_START_ADDR), 0);
    wr32(rscc_reg(RSCC_PDC_SEQ_START_ADDR), 0x4520u);
    wr32(rscc_reg(RSCC_PDC_MATCH_VALUE_LO), 0x4510u);
    wr32(rscc_reg(RSCC_PDC_MATCH_VALUE_HI), 0x4514u);
    static const uint32_t seq_mem[5] = {
        0xeaaae5a0u, 0xe1a1ebabu, 0xa2e0a581u, 0xecac82e2u, 0x0020edadu,
    };
    for (uint32_t i = 0; i < 5u; i++) {
        wr32(rscc_reg(RSCC_SEQ_MEM_0_DRV0 + i), seq_mem[i]);
    }
    gpu_log("rscc: write pdc\n");
    wr32(g_pdc_va + PDC_GPU_SEQ_START_ADDR_BYTE, 0);
    wr32(g_pdc_va + PDC_GPU_ENABLE_PDC_BYTE, 0x80000001u);
    gpu_dmb();

    wr32(gmu_reg(GMU_RSCC_CONTROL_REQ), 1);
    gpu_dmb();
    int parked = 0;
    for (unsigned i = 0; i < 2000; i++) {
        if (rd32(rscc_reg(RSCC_RSC_STATUS0_DRV0)) & (1u << 16)) {
            parked = 1;
            break;
        }
        gpu_delay_us(10);
    }
    wr32(gmu_reg(GMU_RSCC_CONTROL_REQ), 0);
    gpu_dmb();
    gpu_log("rscc init parked=%d status0=0x%08x ack=0x%08x busy=0x%08x\n",
            parked, rd32(rscc_reg(RSCC_RSC_STATUS0_DRV0)),
            rd32(gmu_reg(GMU_RSCC_CONTROL_ACK)),
            rd32(rscc_reg(RSCC_SEQ_BUSY_DRV0)));
    if (!parked) {
        return -1;
    }
    if (gpu_rpmh_interconnect_vote() != 0) {
        gpu_log("initial interconnect vote failed\n");
        return -1;
    }
    g_gmu_rpmh_ready = true;
    return 0;
}

static int gpu_gmu_poll(uint32_t word, uint32_t mask, uint32_t want,
                        unsigned tries, unsigned delay_us) {
    for (unsigned i = 0; i < tries; i++) {
        if ((rd32(gmu_reg(word)) & mask) == want) {
            return 0;
        }
        gpu_delay_us(delay_us);
    }
    return (rd32(gmu_reg(word)) & mask) == want ? 0 : -1;
}

static int gpu_rpmh_arc_vote(const char *id, uint32_t level,
                             uint32_t *vote) {
    uint32_t pri_off = 0, pri_len = 0, sec_off = 0, sec_len = 0;
    if (!id || !vote) {
        return -1;
    }
    if (cmd_db_find(id, 0, &pri_off, &pri_len) != 0 ||
        cmd_db_find("mx.lvl", 0, &sec_off, &sec_len) != 0) {
        gpu_log("arc vote %s/mx.lvl missing\n", id);
        return -1;
    }
    uint32_t pri_count = pri_len / 2u;
    uint32_t sec_count = sec_len / 2u;
    if (!pri_count || !sec_count || pri_count > 256u || sec_count > 256u) {
        return -1;
    }
    uint32_t pindex = 0, sindex = 0;
    uint32_t i;
    for (i = 0; i < pri_count; i++) {
        if (cmd_db16(pri_off + i * 2u) >= level) {
            pindex = i;
            break;
        }
    }
    if (i == pri_count) {
        gpu_log("arc vote %s no level >= %u\n", id, level);
        return -1;
    }
    for (i = 0; i < sec_count; i++) {
        uint32_t sec_level = cmd_db16(sec_off + i * 2u);
        if (sec_level >= level) {
            sindex = i;
            break;
        }
        if (sec_level) {
            sindex = i;
        }
    }
    uint32_t primary_level = cmd_db16(pri_off + pindex * 2u);
    *vote = ((primary_level & 0xffffu) << 16) |
            ((sindex & 0xffu) << 8) | (pindex & 0xffu);
    return 0;
}

static int gpu_hfi_write_queue(const uint32_t *data, uint32_t dwords) {
    volatile hfi_qhdr_t *h = g_hfi_cmd_hdr;
    volatile uint32_t *q = g_hfi_cmd_data;
    if (!h || !q) {
        return -1;
    }
    uint32_t size = h->size;
    if (!size || size > 1024u) {
        return -1;
    }
    uint32_t space = (h->read_index - h->write_index - 1u) & (size - 1u);
    if (space < dwords) {
        h->dropped = h->dropped + 1u;
        return -1;
    }
    uint32_t idx = h->write_index;
    for (uint32_t i = 0; i < dwords; i++) {
        q[idx] = data[i];
        idx = (idx + 1u) % size;
    }
    while (idx & 3u) {
        q[idx] = 0xfafafafau;
        idx = (idx + 1u) % size;
    }
    h->write_index = idx;
    gpu_dmb();
    wr32(gmu_reg(GMU_HOST2GMU_INTR_SET), 0x01u);
    return 0;
}

static int gpu_hfi_read_queue(uint32_t *out, uint32_t max_dwords) {
    volatile hfi_qhdr_t *h = g_hfi_rsp_hdr;
    volatile uint32_t *q = g_hfi_rsp_data;
    if (!h || !q) {
        return -1;
    }
    if (h->read_index == h->write_index) {
        h->rx_request = 1;
        return 0;
    }
    uint32_t size = h->size;
    if (!size || size > 1024u) {
        return -1;
    }
    uint32_t idx = h->read_index;
    uint32_t hdr = q[idx];
    uint32_t count = (hdr >> 8) & 0xffu;
    if (count > max_dwords || count > size) {
        return -1;
    }
    for (uint32_t i = 0; i < count; i++) {
        out[i] = q[idx];
        idx = (idx + 1u) % size;
    }
    idx = ((idx + 3u) & ~3u) % size;
    h->read_index = idx;
    return (int)count;
}

typedef struct {
    uint32_t header;
    uint32_t ret_header;
    uint32_t error;
    uint32_t payload[16];
} hfi_response_t;

static int gpu_hfi_wait_ack(uint32_t id, uint32_t seqnum,
                            uint32_t *payload, uint32_t payload_size) {
    hfi_response_t resp;
    for (int rounds = 0; rounds < 8; rounds++) {
        if (!(rd32(gmu_reg(GMU_GMU2HOST_INTR_INFO)) &
              GMU_GMU2HOST_INFO_MSGQ)) {
            if (gpu_gmu_poll(GMU_GMU2HOST_INTR_INFO,
                             GMU_GMU2HOST_INFO_MSGQ,
                             GMU_GMU2HOST_INFO_MSGQ, 2000, 1000) != 0) {
                gpu_log("hfi ack timeout id=%u seq=%u info=0x%08x ao=0x%08x "
                        "init=0x%08x busy=0x%08x\n",
                        id, seqnum,
                        rd32(gmu_reg(GMU_GMU2HOST_INTR_INFO)),
                        rd32(gmu_reg(GMU_AO_HOST_INTR_STATUS)),
                        rd32(gmu_reg(GMU_CM3_FW_INIT_RESULT)),
                        rd32(gmu_reg(GMU_CM3_FW_BUSY)));
                return -1;
            }
        }
        wr32(gmu_reg(GMU_GMU2HOST_INTR_CLR), GMU_GMU2HOST_INFO_MSGQ);
        memset(&resp, 0, sizeof(resp));
        int n = gpu_hfi_read_queue((uint32_t *)&resp,
                                   (uint32_t)(sizeof(resp) / 4u));
        if (n <= 0) {
            continue;
        }
        if ((resp.header & 0xffu) == 100u) {
            gpu_log("hfi fw error id=%u code=%u header=0x%08x\n", id,
                    resp.ret_header, resp.header);
            continue;
        }
        if (((resp.ret_header >> 20) & 0xfffu) != seqnum) {
            gpu_log("hfi ack mismatch id=%u seq=%u header=0x%08x ret=0x%08x\n",
                    id, seqnum, resp.header, resp.ret_header);
            continue;
        }
        if (resp.error) {
            gpu_log("hfi ack error id=%u seq=%u err=%u\n", id, seqnum,
                    resp.error);
            return -1;
        }
        if (payload && payload_size) {
            uint32_t copy = payload_size < sizeof(resp.payload)
                                ? payload_size
                                : (uint32_t)sizeof(resp.payload);
            memcpy(payload, resp.payload, copy);
        }
        return 0;
    }
    return -1;
}

static int gpu_hfi_send(uint32_t id, void *msg, uint32_t size_bytes) {
    uint32_t *words = (uint32_t *)msg;
    uint32_t dwords = size_bytes / 4u;
    uint32_t seqnum = (g_hfi_seq = (g_hfi_seq + 1u) % 0xfffu);
    words[0] = (seqnum << 20) | (dwords << 8) | (id & 0xffu);
    if (gpu_hfi_write_queue(words, dwords) != 0) {
        gpu_log("hfi send id=%u seq=%u queue full\n", id, seqnum);
        return -1;
    }
    return gpu_hfi_wait_ack(id, seqnum, 0, 0);
}

static void gpu_hfi_init(void) {
    uint8_t *base = g_gmu_hfi.va;
    memset(base, 0, g_gmu_hfi.size);
    hfi_qtbl_t *tbl = (hfi_qtbl_t *)base;
    hfi_qhdr_t *hdrs = (hfi_qhdr_t *)(base + sizeof(*tbl));
    g_hfi_cmd_hdr = (volatile hfi_qhdr_t *)&hdrs[0];
    g_hfi_rsp_hdr = (volatile hfi_qhdr_t *)&hdrs[1];
    g_hfi_cmd_data = (volatile uint32_t *)(base + 4096u);
    g_hfi_rsp_data = (volatile uint32_t *)(base + 8192u);

    tbl->version = 0;
    tbl->size = (uint32_t)(sizeof(*tbl) + 2u * sizeof(hfi_qhdr_t));
    tbl->qhdr0_offset = (uint32_t)(sizeof(*tbl) >> 2);
    tbl->qhdr_size = (uint32_t)(sizeof(hfi_qhdr_t) >> 2);
    tbl->num_queues = 2;
    tbl->active_queues = 2;

    for (uint32_t id = 0; id < 2u; id++) {
        volatile hfi_qhdr_t *h = &hdrs[id];
        h->iova = ADRENO_GMU_HFI_IOVA + 4096u + id * 4096u;
        h->type = (10u << 8) | id;
        h->status = 1;
        h->size = 4096u >> 2;
        h->msg_size = 0;
        h->dropped = 0;
        h->rx_watermark = 1;
        h->tx_watermark = 1;
        h->rx_request = 1;
        h->tx_request = 0;
        h->read_index = 0;
        h->write_index = 0;
    }
    g_hfi_seq = 0;
    gpu_dmb();
    gpu_log("hfi table iova=0x%x size=%u qhdr=%u/%u\n",
            ADRENO_GMU_HFI_IOVA, tbl->size, tbl->qhdr0_offset,
            tbl->qhdr_size);
}

typedef struct {
    uint32_t header;
    uint32_t num_gpu_levels;
    uint32_t num_gmu_levels;
    struct {
        uint32_t vote;
        uint32_t acd;
        uint32_t freq;
    } gx_votes[16];
    struct {
        uint32_t vote;
        uint32_t freq;
    } cx_votes[4];
} hfi_perf_msg_t;

static int gpu_hfi_send_perf_table(void) {
    static const uint32_t gpu_freqs[9] = {
        0, 270000, 410000, 500000, 547000, 606000, 640000, 655000, 690000,
    };
    static const uint32_t gpu_levels[9] = {
        0, 64, 128, 192, 224, 256, 320, 384, 416,
    };
    static const uint32_t gmu_freqs[3] = {0, 200000, 500000};
    static const uint32_t gmu_levels[3] = {0, 48, 128};
    hfi_perf_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.num_gpu_levels = 9;
    msg.num_gmu_levels = 3;
    for (uint32_t i = 0; i < 9u; i++) {
        if (gpu_rpmh_arc_vote("gfx.lvl", gpu_levels[i],
                              &msg.gx_votes[i].vote) != 0) {
            return -1;
        }
        msg.gx_votes[i].acd = 0xffffffffu;
        msg.gx_votes[i].freq = gpu_freqs[i];
    }
    for (uint32_t i = 0; i < 3u; i++) {
        if (gpu_rpmh_arc_vote("cx.lvl", gmu_levels[i],
                              &msg.cx_votes[i].vote) != 0) {
            return -1;
        }
        msg.cx_votes[i].freq = gmu_freqs[i];
    }
    gpu_log("hfi perf: gx0=0x%x gx8=0x%x cx0=0x%x cx2=0x%x\n",
            msg.gx_votes[0].vote, msg.gx_votes[8].vote,
            msg.cx_votes[0].vote, msg.cx_votes[2].vote);
    return gpu_hfi_send(4, &msg, sizeof(msg));
}

typedef struct {
    uint32_t header;
    uint32_t bw_level_num;
    uint32_t cnoc_cmds_num;
    uint32_t ddr_cmds_num;
    uint32_t cnoc_wait_bitmask;
    uint32_t ddr_wait_bitmask;
    uint32_t cnoc_cmds_addrs[6];
    uint32_t cnoc_cmds_data[2][6];
    uint32_t ddr_cmds_addrs[8];
    uint32_t ddr_cmds_data[16][8];
} hfi_bw_msg_t;

static int gpu_hfi_send_bw_table(void) {
    hfi_bw_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.bw_level_num = 1;
    msg.ddr_cmds_num = 3;
    msg.ddr_wait_bitmask = 0x01;
    msg.ddr_cmds_addrs[0] = 0x50004;
    msg.ddr_cmds_addrs[1] = 0x50000;
    msg.ddr_cmds_addrs[2] = 0x500ac;
    msg.ddr_cmds_data[0][0] = 0x40000000;
    msg.ddr_cmds_data[0][1] = 0x40000000;
    msg.ddr_cmds_data[0][2] = 0x40000000;
    msg.cnoc_cmds_num = 1;
    msg.cnoc_wait_bitmask = 0x01;
    msg.cnoc_cmds_addrs[0] = 0x5003c;
    msg.cnoc_cmds_data[0][0] = 0x40000000;
    msg.cnoc_cmds_data[1][0] = 0x60000001;
    return gpu_hfi_send(3, &msg, sizeof(msg));
}

static int gpu_hfi_send_core_fw_start(void) {
    struct {
        uint32_t header;
        uint32_t handle;
    } msg;
    memset(&msg, 0, sizeof(msg));
    msg.handle = 0;
    return gpu_hfi_send(14, &msg, sizeof(msg));
}

static int gpu_hfi_send_start(void) {
    struct {
        uint32_t header;
    } msg;
    memset(&msg, 0, sizeof(msg));
    return gpu_hfi_send(10, &msg, sizeof(msg));
}

static int gpu_hfi_send_gx_bw_vote(uint32_t freq_index, uint32_t bw_index) {
    struct {
        uint32_t header;
        uint32_t ack_type;
        uint32_t freq;
        uint32_t bw;
    } msg;
    memset(&msg, 0, sizeof(msg));
    msg.ack_type = 1;
    msg.freq = freq_index;
    msg.bw = bw_index;
    return gpu_hfi_send(30, &msg, sizeof(msg));
}

static int gpu_gmu_load_fw(void) {
    for (uint32_t i = 0; i < 4u; i++) {
        gmu_fw_block_t *b = &g_gmu_fw_blocks[i];
        if (b->addr >= GMU_ITCM_BASE &&
            b->addr + b->size <= GMU_ITCM_BASE + 0x4000u) {
            uint32_t word = (b->addr - GMU_ITCM_BASE) >> 2;
            for (uint32_t j = 0; j < b->size / 4u; j++) {
                wr32(gmu_reg(GMU_CM3_ITCM_START + word + j),
                     fw_rd32(b->data + j * 4u));
            }
        } else if (b->addr >= GMU_DTCM_BASE &&
                   b->addr + b->size <= GMU_DTCM_BASE + 0x4000u) {
            uint32_t word = (b->addr - GMU_DTCM_BASE) >> 2;
            for (uint32_t j = 0; j < b->size / 4u; j++) {
                wr32(gmu_reg(GMU_CM3_DTCM_START + word + j),
                     fw_rd32(b->data + j * 4u));
            }
        } else if (b->addr >= GMU_ICACHE_LOAD_ADDR &&
                   b->addr + b->size <=
                       GMU_ICACHE_LOAD_ADDR + g_gmu_icache.size) {
            memcpy(g_gmu_icache.va + (b->addr - GMU_ICACHE_LOAD_ADDR),
                   b->data, b->size);
        } else {
            gpu_log("gmu fw block %u unmatched addr=0x%x size=0x%x\n", i,
                    b->addr, b->size);
            return -1;
        }
    }
    gpu_dmb();
    return 0;
}

static bool gpu_gmu_running(void) {
    uint32_t init = rd32(gmu_reg(GMU_CM3_FW_INIT_RESULT));
    uint32_t hfi = rd32(gmu_reg(GMU_HFI_VERSION_INFO));
    return (init & 0x1ffu) == 0x100u && hfi != 0;
}

static int gpu_gmu_oob_set(void) {
    gpu_log("gmu gpu_set oob pre init=0x%08x hfi=0x%08x info=0x%08x "
            "ao=0x%08x busy=0x%08x rpmh=0x%08x\n",
            rd32(gmu_reg(GMU_CM3_FW_INIT_RESULT)),
            rd32(gmu_reg(GMU_HFI_VERSION_INFO)),
            rd32(gmu_reg(GMU_GMU2HOST_INTR_INFO)),
            rd32(gmu_reg(GMU_AO_HOST_INTR_STATUS)),
            rd32(gmu_reg(GMU_CM3_FW_BUSY)),
            rd32(gmu_reg(GMU_RPMH_CTRL)));
    wr32(gmu_reg(GMU_HOST2GMU_INTR_SET), 1u << 30);
    gpu_dmb();
    if (gpu_gmu_poll(GMU_GMU2HOST_INTR_INFO, 1u << 31, 1u << 31, 2000,
                     1000) != 0) {
        gpu_log("gmu gpu_set timeout info=0x%08x gxstat=0x%08x g7=0x%08x "
                "rst=0x%08x cfg=0x%08x\n",
                rd32(gmu_reg(GMU_GMU2HOST_INTR_INFO)),
                rd32(gmu_reg(GMU_SPTPRAC_PWR_CLK_STATUS)),
                rd32(gmu_reg(GMU_GENERAL_7)),
                rd32(gmu_reg(GMU_CM3_SYSRESET)),
                rd32(gmu_reg(GMU_CM3_CFG)));
        gpu_log("gmu gpu_set retry after clear\n");
        wr32(gmu_reg(GMU_HOST2GMU_INTR_SET), 1u << 31);
        gpu_delay_us(2000);
        wr32(gmu_reg(GMU_HOST2GMU_INTR_SET), 1u << 30);
        gpu_dmb();
        if (gpu_gmu_poll(GMU_GMU2HOST_INTR_INFO, 1u << 31, 1u << 31, 2000,
                         1000) != 0) {
            gpu_log("gmu gpu_set retry timeout info=0x%08x gxstat=0x%08x\n",
                    rd32(gmu_reg(GMU_GMU2HOST_INTR_INFO)),
                    rd32(gmu_reg(GMU_SPTPRAC_PWR_CLK_STATUS)));
            return -1;
        }
    }
    uint32_t info = rd32(gmu_reg(GMU_GMU2HOST_INTR_INFO));
    wr32(gmu_reg(GMU_GMU2HOST_INTR_CLR), 1u << 31);
    gpu_log("gmu gpu_set ack info=0x%08x gxstat=0x%08x\n", info,
            rd32(gmu_reg(GMU_SPTPRAC_PWR_CLK_STATUS)));

    int gx_on = 0;
    uint32_t gxstat = 0;
    for (unsigned i = 0; i < 2000; i++) {
        gxstat = rd32(gmu_reg(GMU_SPTPRAC_PWR_CLK_STATUS));
        if (!(gxstat & ((1u << 6) | (1u << 7)))) {
            gx_on = 1;
            break;
        }
        gpu_delay_us(1000);
    }
    gpu_log("gmu gx_power %s status=0x%08x\n", gx_on ? "on" : "timeout",
            gxstat);
    if (!gx_on) {
        wr32(gmu_reg(GMU_HOST2GMU_INTR_SET), 1u << 31);
        return -1;
    }
    if (branch_enable(0x1064u) != 0) {
        gpu_log("gmu gx_gmu clock failed\n");
        wr32(gmu_reg(GMU_HOST2GMU_INTR_SET), 1u << 31);
        return -1;
    }
    gpu_log("gmu gx_gmu clock on\n");
    return 0;
}

static int gpu_gmu_restore_icache(void) {
    for (uint32_t i = 0; i < g_gmu_fw_block_count; i++) {
        gmu_fw_block_t *b = &g_gmu_fw_blocks[i];
        if (b->addr >= GMU_ICACHE_LOAD_ADDR &&
            b->addr + b->size <=
                GMU_ICACHE_LOAD_ADDR + g_gmu_icache.size) {
            memcpy(g_gmu_icache.va +
                       (b->addr - GMU_ICACHE_LOAD_ADDR),
                   b->data, b->size);
        }
    }
    gpu_dmb();
    return 0;
}

static int gpu_gmu_boot(void) {
    if (g_gmu_booted) {
        return 0;
    }
    if (!g_gmu_fw_loaded || !g_gmu_rpmh_ready) {
        gpu_log("gmu boot preconditions missing\n");
        return -1;
    }
    gpu_hfi_init();
    wr32(gmu_reg(GMU_AO_HOST_INTR_CLR), 0xffffffffu);
    wr32(gmu_reg(GMU_AO_HOST_INTR_MASK), ~0x29u);
    gpu_log("gmu pre: g7=0x%08x init=0x%08x rst=0x%08x cfg=0x%08x "
            "busy=0x%08x qtbl=0x%08x/0x%08x\n",
            rd32(gmu_reg(GMU_GENERAL_7)),
            rd32(gmu_reg(GMU_CM3_FW_INIT_RESULT)),
            rd32(gmu_reg(GMU_CM3_SYSRESET)),
            rd32(gmu_reg(GMU_CM3_CFG)),
            rd32(gmu_reg(GMU_CM3_FW_BUSY)),
            rd32(gmu_reg(GMU_HFI_QTBL_INFO)),
            rd32(gmu_reg(GMU_HFI_QTBL_ADDR)));

    wr32(gmu_reg(GMU_FALNEXT_INTF), 1);
    wr32(gmu_reg(GMU_FAL_INTF), 1);
    wr32(gmu_reg(GMU_GENERAL_7), 1);

    gpu_log("gmu rsc wake\n");
    wr32(gmu_reg(GMU_RSCC_CONTROL_REQ), 1u << 1);
    gpu_dmb();
    if (gpu_gmu_poll(GMU_RSCC_CONTROL_ACK, 1u << 1, 1u << 1, 2000,
                     10) != 0) {
        gpu_log("gmu rsc wake ack timeout ack=0x%08x busy=0x%08x\n",
                rd32(gmu_reg(GMU_RSCC_CONTROL_ACK)),
                rd32(rscc_reg(RSCC_SEQ_BUSY_DRV0)));
        return -1;
    }
    if (gpu_rscc_poll(RSCC_SEQ_BUSY_DRV0, 0xffffffffu, 0, 2000) != 0) {
        gpu_log("gmu rsc wake seq timeout ack=0x%08x busy=0x%08x\n",
                rd32(gmu_reg(GMU_RSCC_CONTROL_ACK)),
                rd32(rscc_reg(RSCC_SEQ_BUSY_DRV0)));
        return -1;
    }
    wr32(gmu_reg(GMU_RSCC_CONTROL_REQ), 0);
    gpu_dmb();
    gpu_log("gmu rsc awake ack=0x%08x busy=0x%08x g7=0x%08x\n",
            rd32(gmu_reg(GMU_RSCC_CONTROL_ACK)),
            rd32(rscc_reg(RSCC_SEQ_BUSY_DRV0)),
            rd32(gmu_reg(GMU_GENERAL_7)));

    gpu_log("gmu fw load begin\n");
    if (gpu_gmu_load_fw() != 0) {
        return -1;
    }
    gpu_log("gmu fw loaded itcm0=0x%08x dtcm_ff8=0x%08x\n",
            rd32(gmu_reg(GMU_CM3_ITCM_START)),
            rd32(gmu_reg(GMU_CM3_DTCM_START + 0xff8u)));

    wr32(gmu_reg(GMU_CM3_FW_INIT_RESULT), 0);
    wr32(gmu_reg(GMU_CM3_BOOT_CONFIG), 0x02);
    wr32(gmu_reg(GMU_HFI_QTBL_ADDR), ADRENO_GMU_HFI_IOVA);
    wr32(gmu_reg(GMU_HFI_QTBL_INFO), 1);
    wr32(gmu_reg(GMU_AHB_FENCE_RANGE_0), (1u << 31) | (0xau << 18) | 0xa0u);
    wr32(gmu_reg(GMU_CM3_CFG), 0x4052);
    uint32_t chipid = (ADRENO_A690_CHIP_ID & 0xffff0000u) |
                      ((ADRENO_A690_CHIP_ID << 4) & 0xf000u) |
                      ((ADRENO_A690_CHIP_ID << 8) & 0x0f00u);
    wr32(gmu_reg(GMU_HFI_SFR_ADDR), chipid);
    wr32(gmu_reg(GMU_PWR_COL_CP_MSG), ADRENO_GMU_LOG_IOVA | 3u);
    wr32(gmu_reg(GMU_SYS_BUS_CONFIG), 1);
    wr32(gmu_reg(GMU_ICACHE_CONFIG), 1);
    wr32(gmu_reg(GMU_DCACHE_CONFIG), 1);
    wr32(gmu_reg(GMU_PWR_COL_INTER_FRAME_CTRL), 0x09c40400u);
    wr32(gmu_reg(GMU_RPMH_CTRL),
         rd32(gmu_reg(GMU_RPMH_CTRL)) | GMU_RPMH_CTRL_VOTES);
    gpu_dmb();
    gpu_log("gmu power cfg rpmh_ctrl=0x%08x chipid=0x%08x\n",
            rd32(gmu_reg(GMU_RPMH_CTRL)), chipid);

    uint32_t dtcm = rd32(gmu_reg(GMU_CM3_DTCM_START + 0xff8u));
    uint32_t mask, want;
    if (dtcm <= 0x20010004u) {
        mask = 0xffffffffu;
        want = 0xbabefaceu;
    } else {
        mask = 0x1ffu;
        want = 0x100u;
    }
    gpu_log("gmu cm3 release dtcm_ff8=0x%08x mask=0x%x want=0x%x\n", dtcm,
            mask, want);
    wr32(gmu_reg(GMU_CM3_SYSRESET), 1);
    wr32(gmu_reg(GMU_PWR_COL_CP_RESP), 0);
    wr32(gmu_reg(GMU_CM3_SYSRESET), 0);
    gpu_dmb();
    if (gpu_gmu_poll(GMU_CM3_FW_INIT_RESULT, mask, want, 2000, 1000) != 0) {
        gpu_log("gmu cm3 init timeout init=0x%08x busy=0x%08x "
                "ao=0x%08x hfi=0x%08x\n",
                rd32(gmu_reg(GMU_CM3_FW_INIT_RESULT)),
                rd32(gmu_reg(GMU_CM3_FW_BUSY)),
                rd32(gmu_reg(GMU_AO_HOST_INTR_STATUS)),
                rd32(gmu_reg(GMU_GMU2HOST_INTR_INFO)));
        return -1;
    }
    uint32_t ver = rd32(gmu_reg(GMU_CORE_FW_VERSION));
    gpu_log("gmu cm3 up fw_init=0x%08x busy=0x%08x ver=0x%08x\n",
            rd32(gmu_reg(GMU_CM3_FW_INIT_RESULT)),
            rd32(gmu_reg(GMU_CM3_FW_BUSY)), ver);

    wr32(gmu_reg(GMU_HFI_CTRL_INIT), 1);
    if (gpu_gmu_poll(GMU_HFI_CTRL_STATUS, 1, 1, 1000, 1000) != 0) {
        gpu_log("gmu hfi ctrl start timeout status=0x%08x\n",
                rd32(gmu_reg(GMU_HFI_CTRL_STATUS)));
        return -1;
    }
    gpu_log("gmu hfi ctrl started status=0x%08x\n",
            rd32(gmu_reg(GMU_HFI_CTRL_STATUS)));

    gpu_log("gmu hfi send perf\n");
    if (gpu_hfi_send_perf_table() != 0) {
        return -1;
    }
    gpu_log("gmu hfi send bw\n");
    if (gpu_hfi_send_bw_table() != 0) {
        return -1;
    }
    gpu_log("gmu hfi send core fw start\n");
    if (gpu_hfi_send_core_fw_start() != 0) {
        return -1;
    }
    gpu_log("gmu hfi send start\n");
    if (gpu_hfi_send_start() != 0) {
        return -1;
    }
    wr32(gmu_reg(GMU_GMU2HOST_INTR_CLR), 0xffffffffu);
    wr32(gmu_reg(GMU_GMU2HOST_INTR_MASK), ~0x00800000u);
    gpu_log("gmu hfi start done\n");

    gpu_log("gmu initial perf vote\n");
    if (gpu_hfi_send_gx_bw_vote(8, 0) != 0) {
        return -1;
    }
    gpu_log("gmu initial perf vote ack\n");

    if (gpu_gmu_oob_set() != 0) {
        return -1;
    }
    gpu_log("gmu ready vbif_ver=0x%08x hfi_ver=0x%08x\n",
            rd32(gpu_reg(0x3000u * 4u)),
            rd32(gmu_reg(GMU_HFI_VERSION_INFO)));
    g_gmu_booted = true;
    return 0;
}

static void gpu_gmu_oob_clear(void) {
    if (!g_gmu_booted) {
        return;
    }
    wr32(gmu_reg(GMU_HOST2GMU_INTR_SET), 1u << 31);
    gpu_dmb();
}

static int gpu_gpu_memory_alloc(void) {
    if (g_gpu_ring.va) {
        return 0;
    }
    if (gpu_dma_alloc(&g_rptr_shadow, 4096u, "rptr") != 0 ||
        gpu_dma_alloc(&g_gpu_ring, CORE_RING_SIZE, "ring") != 0 ||
        gpu_dma_alloc(&g_gpu_scratch, CORE_SCRATCH_SIZE, "scratch") != 0 ||
        gpu_dma_alloc(&g_gpu_ib, 16384u, "ib") != 0 ||
        gpu_dma_alloc(&g_sqe_bo, SQE_FW_SIZE - 4u, "sqe") != 0) {
        return -1;
    }
    return 0;
}

static int gpu_sqe_load(void) {
    if (g_sqe_loaded) {
        return 0;
    }
    oa_stat_t st;
    memset(&st, 0, sizeof(st));
    if (oa_stat(SQE_FW_PATH, &st) != 0 || st.size != SQE_FW_SIZE) {
        gpu_log("sqe fw stat failed (%s size=%u)\n", SQE_FW_PATH,
                (unsigned)st.size);
        return -1;
    }
    long fd = oa_open(SQE_FW_PATH, OA_O_RDONLY, 0);
    if (fd < 0) {
        gpu_log("sqe fw open failed (%ld)\n", fd);
        return -1;
    }
    uint32_t done = 0;
    while (done < SQE_FW_SIZE) {
        long n = oa_read((int)fd, g_sqe_fw + done, SQE_FW_SIZE - done);
        if (n <= 0) {
            break;
        }
        done += (uint32_t)n;
    }
    (void)oa_close((int)fd);
    if (done != SQE_FW_SIZE) {
        gpu_log("sqe fw short read %u/%u\n", done, SQE_FW_SIZE);
        return -1;
    }
    memcpy(g_sqe_bo.va, g_sqe_fw + 4u, SQE_FW_SIZE - 4u);
    gpu_dmb();
    g_sqe_loaded = true;
    gpu_log("sqe fw loaded %s bytes=%u\n", SQE_FW_PATH, SQE_FW_SIZE - 4u);
    return 0;
}

static uint32_t pm4_parity(uint32_t value) {
    uint32_t fold = 0;
    for (unsigned i = 0; i < 8u; i++) {
        fold ^= (value >> (i * 4u)) & 0xfu;
    }
    return (0x9669u >> fold) & 1u;
}

uint32_t gpu_pm4_pkt7(uint32_t opcode, uint32_t count) {
    return 0x70000000u | (count & 0x3fffu) |
           (pm4_parity(count) << 15) | ((opcode & 0x7fu) << 16) |
           (pm4_parity(opcode) << 23);
}

uint32_t gpu_pm4_pkt4(uint32_t reg, uint32_t count) {
    return 0x40000000u | (count & 0x7fu) | (pm4_parity(count) << 7) |
           ((reg & 0x3ffffu) << 8) | (pm4_parity(reg) << 27);
}

uint64_t gpu_scratch_pa(void) {
    return g_gpu_scratch.pa;
}

bool gpu_core_comp_ready(void) {
    return g_gmu_booted && g_cp_ready;
}





static void gpu_ring_emit(uint32_t value) {
    volatile uint32_t *ring = (volatile uint32_t *)g_gpu_ring.va;
    ring[g_ring_wptr & (CORE_RING_WORDS - 1u)] = value;
    g_ring_wptr++;
}

static bool gpu_ring_seq_done(uint32_t seq) {
    if (seq == 0) {
        return true;
    }
    if (!g_gpu_scratch.va) {
        return false;
    }
    uint32_t value = *(volatile uint32_t *)g_gpu_scratch.va;
    return (int32_t)(value - seq) >= 0;
}

int gpu_ring_poll_seq(uint32_t seq) {
    if (!g_gmu_booted) {
        return -6;
    }
    if (seq == 0) {
        return 1;
    }
    if (!g_gpu_scratch.va) {
        return -6;
    }
    return gpu_ring_seq_done(seq) ? 1 : 0;
}

int gpu_ring_wait_seq(uint32_t seq, uint32_t timeout_ms) {
    if (seq == 0) {
        return 0;
    }
    if (!g_gmu_booted || !g_sqe_loaded || !g_gpu_scratch.va) {
        return -6;
    }
    if (timeout_ms == 0) {
        return gpu_ring_seq_done(seq) ? 0 : -11;
    }
    uint64_t start = (uint64_t)mk_monotonic_ms();
    uint64_t deadline = 0;
    if (timeout_ms != 0xffffffffu) {
        deadline = start + timeout_ms;
    }
    unsigned wait_us = 10;
    for (;;) {
        if (gpu_ring_seq_done(seq)) {
            return 0;
        }
        if (deadline != 0) {
            uint64_t now = (uint64_t)mk_monotonic_ms();
            if (now >= deadline) {
                gpu_log("ring wait timeout seq=%u scratch=0x%08x rptr=0x%08x "
                        "wptr=0x%08x int=0x%08x fault=0x%08x\n",
                        seq, ((volatile uint32_t *)g_gpu_scratch.va)[0],
                        ((volatile uint32_t *)g_rptr_shadow.va)[0],
                        core_rd(CORE_CP_RB_WPTR),
                        core_rd(CORE_CP_INTERRUPT_STATUS),
                        core_rd(CORE_CP_HW_FAULT));
                return -11;
            }
        }
        /* Small GPU jobs finish in tens of microseconds; poll briefly before
         * sleeping so synchronous A2D flushes do not each pay a full tick. */
        gpu_delay_us(wait_us < 1000 ? wait_us : 1000);
        if (wait_us < 1000) {
            wait_us *= 2;
        }
    }
}

static int gpu_ring_reserve(uint32_t needed, unsigned int timeout_ms) {
    if (!g_gpu_ring.va || !g_rptr_shadow.va ||
        needed >= CORE_RING_WORDS / 2u) {
        return -1;
    }
    uint64_t start = (uint64_t)mk_monotonic_ms();
    uint64_t deadline = start + timeout_ms;
    for (;;) {
        uint32_t wptr = g_ring_wptr & (CORE_RING_WORDS - 1u);
        uint32_t rptr = ((volatile uint32_t *)g_rptr_shadow.va)[0] &
                        (CORE_RING_WORDS - 1u);
        uint32_t used = (wptr - rptr) & (CORE_RING_WORDS - 1u);
        uint32_t free_words = (CORE_RING_WORDS - 1u) - used;
        uint32_t pad = 0;
        if (wptr + needed > CORE_RING_WORDS) {
            pad = CORE_RING_WORDS - wptr;
        }
        if (free_words >= needed + pad) {
            if (pad != 0) {
                /* Pad the tail with a CP_NOP packet so the next packet starts
                 * at ring index 0. */
                gpu_ring_emit(gpu_pm4_pkt7(CORE_CP_NOP, pad - 1u));
                for (uint32_t i = 1; i < pad; i++) {
                    gpu_ring_emit(0u);
                }
            }
            return 0;
        }
        if ((uint64_t)mk_monotonic_ms() >= deadline) {
            gpu_log("ring reserve timeout needed=%u used=%u rptr=0x%08x "
                    "wptr=0x%08x int=0x%08x fault=0x%08x\n",
                    needed, used, rptr, core_rd(CORE_CP_RB_WPTR),
                    core_rd(CORE_CP_INTERRUPT_STATUS),
                    core_rd(CORE_CP_HW_FAULT));
            return -1;
        }
        gpu_delay_us(100);
    }
}

int gpu_ring_submit_ibs(const gpu_ring_ib_t *ibs, uint32_t count,
                        uint32_t *out_seq) {
    if (!g_gmu_booted || !g_sqe_loaded || !g_gpu_ring.va ||
        !g_gpu_scratch.va || !g_rptr_shadow.va || !ibs || count == 0 ||
        !out_seq) {
        return -1;
    }
    uint32_t total = count * 4u + 5u;
    if (total >= CORE_RING_WORDS / 2u) {
        return -1;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (ibs[i].pa == 0 || (ibs[i].pa & 3u) != 0 || ibs[i].dwords == 0 ||
            ibs[i].dwords > (1u << 19)) {
            return -1;
        }
    }
    if (gpu_ring_reserve(total, 1000u) != 0) {
        return -1;
    }
    uint32_t fence = ++g_fence_seq;
    if (fence == 0) {
        fence = ++g_fence_seq;
    }
    gpu_dmb();
    for (uint32_t i = 0; i < count; i++) {
        gpu_ring_emit(gpu_pm4_pkt7(CORE_CP_INDIRECT_BUFFER, 3));
        gpu_ring_emit((uint32_t)ibs[i].pa);
        gpu_ring_emit((uint32_t)(ibs[i].pa >> 32));
        gpu_ring_emit(ibs[i].dwords);
    }
    gpu_ring_emit(gpu_pm4_pkt7(CORE_CP_EVENT_WRITE, 4));
    gpu_ring_emit((1u << 31) | CORE_EVENT_CACHE_FLUSH_TS);
    gpu_ring_emit((uint32_t)g_gpu_scratch.pa);
    gpu_ring_emit((uint32_t)(g_gpu_scratch.pa >> 32));
    gpu_ring_emit(fence);
    gpu_dmb();
    core_wr(CORE_CP_RB_WPTR, g_ring_wptr & (CORE_RING_WORDS - 1u));
    *out_seq = fence;
    return 0;
}

int gpu_submit_ib(const uint32_t *cmds, uint32_t dwords) {
    if (!g_gmu_booted || !g_sqe_loaded || !g_gpu_ib.va || !cmds ||
        dwords == 0 || dwords > g_gpu_ib.size / 4u) {
        return -1;
    }
    memcpy(g_gpu_ib.va, cmds, dwords * 4u);
    gpu_dmb();
    gpu_ring_ib_t ib = {
        .pa = g_gpu_ib.pa,
        .dwords = dwords,
    };
    uint32_t seq = 0;
    if (gpu_ring_submit_ibs(&ib, 1, &seq) != 0) {
        return -1;
    }
    return gpu_ring_wait_seq(seq, 1000u) == 0 ? 0 : -1;
}

int gpu_submit_ib_phys(uint64_t ib_pa, uint32_t dwords) {
    if (dwords > (1u << 19)) {
        return -1;
    }
    gpu_ring_ib_t ib = {
        .pa = ib_pa,
        .dwords = dwords,
    };
    uint32_t seq = 0;
    if (gpu_ring_submit_ibs(&ib, 1, &seq) != 0) {
        return -1;
    }
    return gpu_ring_wait_seq(seq, 1000u) == 0 ? 0 : -1;
}

int gpu_core_get_param(uint32_t param, uint64_t *out) {
    if (!out) {
        return -22;
    }
    if (!g_core_ready) {
        return -6;
    }
    uint64_t value = 0;
    switch (param) {
    case GPU_LOW_PARAM_CHIP_ID:
        value = g_info.chip_id ? g_info.chip_id : ADRENO_A690_CHIP_ID;
        break;
    case GPU_LOW_PARAM_GPU_ID:
        value = 690u;
        break;
    case GPU_LOW_PARAM_GMEM_SIZE:
        value = 0x400000ull;
        break;
    case GPU_LOW_PARAM_GMEM_BASE:
        value = 0;
        break;
    case GPU_LOW_PARAM_MAX_FREQ:
        value = 0;
        break;
    case GPU_LOW_PARAM_TIMESTAMP:
        value = 0;
        break;
    case GPU_LOW_PARAM_NR_PRIORITIES:
        value = 1;
        break;
    case GPU_LOW_PARAM_FAULTS:
    case GPU_LOW_PARAM_SUSPENDS:
        value = 0;
        break;
    case GPU_LOW_PARAM_VA_SIZE:
        value = 1ull << 36;
        break;
    default:
        if (param >= GPU_LOW_PARAM_DEBUG_BASE &&
            param < GPU_LOW_PARAM_DEBUG_BASE + 64u) {
            uint32_t dbg = 0;
            uint32_t dbg_idx = param - GPU_LOW_PARAM_DEBUG_BASE;
            if (dbg_idx >= 32u) {
                gpu_log("dbg idx=%u\n", dbg_idx);
            }
            switch (dbg_idx) {
            case 0: dbg = core_rd(CORE_CP_HW_FAULT); break;
            case 1: dbg = core_rd(CORE_CP_INTERRUPT_STATUS); break;
            case 2: dbg = core_rd(CORE_CP_PROTECT_STATUS); break;
            case 3: dbg = core_rd(CORE_CP_PROTECT_STATUS + 0x2bu); break;
            case 4: dbg = core_rd(CORE_CP_STATUS_1); break;
            case 5: dbg = core_rd(CORE_RBBM_STATUS); break;
            case 6: dbg = core_rd(0x00000213u); break;
            case 7: dbg = core_rd(CORE_RBBM_INT_0_STATUS); break;
            case 8: dbg = core_rd(CORE_RBBM_INT_0_MASK); break;
            case 9: dbg = core_rd(CORE_CP_RB_RPTR); break;
            case 10: dbg = core_rd(CORE_CP_RB_WPTR); break;
            case 11: dbg = core_rd(CORE_CP_SQE_CNTL); break;
            case 12: dbg = rd32(g_gpu_va + 0x000b0058u); break;
            case 13: dbg = rd32(g_gpu_va + 0x000b0060u); break;
            case 14: dbg = rd32(g_gpu_va + 0x000b0068u); break;
            case 15: dbg = rd32(g_gpu_va + 0x000b0000u); break;
            case 16: dbg = rd32(gpucc_reg(0x1060u)); break;
            case 17: dbg = rd32(gpucc_reg(0x1064u)); break;
            case 18: dbg = rd32(gpucc_reg(GPUCC_CX_GDSC_HW)); break;
            case 19: dbg = rd32(gmu_reg(GMU_SPTPRAC_PWR_CLK_STATUS)); break;
            case 20: dbg = rd32(gpucc_reg(0x1068u)); break;
            case 21: dbg = rd32(gpucc_reg(GPUCC_CX_GDSCR)); break;
            case 22: dbg = rd32(gpucc_reg(0x1080u)); break;
            case 23: dbg = rd32(gpucc_reg(0x1084u)); break;
            case 24: dbg = core_rd(CORE_RBBM_CLOCK_CNTL); break;
            case 25:
                dbg = rd32(gmu_reg(GMU_GPU_GMU_GX_SPTPRAC_CLOCK_CONTROL));
                break;
            case 26:
                dbg = rd32(gmu_reg(GMU_GPU_GMU_AO_GMU_CGC_MODE_CNTL));
                break;
            case 27:
                dbg = rd32(gmu_reg(GMU_GPU_GMU_AO_GMU_CGC_DELAY_CNTL));
                break;
            case 28:
                dbg = rd32(gmu_reg(GMU_GPU_GMU_AO_GMU_CGC_HYST_CNTL));
                break;
            case 29:
                dbg = rd32(gmu_reg(GMU_GPU_GMU_AO_GPU_CX_BUSY_MASK));
                break;
            case 30:
                dbg = rd32(gmu_reg(GMU_CX_GMU_POWER_COUNTER_ENABLE));
                break;
            case 31:
                dbg = rd32(gmu_reg(GMU_CX_GMU_POWER_COUNTER_SELECT_0));
                break;
            case 32: dbg = core_rd(0x0000a81cu); break;
            case 33: dbg = core_rd(0x0000a81du); break;
            case 34: dbg = core_rd(0x0000a983u); break;
            case 35: dbg = core_rd(0x0000a984u); break;
            case 36: dbg = core_rd(0x0000a800u); break;
            case 37: dbg = core_rd(0x0000a980u); break;
            case 38: dbg = core_rd(0x0000a824u); break;
            case 39: dbg = core_rd(0x0000ab05u); break;
            case 40: dbg = core_rd(0x0000a823u); break;
            case 41: dbg = core_rd(0x0000ab04u); break;
            case 42: dbg = core_rd(0x0000a000u); break;
            case 43: dbg = core_rd(0x0000a010u); break;
            case 44: dbg = core_rd(0x00009301u); break;
            case 45: dbg = core_rd(0x00009b01u); break;
            case 46: dbg = rd32(g_gpu_va + 0x000b0064u); break;
            case 47: dbg = rd32(g_gpu_va + 0x000a0048u); break;
            case 48: dbg = core_rd(0x0000ab00u); break;
            case 49: dbg = core_rd(0x0000b309u); break;
            case 50: dbg = core_rd(0x0000bb08u); break;
            case 51: dbg = core_rd(0x00008e07u); break;
            case 52: dbg = core_rd(0x000080a0u); break;
            case 53: dbg = core_rd(0x00008825u); break;
            case 54: dbg = core_rd(0x00008826u); break;
            case 55: dbg = core_rd(0x0000b302u); break;
            case 56: dbg = core_rd(0x0000a090u); break;
            case 57: dbg = core_rd(0x0000a091u); break;
            case 58: dbg = core_rd(0x0000a092u); break;
            case 59: dbg = core_rd(0x0000a012u); break;
            case 60: dbg = core_rd(0x0000a013u); break;
            case 61: dbg = core_rd(0x00009b00u); break;
            case 62: dbg = core_rd(0x00008000u); break;
            case 63: dbg = core_rd(0x00008090u); break;
            }
            value = (uint64_t)dbg;
            break;
        }
        return -95;
    }
    *out = value;
    return 0;
}

static int gpu_scm_call(uint32_t fn, uint32_t info, uint64_t a, uint64_t b,
                        uint64_t c, uint64_t *result) {
    unsigned long out[4] = {0, 0, 0, 0};
    unsigned long x0 = 0x42000000UL | fn;
    long rc = 0;
    for (int retry = 0; retry < 20; retry++) {
        rc = mk_syscall6(MK_SYS_SECURE_CALL, (long)x0, (long)info, (long)a,
                         (long)b, (long)c, (long)(uintptr_t)out);
        if (rc != -12) {
            break;
        }
        gpu_delay_us(30000);
    }
    if (rc == 0 && out[0] == 2) {
        return 2;
    }
    if (rc != 0 || out[0] != 0) {
        gpu_log("scm fn=%x rc=%ld r0=%lx r1=%lx\n", fn, rc, out[0], out[1]);
        return -1;
    }
    if (result) {
        *result = out[1];
    }
    return 0;
}

typedef struct {
    uint8_t ident[16];
    uint16_t type;
    uint16_t machine;
    uint32_t version;
    uint32_t entry;
    uint32_t phoff;
    uint32_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
} __attribute__((packed)) zap_ehdr_t;

typedef struct {
    uint32_t type;
    uint32_t offset;
    uint32_t vaddr;
    uint32_t paddr;
    uint32_t filesz;
    uint32_t memsz;
    uint32_t flags;
    uint32_t align;
} __attribute__((packed)) zap_phdr_t;

static bool zap_phdr_valid(const zap_phdr_t *p) {
    if (p->type != 1u || p->memsz == 0) {
        return false;
    }
    if ((p->flags & 0x07000000u) == 0x02000000u) {
        return false;
    }
    return true;
}

static int gpu_zap_prepare(uint32_t *meta_len, uint32_t *payload_len) {
    if (!g_zap_meta.va) {
        if (gpu_dma_alloc(&g_zap_meta, ZAP_META_SIZE, "zap-meta") != 0 ||
            gpu_dma_alloc(&g_zap_payload, ZAP_PAYLOAD_SIZE,
                          "zap-payload") != 0) {
            return -1;
        }
    }
    oa_stat_t st;
    memset(&st, 0, sizeof(st));
    if (oa_stat(ZAP_FW_PATH, &st) != 0 || st.size <= sizeof(zap_ehdr_t) ||
        st.size > ZAP_FW_MAX) {
        gpu_log("zap stat failed size=%u\n", (unsigned)st.size);
        return -1;
    }
    long fd = oa_open(ZAP_FW_PATH, OA_O_RDONLY, 0);
    if (fd < 0) {
        gpu_log("zap open failed %ld\n", fd);
        return -1;
    }
    uint32_t fwsize = (uint32_t)st.size;
    uint32_t done = 0;
    while (done < fwsize) {
        long n = oa_read((int)fd, g_zap_fw + done, fwsize - done);
        if (n <= 0) {
            break;
        }
        done += (uint32_t)n;
    }
    (void)oa_close((int)fd);
    if (done != fwsize) {
        gpu_log("zap short read %u/%u\n", done, fwsize);
        return -1;
    }
    const zap_ehdr_t *eh = (const zap_ehdr_t *)g_zap_fw;
    if (eh->ident[0] != 0x7f || eh->ident[1] != 'E' || eh->ident[2] != 'L' ||
        eh->ident[3] != 'F' || eh->ident[4] != 1 || eh->ident[5] != 1 ||
        eh->type != 2u || eh->version != 1u || eh->ehsize != sizeof(*eh) ||
        eh->phentsize != sizeof(zap_phdr_t) || eh->phnum < 2 ||
        eh->phnum > 16 ||
        (uint64_t)eh->phoff + (uint64_t)eh->phnum * sizeof(zap_phdr_t) >
            fwsize) {
        gpu_log("zap bad elf header\n");
        return -1;
    }
    const zap_phdr_t *ph = (const zap_phdr_t *)(g_zap_fw + eh->phoff);
    uint32_t ehdr_size = ph[0].filesz;
    int hash_idx = -1;
    for (unsigned i = 1; i < eh->phnum; i++) {
        if ((ph[i].flags & 0x07000000u) == 0x02000000u) {
            hash_idx = (int)i;
            break;
        }
    }
    if (hash_idx < 0 || ehdr_size > ZAP_META_SIZE || ehdr_size > fwsize) {
        gpu_log("zap bad metadata\n");
        return -1;
    }
    uint32_t hash_size = ph[hash_idx].filesz;
    if (hash_size > ZAP_META_SIZE - ehdr_size) {
        gpu_log("zap metadata too large\n");
        return -1;
    }
    uint32_t hash_off = 0;
    if (ehdr_size + hash_size == fwsize) {
        hash_off = ehdr_size;
    } else if ((uint64_t)ph[hash_idx].offset + hash_size <= fwsize) {
        hash_off = ph[hash_idx].offset;
    } else {
        gpu_log("zap hash segment missing\n");
        return -1;
    }
    memset(g_zap_meta.va, 0, g_zap_meta.size);
    memcpy(g_zap_meta.va, g_zap_fw, ehdr_size);
    memcpy(g_zap_meta.va + ehdr_size, g_zap_fw + hash_off, hash_size);
    *meta_len = ehdr_size + hash_size;

    uint64_t min_addr = ~0ULL;
    uint64_t max_addr = 0;
    bool reloc = false;
    for (unsigned i = 0; i < eh->phnum; i++) {
        const zap_phdr_t *p = &ph[i];
        if (!zap_phdr_valid(p)) {
            continue;
        }
        if (p->filesz > p->memsz ||
            (uint64_t)p->offset + p->filesz > fwsize) {
            gpu_log("zap bad segment %u\n", i);
            return -1;
        }
        if (p->flags & (1u << 27)) {
            reloc = true;
        }
        if ((uint64_t)p->paddr < min_addr) {
            min_addr = p->paddr;
        }
        uint64_t end = (uint64_t)p->paddr + p->memsz;
        end = (end + 4095ull) & ~4095ull;
        if (end > max_addr) {
            max_addr = end;
        }
    }
    if (!reloc || min_addr == ~0ULL || max_addr <= min_addr) {
        gpu_log("zap not relocatable\n");
        return -1;
    }
    uint64_t total = max_addr - min_addr;
    if (total > ZAP_PAYLOAD_SIZE) {
        gpu_log("zap payload too large %llu\n", (unsigned long long)total);
        return -1;
    }
    memset(g_zap_payload.va, 0, g_zap_payload.size);
    for (unsigned i = 0; i < eh->phnum; i++) {
        const zap_phdr_t *p = &ph[i];
        if (!zap_phdr_valid(p)) {
            continue;
        }
        uint64_t off = (uint64_t)p->paddr - min_addr;
        if (off + p->memsz > total) {
            gpu_log("zap segment %u out of range\n", i);
            return -1;
        }
        if (p->filesz) {
            memcpy(g_zap_payload.va + off, g_zap_fw + p->offset, p->filesz);
        }
        if (p->memsz > p->filesz) {
            memset(g_zap_payload.va + off + p->filesz, 0,
                   p->memsz - p->filesz);
        }
    }
    gpu_dmb();
    *payload_len = (uint32_t)total;
    gpu_log("zap fw=%u meta=%u payload=%u base=0x%llx\n", fwsize,
            *meta_len, *payload_len, (unsigned long long)min_addr);
    return 0;
}

static int gpu_zap_secure_exit(void) {
    uint32_t meta_len = 0;
    uint32_t payload_len = 0;
    if (gpu_zap_prepare(&meta_len, &payload_len) != 0) {
        gpu_log("zap prepare failed\n");
        return -1;
    }
    uint64_t res = 0;
    int rc = gpu_scm_call(SCM_PAS_INIT_IMAGE, 0x82u, GPU_PAS_ID,
                          g_zap_meta.pa, 0, &res);
    gpu_log("pas init rc=%d res=0x%llx\n", rc, (unsigned long long)res);
    if (rc != 0 || res != 0) {
        return -1;
    }
    rc = gpu_scm_call(SCM_PAS_MEM_SETUP, 3u, GPU_PAS_ID, g_zap_payload.pa,
                      payload_len, &res);
    gpu_log("pas setup rc=%d res=0x%llx\n", rc, (unsigned long long)res);
    if (rc != 0 || res != 0) {
        return -1;
    }
    rc = gpu_scm_call(SCM_PAS_AUTH_RESET, 1u, GPU_PAS_ID, 0, 0, &res);
    gpu_log("pas auth rc=%d res=0x%llx\n", rc, (unsigned long long)res);
    if (rc != 0 || res != 0) {
        return -1;
    }
    gpu_ring_emit(gpu_pm4_pkt7(CORE_CP_SET_SECURE_MODE, 1));
    gpu_ring_emit(0u);
    gpu_dmb();
    uint32_t wptr = g_ring_wptr & (CORE_RING_WORDS - 1u);
    core_wr(CORE_CP_RB_WPTR, wptr);
    int drained = 0;
    for (unsigned i = 0; i < 1000; i++) {
        if ((((volatile uint32_t *)g_rptr_shadow.va)[0] &
             (CORE_RING_WORDS - 1u)) == wptr) {
            drained = 1;
            break;
        }
        gpu_delay_us(1000);
    }
    gpu_log("secure exit %s rptr=0x%08x wptr=0x%08x int=0x%08x "
            "fault=0x%08x trust=0x%08x\n",
            drained ? "drained" : "timeout", core_rd(CORE_CP_RB_RPTR),
            core_rd(CORE_CP_RB_WPTR), core_rd(CORE_CP_INTERRUPT_STATUS),
            core_rd(CORE_CP_HW_FAULT), core_rd(CORE_RBBM_SECVID_TRUST_CNTL));
    return drained ? 0 : -1;
}

typedef struct {
    uint32_t reg;
    uint32_t value;
} gpu_reg_value_t;

/* A690 hardware clock-gating state (a6xx_gen4). */
static const gpu_reg_value_t gpu_a690_hwcg_regs[] = {
    {CORE_RBBM_CLOCK_CNTL_SP0, 0x02222222u},
    {CORE_RBBM_CLOCK_CNTL2_SP0, 0x02222220u},
    {CORE_RBBM_CLOCK_DELAY_SP0, 0x00000080u},
    {CORE_RBBM_CLOCK_HYST_SP0, 0x0000f3cfu},
    {CORE_RBBM_CLOCK_CNTL_TP0, 0x22222222u},
    {CORE_RBBM_CLOCK_CNTL2_TP0, 0x22222222u},
    {CORE_RBBM_CLOCK_CNTL3_TP0, 0x22222222u},
    {CORE_RBBM_CLOCK_CNTL4_TP0, 0x00022222u},
    {CORE_RBBM_CLOCK_DELAY_TP0, 0x11111111u},
    {CORE_RBBM_CLOCK_DELAY2_TP0, 0x11111111u},
    {CORE_RBBM_CLOCK_DELAY3_TP0, 0x11111111u},
    {CORE_RBBM_CLOCK_DELAY4_TP0, 0x00011111u},
    {CORE_RBBM_CLOCK_HYST_TP0, 0x77777777u},
    {CORE_RBBM_CLOCK_HYST2_TP0, 0x77777777u},
    {CORE_RBBM_CLOCK_HYST3_TP0, 0x77777777u},
    {CORE_RBBM_CLOCK_HYST4_TP0, 0x00077777u},
    {CORE_RBBM_CLOCK_CNTL_RB0, 0x22222222u},
    {CORE_RBBM_CLOCK_CNTL2_RB0, 0x01002222u},
    {CORE_RBBM_CLOCK_CNTL_CCU0, 0x00002220u},
    {CORE_RBBM_CLOCK_HYST_RB_CCU0, 0x00040f00u},
    {CORE_RBBM_CLOCK_CNTL_RAC, 0x25222022u},
    {CORE_RBBM_CLOCK_CNTL2_RAC, 0x00005555u},
    {CORE_RBBM_CLOCK_DELAY_RAC, 0x00000011u},
    {CORE_RBBM_CLOCK_HYST_RAC, 0x00445044u},
    {CORE_RBBM_CLOCK_CNTL_TSE_RAS_RBBM, 0x04222222u},
    {CORE_RBBM_CLOCK_MODE_VFD, 0x00002222u},
    {CORE_RBBM_CLOCK_MODE_GPC, 0x00222222u},
    {CORE_RBBM_CLOCK_DELAY_HLSQ_2, 0x00000002u},
    {CORE_RBBM_CLOCK_MODE_HLSQ, 0x00002222u},
    {CORE_RBBM_CLOCK_DELAY_TSE_RAS_RBBM, 0x00004000u},
    {CORE_RBBM_CLOCK_DELAY_VFD, 0x00002222u},
    {CORE_RBBM_CLOCK_DELAY_GPC, 0x00000200u},
    {CORE_RBBM_CLOCK_DELAY_HLSQ, 0x00000000u},
    {CORE_RBBM_CLOCK_HYST_TSE_RAS_RBBM, 0x00000000u},
    {CORE_RBBM_CLOCK_HYST_VFD, 0x00000000u},
    {CORE_RBBM_CLOCK_HYST_GPC, 0x04104004u},
    {CORE_RBBM_CLOCK_HYST_HLSQ, 0x00000000u},
    {CORE_RBBM_CLOCK_CNTL_TEX_FCHE, 0x00000222u},
    {CORE_RBBM_CLOCK_DELAY_TEX_FCHE, 0x00000111u},
    {CORE_RBBM_CLOCK_HYST_TEX_FCHE, 0x00000000u},
    {CORE_RBBM_CLOCK_CNTL_UCHE, 0x22222222u},
    {CORE_RBBM_CLOCK_HYST_UCHE, 0x00000004u},
    {CORE_RBBM_CLOCK_DELAY_UCHE, 0x00000002u},
    {CORE_RBBM_ISDB_CNT, 0x00000182u},
    {CORE_RBBM_RAC_THRESHOLD_CNT, 0x00000000u},
    {CORE_RBBM_SP_HYST_CNT, 0x00000000u},
    {CORE_RBBM_CLOCK_CNTL_GMU_GX, 0x00000222u},
    {CORE_RBBM_CLOCK_DELAY_GMU_GX, 0x00000111u},
    {CORE_RBBM_CLOCK_HYST_GMU_GX, 0x00000555u},
};

#define GPU_HWCG_CLOCK_CNTL_ON 0x8aa8aa82u

static void gpu_core_enable_hwcg(void) {
    update32(gmu_reg(GMU_GPU_GMU_GX_SPTPRAC_CLOCK_CONTROL), 1u, 0u);
    for (size_t i = 0; i < sizeof(gpu_a690_hwcg_regs) /
                               sizeof(gpu_a690_hwcg_regs[0]); i++) {
        core_wr(gpu_a690_hwcg_regs[i].reg, gpu_a690_hwcg_regs[i].value);
    }
    wr32(gmu_reg(GMU_GPU_GMU_AO_GMU_CGC_MODE_CNTL), 0x00020200u);
    wr32(gmu_reg(GMU_GPU_GMU_AO_GMU_CGC_DELAY_CNTL), 0x00010111u);
    wr32(gmu_reg(GMU_GPU_GMU_AO_GMU_CGC_HYST_CNTL), 0x00005555u);
    update32(gmu_reg(GMU_GPU_GMU_GX_SPTPRAC_CLOCK_CONTROL), 1u, 1u);
    core_wr(CORE_RBBM_CLOCK_CNTL, GPU_HWCG_CLOCK_CNTL_ON);
    gpu_dmb();
    gpu_log("core hwcg on cntl=0x%08x sp_clk=0x%08x sptprac=0x%08x\n",
            core_rd(CORE_RBBM_CLOCK_CNTL),
            rd32(gmu_reg(GMU_GPU_GMU_GX_SPTPRAC_CLOCK_CONTROL)),
            rd32(gmu_reg(GMU_SPTPRAC_PWR_CLK_STATUS)));
}

#define GPU_PROTECT_RDONLY(start, len) \
    ((((uint32_t)(len) & 0x3fffu) << 18) | ((uint32_t)(start) & 0x3ffffu))
#define GPU_PROTECT_NORDWR(start, len) \
    ((1u << 31) | (((uint32_t)(len) & 0x3fffu) << 18) | \
     ((uint32_t)(start) & 0x3ffffu))

/* A690 CP access protection spans (word offsets). */
static const uint32_t gpu_a690_cp_protect[] = {
    GPU_PROTECT_RDONLY(0x00000, 0x004ff),
    GPU_PROTECT_RDONLY(0x00501, 0x00001),
    GPU_PROTECT_RDONLY(0x0050b, 0x002f4),
    GPU_PROTECT_NORDWR(0x0050e, 0x00000),
    GPU_PROTECT_NORDWR(0x00510, 0x00000),
    GPU_PROTECT_NORDWR(0x00534, 0x00000),
    GPU_PROTECT_NORDWR(0x00800, 0x00082),
    GPU_PROTECT_NORDWR(0x008a0, 0x00008),
    GPU_PROTECT_NORDWR(0x008ab, 0x00024),
    GPU_PROTECT_RDONLY(0x008de, 0x000ae),
    GPU_PROTECT_NORDWR(0x00900, 0x0004d),
    GPU_PROTECT_NORDWR(0x0098d, 0x00272),
    GPU_PROTECT_NORDWR(0x00e00, 0x00001),
    GPU_PROTECT_NORDWR(0x00e03, 0x0000c),
    GPU_PROTECT_NORDWR(0x03c00, 0x000c3),
    GPU_PROTECT_RDONLY(0x03cc4, 0x01fff),
    GPU_PROTECT_NORDWR(0x08630, 0x001cf),
    GPU_PROTECT_NORDWR(0x08e00, 0x00000),
    GPU_PROTECT_NORDWR(0x08e08, 0x00007),
    GPU_PROTECT_NORDWR(0x08e50, 0x0001f),
    GPU_PROTECT_NORDWR(0x08e80, 0x0027f),
    GPU_PROTECT_NORDWR(0x09624, 0x001db),
    GPU_PROTECT_NORDWR(0x09e60, 0x00011),
    GPU_PROTECT_NORDWR(0x09e78, 0x00187),
    GPU_PROTECT_NORDWR(0x0a630, 0x001cf),
    GPU_PROTECT_NORDWR(0x0ae02, 0x00000),
    GPU_PROTECT_NORDWR(0x0ae50, 0x0012f),
    GPU_PROTECT_NORDWR(0x0b604, 0x00000),
    GPU_PROTECT_NORDWR(0x0b608, 0x00006),
    GPU_PROTECT_NORDWR(0x0be02, 0x00001),
    GPU_PROTECT_NORDWR(0x0be20, 0x0015f),
    GPU_PROTECT_NORDWR(0x0d000, 0x005ff),
    GPU_PROTECT_NORDWR(0x0f000, 0x00bff),
    GPU_PROTECT_RDONLY(0x0fc00, 0x01fff),
    GPU_PROTECT_NORDWR(0x11c00, 0x00000),
};

#define GPU_CP_PROTECT_SLOTS_MAX 48u

static void gpu_core_set_cp_protect(void) {
    uint32_t count =
        (uint32_t)(sizeof(gpu_a690_cp_protect) /
                   sizeof(gpu_a690_cp_protect[0]));
    core_wr(CORE_CP_PROTECT_CNTL, 0xbu);
    for (uint32_t i = 0; i + 1u < count; i++) {
        core_wr(CORE_CP_PROTECT + i, gpu_a690_cp_protect[i]);
    }
    core_wr(CORE_CP_PROTECT + GPU_CP_PROTECT_SLOTS_MAX - 1u,
            gpu_a690_cp_protect[count - 1u]);
}

static int gpu_core_init(void) {
    if (g_core_ready) {
        return 0;
    }
    if (!g_gmu_booted || !g_sqe_loaded) {
        gpu_log("core preconditions missing\n");
        return -1;
    }
    gpu_log("core init begin\n");
    core_wr(CORE_CP_SQE_CNTL, 0);
    gpu_delay_us(1000);
    core_wr(CORE_RBBM_SW_RESET_CMD, 1);
    gpu_delay_us(100);
    core_wr(CORE_RBBM_SW_RESET_CMD, 0);
    gpu_delay_us(100);
    core_wr(CORE_RBBM_GBIF_HALT, 0);
    core_wr(CORE_GBIF_HALT, 0);
    core_wr(CORE_RBBM_SECVID_TSB_CNTL, 0);
    core_wr64(CORE_RBBM_SECVID_TSB_TRUSTED_BASE, 0);
    core_wr(CORE_RBBM_SECVID_TSB_TRUSTED_SIZE, 0);
    core_wr(CORE_RBBM_SECVID_TSB_ADDR_MODE, 1);
    core_wr(CORE_CP_ADDR_MODE_CNTL, 1);
    core_wr(CORE_VSC_ADDR_MODE_CNTL, 1);
    core_wr(CORE_GRAS_ADDR_MODE_CNTL, 1);
    core_wr(CORE_RB_ADDR_MODE_CNTL, 1);
    core_wr(CORE_PC_ADDR_MODE_CNTL, 1);
    core_wr(CORE_VFD_ADDR_MODE_CNTL, 1);
    core_wr(CORE_VPC_ADDR_MODE_CNTL, 1);
    core_wr(CORE_UCHE_ADDR_MODE_CNTL, 1);
    core_wr(CORE_SP_ADDR_MODE_CNTL, 1);
    core_wr(CORE_TPL1_ADDR_MODE_CNTL, 1);
    core_wr(CORE_HLSQ_ADDR_MODE_CNTL, 1);
    gpu_core_enable_hwcg();
    for (uint32_t i = 0; i < 4u; i++) {
        core_wr(CORE_GBIF_QSB_SIDE0 + i, 0x00071620u);
    }
    core_wr(CORE_RBBM_GBIF_CLIENT_QOS_CNTL, 0x3);
    core_wr(CORE_CP_ROQ_THRESHOLDS_2, 0x02000140u);
    core_wr(CORE_CP_ROQ_THRESHOLDS_1, 0x8040362cu);
    core_wr(CORE_CP_LPAC_PROG_FIFO_SIZE, 0x20u);
    core_wr(CORE_CP_MEM_POOL_SIZE, 128u);
    core_wr(CORE_PC_DBG_ECO_CNTL, 0x00800200u);
    core_wr(CORE_CP_AHB_CNTL, 1u);
    core_wr(CORE_RBBM_PERFCTR_CNTL, 1u);
    core_wr(CORE_CP_PERFCTR_CP_SEL0, 0u);
    core_wr(CORE_CP_CHICKEN_DBG, 0x00028801u);
    core_wr(CORE_RBBM_GBIF_CLIENT_QOS_CNTL, 0u);
    core_wr(CORE_UCHE_CMDQ_CONFIG, 0x90u);
    core_wr(CORE_RB_NC_MODE_CNTL, 0x814u);
    core_wr(CORE_SP_NC_MODE_CNTL, 0x24u);
    core_wr(CORE_TPL1_NC_MODE_CNTL, 0x4u);
    core_wr(CORE_UCHE_MODE_CNTL, 0x400000u);
    /* A690 static magic register state (Mesa freedreno a6xx_gen4). */
    core_wr(CORE_SP_UNKNOWN_AAF2, 0x00c00000u);
    core_wr(CORE_PC_MODE_CNTL, 0x1fu);
    core_wr(CORE_PC_POWER_CNTL, 7u);
    core_wr(CORE_VFD_POWER_CNTL, 7u);
    core_wr(CORE_TPL1_DBG_ECO_CNTL, 0x04c00000u);
    core_wr(CORE_GRAS_DBG_ECO_CNTL, 0u);
    core_wr(CORE_SP_CHICKEN_BITS, 0x00001400u);
    core_wr(CORE_SP_DBG_ECO_CNTL, 0x1200000u);
    core_wr(CORE_HLSQ_DBG_ECO_CNTL, 0u);
    core_wr(CORE_VPC_DBG_ECO_CNTL, 0x2000400u);
    core_wr(CORE_UCHE_UNKNOWN_0E12, 1u);
    core_wr(CORE_RB_DBG_ECO_CNTL, 0x100000u);
    core_wr(CORE_RB_RBP_CNTL, 0u);
    core_wr(CORE_RBBM_PERFCTR_GPU_BUSY_MASKED, 0xffffffffu);
    core_wr64(CORE_UCHE_WRITE_RANGE_MAX, 0x0001ffffffffffc0ull);
    core_wr64(CORE_UCHE_TRAP_BASE, 0x0001fffffffff000ull);
    core_wr64(CORE_UCHE_WRITE_THRU_BASE, 0x0001fffffffff000ull);
    core_wr(CORE_UCHE_FILTER_CNTL, 0x804u);
    core_wr(CORE_UCHE_CACHE_WAYS, 0x4u);
    core_wr(CORE_RBBM_INTERFACE_HANG_INT_CNTL, (1u << 30) | 0x4fffffu);
    core_wr(CORE_UCHE_CLIENT_PF, (1u << 7) | 1u);
    core_wr(CORE_TPL1_BICUBIC_WEIGHTS0, 0u);
    core_wr(CORE_TPL1_BICUBIC_WEIGHTS0 + 1u, 0x3fe05ff4u);
    core_wr(CORE_TPL1_BICUBIC_WEIGHTS0 + 2u, 0x3fa0ebeeu);
    core_wr(CORE_TPL1_BICUBIC_WEIGHTS0 + 3u, 0x3f5193edu);
    core_wr(CORE_TPL1_BICUBIC_WEIGHTS0 + 4u, 0x3f0243f0u);
    wr32(gmu_reg(GMU_GPU_GMU_AO_GPU_CX_BUSY_MASK), 0xff000000u);
    update32(gmu_reg(GMU_CX_GMU_POWER_COUNTER_SELECT_0), 0xffu, 0x20u);
    wr32(gmu_reg(GMU_CX_GMU_POWER_COUNTER_ENABLE), 1u);
    gpu_core_set_cp_protect();
    core_wr(CORE_CP_APRIV_CNTL, 0x6eu);
    core_wr(CORE_RBBM_INT_0_MASK, 0x03d0e242u);

    core_wr64(CORE_CP_SQE_INSTR_BASE, g_sqe_bo.pa);
    core_wr64(CORE_CP_RB_BASE, g_gpu_ring.pa);
    core_wr(CORE_CP_RB_CNTL, CORE_CP_RB_CNTL_DEFAULT);
    core_wr64(CORE_CP_RB_RPTR_ADDR, g_rptr_shadow.pa);
    ((volatile uint32_t *)g_rptr_shadow.va)[0] = 0;
    gpu_dmb();
    core_wr(CORE_CP_SQE_CNTL, 1u);
    gpu_dmb();
    gpu_log("core cp cfg sqe=0x%llx ring=0x%llx rptr=0x%llx\n",
            (unsigned long long)g_sqe_bo.pa,
            (unsigned long long)g_gpu_ring.pa,
            (unsigned long long)g_rptr_shadow.pa);
    gpu_log("core pre cp_int=0x%08x hw_fault=0x%08x rbbm=0x%08x\n",
            core_rd(CORE_CP_INTERRUPT_STATUS), core_rd(CORE_CP_HW_FAULT),
            core_rd(CORE_RBBM_STATUS));

    volatile uint32_t *ring = (volatile uint32_t *)g_gpu_ring.va;
    memset((void *)ring, 0, g_gpu_ring.size);
    uint32_t w = 0;
    ring[w++] = gpu_pm4_pkt7(CORE_CP_ME_INIT, 8);
    ring[w++] = 0x0000002fu;
    ring[w++] = 0x00000003u;
    ring[w++] = 0x20000000u;
    ring[w++] = 0;
    ring[w++] = 0;
    ring[w++] = 0;
    ring[w++] = 0;
    ring[w++] = 0;
    g_ring_wptr = w;
    gpu_dmb();
    core_wr(CORE_CP_RB_WPTR, w & (CORE_RING_WORDS - 1u));
    int drained = 0;
    for (unsigned i = 0; i < 500; i++) {
        if ((((volatile uint32_t *)g_rptr_shadow.va)[0] &
             (CORE_RING_WORDS - 1u)) == w) {
            drained = 1;
            break;
        }
        gpu_delay_us(1000);
    }
    gpu_log("core cp me_init %s rptr=0x%08x wptr=0x%08x int=0x%08x "
            "fault=0x%08x protect=0x%08x\n",
            drained ? "drained" : "timeout",
            core_rd(CORE_CP_RB_RPTR), core_rd(CORE_CP_RB_WPTR),
            core_rd(CORE_CP_INTERRUPT_STATUS), core_rd(CORE_CP_HW_FAULT),
            core_rd(CORE_CP_PROTECT_STATUS));
    if (!drained) {
        gpu_log("core rbbm=0x%08x int0=0x%08x\n", core_rd(CORE_RBBM_STATUS),
                core_rd(CORE_RBBM_INT_0_STATUS));
        return -1;
    }

    int zap_rc = gpu_zap_secure_exit();
    gpu_log("zap secure exit rc=%d\n", zap_rc);

    volatile uint32_t *scratch = (volatile uint32_t *)g_gpu_scratch.va;
    memset((void *)scratch, 0, g_gpu_scratch.size);
    static const uint32_t magic[4] = {
        0xdeadbeefu, 0x12345678u, 0xcafebabeu, 0x0badf00du,
    };
    uint64_t dst = g_gpu_scratch.pa + CORE_SELFTEST_OFF;
    uint32_t cmds[7];
    uint32_t n = 0;
    cmds[n++] = gpu_pm4_pkt7(CORE_CP_MEM_WRITE, 6);
    cmds[n++] = (uint32_t)dst;
    cmds[n++] = (uint32_t)(dst >> 32);
    for (uint32_t i = 0; i < 4u; i++) {
        cmds[n++] = magic[i];
    }
    int done = gpu_submit_ib(cmds, n) == 0;
    volatile uint32_t *mem =
        (volatile uint32_t *)(g_gpu_scratch.va + CORE_SELFTEST_OFF);
    gpu_log("core selftest fence=%s mem=%08x/%08x/%08x/%08x "
            "rptr=0x%08x wptr=0x%08x int=0x%08x\n",
            done ? "ok" : "timeout", mem[0], mem[1], mem[2], mem[3],
            core_rd(CORE_CP_RB_RPTR), core_rd(CORE_CP_RB_WPTR),
            core_rd(CORE_CP_INTERRUPT_STATUS));
    if (!done || mem[0] != magic[0] || mem[1] != magic[1] ||
        mem[2] != magic[2] || mem[3] != magic[3]) {
        gpu_log("core selftest failed rbbm=0x%08x int0=0x%08x fault=0x%08x "
                "protect=0x%08x\n",
                core_rd(CORE_RBBM_STATUS), core_rd(CORE_RBBM_INT_0_STATUS),
                core_rd(CORE_CP_HW_FAULT), core_rd(CORE_CP_PROTECT_STATUS));
        return -1;
    }
    g_cp_ready = true;
    (void)gpu_a2d_selftest();
    (void)gpu_low_selftest();
    gpu_gmu_oob_clear();
    g_core_ready = true;
    gpu_log("core cp ready\n");
    return 0;
}

static int map_region(unsigned long pa, unsigned long size, uintptr_t *out,
                      const char *name) {
    long va = mk_map_device(pa, size);
    if (va <= 0) {
        gpu_log("map %s 0x%08lx size 0x%lx failed (%ld)\n", name, pa, size,
                va);
        return -1;
    }
    *out = (uintptr_t)va;
    return 0;
}

static int gpu_sc8280xp_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (gpu_low_core_register(instance, &gpu_sc8280xp_low_backend) != 0) {
        return -12;
    }
    if (g_inited) {
        return 0;
    }
    g_inited = true;
    memset(&g_info, 0, sizeof(g_info));
    g_power_state = 0;

    if (!g_gpu_va) {
        gpu_log("GPU window unavailable\n");
        return -2;
    }
    g_power_state |= GPU_POWER_MAPPED;

    (void)map_region(ADRENO_GCC_PHY, ADRENO_GCC_SIZE, &g_gcc_va, "gcc");
    (void)map_region(ADRENO_PDC_PHY, ADRENO_PDC_SIZE, &g_pdc_va, "gmu-pdc");
    long cmd_db = mk_map_noncache(ADRENO_CMD_DB_PHY, ADRENO_CMD_DB_SIZE);
    if (cmd_db > 0) {
        g_cmd_db_va = (uintptr_t)cmd_db;
    } else {
        gpu_log("map cmd-db failed (%ld)\n", cmd_db);
    }
    (void)map_region(ADRENO_RSC_PHY, ADRENO_RSC_SIZE, &g_rsc_va, "apps-rsc");

    g_power_state |= gpu_power_up();
    if ((g_power_state & (GPU_POWER_RPMH_CX | GPU_POWER_RPMH_GFX |
                          GPU_POWER_GCC | GPU_POWER_CX_GDSC)) ==
        (GPU_POWER_RPMH_CX | GPU_POWER_RPMH_GFX | GPU_POWER_GCC |
         GPU_POWER_CX_GDSC)) {
        bool gmu_was_running = gpu_gmu_running();
        if (gmu_was_running && gpu_gmu_memory_alloc() == 0 &&
            gpu_gmu_fw_read() == 0) {
            (void)gpu_gmu_restore_icache();
            gpu_hfi_init();
        }
        if (gpu_gmu_memory_alloc() == 0 && gpu_gpu_memory_alloc() == 0 &&
            gpu_smmu_init(&g_gmu_icache, &g_gmu_dummy, &g_gmu_debug,
                          &g_gmu_log, &g_gmu_hfi) == 0) {
            (void)gpu_sqe_load();
            if (gmu_was_running) {
                gpu_log("gmu already running; warm reuse\n");
                if (gpu_gmu_oob_set() == 0) {
                    g_gmu_booted = true;
                    (void)gpu_core_init();
                } else {
                    gpu_log("warm reuse failed; cold reboot gmu\n");
                    if (gpu_gmu_fw_read() == 0 &&
                        gpu_gmu_rpmh_init() == 0 && gpu_gmu_boot() == 0) {
                        (void)gpu_core_init();
                    }
                }
            } else if (gpu_gmu_fw_read() == 0 && gpu_gmu_rpmh_init() == 0 &&
                       gpu_gmu_boot() == 0) {
                (void)gpu_core_init();
            }
        }
    }
    gpu_probe();
    return 0;
}

static int gpu_sc8280xp_info_instance(int instance, gpu_info_t *out) {
    if (instance != 0 || !out) {
        return -22;
    }
    if (gpu_sc8280xp_init_instance(0) != 0) {
        return -2;
    }
    *out = g_info;
    return 0;
}

const oa_gpu_ops_t gpu_sc8280xp_ops = {
    .init = gpu_sc8280xp_init_instance,
    .info = gpu_sc8280xp_info_instance,
    .comp = &gpu_sc8280xp_comp_ops,
    .low = &gpu_low_core_ops,
};

#ifndef OA_GPU_OPS_ONLY
/* Plenty of headroom for concurrent and short-lived clients.  Processes
 * that exit without closing their DRM descriptor cannot currently be
 * reaped by the service, so a small fixed table exhausts quickly. */
#define GPU_HANDLES 32
static int g_handles[GPU_HANDLES];
static bool g_handles_ready;

static void gpu_handles_init(void) {
    if (g_handles_ready) {
        return;
    }
    for (int i = 0; i < GPU_HANDLES; i++) {
        g_handles[i] = -1;
    }
    g_handles_ready = true;
}

static int gpu_text_same(const char *a, const char *b) {
    if (!a || !b) {
        return a == b;
    }
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int gpu_parse_name(const char *name) {
    if (!name || !name[0] || gpu_text_same(name, "gpu0") ||
        gpu_text_same(name, "gpu") || gpu_text_same(name, "0")) {

        return 0;
    }
    return -1;
}

int gpu_dev_instance(int dev) {
    if (!g_handles_ready || dev < 0 || dev >= GPU_HANDLES ||
        g_handles[dev] < 0) {
        return -1;
    }
    return g_handles[dev];
}

int gpu_open(const char *name) {
    int instance = gpu_parse_name(name);
    if (instance < 0) {
        return -2;
    }
    if (gpu_sc8280xp_ops.init(instance) != 0) {
        return -2;
    }
    gpu_handles_init();
    for (int i = 0; i < GPU_HANDLES; i++) {
        if (g_handles[i] < 0) {
            g_handles[i] = instance;
            return i;
        }
    }
    return -12;
}

int gpu_close(int dev) {
    if (gpu_dev_instance(dev) < 0) {
        return -22;
    }
    g_handles[dev] = -1;
    return 0;
}

int gpu_info(int dev, gpu_info_t *out) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_sc8280xp_ops.info(instance, out)
               : -22;
}

int gpu_comp_caps(int dev, gpu_comp_caps_t *out) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 && gpu_sc8280xp_ops.comp
               ? gpu_sc8280xp_ops.comp->caps(instance, out)
               : -22;
}

int gpu_comp_fill(int dev, const gpu_surface_t *dst, const gpu_rect_t *rect,
                  unsigned int color) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 && gpu_sc8280xp_ops.comp
               ? gpu_sc8280xp_ops.comp->fill(instance, dst, rect, color)
               : -22;
}

int gpu_comp_blit(int dev, const gpu_surface_t *src,
                  const gpu_rect_t *src_rect, const gpu_surface_t *dst,
                  const gpu_rect_t *dst_rect, unsigned int flags) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 && gpu_sc8280xp_ops.comp
               ? gpu_sc8280xp_ops.comp->blit(instance, src, src_rect, dst,
                                             dst_rect, flags)
               : -22;
}

int gpu_comp_sync(int dev) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 && gpu_sc8280xp_ops.comp
               ? gpu_sc8280xp_ops.comp->sync(instance)
               : -22;
}
#endif /* OA_GPU_OPS_ONLY */
