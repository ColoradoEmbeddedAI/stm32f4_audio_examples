/* wav_to_audio_out firmware: receives raw 16 kHz int16 PCM over UART at
 * 921600 baud (streamed by tools/wav_to_uart.py from a WAV file) and plays
 * it out through the onboard CS43L22 codec (headphone/speaker output).
 *
 * No known-working reference exists for this direction anywhere in this
 * repo, so the wire protocol here is new design (see uart_rx.h/uart_rx.c
 * for the flow-control rationale), built on top of
 * ../../echo_voice/src/audio_out.c's proven CS43L22/I2S3 register sequence.
 *
 * Protocol:
 *   1. Board resets, inits hardware (UART temporarily at 115200).
 *   2. Switches UART to 921600 baud.
 *   3. Sends "START\r\n" -- host Python waits for this line.
 *   4. Board sends UART_RX_RING_BYTES/UART_RX_WINDOW_BYTES initial ACK
 *      credits (0x06 bytes) so the host can prime the pipe without a
 *      round trip.
 *   5. Board reads a 4-byte little-endian uint32 total-sample-count header.
 *   6. Board starts the CS43L22/I2S3 playback DMA, which pulls samples
 *      from the UART RX ring as they arrive; the DMA ISR sends one more
 *      ACK credit each time it frees a window's worth of ring space.
 *   7. Once total_samples have been played, the board outputs silence and
 *      blinks all four LEDs together as a "done" heartbeat.
 */

#include "hal.h"
#include "uart_rx.h"
#include "audio_out.h"
#include "stm32f407.h"
#include <stdint.h>

/* 921600 baud @ APB1=42 MHz -- see ../../audio_in_to_wav/src/main.c for the
 * BRR derivation (same board, same formula). */
#define BRR_921600  0x2EU

#define INITIAL_CREDITS  (UART_RX_RING_BYTES / UART_RX_WINDOW_BYTES)

int main(void) {
    hal_init();

    /* Reconfigure USART2 to 921600 baud for binary streaming.
     * Disable USART before changing BRR (RM0090 Section 30.3.4). */
    USART2->CR1 &= ~USART_CR1_UE;
    USART2->BRR  = BRR_921600;
    USART2->CR1 |=  USART_CR1_UE;

    uart_rx_init();
    uart_rx_prime_credits(INITIAL_CREDITS);

    uart_puts("START\r\n");

    /* Send the primed initial credits right away, before blocking on the
     * header -- the host needs them to know it may start sending. */
    uart_rx_service();

    uint8_t hdr[4];
    uart_rx_read_blocking(hdr, 4);
    uint32_t total_samples = (uint32_t)hdr[0]
                            | ((uint32_t)hdr[1] << 8)
                            | ((uint32_t)hdr[2] << 16)
                            | ((uint32_t)hdr[3] << 24);

    audio_out_set_total_samples(total_samples);
    audio_out_init();

    uint8_t  led_state = 0;
    uint32_t last_blink_ms = hal_ticks_ms();

    while (1) {
        uart_rx_service();

        uint32_t now = hal_ticks_ms();
        uint32_t blink_period = audio_out_is_done() ? 250 : 1000;
        if ((now - last_blink_ms) >= blink_period) {
            last_blink_ms = now;
            led_state ^= 1;
            /* Streaming: green heartbeat. Done: all four LEDs blink. */
            led_set(audio_out_is_done() ? (led_state ? 0xF : 0x0)
                                         : (led_state ? 0x1 : 0x0));
        }
    }
}
