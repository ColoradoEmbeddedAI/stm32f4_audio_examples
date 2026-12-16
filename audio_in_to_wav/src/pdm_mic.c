/* Originally copied from an earlier internal project's pdm_mic.c; the capture
 * path (clocking, DMA, CIC filter) is unchanged, but the window/hop-ready
 * API has since been replaced with a plain monotonic sample counter — see
 * pdm_mic_get_ring()/pdm_mic_samples_written() and the "Windowing model"
 * comment in pdm_mic.h. */

#include "pdm_mic.h"
#include "stm32f407.h"
#include <string.h>

extern void uart_puts(const char *s);

/* ── Clock/decimation configuration ─────────────────────────────────────────
 *
 * PLLI2S: PLLM=8 (shared), PLLI2SN=213, PLLI2SR=2
 *   I2SxCLK = HSE/PLLM * PLLI2SN / PLLI2SR = 8/8 * 213 / 2 = 106.5 MHz
 *
 * I2S2: CHLEN=0 (16-bit channel), DATLEN=0 (16-bit data), I2SSTD=0 (Philips)
 *   Correct prescaler formula for CHLEN=0: FS = I2SxCLK / [32*(2*I2SDIV+ODD)]
 *   Target FS=32 kHz → (2*I2SDIV+ODD) = 106.5e6/(32*32000) = 104 → I2SDIV=52, ODD=0
 *   I2SDIV=52, ODD=0 → FS = 106.5e6/(32*104) = 31986 Hz ≈ 32 kHz
 *   BCLK = FS × 32 = 1.024 MHz (PDM clock to microphone)
 *   Each I2S frame = 2 channels × 16 bits = 32 CLK cycles
 *
 * PDM: The mic receives BCLK = 1.024 MHz on PB10.
 *   DMA reads halfwords from SPI2->DR at 64000 halfwords/sec
 *   (2 channels × 16 bits × 32 kHz = 64000 halfwords/sec = 1.024 Mbps)
 *   Both L and R halfwords carry consecutive PDM bits — the mic outputs
 *   continuously regardless of the I2S channel framing.
 *
 * CIC decimation: 3rd-order sinc filter, M=64
 *   PCM rate = 1.024 MHz / 64 = 16000 Hz
 *   Every 4 halfwords (64 PDM bits) → 1 int16 PCM sample
 *
 * DMA interrupt interval: 640 halfwords → 160 PCM samples = 10 ms
 *
 * NOTE: The output gain (PDM_GAIN_NUM / 2^PDM_GAIN_SHIFT, below) must be
 *   tuned empirically. CIC gain = M^3 = 262144 = 2^18, so the CIC output is
 *   scaled down to fit int16 with headroom for speech peaks. See the comment
 *   above PDM_GAIN_NUM for the tuning history and how to adjust it.
 */
/* Rational (multiply-then-shift) gain instead of a pure power-of-2 shift --
 * gives finer-grained control than the old PDM_SCALE_SHIFT alone could (whose steps
 * are always a full 2x apart). shift=1 clipped hard on normal-volume speech
 * (peak pinned at 32767, sustained RMS ~20000 during a spoken "yes" --
 * confirmed via captured-audio analysis during a debugging session).
 * shift=3 (factor 1/8 = 0.125) fixed that for moderate, consistent
 * speaking volume, but still occasionally clipped on louder/closer words.
 * PDM_GAIN_NUM/2^PDM_GAIN_SHIFT = 3/32 = 0.09375, ~25% quieter than shift=3,
 * trading a little signal strength for more headroom against those louder
 * words. This is still a fixed linear gain, not adaptive/AGC -- it can't
 * fully eliminate clipping if speaking volume swings very widely between
 * takes; that would need per-window normalization in the feature-extraction
 * pipeline (matched between src/spectrogram.c and
 * models/spectrogram_features.py, and a model retrain), which is a bigger
 * change than this driver-level gain tweak.
 * Tune empirically: if PCM values saturate (always ±32767), reduce
 * PDM_GAIN_NUM or increase PDM_GAIN_SHIFT. If values are tiny (< ±100 even
 * for loud speech), do the reverse. To check, record a few words with
 * tools/uart_to_wav.py and look at the waveform, not just the printed peak:
 * the CIC output can carry a DC offset (a few hundred counts) that inflates
 * peak and RMS even in a quiet room. */
#define PDM_GAIN_NUM        3
#define PDM_GAIN_SHIFT      5
#define PDM_DMA_HALF        640     /* halfwords per DMA half (10 ms of PDM) */
#define PDM_DMA_BUF         (PDM_DMA_HALF * 2)
#define PCM_PER_HALF        160     /* PCM samples produced per DMA half */

/* Ring buffer capacity in samples — the hard ceiling on how large a window
 * pdm_mic_get_ring()'s caller can request (see pdm_mic.h "Windowing model").
 * Bump this for bigger windows, or to give a small-hop/large-window caller
 * more margin before the DMA ISR overwrites data it hasn't consumed yet.
 * Currently 1 second at 16 kHz — sized for main.c's zero-overlap 8000-sample
 * (500 ms) streaming chunks, which leaves 8000 samples (500 ms) of margin. */
#define PCM_RING_SIZE       16000
#define BITS_PER_SAMPLE     64      /* PDM bits per PCM output (M=64) */
#define HALFWORDS_PER_SAMP  (BITS_PER_SAMPLE / 16)   /* = 4 */

/* ── Buffers ─────────────────────────────────────────────────────────────────
 *
 * dma_buf MUST be in main SRAM: DMA1 hardware cannot access CCM RAM.
 *
 * pcm_ring can be in CCM: it is written by pdm_process_half(), which is
 * CPU code (called from the DMA ISR). CCM is CPU-accessible. Moving it
 * to CCM frees 32 KB of main SRAM for the planned_pool.
 */
static uint16_t dma_buf[PDM_DMA_BUF];
__attribute__((section(".ccmram")))
static int16_t  pcm_ring[PCM_RING_SIZE];

/* Total samples captured since pdm_mic_init(); the caller derives its own
 * window/hop timing from this (see pdm_mic.h). Written only by the DMA ISR,
 * read by pdm_mic_samples_written() from the main loop — a 32-bit aligned
 * load/store is atomic on Cortex-M4, so no extra locking is needed. */
static volatile uint32_t pcm_write_idx;

/* Mic/PDM clock produces a large-amplitude transient after I2S is enabled
 * (analog settling), which saturates the CIC output and shows up as bogus
 * full-scale/DC-offset samples at the start of every capture. Originally set
 * to 2 (20ms) on the assumption this was a brief clock-startup pop, but
 * captured-audio analysis showed the
 * bad region actually lasting 1-4s and varying in onset/duration across
 * runs -- consistent with electrical settling/interference (e.g. a ground
 * loop between the ST-Link USB connection and a separate USB-serial UART
 * adapter) rather than a brief fixed clock transient. 300 halves (3s) is a
 * pragmatic margin based on every capture in that session being clean by
 * t=4s; if bad audio still appears past 3s, either raise this further or
 * address the underlying electrical noise source directly (try powering/
 * capturing without the ST-Link's USB connected, if your board's power
 * routing allows it). Discard this many DMA halves (10 ms each) before
 * recording real samples. */
#define WARMUP_HALVES       300
static volatile uint16_t warmup_halves_left = WARMUP_HALVES;  /* uint8_t was fine for the
                                                                 * original 20ms/2-half value
                                                                 * but overflows at 300 */

/* ── CIC filter state ────────────────────────────────────────────────────── */
static int32_t cic_int[3];
static int32_t cic_comb_prev[3];

/* ── DMA error diagnostics (temporary instrumentation) ──────────────────────
 * The ISR below used to clear DMA1 Stream3's error flags (TEIF/DMEIF/FEIF)
 * unconditionally, without ever checking them -- a real transfer/FIFO error
 * would silently pass through, and DMA1->S[3].CR is auto-disabled by
 * hardware on a transfer error per RM0090, which would stop new samples
 * from ever arriving without any visible symptom besides audio going bad.
 * This latches the red LED (PD14, already configured as output by
 * hal_init()) on the first DMA error and keeps re-asserting it every ISR
 * call thereafter (~10ms cadence), which outpaces main.c's ~500ms green-LED
 * heartbeat clearing every other LED bit -- so once lit, it stays
 * effectively solid for the rest of the run. */
static volatile uint32_t dma_error_count = 0;
static volatile uint8_t  dma_error_latched = 0;

/* ── Internal: process one DMA half ─────────────────────────────────────── */
static void pdm_process_half(const uint16_t *buf, uint32_t n_halfwords) {
    /* Process groups of HALFWORDS_PER_SAMP (4) halfwords = 64 PDM bits = 1 PCM sample */
    for (uint32_t i = 0; i + HALFWORDS_PER_SAMP <= n_halfwords; i += HALFWORDS_PER_SAMP) {
        /* Feed 64 PDM bits through CIC integrators */
        for (uint32_t w = 0; w < HALFWORDS_PER_SAMP; w++) {
            uint16_t word = buf[i + w];
            for (int b = 15; b >= 0; b--) {
                int32_t bit = (word >> b) & 1U ? 1 : -1;
                cic_int[0] += bit;
                cic_int[1] += cic_int[0];
                cic_int[2] += cic_int[1];
            }
        }

        /* CIC comb stages (run at decimated rate) */
        int32_t s = cic_int[2];
        for (int stage = 0; stage < 3; stage++) {
            int32_t diff = s - cic_comb_prev[stage];
            cic_comb_prev[stage] = s;
            s = diff;
        }

        /* Scale and saturate to int16. CIC gain = M^3 = 64^3 = 2^18; net gain
         * here is PDM_GAIN_NUM / 2^PDM_GAIN_SHIFT (see the comment by those
         * constants' definitions). s stays well within int32 range even
         * after the *PDM_GAIN_NUM multiply -- s itself tops out well below
         * the CIC's theoretical 2^18 ceiling for real speech. */
        int32_t pcm = (s * PDM_GAIN_NUM) >> PDM_GAIN_SHIFT;
        if (pcm >  32767) pcm =  32767;
        if (pcm < -32768) pcm = -32768;

        pcm_ring[pcm_write_idx % PCM_RING_SIZE] = (int16_t)pcm;
        pcm_write_idx++;
    }
}

/* ── DMA ISR ─────────────────────────────────────────────────────────────── */

void DMA1_Stream3_IRQHandler(void) {
    if (DMA1->LISR & DMA_LISR_HTIF3) {
        DMA1->LIFCR = DMA_LISR_HTIF3;
        if (warmup_halves_left) warmup_halves_left--;
        else pdm_process_half(dma_buf, PDM_DMA_HALF);
    } else if (DMA1->LISR & DMA_LISR_TCIF3) {
        DMA1->LIFCR = DMA_LISR_TCIF3;
        if (warmup_halves_left) warmup_halves_left--;
        else pdm_process_half(dma_buf + PDM_DMA_HALF, PDM_DMA_HALF);
    }
    /* Check error flags before clearing them -- see the dma_error_count
     * comment above. */
    if (DMA1->LISR & (DMA_LISR_TEIF3 | DMA_LISR_DMEIF3 | DMA_LISR_FEIF3)) {
        dma_error_count++;
        dma_error_latched = 1;
    }
    if (dma_error_latched) {
        GPIOD->BSRR = (1U << 14);  /* red LED on (PD14) */
    }
    DMA1->LIFCR = DMA_LISR_TEIF3 | DMA_LISR_DMEIF3 | DMA_LISR_FEIF3;
}

/* ── pdm_mic_init ────────────────────────────────────────────────────────── */
void pdm_mic_init(void) {
    /* 1. Enable clocks */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN | RCC_AHB1ENR_DMA1EN;
    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN;
    uart_puts("pdm: clocks\r\n");

    /* 2. Configure PLLI2S for 106.5 MHz I2S clock
     *    N=213, R=2 → VCO=8/8*213=213 MHz, PLLI2S_R=213/2=106.5 MHz */
    RCC->PLLI2SCFGR = RCC_PLLI2SCFGR_PLLI2SN(213) | RCC_PLLI2SCFGR_PLLI2SR(2);
    RCC->CR |= RCC_CR_PLLI2SON;
    uart_puts("pdm: waiting PLLI2SRDY\r\n");
    while (!(RCC->CR & RCC_CR_PLLI2SRDY));
    uart_puts("pdm: PLLI2S locked\r\n");

    /* 3. GPIO: PB10=I2S2_CK (AF5), PC3=I2S2_SD (AF5)
     *    High speed, no pull — the PDM signal is a fast bitstream */
    /* PB10 */
    GPIOB->MODER  &= ~(0x3U << 20);
    GPIOB->MODER  |=  (GPIO_MODER_AF << 20);
    GPIOB->OSPEEDR|=  (GPIO_OSPEEDR_VHIGH << 20);
    GPIOB->AFR[1] &= ~(0xFU << 8);
    GPIOB->AFR[1] |=  (5U << 8);   /* AF5 = I2S2 */

    /* PC3 */
    GPIOC->MODER  &= ~(0x3U << 6);
    GPIOC->MODER  |=  (GPIO_MODER_AF << 6);
    GPIOC->OSPEEDR|=  (GPIO_OSPEEDR_VHIGH << 6);
    GPIOC->AFR[0] &= ~(0xFU << 12);
    GPIOC->AFR[0] |=  (5U << 12);  /* AF5 = I2S2 */

    /* 4. Configure I2S2:
     *    Master receive, Philips standard, 16-bit data, 16-bit channel
     *    I2SDIV=6, ODD=1 → BCLK = 106.5e6/((2*6+1)*8) = 1.024 MHz */
    SPI2->I2SCFGR = SPI_I2SCFGR_I2SMOD
                  | SPI_I2SCFGR_I2SCFG(3)    /* master receive */
                  | SPI_I2SCFGR_I2SSTD(0)    /* Philips */
                  | SPI_I2SCFGR_DATLEN(0)    /* 16-bit data */
                  ;                           /* CHLEN=0: 16-bit channel */

    SPI2->I2SPR   = SPI_I2SPR_I2SDIV(52);  /* ODD=0 → FS ≈ 32 kHz, BCLK = 1.024 MHz */

    /* Enable DMA request on RXNE */
    SPI2->CR2 = SPI_CR2_RXDMAEN;

    /* 5. Configure DMA1 Stream3 Channel0 (I2S2_RX)
     *    Peripheral: SPI2->DR (16-bit, fixed address)
     *    Memory: dma_buf (16-bit, incrementing, double-buffer, circular) */
    /* Disable stream and wait */
    DMA1->S[3].CR &= ~DMA_SCR_EN;
    uart_puts("pdm: waiting DMA disable\r\n");
    while (DMA1->S[3].CR & DMA_SCR_EN);
    uart_puts("pdm: DMA disabled\r\n");

    DMA1->LIFCR = DMA_LISR_TCIF3 | DMA_LISR_HTIF3
                | DMA_LISR_TEIF3 | DMA_LISR_DMEIF3 | DMA_LISR_FEIF3;

    DMA1->S[3].PAR  = (uint32_t)&SPI2->DR;
    DMA1->S[3].M0AR = (uint32_t)&dma_buf[0];
    DMA1->S[3].NDTR = PDM_DMA_BUF;   /* full circular buffer: HT at half, TC at full */
    DMA1->S[3].FCR  = 0;  /* direct mode (no FIFO) */

    /* Circular (not double-buffer): single dma_buf of PDM_DMA_BUF halfwords.
     * HT fires when dma_buf[0..PDM_DMA_HALF-1] is full → ISR processes first half.
     * TC fires when dma_buf[PDM_DMA_HALF..PDM_DMA_BUF-1] is full → ISR processes second half.
     * DBM would fire HT at NDTR/2=320 items into M0 only, which is not what the ISR expects. */
    DMA1->S[3].CR = DMA_SCR_CHSEL(0)   /* channel 0 = SPI2_RX */
                  | DMA_SCR_PL(2)      /* high priority */
                  | DMA_SCR_MSIZE(1)   /* memory: 16-bit halfword */
                  | DMA_SCR_PSIZE(1)   /* periph: 16-bit halfword */
                  | DMA_SCR_MINC       /* memory increment */
                  | DMA_SCR_CIRC       /* circular */
                  | DMA_SCR_DIR(0)     /* periph-to-memory */
                  | DMA_SCR_HTIE       /* half-transfer interrupt */
                  | DMA_SCR_TCIE       /* transfer-complete interrupt */
                  | DMA_SCR_EN;

    /* 6. Enable DMA IRQ */
    NVIC_SetPriority(DMA1_Stream3_IRQn, 2);
    NVIC_EnableIRQ(DMA1_Stream3_IRQn);

    uart_puts("pdm: enabling I2S\r\n");
    /* 7. Enable I2S */
    SPI2->I2SCFGR |= SPI_I2SCFGR_I2SE;
    uart_puts("pdm: I2S enabled\r\n");
}

/* ── pdm_mic_get_ring / pdm_mic_samples_written ─────────────────────────── */
void pdm_mic_get_ring(const int16_t **ring, uint32_t *ring_capacity) {
    *ring          = pcm_ring;
    *ring_capacity = PCM_RING_SIZE;
}

uint32_t pdm_mic_samples_written(void) {
    return pcm_write_idx;
}
