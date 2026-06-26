#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include "inttypes.h"
#include "stdbool.h"

#include "hardware/pio.h"

#define PIO_VIDEO pio0
#define PIO_VIDEO_ADDR pio0
#define VIDEO_DMA_IRQ (DMA_IRQ_0)

#ifndef HDMI_BASE_PIN
#define HDMI_BASE_PIN (6)
#endif

#if defined(ZERO) || defined(ZERO2)
	#define HDMI_PIN_RGB_notBGR (0)
	#define HDMI_PIN_invert_diffpairs (0)
	#define beginHDMI_PIN_data (HDMI_BASE_PIN)
	#define beginHDMI_PIN_clk (HDMI_BASE_PIN + 6)
#else
	#define HDMI_PIN_RGB_notBGR (1)
	#define HDMI_PIN_invert_diffpairs (1)
	#define beginHDMI_PIN_clk (HDMI_BASE_PIN)
	#define beginHDMI_PIN_data (HDMI_BASE_PIN+2)
#endif

#define TEXTMODE_COLS 53
#define TEXTMODE_ROWS 30

// HDMI audio support. Normally RP2350-only; the experimental CMake option
// HDMI_AUDIO_RP2040 enables it on RP2040 too (Data Island TERC4 encoding moved
// off the video ISR into the core0 producer — see hdmi.c HDMI_AUDIO_PREENCODE).
#if !PICO_RP2040 || defined(HDMI_AUDIO_RP2040)
#define HDMI_AUDIO_SUPPORTED 1
#else
#define HDMI_AUDIO_SUPPORTED 0
#endif

// HDMI audio support
#if HDMI_AUDIO_SUPPORTED
// Allocates the packet queue + sample rings (~36.9 KB) on first call and
// brings the audio hardware tables up. Returns false on OOM or if the video
// mode can't carry Data Islands. Managed by HdmiAudioSubsys — prefer
// HdmiAudioSubsys::request() over calling this directly.
bool hdmi_audio_init(void);
// Stops island emission (waits out the in-flight core1 ISR) and frees the
// buffers allocated by hdmi_audio_init().
void hdmi_audio_deinit(void);
void hdmi_audio_write_sample(int16_t left, int16_t right);
// Diagnostic stage of the staged-injection debug build:
// -1 = audio disabled or staging compiled out, 0..3 = active stage
int hdmi_audio_dbg_stage(void);
// Producer/consumer counters: packet queue (wr/rd) and sample ring (wr/rd)
void hdmi_audio_dbg_stats(uint32_t *q_prod, uint32_t *q_cons, uint32_t *s_prod, uint32_t *s_cons);
#endif

#if HDMI_AUDIO_BUDGET_PROBE
// HDMI-audio CPU-budget probe (RP2040 feasibility diagnostic). See hdmi.c.
extern volatile uint32_t hdmi_isr_max_us;    // worst-case video ISR duration (µs, passive)
extern volatile uint32_t hdmi_probe_enc2_ns; // cost of 2 TERC4 packs (ns) — in-ISR encode path
extern volatile uint32_t hdmi_probe_splat_ns;// cost of one 32-uint64 blob copy (ns) — off-ISR path
void     hdmi_probe_init(void);              // run the micro-benchmarks (core1, once)
uint32_t hdmi_probe_line_period_ns(void);    // nominal line period (ns) at current mode/clk
uint32_t hdmi_probe_budget_ns(void);         // per-pair ISR deadline = 2*line_period (pixel doubling)
#endif

// Hot video mode reinit (reuses existing PIO/DMA resources)
void hdmi_reinit(void);
// Call from core1 loop to process pending reinit
void hdmi_poll_reinit(void);

// TODO: Сделать настраиваемо
static const uint8_t textmode_palette[16] = {
    200, 201, 202, 203, 204, 205, 206, 207, 208, 209, 210, 211, 212, 213, 214, 215
};

#ifdef __cplusplus
}
#endif
