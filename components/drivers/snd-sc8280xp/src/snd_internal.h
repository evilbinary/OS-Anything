/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP ADSP / LPASS / SoundWire / WSA8835 playback driver internals.
 */

#ifndef OA_SND_INTERNAL_H
#define OA_SND_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "audio.h"
#include "libuser.h"
#include "runtime.h"

#define SND_FIFO_BYTES 16384u
#define SND_RX_BYTES 512u
#define SND_INTENTS 20u
#define SND_REMOTE_INTENTS 32u
#define SND_PERIOD_BYTES AUDIO_PERIOD_BYTES
#define SND_BUFFER_BYTES AUDIO_BUFFER_BYTES
#define SND_SLOTS (SND_BUFFER_BYTES / SND_PERIOD_BYTES)
#define SND_PCM_RATE 48000u
#define SND_VOLUME_DEFAULT 50u
#define SND_VOLUME_MAX 100u

#define SND_DMA_IOVA 0x10000000u
#define SND_DMA_SID 0x0c01u
#define SND_DMA_DSP_HI ((uint32_t)(SND_DMA_SID & 0x0fu))

#define SND_GET_SPF_STATE 0x01001021u
#define SND_SPF_STATE_RSP 0x02001007u
#define SND_BASIC_RSP 0x02001005u
#define SND_GPR_DOMAIN_MASK 0xffffu

static inline uint32_t snd_le32(const void *data) {
    const uint8_t *p = (const uint8_t *)data;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static inline uint16_t snd_le16(const void *data) {
    const uint8_t *p = (const uint8_t *)data;
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline void snd_put32(void *data, uint32_t value) {
    uint8_t *p = (uint8_t *)data;
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static inline void snd_put16(void *data, uint16_t value) {
    uint8_t *p = (uint8_t *)data;
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static inline void snd_barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static inline void snd_dmb(void) {
    __asm__ volatile("dmb sy" ::: "memory");
}

void snd_log(const char *format, ...);
uint64_t snd_now_ms(void);
void snd_delay_us(uint32_t us);
void snd_delay_ms(uint32_t ms);

typedef int (*snd_checkpoint_fn)(const char *stage);
int snd_checkpoint(const char *stage);

/* ---- SMEM / SMP2P / IPCC / GLINK protocol ------------------------------ */

typedef struct {
    uint8_t *base;
    uint32_t size;
    uint32_t offset;
    uint32_t cacheline;
} snd_smem_part_t;

int snd_smem_partition(uint8_t *smem, uint32_t bytes, snd_smem_part_t *out);
int snd_smem_find(const snd_smem_part_t *part, uint16_t item, uint8_t **data,
                  uint32_t *bytes);
int snd_smem_alloc(const snd_smem_part_t *part, uint16_t item, uint32_t bytes,
                   uint8_t **data);
int snd_smp2p_out(uint8_t *data, uint32_t bytes);
int snd_smp2p_state(const uint8_t *data, uint32_t bytes, uint32_t *state);
uint32_t snd_ipcc_take(uint32_t (*read)(void *),
                       void (*clear)(void *, uint32_t), void *context);

typedef struct {
    uint32_t id;
    uint32_t size;
    uint8_t busy;
} snd_intent_t;

typedef struct snd_glink {
    uint8_t *tx;
    uint8_t *rx;
    volatile uint32_t *desc;
    uint32_t fifo_bytes;
    uint16_t remote_cid;
    uint8_t version_ack;
    uint8_t open_sent;
    uint8_t open_ack;
    uint8_t advertised;
    uint8_t failed;
    uint8_t intent_requested;
    uint8_t _pad;
    uint32_t features;
    uint32_t rx_packets;
    uint32_t tx_packets;
    uint32_t last_cmd;
    uint16_t last_p1;
    uint16_t _pad2;
    uint32_t last_p2;
    uint32_t received[SND_INTENTS];
    uint32_t remaining[SND_INTENTS];
    uint8_t message[SND_INTENTS][SND_RX_BYTES];
    snd_intent_t intents[SND_REMOTE_INTENTS];
    void *context;
    void (*kick)(void *context);
    void (*receive)(void *context, const uint8_t *data, uint32_t bytes);
    void (*channel)(void *context, const char *name);
} snd_glink_t;

int snd_glink_start(snd_glink_t *link);
int snd_glink_poll(snd_glink_t *link);
int snd_glink_send(snd_glink_t *link, const void *data, uint32_t bytes);
int snd_glink_ready(const snd_glink_t *link);

uint32_t snd_spf_request(uint8_t packet[40], uint32_t token);
int snd_spf_response(const uint8_t *packet, uint32_t bytes, uint32_t token,
                     uint32_t *state);

/* ---- ADSP firmware / boot --------------------------------------------- */

#define SND_CARVEOUT_PA 0x86c00000ULL
#define SND_CARVEOUT_BYTES 0x02000000u
#define SND_METADATA_BYTES 0x4000u
#define SND_FW_PATH "/fat/etc/firmware/qcadsp8280.mbn"

typedef struct {
    uint32_t min_address;
    uint32_t span;
    uint32_t header_bytes;
    uint32_t hash_offset;
    uint32_t hash_bytes;
    uint32_t phoff;
    uint32_t phnum;
} snd_fw_info_t;

int snd_fw_stage_file(const char *path, volatile uint8_t *carveout,
                      snd_fw_info_t *info);
int snd_fw_build_metadata(const char *path, const snd_fw_info_t *info,
                          uint8_t *dst, uint32_t *len);

/* ---- ADSP transport ---------------------------------------------------- */

typedef int (*snd_send_fn)(void *context, const uint8_t *data, uint32_t bytes);

void snd_adsp_poll(void);
int snd_adsp_ready(void);
int snd_adsp_failed(void);
int snd_adsp_glink_send(const uint8_t *data, uint32_t bytes);
int snd_transport_send(void *context, const uint8_t *data, uint32_t bytes);
void snd_adsp_register_receive(void (*fn)(void *ctx, const uint8_t *data,
                                          uint32_t bytes), void *ctx);
int snd_adsp_state(uint32_t *out);
int snd_adsp_glink_started(void);
uint32_t snd_adsp_last_cmd(void);
uint16_t snd_adsp_last_p1(void);
uint32_t snd_adsp_last_p2(void);

/* ---- LPASS / SoundWire / WSA ------------------------------------------ */

typedef struct {
    void *context;
    uint32_t (*read)(void *context, uint32_t offset);
    void (*write)(void *context, uint32_t offset, uint32_t value);
    uint8_t write_depth;
    uint8_t read_id;
    uint8_t write_id;
} snd_swr_bus_t;

int snd_swr_read8(snd_swr_bus_t *bus, uint8_t device, uint16_t address,
                  uint8_t *value);
int snd_swr_write8(snd_swr_bus_t *bus, uint8_t device, uint16_t address,
                   uint8_t value);
int snd_swr_switch_bank(snd_swr_bus_t *bus, uint8_t bank,
                        uint8_t frame_control);

int snd_lpass_begin(void);
int snd_lpass_poll(void);
void snd_lpass_receive(const uint8_t *packet, uint32_t bytes);
int snd_lpass_enable(unsigned enable);
int snd_lpass_close(void);

/* ---- AudioReach graph / PCM memory / playback ------------------------- */

#define SND_GRAPH_PACKET_BYTES 1024u

uint32_t snd_graph_packet(uint8_t *packet, uint32_t capacity, unsigned step,
                          uint32_t token);
int snd_graph_begin(void);
int snd_graph_poll(void);
void snd_graph_receive(const uint8_t *packet, uint32_t bytes);
unsigned snd_graph_is_open(void);
void snd_graph_mark_closed(void);

typedef struct snd_pcm_slot {
    unsigned state;
    uint32_t bytes;
    uint32_t token;
    uint64_t deadline;
} snd_pcm_slot_t;

int snd_pcm_map_begin(void);
int snd_pcm_map_poll(void);
void snd_pcm_receive(const uint8_t *packet, uint32_t bytes);
uint32_t snd_pcm_handle(void);
void *snd_pcm_buffer(void);
void snd_pcm_dma_published(void);
int snd_pcm_dma_release(void);

int snd_playback_begin(void);
int snd_playback_poll(void);
void snd_playback_receive(const uint8_t *packet, uint32_t bytes);
int snd_playback_write(const void *data, uint32_t bytes);
int snd_playback_volume(unsigned percent);
int snd_playback_drain(void);
int snd_playback_stop(void);
uint32_t snd_playback_volume_get(void);
unsigned snd_playback_queued(void);
void snd_playback_get_summary(audio_status_t *out);

/* Public status snapshot helper used by snd_sc8280xp.c. */
void snd_set_stage(unsigned stage, const char *name);
void snd_set_error(const char *text);
int snd_selftest_status(audio_status_t *out);

#endif /* OA_SND_INTERNAL_H */
