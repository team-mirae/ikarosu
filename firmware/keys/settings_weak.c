/*
 * Weak stubs for keys/settings_needs.h. When firmware/scan's settings record is in the build, they read its live
 * copy (g_settings, loaded at boot); without it they return the record's defaults (eeprom.md, Load).
 *
 * SPDX-License-Identifier: MIT
 */
#include "settings_needs.h"

#if __has_include("settings_record.h")
#include "settings_record.h"
extern settings_t g_settings __attribute__((weak)); /* NULL when the scan module isn't linked */
#define HAVE_RECORD 1
#endif

__attribute__((weak)) uint8_t settings_led_mode(unsigned led)
{
#ifdef HAVE_RECORD
    if (&g_settings != 0 && led < 2u && g_settings.led_mode[led] <= 4u) {
        return g_settings.led_mode[led];
    }
#endif
    return led == 0u ? 2u : 3u;
}

__attribute__((weak)) bool settings_power_saving(void)
{
#ifdef HAVE_RECORD
    if (&g_settings != 0) {
        return g_settings.power_saving;
    }
#endif
    return true;
}

__attribute__((weak)) bool settings_save_service(uint32_t now_ms)
{
    (void)now_ms;
    return false;
}
