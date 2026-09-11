/* Adapted from ../../../echo_voice/src/audio_out.c (known-working CS43L22/
 * I2S3 register sequence). Changes from that file:
 *   - Added PLLI2S startup here (copied from
 *     ../../../wakeword_et_dev/src/pdm_mic.c's pdm_mic_init()) -- echo_voice
 *     relies on pdm_mic_init() already having started PLLI2S since it also
 *     has a mic path; this project has none, so audio_out_init() must do
 *     it itself.
 *   - fill_dac_buf() now pulls samples from uart_rx.c's ring buffer
 *     (uart_rx_pop_samples()) instead of a mic delay ring, pads with
 *     silence on underrun, and stops once total_samples have been played
 *     (see audio_out_set_total_samples()/audio_out_is_done()).
 *   - I2C1 init, CS43L22 anti-click/register sequence, and the I2S3/DMA1
 *     Stream5 setup are otherwise unchanged.
 */

#include "audio_out.h"
#include "uart_rx.h"
#include "hal.h"
#include "stm32f407.h"

/*
 * I2S3 / CS43L22 clock configuration
 * ─────────────────────────────────────
 * PLLI2S: N=213, R=2 → 106.5 MHz (started below, in audio_out_init())
 *
 * I2S3 master transmit, 16-bit channel (CHLEN=0), Philips, MCKOE=1:
 *   FS = I2SxCLK / (256 × (2×I2SDIV + ODD))
 *      = 106.5e6  / (256 × 26)
 *      = 106.5e6  / 6656 ≈ 16001 Hz  ← ~16 kHz ✓
 *   I2SDIV=13, ODD=0
 *   MCLK = 256 × FS ≈ 4.096 MHz → drives CS43L22 in 256×FS mode
 *
 * DMA1 Stream5 CH0 (SPI3_TX): memory→peripheral, circ, 16-bit
 *   DAC_DMA_TOTAL = 640 halfwords (2 × 320)
 *   One DMA half = 320 halfwords = 160 stereo frames = 10 ms @ 16 kHz
 *   HTIF at 320: first half played → refill second half
 *   TCIF at 640: second half played → refill first half
 *
 * CS43L22 I2C address (ADDR pin tied to GND on the Discovery board):
 *   7-bit = 0x4A  →  8-bit write byte = 0x94
 */

#define CS43L22_ADDR    0x4AU
#define DAC_DMA_HALF    320   /* halfwords per DMA half (160 frames × 2 ch) */
#define DAC_DMA_TOTAL   (DAC_DMA_HALF * 2)
#define DAC_FRAMES_HALF (DAC_DMA_HALF / 2)   /* 160 mono frames per half */

/* DAC DMA double-buffer — must be in main SRAM (DMA1 cannot reach CCM) */
static int16_t dac_buf[DAC_DMA_TOTAL];

static uint32_t total_samples;
static uint32_t samples_played;
static volatile uint8_t playback_done;

void audio_out_set_total_samples(uint32_t n) {
    total_samples = n;
    samples_played = 0;
    playback_done = 0;
}

int audio_out_is_done(void) {
    return playback_done;
}

/* ── Polled I2C1 master write ─────────────────────────────────────────────── */

static void i2c1_init(void) {
    /* GPIO: PB6=SCL (AF4), PB9=SDA (AF4) — open-drain, pull-up */
    GPIOB->MODER   &= ~((3U << 12) | (3U << 18));
    GPIOB->MODER   |=  (GPIO_MODER_AF << 12) | (GPIO_MODER_AF << 18);
    GPIOB->OTYPER  |=  (1U << 6) | (1U << 9);        /* open-drain */
    GPIOB->OSPEEDR |=  (GPIO_OSPEEDR_HIGH << 12) | (GPIO_OSPEEDR_HIGH << 18);
    GPIOB->PUPDR   &= ~((3U << 12) | (3U << 18));
    GPIOB->PUPDR   |=  (GPIO_PUPDR_PU << 12) | (GPIO_PUPDR_PU << 18);
    GPIOB->AFR[0]  &= ~(0xFU << 24);   /* PB6: AFR[0] bits [27:24] */
    GPIOB->AFR[0]  |=  (4U << 24);     /* AF4 = I2C1_SCL */
    GPIOB->AFR[1]  &= ~(0xFU << 4);    /* PB9: AFR[1] bits [7:4]  */
    GPIOB->AFR[1]  |=  (4U << 4);      /* AF4 = I2C1_SDA */

    /* Software-reset I2C1 then configure */
    I2C1->CR1 = I2C_CR1_SWRST;
    I2C1->CR1 = 0;

    /* APB1 peripheral clock = 42 MHz */
    I2C1->CR2   = 42U;
    /* Standard mode 100 kHz: CCR = 42 MHz / (2 × 100 kHz) = 210 */
    I2C1->CCR   = 210U;
    /* TRISE = floor(1000 ns / (1/42 MHz)) + 1 = 42 + 1 = 43 */
    I2C1->TRISE = 43U;

    I2C1->CR1 = I2C_CR1_PE;
}

/* Write one register to the CS43L22 (polled, blocking). */
static void cs43_write(uint8_t reg, uint8_t val) {
    /* Wait until bus is free */
    while (I2C1->SR2 & I2C_SR2_BUSY);

    /* START */
    I2C1->CR1 |= I2C_CR1_START;
    while (!(I2C1->SR1 & I2C_SR1_SB));

    /* Address phase: 7-bit address + write bit */
    I2C1->DR = (uint32_t)(CS43L22_ADDR << 1);   /* = 0x94, write */
    while (!(I2C1->SR1 & I2C_SR1_ADDR));
    (void)I2C1->SR1;   /* clear ADDR by reading SR1 then SR2 */
    (void)I2C1->SR2;

    /* Register address */
    while (!(I2C1->SR1 & I2C_SR1_TXE));
    I2C1->DR = reg;

    /* Data byte */
    while (!(I2C1->SR1 & I2C_SR1_TXE));
    I2C1->DR = val;

    /* Wait for both bytes transmitted (BTF = byte-transfer-finished) */
    while (!(I2C1->SR1 & I2C_SR1_BTF));

    /* STOP */
    I2C1->CR1 |= I2C_CR1_STOP;
}

/* ── DAC DMA ISR ─────────────────────────────────────────────────────────── */

/*
 * Fill 'n_halfwords' of the DAC buffer, pulling mono samples from the UART
 * RX ring (uart_rx.c) and duplicating each to both stereo channels. Pads
 * with silence on underrun (ring ran dry) or once total_samples have all
 * been played (sets playback_done).
 */
static void fill_dac_buf(int16_t *buf, uint32_t n_halfwords) {
    uint32_t n_frames = n_halfwords >> 1;   /* divide by 2: halfwords → frames */
    int16_t  tmp[DAC_FRAMES_HALF];
    uint32_t want = n_frames;

    if (playback_done) {
        want = 0;
    } else if (samples_played + want > total_samples) {
        want = total_samples - samples_played;
    }

    uint32_t got = want ? uart_rx_pop_samples(tmp, want) : 0;
    samples_played += got;
    if (samples_played >= total_samples)
        playback_done = 1;

    for (uint32_t i = 0; i < n_frames; i++) {
        int16_t s = (i < got) ? tmp[i] : 0;   /* silence past underrun/EOF */
        buf[i * 2]     = s;   /* left  channel */
        buf[i * 2 + 1] = s;   /* right channel */
    }
}

void DMA1_Stream5_IRQHandler(void) {
    if (DMA1->HISR & DMA_HISR_HTIF5) {
        /* First half (dac_buf[0..DAC_DMA_HALF-1]) just sent — safe to refill it */
        DMA1->HIFCR = DMA_HISR_HTIF5;
        fill_dac_buf(&dac_buf[0], DAC_DMA_HALF);
    } else if (DMA1->HISR & DMA_HISR_TCIF5) {
        /* Second half just sent — safe to refill it */
        DMA1->HIFCR = DMA_HISR_TCIF5;
        fill_dac_buf(&dac_buf[DAC_DMA_HALF], DAC_DMA_HALF);
    }
    DMA1->HIFCR = DMA_HISR_TEIF5 | DMA_HISR_DMEIF5 | DMA_HISR_FEIF5;
}

/* ── audio_out_init ──────────────────────────────────────────────────────── */

void audio_out_init(void) {
    /* Enable clocks (GPIOA/B/C/D already on from hal_init; DMA1 may not be) */
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN;
    RCC->APB1ENR |= RCC_APB1ENR_SPI3EN | RCC_APB1ENR_I2C1EN;

    /* Start PLLI2S: N=213, R=2 → 106.5 MHz I2S clock.
     * (echo_voice relies on pdm_mic_init() having already done this; this
     * project has no mic path, so it's done here instead.) */
    RCC->PLLI2SCFGR = RCC_PLLI2SCFGR_PLLI2SN(213) | RCC_PLLI2SCFGR_PLLI2SR(2);
    RCC->CR |= RCC_CR_PLLI2SON;
    while (!(RCC->CR & RCC_CR_PLLI2SRDY));

    /* ── CS43L22 RESET: PD4 output, assert low ── */
    GPIOD->MODER &= ~(3U << 8);
    GPIOD->MODER |=  (GPIO_MODER_OUTPUT << 8);  /* PD4 = output */
    GPIOD->BSRR   = (1U << (4 + 16));           /* PD4 = 0 (RESET asserted) */

    /* ── I2S3 GPIO (all AF6) ──
     *   PA4  = I2S3_WS  (LRCK)
     *   PC7  = I2S3_MCK (master clock → CS43L22 MCLK)
     *   PC10 = I2S3_CK  (bit clock)
     *   PC12 = I2S3_SD  (serial data out)
     */
    /* PA4: MODER bits [9:8] */
    GPIOA->MODER   &= ~(3U << 8);
    GPIOA->MODER   |=  (GPIO_MODER_AF << 8);
    GPIOA->OSPEEDR |=  (GPIO_OSPEEDR_VHIGH << 8);
    GPIOA->AFR[0]  &= ~(0xFU << 16);
    GPIOA->AFR[0]  |=  (6U << 16);   /* AF6 = I2S3_WS */

    /* PC7: MODER bits [15:14] */
    GPIOC->MODER   &= ~(3U << 14);
    GPIOC->MODER   |=  (GPIO_MODER_AF << 14);
    GPIOC->OSPEEDR |=  (GPIO_OSPEEDR_VHIGH << 14);
    GPIOC->AFR[0]  &= ~(0xFU << 28);
    GPIOC->AFR[0]  |=  (6U << 28);   /* AF6 = I2S3_MCK */

    /* PC10: MODER bits [21:20] */
    GPIOC->MODER   &= ~(3U << 20);
    GPIOC->MODER   |=  (GPIO_MODER_AF << 20);
    GPIOC->OSPEEDR |=  (GPIO_OSPEEDR_VHIGH << 20);
    GPIOC->AFR[1]  &= ~(0xFU << 8);
    GPIOC->AFR[1]  |=  (6U << 8);    /* AF6 = I2S3_CK */

    /* PC12: MODER bits [25:24] */
    GPIOC->MODER   &= ~(3U << 24);
    GPIOC->MODER   |=  (GPIO_MODER_AF << 24);
    GPIOC->OSPEEDR |=  (GPIO_OSPEEDR_VHIGH << 24);
    GPIOC->AFR[1]  &= ~(0xFU << 16);
    GPIOC->AFR[1]  |=  (6U << 16);   /* AF6 = I2S3_SD */

    /* ── I2S3: master transmit, Philips, 16-bit, MCKOE=1 ──
     *   I2SDIV=13, ODD=0 → FS ≈ 16 kHz with 106.5 MHz PLLI2S clock
     */
    SPI3->I2SCFGR = SPI_I2SCFGR_I2SMOD
                  | SPI_I2SCFGR_I2SCFG(2)   /* master transmit */
                  | SPI_I2SCFGR_I2SSTD(0)   /* Philips */
                  | SPI_I2SCFGR_DATLEN(0);  /* 16-bit data, CHLEN=0 */
    SPI3->I2SPR   = SPI_I2SPR_MCKOE | SPI_I2SPR_I2SDIV(13);   /* ODD=0 */
    SPI3->CR2     = SPI_CR2_TXDMAEN;

    /* Enable I2S3 now — this starts MCLK on PC7 which the CS43L22 needs
     * to be present before its RESET is released. */
    SPI3->I2SCFGR |= SPI_I2SCFGR_I2SE;

    /* ── DMA1 Stream5 CH0 (SPI3_TX): memory→peripheral, circ ── */
    /* Pre-fill buffer with silence */
    for (int i = 0; i < DAC_DMA_TOTAL; i++) dac_buf[i] = 0;

    DMA1->S[5].CR &= ~DMA_SCR_EN;
    while (DMA1->S[5].CR & DMA_SCR_EN);

    DMA1->HIFCR = DMA_HISR_TCIF5 | DMA_HISR_HTIF5
                | DMA_HISR_TEIF5 | DMA_HISR_DMEIF5 | DMA_HISR_FEIF5;

    DMA1->S[5].PAR  = (uint32_t)&SPI3->DR;
    DMA1->S[5].M0AR = (uint32_t)&dac_buf[0];
    DMA1->S[5].NDTR = DAC_DMA_TOTAL;   /* 640 halfwords; HTIF at 320 */
    DMA1->S[5].FCR  = 0;               /* direct mode */

    DMA1->S[5].CR = DMA_SCR_CHSEL(0)   /* channel 0 = SPI3_TX */
                  | DMA_SCR_PL(2)       /* high priority */
                  | DMA_SCR_MSIZE(1)    /* memory: 16-bit halfword */
                  | DMA_SCR_PSIZE(1)    /* periph: 16-bit halfword */
                  | DMA_SCR_MINC        /* memory increment */
                  | DMA_SCR_CIRC        /* circular mode */
                  | DMA_SCR_DIR(1)      /* memory-to-peripheral */
                  | DMA_SCR_HTIE        /* half-transfer interrupt */
                  | DMA_SCR_TCIE        /* transfer-complete interrupt */
                  | DMA_SCR_EN;

    NVIC_SetPriority(DMA1_Stream5_IRQn, 2);
    NVIC_EnableIRQ(DMA1_Stream5_IRQn);

    /* ── CS43L22 init via I2C ──
     *
     * Sequence:
     *  1. MCLK already running (I2SE enabled above).
     *  2. Release RESET (PD4 high).
     *  3. Wait ≥500 µs.
     *  4. Write registers with PDN=1 (power down) first.
     *  5. Anti-click initialisation sequence (per CS43L22 datasheet AN279).
     *  6. Power up: clear PDN.
     */
    i2c1_init();

    hal_delay_ms(5);                    /* let MCLK stabilise */
    GPIOD->BSRR = (1U << 4);           /* PD4 = 1, release RESET */
    hal_delay_ms(10);                   /* CS43L22 startup (≥500 µs required) */

    /* Keep powered down while configuring */
    cs43_write(0x02, 0x01);   /* Power Control 1: PDN=1 */

    /* Anti-click initialisation — required by CS43L22 datasheet */
    cs43_write(0x00, 0x99);
    cs43_write(0x47, 0x80);
    cs43_write(0x32, 0xBB | 0x80);   /* set   bit7 of reg 0x32 */
    cs43_write(0x32, 0xBB & ~0x80);  /* clear bit7 of reg 0x32 */
    cs43_write(0x00, 0x00);

    cs43_write(0x04, 0xAF);   /* Power Control 2: HPA/HPB always on, SPK off */
    cs43_write(0x05, 0x20);   /* Clocking Control: auto-detect enabled */
    cs43_write(0x06, 0x04);   /* Interface Control 1: I2S slave, 16-bit Philips */
    cs43_write(0x0A, 0x00);   /* Analog path: normal */
    cs43_write(0x14, 0x00);   /* Miscellaneous Controls: deemphasis off */
    cs43_write(0x15, 0x00);   /* Playback Control 1: unmute A and B */
    cs43_write(0x1A, 0x00);   /* Headphone Volume A: 0 dB */
    cs43_write(0x1B, 0x00);   /* Headphone Volume B: 0 dB */
    cs43_write(0x20, 0x00);   /* Master Volume A: 0 dB (max) */
    cs43_write(0x21, 0x00);   /* Master Volume B: 0 dB (max) */
    cs43_write(0x27, 0x00);   /* PCM Volume A: 0 dB */
    cs43_write(0x28, 0x00);   /* PCM Volume B: 0 dB */

    /* Power up */
    cs43_write(0x02, 0x9E);   /* Power Control 1: PDN=0, normal operation */
}
