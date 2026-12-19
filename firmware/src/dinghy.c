/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, milestone 1, on Dinghy: a bonsai that is a Markov chain of notes. You water it with phrases, a key
 * walks it from the trunk and plays what it finds, days make it dream or dry out. The model is bonsai.c (no
 * hardware; tests/bonsai_test.c); this file is the panel, the screen and the sound. Below it Dinghy's platform.c and
 * kit_*.h are unchanged: updates, the USB rescue (OCT- at power-on), MIDI, USB audio, FM-1 Mirror, the backup.
 *
 *   keys       a walk from the trunk, transposed to the key pressed (a MIDI note in does the same); played by a
 *              2-operator FM voice in 16ths at the weather's tempo
 *   REC        pick up the watering can: keys add notes (8 at most), EDIT takes the last one out, REC pours (the
 *              phrase is learnt: +1 along its path, +25 water), HOME puts the can down
 *   SEQ        a day: the water drops; dry, the tree forgets its least-used tip once; else it dreams a branch
 *   KNOB 1     selects a branch (depth-first)        KNOB 2   the weather
 *   EDIT       twice: trims the selected branch and all above it (not the trunk)
 *   SCL        one note or a two-note phrase per branch (watering and dreams)
 *   OCT- OCT+  the octave (kept in flash)            HOME     cancel
 *   GLO        Dinghy's GLOBAL page (MIDI channel, sync, tempo, click; there REC taps the tempo, SCL = VIBE LINK)
 *   PLAY, PRESETS, MASTER, MIDI clock, pitch bend, CC 7, USB: as Dinghy
 * Not in this milestone: the pot's chord loop, the backdrop, the room, saving the tree.
 *
 * Rules of the road (the chip has no FPU and no libgcc): integers only, no float, no 64-bit division.
 * tests/host.c runs this file on a computer: the screen as a PNG, the sound as a WAV.
 * What platform.c and the kit offer: docs/API.md. The chip's rules: docs/RULES.md. */
#include <stdint.h>
static void app_idle(void);
static void clock_rt(uint32_t st);
#define LCD_IDLE app_idle                       /* while the screen's DMA runs: MIDI in (platform.c) */
#define MIDI_RT_HOOK(st) clock_rt(st)           /* clock and transport as they arrive (usb.c, midi_uart.c): kit_clock.h */
#define LCD_MIRROR 1                            /* what is painted also goes to FM-1 Mirror: kit_mirror.h */
#define APP_NAME "BONSAI"                       /* the rescue and the crash screen say this */
#define CV_MAX (240u * 204u)                    /* the tree is drawn in one canvas (98 KB of the pool) */
#include "platform.c"
#include "bonsai.c"                             /* the model (one compilation unit, as all of Dinghy) */
#if BOARD_SMK37
#include "smk_wheel.h"
#endif


/* ---- the sound (runs in the audio ISR: keep it short, no flash, no screen): four 2-operator FM voices (a carrier
 * and a modulator an octave above it, the index and the level falling away as a plucked note), and the walk's notes
 * started on the frame they are due. Everything here but the sq_pend hand-over is the ISR's own. */
#define NV 4u                                   /* voices */
#define FM_PEAK 14000                           /* a note's level, Q15 (a note has died away to 1 % when the next one starts) */
#define FM_ASTEP 162447                         /* the attack, 8 ms: (FM_PEAK << 12) / 353 frames */
#define FM_IDX_MIN (520 << 12)                  /* the index a note settles on */
static struct {
    uint32_t inc, ph;                           /* the carrier: phase step per frame (f * 2^32 / 44100), phase */
    uint32_t adec, idec;                        /* how fast the level and the index fall: 2^20 / frames */
    int32_t amp, idx;                           /* the level (Q15) and the index now, << 12 */
    volatile uint32_t atk;                      /* still rising */
} voice[NV];
/* a walk for the ISR: the main loop fills sq_pend while sq_busy is set, then counts sq_gen up; the ISR takes a copy */
static struct { uint8_t midi, l; } sq_pend[BN_MAX_WALK], sq_buf[BN_MAX_WALK];
static volatile uint32_t sq_pend_n, sq_pend_f16, sq_pend_idx, sq_gen, sq_busy, sq_kill;
static volatile uint32_t sq_note, sq_run;       /* for the main loop: the note sounding (MIDI + 1, 0 none); a walk runs */
static uint32_t sq_seen, sq_killed, sq_n, sq_i, sq_wait, sq_f16, sq_idx, sq_rr;
static volatile int32_t wheel_q12;              /* the SMK-37's pitch wheel, 1/4096 semitone (MIDI's bend: kit_midi.h) */
static volatile uint32_t click_on;              /* the click on the beat (the GLOBAL page) */
static uint32_t click_left, click_wait, click_inc, click_ph, vib_ph;
static const uint32_t INC_C9[12] = {            /* MIDI 120..131 (C9..B9); lower octaves shift right */
    815363807u, 863847862u, 915214929u, 969636441u, 1027294024u, 1088380105u,
    1153098554u, 1221665363u, 1294309365u, 1371273005u, 1452813141u, 1539201906u};

static int32_t sine(uint32_t ph)                /* a full cycle over 2^32 -> -32767..32767 (a refined parabola, ~0.1 %) */
{
    int32_t x = (int32_t)ph >> 16, ax = x < 0 ? -x : x, y, ay;
    y = (x * (32768 - ax)) >> 13;               /* 4x(1-|x|), Q15 */
    ay = y < 0 ? -y : y;
    y += ((((y * ay) >> 15) - y) * 7373) >> 15; /* + 0.225 (y|y| - y) */
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}

/* 24 times a quarter while the transport runs (kit_clock.h, in the ISR): a beat clicks, the bar's first one higher */
static void app_tick(uint32_t tick, uint32_t ofs)
{
    if (tick % 24u || !click_on) return;
    click_wait = ofs;
    click_left = 265;                           /* 6 ms */
    click_ph = 0;
    click_inc = tick % 96u ? 155826907u : 233740360u;   /* 1.6 kHz, 2.4 kHz */
}
#define CLOCK_TICK(tick, ofs) app_tick(tick, ofs)
#include "kit_clock.h"

/* the kit's MIDI in (kit_midi.h): a note on is a key (a walk, or a note into the can); the main loop takes them from
 * a queue, because they also arrive while the screen draws (LCD_IDLE) */
static uint8_t nq[16];
static uint32_t nq_w, nq_r;
static void note_in(uint32_t note) { if (nq_w - nq_r < 16u) nq[nq_w++ & 15u] = (uint8_t)note; }
static void all_off(void) { sq_kill++; }        /* (the ISR silences the voices and drops the walk) */
#define MIDI_NOTE(on, note, vel) do { if (on) note_in(note); } while (0)
#define MIDI_PANIC() all_off()
#include "kit_midi.h"

static void fm_on(uint32_t midi, uint32_t dur, uint32_t idx)   /* a note of dur frames (ISR) */
{
    uint32_t v = sq_rr++ % NV, a, d;
    if (!dur) dur = 1;
    a = 5041230u / dur + 1u;                    /* the level falls to 1/e in 0.208 dur (the prototype's ramp to
                                                 * 0.0001 over 1.6 dur), the index in 0.3 dur */
    d = 3495253u / dur + 1u;
    voice[v].inc = INC_C9[midi % 12u] >> (10u - midi / 12u);
    voice[v].adec = a > 100000u ? 100000u : a;  /* (so the products below stay in 32 bits) */
    voice[v].idec = d > 60000u ? 60000u : d;
    voice[v].idx = (int32_t)idx << 12;
    voice[v].atk = 1;                           /* (from the level it has: no click) */
}

static void fm_render(int32_t *out, uint32_t n, uint32_t scale, int32_t vol)
{
    uint32_t v, i;
    for (v = 0; v < NV; v++) {
        uint32_t ph = voice[v].ph, step = (uint32_t)(((uint64_t)voice[v].inc * scale) >> 16);   /* (int64 multiply: fine) */
        uint32_t adec = voice[v].adec, idec = voice[v].idec, atk = voice[v].atk;
        int32_t amp = voice[v].amp, idx = voice[v].idx;
        if (!atk && amp < 4096) { voice[v].amp = 0; continue; }   /* silent: costs nothing */
        for (i = 0; i < n; i++) {
            int32_t s;
            if (atk) { amp += FM_ASTEP; if (amp >= (FM_PEAK << 12)) { amp = FM_PEAK << 12; atk = 0; } }
            else { amp -= (((amp >> 12) * (int32_t)adec) >> 8) + 1; if (amp < 0) amp = 0; }
            if (idx > FM_IDX_MIN) idx -= ((idx >> 12) * (int32_t)idec) >> 8;
            ph += step;
            s = sine(ph + (uint32_t)(sine(ph << 1) * (idx >> 12)));   /* the modulator: twice the carrier */
            s = (((s * (amp >> 12)) >> 15) * vol) >> 15;
            out[2u * i] += s;                   /* L */
            out[2u * i + 1u] += s;              /* R */
        }
        voice[v].ph = ph;
        voice[v].amp = amp;
        voice[v].idx = idx;
        voice[v].atk = atk;
    }
}

static void app_audio(int32_t *out, uint32_t n)
{
    uint32_t i, scale, at = 0;
    int32_t pitch, vol;
    clock_audio(n);                             /* the transport first: its ticks for this block */
    pitch = bend_q12() + wheel_q12;
    vib_ph += 137130000u;                       /* the mod wheel's vibrato: 5.5 Hz (2^32 * 5.5 * 256 / 44100 a block) */
    pitch += (sine(vib_ph) * (int32_t)midi_mod) >> 11;   /* up to +-1/2 semitone (32767 * 127 >> 11 = 2031) */
    scale = pitch_q16(pitch);
    vol = midi_vol_q15();
    if (sq_kill != sq_killed) {                 /* all notes off */
        sq_killed = sq_kill;
        for (i = 0; i < NV; i++) { voice[i].amp = 0; voice[i].atk = 0; }
        sq_run = 0; sq_note = 0;
    }
    if (!sq_busy && sq_gen != sq_seen) {        /* a new walk: it takes over from the one that plays */
        sq_seen = sq_gen;
        sq_n = sq_pend_n > BN_MAX_WALK ? BN_MAX_WALK : sq_pend_n;
        for (i = 0; i < sq_n; i++) sq_buf[i] = sq_pend[i];
        sq_f16 = sq_pend_f16; sq_idx = sq_pend_idx;
        sq_i = 0; sq_wait = 0; sq_run = 1;
    }
    while (at < n) {                            /* render up to the next note's frame, start it, go on */
        uint32_t seg = n - at;
        if (sq_run) {
            if (!sq_wait) {
                if (sq_i < sq_n) {
                    sq_wait = (sq_buf[sq_i].l ? sq_buf[sq_i].l : 1u) * (sq_f16 ? sq_f16 : 1u);
                    fm_on(sq_buf[sq_i].midi, sq_wait, sq_idx);
                    sq_note = sq_buf[sq_i].midi + 1u;
                    sq_i++;
                } else { sq_run = 0; sq_note = 0; }
            }
            if (sq_run) {
                if (sq_wait < seg) seg = sq_wait;
                sq_wait -= seg;
            }
        }
        fm_render(out + 2u * at, seg, scale, vol);
        at += seg;
    }
    for (i = 0; i < n && click_left; i++) {     /* the click */
        int32_t s;
        if (click_wait) { click_wait--; continue; }
        click_ph += click_inc;
        s = sine(click_ph) * (int32_t)click_left / 1060;   /* (fades out) */
        out[2u * i] += s;
        out[2u * i + 1u] += s;
        click_left--;
    }
}

/* ---- the walk to the ISR (main loop) */
static void seq_send(const bn_wnote_t *nt, uint32_t n, uint32_t f16, uint32_t idx)
{
    uint32_t i;
    sq_busy = 1;                                /* (the ISR leaves sq_pend alone meanwhile) */
    for (i = 0; i < n && i < BN_MAX_WALK; i++) {
        int32_t m = nt[i].midi;
        while (m < 24) m += 12;                 /* what the voice can play */
        while (m > 108) m -= 12;
        sq_pend[i].midi = (uint8_t)m;
        sq_pend[i].l = nt[i].l ? nt[i].l : 1u;
    }
    sq_pend_n = i; sq_pend_f16 = f16; sq_pend_idx = idx;
    sq_busy = 0;
    sq_gen = sq_gen + 1u;
}
static int quiet(void)                          /* nothing sounds, not even a note dying away */
{
    uint32_t v;
    if (sq_run || sq_gen != sq_seen) return 0;
    for (v = 0; v < NV; v++)
        if (voice[v].atk || voice[v].amp) return 0;
    return 1;
}

#include "kit_link.h"                           /* the FM-1 as the VIBE FM's controller */
#include "kit_mirror.h"                         /* FM-1 Mirror: the screen on a computer */
#define BACKUP_STOP() (all_off(), clock_stop())
#include "kit_backup.h"                         /* the backup page: settings, blobs, slots to a file and back */

/* ---- what survives a power-off (Dinghy's settings; the tree itself is not saved in this milestone) */
#define SET_VER 2u
static struct { uint8_t oct, ch, ver, sync_int, tempo, click, link, pad; } set = {0, 0, SET_VER, 0, 120, 0, 0, 0};

static void set_check(void)
{
    if ((int8_t)set.oct < -2 || (int8_t)set.oct > 2) set.oct = 0;
    if (set.ch > 16u) set.ch = 0;
    if (set.tempo < 40u || set.tempo > 240u) set.tempo = 120;
    set.sync_int &= 1u; set.click &= 1u;
    if (set.link > 1u) set.link = 0;            /* (CONTROL is never where a power-on starts) */
}
static void set_load(void)
{
    if (settings_load(&set, sizeof set) || set.ver != SET_VER) {   /* 0.5 kept the octave and the channel only */
        struct { uint8_t oct, ch; } old;
        uint8_t oct = 0, ch = 0;
        if (!settings_load(&old, sizeof old)) oct = old.oct, ch = old.ch;
        set.oct = oct; set.ch = ch; set.ver = SET_VER; set.sync_int = 0; set.tempo = 120; set.click = 0; set.link = 0;
    }
    set_check();
}

/* ---- the tree, the can, and what the panel does to them (main loop) */
enum { M_TREE, M_CAN };                         /* the screen: the tree, or the watering can (REC) */
#define D_TOP 1u                                /* what has to be drawn again */
#define D_MAIN 2u
#define D_BOT 4u
#define D_ALL 7u
static bonsai_t bs;
static uint32_t mode, scr = D_ALL, seeded;
static uint32_t arm_until, glow_until, note_until;   /* ms (0: not running): the trim is armed, the watered path
                                                      * glows, the bottom line shows note_txt */
static int8_t hand[BN_MAX_PHRASE];              /* the can: the keys played, semitones from middle C */
static uint32_t nhand;
static char note_txt[48];
static const uint16_t BRIGHT[BN_NWEATHER] = {14603, 14603, 14603, 18775, 9387, 7301, 31291};   /* the FM index a note
                                                 * starts with: the prototype's bright / 2 rad * 2^32 / 2 pi / 32768 */
#define KEY0 53u                                /* key 0 = F3 */

static char *put(char *p, const char *a) { while (*a) *p++ = *a++; *p = 0; return p; }
static char *put_u(char *p, uint32_t v)
{
    char b[10];
    uint32_t n = 0;
    do { b[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) *p++ = b[--n];
    *p = 0;
    return p;
}
static uint32_t after(uint32_t ms) { return (fm1_ms + ms) | 1u; }
static int due(uint32_t until) { return until && (int32_t)(fm1_ms - until) >= 0; }
static char *notice(uint32_t ms)                /* the bottom line says note_txt for a while: write it after this */
{
    note_until = after(ms);
    scr |= D_BOT;
    note_txt[0] = 0;
    return note_txt;
}

static void on_key(int32_t key)                 /* a key, in semitones from middle C (at octave 0) */
{
    if (!seeded) {                              /* the first key: when it came makes this tree's chances its own */
        seeded = 1;
        bs.rng ^= fm1_ms * 2654435761u;
        if (!bs.rng) bs.rng = 1;
    }
    if (mode == M_CAN) {                        /* a note into the can */
        bn_wnote_t n;
        if (nhand >= BN_MAX_PHRASE) { put(notice(1400), "THE CAN IS FULL"); return; }
        hand[nhand++] = (int8_t)key;
        n.midi = (int16_t)(60 + 12 * bs.octave + key); n.l = 1; n.node = 0;
        seq_send(&n, 1, 11025, BRIGHT[BN_CALM]);   /* it sounds, a quarter of a second */
        scr |= D_ALL;
        return;
    }
    bonsai_play(&bs, key);                      /* a walk from the trunk, and the ISR plays it in 16ths */
    seq_send(bs.walk.notes, bs.walk.nnotes, 661500u / BN_WEATHER[bs.weather].bpm, BRIGHT[bs.weather]);   /* 44100 * 60 / 4 / bpm */
    scr |= D_MAIN;
}

static void rec_button(void)
{
    bn_note_t ph[BN_MAX_PHRASE];
    bn_water_t r;
    uint32_t i;
    char *p;
    arm_until = 0;
    scr |= D_ALL;
    if (mode == M_TREE) { mode = M_CAN; nhand = 0; note_until = 0; return; }   /* pick up the can */
    mode = M_TREE;
    if (!nhand) { put(notice(1400), "THE CAN WAS EMPTY"); return; }
    for (i = 0; i < nhand; i++) {               /* pour: degrees from the root key, an eighth each */
        ph[i].d = (int8_t)bonsai_semi_to_deg(hand[i] - (int32_t)bs.root);
        ph[i].l = 2;
    }
    bonsai_water(&bs, ph, nhand, &r);
    nhand = 0;
    glow_until = after(2500);
    p = notice(r.stopped ? 3000 : 1800);
    if (r.stopped == 1u) { put(p, "TOO TALL: THE REST WAS DROPPED"); return; }
    if (r.stopped == 2u) { put(p, "FORK FULL: TRIM ONE FIRST"); return; }
    if (r.stopped == 3u) { put(p, "POT FULL: TRIM TO MAKE ROOM"); return; }
    p = put(p, "WATERED: ");
    p = put_u(p, r.made); p = put(p, " NEW, ");
    p = put_u(p, r.grew); p = put(p, " GREW");
    if (r.adopted) put(p, ", DREAM KEPT");
}

static void edit_button(void)
{
    char *p;
    if (mode == M_CAN) {                        /* take the last note out */
        if (nhand) { nhand--; scr |= D_ALL; } else put(notice(1400), "THE CAN IS EMPTY");
        return;
    }
    scr |= D_MAIN | D_BOT;
    if (bs.selected == 0) { arm_until = 0; put(notice(1400), "CANNOT CUT THE TRUNK"); return; }
    if (arm_until) {                            /* the second press: cut */
        arm_until = 0;
        bonsai_trim(&bs, bs.selected);
        put(notice(1400), "TRIMMED");
        return;
    }
    arm_until = after(2500);
    note_until = 0;
    p = put(note_txt, "EDIT AGAIN TO CUT ");
    bonsai_phrase_name(p, bs.n[bs.selected].ph, bs.n[bs.selected].nph);
}

static void day_button(void)
{
    bn_day_t d;
    char *p;
    arm_until = 0;
    bonsai_day(&bs, &d);
    scr |= D_ALL;
    p = put(notice(2500), "DAY ");
    p = put_u(p, bs.day);
    switch (d.what) {
    case BN_DAY_FORGOT_ONE: p = put(p, " DRY: FORGOT ONE "); bonsai_phrase_name(p, d.ph, d.nph); break;
    case BN_DAY_FORGOT_ALL: p = put(p, " DRY: LOST "); bonsai_phrase_name(p, d.ph, d.nph); break;
    case BN_DAY_NOTHING: put(p, " DRY: WATER IT"); break;
    case BN_DAY_COLD: put(p, " TOO COLD TO DREAM"); break;
    case BN_DAY_DREAMS_OFF: break;
    default:
        if (d.dreamt + d.again) { p = put(p, d.dreamt ? " DREAMT " : " DREAMT AGAIN "); bonsai_phrase_name(p, d.ph, d.nph); }
        else if (d.noroom) put(p, " NO ROOM FOR A DREAM");
    }
}

/* ---- the screen: a status line (0..17), the tree or the can (18..221), a line for the selected branch or a
 * notice (222..239); or Dinghy's GLOBAL page. Each part is drawn again only when it changed (scr). */
#define C_ACC RGB(180, 140, 255)                /* lilac, as the logo */
#define C_OFF RGB(110, 110, 110)
#define C_TXT RGB(216, 220, 217)
#define C_RULE RGB(52, 52, 52)
#define C_BRANCH RGB(150, 112, 80)              /* wood */
#define C_PATH RGB(255, 168, 48)                /* the last walk */
#define C_DREAM RGB(150, 110, 235)              /* a branch the tree dreamt */
#define C_DLEAF RGB(205, 170, 255)
#define C_LEAF RGB(95, 178, 106)
#define C_LEAF_DRY RGB(176, 146, 78)
#define C_LEAF_ICE RGB(169, 205, 215)
#define C_WATER RGB(150, 215, 255)              /* the path just watered; the can */
#define C_ARMED RGB(255, 90, 60)
#define MAIN_Y 18u
#define MAIN_H 204u
#define ROOT_X 120                              /* in the canvas: the trunk stands on the soil at SOIL_Y and forks at ROOT_Y */
#define SOIL_Y 184
#define ROOT_Y 156
#define TOP_Y 12

static int32_t lx[BN_MAX_NODES], ly[BN_MAX_NODES], la[BN_MAX_NODES];   /* where a branch ends (1/16 px), its angle (1/65536 turn) */
static uint8_t lorder[BN_MAX_NODES];

static void layout_at(uint32_t n, int32_t f)    /* f: the size, Q8 (the prototype's layoutAt, in integers) */
{
    static const uint16_t LEN[BN_MAX_DEPTH] = {394, 347, 305, 269, 236, 208, 183, 161};   /* 28 * 0.88^depth, 1/16 px */
    int32_t lean = bs.weather == BN_WIND ? 1356 : bs.weather == BN_STORM ? 2086 : 0;      /* 0.13, 0.2 rad */
    uint32_t j, i;
    lx[0] = ROOT_X * 16; ly[0] = ROOT_Y * 16; la[0] = -16384;   /* straight up */
    for (j = 1; j < n; j++) {
        uint32_t id = lorder[j], p = bs.n[id].parent, k = bs.n[p].nkids, depth = bs.n[id].depth;
        int32_t spread = 7510 - (int32_t)bs.n[p].depth * 730, a, len, c2 = bs.n[id].c > 7 ? 14 : bs.n[id].c * 2;
        for (i = 0; i < k; i++)
            if (bs.n[p].kids[i] == id) break;
        if (spread < 2503) spread = 2503;       /* 0.72 - 0.07 depth, at least 0.24 rad */
        a = la[p] + spread * (2 * (int32_t)i - ((int32_t)k - 1)) / 2;
        a += ((int32_t)((id * 2654435761u) % 100u) - 50) * 25;   /* each branch its own small bend, +-0.12 rad */
        a += lean * (int32_t)depth / 3;
        len = ((LEN[(depth ? depth : 1u) - 1u] + c2 * 16) * f) >> 8;
        la[id] = a;
        lx[id] = lx[p] + ((sine(((uint32_t)a << 16) + 1073741824u) * len) >> 15);   /* cos */
        ly[id] = ly[p] + ((sine((uint32_t)a << 16) * len) >> 15);
    }
}
static void layout(uint32_t n)                  /* shrink a big tree so that it fits */
{
    int32_t f = 307, g;                         /* (1.2 times the prototype's lengths: this tree has the whole screen) */
    uint32_t j;
    layout_at(n, f);
    for (j = 1; j < n; j++) {
        int32_t x = lx[lorder[j]], y = ly[lorder[j]];
        if (y < TOP_Y * 16) { g = (ROOT_Y - TOP_Y) * 16 * 307 / (ROOT_Y * 16 - y); if (g < f) f = g; }
        if (x < 10 * 16) { g = (ROOT_X - 10) * 16 * 307 / (ROOT_X * 16 - x); if (g < f) f = g; }
        if (x > 230 * 16) { g = (230 - ROOT_X) * 16 * 307 / (x - ROOT_X * 16); if (g < f) f = g; }
    }
    if (f < 307) layout_at(n, f);
}

static uint32_t isq(uint32_t v) { uint32_t r = 0; while ((r + 1u) * (r + 1u) <= v) r++; return r; }
static void thick(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t w, uint16_t c)   /* cv_line, w wide */
{
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int32_t dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy, guard = 600, h = w / 2;
    while (guard--) {
        int32_t e2 = 2 * err;
        cv_rect(x0 - h, y0 - h, w, w, c);
        if (x0 == x1 && y0 == y1) break;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}
static void disc(int32_t x, int32_t y, int32_t r, uint16_t c)
{
    int32_t dy;
    for (dy = -r; dy <= r; dy++) {
        int32_t h = (int32_t)isq((uint32_t)(r * r - dy * dy));
        cv_rect(x - h, y + dy, 2 * h + 1, 1, c);
    }
}
static void ring(int32_t x, int32_t y, int32_t r, uint16_t c)
{
    uint32_t a;
    for (a = 0; a < 96u; a++)
        cv_pset(x + ((sine(a * 44739243u + 1073741824u) * r + 16384) >> 15), y + ((sine(a * 44739243u) * r + 16384) >> 15), c);
}
static int32_t width(int32_t c, uint32_t depth) /* a branch's thickness by its count (the prototype's branchW; 0: the trunk) */
{
    int32_t s = (int32_t)isq((uint32_t)(c < 0 ? 0 : c > 400 ? 400 : c) * 256u) * 13 / 10, w;   /* 1.3 sqrt(c), 1/16 px */
    if (!depth) w = 64 + (s > 96 ? 96 : s);
    else w = 13 + s + (8 - (int32_t)depth) * 3;
    w = (w + 8) >> 4;
    return w < 1 ? 1 : w > 10 ? 10 : w;
}
static void blit_strips(uint32_t y)             /* the canvas to the screen, 64 rows a transfer (as Dinghy's strips) */
{
    uint32_t r;
    for (r = 0; r < cv_h; r += 64u)
        lcd_blit(0, y + r, cv_w, cv_h - r > 64u ? 64u : cv_h - r, cv_px + r * cv_w);
}

static void draw_tree(void)
{
    uint8_t mark[BN_MAX_NODES];                 /* 1: on the last walk, 2: just watered */
    uint32_t n = bonsai_dfs(&bs, lorder), j, d, glow = glow_until != 0;
    uint16_t leaf = bs.water < 15 ? C_LEAF_DRY : bs.weather == BN_FROST ? C_LEAF_ICE : C_LEAF;
    uint16_t soil = bs.water > 70 ? RGB(40, 30, 22) : bs.water > 25 ? RGB(70, 54, 40) : RGB(120, 100, 72);
    layout(n);
    for (j = 0; j < BN_MAX_NODES; j++) mark[j] = 0;
    for (j = 0; j < bs.walk.npath; j++) mark[bs.walk.path[j]] |= 1u;
    for (j = 0; j < bs.walk.ngraft; j++) mark[bs.walk.graft[j][1]] |= 4u;   /* (a graft's target counts as touched) */
    for (j = 0; glow && j < bs.nwatered; j++)
        if (bs.n[bs.watered[j]].alive) mark[bs.watered[j]] |= 2u;
    cv_begin(240, MAIN_H, C_BLACK);
    cv_rect(ROOT_X - 34, SOIL_Y + 6, 68, 12, RGB(107, 63, 42));   /* the pot; the soil is dark when wet, pale when dry */
    cv_rect(ROOT_X - 42, SOIL_Y, 84, 6, RGB(138, 82, 54));
    cv_rect(ROOT_X - 38, SOIL_Y - 3, 76, 3, soil);
    thick(ROOT_X, SOIL_Y - 2, lx[0] >> 4, ly[0] >> 4, width(bs.n[0].c, 0), mark[0] & 2u ? C_WATER : mark[0] & 1u ? C_PATH : C_BRANCH);
    for (d = 1; d <= BN_MAX_DEPTH; d++)         /* thin twigs over thick boughs */
        for (j = 1; j < n; j++) {
            uint32_t id = lorder[j], p = bs.n[id].parent;
            uint16_t c;
            if (bs.n[id].depth != d) continue;
            c = mark[id] & 2u ? C_WATER : (mark[id] & 1u) && (mark[p] & 5u) ? C_PATH : bs.n[id].dream ? C_DREAM : C_BRANCH;
            thick(lx[p] >> 4, ly[p] >> 4, lx[id] >> 4, ly[id] >> 4, width(bs.n[id].c, d), c);
        }
    for (j = 1; j < n; j++) {                   /* leaves on the tips, bigger with the count */
        uint32_t id = lorder[j];
        int32_t r = 3 + (bs.n[id].c > 3 ? 3 : bs.n[id].c), x = lx[id] >> 4, y = ly[id] >> 4;
        uint16_t c = bs.n[id].dream ? C_DLEAF : leaf;
        if (bs.n[id].nkids) continue;
        disc(x - r / 2, y, r - 1, c); disc(x + r / 2, y - 1, r - 1, c); disc(x, y - r / 2 - 1, r - 1, c);
    }
    if (bs.n[bs.selected].alive) {              /* the selected branch: a white ring; red and bigger while the trim is armed */
        int32_t x = lx[bs.selected] >> 4, y = ly[bs.selected] >> 4;
        if (arm_until) { ring(x, y, 9, C_ARMED); ring(x, y, 8, C_ARMED); ring(x, y, 7, C_ARMED); }
        else { ring(x, y, 7, C_WHITE); ring(x, y, 6, C_WHITE); }
    }
    blit_strips(MAIN_Y);
}

static char *put_hand(char *p)                  /* the can's notes as degrees from the root key */
{
    uint32_t i;
    *p = 0;
    for (i = 0; i < nhand; i++) {
        if (i) *p++ = ' ';
        p = bonsai_deg_name(p, bonsai_semi_to_deg(hand[i] - (int32_t)bs.root));
    }
    return p;
}

static void draw_can(void)                      /* the watering can: eight places for notes, and what the buttons do */
{
    uint32_t i;
    char s[8];
    cv_begin(240, MAIN_H, C_BLACK);
    cv_text((240 - text_w(&FONT_L, "WATERING CAN")) / 2, 8, &FONT_L, "WATERING CAN", C_WATER);
    for (i = 0; i < BN_MAX_PHRASE; i++) {
        int32_t x = 12 + (int32_t)(i % 4u) * 55, y = 56 + (int32_t)(i / 4u) * 38;
        uint16_t c = i < nhand ? C_WATER : C_RULE;
        cv_rect(x, y, 51, 32, c);
        cv_rect(x + 2, y + 2, 47, 28, i < nhand ? RGB(10, 40, 66) : C_BLACK);
        if (i >= nhand) continue;
        bonsai_deg_name(s, bonsai_semi_to_deg(hand[i] - (int32_t)bs.root));
        cv_text(x + (51 - text_w(&FONT_S, s)) / 2, y + 8, &FONT_S, s, C_WHITE);
    }
    cv_text((240 - text_w(&FONT_S, "KEYS ADD NOTES")) / 2, 142, &FONT_S, "KEYS ADD NOTES", C_TXT);
    cv_text((240 - text_w(&FONT_S, "REC POURS  EDIT TAKES ONE OUT")) / 2, 162, &FONT_S, "REC POURS  EDIT TAKES ONE OUT", C_OFF);
    cv_text((240 - text_w(&FONT_S, "HOME PUTS THE CAN DOWN")) / 2, 182, &FONT_S, "HOME PUTS THE CAN DOWN", C_OFF);
    blit_strips(MAIN_Y);
}

static void draw_top(void)                      /* the day, the water, the weather and its tempo; or the can */
{
    static const char *const NAME[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    char l[32], r[24], *p;
    if (mode == M_CAN) {
        p = put(l, "CAN "); p = put_u(p, nhand); put(p, "/8");
        p = put(r, "ROOT "); put(p, NAME[bs.root % 12u]);
    } else {
        p = put(l, "DAY "); p = put_u(p, bs.day); p = put(p, "  H2O "); put_u(p, (uint32_t)bs.water);
        p = put(r, BN_WEATHER[bs.weather].name); *p++ = ' '; put_u(p, BN_WEATHER[bs.weather].bpm);
    }
    cv_begin(240, MAIN_Y, C_BLACK);
    cv_text(4, 0, &FONT_S, l, C_TXT);
    cv_text(236 - text_w(&FONT_S, r), 0, &FONT_S, r, mode == M_CAN ? C_WATER : C_ACC);
    cv_rect(0, 17, 240, 1, C_RULE);
    cv_blit(0, 0);
}

static void draw_bot(void)                      /* a notice, the armed trim, the can's notes, or the selected branch */
{
    char s[48], *p = s;
    uint16_t c = C_TXT;
    const char *t = s;
    if (note_until) t = note_txt, c = C_WHITE;
    else if (mode == M_CAN) { if (nhand) put_hand(s); else t = "PLAY A PHRASE", c = C_OFF; }
    else if (arm_until) t = note_txt, c = C_ARMED;
    else {
        const bn_node_t *a = &bs.n[bs.selected];
        p = put(p, "SEL ");
        p = bonsai_phrase_name(p, a->ph, a->nph);
        p = put(p, "  x"); p = put_u(p, (uint32_t)(a->c < 0 ? 0 : a->c));
        p = put(p, a->dream ? "  DREAM" : bs.selected ? "" : "  TRUNK");
        if (bs.size == 2u) put(p, "  [2]");     /* (branches grow as two-note phrases: SCL) */
    }
    cv_begin(240, 18, C_BLACK);
    cv_rect(0, 0, 240, 1, C_RULE);
    cv_text(4, 2, &FONT_S, t, c);
    cv_blit(0, 222);
}

static void draw_head(void)                     /* the GLOBAL page's head */
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 18, 240, &FONT_L, APP_NAME, C_ACC, 1);
    draw_text_box(0, 52, 240, &FONT_S, "markov  v" APP_VER, C_OFF, 1);
}

static void draw_status(int32_t oct, uint32_t ch)
{
    char s[24], *p = put(s, "OCT ");
    *p++ = oct < 0 ? '-' : '+';
    *p++ = (char)('0' + (oct < 0 ? -oct : oct));
    p = put(p, "  MIDI ");
    if (ch) { p = put(p, "CH "); put_u(p, ch); } else put(p, "OMNI");
    draw_text_box(0, 212, 240, &FONT_S, s, C_OFF, 1);
}

static void draw_global(void)                   /* the GLOBAL page, all of it */
{
    char s[40], *p;
    lcd_fill(0, 82, 240, 130, C_BLACK);
    draw_text_box(0, 82, 240, &FONT_S, "GLOBAL", C_ACC, 1);
    p = put(s, "K1 MIDI CH   ");
    if (set.ch) put_u(p, set.ch); else put(p, "OMNI");
    draw_text_box(0, 106, 240, &FONT_S, s, C_TXT, 1);
    draw_text_box(0, 124, 240, &FONT_S, set.sync_int ? "K2 SYNC  INTERNAL" : "K2 SYNC  AUTO", C_TXT, 1);
    p = put(s, "K3 TEMPO  ");
    put_u(p, set.tempo);
    draw_text_box(0, 142, 240, &FONT_S, s, C_TXT, 1);
    draw_text_box(0, 160, 240, &FONT_S, set.click ? "K4 CLICK  ON" : "K4 CLICK  OFF", C_TXT, 1);
#if !BOARD_SMK37
    p = put(s, "SCL VIBE LINK  ");
    put(p, LINK_NAME[link_mode % 3u]);
    draw_text_box(0, 178, 240, &FONT_S, s, C_TXT, 1);
#endif
    draw_text_box(0, 196, 240, &FONT_S, "REC = TAP   GLO = BACK", C_OFF, 1);
}

/* ---- MIDI in: from the main loop, and from app_idle while the screen draws (idle_ok) */
static uint32_t idle_ok;
static void app_idle(void)
{
    if (idle_ok) midi_poll(1);                  /* (notes only queue up: note_in) */
}

static void app_main(void)
{
    uint32_t prev = 0, k, t_change = 0, dirty = 0, status_drawn = ~0u;
    uint32_t page = 0, page_drawn = ~0u;        /* page: 0 the tree, 1 GLOBAL */
    uint8_t held[27] = {0};                     /* the note each key sent */
#if BOARD_SMK37
    uint8_t ext_note[FM1_NKEY] = {0};
    smk_pw_t wheel = {0};
#endif
    set_load();
    midi_ch = set.ch;
    clk_tempo = set.tempo;
    clock_set_sync(set.sync_int);
    click_on = set.click;
    link_set(set.link);
    bonsai_init(&bs, 2024);                     /* a seedling: only the trunk */
    bs.octave = (int8_t)set.oct;

    for (;;) {
        uint32_t keys, down, up, rel, b, lit = 0, st;
        int32_t oct = (int8_t)set.oct, e;
        uint32_t base = (uint32_t)((int32_t)KEY0 + 12 * oct);
        if (mirror_poll()) {                    /* FM-1 Mirror opened (or rows were lost): everything drawn again */
            scr = D_ALL;
            status_drawn = page_drawn = ~0u;
        }
        if (backup_poll()) { platform_poll(); continue; }   /* a restore from the backup page: nothing else runs */
        platform_poll();
        clock_poll();

        if (link_mode == 2u) {                  /* VIBE LINK CONTROL: the panel is the VIBE's */
            int32_t o = oct;
            if (link_control(&o)) { scr = D_ALL; status_drawn = page_drawn = ~0u; prev = fm1_in.notes; }
            if (o != oct) { set.oct = (uint8_t)o; bs.octave = (int8_t)o; dirty = 1; t_change = fm1_ms; }
            set.link = link_mode;
            midi_poll(0);                       /* (MIDI in plays nothing here) */
            nq_r = nq_w;
            all_off();
            continue;
        }

        keys = fm1_in.notes;                    /* bit k: key k (0 = F3 .. 26 = G5) */
        down = keys & ~prev;
        up = prev & ~keys;
        prev = keys;
        for (k = 0; k < 27u; k++) {             /* a key goes out as its note (and back in through note_in: a walk) */
#if BOARD_SMK37
            uint32_t vel = fm1_in.key_vel[SMK_KEY_F3 + k];
#else
            uint32_t vel = 100;
#endif
            if (down >> k & 1u) { held[k] = (uint8_t)(base + k); key_note(1, held[k], vel); }
            if (up >> k & 1u) key_note(0, held[k], 0);
        }
#if BOARD_SMK37
        while ((e = smk_extkey_take()) >= 0) {  /* the keys left and right of the FM-1's 27: key << 8 | velocity */
            uint32_t key = (uint32_t)e >> 8, vel = (uint32_t)e & 0x7Fu;
            if (key >= FM1_NKEY) continue;
            if (vel) { ext_note[key] = (uint8_t)(base + key - SMK_KEY_F3); key_note(1, ext_note[key], vel); }
            else if (ext_note[key]) { key_note(0, ext_note[key], 0); ext_note[key] = 0; }
        }
        wheel_q12 = smk_pw_bend(&wheel, fm1_in.wheel[0], fm1_ms);   /* 1/4096 semitone */
#endif

        b = fm1_input_edges(&rel);              /* buttons pressed since the last call (bit = button id) */
        link_buttons(b, rel);                   /* (VIBE LINK ON: they go out as well) */
        link_master();
        if (b & (1u << BTN_OCT_DOWN | 1u << BTN_OCT_UP)) {
            char *p;
            bonsai_octave_step(&bs, b & (1u << BTN_OCT_UP) ? 1 : -1);
            if (bs.octave != oct) { set.oct = (uint8_t)bs.octave; dirty = 1; t_change = fm1_ms; }
            p = put(notice(1400), bs.octave < 0 ? "OCT -" : "OCT +");
            put_u(p, (uint32_t)(bs.octave < 0 ? -bs.octave : bs.octave));
        }
        if (b & (1u << BTN_PLAY)) clock_toggle();
        if (b & (1u << BTN_GLO)) page ^= 1u;
        if (b & (1u << BTN_HOME)) {             /* cancel: the GLOBAL page, the can, the armed trim */
            if (page) page = 0;
            else if (mode == M_CAN) { mode = M_TREE; nhand = 0; scr = D_ALL; put(notice(1400), "CAN PUT DOWN"); }
            else if (arm_until) { arm_until = 0; scr |= D_MAIN | D_BOT; }
        }
        if ((e = link_enc_take(ENC_PRESETS)) != 0) {   /* detents turned since the last call */
            int32_t c = (int32_t)set.ch + e;
            set.ch = (uint8_t)(c < 0 ? 0 : c > 16 ? 16 : c);
            dirty = 1; t_change = fm1_ms; page_drawn = ~0u;
        }
        if (page == 1u) {                       /* GLOBAL */
            int32_t c;
            uint32_t chg = 0;
            if ((e = link_enc_take(ENC_KNOB1)) != 0) { c = (int32_t)set.ch + e; set.ch = (uint8_t)(c < 0 ? 0 : c > 16 ? 16 : c); chg = 1; }
            if ((e = link_enc_take(ENC_KNOB2)) != 0) { set.sync_int = e > 0; clock_set_sync(set.sync_int); chg = 1; }
            if ((e = link_enc_take(ENC_KNOB3)) != 0) { c = (int32_t)set.tempo + e; set.tempo = (uint8_t)(c < 40 ? 40 : c > 240 ? 240 : c); clk_tempo = set.tempo; chg = 1; }
            if ((e = link_enc_take(ENC_KNOB4)) != 0) { set.click = e > 0; click_on = set.click; chg = 1; }
            if (b & (1u << BTN_REC)) { clock_tap(); set.tempo = (uint8_t)clk_tempo; chg = 1; }
            if (b & (1u << BTN_SEL)) { link_set(link_mode + 1u); set.link = link_mode; chg = 1; }
            if (chg) { dirty = 1; t_change = fm1_ms; page_drawn = ~0u; }
            if (link_mode == 2u) { all_off(); continue; }
        } else {                                /* the tree and the can */
            if (b & (1u << BTN_REC)) rec_button();
            if (b & (1u << BTN_EDIT)) edit_button();
            if (b & (1u << BTN_SEQ) && mode == M_TREE) day_button();
            if (b & (1u << BTN_SEL)) {          /* SCL: a note or a two-note phrase per branch */
                bs.size = bs.size == 2u ? 1 : 2;
                put(notice(1800), bs.size == 2u ? "BRANCH: 2-NOTE PHRASE" : "BRANCH: 1 NOTE");
            }
            if ((e = link_enc_take(ENC_KNOB1)) != 0 && mode == M_TREE) {   /* KNOB 1: the next branch, depth-first */
                bonsai_select_step(&bs, e);
                arm_until = 0; note_until = 0;
                scr |= D_MAIN | D_BOT;
            }
            if ((e = link_enc_take(ENC_KNOB2)) != 0 && mode == M_TREE) {   /* KNOB 2: the weather */
                bonsai_weather_step(&bs, e);
                scr |= D_TOP | D_MAIN;          /* (the wind leans the tree, the frost pales its leaves) */
            }
        }
        midi_ch = set.ch;

        midi_poll(0);
        oct = (int8_t)set.oct;
        base = (uint32_t)((int32_t)KEY0 + 12 * oct);
        while (nq_r != nq_w)                    /* the notes that came in: the panel's keys and MIDI */
            on_key((int32_t)nq[nq_r++ & 15u] - 60 - 12 * oct);

        if (due(note_until)) { note_until = 0; scr |= D_BOT; }
        if (due(glow_until)) { glow_until = 0; scr |= D_MAIN; }
        if (due(arm_until)) { arm_until = 0; scr |= D_MAIN | D_BOT; }

        if ((st = sq_note) != 0u && st - 1u >= base && st - 1u < base + 27u)   /* the walk's note now, on its key */
            lit = 1u << (st - 1u - base);
        for (k = 0; k < 27u; k++)
            fm1_led_key(KEY_LED(k), lit >> k & 1u);
        fm1_led_key(BTN_OCT_DOWN, oct < 0);
        fm1_led_key(BTN_OCT_UP, oct > 0);
        fm1_led_key(BTN_GLO, page == 1u);
        fm1_led_key(BTN_REC, page == 0u && mode == M_CAN);
        fm1_led_key(BTN_EDIT, page == 0u && arm_until != 0u);
        fm1_led_key(BTN_SEL, page == 0u && bs.size == 2u);
        {
            static uint32_t beat_seen, beat_t;   /* PLAY: lit while it runs, out for a moment on each beat */
            if (clk_ui_beat != beat_seen) { beat_seen = clk_ui_beat; beat_t = fm1_ms; }
            fm1_led_key(BTN_PLAY, clk_run && fm1_ms - beat_t > 90u);
        }

        idle_ok = 1;                            /* the drawing below may read MIDI meanwhile (LCD_IDLE) */
        if (page != (page_drawn & 0xFFu) || page_drawn == ~0u) {
            page_drawn = page;
            if (page == 1u) { draw_head(); draw_global(); status_drawn = ~0u; }
            else scr = D_ALL;
        }
        if (page == 0u) {                       /* redraw only what changed */
            uint32_t todo = scr;
            scr = 0;
            if (todo & D_TOP) draw_top();
            if (todo & D_MAIN) { if (mode == M_CAN) draw_can(); else draw_tree(); }
            if (todo & D_BOT) draw_bot();
        } else if ((st = (uint32_t)(oct + 2) | (uint32_t)set.ch << 4) != status_drawn) { status_drawn = st; draw_status(oct, set.ch); }
        idle_ok = 0;

        if (dirty && quiet() && !clk_run && fm1_ms - t_change > 2000u) {   /* 2 s after the change, silent and stopped (an
                                                 * erase stalls the sound and the clock) */
            set_check();
            settings_save(&set, sizeof set);
            dirty = 0;
        }
    }
}
