/* SPDX-License-Identifier: MPL-2.0 */
/* FM1-JAM (fm1jam.h). A datagram: "FJ", version, type, id, term, seq-less (each stands alone), then by type:
 *   S state: kind, playing, leads, mbpm, at_us, beat, name, info     P ping: leader's id, t1     Q pong: to, t1, t2, t3 */
#include "fm1jam.h"
#include <string.h>
#define SAY_US 100000u                   /* the leader's state, ten a second */
#define SAY_SLOW_US 500000u              /* the others' */
#define PING_US 250000u
#define GONE_US 3000000u
#define PEER_GONE_US 6000000u

static void p32(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v, b[1] = (uint8_t)(v >> 8), b[2] = (uint8_t)(v >> 16), b[3] = (uint8_t)(v >> 24); }
static uint32_t g32(const uint8_t *b) { return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24; }
static void text(char *d, const char *s, uint32_t n)   /* printable ASCII, always ended */
{
    uint32_t i;
    for (i = 0; i < n && s && s[i]; i++)
        d[i] = s[i] >= 32 && s[i] < 127 ? s[i] : '?';
    for (; i <= n; i++)
        d[i] = 0;
}
static uint32_t line_at(const jam_line_t *l, uint32_t t)
{
    /* (within a few seconds of its anchor: single precision keeps 1/65536 beat) */
    return l->beat + (uint32_t)(int32_t)((float)(int32_t)(t - l->at_us) * (float)l->mbpm * (65536.0f / 60e9f));
}
static void anchor(jam_line_t *l, uint32_t t) { l->beat = line_at(l, t); l->at_us = t; }

void jam_init(jam_t *j, uint32_t id, int kind, const char *name, uint32_t now)
{
    memset(j, 0, sizeof *j);
    j->id = id ? id : 1u;
    j->kind = (uint8_t)kind;
    text(j->name, name, JAM_NAME);
    j->now = j->t_say = j->t_ping = now;
    j->line.at_us = now;
    j->line.mbpm = 120000;
}
void jam_say(jam_t *j, int playing, const char *info)
{
    j->playing = playing != 0;
    text(j->info, info, JAM_INFO);
}

static void follow(jam_t *j, uint32_t leader, uint16_t term, uint32_t t)
{
    if (leader != j->leader) {           /* another clock: worked out again (the line runs on meanwhile) */
        j->nping = j->iping = 0;
        j->have_off = j->have_line = 0;
        j->t_ping = t;
        if (leader != j->id)
            j->state = JAM_FINDING;
    }
    j->leader = leader;
    j->term = term;
    j->lead_seen = t;
}
void jam_take_lead(jam_t *j)
{
    if (j->leader == j->id)
        return;
    anchor(&j->line, j->now);
    follow(j, j->id, (uint16_t)(j->term + 1u), j->now);
    j->state = JAM_LEADING;
    j->t_say = j->now - SAY_US;
}
void jam_lead_timeline(jam_t *j, uint32_t at, uint32_t beat, uint32_t mbpm)
{
    if (j->leader != j->id || mbpm < 20000u || mbpm > 400000u)
        return;
    j->line.at_us = at, j->line.beat = beat, j->line.mbpm = mbpm;
}
void jam_tempo(jam_t *j, uint32_t mbpm)
{
    if (j->leader != j->id || mbpm < 20000u || mbpm > 400000u)
        return;
    anchor(&j->line, j->now);
    j->line.mbpm = mbpm;
}

static void to_ours(jam_t *j)            /* the leader's line on our clock */
{
    if (!j->have_off || !j->have_line)
        return;
    j->line = j->their;
    j->line.at_us = j->their.at_us - j->off;
    j->state = JAM_LOCKED;
}

int jam_recv(jam_t *j, const uint8_t *b, uint32_t n, uint32_t rx)
{
    uint32_t id;
    uint16_t term;
    if (n < JAM_LEN || b[0] != 'F' || b[1] != 'J' || b[2] != JAM_VERSION)
        return 0;
    id = g32(b + 4);
    term = (uint16_t)(b[8] | b[9] << 8);
    if (!id || id == j->id)
        return 0;
    if (b[3] == 'P') {                   /* a ping for us: its answer at the next step */
        if (g32(b + 12) == j->id && !j->pong_due)
            j->pong_to = id, j->pong_t1 = g32(b + 16), j->pong_t2 = rx, j->pong_due = 1;
        return 1;
    }
    if (b[3] == 'Q') {
        uint32_t t1 = g32(b + 16), t2 = g32(b + 20), t3 = g32(b + 24), rtt, off;
        int i, k = 0;
        if (g32(b + 12) != j->id || id != j->leader)
            return 1;
        rtt = (rx - t1) - (t3 - t2);
        if (rtt > 1000000u)
            return 1;
        off = (t2 - t1) - rtt / 2u;      /* theirs - ours, the way there and back taken as alike */
        j->ping[j->iping].off = off, j->ping[j->iping].rtt = rtt, j->ping[j->iping].at = rx;
        j->iping = (uint8_t)((j->iping + 1u) % 8u);
        if (j->nping < 8)
            j->nping++;
        for (i = 1; i < j->nping; i++)   /* the quickest of the last eight tells the clock best */
            if (j->ping[i].rtt < j->ping[k].rtt)
                k = i;
        j->best_rtt = j->ping[k].rtt;
        if (!j->have_off || (int32_t)(j->ping[k].off - j->off) > 20000 || (int32_t)(j->ping[k].off - j->off) < -20000)
            j->off = j->ping[k].off;
        else                             /* eased in: no step in the beat */
            j->off += (uint32_t)((int32_t)(j->ping[k].off - j->off) / 4);
        if (j->nping >= 2)
            j->have_off = 1;
        to_ours(j);
        return 1;
    }
    if (b[3] == 'S') {
        jam_peer_t *p = 0;
        int i;
        uint32_t mbpm = g32(b + 16);
        if (mbpm < 20000u || mbpm > 400000u)
            return 0;
        for (i = 0; i < JAM_PEERS; i++)
            if (j->peer[i].used && j->peer[i].id == id)
                p = &j->peer[i];
        for (i = 0; i < JAM_PEERS && !p; i++)
            if (!j->peer[i].used)
                p = &j->peer[i], j->npeers++;
        if (p) {
            p->used = 1, p->id = id, p->seen_us = rx, p->term = term, p->mbpm = mbpm;
            p->kind = b[10], p->playing = b[11] & 1u, p->leads = b[11] >> 1 & 1u;
            {
                char t[JAM_INFO + 1];
                memcpy(t, b + 28, JAM_NAME), t[JAM_NAME] = 0, text(p->name, t, JAM_NAME);
                memcpy(t, b + 40, JAM_INFO), t[JAM_INFO] = 0, text(p->info, t, JAM_INFO);
            }
        }
        if (!(b[11] & 2u))
            return 1;
        /* a leader: the latest term's; two at once (two groups meeting, two hands together): the lower id */
        {
            int16_t d = (int16_t)(term - j->term);
            int none = !j->leader || j->state == JAM_CARRYING;
            if (id == j->leader || none || d > 0 || (d == 0 && id < j->leader))
                follow(j, id, term, rx);
            else
                return 1;
        }
        j->their.mbpm = mbpm, j->their.at_us = g32(b + 20), j->their.beat = g32(b + 24);
        j->have_line = 1;
        to_ours(j);
        return 1;
    }
    return 0;
}

static void head(const jam_t *j, uint8_t *o, char type)
{
    memset(o, 0, JAM_LEN);
    o[0] = 'F', o[1] = 'J', o[2] = JAM_VERSION, o[3] = (uint8_t)type;
    p32(o + 4, j->id);
    o[8] = (uint8_t)j->term, o[9] = (uint8_t)(j->term >> 8);
}
uint32_t jam_step(jam_t *j, uint32_t now, uint8_t o[JAM_LEN])
{
    int i, lead = j->leader == j->id;
    j->now = now;
    if (j->pong_due) {
        j->pong_due = 0;
        head(j, o, 'Q');
        p32(o + 12, j->pong_to), p32(o + 16, j->pong_t1), p32(o + 20, j->pong_t2), p32(o + 24, now);
        return JAM_LEN;
    }
    if (now - j->line.at_us < 0x80000000u && now - j->line.at_us > 2000000u)
        anchor(&j->line, now);
    for (i = 0; i < JAM_PEERS; i++)
        if (j->peer[i].used && now - j->peer[i].seen_us < 0x80000000u && now - j->peer[i].seen_us > PEER_GONE_US)
            memset(&j->peer[i], 0, sizeof j->peer[i]), j->npeers--;
    if (!lead && j->leader && now - j->lead_seen < 0x80000000u && now - j->lead_seen > GONE_US) {
        /* the leader is gone: the line goes on, and the unit with the lowest id carries it for the others */
        int lowest = 1;
        j->state = JAM_CARRYING;
        for (i = 0; i < JAM_PEERS; i++)
            if (j->peer[i].used && j->peer[i].id != j->leader && j->peer[i].id < j->id &&
                now - j->peer[i].seen_us < GONE_US)
                lowest = 0;
        if (lowest || now - j->lead_seen > 2u * GONE_US)
            jam_take_lead(j), lead = 1;
    }
    if (!lead && !j->leader)
        j->state = JAM_ALONE;
    if (!lead && j->leader && now - j->t_ping >= (j->nping < 4 ? PING_US / 4u : PING_US) && now - j->t_ping < 0x80000000u) {
        j->t_ping = now;
        head(j, o, 'P');
        p32(o + 12, j->leader), p32(o + 16, now);
        return JAM_LEN;
    }
    if (now - j->t_say >= (lead ? SAY_US : SAY_SLOW_US) && now - j->t_say < 0x80000000u) {
        j->t_say = now;
        head(j, o, 'S');
        o[10] = j->kind, o[11] = (uint8_t)(j->playing | (lead ? 2 : 0));
        p32(o + 16, j->line.mbpm), p32(o + 20, now), p32(o + 24, line_at(&j->line, now));
        memcpy(o + 28, j->name, JAM_NAME);
        memcpy(o + 40, j->info, JAM_INFO);
        return JAM_LEN;
    }
    return 0;
}

int jam_running(const jam_t *j) { return j->state == JAM_LEADING || j->state == JAM_LOCKED || j->state == JAM_CARRYING; }
uint32_t jam_beat(const jam_t *j, uint32_t at) { return line_at(&j->line, at); }

int jam_match(const jam_t *j, uint32_t track, int32_t range, int32_t *pitch, int *mult)
{
    int k, best = 0;
    int32_t bp = 0;
    if (!jam_running(j) || !track)
        return -1;
    for (k = 1; k <= 3; k++) {
        float want = (float)j->line.mbpm * (k == 2 ? 0.5f : k == 3 ? 2.0f : 1.0f), p = (want / (float)track - 1.0f) * 10000.0f;
        int32_t q = (int32_t)(p < 0 ? p - 0.5f : p + 0.5f), a = q < 0 ? -q : q;
        if (a <= range && (!best || a < (bp < 0 ? -bp : bp)))
            best = k, bp = q;
    }
    if (!best)
        return -1;
    *pitch = bp, *mult = best;
    return 0;
}
int32_t jam_phase(const jam_t *j, uint32_t at, uint32_t phase) { return (int16_t)(uint16_t)(phase - jam_beat(j, at)); }

uint32_t jam_ticks(jam_t *j, uint32_t now, uint32_t per, uint32_t *first)
{
    uint32_t b = jam_beat(j, now), t = (b >> 16) * per + (((b & 0xFFFFu) * per) >> 16), d;
    if (!j->tick_on) {
        j->tick_on = 1, j->tick_last = t;
        *first = t;
        return 1;
    }
    d = t - j->tick_last;
    if (!d || d > 0x7FFFFFFFu) {         /* none yet; or the line went back: wait for it, unless it is another line */
        if (d && j->tick_last - t > per)
            j->tick_last = t;
        return 0;
    }
    if (d > per)
        j->tick_last = t - 1u, d = 1;
    *first = j->tick_last + 1u;
    j->tick_last = t;
    return d;
}
uint32_t jam_to_bar(const jam_t *j, uint32_t now)
{
    uint32_t left = (4u << 16) - (jam_beat(j, now) & ((4u << 16) - 1u));
    return (uint32_t)((float)left * (60e9f / 65536.0f) / (float)j->line.mbpm);
}
