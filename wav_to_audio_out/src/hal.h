/* Copied from ../../../echo_voice/src/hal.h with one addition:
 * uart_write_bytes(), needed to send raw (non-string) ACK bytes -- copied
 * from ../../../wakeword_et_dev/src/hal.h for consistency. */

#ifndef HAL_H
#define HAL_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize clocks (PLL → 168 MHz), GPIO, USART2, SysTick. */
void hal_init(void);

/* Millisecond tick count since hal_init(). */
uint32_t hal_ticks_ms(void);

/* Blocking millisecond delay. */
void hal_delay_ms(uint32_t ms);

/* Transmit null-terminated string over USART2 (polled). */
void uart_puts(const char *s);

/* Transmit raw bytes over USART2 (polled). */
void uart_write_bytes(const void *buf, size_t n);

/* printf-style formatted output over USART2 (128-byte stack buffer). */
void uart_printf(const char *fmt, ...);

/* LED control: bits 0–3 map to PD12(green), PD13(orange), PD14(red), PD15(blue). */
void led_set(uint8_t mask);

#ifdef __cplusplus
}
#endif

#endif /* HAL_H */
