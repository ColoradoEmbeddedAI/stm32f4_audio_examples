#ifndef UART_RX_H
#define UART_RX_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Interrupt-driven USART2 RX ring buffer with credit-based flow control,
 * feeding the I2S3/CS43L22 playback path in audio_out.c.
 *
 * New for this project -- there is no known-working reference for the
 * WAV-over-UART-to-speaker direction anywhere in this repo. Design notes:
 *
 *   - USART2 RX (RXNE interrupt), not DMA: DMA1 Stream5 is already
 *     committed to SPI3_TX (I2S3 audio out, see audio_out.c), and a plain
 *     byte-at-a-time ISR comfortably keeps up with 921600 baud
 *     (~1 interrupt every ~10.8us) on a 168 MHz core, without needing to
 *     verify a non-conflicting DMA1 stream/channel for USART2_RX.
 *
 *   - Ring buffer lives in CCM RAM (CPU-only traffic -- the ISR writes it,
 *     audio_out.c's DMA ISR reads it -- neither is DMA-driven, so CCM is
 *     fine unlike audio_out.c's small DMA-visible dac_buf, which must stay
 *     in main SRAM).
 *
 *   - Credit-based flow control: the host can push UART bytes ~3x faster
 *     than 16 kHz/16-bit real-time playback consumes them. Every time the
 *     consumer (audio_out.c's DMA ISR) frees UART_RX_WINDOW_BYTES of ring
 *     space, it bumps a monotonic `credits_generated` counter (ISR-owned,
 *     single writer). The main loop compares that against its own
 *     `credits_sent` count and sends one ACK byte (uart_rx_ack_byte()) per
 *     unit of difference -- a lock-free pattern that avoids the read-modify-
 *     write race a shared decrement/increment counter would have between
 *     two different interrupt contexts.
 */

#define UART_RX_RING_BYTES    32768u   /* 32 KB = ~1.02 s of 16 kHz/16-bit audio */
#define UART_RX_WINDOW_BYTES   4096u   /* flow-control credit granularity */
#define UART_RX_ACK_BYTE       0x06u   /* ASCII ACK */

/* Configures USART2 RXNE interrupt + NVIC. Call after hal_init() has set
 * USART2 to its final (921600) baud rate. */
void uart_rx_init(void);

/* Grants `count` initial flow-control credits (see uart_rx.h's rationale
 * above) so the host doesn't wait a round-trip before the first chunk.
 * Call once, right after uart_rx_init(), before any samples are popped. */
void uart_rx_prime_credits(uint32_t count);

/* Blocks until n bytes are available and copies them out (consumer side --
 * only ever called from the main loop, before the credit-flow-controlled
 * streaming phase begins, to read the 4-byte little-endian sample-count
 * header). Not for use from ISR context. */
void uart_rx_read_blocking(uint8_t *dst, uint32_t n);

/* Consumer-side (called only from audio_out.c's DMA ISR): pops up to
 * n_samples int16 samples (2 bytes each) from the ring into dst. Returns
 * the number of samples actually popped -- fewer than n_samples means the
 * ring ran dry (caller should pad the remainder with silence). Internally
 * advances the credit-flow-control accounting. */
uint32_t uart_rx_pop_samples(int16_t *dst, uint32_t n_samples);

/* Main-loop housekeeping: sends any ACK bytes owed since the last call.
 * Must be called periodically from the main loop (not from ISR context --
 * it blocks briefly on UART TXE). */
void uart_rx_service(void);

#ifdef __cplusplus
}
#endif

#endif /* UART_RX_H */
