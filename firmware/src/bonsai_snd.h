/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, the sound: everything that runs in the audio interrupt (docs/RULES.md: integers only, no flash, no
 * screen, no waiting), and the few calls the main loop hands it work with. Included by dinghy.c after platform.c and
 * bonsai.c; it brings kit_clock.h and kit_midi.h in itself.
 *
 *   the walks      four 2-operator FM voices (a carrier, a modulator an octave above it, the index and the level falling
 *                  away as a plucked note). A walk's notes start on the frame they are due; while the transport runs
 *                  they start on its 16ths. Wind and storm sway every other note late (the prototype's swing)
 *   the backdrop   while the transport runs (PLAY, or a MIDI master's START), from the prototype's BACKDROP table:
 *                  the pad plays the pot's chord loop (two detuned saws a note through a low-pass, slow in and out),
 *                  drums by the weather's 16-step patterns (kick, snare, hat, frost bells from the chord that sounds,
 *                  rain drops, a storm's thunder every 64 steps), a texture (rain, wind, rumble)
 *   the clock      kit_clock.h at the weather's tempo (or a MIDI master's): its tick 6, 12, 18, 0 of a quarter is a 16th
 *
 * The main loop and the ISR share only what is marked: a walk, the backdrop's programme and a preview chord go over
 * as "fill while busy is set, then count the generation up" (the ISR takes a copy when it sees a new number); single
 * words otherwise, one writer each.
 *
 * Levels. The prototype's gains are kept as they are and scaled once: a walk's note peaks at FM_PEAK (as milestone 1),
 * the backdrop's bus puts a gain of 1.0 at BD_UNIT * level (level 0..10; 10 is just under full scale for the kick).
 * The cost is measured in dinghy.c (perf[]); the worst case (storm, pad + beat, four walk voices) is in the README. */

#define NVW 4u                                  /* the walks' voices */
#define NV 7u                                   /* and: 4, 5 the frost bells, 6 the snare's body */
#define V_BELL 4u
#define V_SNARE 6u
#define FM_PEAK 14000                           /* a walk's note, Q15 */
#define FM_IDX_MIN2 2086                        /* the index a note settles on, times the ratio in halves (0.05 f) */
#define BD_UNIT 3360                            /* the backdrop's bus: a prototype gain of 1.0 at level 1, in output units
                                                 * (0.07 a level, 48000 for 1.0) */
#define BD_CTL 16u                              /* the backdrop's envelopes move every 16 frames */
#define NPAD 3u                                 /* pad layers: the chord that sounds, the one that fades, a preview */
#define NDROP 3u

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
static uint32_t midi_inc(uint32_t midi) { return INC_C9[midi % 12u] >> (10u - (midi > 131u ? 10u : midi / 12u)); }

/* ---- shared with the main loop */
static struct { uint8_t midi, l; } sq_pend[BN_MAX_WALK], sq_buf[BN_MAX_WALK];   /* a walk for the ISR */
static volatile uint32_t sq_pend_n, sq_pend_f16, sq_pend_idx, sq_pend_swing, sq_gen, sq_busy, sq_kill;
static volatile uint32_t sq_note, sq_run, sq_at;   /* for the main loop: the note sounding (MIDI + 1, 0 none), a walk
                                                    * runs, which of its notes sounds (index + 1) */
typedef struct { uint8_t bars, n, nb, pad; uint8_t midi[4], bell[4]; } bd_stone_t;   /* a stone: its chord, its bells */
typedef struct { bd_stone_t st[BN_MAX_STONES]; uint32_t n, weather; } bd_prog_t;
static bd_prog_t bd_pend, bd_prog;              /* the backdrop's programme: the loop as notes, the weather */
static volatile uint32_t bd_gen, bd_busy;
static struct { uint32_t n, k1, k2; uint8_t midi[4]; } pv_pend;   /* a chord to preview (the pot screen) */
static volatile uint32_t pv_gen, pv_busy;
static volatile uint32_t bd_style = 3, bd_level = 6;   /* 0 off, 1 pad, 2 beat, 3 pad + beat; 0..10 */
static volatile uint32_t bd_step, bd_runs;      /* the ISR writes: 16ths since the transport started; starts so far */
static volatile uint32_t bd_busy_voices;        /* the ISR writes: something of the backdrop still sounds */
static volatile int32_t wheel_q12;              /* the SMK-37's pitch wheel, 1/4096 semitone (MIDI's bend: kit_midi.h) */
static volatile uint32_t click_on;              /* the click on the beat (the GLOBAL page) */

/* ---- the ISR's own */
static struct {
    uint32_t inc, ph, minc, mph;                /* the carrier and the modulator: phase step per frame (f * 2^32 / 44100), phase */
    uint32_t adec, idec;                        /* how fast the level and the index fall: 2^20 / frames */
    int32_t amp, idx, peak, imin, astep;        /* the level (Q15) and the index now, << 12; the peak, the index's floor, the attack's step */
    uint32_t bus;                               /* 0: a walk (pitch bend, MIDI volume), 1: the backdrop (its level) */
    volatile uint32_t atk;                      /* still rising */
} voice[NV];
static uint32_t sq_seen, sq_killed, sq_n, sq_i, sq_wait, sq_f16, sq_idx, sq_rr, sq_swing;
static uint32_t sq_steps, sq_wait16;            /* the walk goes by the transport's 16ths; 16ths until its next note */
static uint32_t sq_dly_on, sq_dly, sq_dly_i, sq_dly_dur;   /* a swung note waits for its frame */
static uint32_t click_left, click_wait, click_inc, click_ph, vib_ph;
static uint32_t ev16, ev16_ofs, ev16_step;      /* a 16th falls in this block, at this frame */
static uint32_t bd_seen, pv_seen, bd_was_run, bd_ctl, bd_bell_rr, snd_rng = 0x9E3779B9u, nz_seed = 12345u;

typedef struct {                                /* a pad layer: saws through two one-pole low-passes */
    uint32_t ph[8], inc[8], n;
    uint32_t state;                             /* 0 off, 1 in, 2 held, 3 out */
    uint32_t env, g_atk, g_rel;                 /* Q24, 1.0 = the pad's level; a factor per BD_CTL frames */
    uint32_t hold;                              /* frames until it lets go */
    int32_t lp1, lp2, k1, k2, g;                /* the filters (Q4, Q11), the gain now */
} pad_t;
static pad_t pad[NPAD];
typedef struct {                                /* noise through a state-variable filter, a level that dies away */
    int32_t lo, bd, f, q;                       /* Q12 */
    uint32_t env, g;                            /* Q24; a factor per BD_CTL frames (0: held, the texture) */
    int32_t peak, a;                            /* the prototype's gain, Q15; the level now, output units */
    uint32_t on, lp, wait;                      /* lp: the low-pass output, else the band (to a peak gain of 1); frames until it starts */
} nz_t;
static nz_t nz_snare, nz_thunder, nz_tex, nz_drop[NDROP];
static struct { uint32_t ph, inc, env, on, n; int32_t peak, a; } kick;
static struct { uint32_t env, on; int32_t lp, peak, a; } hat;
static uint32_t tex_kind, tex_lfo;              /* the texture that sounds (BN_TEX_...) */

#define G_ATK_09 16818586u                      /* 450^(16 / (T * 44100)), Q24: the pad comes in over 0.9 s ... */
#define G_ATK_005 17537684u                     /* ... a preview over 0.05 s */
#define G_REL_18 16756569u                      /* out over 1.8 s, a preview over 0.6 s */
#define G_REL_06 16715352u
#define G_KICK 16604914u                        /* (0.0001 / peak)^(16 / (T * 44100)): the kick dies away in 0.32 s */
#define G_SNARE 16456300u                       /* 0.16 s */
#define G_HAT 15522997u                         /* 0.035 s */
#define G_DROP 15047968u                        /* 0.025 s */
#define G_THUNDER 16755062u                     /* 2.5 s */
#define ENV_ONE 16777216u
#define ENV_OFF 2000u                           /* -78 dB: gone */
static const uint16_t PAD_K[BN_NWEATHER][2] = {  /* the pad's low-pass by the weather's brightness: 300 + 2400 bright Hz at
                                                 * Q 0.4 is two real poles, at half and at twice that; 1 - exp(-2 pi f / fs), Q11 */
    {160, 568}, {300, 960}, {127, 463}, {208, 712}, {84, 316}, {239, 801}, {192, 666}};
static const uint16_t PV_K[BN_NWEATHER][2] = {   /* a preview: at least 0.4 bright */
    {176, 618}, {300, 960}, {176, 618}, {208, 712}, {176, 618}, {239, 801}, {192, 666}};

static uint32_t snd_rnd(void)                   /* the sound's own chances (the tree's are the model's) */
{
    uint32_t x = snd_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return snd_rng = x;
}
static uint32_t mul24(uint32_t v, uint32_t g) { return (uint32_t)(((uint64_t)v * g) >> 24); }   /* (int64 multiply: fine) */
static int32_t svf_f(uint32_t hz) { return sine(hz * 48696u) >> 2; }   /* 2 sin(pi f / fs), Q12 */

/* 24 times a quarter while the transport runs (kit_clock.h, in the ISR): a 16th for the backdrop and the walks; a
 * beat clicks, the bar's first one higher */
static void app_tick(uint32_t tick, uint32_t ofs)
{
    if (tick % 6u == 0u) { ev16 = 1; ev16_ofs = ofs; ev16_step = tick / 6u; }
    if (tick % 24u || !click_on) return;
    click_wait = ofs;
    click_left = 265;                           /* 6 ms */
    click_ph = 0;
    click_inc = tick % 96u ? 155826907u : 233740360u;   /* 1.6 kHz, 2.4 kHz */
}
#define CLOCK_TICK(tick, ofs) app_tick(tick, ofs)
#include "kit_clock.h"
#include "kit_midi.h"

/* ---- FM voices */
static void fm_on(uint32_t v, uint32_t midi, uint32_t dur, uint32_t idx, uint32_t r2, int32_t peak, uint32_t bus)
{                                               /* a note of dur frames; r2: the modulator's ratio in halves; idx:
                                                 * the prototype's bright / ratio rad * 2^32 / 2 pi / 32768 */
    uint32_t a, d;
    if (!dur) dur = 1;
    if (peak < 16) peak = 16;
    a = 5041230u / dur + 1u;                    /* the level falls to 1/e in 0.208 dur (the prototype's ramp to
                                                 * 0.0001 over 1.6 dur), the index in 0.3 dur */
    d = 3495253u / dur + 1u;
    voice[v].inc = midi_inc(midi);
    voice[v].minc = (voice[v].inc >> 1) * r2;
    voice[v].adec = a > 100000u ? 100000u : a;  /* (so the products below stay in 32 bits) */
    voice[v].idec = d > 60000u ? 60000u : d;
    voice[v].idx = (int32_t)idx << 12;
    voice[v].imin = (int32_t)(FM_IDX_MIN2 / r2) << 12;
    voice[v].peak = peak << 12;
    voice[v].astep = (peak << 12) / 353 + 1;    /* the attack, 8 ms */
    voice[v].bus = bus;
    voice[v].atk = 1;                           /* (from the level it has: no click) */
}

static void fm_render(int32_t *out, uint32_t n, uint32_t scale, int32_t vol, int32_t bdg)
{
    uint32_t v, i;
    for (v = 0; v < NV; v++) {
        uint32_t ph = voice[v].ph, mph = voice[v].mph, step = voice[v].inc, mstep = voice[v].minc;
        uint32_t adec = voice[v].adec, idec = voice[v].idec, atk = voice[v].atk;
        int32_t amp = voice[v].amp, idx = voice[v].idx, peak = voice[v].peak, imin = voice[v].imin, astep = voice[v].astep;
        int32_t g = voice[v].bus ? bdg : vol;
        if (!atk && amp < 4096) { voice[v].amp = 0; continue; }   /* silent: costs nothing */
        if (!voice[v].bus) {                    /* the bend, the wheel, the vibrato */
            step = (uint32_t)(((uint64_t)step * scale) >> 16);
            mstep = (uint32_t)(((uint64_t)mstep * scale) >> 16);
        }
        for (i = 0; i < n; i++) {
            int32_t s;
            if (atk) { amp += astep; if (amp >= peak) { amp = peak; atk = 0; } }
            else { amp -= (((amp >> 12) * (int32_t)adec) >> 8) + 1; if (amp < 0) amp = 0; }
            if (idx > imin) idx -= ((idx >> 12) * (int32_t)idec) >> 8;
            ph += step;
            mph += mstep;
            s = sine(ph + (uint32_t)(sine(mph) * (idx >> 12)));
            s = (((s * (amp >> 12)) >> 15) * g) >> 15;
            out[2u * i] += s;                   /* L */
            out[2u * i + 1u] += s;              /* R */
        }
        voice[v].ph = ph; voice[v].mph = mph;
        voice[v].amp = amp; voice[v].idx = idx; voice[v].atk = atk;
    }
}

/* ---- the backdrop's voices */
static void pad_on(const uint8_t *midi, uint32_t n, uint32_t hold, uint32_t k1, uint32_t k2, uint32_t g_atk, uint32_t g_rel)
{
    uint32_t i, best = 0, score = ~0u;
    pad_t *p;
    for (i = 0; i < NPAD; i++) {                /* a free layer, else the faintest one that is fading, else the faintest */
        uint32_t s = !pad[i].state ? 0u : (pad[i].state == 3u ? 1u : 0x40000000u) + (pad[i].env >> 2);
        if (s < score) { score = s; best = i; }
    }
    p = &pad[best];
    if (n > 4u) n = 4;
    for (i = 0; i < n; i++) {                   /* two saws a note, 7 cents under and 6 over */
        uint32_t inc = midi_inc(midi[i]);
        p->inc[2u * i] = (uint32_t)(((uint64_t)inc * 65272u) >> 16);
        p->inc[2u * i + 1u] = (uint32_t)(((uint64_t)inc * 65764u) >> 16);
        p->ph[2u * i] = snd_rnd(); p->ph[2u * i + 1u] = snd_rnd();
    }
    p->n = 2u * n;
    p->env = ENV_ONE / 450u;
    p->g_atk = g_atk; p->g_rel = g_rel;
    p->hold = hold;
    p->k1 = (int32_t)k1; p->k2 = (int32_t)k2;
    p->lp1 = p->lp2 = 0;
    p->g = 0;
    p->state = n ? 1u : 0u;
}
static void pad_render(pad_t *p, int32_t *out, uint32_t m)
{
    int32_t lp1 = p->lp1, lp2 = p->lp2, k1 = p->k1, k2 = p->k2, g = p->g;
    uint32_t i, v, n = p->n;
    for (i = 0; i < m; i++) {
        int32_t x = 0, s;
        for (v = 0; v < n; v++) { p->ph[v] += p->inc[v]; x += (int32_t)p->ph[v] >> 19; }   /* +-4096 a saw */
        x <<= 4;
        lp1 += ((x - lp1) * k1) >> 11;
        lp2 += ((lp1 - lp2) * k2) >> 11;
        s = (lp2 * g) >> 16;
        out[2u * i] += s;
        out[2u * i + 1u] += s;
    }
    p->lp1 = lp1; p->lp2 = lp2;
}
static void nz_on(nz_t *z, int32_t f, int32_t q, uint32_t lp, int32_t peak, uint32_t g, uint32_t wait)
{
    z->f = f; z->q = q; z->lp = lp; z->peak = peak; z->g = g; z->wait = wait;
    z->lo = z->bd = 0;
    z->env = ENV_ONE;
    z->a = 0;
    z->on = 1;
}
static void nz_render(nz_t *z, int32_t *out, uint32_t m)
{
    int32_t lo = z->lo, bd = z->bd, f = z->f, q = z->q, a = z->a;
    uint32_t x = nz_seed, i, lp = z->lp;
    for (i = 0; i < m; i++) {
        int32_t hi, y;
        x = x * 1664525u + 1013904223u;         /* white noise, +-8192 */
        lo += (f * bd) >> 12;
        hi = ((int32_t)x >> 18) - lo - ((q * bd) >> 12);
        bd += (f * hi) >> 12;
        y = lp ? lo : (bd * q) >> 12;
        y = (y * a) >> 13;
        out[2u * i] += y;
        out[2u * i + 1u] += y;
    }
    nz_seed = x;
    z->lo = lo; z->bd = bd;
}
static int32_t bd_amp(int32_t peak, uint32_t env, int32_t bdg)   /* a prototype gain (Q15) at env (Q24) on the bus */
{
    return (((peak * (int32_t)(env >> 9)) >> 15) * bdg) >> 15;
}
static void nz_ctl(nz_t *z, int32_t bdg)
{
    if (!z->on) return;
    if (z->wait) { z->wait = z->wait > BD_CTL ? z->wait - BD_CTL : 0u; z->a = 0; return; }
    z->a = bd_amp(z->peak, z->env, bdg);
    if (z->g) {
        z->env = mul24(z->env, z->g);
        if (z->env < ENV_OFF) z->on = 0;
    }
}

static void bd_control(int32_t bdg)             /* every BD_CTL frames: the envelopes, the texture */
{
    uint32_t i, want, busy = 0;
    for (i = 0; i < NPAD; i++) {
        pad_t *p = &pad[i];
        if (!p->state) continue;
        busy = 1;
        if (p->state == 1u) {
            p->env = mul24(p->env, p->g_atk);
            if (p->env >= ENV_ONE) { p->env = ENV_ONE; p->state = 2; }
        } else if (p->state == 3u) {
            p->env = mul24(p->env, p->g_rel);
            if (p->env < ENV_ONE / 450u) p->state = 0;
        }
        if (p->state && p->state != 3u) {
            if (p->hold > BD_CTL) p->hold -= BD_CTL;
            else p->state = 3;
        }
        p->g = bd_amp(1475, p->env, bdg);       /* 0.045 a saw */
    }
    if (kick.on) {
        busy = 1;
        if (kick.n < 8u) kick.a = bd_amp(kick.peak, ENV_ONE / 8u * (kick.n + 1u), bdg);   /* 3 ms in */
        else {
            kick.a = bd_amp(kick.peak, kick.env, bdg);
            kick.env = mul24(kick.env, G_KICK);
            if (kick.env < ENV_OFF) kick.on = 0;
        }
        kick.n++;
        if (kick.inc > 4090445u) kick.inc = mul24(kick.inc, 16717718u);   /* 150 Hz to 42 Hz in 0.13 s */
    }
    if (hat.on) {
        busy = 1;
        hat.a = bd_amp(hat.peak, hat.env, bdg);
        hat.env = mul24(hat.env, G_HAT);
        if (hat.env < ENV_OFF) hat.on = 0;
    }
    nz_ctl(&nz_snare, bdg);
    nz_ctl(&nz_thunder, bdg);
    for (i = 0; i < NDROP; i++) nz_ctl(&nz_drop[i], bdg);
    busy |= nz_snare.on | nz_thunder.on | nz_drop[0].on | nz_drop[1].on | nz_drop[2].on;

    /* the texture: the weather's, while the transport runs and the beat is on; one at a time, faded */
    want = clk_run && bd_style >= 2u ? BN_BACKDROP[bd_prog.weather % BN_NWEATHER].tex : (uint32_t)BN_TEX_NONE;
    if (want != tex_kind) {                     /* the old one out first (0.4 s), then the new one in */
        nz_tex.env -= (nz_tex.env * 59u) >> 16;
        if (nz_tex.env < ENV_OFF || !nz_tex.on) {
            tex_kind = want;
            nz_tex.on = want != BN_TEX_NONE;
            nz_tex.env = 0; nz_tex.lo = nz_tex.bd = 0; nz_tex.g = 0; nz_tex.wait = 0;
            if (want == BN_TEX_RAIN) { nz_tex.f = 1851; nz_tex.q = 6827; nz_tex.lp = 0; nz_tex.peak = 1638; }        /* 3200 Hz, Q 0.6, 0.05 */
            if (want == BN_TEX_WIND) { nz_tex.f = 408; nz_tex.q = 1365; nz_tex.lp = 0; nz_tex.peak = 3932; }         /* 700 Hz, Q 3, 0.12 */
            if (want == BN_TEX_RUMBLE) { nz_tex.f = 64; nz_tex.q = 5851; nz_tex.lp = 1; nz_tex.peak = 11469; }       /* 110 Hz low-pass, Q 0.7, 0.35 */
        }
    } else if (nz_tex.on) {
        nz_tex.env += ((ENV_ONE - nz_tex.env) * (tex_kind == BN_TEX_RAIN ? 40u : tex_kind == BN_TEX_WIND ? 24u : 30u)) >> 16;
        if (tex_kind == BN_TEX_WIND) {          /* the wind's band sways: 700 +- 450 Hz, a round in 11 s */
            tex_lfo += 140244u;
            nz_tex.f = ((700 + ((sine(tex_lfo) * 450) >> 15)) * 598) >> 10;
        }
    }
    if (nz_tex.on) { nz_tex.a = bd_amp(nz_tex.peak, nz_tex.env, bdg); busy = 1; }
    bd_busy_voices = busy;
}

static void bd_render(int32_t *out, uint32_t n, int32_t bdg)
{
    while (n) {
        uint32_t m = n < bd_ctl ? n : bd_ctl, i;
        for (i = 0; i < NPAD; i++)
            if (pad[i].state) pad_render(&pad[i], out, m);
        if (kick.on) {
            uint32_t ph = kick.ph, inc = kick.inc;
            int32_t a = kick.a;
            for (i = 0; i < m; i++) {
                int32_t s;
                ph += inc;
                s = (sine(ph) * a) >> 15;
                out[2u * i] += s;
                out[2u * i + 1u] += s;
            }
            kick.ph = ph;
        }
        if (hat.on) {                           /* noise above 7.5 kHz */
            uint32_t x = nz_seed;
            int32_t lp = hat.lp, a = hat.a;
            for (i = 0; i < m; i++) {
                int32_t w, s;
                x = x * 1664525u + 1013904223u;
                w = (int32_t)x >> 18;
                lp += ((w - lp) * 2689) >> 12;
                s = ((w - lp) * a) >> 13;
                out[2u * i] += s;
                out[2u * i + 1u] += s;
            }
            nz_seed = x; hat.lp = lp;
        }
        if (nz_snare.on) nz_render(&nz_snare, out, m);
        if (nz_thunder.on) nz_render(&nz_thunder, out, m);
        if (nz_tex.on) nz_render(&nz_tex, out, m);
        for (i = 0; i < NDROP; i++)
            if (nz_drop[i].on && !nz_drop[i].wait) nz_render(&nz_drop[i], out, m);
        out += 2u * m;
        n -= m;
        bd_ctl -= m;
        if (!bd_ctl) { bd_control(bdg); bd_ctl = BD_CTL; }
    }
}

/* ---- the walk's notes */
static void sq_fire(uint32_t i, uint32_t dur)
{
    fm_on(sq_rr++ % NVW, sq_buf[i].midi, dur, sq_idx, 4, FM_PEAK, 0);
    sq_note = sq_buf[i].midi + 1u;
    sq_at = i + 1u;
}
static uint32_t sq_next(uint32_t f16)           /* the walk's next note is due; returns its length in 16ths */
{
    uint32_t l = sq_buf[sq_i].l ? sq_buf[sq_i].l : 1u, sway = 0;
    if (sq_dly_on) { sq_dly_on = 0; sq_fire(sq_dly_i, sq_dly_dur); }   /* (one still waiting: now) */
    if (sq_swing && (sq_i & 1u))                /* every other note late by up to swing of a 16th */
        sway = (uint32_t)(((uint64_t)snd_rnd() * (sq_swing * f16 / 100u)) >> 32);
    if (sway) { sq_dly_on = 1; sq_dly = sway; sq_dly_i = sq_i; sq_dly_dur = l * f16; }
    else sq_fire(sq_i, l * f16);
    sq_i++;
    return l;
}
static void sq_end(void) { sq_run = 0; sq_note = 0; sq_at = 0; }

/* ---- a 16th of the transport: the walk's next note, the backdrop's step */
static void bd_on_step(uint32_t step)
{
    const bn_backdrop_t *B = &BN_BACKDROP[bd_prog.weather % BN_NWEATHER];
    const bd_stone_t *st = &bd_prog.st[0];
    uint32_t s = step & 15u, off = 0, total = 0, i, style = bd_style, f16 = clk_q ? clk_q / 4u : 6890u, v;
    bd_step = step;
    if (sq_run && sq_steps) {
        if (!sq_wait16) { if (sq_i < sq_n) sq_wait16 = sq_next(f16); else sq_end(); }
        if (sq_wait16) sq_wait16--;
    }
    for (i = 0; i < bd_prog.n; i++) total += bd_prog.st[i].bars;
    if (!total) return;
    off = (step >> 4) % total;                  /* the stone that sounds in this bar, and how far into it */
    for (i = 0; i < bd_prog.n; i++) {
        if (off < bd_prog.st[i].bars) { st = &bd_prog.st[i]; break; }
        off -= bd_prog.st[i].bars;
    }
#define HIT(p) ((p)[s] == 'x' ? 2u : (p)[s] == 'o' ? 1u : 0u)   /* a hit, a soft one (half) */
    if (style >= 2u) {
        if ((v = HIT(B->kick)) != 0u) {
            kick.ph = 0; kick.inc = 14608732u; kick.env = ENV_ONE; kick.n = 0; kick.a = 0;
            kick.peak = (int32_t)(14745u * v);  /* 0.9 */
            kick.on = 1;
        }
        if ((v = HIT(B->snare)) != 0u) {        /* noise around 1.9 kHz and a short body */
            nz_on(&nz_snare, 1105, 5120, 0, (int32_t)(8192u * v), G_SNARE, 0);
            fm_on(V_SNARE, 52, 2205, 10430, 2, (int32_t)(1966u * v), 1);
        }
        if ((v = HIT(B->hat)) != 0u) { hat.env = ENV_ONE; hat.peak = (int32_t)(2949u * v); hat.a = 0; hat.on = 1; }
        if ((v = HIT(B->bell)) != 0u && st->nb)   /* frost: a tone of the chord that sounds, two octaves up */
            fm_on(V_BELL + (bd_bell_rr++ & 1u), st->bell[snd_rnd() % st->nb], 57471, 14901, 7, (int32_t)(1966u * v), 1);
        if (B->tex == BN_TEX_RAIN)
            for (i = 0; i < NDROP; i++)
                if (snd_rnd() < 1932735283u)    /* 0.45: a drop somewhere in this 16th, 2.2 to 5.7 kHz */
                    nz_on(&nz_drop[i], svf_f(2200u + snd_rnd() % 3500u), 455, 0, (int32_t)(3932u + snd_rnd() % 3932u), G_DROP,
                          (uint32_t)(((uint64_t)snd_rnd() * f16) >> 32));
        if (bd_prog.weather == BN_STORM && (step & 63u) == 0u) nz_on(&nz_thunder, 175, 7782, 1, 29491, G_THUNDER, 0);   /* 300 Hz, 0.9 */
    }
#undef HIT
    if ((style & 1u) && s == 0u && off == 0u) { /* the stone's chord, for as long as the stone */
        uint32_t dur = st->bars * 16u * f16, hold = dur > 39690u + 17640u ? dur - 17640u : 39690u;   /* it lets go 0.4 s early */
        pad_on(st->midi, st->n, hold, PAD_K[bd_prog.weather % BN_NWEATHER][0], PAD_K[bd_prog.weather % BN_NWEATHER][1], G_ATK_09, G_REL_18);
    }
}

static void audio_run(int32_t *out, uint32_t n)
{
    uint32_t i, scale, at = 0;
    int32_t pitch, vol, bdg;
    clock_audio(n);                             /* the transport first: its ticks for this block */
    pitch = bend_q12() + wheel_q12;
    vib_ph += 137130000u;                       /* the mod wheel's vibrato: 5.5 Hz (2^32 * 5.5 * 256 / 44100 a block) */
    pitch += (sine(vib_ph) * (int32_t)midi_mod) >> 11;   /* up to +-1/2 semitone (32767 * 127 >> 11 = 2031) */
    scale = pitch_q16(pitch);
    vol = midi_vol_q15();
    bdg = (int32_t)(bd_level > 10u ? 10u : bd_level) * BD_UNIT;
    if (sq_kill != sq_killed) {                 /* all notes off: everything silent */
        sq_killed = sq_kill;
        for (i = 0; i < NV; i++) { voice[i].amp = 0; voice[i].atk = 0; }
        for (i = 0; i < NPAD; i++) pad[i].state = 0;
        for (i = 0; i < NDROP; i++) nz_drop[i].on = 0;
        kick.on = hat.on = nz_snare.on = nz_thunder.on = 0;
        sq_dly_on = 0;
        sq_end();
    }
    if (!bd_busy && bd_gen != bd_seen) { bd_seen = bd_gen; bd_prog = bd_pend; }   /* the loop or the weather changed */
    if (!pv_busy && pv_gen != pv_seen) {        /* a chord to hear (the pot): 0.05 s in, held 0.1 s, 0.6 s out */
        pv_seen = pv_gen;
        pad_on(pv_pend.midi, pv_pend.n, 4410, pv_pend.k1, pv_pend.k2, G_ATK_005, G_REL_06);
    }
    if (clk_run && !bd_was_run) bd_runs = bd_runs + 1u;
    if (!clk_run && bd_was_run) {               /* the transport stopped: the pads let go */
        for (i = 0; i < NPAD; i++)
            if (pad[i].state == 1u || pad[i].state == 2u) pad[i].state = 3;
        ev16 = 0;
    }
    bd_was_run = clk_run;
    if (!sq_busy && sq_gen != sq_seen) {        /* a new walk: it takes over from the one that plays */
        sq_seen = sq_gen;
        sq_n = sq_pend_n > BN_MAX_WALK ? BN_MAX_WALK : sq_pend_n;
        for (i = 0; i < sq_n; i++) sq_buf[i] = sq_pend[i];
        sq_f16 = sq_pend_f16 ? sq_pend_f16 : 1u; sq_idx = sq_pend_idx; sq_swing = sq_pend_swing;
        sq_i = 0; sq_wait = 0; sq_wait16 = 0; sq_dly_on = 0; sq_run = 1;
        sq_steps = clk_run;                     /* (while the transport runs: from its next 16th, on its 16ths) */
    }
    if (sq_steps && !clk_run) { sq_steps = 0; sq_wait = 0; }   /* (the transport stopped under it: on by frames) */
    while (at < n) {                            /* render up to the next event's frame, do it, go on */
        uint32_t seg = n - at;
        if (ev16 && ev16_ofs <= at) { ev16 = 0; bd_on_step(ev16_step); }
        if (sq_dly_on && !sq_dly) { sq_dly_on = 0; sq_fire(sq_dly_i, sq_dly_dur); }
        if (sq_run && !sq_steps && !sq_wait) {
            if (sq_i < sq_n) sq_wait = sq_next(sq_f16) * sq_f16;
            else sq_end();
        }
        if (ev16 && ev16_ofs - at < seg) seg = ev16_ofs - at;
        if (sq_dly_on && sq_dly < seg) seg = sq_dly;
        if (sq_run && !sq_steps && sq_wait < seg) seg = sq_wait;
        if (!seg) seg = 1;                      /* (never: every wait above is at least a frame) */
        fm_render(out + 2u * at, seg, scale, vol, bdg);
        bd_render(out + 2u * at, seg, bdg);
        if (sq_dly_on) sq_dly -= seg;
        if (sq_run && !sq_steps) sq_wait -= seg;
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

/* ---- the main loop's side */
static void seq_send(const bn_wnote_t *nt, uint32_t n, uint32_t f16, uint32_t idx, uint32_t swing)   /* a walk to the ISR */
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
    sq_pend_n = i; sq_pend_f16 = f16; sq_pend_idx = idx; sq_pend_swing = swing;
    sq_busy = 0;
    sq_gen = sq_gen + 1u;
}
static uint32_t chord_midi(const bonsai_t *s, const bn_stone_t *st, uint8_t midi[4])   /* a stone's chord on the root key,
                                                 * in the weather's register (the prototype's chordMidis) */
{
    int8_t d[4];
    uint32_t n = bonsai_chord(st, d), i;
    for (i = 0; i < n; i++) {
        int32_t m = 48 + (int32_t)s->root + BN_BACKDROP[s->weather % BN_NWEATHER].shift + bonsai_deg_to_semi(d[i]);
        midi[i] = (uint8_t)(m < 24 ? 24 : m > 108 ? 108 : m);
    }
    return n;
}
static void bd_send(const bonsai_t *s)          /* the loop and the weather to the ISR: after either changed, or the root */
{
    uint32_t i, k;
    bd_busy = 1;
    for (i = 0; i < s->nloop && i < BN_MAX_STONES; i++) {
        bd_stone_t *o = &bd_pend.st[i];
        int8_t d[4];
        o->bars = s->loop[i].bars;
        o->n = (uint8_t)chord_midi(s, &s->loop[i], o->midi);
        o->nb = (uint8_t)bonsai_chord(&s->loop[i], d);
        for (k = 0; k < o->nb; k++) {           /* the bells: the chord's tones in one octave, two above the walks */
            int32_t dd = d[k] % 7, m = 60 + 12 * s->octave + (int32_t)s->root + 24 + bonsai_deg_to_semi((dd < 0 ? dd + 7 : dd) + 7);
            while (m > 120) m -= 12;
            o->bell[k] = (uint8_t)m;
        }
    }
    bd_pend.n = i;
    bd_pend.weather = s->weather;
    bd_busy = 0;
    bd_gen = bd_gen + 1u;
}
static void pv_send(const bonsai_t *s, const bn_stone_t *st)   /* hear a stone's chord (the pot) */
{
    pv_busy = 1;
    pv_pend.n = chord_midi(s, st, pv_pend.midi);
    pv_pend.k1 = PV_K[s->weather % BN_NWEATHER][0];
    pv_pend.k2 = PV_K[s->weather % BN_NWEATHER][1];
    pv_busy = 0;
    pv_gen = pv_gen + 1u;
}
static void all_off(void) { sq_kill++; }        /* (the ISR silences the voices and drops the walk) */
static int quiet(void)                          /* nothing sounds, not even a note dying away */
{
    uint32_t v;
    if (sq_run || sq_gen != sq_seen || pv_gen != pv_seen || bd_busy_voices) return 0;
    for (v = 0; v < NV; v++)
        if (voice[v].atk || voice[v].amp) return 0;
    return 1;
}
