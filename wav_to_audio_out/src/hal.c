/* Copied unmodified from ../../../echo_voice/src/hal.c */

#include "hal.h"
#include "stm32f407.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>

/* ── SysTick ─────────────────────────────────────────────────────────────── */

static volatile uint32_t g_ticks;

void SysTick_Handler(void) {
    g_ticks++;
}

uint32_t hal_ticks_ms(void) {
    return g_ticks;
}

void hal_delay_ms(uint32_t ms) {
    uint32_t start = g_ticks;
    while ((g_ticks - start) < ms);
}

/* ── UART ────────────────────────────────────────────────────────────────── */

void uart_puts(const char *s) {
    while (*s) {
        while (!(USART2->SR & USART_SR_TXE));
        USART2->DR = (uint32_t)(*s++);
    }
    while (!(USART2->SR & USART_SR_TC));
}

/* Added (not in echo_voice/src/hal.c): raw byte send, used for ACK bytes.
 * Copied from ../../../wakeword_et_dev/src/hal.c's uart_write_bytes(). */
void uart_write_bytes(const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    for (size_t i = 0; i < n; i++) {
        while (!(USART2->SR & USART_SR_TXE));
        USART2->DR = p[i];
    }
    while (!(USART2->SR & USART_SR_TC));
}

void uart_printf(const char *fmt, ...) {
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    uart_puts(buf);
}

/* ── LEDs ────────────────────────────────────────────────────────────────── */

void led_set(uint8_t mask) {
    uint32_t set   = (uint32_t)(mask & 0xF) << 12;
    uint32_t clear = (uint32_t)(~mask & 0xF) << (12 + 16);
    GPIOD->BSRR = set | clear;
}

/* ── hal_init ────────────────────────────────────────────────────────────── */

void hal_init(void) {
    /* Set VTOR so interrupts are always served from flash at 0x08000000. */
    *((volatile uint32_t *)0xE000ED08) = 0x08000000U;

    /* 1. Enable HSE */
    RCC->CR |= RCC_CR_HSEON;
    while (!(RCC->CR & RCC_CR_HSERDY));

    /* 2. Flash: 5 wait states at 168 MHz / 3.3V */
    FLASH->ACR = FLASH_ACR_LATENCY(5) | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;

    /* 3. Main PLL: HSE → ÷8 → ×336 → ÷2 = 168 MHz, PLLQ=7 for USB 48 MHz */
    RCC->PLLCFGR = (8U) | (336U << 6) | (0U << 16)
                 | RCC_PLLCFGR_PLLSRC_HSE | (7U << 24);
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY));

    /* 4. AHB=÷1, APB1=÷4 (42 MHz), APB2=÷2 (84 MHz), switch to PLL */
    RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2 | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS_MASK) != RCC_CFGR_SWS_PLL);

    /* 5. Enable GPIO clocks (A–D) */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN
                 |  RCC_AHB1ENR_GPIOCEN  | RCC_AHB1ENR_GPIODEN;

    /* 6. LEDs: PD12–PD15 output push-pull */
    uint32_t moder = GPIOD->MODER;
    moder &= ~(0xFFU << 24);
    moder |= (GPIO_MODER_OUTPUT << 24) | (GPIO_MODER_OUTPUT << 26)
           | (GPIO_MODER_OUTPUT << 28) | (GPIO_MODER_OUTPUT << 30);
    GPIOD->MODER = moder;
    GPIOD->BSRR  = (0xFU << (12 + 16));  /* all LEDs off */

    /* 7. USART2: PA2=TX (AF7), PA3=RX (AF7), 115200 @ 42 MHz APB1 */
    GPIOA->MODER &= ~((0x3U << 4) | (0x3U << 6));
    GPIOA->MODER |=  (GPIO_MODER_AF << 4) | (GPIO_MODER_AF << 6);
    GPIOA->AFR[0] &= ~((0xFU << 8) | (0xFU << 12));
    GPIOA->AFR[0] |=  (7U << 8) | (7U << 12);

    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
    /* BRR = 42000000 / (16 × 115200) → mantissa=22=0x16, frac=13=0xD */
    USART2->BRR = 0x16DU;
    USART2->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;

    /* 8. SysTick: 1 ms at 168 MHz */
    SYSTICK->LOAD = 168000U - 1U;
    SYSTICK->VAL  = 0U;
    SYSTICK->CTRL = SYSTICK_CTRL_CLKSOURCE | SYSTICK_CTRL_TICKINT | SYSTICK_CTRL_ENABLE;
}
