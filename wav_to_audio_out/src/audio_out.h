#ifndef AUDIO_OUT_H
#define AUDIO_OUT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Initialize the CS43L22 audio DAC and I2S3 DMA playback.
 *
 * Adapted from ../../../echo_voice/src/audio_out.h / audio_out.c. Key
 * difference: echo_voice's version relies on pdm_mic_init() having already
 * started PLLI2S (it shares the mic/speaker clock); this project has no
 * mic path, so audio_out_init() starts PLLI2S itself. Samples are pulled
 * from uart_rx.c's ring buffer instead of a mic delay ring.
 *
 * Hardware connections on STM32F4-Discovery:
 *   I2S3:  PA4=WS (AF6), PC7=MCK (AF6), PC10=CK (AF6), PC12=SD (AF6)
 *   I2C1:  PB6=SCL (AF4), PB9=SDA (AF4)  — open-drain, board pull-ups
 *   RESET: PD4 = CS43L22 /RESET (active low)
 *
 * Sample rate: 16 kHz. Format: Philips I2S, 16-bit stereo. Both channels
 * carry the same mono sample.
 *
 * Call audio_out_set_total_samples() before this, once the 4-byte sample
 * count header has been read from the host (see main.c).
 */
void audio_out_init(void);

/* Sets how many mono samples the host will stream in total (from the
 * 4-byte little-endian header sent right after "START\r\n"). Once that
 * many samples have been played, the DMA ISR stops pulling from the UART
 * RX ring and outputs silence; audio_out_is_done() then returns 1. */
void audio_out_set_total_samples(uint32_t total_samples);

/* Returns 1 once total_samples samples have been played (see above). */
int audio_out_is_done(void);

#ifdef __cplusplus
}
#endif

#endif /* AUDIO_OUT_H */
