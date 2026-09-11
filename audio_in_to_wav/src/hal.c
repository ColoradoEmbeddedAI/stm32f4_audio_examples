#include "hal.h"
#include "stm32f407.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>

/* snprintf is provided by syscalls.c */
extern int snprintf(char *buf, size_t size, const char *fmt, ...);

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
    /* snprintf is our bare-metal safe version from syscalls.c */
    extern int vsnprintf(char *, size_t, const char *, va_list);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    uart_puts(buf);
}

/* ── LEDs ────────────────────────────────────────────────────────────────── */

void led_set(uint8_t mask) {
    /* PD12=bit0(green), PD13=bit1(orange), PD14=bit2(red), PD15=bit3(blue) */
    uint32_t set   = (uint32_t)(mask & 0xF) << 12;
    uint32_t clear = (uint32_t)(~mask & 0xF) << (12 + 16);
    GPIOD->BSRR = set | clear;
}

/* ── hal_init ────────────────────────────────────────────────────────────── */

void hal_init(void) {
    /* 1. Enable HSE and wait */
    RCC->CR |= RCC_CR_HSEON;
    while (!(RCC->CR & RCC_CR_HSERDY));

    /* 2. Configure Flash: 5 wait states required at 168 MHz / 3.3V (RM0090 Table 10) */
    FLASH->ACR = FLASH_ACR_LATENCY(5) | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;

    /* 3. Configure main PLL: HSE → ÷8 (PLLM) → ×336 (PLLN) → ÷2 (PLLP) = 168 MHz
     *    PLLQ=7 → 48 MHz for USB  */
    RCC->PLLCFGR = (8U)            /* PLLM */
                 | (336U << 6)     /* PLLN */
                 | (0U << 16)      /* PLLP: 0=÷2 */
                 | RCC_PLLCFGR_PLLSRC_HSE
                 | (7U << 24);     /* PLLQ */

    /* 4. Enable PLL and wait */
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY));

    /* 5. Set AHB=÷1 (168 MHz), APB1=÷4 (42 MHz), APB2=÷2 (84 MHz), switch to PLL */
    RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2 | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS_MASK) != RCC_CFGR_SWS_PLL);

    /* 6. Enable GPIO clocks */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN
                 |  RCC_AHB1ENR_GPIOCEN  | RCC_AHB1ENR_GPIODEN;

    /* 7. Configure LEDs: PD12-PD15 as output, push-pull, low speed */
    uint32_t moder = GPIOD->MODER;
    moder &= ~(0xFFU << 24);                         /* clear bits 24-31 */
    moder |= (GPIO_MODER_OUTPUT << 24)               /* PD12 */
           | (GPIO_MODER_OUTPUT << 26)               /* PD13 */
           | (GPIO_MODER_OUTPUT << 28)               /* PD14 */
           | (GPIO_MODER_OUTPUT << 30);              /* PD15 */
    GPIOD->MODER = moder;
    GPIOD->BSRR = (0xFU << (12 + 16));              /* all LEDs off */

    /* 8. Configure USART2: PA2=TX (AF7), PA3=RX (AF7) */
    /* PA2 and PA3 → AF mode */
    GPIOA->MODER &= ~((0x3U << 4) | (0x3U << 6));
    GPIOA->MODER |=  (GPIO_MODER_AF << 4) | (GPIO_MODER_AF << 6);
    /* AFRL: PA2→AF7, PA3→AF7 */
    GPIOA->AFR[0] &= ~((0xFU << 8) | (0xFU << 12));
    GPIOA->AFR[0] |=  (7U << 8) | (7U << 12);      /* AF7 = USART2 */

    /* Enable USART2 clock (APB1 = 42 MHz) */
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;

    /* BRR for 115200 baud at 42 MHz APB1:
     * BRR = APB1 / (16 * baud) = 42000000 / 1843200 = 22.786
     * Mantissa=22=0x16, Fraction=round(0.786*16)=13=0xD → BRR=0x16D */
    USART2->BRR = 0x16DU;
    USART2->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;

    /* 9. SysTick: 1 ms at 168 MHz */
    SYSTICK->LOAD = 168000U - 1U;
    SYSTICK->VAL  = 0U;
    SYSTICK->CTRL = SYSTICK_CTRL_CLKSOURCE | SYSTICK_CTRL_TICKINT | SYSTICK_CTRL_ENABLE;
}
