/* SPDX-License-Identifier: MPL-2.0 */
/* FM1-JAM: one beat shared by every FM-1 in the room, whatever firmware it runs: decks, drum machines, synths.
 *
 * One unit leads. Its timeline (a beat count, moving at a tempo) is everybody's; the others work out the leader's clock
 * from pings, so the network's delays do not reach the music. A unit alone, or cut off, runs on by itself; when a leader
 * goes away the timeline goes on and another unit carries it.
 *
 * No network, no heap, no doubles in here: jam_step gives datagrams to send, jam_recv takes them. Times are microseconds
 * in 32 bits (they wrap: only differences count). Beats are Q16 (65536 a beat), beat 0 of 4 is a bar's first.
 *
 * A deck:        jam_lead_timeline while it leads; jam_match and jam_phase when it follows.
 * A groove box:  jam_ticks for its sequencer (24 a beat = MIDI clock, 4 = sixteenths); jam_to_bar to start on the one. */
#pragma once
#include <stdint.h>
#define JAM_VERSION 1u
#define JAM_PORT 38311u
#define JAM_LEN 64u                      /* every datagram */
#define JAM_PEERS 12
#define JAM_NAME 12
#define JAM_INFO 20
enum { JAM_DECK = 1, JAM_DRUMS, JAM_SYNTH, JAM_OTHER };
enum { JAM_ALONE, JAM_LEADING, JAM_FINDING, JAM_LOCKED, JAM_CARRYING };   /* CARRYING: on its own clock, nobody leads yet */

typedef struct {
    uint32_t id, seen_us, mbpm;
    uint16_t term;
    uint8_t used, kind, playing, leads;
    char name[JAM_NAME + 1], info[JAM_INFO + 1];   /* info: a track and its key, a pattern's name */
} jam_peer_t;
typedef struct { uint32_t at_us, beat, mbpm; } jam_line_t;    /* at at_us the count was beat, at mbpm / 1000 BPM */
typedef struct {
    uint32_t id, leader, now;
    uint16_t term;
    uint8_t kind, playing, state, npeers;
    char name[JAM_NAME + 1], info[JAM_INFO + 1];
    jam_line_t line;                     /* the shared timeline, on our own clock */
    jam_line_t their;                    /* the leader's, on its clock */
    jam_peer_t peer[JAM_PEERS];
    /* the leader's clock: theirs = ours + off */
    struct { uint32_t off, rtt, at; } ping[8];
    uint8_t nping, iping, have_off, have_line;
    uint32_t off, best_rtt, lead_seen, t_ping, t_say;
    uint32_t pong_to, pong_t1, pong_t2;
    uint8_t pong_due;
    uint32_t tick_last;                  /* jam_ticks */
    uint8_t tick_on;
} jam_t;

void jam_init(jam_t *j, uint32_t id, int kind, const char *name, uint32_t now_us);
void jam_say(jam_t *j, int playing, const char *info);        /* what the others see of us */
int jam_recv(jam_t *j, const uint8_t *b, uint32_t n, uint32_t rx_us);   /* 1 = one of ours */
uint32_t jam_step(jam_t *j, uint32_t now_us, uint8_t out[JAM_LEN]);     /* call until 0: bytes to broadcast */

void jam_take_lead(jam_t *j);            /* the timeline goes on as it is: nobody hears the change */
void jam_lead_timeline(jam_t *j, uint32_t at_us, uint32_t beat_q16, uint32_t mbpm);   /* the leader's: where its beat is */
void jam_tempo(jam_t *j, uint32_t mbpm); /* the leader's: a new tempo from now, the count unbroken */

int jam_running(const jam_t *j);         /* there is a timeline to follow */
uint32_t jam_beat(const jam_t *j, uint32_t at_us);
/* a track of track_mbpm to the leader's: the pitch in 1/100 %, half or double time if nearer (*mult 1, 2 half, 3 double);
 * 0 done, -1 out of range (nothing to change) */
int jam_match(const jam_t *j, uint32_t track_mbpm, int32_t range, int32_t *pitch, int *mult);
/* how far a beat phase (Q16 of a beat) is from the leader's, -32768..32767: + ours is ahead */
int32_t jam_phase(const jam_t *j, uint32_t at_us, uint32_t phase_q16);
/* sequencer ticks due up to now (per: ticks a beat); *first the number of the first. After a jump of the timeline none
 * is played twice and at most a beat is caught up */
uint32_t jam_ticks(jam_t *j, uint32_t now_us, uint32_t per, uint32_t *first);
uint32_t jam_to_bar(const jam_t *j, uint32_t now_us);         /* microseconds to the next bar's first beat */
