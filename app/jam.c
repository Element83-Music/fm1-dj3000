/* SPDX-License-Identifier: MPL-2.0 */
/* The jam on the deck (app.c includes this): the radio on as the host or looking for one, fm1jam.c's shared beat, the
 * SYNC button and the lead.
 *   SYNC once: the track takes the shared tempo, its beat put under the shared one (QUANTIZE on), and follows. A nudge
 *   meanwhile stays: where the track is left is where it is held. SYNC again: let go, the tempo and the place kept.
 *   The leader: its tempo is everybody's; its nudges are its own. */
#include "fm1jam.c"
#include "fm1fade.c"
enum { JM_OFF, JM_HOST, JM_JOIN };
static jam_t jam;
static fade_rx_t fade;                   /* FM1-JamFader: another FM-1 sets our volume (fm1fade.h) */
static uint8_t jam_on;                   /* the radio's mode since the start (set.jam: the next start's) */
static uint32_t jam_mem;                 /* DIAG: the heap's largest piece before the radio */
#ifdef PLAT_HOST
static int jam_sim_up;                   /* (the simulator's network: jam_sim) */
int jam_net_start(void) { return 0; }
static uint32_t jam_net_tx, jam_net_rx, jam_net_err;
#else
int jam_net_start(void);
extern volatile uint32_t jam_net_tx, jam_net_rx, jam_net_err;
#endif

static uint32_t jam_us(void)             /* microseconds, 32 bits round (the platform's 24 MHz count wraps at 3 min) */
{
    static uint32_t last, us, rest;
#ifdef PLAT_HOST
    uint32_t t = plat_ms() * 24000u, d = t - last + rest;   /* (simulated time) */
#else
    uint32_t t = plat_ticks24(), d = t - last + rest;
#endif
    last = t;
    us += d / 24u;
    rest = d % 24u;
    return us;
}
static int fd_net_out(uint8_t *b);
int jam_net_out(uint8_t *b) { return mode == MODE_FADER ? fd_net_out(b) : jam_step(&jam, jam_us(), b) != 0; }
void jam_net_in(const uint8_t *b, uint32_t n)
{
    if (mode == MODE_FADER)
        jam_recv(&jam, b, n, jam_us());
    else if (!fade_recv(&fade, b, n, plat_ms()))
        jam_recv(&jam, b, n, jam_us());
}

static uint32_t jam_id(void)
{
    const uint8_t *u = plat_chip_uid();
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; u && i < 16; i++)
        h = (h ^ u[i]) * 16777619u;
    return h ? h : 1u;
}
static void jam_begin(void)              /* at the start, after the sound's memory */
{
    static const char HX[] = "0123456789ABCDEF";
    char name[16];
    uint32_t id = jam_id();
    int i;
    jam_on = set.jam;
    jam_init(&jam, id, JAM_DECK, "DECK", jam_us());
    fade_listen(&fade, id);
    if (!jam_on)
        return;
#ifdef PLAT_HOST
    {                                    /* (the radio's share of the heap, in the simulator) */
        static void *radio[16];
        for (i = 0; i < 16; i++)
            if (!radio[i])
                radio[i] = malloc(6000);
    }
#endif
    memcpy(name, "FM1-JAM-", 8);
    for (i = 0; i < 4; i++)
        name[8 + i] = HX[id >> (12 - 4 * i) & 15u];
    name[12] = 0;
    memcpy(jam.name, "DECK ", 5);
    memcpy(jam.name + 5, name + 8, 5);
    plat_wifi_manual(1);
    plat_wifi_host(jam_on == JM_HOST ? name : "");
    plat_wifi_on(1);
}
static int jam_linked(void) { return jam_on && plat_wifi_state() == WIFI_CONNECTED; }
static int jam_others(void)              /* somebody else is playing */
{
    int i, n = 0;
    for (i = 0; i < JAM_PEERS; i++)
        n += jam.peer[i].used && jam.peer[i].playing;
    return n;
}

/* ---- the deck against the shared beat */
static struct {
    uint8_t on, mult, held;              /* on: SYNC; held: the place being kept is hold */
    int32_t hold;                        /* where the track is kept: + ahead of the shared beat, Q16 */
    uint32_t wait_ms, mbpm;              /* nothing corrected until then (a nudge, a jump); the tempo followed */
    int32_t err_us;                      /* DIAG */
} sy;
static int jam_leads(void) { return jam.state == JAM_LEADING; }
static uint32_t track_mbpm(void) { return (uint32_t)(base_bpm() / (1 + tempo.base / 10000.0) * 1000 + 0.5); }

static int deck_place(int32_t *i, double *f)   /* the track's place: f beats after the grid's beat i. Before the first
                                          * beat f is below 0, the first gap carried back: the grid counts there too */
{
    const grid_t *g = &D->track.grid;
    double pos = deck_position(D, now_s());
    uint32_t a;
    *i = grid_index_at(g, pos);
    if (g->n < 2 || (*i >= 0 && (uint32_t)*i + 1u >= g->n))
        return 0;
    if (*i < 0)
        *i = 0;
    a = grid_time(g, (uint32_t)*i);
    *f = (pos - a) / (double)(grid_time(g, (uint32_t)*i + 1u) - a);
    return 1;
}
static int deck_bar(int32_t *q)          /* the track's place in its bar, Q16 of a beat, 0..4 */
{
    int32_t i;
    double f;
    if (!deck_place(&i, &f))
        return 0;
    *q = (int32_t)(((uint32_t)(grid_bar(&D->track.grid, (uint32_t)i) - 1) * 65536u + (uint32_t)(int32_t)(f * 65536)) & 0x3FFFFu);
    return 1;
}
static int deck_phase(int32_t *q)        /* the track's place against the shared beat, Q16 of a beat; 0 no grid */
{
    int32_t i;
    double f;
    uint32_t b;
    if (!deck_place(&i, &f))
        return 0;
    b = ((uint32_t)i << 16) + (uint32_t)(int32_t)(f * 65536);
    b = sy.mult == 2 ? b * 2u : sy.mult == 3 ? b / 2u : b;   /* (at half the shared tempo: its beats twice as long) */
    *q = jam_phase(&jam, jam.now + (jam_us() - jam.now), b);
    return 1;
}
static double phase_ms(int32_t q)        /* in the track's own milliseconds */
{
    double beat = beat_ms_at(D, deck_position(D, now_s()));
    return q / 65536.0 * beat * (sy.mult == 2 ? 0.5 : sy.mult == 3 ? 2 : 1);
}
static void deck_align(void)             /* the track's beat put under the shared one: half a beat at most */
{
    int32_t q;
    double t = now_s(), to;
    if (!deck_phase(&q))
        return;
    to = deck_position(D, t) - phase_ms(q);
    if (to >= 0) {
        deck_seek(D, to, t);
        if (rolling)
            deck_seek(&under, deck_position(&under, t) - phase_ms(q), t);
    }
    sy.hold = 0, sy.held = 1;
}
static void line_from_deck(void)         /* the leader: the shared beat is the track's from here, bars and all */
{
    int32_t b;
    sy.mult = 1;
    if (deck_bar(&b))
        jam_lead_timeline(&jam, jam_us(), (jam_beat(&jam, jam_us()) & ~((4u << 16) - 1u)) + (uint32_t)b,
                          (uint32_t)(base_bpm() * 1000 + 0.5));
    sy.hold = 0, sy.held = 1;
}
static void line_bars(void)              /* the leader: the shared bar moved by whole beats to the track's (the beat goes
                                          * on unbroken; drum machines find the one again) */
{
    int32_t b, d;
    uint32_t us = jam_us(), at = jam_beat(&jam, us);
    if (sy.mult != 1 || !deck_bar(&b))
        return;
    d = (int32_t)(((uint32_t)b - at) << 14) >> 14;           /* -2..2 beats */
    if (d < 39322 && d > -39322)         /* (0.6: a nudge is no other beat) */
        return;
    jam_lead_timeline(&jam, us, at + (uint32_t)((d + (d < 0 ? -32768 : 32768)) / 65536 * 65536), jam.line.mbpm);
}

static void sync_match(void)             /* the shared tempo taken */
{
    int32_t p;
    int m;
    if (jam_match(&jam, track_mbpm(), PITCH_MAX, &p, &m)) {
        sy.on = 0;
        app_say("SYNC", "MASTER IS OUT OF REACH");
        return;
    }
    sy.mult = (uint8_t)m;
    sy.mbpm = jam.line.mbpm;
    tempo_set(p);
}
static void sync_key(void)
{
    if (sy.on) {
        sy.on = 0;
        tempo_apply();
        app_say("SYNC OFF", "BPM KEPT");
        return;
    }
    if (!jam_on) {
        app_say("SYNC", "TURN JAM ON: GLO");
        return;
    }
    if (jam_leads()) {
        app_say("SYNC", "YOU ARE LEADING");
        return;
    }
    if (!jam_running(&jam)) {
        app_say("SYNC", jam_linked() ? "NOBODY IS LEADING" : "NOT CONNECTED YET");
        return;
    }
    if (!D->rekordbox_id)
        return;
    sy.on = 1;
    sync_match();
    if (!sy.on)
        return;
    sy.held = 0;
    if (set.quant && D->playing && !D->cue_playing)
        deck_align();
    app_say("SYNC ON", set.quant ? sy.mult == 1 ? "BPM AND BEAT" : "HALF / DOUBLE TIME" : "BPM ONLY");
}
static void lead_key(void)
{
    if (!jam_on || jam_leads()) {
        app_say("LEAD", jam_on ? "YOU HAVE IT" : "TURN JAM ON: GLO");
        return;
    }
    jam_take_lead(&jam);
    sy.on = 0, sy.held = 0, sy.mult = 1;
    app_say("LEAD", "YOU SET THE TEMPO");
}
static void jam_play_starts(void)        /* PLAY pressed (the track not running before) */
{
    if (!jam_on)
        return;
    if (fade.from && !fade_heard(&fade, plat_ms())) {   /* the fader is gone: ours again, or we might stay silent */
        if (fade.gain < FADE_FULL)
            app_say("NO FADER", "OWN VOLUME AGAIN");
        fade_free(&fade);
    }
    if (!jam_running(&jam))
        jam_take_lead(&jam);             /* (the first to play leads) */
    if (jam_leads()) {
        if (jam_others() && set.quant && jam.line.mbpm == (uint32_t)(base_bpm() * 1000 + 0.5)) {
            deck_align();                /* (the others play on this beat: ours comes in on it, and brings its bar) */
            line_bars();
        } else
            line_from_deck();
    } else if (sy.on) {
        sync_match();
        if (sy.on && set.quant)
            deck_align();
    }
    sy.wait_ms = plat_ms() + 150u;
}
static void sync_wait(void) { sy.wait_ms = plat_ms() + 150u, sy.held = 0; }   /* a jump: where it lands is kept */

static double sync_bend(void)            /* each frame: the small correction that holds the track, % */
{
    int32_t q, e;
    double ms, c;
    if (!jam_on || !D->playing || D->cue_playing || !(sy.on || jam_leads()) || !jam_running(&jam))
        return 0;
    if (!sy.on && !set.quant)
        return 0;
    if (tempo.key || tempo.jog) {        /* a nudge: free, and kept where it ends */
        sync_wait();
        return 0;
    }
    if (rolling || slipping || (D->looping && loop_x8(D) % 8)) {
        sy.wait_ms = plat_ms() + 150u;
        return 0;
    }
    if ((int32_t)(plat_ms() - sy.wait_ms) < 0 || !deck_phase(&q))
        return 0;
    if (jam_leads() && !(D->looping && loop_x8(D) % 32))
        line_bars();                     /* (a hot cue, a beat jump: to another beat of the bar) */
    if (!sy.held)
        sy.hold = q, sy.held = 1;
    e = (int16_t)(uint16_t)(q - sy.hold);
    ms = phase_ms(e);
    sy.err_us = (int32_t)(ms * 1000);
    if (ms > 60 || ms < -60) {           /* (not a drift: the shared beat or the track jumped) */
        sy.held = 0;
        return 0;
    }
    if (ms < 0.7 && ms > -0.7)
        return 0;
    c = -ms * 0.05;                      /* (gone in about two seconds) */
    c = c > 0.4 ? 0.4 : c < -0.4 ? -0.4 : c;
    return (int32_t)(c * 50) / 50.0;
}

static void jam_frame(void)
{
    static uint32_t look, last_line, fade_was;
    int st = plat_wifi_state();
    if (!jam_on)
        return;
    if (jam_linked())
        jam_net_start();
    else if (jam_on == JM_JOIN && (st == WIFI_ON || st == WIFI_FAILED) && !D->playing &&   /* (a look takes the processor
                                    * for a second or two: only while paused) */
             (int32_t)(plat_ms() - look) >= 0) {
        char s[33];
        int i, sec, got = 0;
        look = plat_ms() + 6000u;
        for (i = 0; i < 12 && !got && plat_wifi_found(i, s, 0, &sec); i++)   /* (the strongest first) */
            if (!memcmp(s, "FM1-JAM-", 8) && !sec)
                got = plat_wifi_join(s, "") == 0;
        if (!got)
            plat_wifi_scan();
    }
#ifndef PLAT_HOST
    if (!jam_linked())
#else
    if (!jam_sim_up)
#endif
    {                                    /* no network: the beat goes on by itself, nothing sent */
        uint8_t b[JAM_LEN];
        while (jam_step(&jam, jam_us(), b))
            ;
    }
    jam_say(&jam, D->playing, D->track.title);
    {
        uint32_t f = fade.from ? 1u + (uint32_t)fade_heard(&fade, plat_ms()) : 0;
        if (f != fade_was) {
            if (f == 2)
                app_say("FADER", "FOUND");
            else if (f == 1)
                app_say("FADER LOST", "VOLUME KEPT");
            fade_was = f;
        }
    }
    if (jam_leads() && D->playing && !D->cue_playing) {   /* the leader's tempo: the pitch knob's, not the nudges */
        uint32_t m = (uint32_t)(base_bpm() * 1000 + 0.5);
        if (m != jam.line.mbpm)
            jam_tempo(&jam, m);
    } else if (sy.on && jam_running(&jam) && jam.line.mbpm != sy.mbpm)
        sync_match();
    if (jam.leader != last_line) {
        if (last_line == jam.id && jam.leader)
            app_say("JAM", "SOMEONE ELSE LEADS NOW");
        last_line = jam.leader;
        ui.redraw = 1;
    }
    tempo_apply();
}
static const char *jam_word(void)        /* the deck's top left */
{
    if (jam_leads())
        return "LEADING";
    if (sy.on)
        return "SYNC";
    if (jam_running(&jam))
        return "JAM READY";
    if (jam_linked())
        return jam_on == JM_HOST ? "HOSTING" : "JOINED";
    return jam_on == JM_HOST ? "STARTING" : D->playing ? "NO JAM" : "LOOKING";
}
