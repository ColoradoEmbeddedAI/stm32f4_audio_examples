/* Originally copied from an earlier internal project's pdm_mic.h */

#ifndef PDM_MIC_H
#define PDM_MIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Windowing model ─────────────────────────────────────────────────────────
 *
 * This driver does not know about "windows" or "hops" at all — it just
 * captures PCM samples continuously into a circular ring and hands the
 * caller a raw pointer plus a monotonically increasing sample counter.
 * The caller (main.c) decides window size and hop/overlap purely with its
 * own arithmetic on that counter. This means changing window size or overlap
 * never requires touching pdm_mic.c/synthetic_mic.c — only the caller's own
 * constants.
 *
 * Typical caller pattern, given caller-chosen WINDOW_SAMPLES and HOP_SAMPLES
 * (HOP_SAMPLES < WINDOW_SAMPLES gives overlap; HOP_SAMPLES == WINDOW_SAMPLES
 * gives zero overlap, i.e. plain back-to-back chunking):
 *
 *   const int16_t *ring;
 *   uint32_t       ring_capacity;
 *   pdm_mic_get_ring(&ring, &ring_capacity);   // once, at startup
 *
 *   uint32_t next_emit = WINDOW_SAMPLES;  // first window ready once this
 *                                         // many samples have been captured
 *   while (1) {
 *       uint32_t written = pdm_mic_samples_written();
 *       while ((int32_t)(written - next_emit) >= 0) {
 *           uint32_t start      = next_emit - WINDOW_SAMPLES;  // anchor on
 *                                                               // next_emit,
 *                                                               // NOT on
 *                                                               // `written`,
 *                                                               // so backlog
 *                                                               // drains as
 *                                                               // distinct
 *                                                               // windows
 *                                                               // instead of
 *                                                               // replaying
 *                                                               // the newest
 *                                                               // one
 *           uint32_t ring_start = start % ring_capacity;
 *           // consume WINDOW_SAMPLES samples from ring[], starting at
 *           // ring_start, wrapping modulo ring_capacity
 *           next_emit += HOP_SAMPLES;
 *       }
 *   }
 *
 * Constraint: WINDOW_SAMPLES must be <= ring_capacity (PCM_RING_SIZE, set in
 * pdm_mic.c/synthetic_mic.c — bump it there for bigger windows). Beyond
 * that, the ring also needs *margin* over the hop so the caller has time to
 * consume a window before the DMA/synthetic producer overwrites it:
 * margin = ring_capacity - HOP_SAMPLES. A small margin (e.g. requesting a
 * 1-second window with only a 20 ms hop between windows, leaving just 20 ms
 * of ring headroom) means the consumer must finish processing every window
 * almost immediately — increase PCM_RING_SIZE beyond WINDOW_SAMPLES to give
 * real slack if the hop is small relative to the window. */

/* Configures PLLI2S, I2S2/SPI2, and DMA1 Stream3 for continuous PDM audio
 * capture from the onboard MP45DT02 microphone (PB10=CLK, PC3=DATA).
 *
 * Clock: PLLI2SN=213 / PLLI2SR=2 → 106.5 MHz I2S clock
 *        I2SDIV=6, ODD=1 → 1.024 MHz bit clock (PDM clock to mic)
 *        16-bit channel → FS = 32 kHz at I2S level
 *        CIC decimation ×64 → 16 kHz PCM output
 *
 * After pdm_mic_init(), the DMA runs continuously in background. Call
 * pdm_mic_get_ring() once to get the buffer, then poll
 * pdm_mic_samples_written() from the main loop (see "Windowing model"
 * above). */
void pdm_mic_init(void);

/* Sets *ring to the circular PCM sample buffer and *ring_capacity to its
 * length in samples (PCM_RING_SIZE). The pointer and capacity never change
 * after pdm_mic_init(), so call this once and cache the results. */
void pdm_mic_get_ring(const int16_t **ring, uint32_t *ring_capacity);

/* Returns the total number of PCM samples captured since pdm_mic_init()
 * (monotonically increasing, wraps only on uint32_t overflow after ~74
 * hours at 16 kHz). Sample index N lives at ring[N % ring_capacity].
 * Non-blocking — never waits for new data. */
uint32_t pdm_mic_samples_written(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* PDM_MIC_H */
