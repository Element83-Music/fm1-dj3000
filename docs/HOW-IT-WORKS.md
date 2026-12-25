# How FM1-DJ3000 works

For the curious, and for makers who want their own firmware to join the jam. You do not need any of this to play.

## In short

The FM-1 reads what rekordbox wrote on the stick: the track list, beat grids, cues and waveforms. It decodes the MP3 as it
plays and changes its speed to match the tempo. In a jam, no music goes over WiFi. The FM-1s only agree on where the
beat is, many times a second, and each keeps its own track on it.

## From the stick to your ears

1. **The files.** `usbmsc.c` reads the stick, `fat.c` its FAT or exFAT, `pdb.c` rekordbox's track list and playlists, and
   `anlz.c` the grids, cues and waveforms. Nothing is ever written to the stick.
2. **The computer instead.** With MUSIC FROM on COMPUTER, `tools/fm1_drive.py` pretends to be the stick: it sends the same
   data as MIDI messages (`pcdrive.c`). That cable carries about 32 KB a second, which is why 128 kb/s MP3s work best.
3. **The sound.** `audio.c` decodes the MP3 into a short store of sound, under half a second long. The playhead is what counts: the
   sound follows it, and after a jump it starts again from the new place.
4. **The deck.** `app.c` holds the keys, knobs, cues, loops and screen. Slip and rolls keep a second, silent playhead
   that goes on underneath. Letting go returns to it.
5. **Instant hot cues.** The first moments of the hot cues are kept ready in memory. WiFi needs that memory, so with
   JAM on they are not, and the first hot cue of a track can start about 17 ms late.

## The jam

### The network

The host makes an open WiFi network called FM1-JAM- and four characters. The others look for that name and join; up to five
fit. There is no password, so anyone near can join it, but it leads nowhere: it has no internet and carries only the
messages below.

### One beat for all

One unit leads. Ten times a second it says: "at this moment on my clock, the beat count is this, and the tempo is that."
From that, any unit can work out where the beat is at any time.

### Agreeing on the time

Every FM-1 has its own clock, and WiFi delivers messages early and late. So each follower asks the leader the time four
times a second and measures how long the answer took. It takes the way there and back as equal, trusts the quickest of the
last eight answers, and eases small changes in, so the beat never jumps.

### Keeping the track on the beat

- SEL sets the tempo to the leader's and, with QUANTIZE on, moves the track by half a beat at most to line the beats up.
- From then on, if the track is more than 0.7 ms from its place, its speed changes by up to 0.4 % until it is back.
- After a nudge, the new place is the one that is kept. That is how a track with a slightly wrong grid can still be held.
- The leader's nudges are its own: they do not move the others.
- When the leader starts, or jumps to another beat of the bar, the shared bar follows its track's beat grid. So a drum machine
  in the jam finds the "one" again.

### When someone leaves

If the leader is silent for three seconds, the beat carries on and one of the others takes over. If two units lead at the
same time, the one that took the lead last wins.

## Joining the jam from your own firmware

`app/fm1jam.c` and `app/fm1jam.h` are the whole of it, with no DJ code, no network code and no memory allocation. They are
MPL-2.0: use them in any firmware, and publish your changes to those two files.

1. Join the open network whose name begins FM1-JAM-, or host one.
2. Call `jam_init` once, with an id that is different on every unit.
3. In your main loop, call `jam_step` until it returns 0, and broadcast each 64-byte message on UDP port 38311.
4. Give every message that arrives on that port to `jam_recv`, with the time it arrived in microseconds.
5. For a sequencer, call `jam_ticks`: 4 a beat for sixteenths, 24 for a MIDI clock. `jam_to_bar` says how long until the
   next bar. For a deck, use `jam_match` for the tempo and `jam_phase` for how far off the beat you are.
6. To lead, call `jam_take_lead` and then `jam_lead_timeline`.

`tests/fm1jam_test.c` runs six units with drifting clocks and a bad network, on your computer.

### The messages

Every message is 64 bytes, numbers low byte first. Bytes 0 to 11 are `FJ`, version 1, the type, the sender's id (4 bytes), the
term (2 bytes, one higher each time the lead is taken), and for state messages the kind and the flags.

| Type | What it says |
|---|---|
| `S` state | Kind (deck, drums, synth, other), playing, leading, then from byte 16: tempo in 1/1000 BPM, the sender's time, the beat in 1/65536 of a beat, a name (12) and a text (20) |
| `P` ping | From byte 12: the leader's id and the asker's time |
| `Q` answer | From byte 12: the asker's id, its time, when the ping came in and when the answer left |

The leader sends its state ten times a second, the others twice.

## The simulator and the tests

`tests/run_tests.sh` builds the same source for a Linux computer and presses the keys by script. It checks tempo, position, loops,
sync and gaps, using test music made in code. It does not show everything: real WiFi, real USB sticks and the real
processor's speed can only be tried on an FM-1.
