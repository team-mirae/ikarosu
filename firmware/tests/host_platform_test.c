/*
 * Host tests for the platform layer, compiled with the host compiler and PLATFORM_HOST_MODEL: register
 * accesses land in a small model (host_mem) that host_model_step() advances like the hardware would.
 *
 * Covers: SW6 debounce timing math and vectors (dip.md), HCLK from RCC, the clock-tree register sequence
 * (platform.md test vector 6), the SW6 recovery path incl. the vector-page erase on a flash model
 * (platform.md test vector 7, dip.md test vectors).
 *
 * SPDX-License-Identifier: MIT
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cm0plus.h"
#include "platform.h"
#include "stm32l072_regs.h"
#include "timing.h"

const char ikarosu_identity[] = "IKAROSU|AHJX01|host|END";

static int failures, checks;
#define CHECK(cond, ...)                                    \
    do {                                                    \
        checks++;                                           \
        if (!(cond)) {                                      \
            failures++;                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);     \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
        }                                                   \
    } while (0)

/* ---- Register model ------------------------------------------------------------------------------ */

static struct {
    rcc_regs_t rcc;
    pwr_regs_t pwr;
    flash_regs_t flash;
    syscfg_regs_t syscfg;
    crs_regs_t crs;
    gpio_regs_t gpio[4];
    systick_regs_t systick;
    scb_regs_t scb;
    uint32_t nvic_iser, nvic_icer, nvic_ispr, nvic_icpr, nvic_ipr[8];
    uint8_t eeprom[DATA_EEPROM_SIZE];
    uint32_t bank2_page[FLASH_PAGE_SIZE / 4];
} m;

static uint32_t primask;
static uint64_t systick_cycles; /* processor cycles counted while SysTick ran */
static jmp_buf reset_jmp;
static int resets;
static int pe_unlocks, prg_unlocks;
static unsigned cycles_per_step = 97; /* odd step so the delay loop sees partial periods */
static uint32_t flash_sr_hw, flash_sr_published; /* FLASH_SR is write-1-to-clear: see host_model_step */

void *host_mem(uintptr_t a)
{
    struct { uintptr_t base; void *p; size_t size; } map[] = {
        {RCC_BASE, &m.rcc, sizeof m.rcc},
        {PWR_BASE, &m.pwr, sizeof m.pwr},
        {FLASH_R_BASE, &m.flash, sizeof m.flash},
        {SYSCFG_BASE, &m.syscfg, sizeof m.syscfg},
        {CRS_BASE, &m.crs, sizeof m.crs},
        {GPIOA_BASE, &m.gpio[0], sizeof m.gpio[0]},
        {GPIOB_BASE, &m.gpio[1], sizeof m.gpio[1]},
        {GPIOC_BASE, &m.gpio[2], sizeof m.gpio[2]},
        {GPIOD_BASE, &m.gpio[3], sizeof m.gpio[3]},
        {0xE000E010u, &m.systick, sizeof m.systick},
        {0xE000ED00u, &m.scb, sizeof m.scb},
        {0xE000E100u, &m.nvic_iser, 4},
        {0xE000E180u, &m.nvic_icer, 4},
        {0xE000E200u, &m.nvic_ispr, 4},
        {0xE000E280u, &m.nvic_icpr, 4},
        {NVIC_IPR_BASE, m.nvic_ipr, sizeof m.nvic_ipr},
        {DATA_EEPROM_BASE, m.eeprom, sizeof m.eeprom},
        {FLASH_BANK2_BASE, m.bank2_page, sizeof m.bank2_page},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
        if (a >= map[i].base && a < map[i].base + map[i].size) {
            return (uint8_t *)map[i].p + (a - map[i].base);
        }
    }
    fprintf(stderr, "unmodelled register access at 0x%08lx\n", (unsigned long)a);
    abort();
}

void host_model_step(void)
{
    /* RCC: ready flags follow their enables, SWS follows SW. */
    uint32_t cr = m.rcc.CR;
    cr = (cr & ~RCC_CR_HSI16RDYF) | ((cr & RCC_CR_HSI16ON) ? RCC_CR_HSI16RDYF : 0);
    cr = (cr & ~RCC_CR_PLLRDY) | ((cr & RCC_CR_PLLON) ? RCC_CR_PLLRDY : 0);
    cr = (cr & ~RCC_CR_HSI16DIVF) | ((cr & RCC_CR_HSI16DIVEN) ? RCC_CR_HSI16DIVF : 0);
    m.rcc.CR = cr;
    m.rcc.CRRCR = (m.rcc.CRRCR & ~RCC_CRRCR_HSI48RDY) | ((m.rcc.CRRCR & RCC_CRRCR_HSI48ON) ? RCC_CRRCR_HSI48RDY : 0);
    m.rcc.CFGR = (m.rcc.CFGR & ~RCC_CFGR_SWS) | ((m.rcc.CFGR & RCC_CFGR_SW) << RCC_CFGR_SWS_Pos);
    m.pwr.CSR &= ~PWR_CSR_VOSF;

    /* FLASH_SR: a value different from the last one the model published was written by the code: clear
     * those bits (write 1 to clear). */
    if (m.flash.SR != flash_sr_published) {
        flash_sr_hw &= ~m.flash.SR;
    }

    /* FLASH: keys unlock (the second key of each pair seen in the key register), operations finish. */
    if (m.flash.PEKEYR == FLASH_PEKEY2) {
        m.flash.PECR &= ~FLASH_PECR_PELOCK;
        m.flash.PEKEYR = 0;
        pe_unlocks++;
    }
    if (m.flash.PRGKEYR == FLASH_PRGKEY2) {
        m.flash.PECR &= ~FLASH_PECR_PRGLOCK;
        m.flash.PRGKEYR = 0;
        prg_unlocks++;
    }
    if ((m.flash.PECR & (FLASH_PECR_ERASE | FLASH_PECR_PROG)) == (FLASH_PECR_ERASE | FLASH_PECR_PROG) &&
        m.bank2_page[0] == 0u && m.bank2_page[1] != 0u) {
        memset(m.bank2_page, 0, sizeof m.bank2_page); /* page erase: erased L0 flash reads 0 */
        flash_sr_hw |= FLASH_SR_EOP;
    }
    flash_sr_hw &= ~FLASH_SR_BSY;
    m.flash.SR = flash_sr_published = flash_sr_hw;

    /* SysTick: down-counter on the processor clock. */
    if (m.systick.CSR & SYST_CSR_ENABLE) {
        uint32_t left = cycles_per_step;
        systick_cycles += left;
        while (left) {
            if (m.systick.CVR == 0u) {
                m.systick.CVR = m.systick.RVR;
                left--;
            } else {
                uint32_t d = left < m.systick.CVR ? left : m.systick.CVR;
                m.systick.CVR -= d;
                left -= d;
            }
        }
    }
}

void cpu_irq_disable(void) { primask = 1; }
void cpu_irq_enable(void) { primask = 0; }
uint32_t cpu_primask_get(void) { return primask; }
void cpu_primask_set(uint32_t v) { primask = v; }
void cpu_system_reset(void)
{
    resets++;
    longjmp(reset_jmp, 1);
}

/* ---- SW6 debounce logic (dip.md) ----------------------------------------------------------------- */

typedef struct {
    const int *samples; /* 0 = low (ON), 1 = high */
    int n, taken;
    uint32_t waited_us, settle_us, min_gap_us, gap_us, waits;
} sw6_vec_t;

static bool vec_low(void *ctx)
{
    sw6_vec_t *v = ctx;
    if (v->gap_us < v->min_gap_us) {
        v->min_gap_us = v->gap_us;
    }
    v->gap_us = 0;
    int s = v->taken < v->n ? v->samples[v->taken] : 1;
    v->taken++;
    return s == 0;
}

static void vec_wait(void *ctx, uint32_t us)
{
    sw6_vec_t *v = ctx;
    if (v->waits++ == 0) {
        v->settle_us = us; /* the first wait follows the pull-up: the settle time */
        v->waited_us += us;
        return;
    }
    v->waited_us += us;
    v->gap_us += us;
}

static void run_vec(const int *s, int n, bool want, int want_taken)
{
    sw6_vec_t v = {s, n, 0, 0, 0, UINT32_MAX, 0, 0};
    const sw6_io_t io = {vec_low, vec_wait, &v};
    bool on = sw6_debounce(&io);
    CHECK(on == want, "sw6_debounce result %d, want %d", on, want);
    CHECK(v.taken == want_taken, "samples taken %d, want %d", v.taken, want_taken);
    CHECK(v.settle_us >= 1000u, "settle %u us < 1 ms", v.settle_us);
    CHECK(v.min_gap_us >= 2000u, "sample spacing %u us < 2 ms", v.min_gap_us);
    if (want) {
        CHECK(v.waited_us - v.settle_us >= 20000u, "sampling took %u us < 20 ms", v.waited_us - v.settle_us);
    }
}

static void test_sw6_logic(void)
{
    static const int all_low[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static const int last_high[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    static const int first_high[1] = {1};
    run_vec(all_low, 10, true, 10);
    run_vec(last_high, 10, false, 10);
    run_vec(first_high, 1, false, 1);
}

/* ---- Timing math --------------------------------------------------------------------------------- */

static void test_hclk(void)
{
    struct { uint32_t cr, cfgr, icscr, hz; const char *what; } t[] = {
        {RCC_CR_MSION, RCC_CFGR_SWS_MSI, 5u << RCC_ICSCR_MSIRANGE_Pos, 2097152u, "MSI range 5 (reset)"},
        {RCC_CR_MSION, RCC_CFGR_SWS_MSI, 0u << RCC_ICSCR_MSIRANGE_Pos, 65536u, "MSI range 0"},
        {RCC_CR_MSION, RCC_CFGR_SWS_MSI, 6u << RCC_ICSCR_MSIRANGE_Pos, 4194304u, "MSI range 6"},
        {RCC_CR_HSI16ON, RCC_CFGR_SWS_HSI16, 0, 16000000u, "HSI16"},
        {RCC_CR_HSI16ON | RCC_CR_HSI16DIVF, RCC_CFGR_SWS_HSI16, 0, 4000000u, "HSI16 / 4"},
        {RCC_CR_PLLON, RCC_CFGR_SWS_PLL | RCC_CFGR_PLLMUL_X4 | RCC_CFGR_PLLDIV_2, 0, 32000000u, "PLL 16x4/2"},
        {RCC_CR_PLLON | RCC_CR_HSI16DIVF, RCC_CFGR_SWS_PLL | RCC_CFGR_PLLMUL_X4 | RCC_CFGR_PLLDIV_4, 0, 4000000u,
         "PLL 4x4/4 (battery tree)"},
        {RCC_CR_PLLON, RCC_CFGR_SWS_PLL | RCC_CFGR_PLLMUL_X4 | RCC_CFGR_PLLDIV_2 | (8u << RCC_CFGR_HPRE_Pos), 0,
         16000000u, "PLL 32 MHz, AHB / 2"},
        {RCC_CR_HSI16ON, RCC_CFGR_SWS_HSI16 | (0xFu << RCC_CFGR_HPRE_Pos), 0, 31250u, "HSI16, AHB / 512"},
        {RCC_CR_HSEON, RCC_CFGR_SWS_HSE, 0, HCLK_UNKNOWN_HZ, "HSE (unknown: max)"},
        {RCC_CR_PLLON, RCC_CFGR_SWS_PLL | RCC_CFGR_PLLSRC_HSE | RCC_CFGR_PLLMUL_X4 | RCC_CFGR_PLLDIV_2, 0,
         HCLK_UNKNOWN_HZ, "PLL from HSE (unknown: max)"},
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        uint32_t hz = hclk_from_rcc(t[i].cr, t[i].cfgr, t[i].icscr);
        CHECK(hz == t[i].hz, "%s: %u Hz, want %u", t[i].what, hz, t[i].hz);
    }

    /* cycles_for_us never under-counts. */
    const uint32_t hzs[] = {31250u, 65536u, 2097152u, 4000000u, 16000000u, 32000000u, 40000000u};
    const uint32_t uss[] = {1u, 7u, 1000u, 2000u, 2500u, 99999u, 100000u};
    for (size_t i = 0; i < sizeof hzs / sizeof hzs[0]; i++) {
        for (size_t j = 0; j < sizeof uss / sizeof uss[0]; j++) {
            uint64_t exact_num = (uint64_t)hzs[i] * uss[j];
            uint32_t c = cycles_for_us(hzs[i], uss[j]);
            CHECK((uint64_t)c * 1000000u >= exact_num, "cycles_for_us(%u, %u) = %u too small", hzs[i], uss[j], c);
            CHECK((uint64_t)c * 1000000u <= exact_num + 2u * 1000000u + (uint64_t)uss[j] * 1000u,
                  "cycles_for_us(%u, %u) = %u too large", hzs[i], uss[j], c);
        }
    }
    CHECK(cycles_for_us(32000000u, 2500u) == 80000u, "2.5 ms at 32 MHz");
}

/* ---- Clock tree (platform.md test vector 6) ------------------------------------------------------- */

static void test_clock_tree(void)
{
    memset(&m, 0, sizeof m);
    /* Bank 1 left the PLL as SYSCLK, HSI16 /4, AHB /2, some other PWR/FLASH bits. */
    m.rcc.CR = RCC_CR_MSION | RCC_CR_MSIRDY | RCC_CR_HSI16ON | RCC_CR_HSI16RDYF | RCC_CR_HSI16DIVEN |
               RCC_CR_HSI16DIVF | RCC_CR_PLLON | RCC_CR_PLLRDY;
    m.rcc.CFGR = RCC_CFGR_SW_PLL | RCC_CFGR_SWS_PLL | (8u << RCC_CFGR_HPRE_Pos) | (4u << RCC_CFGR_PPRE1_Pos) |
                 RCC_CFGR_PLLMUL_X3 | RCC_CFGR_PLLDIV_3;
    m.pwr.CR = PWR_CR_VOS_RANGE2 | PWR_CR_DBP;
    m.pwr.CSR = PWR_CSR_VOSF;
    m.flash.ACR = FLASH_ACR_PRE_READ;
    m.nvic_ipr[7] = 0x00C0C0C0u;
    platform_core_clock_hz = PLATFORM_CORE_CLOCK_RESET_HZ;

    platform_clock_init_usb_tree();

    uint32_t cfgr = m.rcc.CFGR;
    CHECK((cfgr & RCC_CFGR_SW) == RCC_CFGR_SW_PLL && (cfgr & RCC_CFGR_SWS) == RCC_CFGR_SWS_PLL, "SW = PLL");
    CHECK((cfgr & RCC_CFGR_PLLMUL) == RCC_CFGR_PLLMUL_X4, "PLLMUL x4");
    CHECK((cfgr & RCC_CFGR_PLLDIV) == RCC_CFGR_PLLDIV_2, "PLLDIV /2");
    CHECK((cfgr & RCC_CFGR_PLLSRC) == RCC_CFGR_PLLSRC_HSI16, "PLLSRC HSI16");
    CHECK((cfgr & (RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2)) == 0u, "HPRE/PPRE undivided");
    CHECK(!(m.rcc.CR & RCC_CR_HSI16DIVEN), "HSI16 undivided");
    CHECK(m.rcc.CR & RCC_CR_MSION, "MSI left as Bank 1 left it");
    CHECK((m.pwr.CR & PWR_CR_VOS) == PWR_CR_VOS_RANGE1, "VOS range 1");
    CHECK(m.pwr.CR & PWR_CR_DBP, "other PWR_CR bits kept");
    CHECK((m.flash.ACR & (FLASH_ACR_LATENCY | FLASH_ACR_PRFTEN)) == (FLASH_ACR_LATENCY | FLASH_ACR_PRFTEN),
          "LATENCY 1 + PRFTEN");
    CHECK(m.flash.ACR & FLASH_ACR_PRE_READ, "other FLASH_ACR bits kept");
    CHECK(m.rcc.CRRCR & RCC_CRRCR_HSI48ON, "HSI48ON");
    CHECK(m.rcc.CCIPR & RCC_CCIPR_HSI48SEL, "HSI48SEL");
    CHECK(m.syscfg.CFGR3 & SYSCFG_CFGR3_ENREF_HSI48, "ENREF_HSI48");
    CHECK((m.rcc.APB1ENR & (RCC_APB1ENR_CRSEN | RCC_APB1ENR_USBEN | RCC_APB1ENR_PWREN)) ==
              (RCC_APB1ENR_CRSEN | RCC_APB1ENR_USBEN | RCC_APB1ENR_PWREN), "CRS, USB, PWR clocks");
    CHECK(m.crs.CFGR == 0x2022BB7Fu, "CRS_CFGR = 0x%08X, want 0x2022BB7F", m.crs.CFGR);
    CHECK(m.crs.CR == 0x00002060u, "CRS_CR = 0x%08X, want 0x00002060", m.crs.CR);
    CHECK(m.nvic_ipr[7] == 0x80C0C0C0u, "USB priority byte 0x80 (IPR7 = 0x%08X)", m.nvic_ipr[7]);
    CHECK(m.nvic_iser == 0u, "USB IRQ not enabled by the clock setup");
    CHECK(platform_core_clock_hz == 32000000u, "core clock value");
}

/* ---- SW6 end to end on the register model -------------------------------------------------------- */

static void sw6_model_reset(bool pc4_low)
{
    memset(&m, 0, sizeof m);
    m.rcc.CR = RCC_CR_MSION | RCC_CR_MSIRDY;
    m.rcc.CFGR = RCC_CFGR_SWS_MSI;
    m.rcc.ICSCR = 5u << RCC_ICSCR_MSIRANGE_Pos; /* 2.097 MHz */
    m.gpio[2].MODER = 0xFFFFFFFFu;               /* analog (reset value) */
    m.gpio[2].IDR = pc4_low ? 0u : (1u << 4);
    m.flash.PECR = FLASH_PECR_PELOCK | FLASH_PECR_PRGLOCK;
    m.eeprom[0x360] = 0x01;
    m.eeprom[0x361] = 0x5A;
    for (size_t i = 0; i < FLASH_PAGE_SIZE / 4; i++) {
        m.bank2_page[i] = 0x20005000u + (uint32_t)i;
    }
    systick_cycles = 0;
    flash_sr_hw = flash_sr_published = 0;
    resets = pe_unlocks = prg_unlocks = 0;
    platform_sw6_diag = 0;
}

static void test_sw6_path(void)
{
    /* SW6 OFF: normal boot, nothing written. */
    sw6_model_reset(false);
    if (setjmp(reset_jmp) == 0) {
        platform_sw6_check();
    }
    CHECK(resets == 0, "SW6 off: no reset");
    CHECK(m.eeprom[0x360] == 0x01, "SW6 off: boot flag untouched");
    CHECK(m.bank2_page[0] == 0x20005000u, "SW6 off: vector page untouched");
    CHECK(((m.gpio[2].MODER >> 8) & 3u) == GPIO_MODE_INPUT && ((m.gpio[2].PUPDR >> 8) & 3u) == GPIO_PULL_UP,
          "PC4 input with pull-up");
    CHECK((m.rcc.IOPENR & (RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOCEN)) == (RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOCEN),
          "GPIOA/GPIOC clocks");
    uint64_t one_sample_us = systick_cycles * 1000000u / 2097152u;
    CHECK(one_sample_us >= 1000u + 2000u, "settle + first spacing took %llu us", (unsigned long long)one_sample_us);
    CHECK(m.systick.CSR == 0u, "SysTick stopped after the debounce");

    /* SW6 ON: boot flag byte cleared, vector page erased, locks back, reset. */
    sw6_model_reset(true);
    if (setjmp(reset_jmp) == 0) {
        platform_sw6_check();
        CHECK(0, "SW6 on: platform_sw6_check returned");
    }
    uint64_t us = systick_cycles * 1000000u / 2097152u;
    CHECK(us >= 1000u + 20000u, "SW6 debounce took %llu us, want >= 21 ms", (unsigned long long)us);
    CHECK(resets == 1, "SW6 on: one system reset");
    CHECK(m.eeprom[0x360] == 0x00, "boot flag byte 0x0360 cleared");
    CHECK(m.eeprom[0x361] == 0x5A, "only the byte is written");
    bool zero = true;
    for (size_t i = 0; i < FLASH_PAGE_SIZE / 4; i++) {
        zero = zero && m.bank2_page[i] == 0u;
    }
    CHECK(zero, "page 0x08010000-0x0801007F reads 0");
    CHECK((m.flash.PECR & (FLASH_PECR_PELOCK | FLASH_PECR_PRGLOCK)) == (FLASH_PECR_PELOCK | FLASH_PECR_PRGLOCK),
          "PELOCK and PRGLOCK set at the end");
    CHECK(!(m.flash.PECR & (FLASH_PECR_ERASE | FLASH_PECR_PROG)), "ERASE and PROG clear");
    CHECK(prg_unlocks == 1, "program memory unlocked once");
    CHECK(primask == 1, "interrupts masked");
    CHECK(platform_sw6_diag == 0u, "no erase error recorded (diag 0x%08X)", platform_sw6_diag);
}

int main(void)
{
    test_sw6_logic();
    test_hclk();
    test_clock_tree();
    test_sw6_path();
    printf("host platform tests: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
