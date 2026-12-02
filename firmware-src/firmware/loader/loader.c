/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Felucca update loader (device side). Runs from RAM, started by the SPL from
 * an update record, with interrupts off: USB is polled from the main loop.
 * It is a USB-MIDI device "Felucca Update" (1209:0002) that answers the
 * M-UPGRADE update protocol as "ota-FM-1_900" (hosts look for "ota-"), and
 * writes the app area only (ldr_core.c). The UBOOT soft key works here too.
 * Single compilation unit. */
#include <stdint.h>
#define FELUCCA_LOADER 1
#define FELUCCA_CDC 0
#define FELUCCA_OTA 1
#define FELUCCA_OTA_DRYRUN 0
#define FELUCCA_USB_PID 0x0002
#define FELUCCA_ID "ota-FM-1_900"
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#include "fm1_time.h"
#include "fm1_sys.h"
/* the loader may write the app area and erase update records; never the head, nor Felucca's store
 * [0x97000, 0xE0000) (user data, never a record: ldr_core.c) */
#define FL_RANGE_OK(off, n) (FL_IN(off, n, 0x4000u, 0x97000u) || FL_IN(off, n, 0xE0000u, 0xFC000u))
#include "fm1_flash.h"
#include "../bsp/chip/libc.c"
#include "../bsp/chip/usb.c"
/* the install screen (Matrix rain + INSTALLING / percentage): src/install_screen.h on src/lcd.c */
#include "fm1_lcd_hw.h"
#include "lcd.c"
#define IS_LCD_FAILED() (fm1_lcd_timeouts != 0u)
#include "install_screen.h"

static uint32_t ldr_ms(void)   /* monotonic ms; survives the TIMER4 wrap (178.9 s) */
{
    static uint32_t last, acc, ms;
    uint32_t now = fm1_ticks();
    acc += now - last;
    last = now;
    ms += acc / (1000u * FM1_TICKS_PER_US);
    acc %= 1000u * FM1_TICKS_PER_US;
    return ms;
}

static void ldr_poll(void)                          /* USB at ~2 kHz, watchdog, the install screen */
{
    static uint32_t last;
    uint32_t now = fm1_ticks();
    fm1_wdt_feed();
    if (now - last >= 500u * FM1_TICKS_PER_US) {
        last = now;
        usb_poll();
        is_tick(ldr_ms());                          /* < 1 ms of drawing, then back to USB */
    }
}

/* the panel as the app left it (or asleep: SCREEN OFF), without SWRESET: wake it, set the pixel format the
 * screen code needs, then the install screen. A panel that does not answer turns the screen off (is_tick). */
static void ldr_screen_begin(void)
{
    static const uint8_t SEQ[] = {0x3A, 1, 0x55, 0x36, 1, 0x00, 0x21, 0, 0x13, 0, 0x29, 0};
    uint32_t r, x;
    fm1_lcd_hw_init();
    fm1_lcd_timeouts = 0;
    lcd_cmd(0x11);                                  /* SLPOUT */
    fm1_wdt_feed();
    fm1_delay_ms(120);
    for (r = 0; r < sizeof SEQ; r += 2u + SEQ[r + 1u]) {
        lcd_cmd(SEQ[r]);
        for (x = 0; x < SEQ[r + 1u]; x++)
            lcd_small[x] = SEQ[r + 2u + x];
        if (SEQ[r + 1u])
            lcd_data(lcd_small, SEQ[r + 1u]);
    }
    lcd_sync();
    fm1_wdt_feed();
    if (fm1_lcd_timeouts)
        return;                                     /* no panel: the update goes on without a screen */
    is_begin(ldr_ms());
    is_state(IS_WAIT, 0, 0);
}

/* ---- ota.c hooks (the SysEx frame hooks are in usb.c) ---- */
static uint32_t ota_now_ms(void) { return ldr_ms(); }
static void ota_idle(void) { ldr_poll(); }
/* step-1 hooks of ota.c: not used by the loader */
static int ota_erase(uint32_t off) { (void)off; return -1; }
static int ota_prog(uint32_t off, const void *p, uint32_t n) { (void)off; (void)p; (void)n; return -1; }
static int ota_fread(uint32_t off, void *p, uint32_t n) { return fl_read_ram(off, p, n); }
static void ota_show(uint32_t step, int32_t code) { (void)step; (void)code; }
static void ota_commit(const uint8_t *parm) { (void)parm; }
#include "../bsp/chip/ota.c"

/* ---- ldr_core.c hooks: interrupts are off for the whole loader ---- */
static int ldr_fread(uint32_t off, void *p, uint32_t n) { return fl_read_ram(off, p, n); }
static int ldr_erase(uint32_t off)
{
    uint32_t took;
    return fl_erase4k_ram(off, &took);
}
static int ldr_prog(uint32_t off, const void *p, uint32_t n)
{
    uint32_t took;
    return fl_prog_ram(off, p, n, &took);
}
static void ldr_record_clear(void)
{
    fm1_updata_parm_clear();                        /* CRC 0: the SPL ignores it on a warm reset */
}
static void ldr_progress(uint32_t done, uint32_t total)
{
    is_state(IS_WRITE, total ? done * 100u / total : 0u, 0);
    ldr_poll();
}
#include "ldr_core.c"

extern uint32_t _bss_start[], _bss_end[];

void ldr_main(void)
{
    fm1_wdt_arm(0x0D);                              /* ~8 s, fed by ldr_poll */
    fm1_time_init();
    ldr_screen_begin();
    usb_start();
    for (;;) {
        ldr_poll();
        usb_retry(ldr_ms());
        if (usb.uboot_req) {                        /* soft key: mask-ROM UBOOT, as in Felucca */
            usb_detach();
            fm1_delay_ms(30);
            fm1_enter_uboot();
        }
        ota_service();                              /* handshake */
        if (usb.ota_req) {
            int rc;
            usb.ota_req = 0;
            is_state(IS_CHECK, 0, 0);
            rc = ldr_session();
            if (rc != 0)
                is_state(IS_FAIL, 0, rc);           /* the host may try again: the loader stays */
            if (rc == 0) {
                uint32_t t;
                is_state(IS_DONE, 100, 0);
                for (t = ldr_ms(); ldr_ms() - t < 300u;)
                    ldr_poll();                     /* the "success" reply leaves, the screen says RESTARTING */
                usb_detach();
                fm1_delay_ms(30);
                fm1_core_reset();                   /* the SPL boots the new app */
            }
        }
    }
}

void ldr_cstart(void)
{
    uint32_t *p;
    ldr_record_clear();                             /* first thing: a crash below cannot loop through a
                                                     * warm reset; resume after power loss uses the flash record */
    for (p = _bss_start; p < _bss_end; p++)
        *p = 0;
    ldr_main();
}
