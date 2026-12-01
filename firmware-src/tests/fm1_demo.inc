/* FM1_DEMO=OUT: a ~60 s demo video recorded from the firmware's own code (this host build of it).
 * Every frame of the screen goes to OUT/frames.rgb (240x240 RGB24 at 30 fps) and the sound to OUT/audio.raw
 * (s16le stereo at FS), as the FM-1 makes them. OUT/captions.txt says when each caption shows.
 * The firmware defines DM_UI() (its own main-loop step: input, poll, draw) and demo_script() (what is pressed). */
static FILE *dm_v, *dm_a, *dm_c;
static uint32_t dm_n, dm_frames;
static void dm_frame(int splash_ms)
{
    uint32_t i, k;
    int32_t o[2 * CTL];
    int16_t buf[2 * CTL];
    for (k = 0; (uint64_t)dm_n < (uint64_t)(dm_frames + 1u) * FS / 30u; k++) {
        mix_block(o, CTL);
        for (i = 0; i < 2u * CTL; i++) buf[i] = (int16_t)clamp(o[i], -32768, 32767);
        fwrite(buf, 2, 2u * CTL, dm_a); dm_n += CTL;
    }
    fm1_ms += 33u; host_ticks += 33000u;
    if (splash_ms >= 0) draw_splash_frame((uint32_t)splash_ms);
    else { DM_UI(); }
    for (i = 0; i < 240u * 240u; i++) {
        const uint16_t c = swap16(host_screen[i]);
        const uint8_t b[3] = {(uint8_t)((c >> 11) * 255u / 31u), (uint8_t)(((c >> 5) & 63u) * 255u / 63u), (uint8_t)((c & 31u) * 255u / 31u)};
        fwrite(b, 1, 3, dm_v);
    }
    dm_frames++;
}
static void dm_for(double sec) { uint32_t n = (uint32_t)(sec * 30.0), i; for (i = 0; i < n; i++) dm_frame(-1); }
static double dm_t(void) { return dm_frames / 30.0; }
static double dm_mark;
static void dm_cap(const char *txt) { fprintf(dm_c, "%.2f %.2f %s\n", dm_mark, dm_t(), txt); dm_mark = dm_t(); }
static void dm_press(uint32_t label)
{
    fm1_in.buttons |= 1u << panel.btn[label]; host_pressed |= 1u << panel.btn[label]; dm_frame(-1);
    fm1_in.buttons &= ~(1u << panel.btn[label]); dm_frame(-1);
}
static void dm_hold(uint32_t label, double sec)
{
    fm1_in.buttons |= 1u << panel.btn[label]; host_pressed |= 1u << panel.btn[label]; dm_for(sec);
    fm1_in.buttons &= ~(1u << panel.btn[label]); dm_frame(-1);
}
static void dm_turn(uint32_t role, int32_t s)
{
    int32_t k, d = s < 0 ? -1 : 1;
    for (k = 0; k != s; k += d) { host_enc[panel.enc[role]] += d * panel.dir[role]; dm_frame(-1); host_ticks += 200000u; }
}
static void dm_keyn(uint32_t k, int down)
{
    if (down) { fm1_in.notes |= 1u << k; host_notes |= 1u << k; } else fm1_in.notes &= ~(1u << k);
}
static void dm_key(int black, uint32_t place, int down)
{
    uint32_t k;
    for (k = 0; k < 27u; k++) if ((uint32_t)key_black(k) == (uint32_t)black && key_place(k) == place) break;
    dm_keyn(k, down);
}
static void dm_tapkey(int black, uint32_t place, double sec) { dm_key(black, place, 1); dm_for(sec); dm_key(black, place, 0); dm_frame(-1); }
static void demo_script(void);
static void fm1_demo(const char *out, uint32_t splash_ms)
{
    char p[600];
    uint32_t i;
    snprintf(p, sizeof p, "%s/frames.rgb", out); dm_v = fopen(p, "wb");
    snprintf(p, sizeof p, "%s/audio.raw", out); dm_a = fopen(p, "wb");
    snprintf(p, sizeof p, "%s/captions.txt", out); dm_c = fopen(p, "w");
    if (!dm_v || !dm_a || !dm_c) { fprintf(stderr, "cannot write the demo in %s\n", out); exit(1); }
    rep = fopen("/dev/null", "w");
    state();
#ifdef DM_PAL
    pal(DM_PAL);
#endif
    song.master_q12 = 3600;
    for (i = 0; i < splash_ms / 33u; i++) dm_frame((int)(i * 33u));
    dm_mark = dm_t();
    demo_script();
    fclose(dm_v); fclose(dm_c); fclose(dm_a);
    printf("demo: %u frames, %u samples (%.1f s), FS %u\n", dm_frames, dm_n, dm_n / (double)FS, (unsigned)FS);
}
