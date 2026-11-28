#include "stm32f205xx.h"
#include "fetoff_test.h"
#include "bq_dm.h"
#include "clock.h"
#include "bms_config_generated.h"

volatile uint32_t g_fetoff_req;
volatile fetoff_res_t g_fetoff_res;

#define PC1 (1UL << 1)
#define PC2 (1UL << 2)

static uint32_t ms_since(uint32_t start) { return (DWT->CYCCNT - start) / (SystemCoreClock / 1000UL); }

static void set_pins(uint32_t out, uint32_t d_hi, uint32_t c_hi)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOCEN; (void)RCC->AHB1ENR;
    if (out) {
        /* latch first, then switch to output: no glitch to the wrong level */
        GPIOC->BSRR = (d_hi ? PC1 : (PC1 << 16)) | (c_hi ? PC2 : (PC2 << 16));
        GPIOC->OTYPER &= ~(PC1 | PC2);
        GPIOC->PUPDR  &= ~((3UL << 2) | (3UL << 4));
        GPIOC->MODER   = (GPIOC->MODER & ~((3UL << 2) | (3UL << 4))) | (1UL << 2) | (1UL << 4);
    } else {
        GPIOC->MODER  &= ~((3UL << 2) | (3UL << 4));                 /* back to inputs */
    }
}

void fetoff_test_service(void)
{
    uint32_t req = g_fetoff_req;

    if ((req & 0xFFFFFF00UL) == FETOFF_PIN_MAGIC) {
        uint16_t before = 0xFFFF, now = 0xFFFF;
        uint32_t t0, polls = 0;
        g_fetoff_req = 0;
        g_fetoff_res.done = 0; g_fetoff_res.last_req = req;
        if (!bq_read_direct(0x7F, 1, &before)) { before = 0xFFFF; }
        set_pins((req >> 4) & 1UL, req & 1UL, (req >> 1) & 1UL);
        t0 = DWT->CYCCNT;
        g_fetoff_res.change_ms = 0xFFFFFFFFUL;
        while (ms_since(t0) < 1000UL) {
            polls++;
            if (bq_read_direct(0x7F, 1, &now) && before != 0xFFFF && now != before) { g_fetoff_res.change_ms = ms_since(t0); break; }
        }
        g_fetoff_res.fet_before = before; g_fetoff_res.fet_after = now; g_fetoff_res.polls = polls;
        g_fetoff_res.pc_mode = GPIOC->MODER & ((3UL << 2) | (3UL << 4));
        g_fetoff_res.pc_idr  = GPIOC->IDR & (PC1 | PC2);
        g_fetoff_res.done = 1;
        return;
    }

    if ((req & 0xFFFFFF00UL) == FETOFF_CFG_MAGIC) {
        /* Retired 2026-11-28: CFETOFF/DFETOFF Pin Config is now owned by config/bms_settings.csv (0x12, fail-safe pull-up).
         * Writing 0x00/0x02 here would silently remove the fail-safe, so this request is refused. */
        g_fetoff_req = 0;
        g_fetoff_res.last_req = req; g_fetoff_res.cfg_result = 5; g_fetoff_res.done = 1;
    }
}

/* Boot behaviour of the FETOFF lines - selected by fet_boot_policy in config/bms_options.csv.
 * The BQ side has a weak pull-up on both pins (Pin Config 0x12): whenever the MCU is unpowered, in reset, or these pins are inputs,
 * the lines float HIGH and the BQ turns the FETs OFF (fail-safe).
 *   policy 1 (RESUME, default): drive both lines LOW immediately -> the BQ restores its previous FET state on its own.
 *   policy 0 (STAY OFF):       drive both lines HIGH (FETs held off) now; fetoff_boot_finish() sends ALL_FETS_OFF once I2C is up and only
 *                              then drives the lines LOW, so the FETs stay off until a host turns them on.
 * fetoff_lines_init() is called first thing in main(); fetoff_boot_finish() after the clock and I2C are running. */
volatile uint32_t g_fet_boot_policy = BMS_CFG_FET_BOOT_POLICY;
volatile uint32_t g_fet_boot_result;     /* 1 = resumed, 2 = ALL_FETS_OFF sent + lines released, 3 = ALL_FETS_OFF failed (lines released anyway) */

void fetoff_lines_init(void)
{
    g_fet_boot_policy = BMS_CFG_FET_BOOT_POLICY;    /* readable over SWD: which policy this build uses */
    if (BMS_CFG_FET_BOOT_POLICY == 0U) { set_pins(1UL, 1UL, 1UL); }   /* hold both FETs off */
    else                               { set_pins(1UL, 0UL, 0UL); }   /* allow the BQ to resume */
}

void fetoff_boot_finish(void)
{
    if (BMS_CFG_FET_BOOT_POLICY == 0U) {
        int ok = bq_send_subcmd(0x0095);          /* ALL_FETS_OFF: the BQ will not re-enable the FETs when the lines are released */
        delay_ms(20);
        set_pins(1UL, 0UL, 0UL);
        g_fet_boot_result = ok ? 2U : 3U;
    } else {
        g_fet_boot_result = 1U;
    }
}
