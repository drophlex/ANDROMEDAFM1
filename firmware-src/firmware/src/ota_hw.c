/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* The firmware side of ota.c (FELUCCA_OTA): clock and watchdog, erases and writes only inside the
 * OTA area, the progress screen, the commit (record into RAM, core reset). The host test
 * (ota_test.c) provides its own. */
#include "install_screen.h"                          /* the install screen, as the update loader shows it */
static uint32_t ota_now_ms(void) { return fm1_ms; }
static void ota_idle(void)
{
    fm1_wdt_feed();
    is_tick(fm1_ms);
}
static int ota_in_area(uint32_t off, uint32_t n) { return FL_IN(off, n, OTA_AREA, OTA_AREA + OTA_AREA_LEN); }
static int ota_erase(uint32_t off)
{
    uint32_t took;
    if (!ota_in_area(off, 0x1000u) || (off & 0xFFFu))
        return -8;
    audio_silence();
    return fl_erase4k(off, &took);
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!ota_in_area(off, n))
        return -8;
    return fl_write(off, p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n) { return st_read(off, p, n); }
static void ota_show(uint32_t step, int32_t code)
{
    uint32_t t;
    if (step < 9u) {                                    /* 1..4 checking and staging, 5 restarting */
        if (!is_s.on)
            is_begin(fm1_ms);
        is_state(step == 5u ? IS_DONE : IS_CHECK, step == 5u ? 100u : 0u, 0);
        is_tick(fm1_ms);
        return;
    }
    if (!is_s.on)
        is_begin(fm1_ms);
    is_state(IS_FAIL, 0, code == 1 ? 0 : code);       /* (1: a dry run, a developer build only) */
    for (t = fm1_ms; fm1_ms - t < 1500u;) {
        fm1_wdt_feed();
        is_tick(fm1_ms);
    }
    is_s.on = 0;                                        /* back to the firmware's own screen */
    lcd_fill(0, 0, 240, 240, T_BG);
}
static void ota_commit(const uint8_t *parm)
{
    bootguard.pending = 0;                              /* intentional reset */
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);                             /* record into RAM, core reset (fm1_sys.h) */
}
