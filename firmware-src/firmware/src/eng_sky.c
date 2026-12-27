/* SPDX-License-Identifier: GPL-3.0-only
 * ANDROMEDA's own engine: the sixty sounds of its web and plug-in versions in Felucca's integer terms (Dark Funk Durcal design,
 * Polaris Sound Lab, Merida). A sound is a star (sky_data.h SKY_STAR): what it is made of; the eight values shape it:
 *   LIGHT  how much of the top is heard       COLOR / RES  its partials, or the filter's edge      DRIFT  how much it wanders
 *   AIR    breath, bow and mallet noise       WIDE         detune, beating                         OPEN   the envelope's reach
 *   SUB / RING / GRAIN  an octave below; how long the top rings; how long a grain is
 * Two loops make all of them: up to seven sines whose levels move once a block (struck: they die away in beating pairs;
 * glass: each breathes on its own; bowed: narrow bands of noise; cloud: overlapping grains), and one to three oscillators
 * through a 24 dB low-pass (pads, voices, leads, basses). The tuning is the engine's: cents above the key (SKY_CENTS). */
#include "sky_data.h"
static volatile uint8_t sky_tune, sky_root;                  /* andro.c: the tuning 0..6, the key */
typedef struct {
    uint32_t ph[7], t[7];                                    /* phases; the slow ones: beats, breaths, a grain's place */
    int32_t a[7], e[7];                                      /* levels at the block's end; struck: envelopes q24, bowed: the walk */
    uint32_t inc[7], dt[7];                                  /* cloud: a grain's pitch and pace */
    int32_t air, lp, b1, b2;                                 /* noise: its burst, filters */
    uint32_t rnd, sub, slow;
    uint32_t was;                                            /* the pitch it last had */
    int32_t out;                                             /* a voice taken for another note: blocks left of the old one */
    int32_t bl, bs, tone;                                    /* how open the note is (q15) and its pace; its own shade of light */
    int8_t dr[8];                                            /* each partial's own drift, -127..127 */
} sky_v_t;
typedef struct { sky_v_t v[NVOICE]; } sky_mem_t;
ENG_MEM_FITS("ANDROMEDA", sizeof(sky_mem_t));
static sky_v_t *sky_of(const track_t *t, const voice_t *v) { return &((sky_mem_t *)ENG_MEM((uint32_t)(t - trk) % NPART))->v[(uint32_t)(v - t->v) % NVOICE]; }
static inline uint32_t sky_rnd(sky_v_t *s) { s->rnd = s->rnd * 1664525u + 1013904223u; return s->rnd >> 8; }
static inline int32_t sky_bi(sky_v_t *s) { return (int32_t)(sky_rnd(s) & 0xFFFFu) - 32768; }
static const sky_star_t *sky_star(const track_t *t) { return &SKY_STAR[(uint32_t)t->p[P_E0] % 60u]; }

/* an increment moved by c tenths of a cent (1 cent = 2.367 / 4096) */
static inline uint32_t sky_ct(uint32_t inc, int32_t c) { return inc + (uint32_t)((int32_t)(inc >> 16) * ((c * 3787) / 1000)); }
static int32_t sky_tuning(const voice_t *v)                  /* the note's, tenths of a cent */
{
    uint32_t k = sky_tune % 7u;
    return k ? SKY_CENTS[k][(v->note + 120u - sky_root) % 12u] + SKY_STRETCH[k] * ((int32_t)v->note - 60) * 10 / 12 : 0;
}
static int32_t sky_up(uint32_t set, uint32_t k, int32_t u)   /* the light's share for a partial u (q8 steps from the light), q15 */
{
    int32_t x = clamp((u + SKY_UP[set][k] + (64 << 8)) >> 8, 0, 127);
    return SKY_DARK[x];
}
static void sky_grain(sky_v_t *s, const int16_t *p, uint32_t k, uint32_t inc)
{
    uint32_t r = sky_rnd(s) % (3u + (uint32_t)p[P_E2] * 5u / 127u);   /* COLOR: the grains reach further up */
    int32_t ms = 90 + p[P_E7] * 11;
    s->e[k] = (int32_t)(r > 6u ? 0u : r);
    s->inc[k] = sky_ct((uint32_t)(((uint64_t)inc * SKY_RATIO[20][s->e[k]]) >> 12), (sky_bi(s) * p[P_E5]) / 29950 + 0);
    ms = ms * (int32_t)(614u + sky_rnd(s) % 820u) / 1024;
    s->dt[k] = 0xFFFFFFFFu / ((uint32_t)ms * (FS / 100u) / (CTL * 10u) + 1u);
}
static void sky_note_on(track_t *t, voice_t *v)
{
    const sky_star_t *q = sky_star(t);
    const int16_t *p = t->p;
    sky_v_t *s = sky_of(t, v);
    uint32_t k;
    if (!s->rnd) s->rnd = 0x1234567u + v->age * 7919u;
    for (k = 0; k < 8u; k++) s->dr[k] = (int8_t)(sky_bi(s) >> 8);
    s->slow = sky_rnd(s) << 8;
    /* no two notes of a chord open together: each takes its own time (sustained 0.2 .. 1.9 s, struck 6 .. 26 ms: felt, not metal) */
    if (!v->env_out) s->bl = s->out = 0;
    else if (q->kind != 1u && q->fam < 2u) s->out = 40;     /* (still sounding: the old note goes first, 29 ms, then this one opens) */
    s->bs = q->kind == 1u ? 32767 * 7 / (int32_t)(58u + sky_rnd(s) % 190u) : q->fam >= 2u ? 32767 * 7 / (int32_t)(300u + sky_rnd(s) % 500u) : 32767 / (int32_t)(280u + sky_rnd(s) % 2300u) + 1;
    s->tone = q->kind == 1u ? sky_bi(s) >> 5 : sky_bi(s) >> 4;                 /* +-4 steps, sustained +-8 */
    if (q->kind == 1u) {
        int32_t bq = clamp(p[P_E2] * (115 + v->vel * 192 / 127) * 4 / 5 * 16 / 127, 0, 16 * 256 + 255);
        for (k = 0; k < 6u; k++) {
            int32_t lv = SKY_BR[k][bq >> 8], hv = SKY_BR[k][(bq >> 8) + 1];
            lv += ((hv - lv) * (bq & 255)) >> 8;
            s->e[k] = (int32_t)(((uint32_t)SKY_LV[q->set][k] * (uint32_t)(lv > 65535 ? 65535 : lv)) >> 15) << 8;   /* q23 */
            if (!v->env_out) { s->ph[k] = 0; s->a[k] = 0; }   /* (taken while it rings: from where it is, no click) */
            s->t[k] = 0x80000000u - (k * 0x0C000000u);   /* the pair starts together */
        }
        s->air = (26 + p[P_E4]) * (50 + v->vel * 78 / 127) * 2;
    } else {
        for (k = 0; k < 7u; k++) {
            if (!v->env_out) { s->ph[k] = sky_rnd(s) << 8; s->a[k] = 0; if (q->kind == 3u) s->e[k] = sky_bi(s) << 6; }
            s->t[k] = sky_rnd(s) << 8;
            if (q->kind == 4u) sky_grain(s, p, k, pitch_inc(clamp(v->pitch16 + q->oct * 192, 0, 2047)));
        }
        s->air = 0;
    }
    if (!v->env_out) { v->ph[1] = v->ph[0] + 0x55555555u; v->ph[2] = v->ph[0] + 0x9E3779B9u; s->b1 = s->b2 = s->lp = 0; if (q->fam == 2u) v->ph[0] = q->w1 == 3u ? 0u : q->w1 == 2u ? 0x40000000u : 0x80000000u; v->s[0] = v->s[1] = v->s[4] = v->s[5] = 0; s->sub = 0; }
}
/* the sines: their levels for this block, then each one's 32 samples */
static __attribute__((noinline)) void sky_sines(track_t *t, voice_t *v, const sky_star_t *q, sky_v_t *s, int32_t *acc, uint32_t n, uint32_t inc, int32_t p16, const vmod_t *m)
{
    const int16_t *p = t->p;
    uint32_t k, i, np = q->kind == 1u ? 6u : 7u, set = q->kind == 1u ? q->set : q->kind == 2u ? 10u + q->set : q->kind == 3u ? 16u + q->set : 20u;
    /* a partial's distance above the light, in cutoff steps q8 (C4 = 43.8 steps; the light follows the keys by 0.4) */
    int32_t u = 11213 + ((p16 - 960) * 11) - (p[P_E1] << 8) - m->cutoff - ((m->envq15 * p[P_E6]) >> 8) - s->tone + (q->kind == 1u ? 0 : (32767 - s->bl) / 9), tilt = 9830 + p[P_E2] * 160, lv = 20000, decay = 0;
    if (q->kind == 1u) {                                     /* DEC: how long the first one rings at C4; lower notes ring longer */
        uint32_t ms10 = TIME_MS_X10[p[P_DEC] & 127], f = pitch_inc(clamp(960 - (p16 - 960) * 35 / 100, 0, 2047)) / (pitch_inc(960) >> 8);
        ms10 = ms10 * (f > 1024u ? 1024u : f < 64u ? 64u : f) >> 8;
        decay = (int32_t)(7609u * 1024u / (ms10 + 8u));      /* a block's share, q20 (0.7256 ms) */
    }
    for (k = 0; k < np; k++) {
        uint32_t ph = s->ph[k], pi = (uint32_t)(((uint64_t)inc * SKY_RATIO[set][k]) >> 12);
        int32_t a = s->a[k], b, d;
        if (q->kind == 1u) {                                 /* struck: a slowly beating pair that dies away */
            int32_t damp = 90 + (127 - p[P_E7]) * 383 / 100, r = 256 + (((int32_t)SKY_KD[q->set][k] - 256) * damp >> 8);
            s->e[k] -= (int32_t)(((int64_t)s->e[k] * decay * r) >> 28) + (s->e[k] > 0);
            if (s->e[k] < 0) s->e[k] = 0;
            s->t[k] += (uint32_t)(312000 + p[P_E5] * 13400) * (3u + k) / 3u;
            b = s->e[k] >> 8;
            b -= mulq15(b, (p[P_E5] * 90 + 2600)) - mulq15(mulq15(b, p[P_E5] * 90 + 2600), -sine_i(s->t[k] + 0x40000000u));
            b = b * 3 / 4;
        } else if (q->kind == 2u) {                          /* glass: every partial breathes on its own */
            s->t[k] += (uint32_t)(93500 + 140300 * (int32_t)((k * 5u) % 7u)) * (uint32_t)(64 + p[P_E3] * 231 / 127) >> 7;
            b = mulq15(lv, sky_up(set, k, u));
            b = mulq15(b, k ? 16384 + (sine_i(s->t[k]) >> 1) : 26214 + sine_i(s->t[k]) / 5);
            lv = mulq15(lv, tilt);
            pi = sky_ct(pi, mulq15(sine_i(s->slow * (k + 1u)), s->dr[k] * (15 + p[P_E5] * 90 / 127) / 127));
        } else if (q->kind == 3u) {                          /* bowed: two narrow bands of noise a resonance, and the string */
            if (k == 6u) {
                b = 3600 - p[P_E4] * 14;
            } else {
                int32_t c = 40 + (127 - p[P_E2]) * 3;        /* RES: the bands get narrower and steadier */
                s->e[k] += (int32_t)(((int64_t)((sky_bi(s) << 6) - s->e[k]) * c) >> 12);
                b = (s->e[k] >> 6) * 5 / 2;
                b = mulq15(b, (k < 2u ? 26000 : k < 4u ? 15000 : 8000) * (45 + p[P_E4]) / 128);
                b = mulq15(clamp(b, -32767, 32767), sky_up(set, k, u));
            }
        } else {                                             /* cloud: a grain opens and closes; then another, elsewhere */
            uint32_t was = s->t[k];
            int32_t x, w;
            s->t[k] += s->dt[k];
            if (s->t[k] < was) sky_grain(s, p, k, inc);
            x = (int32_t)(s->t[k] >> 17);
            w = mulq15(x, 32767 - x) * 4;
            w = mulq15(w > 32767 ? 32767 : w, w > 32767 ? 32767 : w);
            b = mulq15(mulq15(w, 11000 - 1300 * (s->e[k] == 4 ? 3 : s->e[k] == 6 ? 4 : s->e[k] & 1)), sky_up(20u, (uint32_t)s->e[k], u));
            pi = s->inc[k];
        }
        if (pi > 0x6C000000u) b = 0;                         /* (above 0.42 of the rate: not heard, not folded) */
        d = ((b - a) * 256) / (int32_t)CTL;
        s->a[k] = b;
        if (!a && !b) { s->ph[k] = ph + pi * n; continue; }
        a *= 256;
        for (i = 0; i < n; i++) {
            acc[i] += (sine_i(ph) * (a >> 8)) >> 15;
            ph += pi;
            a += d;
        }
        s->ph[k] = ph;
    }
    if (q->kind == 1u && s->air > 8) {                       /* the mallet: a breath of noise, 2 ms */
        int32_t lp = s->lp, air = s->air;
        for (i = 0; i < n; i++) { lp += (sky_bi(s) - lp) >> 2; acc[i] += (lp * air) >> 16; }
        s->lp = lp; s->air = air * 3 / 4;
    } else if (q->kind != 1u && p[P_E4] > 3 && q->kind != 4u) {   /* the air round it */
        tsvf_t f;
        int32_t g = p[P_E4] * (q->kind == 3u ? 30 : 50), b1 = s->b1, b2 = s->b2;
        tsvf_coef(&f, clamp(((11213 + (p16 - 960) * 19) + 14 * 256), 0, 100 << 8), 40);
        for (i = 0; i < n; i++) acc[i] += mulq15(analog_tap(&f, 5798, sky_bi(s) >> 2, &b1, &b2, 1), g);
        s->b1 = b1; s->b2 = b2;
    }
}
static inline int32_t sky_wave(uint32_t w, uint32_t ph, uint32_t inc, uint32_t pw)
{
    return w == 0u ? osc_saw(ph, inc) : w == 2u ? osc_tri(ph) : w == 3u ? sine_i(ph) : osc_pulse(ph, inc, w == 1u ? 0x80000000u : pw);
}
static __attribute__((noinline)) void sky_oscs(track_t *t, voice_t *v, const sky_star_t *q, sky_v_t *s, int32_t *acc, uint32_t n, uint32_t inc, int32_t p16, const vmod_t *m)
{
    const int16_t *p = t->p;
    static const int8_t OFF[3] = {-22, 66, -100};
    uint32_t k, i, w1 = q->w1, w2 = q->w2, in[3], ph[3], pw, ps = s->sub, si = inc >> 1;
    int32_t c1 = v->s[0], c2 = v->s[1], c3 = v->s[4], c4 = v->s[5], sl = sine_i(s->slow), sub = p[P_E7] * (q->fam == 2u ? 330 : 150), nz = p[P_E4] * (q->fam == 1u ? 110 : 60);
    int32_t m2 = q->n < 2u ? 0 : (q->mix * 206) + (q->n == 3u ? 4000 : 0), m1 = q->n == 3u ? 14500 : 26000, m3 = q->n == 3u ? 12000 : 0, b1 = s->b1, b2 = s->b2;
    int32_t cut = (p[P_E1] << 8) + ((p16 - 960) * 7) + m->cutoff + ((m->envq15 * p[P_E6]) >> 8) + ((sl * p[P_E3]) >> 11) + s->tone - (q->fam >= 2u ? 0 : (32767 - s->bl) / 7), dv = q->drive * 3;
    tsvf_t f1, f2, fn;
    if (q->n == 3u) m2 = m2 * 5 / 8;
    if (q->fam != 2u && q->n > 1u) {                         /* the oscillators come and go against each other: the colour never stands still */
        int32_t w = p[P_E3] * 150;                           /* (DRIFT) */
        m1 -= mulq15(m1, mulq15(w, 16384 + (sine_i(s->slow * 2u + 0x30000000u) >> 1)));
        if (m2) m2 += mulq15(m2, mulq15(w, sine_i(s->slow * 3u + 0x90000000u)));
        if (m3) m3 -= mulq15(m3, mulq15(w, 16384 + (sine_i(s->slow * 5u) >> 1)));
    }
    if (q->vib) {                                            /* leads: a vibrato that comes in slowly */
        s->air += s->air < 32000 ? 24 : 0;
        s->dt[0] += 15892000u;                               /* 5.1 Hz */
        inc = sky_ct(inc, mulq15(mulq15(sine_i(s->dt[0]), s->air), q->vib * 160 / 127));
    }
    for (k = 0; k < 3u; k++) {                               /* each drifts on its own */
        int32_t c = OFF[k] * p[P_E5] * 220 / 12700 + mulq15(sine_i(s->slow * (k + 2u) + ((uint32_t)k << 30)), 12 + p[P_E3] * 60 / 127);
        in[k] = sky_ct(inc, c);
        ph[k] = v->ph[k];
    }
    if (q->fam == 2u) si = in[0];                            /* a bass's sine moves with its wave: they never cancel */
    pw = 0x80000000u + (uint32_t)(mulq15(sine_i(s->slow * 3u), q->pwm * 108) << 16);
    tsvf_coef_k(&f1, cut, 7570);                              /* two stages, Q 0.54 and 1.31 and up: a clean 24 dB edge */
    tsvf_coef_k(&f2, cut, 4096 * 1024 / (1341 + p[P_E2] * p[P_E2] * 4 / 9));
    if (nz) tsvf_coef(&fn, q->fam == 1u ? 88 << 8 : clamp(11213 + (p16 - 960) * 19 + 16 * 256, 0, 100 << 8), 30);
    for (i = 0; i < n; i++) {
        int32_t y = mulq15(sky_wave(w1, ph[0], in[0], pw), m1);
        ph[0] += in[0];
        if (m2) { y += mulq15(sky_wave(w2, ph[1], in[1], (uint32_t)-(int32_t)pw), m2); ph[1] += in[1]; }
        if (m3) { y += mulq15(sky_wave(w1, ph[2], in[2], pw), m3); ph[2] += in[2]; }
        if (sub) { y += mulq15(sine_i(ps), sub); ps += si; }
        if (nz) y += mulq15(analog_tap(&fn, 6400, sky_bi(s) >> 1, &b1, &b2, 1), nz);
        if (dv) y = softclip(y + ((y * dv) >> 8));
        y = clamp(y, -60000, 60000) >> 1;
        y = tsvf_lp(&f1, y, &c1, &c2);
        acc[i] = soft_knee(tsvf_lp(&f2, y, &c3, &c4), 15000) * 2;
    }
    for (k = 0; k < 3u; k++) v->ph[k] = ph[k];
    s->sub = ps; s->b1 = b1; s->b2 = b2;
    v->s[0] = c1; v->s[1] = c2; v->s[4] = c3; v->s[5] = c4;
}
static void sky_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    const sky_star_t *q = sky_star(t);
    sky_v_t *s = sky_of(t, v);
    int32_t acc[CTL] = {0}, g = q->gain, p16 = m->pitch16 + q->oct * 192, tn = sky_tuning(v);
    uint32_t i, inc = q->oct < 0 ? m->inc >> -q->oct : m->inc << q->oct;
    if (tn) inc = sky_ct(inc, tn);
    s->slow += 170000u + (uint32_t)(s->dr[7] + 127) * 1500u;   /* 0.05 .. 0.17 Hz */
    if (t->p[P_E3]) {                                        /* DRIFT: an old tape: slow, and a little less slow, +-9 cents at half way */
        int32_t dp = t->p[P_E3] * (24 + t->p[P_E3]) / 64;    /* tenths of a cent */
        inc = sky_ct(inc, mulq15(sine_i(s->slow), dp) + mulq15(sine_i(s->slow * 7u + 0x50000000u), dp / 3));
    }
    if (s->out) {
        uint32_t d = inc > s->was ? inc - s->was : s->was - inc;
        if (s->out == 40 && d < (inc >> 6)) s->out = 0;      /* the same note again (a chord's common tone): it just goes on */
        else {
            inc = s->was;
            g = g * --s->out / 40;
            if (!s->out) { s->bl = 0; s->a[0] = s->a[1] = s->a[2] = s->a[3] = s->a[4] = s->a[5] = s->a[6] = 0; }
        }
    }
    s->was = inc;
    if (!s->out) s->bl += mulq15(32767 - s->bl, s->bs > 32767 ? 32767 : s->bs) + 1;
    if (s->bl > 32767) s->bl = 32767;
    if (s->bl < 0) s->bl = 0;
    g = mulq15(g, q->kind == 1u ? s->bl : 1200 + mulq15(31567, s->bl));
    if (q->kind) sky_sines(t, v, q, s, acc, n, inc, p16, m);
    else sky_oscs(t, v, q, s, acc, n, inc, p16, m);
    for (i = 0; i < n; i++)
        out[i] += voice_amp(clamp((clamp(acc[i], -65000, 65000) * (g >> 1)) >> 11, -65000, 65000), m, i) * 2;
}
static const param_desc_t SKY_COLOR = {"COLOR", F_PCT, 0, 127, 40, 0, 0}, SKY_RING = {"RING", F_PCT, 0, 127, 0, 0, 0}, SKY_GRAIN = {"GRAIN", F_PCT, 0, 127, 0, 0, 0};
static const param_desc_t *sky_desc(const track_t *t, uint32_t k)
{
    uint32_t kd = sky_star(t)->kind;
    if (k == 2u && kd && kd != 3u) return &SKY_COLOR;
    if (k == 7u && kd == 1u) return &SKY_RING;
    if (k == 7u && kd == 4u) return &SKY_GRAIN;
    return 0;
}
static const engine_t ENG_SKY = {
    .name = "ANDRO",
    .page_title = {"STAR", "STAR 2"},
    .edit = {
        {"STAR", F_INT, 0, 59, 3, 0, 0}, {"LIGHT", F_CUTOFF, 0, 127, 70, 0, 0}, {"RES", F_PCT, 0, 127, 40, 0, 0}, {"DRIFT", F_PCT, 0, 127, 40, 0, 0},
        {"AIR", F_PCT, 0, 127, 0, 0, 0}, {"WIDE", F_PCT, 0, 127, 40, 0, 0}, {"OPEN", F_PCT, 0, 127, 0, 0, 0}, {"SUB", F_PCT, 0, 127, 0, 0, 0},
    },
    .presets = SKY_PRESETS, .npresets = NELEM(SKY_PRESETS), .note_on = sky_note_on, .render = sky_render, .desc = sky_desc,
    .knob = {P_E1, P_E3, P_ATK, P_REL}, .keep = 0x33u, .mem = sizeof(sky_mem_t),
};
