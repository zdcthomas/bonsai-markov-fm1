/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, on Dinghy: a bonsai that is a Markov chain of notes. You water it with phrases, a key walks it from
 * the trunk and plays what it finds, days make it dream or dry out, the weather plays a backdrop under it from the
 * chord loop in its pot. The model is bonsai.c (no hardware; tests/bonsai_test.c); the sound is bonsai_snd.h (the
 * audio ISR), the screens bonsai_draw.h and bonsai_scene.h; this file is the panel and what holds them together.
 * Below it Dinghy's platform.c and kit_*.h are unchanged: updates, the USB rescue (OCT- at power-on), MIDI, USB
 * audio, FM-1 Mirror, the backup.
 *
 *              the tree                          the pot (GLO)                     the can (REC)
 *   keys       a walk from that root             the stone's degree (on +: add)    a note into the can
 *   KNOB 1     select a branch                   select a stone or the + place
 *   KNOB 2     the weather                       the object = degree (on +: add)
 *   KNOB 3     backdrop: off, pad, beat, both    the material = chord colour
 *   KNOB 4     backdrop level 0..10              the length: 1, 2, 4 bars
 *   PRESETS    the MIDI channel                  a soil: a loop to start from
 *   EDIT       twice: trim the branch            twice: remove the stone           take the last note out
 *   REC        pick up the can                                                     pour it on the tree
 *   SEQ        a day: dream or dry               a day
 *   SCL        one note or two per branch
 *   GLO        tapped: the pot                   tapped: the tree                  held 0.6 s, anywhere: GLOBAL
 *   HOME       cancel                            back to the tree                  put the can down
 *   PLAY       the backdrop on / off (a day every 16 bars while it plays); OCT- OCT+ the walks' octave: everywhere
 *   GLOBAL (hold GLO): KNOB 1 picks a row, KNOB 2 changes it: MIDI channel, sync, click, dreams, where dreams sprout,
 *   grafts, VIBE LINK. HOME or GLO: back.
 *   MASTER, MIDI in and out, a MIDI clock (the backdrop follows a master), pitch bend, CC 7, USB: as Dinghy
 * A first power-on (nothing in flash) grows a starter tree that already plays, another one on every FM-1
 * (bonsai_grow_starter, boot_seed), and saves it at once.
 * The tree is kept in flash (tree_save): the pool with its counts and dreams, the water, the day, the weather, the
 * size, the octave, the root, the options, the pot's loop; the backdrop's style and level with Dinghy's settings.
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
#define CV_MAX (240u * 240u)                    /* the canvas is the whole screen, kept (bonsai_draw.h): 113 KB of the pool */
#include "platform.c"
#include "bonsai.c"                             /* the model (one compilation unit, as all of Dinghy) */
#if BOARD_SMK37
#include "smk_wheel.h"
#endif

/* the kit's MIDI in (kit_midi.h): a note on is a key (a walk, a note into the can, a stone's degree); the main loop
 * takes them from a queue, because they also arrive while the screen draws (LCD_IDLE) */
static uint8_t nq[16];
static uint32_t nq_w, nq_r;
static void note_in(uint32_t note) { if (nq_w - nq_r < 16u) nq[nq_w++ & 15u] = (uint8_t)note; }
static void all_off(void);
#define MIDI_NOTE(on, note, vel) do { if (on) note_in(note); } while (0)
#define MIDI_PANIC() all_off()
#include "bonsai_snd.h"                         /* the sound: the audio ISR (with kit_clock.h and kit_midi.h) */

/* how long things take, in timer ticks (FM1_TICKS_PER_US a microsecond; docs/RULES.md "Measure"): [1] the last
 * app_audio, [2] the longest so far, [3] the last screen update, [4] the longest, [5] screen updates so far. Read
 * from a RAM dump (fm1-emu: FM1_DUMPRAM) or a debugger; [0] marks the place. Costs two timer reads a block. */
#ifdef DINGHY_HOST
#define PERF_NOW() 0u
#else
#define PERF_NOW() fm1_ticks()
#endif
static volatile uint32_t perf[6] = {0x46524550u, 0, 0, 0, 0, 0};   /* "PERF" */

static void app_audio(int32_t *out, uint32_t n)
{
    uint32_t t0 = PERF_NOW(), t;
    audio_run(out, n);
    t = PERF_NOW() - t0;
    perf[1] = t;
    if (t > perf[2]) perf[2] = t;
}

#include "kit_link.h"                           /* the FM-1 as the VIBE FM's controller */
#include "kit_mirror.h"                         /* FM-1 Mirror: the screen on a computer */
#define BACKUP_TAG0 'B'                         /* the backup's SysEx tag: "BM", Bonsai Markov (Dinghy "DY", OberVave "OB") */
#define BACKUP_TAG1 'M'
#define BACKUP_STOP() (all_off(), clock_stop())
#include "kit_backup.h"                         /* the backup page: settings, blobs, slots to a file and back */

/* ---- what survives a power-off: Dinghy's settings and the backdrop's here, the tree below (tree_save) */
#define SET_VER 3u
static struct { uint8_t oct, ch, ver, sync_int, style, click, link, level; } set = {0, 0, SET_VER, 0, 3, 0, 0, 6};

static void set_check(void)
{
    if ((int8_t)set.oct < -2 || (int8_t)set.oct > 2) set.oct = 0;
    if (set.ch > 16u) set.ch = 0;
    if (set.style > 3u) set.style = 3;
    if (set.level > 10u) set.level = 6;
    set.sync_int &= 1u; set.click &= 1u;
    if (set.link > 1u) set.link = 0;            /* (CONTROL is never where a power-on starts) */
}
static void set_load(void)
{
    if (settings_load(&set, sizeof set) || set.ver != SET_VER) {   /* nothing of ours: the defaults */
        set.oct = 0; set.ch = 0; set.ver = SET_VER; set.sync_int = 0; set.style = 3; set.click = 0; set.link = 0; set.level = 6;
    }
    set_check();
}

/* ---- the tree in flash (main loop). bonsai_pack's bytes in a record of one fixed size, in turn in blob 0 and
 * blob 1: the newer of the two that read back whole (the store's CRC, then bonsai_unpack's checks) is the tree. A
 * save that is cut off (power) spoils only the blob it was writing: the tree of the save before is still there.
 * Saved when the tree has changed, 3 s after the last change, with nothing sounding and the transport stopped (an
 * erase stalls the sound and the clock for ~50 ms: docs/RULES.md); never from the audio ISR. */
#define TREE_REC_VER 1u                         /* this record's own layout (the tree's format: BN_SAVE_VER) */
typedef struct { uint32_t seq; uint16_t len; uint8_t ver, pad; uint8_t b[BN_SAVE_MAX]; } tree_rec_t;
static tree_rec_t tree_rec;
static uint32_t tree_seq, tree_blob;            /* the newest save's number, and the blob it is in */
static uint32_t tree_dirty, tree_t;

static int tree_load(bonsai_t *s)               /* 0: the saved tree; -1: none (*s is a seedling) */
{
    uint32_t i, best = 2, seq[2] = {0, 0}, k;
    for (i = 0; i < 2u; i++)
        if (!blob_load(i, &tree_rec, sizeof tree_rec) && tree_rec.ver == TREE_REC_VER && tree_rec.seq) {
            seq[i] = tree_rec.seq;
            if (best > 1u || (int32_t)(seq[i] - seq[best]) > 0) best = i;
        }
    for (k = 0; k < 2u && best < 2u; k++, best ^= 1u) {   /* the newer one; if the model refuses it, the other */
        if (!seq[best] || blob_load(best, &tree_rec, sizeof tree_rec)) continue;
        if (tree_rec.len <= BN_SAVE_MAX && !bonsai_unpack(s, tree_rec.b, tree_rec.len)) {
            tree_seq = seq[best]; tree_blob = best;
            return 0;
        }
    }
    tree_seq = seq[0] > seq[1] ? seq[0] : seq[1];
    tree_blob = 1;                              /* (the first save goes to blob 0) */
    return -1;
}
static void tree_save(const bonsai_t *s)
{
    uint32_t i;
    for (i = 0; i < sizeof tree_rec.b; i++) tree_rec.b[i] = 0;
    tree_rec.len = (uint16_t)bonsai_pack(s, tree_rec.b);
    tree_rec.ver = TREE_REC_VER; tree_rec.pad = 0;
    tree_rec.seq = tree_seq + 1u ? tree_seq + 1u : 1u;
    if (!blob_save(tree_blob ^ 1u, &tree_rec, sizeof tree_rec)) { tree_blob ^= 1u; tree_seq = tree_rec.seq; }
}
static void tree_touch(void) { tree_dirty = 1; tree_t = fm1_ms; }   /* the tree changed: save it when it has settled */

/* ---- the seed of the starter tree (bonsai_grow_starter), for a power-on that finds no tree in flash: so that no two
 * FM-1s grow the same one. The chip has no random number generator; what differs from one power-on to the next is
 * the noise in the low bits of its ADC (the battery's divider and the MASTER knob, hal/fm1_adc.h) and how long each
 * conversion and the start so far took, in ticks of the 24 MHz timer (hal/fm1_time.h). 24 readings, hashed (FNV-1a
 * and a shift) with the tick count at each. Main loop only (platform_poll reads the same ADC). On the host the seed
 * is fixed: the tests and the screenshots stay the same. */
#define STARTER_SEED 2024u                      /* the host's, and the chip's if all of the above came to 0 */
static uint32_t boot_seed(void)
{
#ifdef DINGHY_HOST
    return STARTER_SEED;
#else
    uint32_t h = 2166136261u, i;
    for (i = 0; i < 24u; i++) {
        uint32_t a = (uint32_t)fm1_adc_read(i & 1u ? FM1_ADC_MASTER : FM1_ADC_BATT);   /* (-1, a timeout, is hashed too) */
        h = (h ^ a ^ (fm1_ticks() << 10)) * 16777619u;
        h ^= h >> 13;
    }
    h ^= fm1_ms * 2654435761u;
    return h ? h : STARTER_SEED;
#endif
}

/* ---- the panel's state (main loop) */
enum { SC_TREE, SC_POT, SC_CAN, SC_GLOBAL };    /* the screen */
static bonsai_t bs;
static uint32_t screen, back_to, seeded, gl_row;
static uint32_t arm_until, glow_until, note_until;   /* ms (0: not running): the trim or the removal is armed, the watered
                                                      * path glows, the bottom line shows note_txt */
static int8_t hand[BN_MAX_PHRASE];              /* the can: the keys played, semitones from middle C */
static uint32_t nhand;
static char note_txt[48];
static uint32_t sounding = BN_NONE, walk_live;  /* the branch that sounds now; the ISR plays bs.walk (not a can's note) */
static uint32_t walk_lit;                       /* the last walk still plays: the tree shows it lit (tree_draw) */
static uint32_t prog_dirty = 1, set_dirty, set_t;   /* the backdrop's programme has to go to the ISR again; the settings changed */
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

#include "bonsai_draw.h"                        /* the frame buffer, shapes, what changed */
#include "bonsai_scene.h"                       /* the screens */
#include "bonsai_room.h"                        /* the room, the window's sky and weather, the can */

static void d_top(void) { g_touch(0, 0, G_W, MAIN_Y); }
static void d_main(void) { g_touch(0, MAIN_Y, G_W, MAIN_Y1); }
static void d_bot(void) { g_touch(0, MAIN_Y1, G_W, G_H); }
static void d_all(void) { g_touch(0, 0, G_W, G_H); }
static void d_tree(void) { if (screen == SC_TREE) g_touch(tree_box.x0, tree_box.y0, tree_box.x1, tree_box.y1); }
static void d_node(uint32_t id)                 /* around a branch's end: its ring, the marker */
{
    if (screen == SC_TREE && id < BN_MAX_NODES) g_touch((lx[id] >> 4) - 11, (ly[id] >> 4) - 11, (lx[id] >> 4) + 12, (ly[id] >> 4) + 12);
}
static char *notice(uint32_t ms)                /* the bottom line says note_txt for a while: write it after this */
{
    note_until = after(ms);
    d_bot();
    note_txt[0] = 0;
    return note_txt;
}
static void go(uint32_t sc)                     /* another screen */
{
    screen = sc;
    arm_until = 0;
    d_all();
}
static void changed(void)                       /* the tree, the weather or the pot changed: drawn again, saved when settled */
{
    tree_layout();
    tree_touch();
    prog_dirty = 1;
    d_all();
#ifdef DINGHY_HOST
    if (getenv("DINGHY_TREE_LOG")) printf("%6u ms  tree: %u branches, size %d/256\n", fm1_ms, bonsai_alive(&bs), lf);
#endif
}
static void set_changed(void) { set_dirty = 1; set_t = fm1_ms; }

/* ---- what the panel does */
static void pour_finish(void);
static void day_pass(void)
{
    bn_day_t d;
    char *p;
    if (pour_start) pour_finish();
    arm_until = 0;
    bonsai_day(&bs, &d);
    changed();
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
static void preview(void)                       /* hear the selected stone's chord */
{
    if (bs.stone_sel < bs.nloop) pv_send(&bs, &bs.loop[bs.stone_sel]);
}
static char *put_stone(char *p, const bn_stone_t *st)
{
    p = bonsai_deg_name(p, st->deg); *p++ = ' ';
    return put(p, BN_OBJECT[st->deg % 7u]);
}

static void pour_finish(void)                   /* the water reaches the tree: now it learns the phrase */
{
    bn_note_t ph[BN_MAX_PHRASE];
    bn_water_t r;
    uint32_t i;
    char *p;
    pour_start = 0;
    go(SC_TREE);
    for (i = 0; i < nhand; i++) {               /* degrees from the root key, an eighth each */
        ph[i].d = (int8_t)bonsai_semi_to_deg(hand[i] - (int32_t)bs.root);
        ph[i].l = 2;
    }
    bonsai_water(&bs, ph, nhand, &r);
    nhand = 0;
    changed();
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

static void on_key(int32_t key)                 /* a key, in semitones from middle C (at octave 0) */
{
    if (!seeded) {                              /* the first key: when it came makes this tree's chances its own */
        seeded = 1;
        bs.rng ^= fm1_ms * 2654435761u;
        if (!bs.rng) bs.rng = 1;
    }
    if (pour_start) pour_finish();              /* (a key while it pours: the water is there at once) */
    if (screen == SC_CAN) {                     /* a note into the can: a drop */
        bn_wnote_t n;
        if (nhand >= BN_MAX_PHRASE) { put(notice(1400), "THE CAN IS FULL"); return; }
        hand[nhand++] = (int8_t)key;
        drop_at = fm1_ms | 1u;
        n.midi = (int16_t)(60 + 12 * bs.octave + key); n.l = 1; n.node = 0;
        walk_live = 0;
        seq_send(&n, 1, 11025, BRIGHT[BN_CALM], 0);   /* it sounds, a quarter of a second */
        d_all();
        return;
    }
    if (screen == SC_POT) {                     /* the stone's degree, counted from the root; on the "+" place: a new stone */
        int32_t deg = bonsai_semi_to_deg(key - (int32_t)bs.root) % 7;
        if (deg < 0) deg += 7;
        arm_until = 0;
        if (bs.stone_sel >= bs.nloop) {
            if (!bonsai_stone_add(&bs, deg, -1, 0)) put_stone(put(notice(1400), "ADDED "), &bs.loop[bs.stone_sel]);
        } else bonsai_stone_set(&bs, deg, -1, 0);
        changed();
        preview();
        return;
    }
    if ((uint32_t)(key - 12 * bn_floor12(key)) != bs.root) { tree_touch(); prog_dirty = 1; }   /* (a new root is worth a
                                                 * save; the walk's random numbers alone are not) */
    bonsai_play(&bs, key);                      /* a walk from the trunk, and the ISR plays it in 16ths */
    walk_live = 1;
    walk_lit = 1;
    seq_send(bs.walk.notes, bs.walk.nnotes, 661500u / BN_WEATHER[bs.weather].bpm, BRIGHT[bs.weather], BN_WEATHER[bs.weather].swing);   /* 44100 * 60 / 4 / bpm */
    d_tree();
}

static void rec_button(void)
{
    if (screen == SC_POT || screen == SC_GLOBAL) return;
    if (screen == SC_TREE) {                    /* pick up the can: it rises from the table */
        nhand = 0; note_until = 0;
        can_start = fm1_ms | 1u; drop_at = 0; pour_start = 0;
        go(SC_CAN);
        return;
    }
    if (!nhand) { go(SC_TREE); put(notice(1400), "THE CAN WAS EMPTY"); return; }
    pour_start = fm1_ms | 1u;                   /* pour: 1.3 s, then the tree has it (pour_finish) */
    note_until = 0;
    d_all();
}

static void edit_button(void)
{
    char *p;
    if (screen == SC_GLOBAL) return;
    if (screen == SC_CAN) {                     /* take the last note out */
        if (nhand) { nhand--; d_all(); } else put(notice(1400), "THE CAN IS EMPTY");
        return;
    }
    if (screen == SC_POT) {                     /* remove the stone: twice */
        if (bs.stone_sel >= bs.nloop) { arm_until = 0; put(notice(1400), "NO STONE HERE YET"); return; }
        if (bs.nloop <= 1u) { arm_until = 0; put(notice(1400), "THE POT NEEDS ONE STONE"); return; }
        if (arm_until) {
            arm_until = 0;
            bonsai_stone_remove(&bs);
            changed();
            put(notice(1400), "REMOVED");
            return;
        }
        arm_until = after(2500);
        note_until = 0;
        put_stone(put(note_txt, "EDIT AGAIN: REMOVE "), &bs.loop[bs.stone_sel]);
        d_main(); d_bot();
        return;
    }
    d_node(bs.selected); d_bot();
    if (bs.selected == 0) { arm_until = 0; put(notice(1400), "CANNOT CUT THE TRUNK"); return; }
    if (arm_until) {                            /* the second press: cut */
        arm_until = 0;
        bonsai_trim(&bs, bs.selected);
        changed();
        put(notice(1400), "TRIMMED");
        return;
    }
    arm_until = after(2500);
    note_until = 0;
    p = put(note_txt, "EDIT AGAIN TO CUT ");
    bonsai_phrase_name(p, bs.n[bs.selected].ph, bs.n[bs.selected].nph);
}

static void weather_set(void)                   /* after the weather changed: its tempo is the transport's */
{
    clk_tempo = BN_WEATHER[bs.weather % BN_NWEATHER].bpm;
}

static void knob(uint32_t k, int32_t e)         /* KNOB 1..4 (k 0..3), PRESETS (4): e detents */
{
    static const char *const STYLE[4] = {"OFF", "PAD", "BEAT", "PAD + BEAT"};
    int32_t dir = e < 0 ? -1 : 1, n = e < 0 ? -e : e, c;
    char *p;
    if (pour_start) pour_finish();
    if (screen == SC_CAN) return;
    if (screen == SC_GLOBAL) {
        if (k == 0u) { c = (int32_t)gl_row + e; gl_row = (uint32_t)(c < 0 ? 0 : c >= (int32_t)GR_ROWS ? (int32_t)GR_ROWS - 1 : c); d_all(); return; }
        if (k != 1u) return;
        switch (gl_row) {
        case GR_CH: c = (int32_t)set.ch + e; set.ch = (uint8_t)(c < 0 ? 0 : c > 16 ? 16 : c); break;
        case GR_SYNC: set.sync_int = e > 0; clock_set_sync(set.sync_int); break;
        case GR_CLICK: set.click = e > 0; click_on = set.click; break;
        case GR_DREAMS: bs.dreams = e > 0; tree_touch(); break;
        case GR_SPROUT: bs.sprout_even = e > 0; tree_touch(); break;
        case GR_GRAFTS: bs.grafts = e > 0; tree_touch(); break;
        default: c = (int32_t)link_mode + dir; link_set((uint32_t)(c < 0 ? 0 : c > 2 ? 2 : c)); set.link = link_mode; break;
        }
        set_changed();
        d_all();
        return;
    }
    if (k == 4u && screen == SC_TREE) {         /* PRESETS: the MIDI channel */
        c = (int32_t)set.ch + e;
        set.ch = (uint8_t)(c < 0 ? 0 : c > 16 ? 16 : c);
        set_changed();
        p = put(notice(1400), "MIDI ");
        if (set.ch) put_u(put(p, "CH "), set.ch); else put(p, "OMNI");
        return;
    }
    if (screen == SC_POT) {
        uint32_t plus = bs.stone_sel >= bs.nloop;
        arm_until = 0;
        while (n--) {
            plus = bs.stone_sel >= bs.nloop;
            if (k == 0u) bonsai_stone_select(&bs, dir);
            else if (k == 1u) {
                if (!plus) bonsai_stone_step(&bs, BN_F_DEG, dir);
                else if (!bonsai_stone_add(&bs, bs.loop[bs.nloop - 1u].deg + dir, -1, 0)) put_stone(put(notice(1400), "ADDED "), &bs.loop[bs.stone_sel]);
            } else if (k == 4u) { bonsai_soil_step(&bs, dir); put(put(notice(1400), "SOIL: "), BN_SOIL[bs.soil % BN_NSOIL].name); }
            else if (plus) put(notice(1800), "ADD A STONE FIRST: KNOB 2");
            else bonsai_stone_step(&bs, k == 2u ? BN_F_MAT : BN_F_BARS, dir);
        }
        if (k == 0u) { d_all(); }               /* (the selection is not worth a save) */
        else changed();
        preview();
        return;
    }
    switch (k) {
    case 0:                                     /* the next branch, depth-first */
        d_node(bs.selected);
        bonsai_select_step(&bs, e);
        d_node(bs.selected);
        arm_until = 0; note_until = 0;
        d_bot();
        break;
    case 1:                                     /* the weather: the wind leans the tree, the frost whitens its foliage */
        bonsai_weather_step(&bs, e);
        weather_set();
        changed();
        break;
    case 2:                                     /* the backdrop: off, pad, beat, pad + beat */
        c = (int32_t)set.style + e;
        set.style = (uint8_t)(c < 0 ? 0 : c > 3 ? 3 : c);
        bd_style = set.style;
        set_changed();
        put(put(notice(1400), "BACKDROP "), STYLE[set.style]);
        break;
    case 3:                                     /* its level */
        c = (int32_t)set.level + e;
        set.level = (uint8_t)(c < 0 ? 0 : c > 10 ? 10 : c);
        bd_level = set.level;
        set_changed();
        put_u(put(notice(1400), "BACKDROP LEVEL "), set.level);
        break;
    default: break;
    }
}

/* ---- MIDI in: from the main loop, and from app_idle while the screen draws (idle_ok) */
static uint32_t idle_ok;
static void app_idle(void)
{
    if (idle_ok) midi_poll(1);                  /* (notes only queue up: note_in) */
}

static void app_main(void)
{
    uint32_t prev = 0, k, glo_t = 0, runs_seen = 0, bars_seen = 0, step_seen = ~0u, run_seen = 0, snd_seen = BN_NONE;
    uint32_t glow_t = 0, blink_seen = 0, was_backup = 0, win_t = 0, can_t = 0, night_seen = ~0u, flash_seen = 0;
    uint8_t held[27] = {0};                     /* the note each key sent */
#if BOARD_SMK37
    uint8_t ext_note[FM1_NKEY] = {0};
    smk_pw_t wheel = {0};
#endif
    set_load();
    midi_ch = set.ch;
    clock_set_sync(set.sync_int);
    click_on = set.click;
    bd_style = set.style; bd_level = set.level;
    link_set(set.link);
    bonsai_init(&bs, 2024);
    if (!tree_load(&bs)) seeded = 1;            /* the tree that was saved (its chances are its own already) */
    else {                                      /* none: a starter tree grows, another one on every FM-1, and is saved at
                                                 * once (nothing sounds yet), so that it is this tree again after a
                                                 * power cycle, whatever is done or not done before */
        bonsai_grow_starter(&bs, boot_seed());
        bs.octave = (int8_t)set.oct;
        tree_save(&bs);
    }
    bs.octave = (int8_t)set.oct;
#ifdef DINGHY_HOST
    if (seeded) printf("tree loaded: save %u in blob %u, %u branches, day %u, water %d, %s\n", tree_seq, tree_blob, bonsai_alive(&bs), bs.day, bs.water, BN_WEATHER[bs.weather].name);
    else printf("tree: nothing saved, a starter tree grown: %u branches, used %d times\n", bonsai_alive(&bs), bs.n[0].c);
#endif
    weather_set();
    tree_layout();

    for (;;) {
        uint32_t keys, down, up, rel, b, lit = 0, st;
        int32_t oct = (int8_t)set.oct, e;
        uint32_t base = (uint32_t)((int32_t)KEY0 + 12 * oct);
        if (mirror_poll()) d_all();             /* FM-1 Mirror opened (or rows were lost): everything drawn again */
        if (backup_poll()) { platform_poll(); was_backup = 1; continue; }   /* a restore from the backup page: nothing else runs */
        platform_poll();
        clock_poll();
        if (was_backup || cv_w != G_W || cv_h != G_H) { was_backup = 0; d_all(); }   /* (the platform drew: the update's
                                                 * or the backup's screen; ours again) */

        if (link_mode == 2u) {                  /* VIBE LINK CONTROL: the panel is the VIBE's */
            int32_t o = oct;
            if (link_control(&o)) { d_all(); prev = fm1_in.notes; }
            if (o != oct) { set.oct = (uint8_t)o; bs.octave = (int8_t)o; set_changed(); tree_touch(); prog_dirty = 1; }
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
        for (k = 0; k < 27u; k++) {             /* a key goes out as its note (and back in through note_in) */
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

        b = fm1_input_edges(&rel);              /* buttons pressed since the last call (bit = button id), and let go */
        link_buttons(b, rel);                   /* (VIBE LINK ON: they go out as well) */
        link_master();
        if (pour_start && (b & ~(1u << BTN_PLAY))) pour_finish();   /* (a button while it pours: the water is there at once) */
        if (b & (1u << BTN_OCT_DOWN | 1u << BTN_OCT_UP)) {
            char *p;
            bonsai_octave_step(&bs, b & (1u << BTN_OCT_UP) ? 1 : -1);
            if (bs.octave != oct) { set.oct = (uint8_t)bs.octave; set_changed(); tree_touch(); prog_dirty = 1; }
            p = put(notice(1400), bs.octave < 0 ? "OCT -" : "OCT +");
            put_u(p, (uint32_t)(bs.octave < 0 ? -bs.octave : bs.octave));
            if (screen == SC_GLOBAL) d_all();
        }
        if (b & (1u << BTN_PLAY)) {             /* the backdrop: the transport */
            static const char *const SAYS[4] = {"PLAY  BACKDROP OFF", "PLAY  PAD", "PLAY  BEAT", "PLAY  PAD + BEAT"};
            if (!pour_start) put(notice(1400), clk_run ? "STOP" : SAYS[set.style & 3u]);
            clock_toggle();
        }
        if (b & (1u << BTN_GLO)) glo_t = fm1_ms | 1u;   /* tapped: the pot; held: GLOBAL */
        if (glo_t && (rel & (1u << BTN_GLO))) {
            glo_t = 0;
            if (screen == SC_GLOBAL) go(back_to);
            else if (screen == SC_TREE) { go(SC_POT); put(notice(1400), "THE POT: THE CHORD LOOP"); }
            else if (screen == SC_POT) { go(SC_TREE); put(notice(1400), "THE TREE"); }
        }
        if (glo_t && (int32_t)(fm1_ms - glo_t) >= 600) {
            glo_t = 0;
            if (screen != SC_GLOBAL) { back_to = screen == SC_CAN ? SC_TREE : screen; nhand = 0; go(SC_GLOBAL); }
        }
        if (b & (1u << BTN_HOME)) {             /* cancel: GLOBAL, the can, the pot, the armed trim */
            if (screen == SC_GLOBAL) go(back_to);
            else if (screen == SC_CAN) { nhand = 0; go(SC_TREE); put(notice(1400), "CAN PUT DOWN"); }
            else if (screen == SC_POT) { go(SC_TREE); put(notice(1400), "THE TREE"); }
            else if (arm_until) { arm_until = 0; d_node(bs.selected); d_bot(); }
        }
        if (b & (1u << BTN_REC)) rec_button();
        if (b & (1u << BTN_EDIT)) edit_button();
        if (b & (1u << BTN_SEQ) && (screen == SC_TREE || screen == SC_POT)) {
            if (!clk_run) {                     /* the sky runs on to the next morning (playing, the day is the transport's) */
                sky_from = sky_phase();
                sky_span = PH_ONE - sky_from + 6554u;
                sky_start = fm1_ms | 1u;
            }
            day_pass();
        }
        if (b & (1u << BTN_SEL) && screen == SC_TREE) {   /* SCL: a note or a two-note phrase per branch */
            bs.size = bs.size == 2u ? 1 : 2;
            tree_touch();
            put(notice(1800), bs.size == 2u ? "BRANCH: 2-NOTE PHRASE" : "BRANCH: 1 NOTE");
        }
        for (k = 0; k < 5u; k++) {              /* KNOB 1..4, PRESETS: detents turned since the last call */
            static const uint8_t ENC[5] = {ENC_KNOB1, ENC_KNOB2, ENC_KNOB3, ENC_KNOB4, ENC_PRESETS};
            if ((e = link_enc_take(ENC[k])) != 0) knob(k, e);
        }
        if (link_mode == 2u) { all_off(); continue; }   /* (GLOBAL set VIBE LINK to CONTROL) */
        midi_ch = set.ch;

        midi_poll(0);
        oct = (int8_t)set.oct;
        base = (uint32_t)((int32_t)KEY0 + 12 * oct);
        while (nq_r != nq_w)                    /* the notes that came in: the panel's keys and MIDI */
            on_key((int32_t)nq[nq_r++ & 15u] - 60 - 12 * oct);

        /* the transport: a day every 16 bars while it plays; the screen follows its steps */
        if (bd_runs != runs_seen) { runs_seen = bd_runs; bars_seen = 0; }
        if (clk_run) {
            uint32_t bars = bd_step >> 4;
            if (bars < bars_seen) bars_seen = bars;
            while (bars_seen < bars) {
                bars_seen++;
                if (bars_seen % 16u == 0u) {
                    day_pass();
#ifdef DINGHY_HOST
                    printf("%6u ms  day %u: 16 bars of the transport\n", fm1_ms, bs.day);
#endif
                }
                if (screen == SC_TREE) { d_top(); d_main(); }   /* (bars until the next day; the sunlight has moved) */
            }
        }
        if (clk_run != run_seen) {              /* started: the day begins at sunrise; stopped: the sky stays where it is */
            run_seen = clk_run;
            if (clk_run) sky_start = 0; else sky_ph = (bd_step & 255u) << 8;
            if (screen == SC_POT || screen == SC_TREE) d_main();
            d_top();
        }
        if (screen == SC_POT && clk_run && bd_step != step_seen) {   /* the playhead; the stone that sounds */
            static uint32_t stone_seen;
            uint32_t now = pot_sounding();
            step_seen = bd_step;
            if (now != stone_seen) { stone_seen = now; d_main(); }
            else g_touch(0, POT_TY - 4, G_W, POT_TY + POT_TH + 4);
        }
        if (prog_dirty) { prog_dirty = 0; bd_send(&bs); }

        /* the branch that sounds now */
        st = sq_at;
        st = walk_live && st && st <= bs.walk.nnotes ? bs.walk.notes[st - 1u].node : BN_NONE;
        if (st < BN_MAX_NODES && !bs.n[st].alive) st = BN_NONE;
        if (st != snd_seen) { d_node(snd_seen); d_node(st); snd_seen = sounding = st; }
        st = walk_live && (sq_run || sq_gen != sq_seen);   /* the walk plays on: its thread and pads are lit; over: they go out */
        if (st != walk_lit) { walk_lit = st; d_tree(); }

        /* the room: the window's weather moves a few times a second (the glass alone is sent); the whole room is
         * drawn again only when the light has changed; the can rises, fills and pours */
        if (sky_start && (int32_t)(fm1_ms - sky_start) >= 1800) { sky_ph = (sky_from + sky_span) & 65535u; sky_start = 0; d_main(); }
        if (screen == SC_TREE) {
            static const uint16_t EVERY[BN_NWEATHER] = {200, 250, 100, 100, 1000, 200, 100};
            uint32_t nq8 = ((uint32_t)sky_night(sky_phase()) + 16u) >> 5, fl = (uint32_t)room_flash();   /* the light, in 8 steps */
            if (nq8 != night_seen) { night_seen = nq8; d_main(); }
            else if (fl != flash_seen || fm1_ms - win_t >= (sky_start ? 100u : EVERY[bs.weather % BN_NWEATHER])) {
                win_t = fm1_ms;
                g_touch(WX, WY, WX + WW, WY + WH);
            }
            flash_seen = fl;
        } else night_seen = ~0u;
        if (screen == SC_CAN) {
            if (pour_start) {
                if ((int32_t)(fm1_ms - pour_start) >= 1300) pour_finish();
                else if (fm1_ms - can_t >= 90u) { can_t = fm1_ms; d_main(); }
            } else if (can_start && fm1_ms - can_t >= 90u) {   /* rising: 0.45 s */
                can_t = fm1_ms;
                if ((int32_t)(fm1_ms - can_start) >= 450) can_start = 0;   /* (this frame is the last: all the way up) */
                d_main();
            } else if (drop_at && fm1_ms - can_t >= 50u) {   /* a drop falling in: 0.28 s */
                can_t = fm1_ms;
                if ((int32_t)(fm1_ms - drop_at) >= 280) drop_at = 0;
                g_touch(CAN_UP_X - 46, MAIN_Y, CAN_UP_X + 46, CAN_UP_Y + 38);
            }
        }

        if (due(note_until)) { note_until = 0; d_bot(); }
        if (glow_until) {                       /* the watered path fades in its last 0.7 s */
            if (due(glow_until)) { glow_until = 0; d_tree(); }
            else if ((int32_t)(glow_until - fm1_ms) < 700 && fm1_ms - glow_t > 140u) { glow_t = fm1_ms; d_tree(); }
        }
        if (due(arm_until)) { arm_until = 0; if (screen == SC_POT) d_main(); else d_node(bs.selected); d_bot(); }
        if (arm_until && screen == SC_POT && (fm1_ms >> 7) != blink_seen) {   /* the stone to be removed blinks */
            int32_t sw, sc;
            pot_slots(&sw, &sc);
            blink_seen = fm1_ms >> 7;
            g_touch((POT_X0 * 16 + sw * (int32_t)bs.stone_sel) >> 4, 28, ((POT_X0 * 16 + sw * ((int32_t)bs.stone_sel + 1)) >> 4) + 1, 60);
        }

        if ((st = sq_note) != 0u && st - 1u >= base && st - 1u < base + 27u)   /* the walk's note now, on its key */
            lit = 1u << (st - 1u - base);
        for (k = 0; k < 27u; k++)
            fm1_led_key(KEY_LED(k), lit >> k & 1u);
        fm1_led_key(BTN_OCT_DOWN, oct < 0);
        fm1_led_key(BTN_OCT_UP, oct > 0);
        fm1_led_key(BTN_GLO, screen == SC_POT || screen == SC_GLOBAL);
        fm1_led_key(BTN_REC, screen == SC_CAN);
        fm1_led_key(BTN_EDIT, arm_until != 0u);
        fm1_led_key(BTN_SEL, screen != SC_GLOBAL && bs.size == 2u);
        {
            static uint32_t beat_seen, beat_t;   /* PLAY: lit while it runs, out for a moment on each beat */
            if (clk_ui_beat != beat_seen) { beat_seen = clk_ui_beat; beat_t = fm1_ms; }
            fm1_led_key(BTN_PLAY, clk_run && fm1_ms - beat_t > 90u);
        }

        if (g_ndirty) {                         /* draw what changed, send it; MIDI is read meanwhile (LCD_IDLE) */
            uint32_t t0 = PERF_NOW();
            idle_ok = 1;
            g_flush(scene);
            lcd_sync();                         /* (measured to the end of the last strip) */
            idle_ok = 0;
            perf[3] = PERF_NOW() - t0;
            if (perf[3] > perf[4]) perf[4] = perf[3];
            perf[5]++;
        }

        if (!quiet() || clk_run) continue;      /* saving stalls the sound and the clock (an erase: ~50 ms): only when
                                                 * silent and stopped, one erase a pass */
        if (set_dirty && fm1_ms - set_t > 2000u) {
            set_check();
            settings_save(&set, sizeof set);
            set_dirty = 0;
        } else if (tree_dirty && fm1_ms - tree_t > 3000u) {
            tree_save(&bs);
            tree_dirty = 0;
        }
    }
}
