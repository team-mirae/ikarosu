/*
 * STM32L072 register definitions for ikarosu, written by hand from ST's RM0376 (STM32L0x2 reference manual)
 * and Arm's ARMv6-M Architecture Reference Manual. Not generated from SVD files and not derived from ST's or
 * Arm's CMSIS headers.
 *
 * Only the peripherals the specs in docs/spec/ use are covered: RCC, PWR, FLASH (incl. data EEPROM
 * programming), GPIO, ADC, TIM2, LPTIM1, SPI1, USB, CRS, SYSCFG, EXTI, IWDG, and the Cortex-M0+ system
 * registers (SysTick, NVIC, SCB).
 *
 * Style: each peripheral is a struct of volatile 32-bit registers at its base address; bit fields are
 * <PERIPH>_<REG>_<FIELD> masks (and _Pos shifts for multi-bit fields). Names follow RM0376.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef STM32L072_REGS_H
#define STM32L072_REGS_H

#include <stdint.h>

/* Register access goes through these two macros. The host tests (firmware/tests) define
 * PLATFORM_HOST_MODEL and supply host_mem(), which maps a target address to a model of that register. */
#ifdef PLATFORM_HOST_MODEL
void *host_mem(uintptr_t addr);
#define PERIPH(type, addr) ((type *)host_mem((uintptr_t)(addr)))
#else
#define PERIPH(type, addr) ((type *)(uintptr_t)(addr))
#endif
#define REG32(addr) (*PERIPH(volatile uint32_t, addr))

/* ------------------------------------------------------------------------------------------------ */
/* Memory map (RM0376 section 2.2, STM32L072RB: 128 KiB flash in two banks, 20 KiB SRAM, 6 KiB EEPROM) */

#define FLASH_BANK1_BASE   0x08000000u  /* PFU's updater: never written */
#define FLASH_BANK2_BASE   0x08010000u  /* ours */
#define FLASH_BANK_SIZE    0x00010000u
#define FLASH_PAGE_SIZE    128u
#define DATA_EEPROM_BASE   0x08080000u
#define DATA_EEPROM_SIZE   0x00001800u
#define SRAM_BASE          0x20000000u
#define SRAM_SIZE          0x00005000u

#define APB1_BASE          0x40000000u
#define APB2_BASE          0x40010000u
#define AHB_BASE           0x40020000u
#define IOPORT_BASE        0x50000000u

#define TIM2_BASE          (APB1_BASE + 0x0000u)
#define IWDG_BASE          (APB1_BASE + 0x3000u)
#define USB_BASE           (APB1_BASE + 0x5C00u)
#define USB_PMA_BASE       (APB1_BASE + 0x6000u)  /* 1 KiB packet memory, 16-bit accesses */
#define USB_PMA_SIZE       1024u
#define CRS_BASE           (APB1_BASE + 0x6C00u)
#define PWR_BASE           (APB1_BASE + 0x7000u)
#define LPTIM1_BASE        (APB1_BASE + 0x7C00u)

#define SYSCFG_BASE        (APB2_BASE + 0x0000u)
#define EXTI_BASE          (APB2_BASE + 0x0400u)
#define ADC1_BASE          (APB2_BASE + 0x2400u)
#define ADC_COMMON_BASE    (APB2_BASE + 0x2708u)  /* ADC_CCR, at ADC offset 0x308 */
#define SPI1_BASE          (APB2_BASE + 0x3000u)

#define RCC_BASE           (AHB_BASE + 0x1000u)
#define FLASH_R_BASE       (AHB_BASE + 0x2000u)   /* NVM interface registers */

#define GPIOA_BASE         (IOPORT_BASE + 0x0000u)
#define GPIOB_BASE         (IOPORT_BASE + 0x0400u)
#define GPIOC_BASE         (IOPORT_BASE + 0x0800u)
#define GPIOD_BASE         (IOPORT_BASE + 0x0C00u)
#define GPIOE_BASE         (IOPORT_BASE + 0x1000u)
#define GPIOH_BASE         (IOPORT_BASE + 0x1C00u)

/* ------------------------------------------------------------------------------------------------ */
/* Interrupt numbers (RM0376 table "Vector table", STM32L0x2 column) */

enum irqn {
    IRQ_WWDG = 0,
    IRQ_PVD = 1,
    IRQ_RTC = 2,
    IRQ_FLASH = 3,
    IRQ_RCC_CRS = 4,
    IRQ_EXTI0_1 = 5,
    IRQ_EXTI2_3 = 6,
    IRQ_EXTI4_15 = 7,
    IRQ_TSC = 8,
    IRQ_DMA1_CH1 = 9,
    IRQ_DMA1_CH2_3 = 10,
    IRQ_DMA1_CH4_7 = 11,
    IRQ_ADC_COMP = 12,
    IRQ_LPTIM1 = 13,
    IRQ_USART4_5 = 14,
    IRQ_TIM2 = 15,
    IRQ_TIM3 = 16,
    IRQ_TIM6_DAC = 17,
    IRQ_TIM7 = 18,
    /* 19 reserved */
    IRQ_TIM21 = 20,
    IRQ_I2C3 = 21,
    IRQ_TIM22 = 22,
    IRQ_I2C1 = 23,
    IRQ_I2C2 = 24,
    IRQ_SPI1 = 25,
    IRQ_SPI2 = 26,
    IRQ_USART1 = 27,
    IRQ_USART2 = 28,
    IRQ_RNG_LPUART1 = 29,
    /* 30 reserved on the L072 (LCD on the L073) */
    IRQ_USB = 31,
};
#define IRQ_COUNT 32

/* ------------------------------------------------------------------------------------------------ */
/* RCC (RM0376 section 7.3) */

typedef struct {
    volatile uint32_t CR;        /* 0x00 */
    volatile uint32_t ICSCR;     /* 0x04 */
    volatile uint32_t CRRCR;     /* 0x08 */
    volatile uint32_t CFGR;      /* 0x0C */
    volatile uint32_t CIER;      /* 0x10 */
    volatile uint32_t CIFR;      /* 0x14 */
    volatile uint32_t CICR;      /* 0x18 */
    volatile uint32_t IOPRSTR;   /* 0x1C */
    volatile uint32_t AHBRSTR;   /* 0x20 */
    volatile uint32_t APB2RSTR;  /* 0x24 */
    volatile uint32_t APB1RSTR;  /* 0x28 */
    volatile uint32_t IOPENR;    /* 0x2C */
    volatile uint32_t AHBENR;    /* 0x30 */
    volatile uint32_t APB2ENR;   /* 0x34 */
    volatile uint32_t APB1ENR;   /* 0x38 */
    volatile uint32_t IOPSMENR;  /* 0x3C */
    volatile uint32_t AHBSMENR;  /* 0x40 */
    volatile uint32_t APB2SMENR; /* 0x44 */
    volatile uint32_t APB1SMENR; /* 0x48 */
    volatile uint32_t CCIPR;     /* 0x4C */
    volatile uint32_t CSR;       /* 0x50 */
} rcc_regs_t;
#define RCC PERIPH(rcc_regs_t, RCC_BASE)

/* RCC_CR. RM0376 calls the HSI16 bits HSI16ON, HSI16RDYF, HSI16DIVEN, HSI16DIVF. */
#define RCC_CR_HSI16ON        (1u << 0)
#define RCC_CR_HSI16KERON     (1u << 1)
#define RCC_CR_HSI16RDYF      (1u << 2)
#define RCC_CR_HSI16DIVEN     (1u << 3)
#define RCC_CR_HSI16DIVF      (1u << 4)
#define RCC_CR_HSI16OUTEN     (1u << 5)
#define RCC_CR_MSION          (1u << 8)
#define RCC_CR_MSIRDY         (1u << 9)
#define RCC_CR_HSEON          (1u << 16)
#define RCC_CR_HSERDY         (1u << 17)
#define RCC_CR_HSEBYP         (1u << 18)
#define RCC_CR_CSSHSEON       (1u << 19)
#define RCC_CR_RTCPRE_Pos     20
#define RCC_CR_RTCPRE         (3u << 20)
#define RCC_CR_PLLON          (1u << 24)
#define RCC_CR_PLLRDY         (1u << 25)

/* RCC_ICSCR */
#define RCC_ICSCR_HSI16CAL_Pos  0
#define RCC_ICSCR_HSI16TRIM_Pos 8
#define RCC_ICSCR_MSIRANGE_Pos  13
#define RCC_ICSCR_MSIRANGE      (7u << 13)  /* 0: 65.536 kHz ... 5: 2.097 MHz (reset) ... 6: 4.194 MHz */
#define RCC_ICSCR_MSICAL_Pos    16
#define RCC_ICSCR_MSITRIM_Pos   24

/* RCC_CRRCR */
#define RCC_CRRCR_HSI48ON       (1u << 0)
#define RCC_CRRCR_HSI48RDY      (1u << 1)
#define RCC_CRRCR_HSI48DIV6OUTEN (1u << 2)
#define RCC_CRRCR_HSI48CAL_Pos  8

/* RCC_CFGR */
#define RCC_CFGR_SW_Pos       0
#define RCC_CFGR_SW           (3u << 0)
#define RCC_CFGR_SW_MSI       (0u << 0)
#define RCC_CFGR_SW_HSI16     (1u << 0)
#define RCC_CFGR_SW_HSE       (2u << 0)
#define RCC_CFGR_SW_PLL       (3u << 0)
#define RCC_CFGR_SWS_Pos      2
#define RCC_CFGR_SWS          (3u << 2)
#define RCC_CFGR_SWS_MSI      (0u << 2)
#define RCC_CFGR_SWS_HSI16    (1u << 2)
#define RCC_CFGR_SWS_HSE      (2u << 2)
#define RCC_CFGR_SWS_PLL      (3u << 2)
#define RCC_CFGR_HPRE_Pos     4
#define RCC_CFGR_HPRE         (0xFu << 4)   /* 0xxx: /1, 1000: /2 ... 1011: /16, 1100: /64 ... 1111: /512 */
#define RCC_CFGR_PPRE1_Pos    8
#define RCC_CFGR_PPRE1        (7u << 8)     /* 0xx: /1, 100: /2, 101: /4, 110: /8, 111: /16 */
#define RCC_CFGR_PPRE2_Pos    11
#define RCC_CFGR_PPRE2        (7u << 11)
#define RCC_CFGR_STOPWUCK     (1u << 15)
#define RCC_CFGR_PLLSRC       (1u << 16)    /* 0: HSI16, 1: HSE */
#define RCC_CFGR_PLLSRC_HSI16 (0u << 16)
#define RCC_CFGR_PLLSRC_HSE   (1u << 16)
#define RCC_CFGR_PLLMUL_Pos   18
#define RCC_CFGR_PLLMUL       (0xFu << 18)  /* 0:x3 1:x4 2:x6 3:x8 4:x12 5:x16 6:x24 7:x32 8:x48 */
#define RCC_CFGR_PLLMUL_X3    (0u << 18)
#define RCC_CFGR_PLLMUL_X4    (1u << 18)
#define RCC_CFGR_PLLDIV_Pos   22
#define RCC_CFGR_PLLDIV       (3u << 22)    /* 1: /2, 2: /3, 3: /4 (0 not allowed) */
#define RCC_CFGR_PLLDIV_2     (1u << 22)
#define RCC_CFGR_PLLDIV_3     (2u << 22)
#define RCC_CFGR_PLLDIV_4     (3u << 22)
#define RCC_CFGR_MCOSEL_Pos   24
#define RCC_CFGR_MCOPRE_Pos   28

/* RCC_IOPENR / IOPRSTR / IOPSMENR */
#define RCC_IOPENR_GPIOAEN    (1u << 0)
#define RCC_IOPENR_GPIOBEN    (1u << 1)
#define RCC_IOPENR_GPIOCEN    (1u << 2)
#define RCC_IOPENR_GPIODEN    (1u << 3)
#define RCC_IOPENR_GPIOEEN    (1u << 4)
#define RCC_IOPENR_GPIOHEN    (1u << 7)

/* RCC_AHBENR */
#define RCC_AHBENR_DMAEN      (1u << 0)
#define RCC_AHBENR_MIFEN      (1u << 8)
#define RCC_AHBENR_CRCEN      (1u << 12)
#define RCC_AHBENR_RNGEN      (1u << 20)

/* RCC_APB2ENR / APB2RSTR / APB2SMENR */
#define RCC_APB2ENR_SYSCFGEN  (1u << 0)
#define RCC_APB2ENR_TIM21EN   (1u << 2)
#define RCC_APB2ENR_TIM22EN   (1u << 5)
#define RCC_APB2ENR_FWEN      (1u << 7)
#define RCC_APB2ENR_ADCEN     (1u << 9)
#define RCC_APB2ENR_SPI1EN    (1u << 12)
#define RCC_APB2ENR_USART1EN  (1u << 14)
#define RCC_APB2ENR_DBGEN     (1u << 22)
#define RCC_APB2RSTR_SYSCFGRST (1u << 0)
#define RCC_APB2RSTR_ADCRST   (1u << 9)
#define RCC_APB2RSTR_SPI1RST  (1u << 12)

/* RCC_APB1ENR / APB1RSTR / APB1SMENR */
#define RCC_APB1ENR_TIM2EN    (1u << 0)
#define RCC_APB1ENR_TIM3EN    (1u << 1)
#define RCC_APB1ENR_TIM6EN    (1u << 4)
#define RCC_APB1ENR_TIM7EN    (1u << 5)
#define RCC_APB1ENR_WWDGEN    (1u << 11)
#define RCC_APB1ENR_SPI2EN    (1u << 14)
#define RCC_APB1ENR_USART2EN  (1u << 17)
#define RCC_APB1ENR_LPUART1EN (1u << 18)
#define RCC_APB1ENR_USART4EN  (1u << 19)
#define RCC_APB1ENR_USART5EN  (1u << 20)
#define RCC_APB1ENR_I2C1EN    (1u << 21)
#define RCC_APB1ENR_I2C2EN    (1u << 22)
#define RCC_APB1ENR_USBEN     (1u << 23)
#define RCC_APB1ENR_CRSEN     (1u << 27)
#define RCC_APB1ENR_PWREN     (1u << 28)
#define RCC_APB1ENR_DACEN     (1u << 29)
#define RCC_APB1ENR_I2C3EN    (1u << 30)
#define RCC_APB1ENR_LPTIM1EN  (1u << 31)
#define RCC_APB1RSTR_TIM2RST  (1u << 0)
#define RCC_APB1RSTR_USBRST   (1u << 23)
#define RCC_APB1RSTR_CRSRST   (1u << 27)
#define RCC_APB1RSTR_LPTIM1RST (1u << 31)

/* RCC_CCIPR */
#define RCC_CCIPR_USART1SEL_Pos  0
#define RCC_CCIPR_USART2SEL_Pos  2
#define RCC_CCIPR_LPUART1SEL_Pos 10
#define RCC_CCIPR_I2C1SEL_Pos    12
#define RCC_CCIPR_I2C3SEL_Pos    16
#define RCC_CCIPR_LPTIM1SEL_Pos  18
#define RCC_CCIPR_LPTIM1SEL      (3u << 18)  /* 00 APB, 01 LSI, 10 HSI16, 11 LSE */
#define RCC_CCIPR_HSI48SEL       (1u << 26)  /* 0: PLL/2 (PLLVCO/2), 1: HSI48 RC oscillator */

/* RCC_CSR */
#define RCC_CSR_LSION         (1u << 0)
#define RCC_CSR_LSIRDY        (1u << 1)
#define RCC_CSR_LSEON         (1u << 8)
#define RCC_CSR_LSERDY        (1u << 9)
#define RCC_CSR_RTCSEL_Pos    16
#define RCC_CSR_RTCEN         (1u << 18)
#define RCC_CSR_RTCRST        (1u << 19)
#define RCC_CSR_RMVF          (1u << 23)
#define RCC_CSR_FWRSTF        (1u << 24)
#define RCC_CSR_OBLRSTF       (1u << 25)
#define RCC_CSR_PINRSTF       (1u << 26)
#define RCC_CSR_PORRSTF       (1u << 27)
#define RCC_CSR_SFTRSTF       (1u << 28)
#define RCC_CSR_IWDGRSTF      (1u << 29)
#define RCC_CSR_WWDGRSTF      (1u << 30)
#define RCC_CSR_LPWRRSTF      (1u << 31)

/* ------------------------------------------------------------------------------------------------ */
/* PWR (RM0376 section 6.4) */

typedef struct {
    volatile uint32_t CR;   /* 0x00 */
    volatile uint32_t CSR;  /* 0x04 */
} pwr_regs_t;
#define PWR PERIPH(pwr_regs_t, PWR_BASE)

#define PWR_CR_LPSDSR         (1u << 0)
#define PWR_CR_PDDS           (1u << 1)
#define PWR_CR_CWUF           (1u << 2)
#define PWR_CR_CSBF           (1u << 3)
#define PWR_CR_PVDE           (1u << 4)
#define PWR_CR_PLS_Pos        5
#define PWR_CR_DBP            (1u << 8)
#define PWR_CR_ULP            (1u << 9)
#define PWR_CR_FWU            (1u << 10)
#define PWR_CR_VOS_Pos        11
#define PWR_CR_VOS            (3u << 11)
#define PWR_CR_VOS_RANGE1     (1u << 11)  /* 1.8 V */
#define PWR_CR_VOS_RANGE2     (2u << 11)  /* 1.5 V */
#define PWR_CR_VOS_RANGE3     (3u << 11)  /* 1.2 V */
#define PWR_CR_DS_EE_KOFF     (1u << 13)
#define PWR_CR_LPRUN          (1u << 14)
#define PWR_CR_LPDS           (1u << 16)

#define PWR_CSR_WUF           (1u << 0)
#define PWR_CSR_SBF           (1u << 1)
#define PWR_CSR_PVDO          (1u << 2)
#define PWR_CSR_VREFINTRDYF   (1u << 3)
#define PWR_CSR_VOSF          (1u << 4)
#define PWR_CSR_REGLPF        (1u << 5)
#define PWR_CSR_EWUP1         (1u << 8)
#define PWR_CSR_EWUP2         (1u << 9)
#define PWR_CSR_EWUP3         (1u << 10)

/* ------------------------------------------------------------------------------------------------ */
/* FLASH / NVM interface (RM0376 section 3.7) */

typedef struct {
    volatile uint32_t ACR;      /* 0x00 */
    volatile uint32_t PECR;     /* 0x04 */
    volatile uint32_t PDKEYR;   /* 0x08 */
    volatile uint32_t PEKEYR;   /* 0x0C */
    volatile uint32_t PRGKEYR;  /* 0x10 */
    volatile uint32_t OPTKEYR;  /* 0x14: never used by ikarosu (option bytes are off limits) */
    volatile uint32_t SR;       /* 0x18 */
    volatile uint32_t OPTR;     /* 0x1C: read only for us */
    volatile uint32_t WRPROT1;  /* 0x20 */
} flash_regs_t;
#define FLASH PERIPH(flash_regs_t, FLASH_R_BASE)

#define FLASH_ACR_LATENCY     (1u << 0)
#define FLASH_ACR_PRFTEN      (1u << 1)
#define FLASH_ACR_SLEEP_PD    (1u << 3)
#define FLASH_ACR_RUN_PD      (1u << 4)
#define FLASH_ACR_DISAB_BUF   (1u << 5)
#define FLASH_ACR_PRE_READ    (1u << 6)

#define FLASH_PECR_PELOCK     (1u << 0)
#define FLASH_PECR_PRGLOCK    (1u << 1)
#define FLASH_PECR_OPTLOCK    (1u << 2)
#define FLASH_PECR_PROG       (1u << 3)
#define FLASH_PECR_DATA       (1u << 4)
#define FLASH_PECR_FIX        (1u << 8)
#define FLASH_PECR_ERASE      (1u << 9)
#define FLASH_PECR_FPRG       (1u << 10)
#define FLASH_PECR_PARALLELBANK (1u << 15)
#define FLASH_PECR_EOPIE      (1u << 16)
#define FLASH_PECR_ERRIE      (1u << 17)
#define FLASH_PECR_OBL_LAUNCH (1u << 18)
#define FLASH_PECR_HALF_ARRAY (1u << 19)
#define FLASH_PECR_NZDISABLE  (1u << 22)

#define FLASH_SR_BSY          (1u << 0)
#define FLASH_SR_EOP          (1u << 1)
#define FLASH_SR_ENDHV        (1u << 2)
#define FLASH_SR_READY        (1u << 3)
#define FLASH_SR_WRPERR       (1u << 8)
#define FLASH_SR_PGAERR       (1u << 9)
#define FLASH_SR_SIZERR       (1u << 10)
#define FLASH_SR_OPTVERR      (1u << 11)
#define FLASH_SR_RDERR        (1u << 13)
#define FLASH_SR_NOTZEROERR   (1u << 16)
#define FLASH_SR_FWWERR       (1u << 17)

/* Unlock keys (RM0376 section 3.3.4) */
#define FLASH_PEKEY1          0x89ABCDEFu
#define FLASH_PEKEY2          0x02030405u
#define FLASH_PRGKEY1         0x8C9DAEBFu
#define FLASH_PRGKEY2         0x13141516u

/* ------------------------------------------------------------------------------------------------ */
/* GPIO (RM0376 section 9.4) */

typedef struct {
    volatile uint32_t MODER;    /* 0x00: 00 input, 01 output, 10 alternate, 11 analog (reset value) */
    volatile uint32_t OTYPER;   /* 0x04: 0 push-pull, 1 open-drain */
    volatile uint32_t OSPEEDR;  /* 0x08: 00 low, 01 medium, 10 high, 11 very high */
    volatile uint32_t PUPDR;    /* 0x0C: 00 none, 01 pull-up, 10 pull-down */
    volatile uint32_t IDR;      /* 0x10 */
    volatile uint32_t ODR;      /* 0x14 */
    volatile uint32_t BSRR;     /* 0x18: bits 0-15 set, 16-31 reset */
    volatile uint32_t LCKR;     /* 0x1C */
    volatile uint32_t AFR[2];   /* 0x20 AFRL, 0x24 AFRH */
    volatile uint32_t BRR;      /* 0x28 */
} gpio_regs_t;
#define GPIOA PERIPH(gpio_regs_t, GPIOA_BASE)
#define GPIOB PERIPH(gpio_regs_t, GPIOB_BASE)
#define GPIOC PERIPH(gpio_regs_t, GPIOC_BASE)
#define GPIOD PERIPH(gpio_regs_t, GPIOD_BASE)

#define GPIO_MODE_INPUT       0u
#define GPIO_MODE_OUTPUT      1u
#define GPIO_MODE_AF          2u
#define GPIO_MODE_ANALOG      3u
#define GPIO_OTYPE_PUSHPULL   0u
#define GPIO_OTYPE_OPENDRAIN  1u
#define GPIO_SPEED_LOW        0u
#define GPIO_SPEED_MEDIUM     1u
#define GPIO_SPEED_HIGH       2u
#define GPIO_SPEED_VERY_HIGH  3u
#define GPIO_PULL_NONE        0u
#define GPIO_PULL_UP          1u
#define GPIO_PULL_DOWN        2u

/* ------------------------------------------------------------------------------------------------ */
/* ADC (RM0376 section 14.12) */

typedef struct {
    volatile uint32_t ISR;      /* 0x00 */
    volatile uint32_t IER;      /* 0x04 */
    volatile uint32_t CR;       /* 0x08 */
    volatile uint32_t CFGR1;    /* 0x0C */
    volatile uint32_t CFGR2;    /* 0x10 */
    volatile uint32_t SMPR;     /* 0x14 */
    uint32_t reserved0[2];      /* 0x18, 0x1C */
    volatile uint32_t TR;       /* 0x20 */
    uint32_t reserved1;         /* 0x24 */
    volatile uint32_t CHSELR;   /* 0x28 */
    uint32_t reserved2[5];      /* 0x2C-0x3C */
    volatile uint32_t DR;       /* 0x40 */
    uint32_t reserved3[28];     /* 0x44-0xB0 */
    volatile uint32_t CALFACT;  /* 0xB4 */
} adc_regs_t;
#define ADC1 PERIPH(adc_regs_t, ADC1_BASE)
#define ADC_CCR REG32(ADC_COMMON_BASE)

#define ADC_ISR_ADRDY         (1u << 0)
#define ADC_ISR_EOSMP         (1u << 1)
#define ADC_ISR_EOC           (1u << 2)
#define ADC_ISR_EOS           (1u << 3)
#define ADC_ISR_OVR           (1u << 4)
#define ADC_ISR_AWD           (1u << 7)
#define ADC_ISR_EOCAL         (1u << 11)

#define ADC_IER_ADRDYIE       (1u << 0)
#define ADC_IER_EOSMPIE       (1u << 1)
#define ADC_IER_EOCIE         (1u << 2)
#define ADC_IER_EOSIE         (1u << 3)
#define ADC_IER_OVRIE         (1u << 4)
#define ADC_IER_AWDIE         (1u << 7)
#define ADC_IER_EOCALIE       (1u << 11)

#define ADC_CR_ADEN           (1u << 0)
#define ADC_CR_ADDIS          (1u << 1)
#define ADC_CR_ADSTART        (1u << 2)
#define ADC_CR_ADSTP          (1u << 4)
#define ADC_CR_ADVREGEN       (1u << 28)
#define ADC_CR_ADCAL          (1u << 31)

#define ADC_CFGR1_DMAEN       (1u << 0)
#define ADC_CFGR1_DMACFG      (1u << 1)
#define ADC_CFGR1_SCANDIR     (1u << 2)
#define ADC_CFGR1_RES_Pos     3
#define ADC_CFGR1_RES         (3u << 3)   /* 00 12 bit, 01 10 bit, 10 8 bit, 11 6 bit */
#define ADC_CFGR1_ALIGN       (1u << 5)
#define ADC_CFGR1_EXTSEL_Pos  6
#define ADC_CFGR1_EXTSEL      (7u << 6)
#define ADC_CFGR1_EXTEN_Pos   10
#define ADC_CFGR1_EXTEN       (3u << 10)
#define ADC_CFGR1_OVRMOD      (1u << 12)
#define ADC_CFGR1_CONT        (1u << 13)
#define ADC_CFGR1_WAIT        (1u << 14)
#define ADC_CFGR1_AUTOFF      (1u << 15)
#define ADC_CFGR1_DISCEN      (1u << 16)
#define ADC_CFGR1_AWDSGL      (1u << 22)
#define ADC_CFGR1_AWDEN       (1u << 23)
#define ADC_CFGR1_AWDCH_Pos   26

#define ADC_CFGR2_OVSE        (1u << 0)
#define ADC_CFGR2_OVSR_Pos    2
#define ADC_CFGR2_OVSR        (7u << 2)
#define ADC_CFGR2_OVSS_Pos    5
#define ADC_CFGR2_OVSS        (0xFu << 5)
#define ADC_CFGR2_TOVS        (1u << 9)
#define ADC_CFGR2_CKMODE_Pos  30
#define ADC_CFGR2_CKMODE      (3u << 30)  /* 00 ADC async clock (HSI16), 01 PCLK/2, 10 PCLK/4, 11 PCLK */

#define ADC_SMPR_SMP_Pos      0
#define ADC_SMPR_SMP          (7u << 0)

#define ADC_CCR_PRESC_Pos     18
#define ADC_CCR_PRESC         (0xFu << 18)
#define ADC_CCR_VREFEN        (1u << 22)
#define ADC_CCR_TSEN          (1u << 23)
#define ADC_CCR_LFMEN         (1u << 25)

/* ------------------------------------------------------------------------------------------------ */
/* TIM2 (general-purpose timer, RM0376 section 21.4) */

typedef struct {
    volatile uint32_t CR1;    /* 0x00 */
    volatile uint32_t CR2;    /* 0x04 */
    volatile uint32_t SMCR;   /* 0x08 */
    volatile uint32_t DIER;   /* 0x0C */
    volatile uint32_t SR;     /* 0x10 */
    volatile uint32_t EGR;    /* 0x14 */
    volatile uint32_t CCMR1;  /* 0x18 */
    volatile uint32_t CCMR2;  /* 0x1C */
    volatile uint32_t CCER;   /* 0x20 */
    volatile uint32_t CNT;    /* 0x24 */
    volatile uint32_t PSC;    /* 0x28 */
    volatile uint32_t ARR;    /* 0x2C */
    uint32_t reserved0;       /* 0x30 */
    volatile uint32_t CCR1;   /* 0x34 */
    volatile uint32_t CCR2;   /* 0x38 */
    volatile uint32_t CCR3;   /* 0x3C */
    volatile uint32_t CCR4;   /* 0x40 */
    uint32_t reserved1;       /* 0x44 */
    volatile uint32_t DCR;    /* 0x48 */
    volatile uint32_t DMAR;   /* 0x4C */
    volatile uint32_t OR;     /* 0x50 */
} tim_regs_t;
#define TIM2 PERIPH(tim_regs_t, TIM2_BASE)

#define TIM_CR1_CEN           (1u << 0)
#define TIM_CR1_UDIS          (1u << 1)
#define TIM_CR1_URS           (1u << 2)
#define TIM_CR1_OPM           (1u << 3)
#define TIM_CR1_DIR           (1u << 4)
#define TIM_CR1_CMS_Pos       5
#define TIM_CR1_ARPE          (1u << 7)
#define TIM_CR1_CKD_Pos       8

#define TIM_DIER_UIE          (1u << 0)
#define TIM_DIER_CC1IE        (1u << 1)
#define TIM_DIER_CC2IE        (1u << 2)
#define TIM_DIER_CC3IE        (1u << 3)
#define TIM_DIER_CC4IE        (1u << 4)
#define TIM_DIER_TIE          (1u << 6)

#define TIM_SR_UIF            (1u << 0)
#define TIM_SR_CC1IF          (1u << 1)
#define TIM_SR_CC2IF          (1u << 2)
#define TIM_SR_CC3IF          (1u << 3)
#define TIM_SR_CC4IF          (1u << 4)
#define TIM_SR_TIF            (1u << 6)

#define TIM_EGR_UG            (1u << 0)
#define TIM_EGR_CC1G          (1u << 1)

#define TIM_CCMR1_CC1S_Pos    0
#define TIM_CCMR1_OC1M_Pos    4
#define TIM_CCER_CC1E         (1u << 0)

/* ------------------------------------------------------------------------------------------------ */
/* LPTIM1 (RM0376 section 24.7) */

typedef struct {
    volatile uint32_t ISR;   /* 0x00 */
    volatile uint32_t ICR;   /* 0x04 */
    volatile uint32_t IER;   /* 0x08 */
    volatile uint32_t CFGR;  /* 0x0C */
    volatile uint32_t CR;    /* 0x10 */
    volatile uint32_t CMP;   /* 0x14 */
    volatile uint32_t ARR;   /* 0x18 */
    volatile uint32_t CNT;   /* 0x1C */
} lptim_regs_t;
#define LPTIM1 PERIPH(lptim_regs_t, LPTIM1_BASE)

#define LPTIM_ISR_CMPM        (1u << 0)
#define LPTIM_ISR_ARRM        (1u << 1)
#define LPTIM_ISR_EXTTRIG     (1u << 2)
#define LPTIM_ISR_CMPOK       (1u << 3)
#define LPTIM_ISR_ARROK       (1u << 4)
#define LPTIM_ISR_UP          (1u << 5)
#define LPTIM_ISR_DOWN        (1u << 6)
#define LPTIM_ICR_CMPMCF      (1u << 0)
#define LPTIM_ICR_ARRMCF      (1u << 1)
#define LPTIM_ICR_EXTTRIGCF   (1u << 2)
#define LPTIM_ICR_CMPOKCF     (1u << 3)
#define LPTIM_ICR_ARROKCF     (1u << 4)
#define LPTIM_IER_CMPMIE      (1u << 0)
#define LPTIM_IER_ARRMIE      (1u << 1)
#define LPTIM_CFGR_CKSEL      (1u << 0)
#define LPTIM_CFGR_CKPOL_Pos  1
#define LPTIM_CFGR_PRESC_Pos  9
#define LPTIM_CFGR_PRESC      (7u << 9)   /* /1, /2, /4 ... /128 */
#define LPTIM_CFGR_TRIGEN_Pos 17
#define LPTIM_CFGR_TIMOUT     (1u << 19)
#define LPTIM_CFGR_WAVE       (1u << 20)
#define LPTIM_CFGR_PRELOAD    (1u << 22)
#define LPTIM_CFGR_COUNTMODE  (1u << 23)
#define LPTIM_CR_ENABLE       (1u << 0)
#define LPTIM_CR_SNGSTRT      (1u << 1)
#define LPTIM_CR_CNTSTRT      (1u << 2)

/* ------------------------------------------------------------------------------------------------ */
/* SPI1 (RM0376 section 30.7) */

typedef struct {
    volatile uint32_t CR1;      /* 0x00 */
    volatile uint32_t CR2;      /* 0x04 */
    volatile uint32_t SR;       /* 0x08 */
    volatile uint32_t DR;       /* 0x0C: access as 8 bits for 8-bit frames (see SPI_DR8) */
    volatile uint32_t CRCPR;    /* 0x10 */
    volatile uint32_t RXCRCR;   /* 0x14 */
    volatile uint32_t TXCRCR;   /* 0x18 */
    volatile uint32_t I2SCFGR;  /* 0x1C */
    volatile uint32_t I2SPR;    /* 0x20 */
} spi_regs_t;
#define SPI1 PERIPH(spi_regs_t, SPI1_BASE)
#define SPI_DR8(spi) (*(volatile uint8_t *)&(spi)->DR)

#define SPI_CR1_CPHA          (1u << 0)
#define SPI_CR1_CPOL          (1u << 1)
#define SPI_CR1_MSTR          (1u << 2)
#define SPI_CR1_BR_Pos        3
#define SPI_CR1_BR            (7u << 3)
#define SPI_CR1_SPE           (1u << 6)
#define SPI_CR1_LSBFIRST      (1u << 7)
#define SPI_CR1_SSI           (1u << 8)
#define SPI_CR1_SSM           (1u << 9)
#define SPI_CR1_RXONLY        (1u << 10)
#define SPI_CR1_DFF           (1u << 11)
#define SPI_CR1_CRCNEXT       (1u << 12)
#define SPI_CR1_CRCEN         (1u << 13)
#define SPI_CR1_BIDIOE        (1u << 14)
#define SPI_CR1_BIDIMODE      (1u << 15)

#define SPI_CR2_RXDMAEN       (1u << 0)
#define SPI_CR2_TXDMAEN       (1u << 1)
#define SPI_CR2_SSOE          (1u << 2)
#define SPI_CR2_FRF           (1u << 4)
#define SPI_CR2_ERRIE         (1u << 5)
#define SPI_CR2_RXNEIE        (1u << 6)
#define SPI_CR2_TXEIE         (1u << 7)

#define SPI_SR_RXNE           (1u << 0)
#define SPI_SR_TXE            (1u << 1)
#define SPI_SR_UDR            (1u << 3)
#define SPI_SR_CRCERR         (1u << 4)
#define SPI_SR_MODF           (1u << 5)
#define SPI_SR_OVR            (1u << 6)
#define SPI_SR_BSY            (1u << 7)
#define SPI_SR_FRE            (1u << 8)

/* ------------------------------------------------------------------------------------------------ */
/* USB full-speed device (RM0376 section 31.6). Registers are 16 bits wide, accessed as 32-bit words. */

typedef struct {
    volatile uint32_t EPR[8];   /* 0x00-0x1C: EP0R..EP7R */
    uint32_t reserved0[8];      /* 0x20-0x3C */
    volatile uint32_t CNTR;     /* 0x40 */
    volatile uint32_t ISTR;     /* 0x44 */
    volatile uint32_t FNR;      /* 0x48 */
    volatile uint32_t DADDR;    /* 0x4C */
    volatile uint32_t BTABLE;   /* 0x50 */
    volatile uint32_t LPMCSR;   /* 0x54 */
    volatile uint32_t BCDR;     /* 0x58 */
} usb_regs_t;
#define USB PERIPH(usb_regs_t, USB_BASE)

#define USB_CNTR_FRES         (1u << 0)
#define USB_CNTR_PDWN         (1u << 1)
#define USB_CNTR_LP_MODE      (1u << 2)
#define USB_CNTR_FSUSP        (1u << 3)
#define USB_CNTR_RESUME       (1u << 4)
#define USB_CNTR_L1RESUME     (1u << 5)
#define USB_CNTR_L1REQM       (1u << 7)
#define USB_CNTR_ESOFM        (1u << 8)
#define USB_CNTR_SOFM         (1u << 9)
#define USB_CNTR_RESETM       (1u << 10)
#define USB_CNTR_SUSPM        (1u << 11)
#define USB_CNTR_WKUPM        (1u << 12)
#define USB_CNTR_ERRM         (1u << 13)
#define USB_CNTR_PMAOVRM      (1u << 14)
#define USB_CNTR_CTRM         (1u << 15)

#define USB_ISTR_EP_ID        (0xFu << 0)
#define USB_ISTR_DIR          (1u << 4)
#define USB_ISTR_L1REQ        (1u << 7)
#define USB_ISTR_ESOF         (1u << 8)
#define USB_ISTR_SOF          (1u << 9)
#define USB_ISTR_RESET        (1u << 10)
#define USB_ISTR_SUSP         (1u << 11)
#define USB_ISTR_WKUP         (1u << 12)
#define USB_ISTR_ERR          (1u << 13)
#define USB_ISTR_PMAOVR       (1u << 14)
#define USB_ISTR_CTR          (1u << 15)

#define USB_FNR_FN            (0x7FFu << 0)
#define USB_FNR_LSOF_Pos      11
#define USB_FNR_LCK           (1u << 13)
#define USB_FNR_RXDM          (1u << 14)
#define USB_FNR_RXDP          (1u << 15)

#define USB_DADDR_ADD         (0x7Fu << 0)
#define USB_DADDR_EF          (1u << 7)

#define USB_BCDR_BCDEN        (1u << 0)
#define USB_BCDR_DCDEN        (1u << 1)
#define USB_BCDR_PDEN         (1u << 2)
#define USB_BCDR_SDEN         (1u << 3)
#define USB_BCDR_DCDET        (1u << 4)
#define USB_BCDR_PDET         (1u << 5)
#define USB_BCDR_SDET         (1u << 6)
#define USB_BCDR_PS2DET       (1u << 7)
#define USB_BCDR_DPPU         (1u << 15)

/* USB_EPnR */
#define USB_EP_EA             (0xFu << 0)
#define USB_EP_STAT_TX_Pos    4
#define USB_EP_STAT_TX        (3u << 4)
#define USB_EP_DTOG_TX        (1u << 6)
#define USB_EP_CTR_TX         (1u << 7)
#define USB_EP_KIND           (1u << 8)
#define USB_EP_TYPE_Pos       9
#define USB_EP_TYPE           (3u << 9)
#define USB_EP_SETUP          (1u << 11)
#define USB_EP_STAT_RX_Pos    12
#define USB_EP_STAT_RX        (3u << 12)
#define USB_EP_DTOG_RX        (1u << 14)
#define USB_EP_CTR_RX         (1u << 15)

/* ------------------------------------------------------------------------------------------------ */
/* CRS (clock recovery system, RM0376 section 8.7) */

typedef struct {
    volatile uint32_t CR;    /* 0x00 */
    volatile uint32_t CFGR;  /* 0x04 */
    volatile uint32_t ISR;   /* 0x08 */
    volatile uint32_t ICR;   /* 0x0C */
} crs_regs_t;
#define CRS PERIPH(crs_regs_t, CRS_BASE)

#define CRS_CR_SYNCOKIE       (1u << 0)
#define CRS_CR_SYNCWARNIE     (1u << 1)
#define CRS_CR_ERRIE          (1u << 2)
#define CRS_CR_ESYNCIE        (1u << 3)
#define CRS_CR_CEN            (1u << 5)
#define CRS_CR_AUTOTRIMEN     (1u << 6)
#define CRS_CR_SWSYNC         (1u << 7)
#define CRS_CR_TRIM_Pos       8
#define CRS_CR_TRIM           (0x3Fu << 8)

#define CRS_CFGR_RELOAD_Pos   0
#define CRS_CFGR_RELOAD       (0xFFFFu << 0)
#define CRS_CFGR_FELIM_Pos    16
#define CRS_CFGR_FELIM        (0xFFu << 16)
#define CRS_CFGR_SYNCDIV_Pos  24
#define CRS_CFGR_SYNCDIV      (7u << 24)
#define CRS_CFGR_SYNCSRC_Pos  28
#define CRS_CFGR_SYNCSRC      (3u << 28)  /* 00 GPIO, 01 LSE, 10 USB SOF */
#define CRS_CFGR_SYNCSRC_USB  (2u << 28)
#define CRS_CFGR_SYNCPOL      (1u << 31)  /* 0: rising edge */

/* ------------------------------------------------------------------------------------------------ */
/* SYSCFG (RM0376 section 10.2) */

typedef struct {
    volatile uint32_t CFGR1;      /* 0x00 */
    volatile uint32_t CFGR2;      /* 0x04 */
    volatile uint32_t EXTICR[4];  /* 0x08-0x14 */
    volatile uint32_t COMP1_CTRL; /* 0x18 */
    volatile uint32_t COMP2_CTRL; /* 0x1C */
    volatile uint32_t CFGR3;      /* 0x20 */
} syscfg_regs_t;
#define SYSCFG PERIPH(syscfg_regs_t, SYSCFG_BASE)

#define SYSCFG_CFGR3_EN_VREFINT          (1u << 0)
#define SYSCFG_CFGR3_SEL_VREF_OUT_Pos    4
#define SYSCFG_CFGR3_ENBUF_VREFINT_ADC   (1u << 8)
#define SYSCFG_CFGR3_ENBUF_SENSOR_ADC    (1u << 9)
#define SYSCFG_CFGR3_ENBUF_VREFINT_COMP2 (1u << 12)
#define SYSCFG_CFGR3_ENREF_HSI48         (1u << 13)
#define SYSCFG_CFGR3_VREFINT_RDYF        (1u << 30)
#define SYSCFG_CFGR3_REF_LOCK            (1u << 31)

/* EXTICRx: 4 bits per line, line n in EXTICR[n / 4] at bit 4 * (n % 4). Port codes: */
#define SYSCFG_EXTI_PORT_A    0u
#define SYSCFG_EXTI_PORT_B    1u
#define SYSCFG_EXTI_PORT_C    2u
#define SYSCFG_EXTI_PORT_D    3u
#define SYSCFG_EXTI_PORT_E    4u
#define SYSCFG_EXTI_PORT_H    5u

/* ------------------------------------------------------------------------------------------------ */
/* EXTI (RM0376 section 13.5) */

typedef struct {
    volatile uint32_t IMR;    /* 0x00 */
    volatile uint32_t EMR;    /* 0x04 */
    volatile uint32_t RTSR;   /* 0x08 */
    volatile uint32_t FTSR;   /* 0x0C */
    volatile uint32_t SWIER;  /* 0x10 */
    volatile uint32_t PR;     /* 0x14: write 1 to clear */
} exti_regs_t;
#define EXTI PERIPH(exti_regs_t, EXTI_BASE)

/* ------------------------------------------------------------------------------------------------ */
/* IWDG (RM0376 section 26.4). ikarosu never starts it; it only refreshes it on the Hybrid STOP paths. */

typedef struct {
    volatile uint32_t KR;    /* 0x00 */
    volatile uint32_t PR;    /* 0x04 */
    volatile uint32_t RLR;   /* 0x08 */
    volatile uint32_t SR;    /* 0x0C */
    volatile uint32_t WINR;  /* 0x10 */
} iwdg_regs_t;
#define IWDG PERIPH(iwdg_regs_t, IWDG_BASE)

#define IWDG_KEY_REFRESH      0xAAAAu
#define IWDG_KEY_ACCESS       0x5555u
#define IWDG_KEY_START        0xCCCCu

/* ------------------------------------------------------------------------------------------------ */
/* Cortex-M0+ system registers (ARMv6-M ARM, chapter B3) */

typedef struct {
    volatile uint32_t CSR;    /* 0xE000E010 SYST_CSR */
    volatile uint32_t RVR;    /* 0xE000E014 SYST_RVR (24 bits) */
    volatile uint32_t CVR;    /* 0xE000E018 SYST_CVR */
    volatile uint32_t CALIB;  /* 0xE000E01C SYST_CALIB */
} systick_regs_t;
#define SYSTICK PERIPH(systick_regs_t, 0xE000E010u)

#define SYST_CSR_ENABLE       (1u << 0)
#define SYST_CSR_TICKINT      (1u << 1)
#define SYST_CSR_CLKSOURCE    (1u << 2)   /* 1: processor clock */
#define SYST_CSR_COUNTFLAG    (1u << 16)
#define SYST_RVR_MAX          0x00FFFFFFu

#define NVIC_ISER  REG32(0xE000E100u)  /* write 1 to enable */
#define NVIC_ICER  REG32(0xE000E180u)  /* write 1 to disable */
#define NVIC_ISPR  REG32(0xE000E200u)  /* write 1 to set pending */
#define NVIC_ICPR  REG32(0xE000E280u)  /* write 1 to clear pending */
#define NVIC_IPR_BASE 0xE000E400u      /* 8 words, one priority byte per IRQ; word access only on v6-M */

typedef struct {
    volatile uint32_t CPUID;  /* 0xE000ED00 */
    volatile uint32_t ICSR;   /* 0xE000ED04 */
    volatile uint32_t VTOR;   /* 0xE000ED08 */
    volatile uint32_t AIRCR;  /* 0xE000ED0C */
    volatile uint32_t SCR;    /* 0xE000ED10 */
    volatile uint32_t CCR;    /* 0xE000ED14 */
    uint32_t reserved0;       /* 0xE000ED18 */
    volatile uint32_t SHPR2;  /* 0xE000ED1C: SVCall priority in bits 31:24 */
    volatile uint32_t SHPR3;  /* 0xE000ED20: PendSV 23:16, SysTick 31:24 */
    volatile uint32_t SHCSR;  /* 0xE000ED24 */
} scb_regs_t;
#define SCB PERIPH(scb_regs_t, 0xE000ED00u)

#define SCB_ICSR_VECTACTIVE   (0x1FFu << 0)
#define SCB_ICSR_PENDSTCLR    (1u << 25)
#define SCB_ICSR_PENDSTSET    (1u << 26)
#define SCB_ICSR_PENDSVCLR    (1u << 27)
#define SCB_ICSR_PENDSVSET    (1u << 28)
#define SCB_ICSR_NMIPENDSET   (1u << 31)

#define SCB_AIRCR_VECTKEY     (0x05FAu << 16)
#define SCB_AIRCR_VECTCLRACTIVE (1u << 1)
#define SCB_AIRCR_SYSRESETREQ (1u << 2)

#define SCB_SCR_SLEEPONEXIT   (1u << 1)
#define SCB_SCR_SLEEPDEEP     (1u << 2)
#define SCB_SCR_SEVONPEND     (1u << 4)

/* The STM32L0 implements 2 priority bits: priority p (0 = highest .. 3) is the byte value p << 6. */
#define NVIC_PRIO_BITS        2u
#define NVIC_PRIO_VALUE(p)    ((uint32_t)(p) << (8u - NVIC_PRIO_BITS))

/* ------------------------------------------------------------------------------------------------ */
/* RNG (RM0376 section 20.8), clocked from HSI48 (RCC_CCIPR.HSI48SEL); bada-tide nonces (usb/). Added by the
 * keys/usb/vial implementer. */

#define RNG_BASE              (AHB_BASE + 0x5000u)
typedef struct {
    volatile uint32_t CR;     /* 0x00 */
    volatile uint32_t SR;     /* 0x04 */
    volatile uint32_t DR;     /* 0x08 */
} rng_regs_t;
#define RNG PERIPH(rng_regs_t, RNG_BASE)

#define RNG_CR_RNGEN          (1u << 2)
#define RNG_CR_IE             (1u << 3)
#define RNG_SR_DRDY           (1u << 0)
#define RNG_SR_CECS           (1u << 1)
#define RNG_SR_SECS           (1u << 2)
#define RNG_SR_CEIS           (1u << 5)
#define RNG_SR_SEIS           (1u << 6)

/* ------------------------------------------------------------------------------------------------ */
/* DBGMCU (RM0376 section 27.9.2) and the core's debug halting status register (ARMv6-M ARM C1.6.3). Added by the
 * hybrid implementer for the STOP entry (hybrid.md 9.1 step 5). DBGMCU needs RCC_APB2ENR.DBGEN. */

#define DBGMCU_BASE           0x40015800u
#define DBGMCU_CR             REG32(DBGMCU_BASE + 0x04u)
#define DBGMCU_CR_DBG_SLEEP   (1u << 0)
#define DBGMCU_CR_DBG_STOP    (1u << 1)
#define DBGMCU_CR_DBG_STANDBY (1u << 2)
#define CORE_DHCSR            REG32(0xE000EDF0u)
#define CORE_DHCSR_C_DEBUGEN  (1u << 0)

/* EXTI line of LPTIM1's wakeup (RM0376 table "EXTI lines"). */
#define EXTI_LINE_LPTIM1      29u

#endif /* STM32L072_REGS_H */
