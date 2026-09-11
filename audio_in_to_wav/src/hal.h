#ifndef HAL_H
#define HAL_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initializes clocks (PLL → 168 MHz), GPIOs, USART2, and SysTick.
 * Must be the first call in main(). */
void hal_init(void);

/* Returns millisecond tick count since hal_init(). */
uint32_t hal_ticks_ms(void);

/* Blocking delay. */
void hal_delay_ms(uint32_t ms);

/* LED control: bits 0-3 map to PD12 (green), PD13 (orange),
 * PD14 (red), PD15 (blue). Set bit = LED on. */
void led_set(uint8_t mask);

/* Transmit null-terminated string over USART2 (polled). */
void uart_puts(const char *s);

/* Transmit raw bytes over USART2 (polled). */
void uart_write_bytes(const void *buf, size_t n);

/* printf-style formatted output over USART2.
 * Uses the snprintf from syscalls.c into a 128-byte stack buffer. */
void uart_printf(const char *fmt, ...);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HAL_H */
