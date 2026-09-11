#include "uart_rx.h"
#include "hal.h"
#include "stm32f407.h"

/* Ring buffer lives in CCM RAM -- CPU-only traffic (USART2 ISR writes it,
 * audio_out.c's DMA ISR reads it), neither side is DMA-driven. */
__attribute__((section(".ccmram")))
static uint8_t rx_ring[UART_RX_RING_BYTES];

/* Single-producer (USART2_IRQHandler), single-consumer (audio_out.c's
 * DMA1_Stream5_IRQHandler, or uart_rx_read_blocking() from main() before
 * streaming starts) lock-free ring indices. Each index is written by
 * exactly one side, so no locking is needed on Cortex-M4 (32-bit aligned
 * reads/writes are atomic). */
static volatile uint32_t rx_write_idx;
static volatile uint32_t rx_read_idx;

/* Credit-flow-control accounting -- see uart_rx.h for the rationale.
 * credits_generated is written only by the consumer (pop_samples, called
 * from the DMA ISR); the main loop only reads it and tracks its own
 * credits_sent, so there is no shared read-modify-write. */
static volatile uint32_t credits_generated;
static uint32_t bytes_since_credit;

void uart_rx_init(void) {
    rx_write_idx = 0;
    rx_read_idx = 0;
    credits_generated = 0;
    bytes_since_credit = 0;

    USART2->CR1 |= USART_CR1_RXNEIE;
    NVIC_SetPriority(USART2_IRQn, 1);   /* higher priority than DMA1_Stream5 (2) */
    NVIC_EnableIRQ(USART2_IRQn);
}

void uart_rx_prime_credits(uint32_t count) {
    credits_generated += count;
}

static uint32_t rx_available(void) {
    return rx_write_idx - rx_read_idx;   /* unsigned wraparound-safe */
}

void uart_rx_read_blocking(uint8_t *dst, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        while (rx_available() == 0);
        dst[i] = rx_ring[rx_read_idx % UART_RX_RING_BYTES];
        rx_read_idx++;
    }
}

uint32_t uart_rx_pop_samples(int16_t *dst, uint32_t n_samples) {
    uint32_t popped = 0;

    while (popped < n_samples && rx_available() >= 2) {
        uint8_t lo = rx_ring[rx_read_idx % UART_RX_RING_BYTES];
        rx_read_idx++;
        uint8_t hi = rx_ring[rx_read_idx % UART_RX_RING_BYTES];
        rx_read_idx++;

        dst[popped++] = (int16_t)((uint16_t)lo | ((uint16_t)hi << 8));

        bytes_since_credit += 2;
        while (bytes_since_credit >= UART_RX_WINDOW_BYTES) {
            bytes_since_credit -= UART_RX_WINDOW_BYTES;
            credits_generated++;
        }
    }

    return popped;
}

void uart_rx_service(void) {
    static uint32_t credits_sent;
    uint32_t target = credits_generated;
    while (credits_sent != target) {
        uint8_t ack = UART_RX_ACK_BYTE;
        uart_write_bytes(&ack, 1);
        credits_sent++;
    }
}

void USART2_IRQHandler(void) {
    if (USART2->SR & USART_SR_RXNE) {
        uint8_t byte = (uint8_t)USART2->DR;
        rx_ring[rx_write_idx % UART_RX_RING_BYTES] = byte;
        rx_write_idx++;
    }
}
