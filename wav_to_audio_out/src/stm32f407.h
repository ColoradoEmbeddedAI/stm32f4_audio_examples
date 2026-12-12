/* stm32f407.h — Peripheral register definitions for STM32F407VG
 *
 * Covers: GPIO, RCC, FLASH, SPI2/I2S2, SPI3/I2S3, I2C1, DMA1,
 *         USART2, EXTI, SYSCFG, NVIC, SysTick.
 *
 * All addresses from STM32F407 reference manual RM0090.
 *
 * Copied from an earlier internal project's stm32f407.h with one addition:
 * USART_CR1_RXNEIE, needed by src/uart_rx.c to drive the interrupt-based
 * UART RX ring buffer (that project never enabled the USART2 RX interrupt).
 */

#ifndef STM32F407_H
#define STM32F407_H

#include <stdint.h>

/* ── Base addresses ──────────────────────────────────────────────────────── */
#define PERIPH_BASE     0x40000000UL
#define APB1_BASE       (PERIPH_BASE + 0x00000000UL)
#define APB2_BASE       (PERIPH_BASE + 0x00010000UL)
#define AHB1_BASE       (PERIPH_BASE + 0x00020000UL)

#define GPIOA_BASE      (AHB1_BASE + 0x0000UL)
#define GPIOB_BASE      (AHB1_BASE + 0x0400UL)
#define GPIOC_BASE      (AHB1_BASE + 0x0800UL)
#define GPIOD_BASE      (AHB1_BASE + 0x0C00UL)
#define DMA1_BASE       (AHB1_BASE + 0x6000UL)
#define RCC_BASE        (AHB1_BASE + 0x3800UL)

#define SPI2_BASE       (APB1_BASE + 0x3800UL)   /* also I2S2 */
#define SPI3_BASE       (APB1_BASE + 0x3C00UL)   /* also I2S3 */
#define USART2_BASE     (APB1_BASE + 0x4400UL)
#define I2C1_BASE       (APB1_BASE + 0x5400UL)
#define SYSCFG_BASE     (APB2_BASE + 0x3800UL)
#define EXTI_BASE       (APB2_BASE + 0x3C00UL)
#define FLASH_BASE      0x40023C00UL

#define NVIC_BASE       0xE000E100UL
#define SYSTICK_BASE    0xE000E010UL

/* ── GPIO ────────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t MODER;
    volatile uint32_t OTYPER;
    volatile uint32_t OSPEEDR;
    volatile uint32_t PUPDR;
    volatile uint32_t IDR;
    volatile uint32_t ODR;
    volatile uint32_t BSRR;
    volatile uint32_t LCKR;
    volatile uint32_t AFR[2];
} GPIO_t;

#define GPIOA   ((GPIO_t *)GPIOA_BASE)
#define GPIOB   ((GPIO_t *)GPIOB_BASE)
#define GPIOC   ((GPIO_t *)GPIOC_BASE)
#define GPIOD   ((GPIO_t *)GPIOD_BASE)

#define GPIO_MODER_INPUT    0x0U
#define GPIO_MODER_OUTPUT   0x1U
#define GPIO_MODER_AF       0x2U
#define GPIO_MODER_ANALOG   0x3U

#define GPIO_OTYPER_PP      0x0U
#define GPIO_OTYPER_OD      0x1U

#define GPIO_OSPEEDR_LOW    0x0U
#define GPIO_OSPEEDR_MED    0x1U
#define GPIO_OSPEEDR_HIGH   0x2U
#define GPIO_OSPEEDR_VHIGH  0x3U

#define GPIO_PUPDR_NONE     0x0U
#define GPIO_PUPDR_PU       0x1U
#define GPIO_PUPDR_PD       0x2U

/* ── RCC ─────────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t CR;           /* 0x00 */
    volatile uint32_t PLLCFGR;     /* 0x04 */
    volatile uint32_t CFGR;        /* 0x08 */
    volatile uint32_t CIR;         /* 0x0C */
    volatile uint32_t AHB1RSTR;    /* 0x10 */
    volatile uint32_t AHB2RSTR;    /* 0x14 */
    volatile uint32_t AHB3RSTR;    /* 0x18 */
    uint32_t          RESERVED0;   /* 0x1C */
    volatile uint32_t APB1RSTR;    /* 0x20 */
    volatile uint32_t APB2RSTR;    /* 0x24 */
    uint32_t          RESERVED1[2];/* 0x28-0x2C */
    volatile uint32_t AHB1ENR;     /* 0x30 */
    volatile uint32_t AHB2ENR;     /* 0x34 */
    volatile uint32_t AHB3ENR;     /* 0x38 */
    uint32_t          RESERVED2;   /* 0x3C */
    volatile uint32_t APB1ENR;     /* 0x40 */
    volatile uint32_t APB2ENR;     /* 0x44 */
    uint32_t          RESERVED3[2];/* 0x48-0x4C */
    volatile uint32_t AHB1LPENR;   /* 0x50 */
    volatile uint32_t AHB2LPENR;   /* 0x54 */
    volatile uint32_t AHB3LPENR;   /* 0x58 */
    uint32_t          RESERVED4;   /* 0x5C */
    volatile uint32_t APB1LPENR;   /* 0x60 */
    volatile uint32_t APB2LPENR;   /* 0x64 */
    uint32_t          RESERVED5[2];/* 0x68-0x6C */
    volatile uint32_t BDCR;        /* 0x70 */
    volatile uint32_t CSR;         /* 0x74 */
    uint32_t          RESERVED6[2];/* 0x78-0x7C */
    volatile uint32_t SSCGR;       /* 0x80 */
    volatile uint32_t PLLI2SCFGR;  /* 0x84 */
} RCC_t;

#define RCC     ((RCC_t *)RCC_BASE)

#define RCC_CR_HSION        (1U << 0)
#define RCC_CR_HSIRDY       (1U << 1)
#define RCC_CR_HSEON        (1U << 16)
#define RCC_CR_HSERDY       (1U << 17)
#define RCC_CR_PLLON        (1U << 24)
#define RCC_CR_PLLRDY       (1U << 25)
#define RCC_CR_PLLI2SON     (1U << 26)
#define RCC_CR_PLLI2SRDY    (1U << 27)

#define RCC_PLLCFGR_PLLSRC_HSE  (1U << 22)

#define RCC_CFGR_SW_PLL     (0x2U << 0)
#define RCC_CFGR_SWS_PLL    (0x2U << 2)
#define RCC_CFGR_SWS_MASK   (0x3U << 2)
#define RCC_CFGR_PPRE1_DIV4 (0x5U << 10)
#define RCC_CFGR_PPRE2_DIV2 (0x4U << 13)

#define RCC_AHB1ENR_GPIOAEN (1U << 0)
#define RCC_AHB1ENR_GPIOBEN (1U << 1)
#define RCC_AHB1ENR_GPIOCEN (1U << 2)
#define RCC_AHB1ENR_GPIODEN (1U << 3)
#define RCC_AHB1ENR_DMA1EN  (1U << 21)

#define RCC_APB1ENR_SPI2EN    (1U << 14)
#define RCC_APB1ENR_SPI3EN    (1U << 15)
#define RCC_APB1ENR_USART2EN  (1U << 17)
#define RCC_APB1ENR_I2C1EN    (1U << 21)

#define RCC_APB2ENR_SYSCFGEN  (1U << 14)

/* PLLI2SCFGR: N in bits [14:6], R in bits [30:28] */
#define RCC_PLLI2SCFGR_PLLI2SN(n)  (((uint32_t)(n)) << 6)
#define RCC_PLLI2SCFGR_PLLI2SR(r)  (((uint32_t)(r)) << 28)

/* ── Flash ───────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t ACR;
    volatile uint32_t KEYR;
    volatile uint32_t OPTKEYR;
    volatile uint32_t SR;
    volatile uint32_t CR;
    volatile uint32_t OPTCR;
} FLASH_t;

#define FLASH   ((FLASH_t *)FLASH_BASE)
#define FLASH_ACR_LATENCY(n)    ((n) & 0x7U)
#define FLASH_ACR_PRFTEN        (1U << 8)
#define FLASH_ACR_ICEN          (1U << 9)
#define FLASH_ACR_DCEN          (1U << 10)

/* ── SPI2 / I2S2  and  SPI3 / I2S3 ──────────────────────────────────────── */
typedef struct {
    volatile uint32_t CR1;      /* 0x00 */
    volatile uint32_t CR2;      /* 0x04 */
    volatile uint32_t SR;       /* 0x08 */
    volatile uint32_t DR;       /* 0x0C */
    volatile uint32_t CRCPR;    /* 0x10 */
    volatile uint32_t RXCRCR;   /* 0x14 */
    volatile uint32_t TXCRCR;   /* 0x18 */
    volatile uint32_t I2SCFGR;  /* 0x1C */
    volatile uint32_t I2SPR;    /* 0x20 */
} SPI_t;

#define SPI2    ((SPI_t *)SPI2_BASE)
#define SPI3    ((SPI_t *)SPI3_BASE)

/* I2SCFGR bits */
#define SPI_I2SCFGR_I2SMOD      (1U << 11)
#define SPI_I2SCFGR_I2SE        (1U << 10)
#define SPI_I2SCFGR_I2SCFG(x)  (((uint32_t)(x)) << 8)  /* 2=master TX, 3=master RX */
#define SPI_I2SCFGR_PCMSYNC     (1U << 7)
#define SPI_I2SCFGR_I2SSTD(x)  (((uint32_t)(x)) << 4)  /* 0=Philips */
#define SPI_I2SCFGR_CKPOL       (1U << 3)
#define SPI_I2SCFGR_DATLEN(x)  (((uint32_t)(x)) << 1)  /* 0=16-bit */
#define SPI_I2SCFGR_CHLEN       (1U << 0)               /* 0=16-bit channel */

/* I2SPR bits */
#define SPI_I2SPR_MCKOE         (1U << 9)
#define SPI_I2SPR_ODD           (1U << 8)
#define SPI_I2SPR_I2SDIV(x)    ((uint32_t)((x) & 0xFF))

/* SR bits */
#define SPI_SR_RXNE             (1U << 0)
#define SPI_SR_TXE              (1U << 1)
#define SPI_SR_OVR              (1U << 6)
#define SPI_SR_BSY              (1U << 7)
#define SPI_SR_CHSIDE           (1U << 2)

/* CR2 bits */
#define SPI_CR2_RXDMAEN         (1U << 0)
#define SPI_CR2_TXDMAEN         (1U << 1)

/* ── I2C1 ────────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t CR1;      /* 0x00 */
    volatile uint32_t CR2;      /* 0x04 */
    volatile uint32_t OAR1;     /* 0x08 */
    volatile uint32_t OAR2;     /* 0x0C */
    volatile uint32_t DR;       /* 0x10 */
    volatile uint32_t SR1;      /* 0x14 */
    volatile uint32_t SR2;      /* 0x18 */
    volatile uint32_t CCR;      /* 0x1C */
    volatile uint32_t TRISE;    /* 0x20 */
    volatile uint32_t FLTR;     /* 0x24 */
} I2C_t;

#define I2C1    ((I2C_t *)I2C1_BASE)

/* CR1 bits */
#define I2C_CR1_PE      (1U << 0)
#define I2C_CR1_START   (1U << 8)
#define I2C_CR1_STOP    (1U << 9)
#define I2C_CR1_ACK    (1U << 10)
#define I2C_CR1_SWRST  (1U << 15)

/* SR1 bits */
#define I2C_SR1_SB      (1U << 0)
#define I2C_SR1_ADDR    (1U << 1)
#define I2C_SR1_BTF     (1U << 2)
#define I2C_SR1_RXNE    (1U << 6)
#define I2C_SR1_TXE     (1U << 7)
#define I2C_SR1_BERR    (1U << 8)
#define I2C_SR1_AF      (1U << 10)

/* SR2 bits */
#define I2C_SR2_BUSY    (1U << 1)
#define I2C_SR2_TRA     (1U << 2)

/* ── DMA1 ────────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t CR;    /* +0x00 */
    volatile uint32_t NDTR;  /* +0x04 */
    volatile uint32_t PAR;   /* +0x08 */
    volatile uint32_t M0AR;  /* +0x0C */
    volatile uint32_t M1AR;  /* +0x10 */
    volatile uint32_t FCR;   /* +0x14 */
} DMA_Stream_t;

typedef struct {
    volatile uint32_t LISR;   /* 0x00 — streams 0-3 */
    volatile uint32_t HISR;   /* 0x04 — streams 4-7 */
    volatile uint32_t LIFCR;  /* 0x08 */
    volatile uint32_t HIFCR;  /* 0x0C */
    DMA_Stream_t S[8];        /* 0x10, each stream is 0x18 bytes */
} DMA_t;

#define DMA1    ((DMA_t *)DMA1_BASE)

/* DMA stream CR bits */
#define DMA_SCR_EN          (1U << 0)
#define DMA_SCR_DMEIE       (1U << 1)
#define DMA_SCR_TEIE        (1U << 2)
#define DMA_SCR_HTIE        (1U << 3)
#define DMA_SCR_TCIE        (1U << 4)
#define DMA_SCR_PFCTRL      (1U << 5)
#define DMA_SCR_DIR(x)      (((uint32_t)(x)) << 6)   /* 0=periph→mem, 1=mem→periph */
#define DMA_SCR_CIRC        (1U << 8)
#define DMA_SCR_PINC        (1U << 9)
#define DMA_SCR_MINC        (1U << 10)
#define DMA_SCR_PSIZE(x)    (((uint32_t)(x)) << 11)  /* 0=byte, 1=halfword, 2=word */
#define DMA_SCR_MSIZE(x)    (((uint32_t)(x)) << 13)
#define DMA_SCR_PL(x)       (((uint32_t)(x)) << 16)
#define DMA_SCR_DBM         (1U << 18)
#define DMA_SCR_CT          (1U << 19)
#define DMA_SCR_CHSEL(x)    (((uint32_t)(x)) << 25)

/* LISR/LIFCR bits for Stream 3 */
#define DMA_LISR_FEIF3      (1U << 22)
#define DMA_LISR_DMEIF3     (1U << 24)
#define DMA_LISR_TEIF3      (1U << 25)
#define DMA_LISR_HTIF3      (1U << 26)
#define DMA_LISR_TCIF3      (1U << 27)

/* HISR/HIFCR bits for Stream 5 */
#define DMA_HISR_FEIF5      (1U << 6)
#define DMA_HISR_DMEIF5     (1U << 8)
#define DMA_HISR_TEIF5      (1U << 9)
#define DMA_HISR_HTIF5      (1U << 10)
#define DMA_HISR_TCIF5      (1U << 11)

/* ── USART ───────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t SR;
    volatile uint32_t DR;
    volatile uint32_t BRR;
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t CR3;
    volatile uint32_t GTPR;
} USART_t;

#define USART2  ((USART_t *)USART2_BASE)

#define USART_SR_TXE    (1U << 7)
#define USART_SR_TC     (1U << 6)
#define USART_SR_RXNE   (1U << 5)
#define USART_CR1_UE      (1U << 13)
#define USART_CR1_RXNEIE  (1U << 5)
#define USART_CR1_TE      (1U << 3)
#define USART_CR1_RE      (1U << 2)

/* ── EXTI ────────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t IMR;
    volatile uint32_t EMR;
    volatile uint32_t RTSR;
    volatile uint32_t FTSR;
    volatile uint32_t SWIER;
    volatile uint32_t PR;
} EXTI_t;

#define EXTI    ((EXTI_t *)EXTI_BASE)

/* ── SYSCFG ──────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t MEMRMP;
    volatile uint32_t PMC;
    volatile uint32_t EXTICR[4];
    uint32_t          RESERVED[2];
    volatile uint32_t CMPCR;
} SYSCFG_t;

#define SYSCFG  ((SYSCFG_t *)SYSCFG_BASE)

/* ── NVIC ────────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t ISER[8];
    uint32_t          RESERVED0[24];
    volatile uint32_t ICER[8];
    uint32_t          RESERVED1[24];
    volatile uint32_t ISPR[8];
    uint32_t          RESERVED2[24];
    volatile uint32_t ICPR[8];
    uint32_t          RESERVED3[24];
    volatile uint32_t IABR[8];
    uint32_t          RESERVED4[56];
    volatile uint8_t  IP[240];
    uint32_t          RESERVED5[644];
    volatile uint32_t STIR;
} NVIC_t;

#define NVIC    ((NVIC_t *)NVIC_BASE)

/* IRQ numbers (position in external interrupt table) */
#define EXTI0_IRQn            6
#define DMA1_Stream3_IRQn    14
#define DMA1_Stream5_IRQn    16
#define USART2_IRQn          38

static inline void NVIC_EnableIRQ(int irqn) {
    NVIC->ISER[(uint32_t)irqn >> 5] = (1U << ((uint32_t)irqn & 0x1FU));
}

static inline void NVIC_DisableIRQ(int irqn) {
    NVIC->ICER[(uint32_t)irqn >> 5] = (1U << ((uint32_t)irqn & 0x1FU));
}

static inline void NVIC_SetPriority(int irqn, uint8_t priority) {
    NVIC->IP[(uint32_t)irqn] = (uint8_t)(priority << 4);
}

/* ── SysTick ─────────────────────────────────────────────────────────────── */
typedef struct {
    volatile uint32_t CTRL;
    volatile uint32_t LOAD;
    volatile uint32_t VAL;
    volatile uint32_t CALIB;
} SysTick_t;

#define SYSTICK ((SysTick_t *)SYSTICK_BASE)

#define SYSTICK_CTRL_ENABLE     (1U << 0)
#define SYSTICK_CTRL_TICKINT    (1U << 1)
#define SYSTICK_CTRL_CLKSOURCE  (1U << 2)

#endif /* STM32F407_H */
