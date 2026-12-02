/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Polaris Sound Lab */
/* The install screen: green code rain (Matrix style) behind a box that says what the update is doing
 * (INSTALLING / INSTALANDO, the step, a percentage bar), so the FM-1 shows movement from the moment the
 * installer starts until the new firmware boots.
 *
 * Used by the update loader (firmware/loader/loader.c: interrupts off, USB polled) and by the running
 * firmware's update entry (src/ota_hw.c: step 1). Needs lcd.c (lcd_fill, lcd_blit, lcd_sync).
 * Every call does a little work and returns (one rain column, < 1 ms), so USB keeps being polled.
 * Nothing here touches the flash.
 *
 *   is_begin(now_ms)          take over the screen (clears it, draws the box)
 *   is_state(st, pct, code)   IS_WAIT, IS_CHECK, IS_WRITE (pct 0..100), IS_DONE, IS_FAIL (code)
 *   is_tick(now_ms)           animate: call it as often as you like */
#include <stdint.h>

enum { IS_WAIT, IS_CHECK, IS_WRITE, IS_DONE, IS_FAIL };

#define IS_CW 8u                         /* rain cell: 8 x 10 px, 30 x 24 cells */
#define IS_CH 10u
#define IS_COLS 30u
#define IS_ROWS 24u
#define IS_BOX_R0 7u                     /* the box covers rows 7..17 (y 70..179) */
#define IS_BOX_R1 17u
#define IS_BOX_X 16u
#define IS_BOX_Y 72u
#define IS_BOX_W 208u
#define IS_BOX_H 98u

/* RGB565, byte-swapped for lcd_blit (the panel takes big-endian pixels) */
#define IS_SW(c) ((uint16_t)((((c) >> 8) & 0xFFu) | (((c) & 0xFFu) << 8)))
#define IS_HEAD 0xDFFBu                  /* pale green-white */
#define IS_GREEN 0x07E0u
#define IS_MID 0x04A0u
#define IS_DIM 0x0220u
#define IS_BG 0x0000u
#define IS_TEXT 0xFFFFu

/* 5x7 font, column bytes, bit 0 = top row */
static const char IS_CHARS[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ%-./:!,";
static const uint8_t IS_FONT[][5] = {
    {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},
    {0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},
    {0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},
    {0x3E,0x41,0x41,0x41,0x3E},{0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},
    {0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},
    {0x23,0x13,0x08,0x64,0x62},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
    {0x00,0x36,0x36,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x50,0x30,0x00,0x00},
};
#define IS_NGLYPH (sizeof IS_FONT / sizeof IS_FONT[0])

static struct {
    uint32_t rnd, last, next_col, lang_ms, anim_ms, lang, block;
    uint8_t head[IS_COLS], len[IS_COLS], speed[IS_COLS], wait[IS_COLS];
    uint8_t glyph[IS_COLS][IS_ROWS];     /* bit 7: mirrored */
    uint8_t st, pct, on, dirty;
    int16_t code;
    uint16_t cell[IS_CW * IS_CH];
    uint16_t big[12u * 16u];
} is_s;

static uint32_t is_rand(void)
{
    is_s.rnd ^= is_s.rnd << 13;
    is_s.rnd ^= is_s.rnd >> 17;
    is_s.rnd ^= is_s.rnd << 5;
    return is_s.rnd;
}

static int is_index(char c)
{
    uint32_t i;
    for (i = 0; IS_CHARS[i]; i++)
        if (IS_CHARS[i] == c)
            return (int)i;
    return -1;
}

/* one rain cell at (col, row): glyph g in colour c (IS_BG: erase) */
static void is_cell(uint32_t col, uint32_t row, uint32_t g, uint16_t c)
{
    uint32_t x, y, k = g & 0x7Fu, mir = g & 0x80u;
    uint16_t fg = IS_SW(c), bg = IS_SW(IS_BG);
    lcd_sync();                                           /* the last transfer may still read is_s.cell */
    for (y = 0; y < IS_CH; y++)
        for (x = 0; x < IS_CW; x++) {
            uint32_t fx = x - 1u, on = 0;
            if (c != IS_BG && x >= 1u && x <= 5u && y >= 1u && y <= 7u)
                on = (IS_FONT[k % IS_NGLYPH][mir ? 4u - fx : fx] >> (y - 1u)) & 1u;
            is_s.cell[y * IS_CW + x] = on ? fg : bg;
        }
    lcd_blit(col * IS_CW, row * IS_CH, IS_CW, IS_CH, is_s.cell);
    lcd_sync();
}

/* text in the box: scale 1 or 2, centred on x = 120 */
static void is_text(uint32_t y, const char *s, uint32_t scale, uint16_t c)
{
    uint32_t n = 0, x0, i, cx, cy, w = 6u * scale, h = 8u * scale;
    uint16_t fg = IS_SW(c), bg = IS_SW(IS_BG);
    while (s[n])
        n++;
    x0 = 120u - (n * w) / 2u;
    for (i = 0; i < n; i++) {
        int k = is_index(s[i]);
        lcd_sync();
        for (cy = 0; cy < h; cy++)
            for (cx = 0; cx < w; cx++) {
                uint32_t fx = cx / scale, fy = cy / scale, on = 0;
                if (k >= 0 && fx < 5u && fy < 7u)
                    on = (IS_FONT[k][fx] >> fy) & 1u;
                is_s.big[cy * w + cx] = on ? fg : bg;
            }
        lcd_blit(x0 + i * w, y, w, h, is_s.big);
        lcd_sync();
    }
}

static void is_num(char *b, uint32_t v)                  /* 0..999 */
{
    uint32_t k = 0;
    if (v >= 100u)
        b[k++] = (char)('0' + v / 100u);
    if (v >= 10u)
        b[k++] = (char)('0' + v / 10u % 10u);
    b[k++] = (char)('0' + v % 10u);
    b[k] = 0;
}

static void is_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while ((*d++ = *s++) != 0)
        ;
}

static void is_bar(void)          /* filled while writing; a moving block before */
{
    uint32_t w;
    lcd_fill(IS_BOX_X + 16u, IS_BOX_Y + 46u, IS_BOX_W - 32u, 10u, IS_DIM);
    lcd_fill(IS_BOX_X + 18u, IS_BOX_Y + 48u, IS_BOX_W - 36u, 6u, IS_BG);
    if (is_s.st == IS_WRITE || is_s.st == IS_DONE) {
        w = (IS_BOX_W - 36u) * (is_s.st == IS_DONE ? 100u : is_s.pct) / 100u;
        if (w)
            lcd_fill(IS_BOX_X + 18u, IS_BOX_Y + 48u, w, 6u, IS_GREEN);
    } else if (is_s.st != IS_FAIL) {
        w = IS_BOX_W - 36u - 40u;
        lcd_fill(IS_BOX_X + 18u + (is_s.block * 4u) % w, IS_BOX_Y + 48u, 40u, 6u, IS_GREEN);
    }
}

static void is_panel(void)
{
    static const char *const EN[] = {"WAITING FOR USB", "CHECKING", "WRITING", "RESTARTING", "ERROR"};
    static const char *const ES[] = {"ESPERANDO USB", "VERIFICANDO", "ESCRIBIENDO", "REINICIANDO", "ERROR"};
    char b[32];
    b[0] = 0;
    is_text(IS_BOX_Y + 6u, is_s.lang ? "INSTALANDO" : "INSTALLING", 2, IS_TEXT);
    is_cat(b, (is_s.lang ? ES : EN)[is_s.st]);
    if (is_s.st == IS_WRITE) {
        char n[4];
        is_num(n, is_s.pct);
        is_cat(b, " ");
        is_cat(b, n);
        is_cat(b, "%");
    } else if (is_s.st == IS_FAIL) {
        char n[4];
        is_num(n, (uint32_t)(is_s.code < 0 ? -is_s.code : is_s.code));
        is_cat(b, " -");
        is_cat(b, n);
    }
    lcd_fill(IS_BOX_X + 4u, IS_BOX_Y + 30u, IS_BOX_W - 8u, 8u, IS_BG);
    is_text(IS_BOX_Y + 30u, b, 1, IS_GREEN);
    is_bar();
    lcd_fill(IS_BOX_X + 4u, IS_BOX_Y + 64u, IS_BOX_W - 8u, 8u, IS_BG);
    is_text(IS_BOX_Y + 64u, is_s.st == IS_FAIL ? (is_s.lang ? "CONECTA Y PRESIONA INSTALAR" : "REPLUG, PRESS INSTALL")
                                             : (is_s.lang ? "NO DESCONECTES EL USB" : "DO NOT UNPLUG USB"), 1, IS_MID);
    is_text(IS_BOX_Y + 82u, "WWW.POLARISSOUNDLAB.COM", 1, IS_TEXT);
}

static void is_begin(uint32_t now)
{
    uint32_t c, r;
    is_s.rnd = now * 2654435761u + 0x9E3779B9u;
    if (!is_s.rnd)
        is_s.rnd = 1;
    is_s.last = now;
    is_s.lang_ms = now;
    is_s.anim_ms = now;
    is_s.next_col = 0;
    for (c = 0; c < IS_COLS; c++) {
        is_s.head[c] = (uint8_t)(is_rand() % IS_ROWS);
        is_s.len[c] = (uint8_t)(5u + is_rand() % 10u);
        is_s.speed[c] = (uint8_t)(1u + is_rand() % 3u);
        is_s.wait[c] = (uint8_t)(is_rand() % 4u);
        for (r = 0; r < IS_ROWS; r++)
            is_s.glyph[c][r] = (uint8_t)((is_rand() % IS_NGLYPH) | (is_rand() & 0x80u));
    }
    lcd_fill(0, 0, 240, 240, IS_BG);
    lcd_fill(IS_BOX_X - 2u, IS_BOX_Y - 2u, IS_BOX_W + 4u, IS_BOX_H + 4u, IS_GREEN);
    lcd_fill(IS_BOX_X, IS_BOX_Y, IS_BOX_W, IS_BOX_H, IS_BG);
    is_s.on = 1;
    is_panel();
}

static void is_state(uint32_t st, uint32_t pct, int32_t code)
{
    if (pct > 100u)
        pct = 100u;
    if (is_s.st != st || is_s.pct != pct || is_s.code != code)
        is_s.dirty = 1;
    is_s.st = (uint8_t)st;
    is_s.pct = (uint8_t)pct;
    is_s.code = (int16_t)code;
}

static int is_in_box(uint32_t row) { return row >= IS_BOX_R0 && row <= IS_BOX_R1; }

static void is_put(uint32_t c, int32_t row, uint32_t g, uint16_t colour)
{
    if (row >= 0 && row < (int32_t)IS_ROWS && !is_in_box((uint32_t)row))
        is_cell(c, (uint32_t)row, g, colour);
}

/* one column: its head moves down one row every `speed` sweeps; behind it the trail fades and ends */
static void is_column(uint32_t c)
{
    int32_t h = is_s.head[c];
    if (is_s.wait[c]) {
        is_s.wait[c]--;
        return;
    }
    is_s.wait[c] = (uint8_t)(is_s.speed[c] - 1u);
    if (is_rand() % 5u == 0u) {                          /* a glyph in the trail changes now and then */
        int32_t r = h - 1 - (int32_t)(is_rand() % 4u);
        if (r >= 0 && r < (int32_t)IS_ROWS) {
            is_s.glyph[c][r] = (uint8_t)((is_rand() % IS_NGLYPH) | (is_rand() & 0x80u));
            is_put(c, r, is_s.glyph[c][r], IS_GREEN);
        }
    }
    if (h < (int32_t)IS_ROWS)
        is_put(c, h, is_s.glyph[c][h], IS_GREEN);          /* the old head joins the trail */
    if (h - 3 >= 0 && h - 3 < (int32_t)IS_ROWS)
        is_put(c, h - 3, is_s.glyph[c][h - 3], IS_MID);    /* further back: dimmer */
    if (h - (int32_t)is_s.len[c] >= 0)
        is_put(c, h - (int32_t)is_s.len[c], 0, IS_BG);     /* the tail end */
    h++;
    if (h >= (int32_t)(IS_ROWS + is_s.len[c])) {           /* gone off the bottom: again from the top */
        h = 0;
        is_s.len[c] = (uint8_t)(5u + is_rand() % 10u);
        is_s.speed[c] = (uint8_t)(1u + is_rand() % 3u);
        is_s.wait[c] = (uint8_t)(is_rand() % 8u);
    }
    is_s.head[c] = (uint8_t)h;
    if (h < (int32_t)IS_ROWS)
        is_put(c, h, is_s.glyph[c][h], IS_HEAD);
}

static void is_tick(uint32_t now)
{
    if (!is_s.on)
        return;
#ifdef IS_LCD_FAILED
    if (IS_LCD_FAILED()) {                               /* the panel does not answer: no screen, the update goes on */
        is_s.on = 0;
        return;
    }
#endif
    if (now - is_s.lang_ms >= 2500u) {                     /* English and Spanish take turns */
        is_s.lang_ms = now;
        is_s.lang ^= 1u;
        is_s.dirty = 1;
    }
    if (is_s.st != IS_WRITE && is_s.st != IS_FAIL && is_s.st != IS_DONE && now - is_s.anim_ms >= 40u) {
        is_s.anim_ms = now;                                /* the moving block while there is no percentage */
        is_s.block++;
        is_bar();
    }
    if (is_s.dirty) {
        is_s.dirty = 0;
        is_panel();
    }
    if (now - is_s.last < 4u)                              /* one column every 4 ms: a sweep in 120 ms */
        return;
    is_s.last = now;
    is_column(is_s.next_col);
    is_s.next_col = (is_s.next_col + 1u) % IS_COLS;
}
