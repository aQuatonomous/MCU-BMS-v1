#ifndef FETOFF_TEST_H
#define FETOFF_TEST_H

#include <stdint.h>

/* Experiment support for the BQ76952 CFETOFF / DFETOFF pins, driven by the MCU (owner request 2026-11-28).
 *   PC1 = MCUDFETOFF -> BQ DFETOFF pin (disables DSG + PDSG when asserted)
 *   PC2 = MCUCFETOFF -> BQ CFETOFF pin (disables CHG + PCHG when asserted)
 * Manual SLUUBY2B 6.5 / Tables 13-6, 13-7. With Pin Config = 0x02 the pins are active-HIGH: high = FET off.
 *
 * g_fetoff_req = FETOFF_PIN_MAGIC | (out << 4) | (cfetoff_hi << 1) | dfetoff_hi
 *     out = 1: PC1/PC2 become push-pull outputs at the given levels (output latch set BEFORE switching the mode)
 *     out = 0: PC1/PC2 go back to inputs -> the BQ weak pull-up asserts both lines -> CHG and DSG go OFF (fail-safe path)
 *   After changing the levels the MCU polls BQ FET Status (0x7F) for up to 1 s and records how long it took to change.
 * FETOFF_CFG_MAGIC (Pin Config writes) is RETIRED: the Pin Configs are set by config/bms_settings.csv (0x12 = function + fail-safe pull-up). */
#define FETOFF_PIN_MAGIC  0xFE7E0D00UL
#define FETOFF_CFG_MAGIC  0xFE7E0E00UL

typedef struct {
    uint32_t done;
    uint32_t last_req;
    uint32_t pc_mode;        /* GPIOC MODER bits for PC1 (bits 3:2) and PC2 (bits 5:4) after the request */
    uint32_t pc_idr;         /* PC1 / PC2 pin levels read back (bit1 = PC1, bit2 = PC2)                 */
    uint32_t fet_before;     /* BQ FET Status just before the pin change (0xFFFF = unreadable)           */
    uint32_t fet_after;      /* BQ FET Status when it changed, or after 1 s if it did not                */
    uint32_t change_ms;      /* ms from the pin change to the first different FET Status (0xFFFFFFFF = no change in 1 s) */
    uint32_t polls;
    uint32_t cfg_result;     /* 0 = ok, 1 = refused (FET on), 2 = BQ did not enter CONFIG_UPDATE, 3 = write failed, 4 = read-back mismatch, 5 = refused: retired */
    uint32_t cfg_readback;   /* (DFETOFF << 8) | CFETOFF as read back                                   */
} fetoff_res_t;

extern volatile uint32_t g_fetoff_req;
extern volatile fetoff_res_t g_fetoff_res;

void fetoff_lines_init(void);     /* first thing in main(): sets PC1/PC2 per fet_boot_policy (config/bms_options.csv) */
void fetoff_boot_finish(void);    /* after clock + I2C: completes the boot policy (policy 0 sends ALL_FETS_OFF) */
extern volatile uint32_t g_fet_boot_policy, g_fet_boot_result;
void fetoff_test_service(void);

#endif /* FETOFF_TEST_H */
