/* SPDX-License-Identifier: GPL-3.0-only */
/* Bonsai Markov, the model: a tree of branches that is a Markov chain of notes. No hardware in here: integers only,
 * no float, no 64-bit division (docs/RULES.md), so the same file runs on the FM-1 and in the host tests
 * (tests/bonsai_test.c). Ported from the `Bonsai` module of PROTOTYPE-bonsai-markov.html; bonsai.c says where it
 * differs.
 *
 *   branch   one note (size 1) or a two-note phrase (size 2), as scale degrees relative to the root key (C dorian)
 *   count    how many watered phrases use the branch. Always: count >= the sum of its children's counts; the
 *            difference is the phrases that end there (bonsai_ends)
 *   water    a phrase adds 1 along its path (new branches start at 1) and 25 water
 *   walk     from the trunk, at each fork a child by count^k or "stop" by the phrases that ended there
 *   day      water drops by the weather's use; dry: the least-used tip is forgotten once; else the tree dreams
 *   trim     a branch and all above it go; every branch below loses its count */
#ifndef BONSAI_H
#define BONSAI_H
#include <stdint.h>

#define BN_MAX_NODES 96
#define BN_MAX_DEPTH 8
#define BN_MAX_KIDS 4
#define BN_MAX_STEPS 16
#define BN_MAX_PHRASE 8                         /* notes in one watering (the can) */
#define BN_MAX_WALK (2 * (BN_MAX_STEPS + 1))    /* notes a walk can play */
#define BN_NWEATHER 7
#define BN_NONE 255u                            /* no branch */

enum { BN_CALM, BN_SUN, BN_RAIN, BN_WIND, BN_FOG, BN_FROST, BN_STORM };
enum { BN_K_1, BN_K_2, BN_K_HALF, BN_K_1_5, BN_K_035 };   /* the exponent k of count^k */

typedef struct { int8_t d; uint8_t l; } bn_note_t;         /* degree (0 = the root, 7 = an octave up), length in 16ths */

typedef struct {
    int32_t c;                                  /* the count */
    uint32_t born;                              /* the day it grew */
    bn_note_t ph[2];
    uint8_t alive, depth, dream, nph, nkids;
    uint8_t parent;                             /* BN_NONE: the trunk */
    uint8_t kids[BN_MAX_KIDS];
} bn_node_t;

typedef struct {
    const char *name;
    uint8_t kmode;                              /* BN_K_... */
    uint8_t stop10;                             /* the weight of "stop here", in tenths */
    uint8_t bpm;
    int8_t water_use;                           /* a day (negative: it rains) */
    uint8_t dreams;                             /* a day */
    uint32_t graft;                             /* the chance of a graft, * 2^32 */
} bn_weather_t;
extern const bn_weather_t BN_WEATHER[BN_NWEATHER];

typedef struct { int16_t midi; uint8_t l, node; } bn_wnote_t;
typedef struct {
    int16_t key;                                /* the key pressed, semitones from middle C */
    uint8_t npath, nnotes, ngraft, weather;
    uint8_t path[BN_MAX_STEPS + 1];             /* the branches played, the trunk first */
    uint8_t graft[BN_MAX_STEPS][2];             /* jumps: from, to */
    bn_wnote_t notes[BN_MAX_WALK];
} bn_walk_t;

typedef struct {
    bn_node_t n[BN_MAX_NODES];
    uint32_t rng, day;
    int32_t water;                              /* 0..100 */
    uint8_t weather, size, root, selected;
    int8_t octave;
    uint8_t dreams, sprout_even, grafts;        /* options: dreams on (1), dreams placed evenly not by count (0), grafts (0) */
    uint8_t nwatered;
    uint8_t watered[BN_MAX_PHRASE + 1];         /* the path of the last watering */
    bn_walk_t walk;                             /* the last walk */
} bonsai_t;

typedef struct { int16_t id; int32_t c; uint32_t w; } bn_opt_t;   /* a fork's option: a child or -1 = stop; its weight */

typedef struct { uint8_t made, grew, adopted, stopped; } bn_water_t;   /* stopped: 1 too tall, 2 fork full, 3 pot full */
enum { BN_DAY_OK, BN_DAY_FORGOT_ONE, BN_DAY_FORGOT_ALL, BN_DAY_NOTHING, BN_DAY_DREAMS_OFF, BN_DAY_COLD };
typedef struct {
    uint8_t what;                               /* BN_DAY_... */
    uint8_t dreamt, again, noroom;              /* new dream branches, dreams that met a branch (+1), no room */
    uint8_t node;                               /* the tip forgotten, or the last dream */
    uint8_t was_dream;
    bn_note_t ph[2]; uint8_t nph;               /* its phrase (it may be gone by now) */
} bn_day_t;

void bonsai_init(bonsai_t *s, uint32_t seed);                  /* a seedling: only the trunk (the root note) */
void bonsai_play(bonsai_t *s, int32_t key);                    /* a walk from that key -> s->walk */
void bonsai_water(bonsai_t *s, const bn_note_t *notes, uint32_t n, bn_water_t *r);
int bonsai_trim(bonsai_t *s, uint32_t id);                     /* 0 = cut; -1 the trunk, -2 no such branch */
void bonsai_day(bonsai_t *s, bn_day_t *r);
void bonsai_select_step(bonsai_t *s, int32_t dir);             /* depth-first order, round and round */
void bonsai_weather_step(bonsai_t *s, int32_t dir);
void bonsai_octave_step(bonsai_t *s, int32_t dir);

uint32_t bonsai_fork(const bonsai_t *s, uint32_t n, bn_opt_t opt[BN_MAX_KIDS + 1], uint32_t *sum);   /* the odds at n: p = w / sum */
uint32_t bonsai_dfs(const bonsai_t *s, uint8_t out[BN_MAX_NODES]);
int32_t bonsai_ends(const bonsai_t *s, uint32_t i);            /* the phrases that end at i */
int bonsai_consistent(const bonsai_t *s);                      /* the invariant and the pool's links hold */
uint32_t bonsai_alive(const bonsai_t *s);
int32_t bonsai_deg_to_semi(int32_t d);
int32_t bonsai_semi_to_deg(int32_t semi);
char *bonsai_deg_name(char *p, int32_t d);                     /* "1" "2" "b3" "4" "5" "6" "b7", ' above, , below */
char *bonsai_phrase_name(char *p, const bn_note_t *ph, uint32_t n);
uint32_t bonsai_pow_q8(uint32_t c, uint32_t kmode);            /* c^k * 256, c 0..1023 */
#endif
