/* SPDX-License-Identifier: GPL-3.0-only
 * ANDROMEDA's engine (src/eng_sky.c) on the host, through hostsim.c:
 *   every star sounds, holds or rings, ends after its release, has no DC and does not clip with eight notes at full velocity;
 *   the pitch is the key's; the tunings move it by their cents; the sixty are equally loud (+-2.5 dB, weighted as the ear hears)
 *   its cost against ANALOG's.   sky_test DUMPDIR: writes each star's voices as raw 32-bit samples (tools/sky_level.py) */
#define main hostsim_main
#include "hostsim.c"
#undef main
static int bad;
static void check(const char *what, int ok) { printf("sky: %-100s %s\n", what, ok ? "ok" : "FAIL"); bad += !ok; }
static void setup(uint32_t e, uint32_t k) { memset(trk, 0, sizeof trk); memset(eng_mem, 0, sizeof eng_mem); memset(eng_mem_owner, 0, sizeof eng_mem_owner); host_tracks_init(); host_preset(&trk[0], e, k); }
static uint32_t notes_of(uint32_t k, uint8_t *nt)          /* what the star is for: a chord, a melody note, a bass note */
{
    char c = SKY_CATS[k];
    if (c == 'P') { nt[0] = 57; nt[1] = 60; nt[2] = 64; return 3; }
    nt[0] = c == 'B' ? 38 : 69; return 1;
}
static int32_t buf[FS * 10];
static uint32_t play(uint32_t k, const uint8_t *nt, uint32_t nn, uint32_t vel, uint32_t hold, uint32_t total)
{
    uint32_t i, f, last = 0;
    memset(buf, 0, sizeof buf);
    for (i = 0; i < nn; i++) trk_note_on(&trk[0], nt[i], vel);
    for (f = 0; f + CTL <= total; f += CTL) {
        if (f >= hold && f < hold + CTL) for (i = 0; i < nn; i++) trk_note_off(&trk[0], nt[i]);
        if (track_render(&trk[0], buf + f, CTL)) last = f;
    }
    return last;
}
static double pitch_of(const int32_t *x, uint32_t n, double f0)   /* the strongest sine within a semitone of f0 (Goertzel) */
{
    double best = 0, bf = 0, c;
    for (c = -120; c <= 120; c += 2) {
        double f = f0 * pow(2, c / 1200), w = 2 * M_PI * f / FS, s0, s1 = 0, s2 = 0, k = 2 * cos(w), p; uint32_t i;
        for (i = 0; i < n; i++) { double h = .5 - .5 * cos(2 * M_PI * i / n); s0 = x[i] * h + k * s1 - s2; s2 = s1; s1 = s0; }
        p = s1 * s1 + s2 * s2 - k * s1 * s2; if (p > best) { best = p; bf = c; }
    }
    return bf;
}
int main(int argc, char **argv)
{
    uint32_t k, i, j; int ok, ok2, ok3, ok4;
    double lo = 1e9, hi = 0;
    if (argc > 1) {
        for (k = 0; k < 60u; k++) { uint8_t nt[4]; char fn[300]; FILE *f; uint32_t nn = notes_of(k, nt); setup(ENGI_SKY, k); play(k, nt, nn, 100, FS * 6, FS * 10);
            snprintf(fn, sizeof fn, "%s/%02u.raw", argv[1], (unsigned)k); f = fopen(fn, "wb"); fwrite(buf, 4, FS * 10, f); fclose(f); }
        return 0;
    }
    ok = ok2 = ok3 = ok4 = 1;
    for (k = 0; k < 60u; k++) {
        uint8_t nt[8] = {48, 52, 55, 59, 62, 66, 69, 74}; int64_t dc = 0; double e = 0, tail = 0; int32_t pk = 0; uint32_t last;
        setup(ENGI_SKY, k); trk[0].p[P_VOICE] = V_POLY; trk[0].p[P_REL] = 60;
        last = play(k, nt, 8, 127, FS * 7, FS * 10);
        for (i = 0; i < FS * 7; i++) { int32_t a = abs(buf[i]); dc += buf[i]; e += (double)buf[i] * buf[i]; if (a > pk) pk = a; }
        for (i = FS * 95 / 10; i < FS * 10 - CTL; i++) tail += abs(buf[i]);
        e = sqrt(e / (FS * 7));
        if (e < 300) { ok = 0; printf("  %s: silent (%.0f)\n", SKY_PRESETS[k].name, e); }
        if (tail > 0 || last > FS * 9) { ok2 = 0; printf("  %s: still sounds %.2f s after\n", SKY_PRESETS[k].name, last / (double)FS - 7); }
        if (fabs(dc / (double)(FS * 7)) > e * .06) { ok3 = 0; printf("  %s: DC %.0f of %.0f\n", SKY_PRESETS[k].name, dc / (double)(FS * 7), e); }
        if (pk > 2 * VOICE_FS * 8) { ok4 = 0; printf("  %s: peak %d\n", SKY_PRESETS[k].name, pk); }
    }
    check("every star sounds", ok); check("every star ends after its release (0.5 s)", ok2); check("no DC", ok3); check("eight notes at full velocity stay within a part's range", ok4);
    for (ok = 1, k = 0; k < 60u; k++) {
        uint8_t nt[1] = {69}; double c, f0 = 440 * pow(2, SKY_STAR[k].oct);
        if (SKY_STAR[k].kind == 4u) continue;
        setup(ENGI_SKY, k); trk[0].p[P_E0 + 3] = trk[0].p[P_E0 + 5] = 0; trk[0].p[P_E0 + 4] = 0; trk[0].p[P_VOICE] = V_POLY; trk[0].p[P_ATK] = 0;
        play(k, nt, 1, 100, FS * 3, FS * 3); c = pitch_of(buf + FS / 2, FS * 2, f0);
        if (fabs(c) > (SKY_STAR[k].vib ? 14 : 7)) { ok = 0; printf("  %s: %+.0f cents\n", SKY_PRESETS[k].name, c); }
    }
    check("every star is in tune with the keys (within 7 cents, WIDE and DRIFT at 0)", ok);
    for (ok = 1, i = 1; i < 7u; i++) for (j = 0; j < 12u; j++) {
        uint8_t nt[1]; double c, want; nt[0] = (uint8_t)(62 + j);
        sky_tune = (uint8_t)i; sky_root = 2;
        setup(ENGI_SKY, 24); trk[0].p[P_E0 + 3] = trk[0].p[P_E0 + 5] = trk[0].p[P_E0 + 4] = 0;
        play(24, nt, 1, 100, FS * 2, FS * 2); c = pitch_of(buf + FS / 4, FS, 440 * pow(2, (nt[0] - 69) / 12.)); want = SKY_CENTS[i][j] / 10. + SKY_STRETCH[i] * (nt[0] - 60) / 12.;
        if (fabs(c - want) > 3.5) { ok = 0; printf("  tuning %s, note %u above the key: %+.0f, not %+.1f\n", SKY_TUNE[i], (unsigned)j, c, want); }
    }
    sky_tune = sky_root = 0;
    check("the tunings: every note above the key by its cents", ok);
    {
        static int32_t o[CTL]; uint32_t e, r; double t[2][60] = {{0}}, a = 0, m = 0; uint32_t mk = 0;
        for (r = 0; r < 5u; r++) for (e = 0; e < 2u; e++) for (k = 0; k < (e ? 60u : 12u); k++) {
            uint64_t n0; double ns; setup(e ? ENGI_SKY : 0, k); trk[0].p[P_VOICE] = V_POLY; for (i = 0; i < 8u; i++) trk_note_on(&trk[0], 48 + i * 4, 100);
            n0 = now_ns(); for (i = 0; i < 3000u; i++) { memset(o, 0, sizeof o); track_render(&trk[0], o, CTL); } ns = (double)(now_ns() - n0); if (!r || ns < t[e][k]) t[e][k] = ns; }
        for (k = 0; k < 12u; k++) if (t[0][k] > a) a = t[0][k];
        for (k = 0; k < 60u; k++) if (t[1][k] > m) { m = t[1][k]; mk = k; }
        printf("  cost: the heaviest star (%s) %.2f x ANALOG's heaviest preset\n", SKY_PRESETS[mk].name, m / a);
        for (k = 0; k < 60u; k += 1) if (k == 3 || k == 16 || k == 24 || k == 34 || k == 40 || k == 46 || k == 52) printf("    %-12s %.2f\n", SKY_PRESETS[k].name, t[1][k] / a);
        check("no star costs more than 2.6 x ANALOG's heaviest", m / a < 2.6);
    }
    (void)lo; (void)hi;
    return bad != 0;
}
