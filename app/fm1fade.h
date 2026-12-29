/* SPDX-License-Identifier: MPL-2.0 */
/* The wireless crossfader's messages: one FM-1 with FM1-JamFader tells the decks of the jam how loud to be. Only volumes
 * go over the network, never sound. Beside fm1jam.c on its port: units without this take no notice of them.
 *
 * Two decks are on the fader, one a side; every other deck is silent. A message has it all (nothing depends on the one
 * before), goes out at once when something changes and ten times a second besides, so a lost one does no harm. */
#pragma once
#include <stdint.h>
#define FADE_LEN 64u                     /* every datagram: as long as fm1jam.c's */
#define FADE_DECKS 5                     /* (a jam is six units: the fader and five decks) */
#define FADE_MAX 30                      /* the place: 0 all left .. 30 all right, two a white key, 15 the middle */
#define FADE_FULL 4096u
#define FADE_GONE_MS 3000u

typedef struct {                         /* the fader's */
    uint32_t id, t_tx, deck[FADE_DECKS]; /* the decks' ids, 1..5 in the order they came */
    uint8_t on, left, right, pos, burst; /* on: in charge (the first key pressed); left, right: a deck, 1..5, 0 none */
} fade_tx_t;
typedef struct {                         /* a deck's */
    uint32_t id, from, seen;             /* ours; the fader's (0: never heard), when last */
    uint8_t no, on;                      /* our number, 0 none yet; the fader is in charge */
    uint16_t gain;                       /* 0..FADE_FULL. The fader lost or started again: kept as it was */
} fade_rx_t;

uint32_t fade_gain(int pos, int right);  /* a side's volume: equal power, exactly 0 and full at the ends */
void fade_changed(fade_tx_t *f);         /* sent at once, three times */
uint32_t fade_send(fade_tx_t *f, uint32_t now_ms, uint8_t b[FADE_LEN]);   /* call until 0 */
void fade_listen(fade_rx_t *r, uint32_t id);
int fade_recv(fade_rx_t *r, const uint8_t *b, uint32_t n, uint32_t now_ms);   /* 1 = one of these (ours or not) */
int fade_heard(const fade_rx_t *r, uint32_t now_ms);   /* a fader is there now */
void fade_free(fade_rx_t *r);            /* the deck on its own again, at full volume */
