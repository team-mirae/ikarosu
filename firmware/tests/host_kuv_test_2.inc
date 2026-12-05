/*
 * Part 2 of host_kuv_test.c: Vial (vial.md 11), LEDs (indicators.md 9), keymap slots (eeprom.md), tide pairing
 * slots, and the PFU vendor channel with the E0 handoff (usb.md 7.4, eeprom.md). Included by host_kuv_test.c.
 *
 * SPDX-License-Identifier: MIT
 */

/* "05 00 00 06 00 05", "19*FF" repeats a byte; the rest is zero */
static void bytes_of(const char *s, uint8_t *b, unsigned n)
{
    memset(b, 0, n);
    unsigned i = 0;
    while (*s && i < n) {
        while (*s == ' ') {
            s++;
        }
        if (!*s) {
            break;
        }
        char *e;
        unsigned long v = strtoul(s, &e, 16);
        if (*e == '*') {
            unsigned long rep = strtoul(s, NULL, 10);
            unsigned long byte = strtoul(e + 1, &e, 16);
            for (unsigned long j = 0; j < rep && i < n; j++) {
                b[i++] = (uint8_t)byte;
            }
        } else {
            b[i++] = (uint8_t)v;
        }
        s = e;
    }
}

static void chord(bool down)
{
    if (down) {
        scan(4, DOWN(30), DOWN(31), DOWN(32), DOWN(33));
    } else {
        scan(4, UP(30), UP(31), UP(32), UP(33));
    }
}

#if MAIN
static void vial(const char *req, const char *want)
{
    uint8_t q[32], r[32], w[32];
    char gs[128], ws[128];
    bytes_of(req, q, 32);
    bytes_of(want, w, 32);
    memset(r, 0xEE, 32);
    bool replied = vial_handle(q, r, g_now);
    hex(gs, r, 32);
    hex(ws, w, 32);
    CHECK(replied && !memcmp(r, w, 32), "vial %s:\n          got  %s\n          want %s", req, gs, ws);
}


static void test_vial_vectors(void)
{
    setup_keys();
    g_now = 1234;
    vial("01", "01 00 09");
    vial("02 01", "02 01 00 00 04 D2");
    vial("02 02", "02 02 00 00 00 01");
    vial("02 03 00", "FF");
    vial("02 04", "02 04 00 00 00 04");
    vial("02 09 AA", "FF 09 AA");
    vial("11", "11 04");
    vial("04 00 04 00", "04 00 04 00 00 29");
    vial("04 01 04 00", "04 01 04 00 00 66");
    vial("04 01 00 03", "04 01 00 03 00 AA");
    vial("04 00 04 01", "04 00 04 01 52 21");
    vial("04 02 04 03", "04 02 04 03 7E 02");
    vial("04 01 03 0D", "04 01 03 0D 7E 12");
    vial("04 03 04 0D", "04 03 04 0D 00 31");
    vial("04 03 04 0E", "04 03 04 0E 02 23");
    vial("04 00 01 00", "04 00 01 00 00 01");
    vial("04 04 04 00", "04 04 04 00 00 01");
    vial("12 00 00 1C", "12 00 00 1C 00 E0 00 E3 00 16 00 04 00 07 00 09 00 0A 00 0B 00 0E 00 0F 00 33 00 0D 00 34 00 28");
    vial("12 00 96 1C", "12 00 96 1C 52 22 00 01 00 A9 00 AA 00 A8 00 B0 00 01 00 55 00 4A 00 4B 00 50 00 54 00 4F 00 58");
    vial("12 00 00 28", "12 00 00 28 00 E0 00 E3 00 16 00 04 00 07 00 09 00 0A 00 0B 00 0E 00 0F 00 33 00 0D 00 34 00 28");
    vial("0C", "0C 10");
    vial("0D", "0D 00 40");
    vial("0E 00 3C 08", "0E 00 3C 08");
    vial("08 02 01", "FF 02 01");
    vial("14 00 00 00", "14 00 00 00 00 01");
    vial("20 01 02 03", "FF 01 02 03");
    vial("FE 00", "06 00 00 00 F6 8A 27 05 97 A8 E1 05");
    /* the definition: 708 bytes since 2026-12-02 (LZMA 9e lc0 lp0 pb0, 4 KiB dictionary; vial.md 8 had 738) */
    vial("FE 01", "C4 02 00 00");
    vial("FE 02 00 00", "00 00 10 00 00 FF FF FF FF FF FF FF FF 00 3D 88 CD A5 AA E5 A8 76 F6 43 31 66 1D 34 33 93 1F 05");
    vial("FE 02 16 00", "F2 D1 B6 9E 28*FF");
    vial("FE 02 17 00", "32*FF");
    vial("FE 03 00 00", "00 01 00 01");
    vial("FE 09", "32*FF");
    vial("FE 0D 00", "00 08 00 00");
    vial("FE 0D 03 08", "01");
    vial("FE 0D 01 00", "32*FF");
    vial("FE 0E", "32*FF");
    vial("07 01 02", "FF 01 02");  /* custom set value: unhandled (gate: write, locked -> FF too) */
    vial("09", "FF");
    CHECK(!keymap_store_busy(), "no save scheduled by reads and refused writes");
    /* short request: ignored (handled by the USB layer: vial_handle is only called with 32 bytes) */
}

static void test_vial_unlock(void)
{
    setup_keys();
    g_now = 100000;
    const uint32_t T = 100000;
    vial("FE 05", "00 00 00 03 00 02 00 04 00 05 19*FF 00 FF 00");
    g_now = T + 10;
    vial("05 00 00 06 00 05", "FF 00 00 06 00 05");
    CHECK(presence_led_state(g_now) == 4, "locked write: a request waits (blue slow blink)");
    g_now = T + 20;
    vial("FE 06", "00 01 30*FF");
    g_now = T + 30;
    vial("FE 07", "00 01 32 29*FF");
    g_now = T + 100;
    chord(true);
    g_now = T + 1100;
    vial("FE 07", "00 01 19 29*FF");
    g_now = T + 2200;
    vial("FE 07", "01 00 00 29*FF");
    CHECK(presence_led_state(g_now) == 2, "unlocked: confirm blink, no stray request left");
    g_now = T + 2300;
    vial("FE 05", "01 00 00 03 00 02 00 04 00 05 19*FF 02 FF 57");
    chord(false);
    g_now = T + 3000;
    vial("05 00 00 06 00 05", "05 00 00 06 00 05");
    CHECK(keymap_get(0, 34) == 0x05, "G = B stored");
    CHECK(keymap_store_busy(), "a change schedules a save");
    vial("04 00 00 06", "04 00 00 06 00 05");
    vial("05 00 00 06 52 21", "FF 00 00 06 52 21");
    vial("05 00 04 01 00 04", "FF 00 04 01 00 04");
    g_now = T + 3100;
    vial("13 00 00 02 00 29", "13 00 00 02 00 29");
    CHECK(keymap_get(0, 29) == 0x29, "set buffer: (0,0) = Esc");
    g_now = T + 3100 + 60000;
    vial("FE 05", "01 00 00 03 00 02 00 04 00 05 19*FF 02 FF 1C");
    vial("0F 00 00 03 61 62 00", "0F 00 00 03 61 62 00");
    vial("0E 00 00 04", "0E 00 00 04 61 62 00 00");
    vial("03 02 00 00 00 00", "03 02 00 00 00 01");
    vial("03 01", "FF 01");
    vial("FE 0D 04 00 04 00 05 00 00 00 00 00 06 00", "");
    vial("FE 0D 03 00", "00 04 00 05 00 00 00 00 00 06 00");
    vial("0A", "FF");
    vial("06", "FF");
    vial("FE 08", "32*FF");
    vial("FE 05", "00 00 00 03 00 02 00 04 00 05 19*FF 00 FF 00");
    vial("05 00 00 06 52 21", "FF 00 00 06 52 21");
    uint32_t c = g_now + 100;
    g_now = c;
    chord(true);
    g_now = c + 2100;
    chord(false);
    g_now = c + 2200;
    vial("FE 05", "01 00 00 03 00 02 00 04 00 05 19*FF 02 FF 57");
    vial("05 00 00 06 52 21", "05 00 00 06 52 21");
    CHECK(keymap_get(0, 34) == 0x10000001u, "G = MO(1) accepted in the critical window");
    vial("05 00 00 06 52 61", "05 00 00 06 52 61");
    g_now = c + 2100 + 10000;
    vial("05 00 00 06 00 04", "FF 00 00 06 00 04");
    /* idle lock after 10 minutes without a write */
    g_now += 600001;
    vial("FE 05", "00 00 00 03 00 02 00 04 00 05 19*FF 00 FF 00");
    /* bootloader jump (critical): needs the chord; then resets without a reply */
    vial("0B", "FF");
    c = g_now + 100;
    g_now = c;
    chord(true);
    g_now = c + 2100;
    chord(false);
    g_now = c + 2200;
    {
        uint8_t q[32] = {0x0B}, r[32];
        int jumped = 0;
        g_reset_armed = 1;
        if (!setjmp(g_reset_jmp)) {
            (void)vial_handle(q, r, g_now);
        } else {
            jumped = 1;
        }
        g_reset_armed = 0;
        CHECK(jumped && g_reboots == 1, "0x0B after the chord: reset, no reply");
    }
}

static void test_vial_conflict(void)
{
    setup_keys();
    g_now = 50000;
    vial("FE 06", "00 01 30*FF");
    g_now = 50100;
    vial("05 00 00 06 52 21", "FF 00 00 06 52 21");
    CHECK(presence_led_state(g_now) == 3, "conflict: orange fast blink");
    g_now = 50200;
    chord(true);
    g_now = 52300;
    vial("FE 07", "00 01 32 29*FF");
    chord(false);
    g_now = 50100 + 15000 + 100;
    vial("FE 06", "00 01 30*FF");
    CHECK(presence_led_state(g_now) == 4, "15 s later: pending again");
}

static void test_vial_saves(void)
{
    /* a save is scheduled only when RAM changed (deliberate difference) */
    setup_keys();
    g_now = 1000;
    vial("FE 06", "00 01 30*FF");
    uint32_t c = g_now;
    chord(true);
    g_now = c + 2100;
    chord(false);
    vial("05 00 00 06 00 0A", "05 00 00 06 00 0A"); /* G = G: no change */
    vial("13 00 00 02 00 E0", "13 00 00 02 00 E0"); /* LCtrl = LCtrl */
    vial("13 00 9C 02 00 04", "13 00 9C 02 00 04"); /* entry 78: layer 1 row 0 col 3 (Fn+A) = A */
    CHECK(keymap_get(1, 30) == 0x04u && keymap_store_busy(), "set buffer layer 1 changed: save scheduled");
    setup_keys();
    g_now = 10000;
    vial("FE 06", "01 00 30*FF"); /* still unlocked from above (the gate keeps its state) */
    c = g_now;
    chord(true);
    g_now = c + 2100;
    chord(false);
    vial("05 00 00 06 00 0A", "05 00 00 06 00 0A");
    vial("0F 00 00 02 00 00", "0F 00 00 02 00 00");
    vial("10", "10");
    vial("FE 0D 04 01", "");
    vial("13 01 00 02 00 4D", "13 01 00 02 00 4D"); /* entry 128: layer 1, row 3, col 8 (,) = End already */
    vial("13 FF FE 02 00 04", "13 FF FE 02 00 04"); /* entry 32767: layer 436, out of range */
    CHECK(!keymap_store_busy(), "writes that change nothing schedule no save");
    vial("05 00 00 01 00 04", "05 00 00 01 00 04"); /* (0,1) LGUI -> A */
    CHECK(keymap_store_busy(), "a real change schedules a save");
}
#endif

/* ---- indicators.md 9 ------------------------------------------------------------------------------- */

static void leds(uint32_t t, int presence, bool ansi, uint8_t m0, uint8_t m1, bool caps, uint16_t layers, bool on[2])
{
    ind_inputs_t in = {.now = t, .presence = presence, .ansi = ansi, .mode = {m0, m1}, .caps = caps,
                       .layers = layers, .default_layer = -1};
    (void)indicators_compute(&in, on);
}

static void test_indicators(void)
{
    static const struct {
        uint32_t t;
        int p;
        bool ansi;
        uint8_t m0, m1;
        bool caps;
        uint16_t layers;
        bool l0, l1;
    } V[] = {
        {1000, 0, false, 2, 3, true, 0x1, true, false},  {1000, 0, false, 2, 3, false, 0x3, false, true},
        {1250, 0, false, 1, 0, false, 0x1, false, false}, {1750, 0, false, 1, 0, false, 0x1, true, false},
        {2000, 4, false, 2, 3, true, 0x1, true, false},  {2500, 4, false, 2, 3, true, 0x1, false, false},
        {2000, 3, true, 2, 3, true, 0x9, false, true},   {2250, 3, true, 2, 3, true, 0x9, false, false},
        {3000, 0, true, 2, 3, false, 0x9, false, false}, {4000, 0, true, 2, 3, false, 0x9, false, true},
    };
    for (unsigned i = 0; i < sizeof V / sizeof V[0]; i++) {
        bool on[2];
        leds(V[i].t, V[i].p, V[i].ansi, V[i].m0, V[i].m1, V[i].caps, V[i].layers, on);
        CHECK(on[0] == V[i].l0 && on[1] == V[i].l1, "indicators.md 9 row %u: got %d/%d", i + 1, on[0], on[1]);
    }
    /* suspended: both off; mode 4 = default layer 2 */
    ind_inputs_t in = {.now = 1000, .mode = {2, 4}, .caps = true, .layers = 1, .default_layer = 2, .suspended = true};
    bool on[2];
    (void)indicators_compute(&in, on);
    CHECK(!on[0] && !on[1], "suspended: both LEDs off");
    in.suspended = false;
    (void)indicators_compute(&in, on);
    CHECK(on[0] && on[1], "mode 4: default layer 2");
    in.power_saving_active = true;
    (void)indicators_compute(&in, on);
    CHECK(!on[0] && !on[1], "power saving active: both off (recovery, no host)");
    /* next edges (5: blinks get their full phase lengths) */
    ind_inputs_t e = {.now = 10010, .presence = 4, .mode = {2, 3}, .layers = 1, .default_layer = -1};
    CHECK(indicators_compute(&e, on) == 10500, "slow blink: next edge at the next 500 ms");
    e.presence = 3;
    CHECK(indicators_compute(&e, on) == 10250, "conflict: next edge at the next 250 ms");
    e.presence = 0;
    e.ansi = true;
    CHECK(indicators_compute(&e, on) == 11000, "ANSI: next edge at the next 1000 ms");
    e.ansi = false;
    CHECK(indicators_compute(&e, on) == 0, "steady: no edge");

#if MAIN
    /* the override trace (presence + Vial + ANSI), run with caps on and off to tell "--" from decided */
    for (int caps = 0; caps < 2; caps++) {
        pid_t pid = fork();
        if (pid) {
            int st;
            waitpid(pid, &st, 0);
            CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "override trace (caps %d)", caps);
            continue;
        }
        setup_keys();
        const char *exp_l0, *exp_l1; /* "ON", "off" (decided by the override), "--" (the mode: caps) */
        int bad = 0;
#define AT(t_, b_, o_)                                                                                       \
    do {                                                                                                     \
        g_now = (t_);                                                                                        \
        bool o[2];                                                                                           \
        leds(g_now, presence_led_state(g_now), ansi_on(), 2, 2, caps, keys_layer_state(), o);                \
        exp_l0 = (b_);                                                                                       \
        exp_l1 = (o_);                                                                                       \
        bool w0 = !strcmp(exp_l0, "ON") || (!strcmp(exp_l0, "--") && caps);                                 \
        bool w1 = !strcmp(exp_l1, "ON") || (!strcmp(exp_l1, "--") && caps);                                  \
        if (o[0] != w0 || o[1] != w1) {                                                                      \
            printf("  FAIL  trace t=%u: got %d/%d want %s/%s (caps %d)\n", (unsigned)g_now, o[0], o[1],     \
                   exp_l0, exp_l1, caps);                                                                    \
            bad++;                                                                                           \
        }                                                                                                    \
    } while (0)
        AT(10000, "--", "--");
        vial("FE 06", "00 01 30*FF");
        AT(10000, "ON", "--");
        AT(10500, "off", "--");
        AT(11000, "ON", "--");
        g_now = 11250;
        chord(true);
        AT(11250, "ON", "--");
        AT(13000, "ON", "--");
        AT(13250, "off", "--");
        AT(13500, "ON", "--");
        AT(13750, "off", "--");
        g_now = 14000;
        chord(false);
        AT(14750, "--", "--");
        g_now = 15000;
        scan(1, DOWN(56)); scan(1, DOWN(55)); scan(1, UP(55)); scan(1, UP(56));
        AT(15250, "--", "off");
        AT(16250, "--", "ON");
        g_now = 17750;
        vial("FE 08", "32*FF");
        vial("FE 06", "00 01 30*FF");
        vial("05 00 00 06 52 21", "FF 00 00 06 52 21");
        AT(17750, "off", "off");
        AT(18000, "off", "ON");
        AT(18250, "off", "off");
        AT(34000, "--", "ON");
        fflush(stdout);
        _exit(bad || g_fail ? 1 : 0);
    }
#endif
}

/* ---- eeprom.md: keymap slots, tide slots -------------------------------------------------------------- */

#if MAIN
static void slot_fill(unsigned s, uint32_t gen, bool commit, int payload_seed)
{
    uint32_t base = s ? KM_SLOT1_ADDR : KM_SLOT0_ADDR;
    keymap_image_t img;
    keymap_default_image(&img);
    if (payload_seed) {
        img.keys[0][0] = (uint32_t)payload_seed;
    }
    uint32_t w[312];
    memcpy(w, &img, sizeof w);
    ee_poke(base, KM_MAGIC);
    ee_poke(base + 4, gen);
    ee_poke(base + 8, keymap_store_checksum(gen, w));
    ee_poke(base + 12, commit ? KM_COMMIT : 0);
    for (unsigned i = 0; i < 312; i++) {
        ee_poke(base + 16 + 4 * i, w[i]);
    }
}

static void run_save(int max_passes)
{
    for (int i = 0; i < max_passes && keymap_store_busy(); i++) {
        keymap_store_service(g_now);
        g_now += 2;
    }
}

static void test_keymap_store(void)
{
    /* eeprom.md test vector 2: checksums */
    uint32_t w[312];
    memset(w, 0, sizeof w);
    CHECK(keymap_store_checksum(1, w) == 0x7DA03404u, "checksum gen 1, payload 0");
    CHECK(keymap_store_checksum(2, w) == 0xCC9577B7u, "checksum gen 2, payload 0");
    for (unsigned i = 0; i < 312; i++) {
        w[i] = i;
    }
    CHECK(keymap_store_checksum(1, w) == 0x6C8AA4FCu, "checksum gen 1, payload i");

    /* test vector 3: slot choice */
    ee_init();
    slot_fill(0, 0xFFFFFFFFu, true, 0x11);
    slot_fill(1, 0x00000000u, true, 0x22);
    keymap_store_load();
    CHECK(keymap_store_active_slot() == 1 && keymap_get(0, 0) == 0x22, "gen FFFFFFFF vs 0: slot 1 (wrap)");
    ee_init();
    slot_fill(0, 5, true, 0x11);
    slot_fill(1, 5, true, 0x22);
    keymap_store_load();
    CHECK(keymap_store_active_slot() == 0 && keymap_get(0, 0) == 0x11, "gen 5 vs 5: slot 0");
    ee_init();
    slot_fill(0, 3, true, 0x11);
    slot_fill(1, 9, false, 0x22);
    keymap_store_load();
    CHECK(keymap_store_active_slot() == 0, "slot 1 uncommitted: slot 0 only");
    ee_init();
    slot_fill(1, 9, true, 0x22);
    ee_poke(KM_SLOT1_ADDR + 16, 0x33); /* payload changed after the checksum */
    keymap_store_load();
    CHECK(keymap_store_active_slot() == -1 && keymap_get(0, 0) == 0x29, "bad checksum: defaults");

    /* a full save: blank EEPROM -> slot 0, generation 1, committed; reload gives the same RAM */
    ee_init();
    keymap_store_load();
    keymap_set(0, 34, 0x05);
    keymap_ram.macros[0] = 'a';
    g_now = 1000;
    keymap_store_changed(g_now);
    g_now += 499;
    keymap_store_service(g_now);
    CHECK(g_nlog == 0, "nothing written before 500 ms");
    g_now += 1;
    int passes = 0;
    while (keymap_store_busy() && passes < 1000) {
        keymap_store_service(g_now);
        g_now += 2;
        passes++;
    }
    CHECK(passes >= 317 && passes <= 318, "317 steps, one word per pass (%d passes)", passes);
    CHECK(g_log[0].addr == KM_SLOT0_ADDR && g_log[0].value == KM_MAGIC,
          "first word written: the magic (word 3 was already 0: an equal word is skipped)");
    CHECK(g_nlog && g_log[g_nlog - 1].addr == KM_SLOT0_ADDR + 12 && g_log[g_nlog - 1].value == KM_COMMIT,
          "last: commit marker");
    bool unlocked_all = true;
    for (int i = 0; i < g_nlog; i++) {
        unlocked_all &= g_log[i].unlocked && g_log[i].addr >= KM_SLOT0_ADDR && g_log[i].addr < KM_SLOT1_ADDR;
    }
    CHECK(unlocked_all, "every word written unlocked, inside slot 0");
    CHECK(g_flash.PECR & FLASH_PECR_PELOCK, "PELOCK set again");
    CHECK(keymap_store_active_slot() == 0 && keymap_store_generation() == 1, "slot 0 active, generation 1");
    keymap_load_defaults();
    keymap_store_load();
    CHECK(keymap_get(0, 34) == 0x05 && keymap_ram.macros[0] == 'a', "reload: the saved keymap and macros");

    /* second save goes to slot 1 with generation 2; slot 0 untouched */
    keymap_set(1, 30, 0x04);
    keymap_store_changed(g_now);
    g_now += 500;
    g_nlog = 0;
    run_save(1000);
    bool only1 = g_nlog > 0;
    for (int i = 0; i < g_nlog; i++) {
        only1 &= g_log[i].addr >= KM_SLOT1_ADDR && g_log[i].addr < KM_SLOT1_ADDR + 1264;
    }
    CHECK(only1 && keymap_store_active_slot() == 1 && keymap_store_generation() == 2, "save 2: slot 1, gen 2");

    /* power loss mid-save: the previous slot loads */
    keymap_set(1, 31, 0x05);
    keymap_store_changed(g_now);
    g_now += 500;
    for (int i = 0; i < 100; i++) {
        keymap_store_service(g_now);
        g_now += 2;
    }
    keymap_store_load();
    CHECK(keymap_store_active_slot() == 1 && keymap_get(1, 31) == 0x200000E9u,
          "power loss during a save: the previous keymap loads");

    /* a failed word: the save is retried (deliberate difference) with a new generation */
    keymap_set(1, 32, 0x06);
    keymap_store_changed(g_now);
    g_now += 500;
    g_fail_addr = KM_SLOT0_ADDR + 16 + 4 * (69 + 32); /* the changed word (layer 1, key 32), on its way to slot 0 */
    g_fail_count = 1;
    run_save(200);
    CHECK(keymap_store_busy(), "failed word: save not dropped");
    run_save(2000);
    CHECK(!keymap_store_busy() && keymap_store_active_slot() == 0 && keymap_store_generation() == 4,
          "retried after 500 ms with a new generation, committed (gen %u)", (unsigned)keymap_store_generation());
    g_fail_count = 0;
    keymap_load_defaults();
    keymap_store_load();
    CHECK(keymap_get(1, 32) == 0x06, "the retried save holds the change");

    /* a change during the save: start over */
    keymap_set(2, 0, 0x04);
    keymap_store_changed(g_now);
    g_now += 500;
    for (int i = 0; i < 10; i++) {
        keymap_store_service(g_now);
        g_now += 2;
    }
    keymap_set(2, 1, 0x05); /* lands in a word not yet written: the re-hash at the end differs */
    run_save(2000);
    keymap_load_defaults();
    keymap_store_load();
    CHECK(keymap_get(2, 0) == 0x04 && keymap_get(2, 1) == 0x05, "change during a save: both changes committed");

    /* writable check: foreign data in both slots, none valid: the save is dropped */
    ee_init();
    ee_poke(KM_SLOT0_ADDR, 0x12345678);
    ee_poke(KM_SLOT1_ADDR + 40, 0x1);
    keymap_store_load();
    keymap_set(0, 0, 0x04);
    keymap_store_changed(g_now);
    g_now += 500;
    run_save(50);
    CHECK(g_nlog == 0, "no writable slot: dropped, nothing written");
    /* slot 0 foreign, slot 1 blank: slot 1 */
    ee_init();
    ee_poke(KM_SLOT0_ADDR, 0x12345678);
    keymap_store_load();
    keymap_set(0, 0, 0x04);
    keymap_store_changed(g_now);
    g_now += 500;
    run_save(1000);
    CHECK(keymap_store_active_slot() == 1 && ee_peek(KM_SLOT0_ADDR) == 0x12345678, "foreign slot 0 kept, slot 1 used");
    /* format-1 slot 0 may be overwritten */
    ee_init();
    ee_poke(KM_SLOT0_ADDR, KM_MAGIC_FMT1);
    ee_poke(KM_SLOT0_ADDR + 40, 0x77);
    keymap_store_load();
    keymap_store_changed(g_now);
    g_now += 500;
    run_save(1000);
    CHECK(keymap_store_active_slot() == 0, "a DMJ1 slot 0 is writable");
}

static void test_tide_slots(void)
{
    ee_init();
    uint8_t key[32], back[32];
    for (int i = 0; i < 32; i++) {
        key[i] = (uint8_t)i;
    }
    CHECK(ikarosu_pair_store(2, key), "pair into slot 2");
    CHECK(ee_peek(0x08081748) == 0x50444954u && ee_peek(0x0808174C) == 0x03020100u &&
              ee_peek(0x08081768) == 0x1F1E1D1Cu,
          "eeprom.md test vector 6: slot 2 layout");
    CHECK(ikarosu_pair_load(2, back) && !memcmp(back, key, 32) && !ikarosu_pair_load(1, back), "load back");
    int before = g_nlog;
    CHECK(ikarosu_pair_store(2, key) && g_nlog == before + 2,
          "storing the same key again writes only word 0 twice (0, then the magic; equal key words skipped)");
    g_fail_addr = 0x08081748;
    g_fail_count = 1;
    uint8_t k2[32];
    memset(k2, 0x5A, 32);
    CHECK(!ikarosu_pair_store(2, k2), "a failed magic write reports failure (deliberate difference)");
    g_fail_count = 0;
    memset(k2, 0, 32);
    CHECK(ikarosu_pair_store(2, k2) && !ikarosu_pair_load(2, back) && ee_peek(0x08081748) == 0, "unpair: zero key");
}
#endif

/* ---- PFU vendor channel and the E0 handoff (usb.md 7.4, eeprom.md) ------------------------------------ */

static int g_last_reply_n;
static uint8_t *pfu_reply(int i) { return g_sent[g_nsent - g_last_reply_n + i].data; }

static void pfu(const char *req)
{
    uint8_t q[64];
    bytes_of(req, q, 64);
    int before = g_nsent;
    pfu_channel_request(q, 64, g_now);
    g_last_reply_n = g_nsent - before;
}

/* E0 handoff observed: EEPROM write log, interrupts, reset */
static int run_service_expect_handoff(void)
{
    int jumped = 0;
    g_reset_armed = 1;
    if (!setjmp(g_reset_jmp)) {
        pfu_channel_service(g_now);
    } else {
        jumped = 1;
    }
    g_reset_armed = 0;
    return jumped;
}

static void setup_e0(void)
{
    setup_keys();
    pfu_channel_reset();
    ee_init();
    /* a unit running Bank 2: boot flag valid, companion tag, no update request; and some other data */
    ee_poke(EEPROM_E0_BOOT_FLAG, 0x00000001u);
    ee_poke(EEPROM_E0_COMPANION, 0xA5A55A5Au);
    ee_poke(EEPROM_E0_UPDATE_REQ, 0x00000000u);
    ee_poke(0x08081310, 0x0000AAAAu); /* factory marker */
    ee_poke(0x08080600, 0x324A4D44u); /* a keymap slot header */
    memcpy(g_ee_shadow, g_ee, sizeof g_ee);
    g_nsent = 0;
    g_auto_ready = true;
    for (unsigned i = 0; i < ITF_COUNT; i++) {
        g_ep_ready[i] = true;
    }
    g_resets = 0;
    g_primask = 0;
}

static void test_e0(void)
{
    uint32_t snapshot[DATA_EEPROM_SIZE / 4];

    /* 1. E0 without the chord: status 2, no handoff, a request waits for the chord */
    setup_e0();
    g_now = 20000;
    pfu("AA AA E0 00 00");
    CHECK(g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\xE0\x02\x00\x00", 6), "E0 without the chord: 55 55 E0 02");
    CHECK(!pfu_channel_handoff_pending() && presence_led_state(g_now) == 4, "no handoff; E0 waits for the chord");
    g_now += 60;
    pfu_channel_service(g_now);
    CHECK(g_resets == 0 && g_nlog == 0, "nothing written, no reset");

    /* 2. chord held 2 s (A S D F, nothing else): E0 again within 10 s: acknowledged, handoff pending */
    chord(true);
    g_now += 2100;
    chord(false);
    CHECK(presence_led_state(g_now) == 2, "chord: E0 granted (blue fast blink)");
    g_now += 1000;
    uint32_t t_req = g_now;
    pfu("AA AA E0 00 00");
    CHECK(g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\xE0\x00\x00\x00", 6), "E0 after the chord: 55 55 E0 00");
    CHECK(pfu_channel_handoff_pending(), "handoff pending");

    /* 3. requests while the handoff is pending are dropped without a reply */
    pfu("AA AA 02 00 00");
    CHECK(g_last_reply_n == 0, "request during a pending handoff: dropped");

    /* 4. not before 50 ms */
    memcpy(snapshot, g_ee, sizeof g_ee);
    g_now = t_req + 49;
    pfu_channel_service(g_now);
    CHECK(g_resets == 0 && g_nlog == 0, "49 ms: no handoff yet");

    /* 5. at 50 ms: interrupts masked, the three words, PELOCK again, system reset */
    g_now = t_req + 50;
    CHECK(run_service_expect_handoff() && g_resets == 1, "50 ms after the request: system reset");
    CHECK(g_primask == 1, "interrupts masked");
    CHECK(g_nlog == 3, "exactly three EEPROM words written (%d)", g_nlog);
    if (g_nlog == 3) {
        CHECK(g_log[0].addr == 0x08080360u && g_log[0].value == 0, "1st: 0x08080360 <- 0 (boot flag)");
        CHECK(g_log[1].addr == 0x08080370u && g_log[1].value == 0, "2nd: 0x08080370 <- 0 (companion)");
        CHECK(g_log[2].addr == 0x08081350u && g_log[2].value == 1, "3rd: 0x08081350 <- 1 (update request)");
        CHECK(g_log[0].unlocked && g_log[1].unlocked && g_log[2].unlocked, "each written with PECR unlocked");
        CHECK(g_log[0].irq_masked && g_log[1].irq_masked && g_log[2].irq_masked, "each with interrupts masked");
    }
    CHECK(g_flash.PECR & FLASH_PECR_PELOCK, "PELOCK set again before the reset");
    CHECK(!g_prog_touched, "program memory (Bank 2, Bank 1, option bytes) never unlocked or programmed");
    int other = 0;
    for (unsigned i = 0; i < DATA_EEPROM_SIZE / 4; i++) {
        uint32_t a = DATA_EEPROM_BASE + 4 * i;
        if (a != 0x08080360u && a != 0x08080370u && a != 0x08081350u && g_ee[i] != snapshot[i]) {
            other++;
        }
    }
    CHECK(other == 0, "no other EEPROM word changed");

    /* 6. the acknowledgement must leave first: EP busy keeps the handoff waiting */
    setup_e0();
    g_now = 40000;
    pfu("AA AA E0 00 00"); /* refused (2): waits for the chord */
    g_nsent = 0;
    chord(true);
    g_now += 2100;
    chord(false);
    g_auto_ready = false;
    g_ep_ready[ITF_VENDOR] = false;
    t_req = g_now;
    pfu("AA AA E0 00 00");
    CHECK(g_last_reply_n == 0 && pfu_channel_queued() == 1 && pfu_channel_handoff_pending(), "ack queued, EP busy");
    g_now = t_req + 200;
    pfu_channel_service(g_now);
    CHECK(g_resets == 0 && g_nlog == 0, "ack not sent yet: no handoff even after 200 ms");
    g_ep_ready[ITF_VENDOR] = true;
    CHECK(run_service_expect_handoff() && g_nsent == 1 && !memcmp(g_sent[0].data, "\x55\x55\xE0\x00", 4) &&
              g_nlog == 3,
          "the ack is sent, then (>= 50 ms) the handoff");

    /* 7. replies still queued: a new request is dropped; E0 with a payload is refused */
    setup_e0();
    g_now = 60000;
    g_auto_ready = false;
    g_ep_ready[ITF_VENDOR] = true;
    pfu("AA AA 87 00 02 01 00"); /* GetKeymap: 3 replies, one goes out, 2 stay queued */
    CHECK(g_last_reply_n == 1 && pfu_channel_queued() == 2, "GetKeymap: 1 sent, 2 queued");
    pfu("AA AA 02 00 00");
    CHECK(g_last_reply_n == 0 && pfu_channel_queued() == 2, "request with 2 replies queued: dropped");
    pfu_channel_drop_replies(); /* bus reset or unplug */
    CHECK(pfu_channel_queued() == 0 && !pfu_channel_handoff_pending(), "bus reset: queued replies dropped");
    g_ep_ready[ITF_VENDOR] = true;
    pfu("AA AA 87 00 02 01 00");
    CHECK(g_last_reply_n == 1 && pfu_channel_queued() == 2, "after the reset a new request is handled");
    for (int i = 0; i < 2; i++) {
        g_ep_ready[ITF_VENDOR] = true;
        pfu_channel_service(g_now);
    }
    CHECK(pfu_channel_queued() == 0, "the queued replies go out one per free endpoint");
    g_ep_ready[ITF_VENDOR] = true;
    g_auto_ready = true;
    chord(true);
    g_now += 2100;
    chord(false);
    pfu("AA AA E0 00 01 FF");
    CHECK(g_last_reply_n == 1 && pfu_reply(0)[3] == 1 && !pfu_channel_handoff_pending(), "E0 with a payload: refused");
    g_now += 100;
    pfu_channel_service(g_now);
    CHECK(g_resets == 0, "no handoff");

    /* 8. a grant expires after 10 s; a conflict refuses E0 */
    setup_e0();
    g_now = 80000;
    pfu("AA AA E0 00 00");
    chord(true);
    g_now += 2100;
    chord(false);
    g_now += 10001;
    pfu("AA AA E0 00 00");
    CHECK(pfu_reply(0)[3] == 2 && !pfu_channel_handoff_pending(), "E0 more than 10 s after the chord: refused");
    g_now += 100;
    (void)presence_request(PRESENCE_PAIR, 7, g_now); /* another program's request: conflict */
    chord(true);
    g_now += 2100;
    chord(false);
    pfu("AA AA E0 00 00");
    CHECK(pfu_reply(0)[3] == 2 && !pfu_channel_handoff_pending(), "E0 during a conflict: refused");

#if MAIN
    /* 9. E0 is not tide's: it ends any lease (backstop), as every other vendor command */
    setup_e0();
    g_now = 300000; /* past the 10 s block of the earlier vendor commands */
    pfu("AA AA F1 01 12 02 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00");
    CHECK(g_last_reply_n == 1 && pfu_reply(0)[2] == 0xF1 && pfu_reply(0)[3] == 0, "tide hello answered by tide");
    pfu("AA AA E0 00 00");
    CHECK(g_last_reply_n == 1 && pfu_reply(0)[2] == 0xE0, "E0 goes to the PFU handler");
    pfu("AA AA F1 01 12 02 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00");
    CHECK(pfu_reply(0)[3] == 4, "after another vendor command, tide hello is blocked (4)");
#endif
}

#if MAIN
static void test_tide_reports(void)
{
    /* bada-tide: a lease that takes カタカナ removes it from the boot slots and the NKRO bitmap */
    setup_e0();
    g_now = 200000;
    /* pair with the chord, then a session: reuse the protocol through the channel */
    uint8_t K[32];
    for (int i = 0; i < 32; i++) {
        K[i] = (uint8_t)(100 + i);
    }
    char req[200];
    strcpy(req, "AA AA F1 20 20");
    for (int i = 0; i < 32; i++) {
        sprintf(req + strlen(req), " %02X", K[i]);
    }
    pfu(req);
    CHECK(pfu_reply(0)[3] == 5, "pair without the chord: 5");
    chord(true);
    g_now += 2100;
    chord(false);
    pfu(req);
    CHECK(pfu_reply(0)[3] == 0 && ee_peek(0x08081700) == 0x50444954u, "pair after the chord: stored in slot 0");
    /* ANSI mode refuses tide (hello answers 4) */
    scan(1, DOWN(56)); scan(1, DOWN(55)); scan(1, UP(55)); scan(1, UP(56));
    pfu("AA AA F1 01 12 02 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00");
    CHECK(pfu_reply(0)[3] == 4, "ANSI mode on: tide hello refused (4)");
    tap(0);
    pfu("AA AA F1 01 12 02 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00");
    CHECK(pfu_reply(0)[3] == 0, "ANSI mode off: hello answered");
    /* language keys announced to tide (6.2) with the press/release */
    g_nsent_usage = 0;
    tap(63);
    CHECK(g_nsent_usage == 2 && g_sent_usage[0] == 0x88 && g_sent_usage[1] == (0x88 | 0x4000),
          "カタカナ announced on press and release");
}
#endif


/* ---- DIP SW1 bypasses the presence chord (dip.md "SW1-SW5", docs/presence.md "Bypass switch") ------------- */

#if MAIN
static void tide_pair_req(char *req, uint8_t first)
{
    strcpy(req, "AA AA F1 20 20");
    for (int i = 0; i < 32; i++) {
        sprintf(req + strlen(req), " %02X", (uint8_t)(first + i));
    }
}
#endif

static void test_sw1_bypass(void)
{
    /* E0 with SW1 ON: granted without the chord */
    setup_e0();
    g_now = 20000;
    g_dip = 0x11;
    pfu("AA AA E0 00 00");
    CHECK(g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\xE0\x00\x00\x00", 6),
          "SW1 ON: E0 without the chord -> 55 55 E0 00");
    CHECK(pfu_channel_handoff_pending(), "SW1 ON: handoff pending");
    g_now += 50;
    CHECK(run_service_expect_handoff() && g_nlog == 3, "SW1 ON: the handoff runs as after the chord");

    /* Flipping SW1 between requests: OFF refuses (waits for the chord), ON on the next request grants */
    setup_e0();
    g_now = 40000;
    g_dip = 0x10;
    pfu("AA AA E0 00 00");
    CHECK(pfu_reply(0)[3] == 2 && !pfu_channel_handoff_pending(), "SW1 OFF: E0 waits for the chord (2)");
    g_dip = 0x11;
    g_now += 100;
    pfu("AA AA E0 00 00");
    CHECK(pfu_reply(0)[3] == 0 && pfu_channel_handoff_pending(), "SW1 flipped ON: the next E0 is granted");
    g_dip = 0x10;

#if MAIN
    /* Vial: a critical write while locked is granted at once with SW1 ON */
    setup_keys();
    g_now = 100000;
    g_dip = 0x11;
    vial("05 00 00 06 52 21", "05 00 00 06 52 21");
    CHECK(keymap_get(0, 34) == 0x10000001u, "SW1 ON: critical Vial write (G = MO(1)) granted without the chord");
    vial("FE 08", "32*FF");
    vial("FE 06", "01 00 30*FF");
    CHECK(presence_led_state(g_now) == 2, "SW1 ON: Vial unlock granted at once (confirm blink)");
    /* SW1 OFF again: the next request waits for the chord */
    vial("FE 08", "32*FF");
    g_dip = 0x10;
    g_now += 20000;
    vial("05 00 00 06 00 05", "FF 00 00 06 00 05");
    CHECK(keymap_get(0, 34) == 0x10000001u && presence_led_state(g_now) == 4,
          "SW1 flipped OFF: refused, waits for the chord");

    /* Tide pairing: ON pairs without the chord; OFF on the next request needs the chord again (5) */
    setup_e0();
    g_now = 200000;
    char req[200];
    tide_pair_req(req, 100);
    g_dip = 0x11;
    pfu(req);
    CHECK(pfu_reply(0)[3] == 0 && ee_peek(0x08081700) == 0x50444954u, "SW1 ON: pairing stored without the chord");
    g_dip = 0x10;
    tide_pair_req(req, 50);
    g_now += 100;
    pfu(req);
    CHECK(pfu_reply(0)[3] == 5, "SW1 flipped OFF: pairing needs the chord (5)");
#endif
}


/* ---- 0xF0 diagnostic routing and the DIP SW5 gate (usb.md 7.5, 15; dip.md) -------------------------------- */

static void test_f0_gate(void)
{
    setup_e0();
    g_now = 300000;
    /* SW5 OFF: stock's unknown-command reply, nothing collected or reset */
    g_dip = 0x00;
    pfu("AA AA F0 02 03 00 00 1D");
    CHECK(g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\x99\x01\x00\x00", 6), "SW5 OFF: 55 55 99 01");
    bool zero = true;
    for (int i = 6; i < 64; i++) {
        zero &= pfu_reply(0)[i] == 0;
    }
    CHECK(zero, "SW5 OFF: all other bytes 0");
    pfu("AA AA F0 03 00");
    CHECK(pfu_reply(0)[2] == 0x99 && g_diag_resets == 0 && g_radio_clears == 0, "SW5 OFF: sub 0x03 not acted on");
    pfu("AA AA F0 05 00");
    zero = true;
    for (int i = 4; i < 64; i++) {
        zero &= pfu_reply(0)[i] == 0;
    }
    CHECK(g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\x99\x01", 4) && zero,
          "SW5 OFF: sub 0x05 (radio record) is an unknown command, nothing of the record sent");
    pfu("AA AA F0 06 00");
    zero = true;
    for (int i = 4; i < 64; i++) {
        zero &= pfu_reply(0)[i] == 0;
    }
    CHECK(g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\x99\x01", 4) && zero,
          "SW5 OFF: sub 0x06 (request log) is an unknown command, nothing of the log sent");
    /* SW5 ON (read at this request, no replug): answered */
    g_dip = 0x10;
    pfu("AA AA F0 02 03 03 00 02");
    CHECK(g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\xF0\x00\x02\x04\xB8\x0B\xB9\x0B", 10),
          "SW5 ON: 55 55 F0 00 02 04 + kind 3 values");
    pfu("AA AA F0 03 00");
    CHECK(!memcmp(pfu_reply(0), "\x55\x55\xF0\x00\x03\x00", 6) && g_diag_resets == 1 && g_radio_clears == 1,
          "SW5 ON: reset requested, radio record cleared");
    pfu("AA AA F0 05 00");
    bool rec = g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\xF0\x00\x05\x38", 6);
    for (int i = 0; i < 56; i++) {
        rec &= pfu_reply(0)[6 + i] == 0x40 + i;
    }
    CHECK(rec && pfu_reply(0)[62] == 0 && pfu_reply(0)[63] == 0, "SW5 ON: sub 0x05 = 55 55 F0 00 05 38 + the 56 record bytes");
    pfu("AA AA F0 05 01 00");
    CHECK(!memcmp(pfu_reply(0), "\x55\x55\xF0\x01\x05\x00", 6), "SW5 ON: sub 0x05 with len 1: status 1");
    pfu("AA AA F0 06 00");
    rec = g_last_reply_n == 1 && !memcmp(pfu_reply(0), "\x55\x55\xF0\x00\x06\x3A", 6);
    for (int i = 0; i < 58; i++) {
        rec &= pfu_reply(0)[6 + i] == 0x80 + i;
    }
    CHECK(rec, "SW5 ON: sub 0x06 = 55 55 F0 00 06 3A + the 58 log bytes (the whole report)");
    pfu("AA AA F0 06 01 00");
    CHECK(!memcmp(pfu_reply(0), "\x55\x55\xF0\x01\x06\x00", 6), "SW5 ON: sub 0x06 with len 1: status 1");
    pfu("AA AA F0 04 00");
    CHECK(!memcmp(pfu_reply(0), "\x55\x55\xF0\x00\x04\x16\xA0", 7) && pfu_reply(0)[27] == 0xB5 && pfu_reply(0)[28] == 0,
          "SW5 ON: timing, 22 bytes");
    pfu("AA AA F0 01 03 00 17 10");
    CHECK(!memcmp(pfu_reply(0), "\x55\x55\xF0\x01\x01\x00", 6), "SW5 ON: tide keys refused");
    g_dip = 0x00;
    pfu("AA AA F0 04 00");
    CHECK(pfu_reply(0)[2] == 0x99, "SW5 flipped OFF: unknown command again");
    pfu("AA AA F0 05 00");
    CHECK(pfu_reply(0)[2] == 0x99 && pfu_reply(0)[6] == 0, "SW5 flipped OFF: sub 0x05 unknown again");
    pfu("AA AA F0 06 00");
    CHECK(pfu_reply(0)[2] == 0x99 && pfu_reply(0)[6] == 0, "SW5 flipped OFF: sub 0x06 unknown again");
    /* other commands are unaffected by SW5 */
    g_dip = 0x10;
    pfu("AA AA 05 00 00");
    CHECK(!memcmp(pfu_reply(0), "\x55\x55\x05\x00\x00\x0C\x01\x00\x00\x00\x01\x00", 12),
          "0x05 reports SW5 ON, SW1/SW2 as Mac mode");
    /* one reply each; dropped like any request while replies are queued */
    g_auto_ready = false;
    g_ep_ready[ITF_VENDOR] = true;
    pfu("AA AA 87 00 02 01 00");
    pfu("AA AA F0 04 00");
    CHECK(g_last_reply_n == 0 && pfu_channel_queued() == 2, "0xF0 with replies queued: dropped");
    g_auto_ready = true;
#if MAIN
    /* a tide lease ends on 0xF0, as on any other vendor command */
    setup_e0();
    g_dip = 0x10;
    g_now = 400000; /* past the 10 s tide block of the commands above */
    pfu("AA AA F1 01 12 02 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00");
    CHECK(pfu_reply(0)[2] == 0xF1 && pfu_reply(0)[3] == 0, "tide hello answered");
    pfu("AA AA F0 04 00");
    CHECK(pfu_reply(0)[2] == 0xF0 && pfu_reply(0)[3] == 0, "0xF0 answered by the diagnostic, not tide");
    pfu("AA AA F1 01 12 02 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00");
    CHECK(pfu_reply(0)[3] == 4, "after 0xF0, tide hello is blocked (4): the lease ended");
#endif
}

/* 0x02 identity (1.1.0 on): a bound image answers with its unit; an unbound one with the keyboard's factory
 * identity block in the data EEPROM (type 0x310, revision 0x324, serial 0x328, valid when 0x350 = 0xAAAA). */
static void ee_put_str(uint32_t addr, const char *s, unsigned n)
{
    uint8_t *p = (uint8_t *)g_ee + (addr - DATA_EEPROM_BASE);
    memset(p, 0, n);
    memcpy(p, s, strlen(s) < n ? strlen(s) : n);
    memcpy(g_ee_shadow, g_ee, sizeof g_ee);
}

static void test_identity(void)
{
    setup_e0();
    ee_put_str(0x08080310, "PD-KB820WS", 20);
    ee_put_str(0x08080324, "A8", 4);
    ee_put_str(0x08080328, "EEPROMSERIAL0123", 16); /* all 16 bytes used: no terminator */
    ee_poke(0x08080350, 0x0000AAAAu);
    pfu("AA AA 02 00 00");
    const uint8_t *r = pfu_reply(0);
    CHECK(g_last_reply_n == 1 && r[2] == 0x02 && r[3] == 0, "0x02 answered");
    if (IKAROSU_UNIT_TYPE[0]) {
        CHECK(!memcmp(r + 6, IKAROSU_UNIT_TYPE, strlen(IKAROSU_UNIT_TYPE)) &&
                  !memcmp(r + 26, IKAROSU_UNIT_REVISION, strlen(IKAROSU_UNIT_REVISION)),
              "bound: the unit's type and revision, not the EEPROM's");
        return;
    }
    static const uint8_t type[20] = "PD-KB820WS";
    CHECK(!memcmp(r + 6, type, 20) && !memcmp(r + 26, "A8\0\0", 4) && !memcmp(r + 30, "EEPROMSERIAL0123", 16) &&
              !memcmp(r + 46, "\x0A\x02\x00\x00", 4),
          "unbound: type, revision and serial from the EEPROM identity block (16-byte serial, no overrun)");
    ee_poke(0x08080350, 0x00000000u);
    pfu("AA AA 02 00 00");
    r = pfu_reply(0);
    static const uint8_t blank[40];
    CHECK(r[3] == 0 && !memcmp(r + 6, blank, 40), "unbound, identity block not valid: blank type, revision, serial");
}

#if MAIN
#define TESTS_2                                                                                             \
    {"vial.md 11 request/response vectors", test_vial_vectors},                                              \
        {"vial.md 11 unlock sequence (gate, chord, critical window, seconds left)", test_vial_unlock},      \
        {"vial.md 11 conflict", test_vial_conflict},                                                         \
        {"vial.md 4 saves only when RAM changed", test_vial_saves},                                          \
        {"indicators.md 9 vectors and override trace", test_indicators},                                     \
        {"eeprom.md keymap slots (checksum, choice, save, power loss, retry)", test_keymap_store},           \
        {"eeprom.md tide pairing slots", test_tide_slots},                                                   \
        {"usb.md 7.4 PFU channel and the E0 handoff", test_e0},                                              \
        {"bada-tide on the channel (ANSI refusal, key announcements)", test_tide_reports},                   \
        {"dip.md SW1 presence bypass (E0, Vial critical write, tide pairing, flips)", test_sw1_bypass},      \
        {"usb.md 7.5 0xF0 routing and the SW5 gate", test_f0_gate},                                         \
        {"usb.md 7.4 0x02 identity (bound unit or the EEPROM's)", test_identity},
#else
#define TESTS_2                                                                                             \
    {"indicators.md 9 vectors", test_indicators},                                                            \
        {"usb.md 7.4 PFU channel and the E0 handoff", test_e0},                                              \
        {"dip.md SW1 presence bypass (E0, flips)", test_sw1_bypass},                                         \
        {"usb.md 7.5 0xF0 routing and the SW5 gate", test_f0_gate},                                         \
        {"usb.md 7.4 0x02 identity (bound unit or the EEPROM's)", test_identity},
#endif
