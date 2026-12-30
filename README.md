# FM1-DJ3000

**Two pieces of gear. One firmware. You choose at power-on.**

Switch your M-VAVE FM-1 on and it asks what you want it to be (from 2.0 beta):

- 🎧 **DJ DECK:** play your rekordbox tracks with hot cues, loops, slip rolls and key lock, in time with up to five other
  FM-1s over their own WiFi.
- 🎚️ **JAM FADER:** the white keys become a wireless crossfader for the other decks in the room.

No reinstalling, no computer: switch off and on to swap roles.

Presented by Element 83, a Bass Music Producer/DJ from the Pacific Northwest USA.

![The menu at power-on](docs/menu.png) ![The deck, in sync](docs/card.png) ![The tracks](docs/tracks.png) ![The settings](docs/settings.png)

![DJ DECK, every button, knob and key: the control map](docs/control-map.png)

![JAM FADER, every button, knob and key: the control map](docs/control-map-fader.png)

The deck plays the MP3s of a rekordbox USB stick, or of a folder on your computer over the USB cable: tempo of +/-10 % with
key lock, cue, hot cues A to H, memory cues, loops, slip, slip rolls, beat jump, quantize, scrolling waveforms and
playlists. One FM-1 hosts a jam, the others join, and each deck follows the leader's tempo and beat.

Made from [DJ-FM 1500](https://github.com/FranciscoOutonB/dj-fm-1500) 0.1.4 by Francisco Outón, which has two decks,
a mixer, effects and Pro DJ Link. If you want those, use his.

> Not affiliated with or endorsed by M-VAVE, JieLi, AlphaTheta or Pioneer DJ. rekordbox is a trademark of its owner,
> named only to say which USB sticks this reads.

## New in 2.0 beta, since 1.3

- **DJ DECK or JAM FADER**, chosen on a menu at power-on.
- **Wireless volume:** a deck follows the fader and shows its number and volume (first in 1.4 beta).
- **EDIT sets beat 1** of the beat grid, paused or playing. The music does not move.
- **USB sticks:** a slow one is tried again by itself, and you can look again without a restart.
- **The control map** above: every button, knob and key.

## Before you install

- **Back up first.** FM1-DJ3000 does not read other firmwares' projects, presets or samples, and it can overwrite them.
- You can leave it again at any time: install another firmware, or the official V15, the same way. The package brings
  its own update loader. If an FM-1 does not start, hold OCT- while you switch it on and install again.
- It works on both kinds of FM-1, with flash chip 0x856014 and with 0xB36014.

## What has been tested

- **On real FM-1s:** playing from USB sticks exported from rekordbox, on two units: playlists, tracks, cue points and hot
  cues all load and work. Also playing from a Mac.
- **Jam on real FM-1s:** two FM1-DJ3000 decks in sync, and one FM1-DJ3000 deck in sync with an FM-1 running the ER1 drum
  machine firmware.
- **2.0 beta on real FM-1s, with the older and the newer flash chip:** the menu, and that it remembers the last mode. On one of
  them also the deck, without a skip, and the fader with one deck. Fading between two decks has only been tried in a simulator.
- **USB stick and EDIT on real FM-1s (test versions before 2.0):** a powered USB stick is read at power-on and again after it
  is unplugged and plugged back in, EDIT sets the beat grid, and two decks jam. The new tries for a stick that does not
  answer, and EDIT during a jam, have only been tried in a simulator.

## Playing

**[Player's guide](docs/GUIDE.md)** · [every control on one page](CONTROLS.txt) · [how it works](docs/HOW-IT-WORKS.md)

To begin, choose DJ DECK at power-on: SELECT chooses, SAVE starts. Then:

1. **From a USB stick:** export tracks to it from rekordbox (FAT32 or exFAT). The FM-1 gives the stick no power, so use
   a powered OTG Y-cable or a powered hub. HOME opens the tracks, SELECT picks, SAVE loads, G plays.
2. **From a Mac:** press GLO, turn PRESETS on MUSIC FROM to COMPUTER and press SAVE. Then on the Mac:
   `pip3 install mido python-rtmidi` once, and `python3 tools/fm1_drive.py --kbps 128 /Volumes/YOUR_STICK`
   (any folder with a rekordbox export in it; `--kbps` needs ffmpeg). For several FM-1s on one Mac:
   `python3 tools/fm1_two.py /Volumes/YOUR_STICK`, with MP3s of 128 kb/s.
3. **Jam:** press GLO and set JAM to HOST on one FM-1 and JOIN on the others, SAVE on each. The first to press PLAY
   leads. SEL puts a deck in sync, SEL again lets it go.
4. **Stick not found (from 2.0 beta):** HOME, then SEL looks for it again. Or GLO, the USB STICK row, SAVE, with the deck
   paused.
5. **Crossfader:** switch another FM-1 on as JAM FADER (from 2.0 beta), or use one with
   [FM1-JamFader](https://github.com/Element83-Music/fm1-jamfader), the same fader as a firmware of its own. Its white keys fade
   between two decks of the jam; each deck's top line shows its number and volume, such as 2:100%.

The host makes an open WiFi network, FM1-JAM-XXXX, with no password. It carries only the shared beat, no music.

## Known limits

- MP3 only. A track in another format still loads and its deck runs, but without sound: convert it to MP3 and export it
  again. Hot cues and memory cues set on the FM-1 last until another track is loaded; nothing is written to the stick.
- With JAM on, the first hot cue of a track starts with a gap of about 17 ms, and hot cues and rolls gap when the music
  comes over the computer's cable.
- The computer's cable carries about 32 KB a second: at 160 kb/s and above, jumps make the sound skip.
- A joining FM-1 looks for the host only while its deck is paused.
- No mixer, second deck, EQ or effects. EDIT (from 2.0) moves the beat grid until another track is loaded; its BPM cannot be
  changed.

## Building

On Linux, with python3 (Pillow, numpy, scipy, pyfatfs), gcc and ffmpeg:

```
sh base/tools/get_toolchain.sh       # JieLi's toolchain, into ~/.jieli/toolchain
git clone --depth 1 --branch AC79NN_SDK_V1.2.1_2023-12-13 https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git ~/fw-AC79_AIoT_SDK
./build.sh                           # app/build/fm1dj3000.fwsc
./build.sh --release 1.3             # app/build/fm1dj3000-1.3.fwsc
tests/run_tests.sh                   # the simulator, with test music made in code
python3 tests/check_package.py app/build/fm1dj3000-1.3.fwsc
```

`app/` is FM1-DJ3000. `app/fm1jam.c` is the shared beat, with no DJ code in it, for any firmware that wants to join the jam.
`base/` is a copy of fm1-base, with felucca-bsp in `base/bsp`. Changes to them: `patches/`, `base/tools/build.py`
(soft_double), `base/device/wifi.c` (hosting) and
`base/host/plat_host.c` (time in waits, simulator only).

## Licence and credits

MPL-2.0 ([LICENSE](LICENSE)). Copyright (C) 2026 Francisco Outón, and Element 83 for the changes in FM1-DJ3000.

- [fm1-base](https://github.com/charlesvestal/fm1-base) by Charles Vestal and
  [felucca-bsp](https://github.com/hugelton/felucca-bsp) by Leo Kuroshita (Hügelton Instruments), both MPL-2.0.
- [minimp3](https://github.com/lieff/minimp3) by lieff, CC0.
- WiFi uses the binary libraries of JieLi's AC79 SDK, which JieLi publishes under the Apache License 2.0. They are not in
  this repository; the build takes them from the SDK.
- Notices for everything inside the package: [THIRD-PARTY.txt](THIRD-PARTY.txt).

No samples or recordings are in the firmware or this repository. The music comes from your stick or computer.
