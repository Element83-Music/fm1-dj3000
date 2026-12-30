# FM1-DJ3000: player's guide

New here? Do "Your first track", then "Your first jam". [CONTROLS.txt](../CONTROLS.txt) is the one-page list of every
key, to print. [HOW-IT-WORKS.md](HOW-IT-WORKS.md) explains what happens inside.

## What you need

- An M-VAVE FM-1 with FM1-DJ3000 on it. For a jam, two to six of them (tested on real units with two decks, and with one deck and an ER1 drum machine).
- Tracks as MP3s, prepared in rekordbox and exported to a USB stick. The export carries the beat grids, cues and
  waveforms. A stick with only MP3 files on it does not work.
- A powered OTG Y-cable or powered USB hub for the stick, because the FM-1 gives it no power. Or a Mac and a USB cable.
- Headphones or a speaker.

## At power-on (from 2.0)

A menu asks what this FM-1 is: **DJ DECK**, or **JAM FADER**, a wireless crossfader for the decks of a jam. SELECT chooses and
SAVE starts it; the last one used is lit. To change, switch the FM-1 off and on. The rest of this guide is about the deck. For
the fader, see [FM1-JamFader](https://github.com/Element83-Music/fm1-jamfader): it is the same one, with the same controls.

![JAM FADER: every button, knob and key](control-map-fader.png)

## Your first track, from a USB stick

> Tested on two real FM-1s. If a track loads and runs but makes no sound, check that it is an MP3: other formats do not
> play. Convert it, then export it again from rekordbox.

1. Put the stick on the powered cable or hub and plug that into the FM-1.
2. Press HOME to open the list. It shows ALL TRACKS and your playlists.
3. Turn SELECT to a playlist and press SAVE to open it. OCT- goes back.
4. Turn SELECT to a track and press SAVE. It loads, and the deck shows.
5. Press the lowest G key, or the PLAY button. Press again to pause.

A track loads only while the deck is paused. In the list, PRESETS moves a screen at a time and SEL changes the order:
playlist order, by artist, by BPM.

## Your first track, from a Mac

1. On the FM-1, press GLO. Turn SELECT to MUSIC FROM, turn PRESETS to COMPUTER and press SAVE. The FM-1 restarts and
   remembers this.
2. On the Mac, once: install Python 3 and ffmpeg, then run `pip3 install mido python-rtmidi` in Terminal.
3. Quit any other program that uses the FM-1, such as M-Flasher.
4. In the folder of this repository, run `python3 tools/fm1_drive.py --kbps 128 /Volumes/YOUR_STICK`. Any folder with a
   rekordbox export in it works too.
5. Press HOME on the FM-1 and go on as with a stick.

For several FM-1s on one Mac, run `python3 tools/fm1_two.py /Volumes/YOUR_STICK`. It does not convert, so the MP3s should
be 128 kb/s already. Ctrl-C stops either one. To go back to a stick, set MUSIC FROM to USB STICK and press SAVE.

## The deck

![Every button, knob and key](control-map.png)

![The deck](card.png)

- **Top line:** the jam's state, and four boxes that count the bar.
- **Middle:** title, artist and key. The waveform scrolls past the white line, which is where you are. The ticks are beats.
- **The bar under it:** the whole track, with hot cues above it and memory cues (red) below.
- **Numbers:** the BPM now, the tempo change, the time, and the beat jump, loop or roll.
- **Bottom:** which switches are on, and the eight hot cues.

### Playing and cueing

- **PLAY / PAUSE (G):** starts and pauses.
- **CUE (F):** while paused, it sets the cue point where you are. Hold it there and the track plays until you let go.
  While playing, it goes back to the cue point and stops.
- **Nudge (A slower, B faster):** while playing, holding one bends the track to line it up. While paused, it searches.
- **PRESETS** does the same as a jog wheel. **KNOB 3** moves quickly through a paused track.
- **SELECT** sets the tempo, -10 % to +10 %. SEQ puts it back to 0. ENV is key lock: the tempo changes, the key does not.

### Hot cues and memory cues

- The eight upper white keys from F to F are hot cues A to H. Press an empty one to set it. Press it again to play from there.
- Hold REC and press a hot cue to clear it.
- REC alone sets a memory cue where you are, or removes the one there. OCT- and OCT+ go to the one before or after.
- Cues from rekordbox load with the track. Cues you set on the FM-1 are forgotten when another track loads.

### Loops, rolls, slip and jumps

- **C** loops four beats, and pressing it again leaves the loop. **F#** and **G#** set the start and end by hand.
  **A#** leaves the loop, or goes back into it. **C#** halves it and **D#** doubles it.
- **Upper black keys** are slip rolls: hold one to repeat 1/16 to 2 beats. When you let go, the track is where it would have
  been anyway.
- **LFO** is slip: loops and hot cues play over the top while the track keeps its place underneath.
- **D** and **E** jump back and forward. KNOB 2 sets how far, from 1 to 64 beats.
- **EDIT** (from 2.0) sets the beat grid: press it on the first beat of a bar, paused or playing, when the grid from
  rekordbox is off. It moves the grid, not the music, and it lasts until you load another track. It does not change the
  BPM. In a jam, press SEL off and on afterwards to line the track up.
- **QUANTIZE** (the top G) puts cues, loops and jumps on the beat. Leave it on unless you want them exactly where you press.

## Your first jam

You need two or more FM-1s. The other ones can run FM1-DJ3000 or any firmware that speaks FM1-JAM.

1. On one FM-1, press GLO, turn SELECT to JAM, turn PRESETS to HOST and press SAVE. It restarts and shows HOSTING.
2. On each of the others do the same with JOIN. They show LOOKING, then JOINED. Leave their decks paused until they do.
3. Load a track on each.
4. Press PLAY on one. It shows LEADING, and its tempo and beat are now everybody's.
5. Press PLAY on another, then SEL. It shows SYNC: its tempo and beat move to the leader's.
6. If it sounds a little off, hold A or B until it is right. It stays where you leave it.

Good to know:

- **SEL again** lets go. The deck keeps the BPM it has.
- **Turning SELECT** also lets go of SYNC.
- **Hold FX** to take the lead. The beat goes on without a break.
- **A track with a bad beat grid:** turn QUANTIZE off before SEL. Then only the BPM follows, and you match the beat by hand.
- **Very different tempos:** half or double time is used if that is nearer. If more than 10 % is needed, it says
  MASTER IS OUT OF REACH.
- **If the leader leaves,** the beat goes on and another FM-1 takes over.
- **The host is only the WiFi.** It does not have to lead. If the host is switched off, the network is gone.
- To stop, set JAM to OFF and press SAVE on each.

### What the top left says

| Word | Meaning |
|---|---|
| STARTING, HOSTING | This FM-1 makes the network: starting it, and ready |
| LOOKING, JOINED | This FM-1 looks for the host, and has found it |
| NO JAM | It has not found the host, and looks only while the deck is paused |
| JAM READY | Somebody leads. Press SEL to follow |
| SYNC | This deck follows |
| LEADING | This deck sets the tempo and beat |

The small +1, +2 beside it is how many others are in the jam.

## Settings (GLO)

SELECT picks a row, PRESETS changes it.

| Row | Choices |
|---|---|
| MUSIC FROM | USB STICK or COMPUTER. Press SAVE. Going to COMPUTER restarts it |
| JAM | OFF, HOST or JOIN. Pause first, then press SAVE; it restarts |
| BEAT JUMP | 1 to 64 beats |
| TIME SHOWN | LEFT or PLAYED |
| WAVEFORM | CLOSE, NORMAL or WIDE |
| USB STICK | Press SAVE to read the stick again. Pause first, and load your track again after it |

GLO again shows the diagnostics, for finding out why something stutters.

## If something is wrong

| You see or hear | Try |
|---|---|
| PLUG IN A USB STICK, with one plugged in | The stick needs power: use a powered Y-cable or hub |
| NO ANSWER, TRYING AGAIN | The stick is slow to start. It is asked again up to five times, about 3 seconds apart |
| NO ANSWER. SEL: RESCAN | Check its power, then press SEL to look again. If that does not help, unplug the stick from its power too |
| NO REKORDBOX EXPORT | Export to the stick from rekordbox. Copying MP3s is not enough |
| NO FAT / EXFAT | Format the stick as FAT32 or exFAT, then export again |
| WAITING FOR THE COMPUTER | Start the player on the Mac, or set MUSIC FROM to USB STICK |
| The Mac player finds no FM-1 | Quit M-Flasher and other MIDI programs, then plug the cable in again |
| PAUSE BEFORE LOADING | Pause the deck, then press SAVE |
| It stays on LOOKING | Pause the deck, bring the units close, check that one shows HOSTING |
| In sync but on the wrong beat | Check the beat grid in rekordbox, or nudge with A and B |
| Gaps after hot cues or rolls in a jam | Use a USB stick, not the computer. With JAM on, less can be kept ready |
| Skips from the computer | Use 128 kb/s MP3s (`--kbps 128`) |
| It does not start | Hold OCT- while switching on, then install again |
