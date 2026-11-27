/* bada-tide, keyboard side: see ikarosu_tide.c and docs/tide.md. */
#ifndef IKAROSU_TIDE_H
#define IKAROSU_TIDE_H

#include <stdint.h>

#define TIDE_MAJOR 1
#define TIDE_MINOR 0
#define TIDE_FEATURES 0x00 /* bit 0 keys, bit 1 tap-hold, bit 2 indicator, bit 3 layer: none yet */
#define TIDE_LEASE_MS 3000U

/* Handles one vendor request if it is a tide command (AA AA F1 ...): fills a 64-byte reply, returns 1. */
int ikarosu_tide_handle(const uint8_t *req, uint8_t *reply, uint32_t now_ms);
/* 1 while a harness holds the lease. */
int ikarosu_tide_active(uint32_t now_ms);
/* The harness's last state (reset to muhenkan / no profile / caps off when the lease ends). */
void ikarosu_tide_state(uint32_t now_ms, uint8_t *mode, uint8_t *profile, uint8_t *caps);

#endif
