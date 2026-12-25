# Bonsai Markov

**A generative-music instrument for the M-VAVE FM-1: a bonsai that is a Markov chain of notes.**

You water the tree with phrases, and each phrase grows or thickens the branches along its path. A key walks the tree
from the trunk, picks a branch at every fork by how often you taught it, and plays what it finds, transposed to that
key. Days pass: the tree dreams new branches while it has water and forgets its least-used ones when it is dry. The
weather changes how the walks choose and how fast they play. The tree, its pot and your settings are kept in flash.

The first time it is switched on there is a tree already: a young bonsai grown from 6 to 12 made-up phrases, so the
keys play at once. Every FM-1 grows another one (the seed is the noise of its ADC and its timer at that power-on),
and it is saved at once: it is your tree from then on, to water, trim and let dream.

Under the walks the weather plays a backdrop from the chord loop in the tree's pot: a pad, drums, rain, wind or
thunder. The screen is the room the tree stands in: the window shows the time of day and the weather. The tree is
drawn as a bonsai: a trunk that sways and tapers, with bark and roots in the moss; branches left and right of it, as
thick as they are used; a pad of foliage where phrases end, bigger the more of them (a dream's is blossom, frost
whitens them, thirst yellows them). The last walk is a thread of light along its branches, and while it plays its
pads are lit; the ring marks the selected branch.

This is a fork of [Dinghy](https://github.com/zvenson/dinghy) (zvenson), the base firmware for building your own on:
everything below the line is Dinghy's own README and still holds for this fork (the build, the host mode, the
tests, updates, the USB rescue with **OCT-** held at power-on, MIDI, USB audio). What the fork adds:

```
firmware/src/bonsai.c, .h     <- the model: the tree, the walks, days, the pot's chord loop, saving. No hardware in it
firmware/src/bonsai_snd.h     <- the sound, all of it in the audio interrupt: FM walks, pad, drums, textures
firmware/src/bonsai_draw.h    <- the screen as one picture in RAM; only the rectangle that changed is sent
firmware/src/bonsai_scene.h   <- the tree (its layout as a bonsai, wood, foliage), the pot screen, GLOBAL, the two text lines
firmware/src/bonsai_room.h    <- the room, the window's sky and weather, the watering can
firmware/src/dinghy.c         <- the panel, and what holds it together, on Dinghy's platform
tests/bonsai_test.c           <- the model's tests; tests/scripts/bonsai*.txt run the instrument on the host
                                 (bonsai_look.txt: the tree at every size, from the starter to a full pot to a seedling)
```

### The controls

| | The tree | The pot (GLO) | The can (REC) |
| --- | --- | --- | --- |
| Keys | a walk from that root | the stone's degree (on +: add a stone) | a note into the can |
| KNOB 1 | select a branch | select a stone or the + place | |
| KNOB 2 | the weather | the object = the degree (on +: add) | |
| KNOB 3 | backdrop: off, pad, beat, pad + beat | the material = the chord's colour | |
| KNOB 4 | backdrop level 0..10 | the length: 1, 2 or 4 bars | |
| PRESETS | the MIDI channel | a soil: a loop to start from | |
| EDIT | twice: trim the branch | twice: remove the stone | take the last note out |
| REC | pick up the can | | pour it on the tree |
| SEQ | a day: dream or dry | a day | |
| SCL | one note or two per branch | | |
| GLO | tap: the pot | tap: the tree | |
| HOME | cancel | back to the tree | put the can down |

Everywhere: **PLAY** starts and stops the backdrop (a day passes every 16 bars while it plays), **OCT- / OCT+** the
walks' octave, **MASTER** the volume. **GLO held for 0.6 s** opens the GLOBAL page (Dinghy's, moved there because a
tap on GLO is the pot): KNOB 1 picks a row, KNOB 2 changes it: MIDI channel, sync, click, dreams on / off, dreams
sprout by count / evenly, grafts on / off, VIBE LINK; HOME or GLO goes back. The tempo is the weather's (or a MIDI
master's: the backdrop follows a MIDI clock), so Dinghy's tempo and tap tempo are gone.

### What is kept, and what it costs

The tree (its branches with their counts and dreams, the order of the forks), the water, the day, the weather, one
or two notes a branch, the octave, the root, the three switches and the pot's loop are saved 3 s after the last
change, when nothing sounds and the transport is stopped (an erase stalls the sound): never while the backdrop plays,
so stop it before switching off. Saves alternate between two blobs with a running number; a save that is cut off by
the power leaves the one before it readable. The record carries a version; a missing, damaged or newer record starts
a new starter tree (the first power-on's: `bonsai_grow_starter` in bonsai.c, at most 40 of the 96 branches, saved
before anything else happens). There is no reset to a seedling: trim the trunk's branches to get one.

Measured in fm1-emu with `FM1_STRICT=1` (`perf[]` in dinghy.c, read from a RAM dump): the audio interrupt takes at
most 0.81 ms of its 5.8 ms in the worst case (storm, pad + beat, a walk on four voices); a full screen is 84 ms over
SPI with the starter tree and 98 ms with a full pot (96 branches), the window's glass alone 11 ms (sent 4 to 10
times a second, by the weather; only what of the tree reaches into it is drawn again), a marker or a ring a few ms. Drawing is the main
loop's: the audio interrupt goes over it, and no audio half was late in a 20 s run of walks on a full tree.

| | |
| --- | --- |
| **Its own identity** | Package `build/bonsai.fwsc`, identity `FM-1_96N` (a dev build is `FM-1_960`; SMK-37: `SMK-37 Pro_96N`), the name BONSAI on the rescue, crash and update screens. Installers and the Firmware Hub treat it as an FM-1 firmware of the Felucca family, like Dinghy. |
| **Its own data** | Store magic `BNSI`, backup tag `BM`, SMK-37 owner tag `BONSAI`: it never reads Dinghy's or another fork's saves as its own, and they never read its. |

Dinghy's credits and licence apply unchanged: GPL-3.0-only, on [Felucca](https://github.com/hugelton/Felucca) by Leo
Kuroshita (Hügelton Instruments) and [SLOOP](https://github.com/isod89/sloop-fm1) (isod89); see
[LICENSING.md](LICENSING.md). Dinghy's logo marks Dinghy itself and is not used for this fork.

---

# Dinghy

**The smallest firmware for the M-VAVE FM-1 to build your own on.**

Dinghy plays a sine wave on the keys, and that is all it does. Under it is everything an FM-1 firmware needs
before it can be any fun: the update path, the USB rescue, MIDI over USB and the TRS jack, USB audio, the keys, knobs
and LEDs, the screen, flash storage, and the same again for the M-Vave SMK-37. Around it are the basics a player
expects of any instrument, as OberVave has them: MIDI clock sync locked to the master, the MIDI channel, pitch bend,
sustain, volume, a tempo and transport of its own, FM-1 Mirror, a backup to a file, VIBE LINK. It all works, so you
start with the part you actually want to write.

```
firmware/src/dinghy.c     <- your firmware: ~450 lines, a 4-voice sine and a GLOBAL page. Start here.
firmware/src/platform.c   <- the plumbing (boot, USB, MIDI, updates, audio ISR, storage). Done; read it, don't fight it.
firmware/src/kit_*.h      <- the basics from OberVave: clock sync, MIDI controllers, mirror, backup, VIBE LINK. Take them.
firmware/src/store.h      <- where your data lives in flash, per board
firmware/src/*.c, hal/    <- Felucca's platform, as SLOOP / sloopDX / OberVave carry it; the SMK-37 layer
```

Dinghy is based on [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita (Hügelton Instruments), with its
platform as [SLOOP](https://github.com/isod89/sloop-fm1) (isod89) carries it: it keeps that platform and throws away the
rest. The smallest boat of the family, after the felucca and the sloop.

<p align="center"><img src="docs/screen.png" width="240" alt="Dinghy's screen: the name, the note played, a keyboard with the keys that sound"></p>

> **0.6.1:** the newer FM-1s' screen (the FM-1/M-VAVE logo under it) – washed out, no reds or blank until now: the panel gets M-VAVE's own register values in M-VAVE's order (`firmware/src/lcd.c`, after Jake Handy's h1). **For every FM-1 firmware:** [docs/NEWER-FM1-SCREEN.md](docs/NEWER-FM1-SCREEN.md).
>
> **Status: 0.6.** 0.6 brings OberVave's basics over as the kit (`firmware/src/kit_*.h`): the MIDI clock taken where it
> arrives and locked to the master (OberVave 3.5.4's PI loop; 5 minutes, no drift, `tests/clock_sync_test.py`), SYNC
> AUTO / INTERNAL, our own tempo with PLAY and tap tempo, pitch bend, the mod wheel, sustain, CC 7, all notes off,
> program change, FM-1 Mirror, the backup over SysEx, VIBE LINK; the GLOBAL page in `dinghy.c` uses them all. That code
> runs on the device in OberVave; Dinghy 0.6 is tested on the host (all of `tests/run_tests.sh`) and built for all
> boards so far. See [CHANGELOG.md](CHANGELOG.md).
> 0.5 runs on newer FM-1s too: their flash chip, the UC25HQ80 (0xB36014), beside the Puya (0x856014);
> before, a firmware built on Dinghy saved to RAM only on them. Dinghy's platform runs on the FM-1 in VIBE FM Link
> (zvenson/vibe-link), tested there on 7.11.2026. 0.3 was tested on the FM-1: the install, MIDI in (pitch exact, 4 voices), USB audio at
> 44.1 / 48 kHz, the keys, the screen, the octave kept in flash, and back to another firmware through the hub.
> 0.4 brings OberVave's platform over: the TRS MIDI IN, the clock, blobs and slots, the loader's screen, the SMK-37.
> That code runs on the device in OberVave (FM-1 and SMK-37); Dinghy 0.4 itself is tested on the host only so far.

## What you get

| | |
| --- | --- |
| **Updates that always work** | `tools/fm1_install.py`, the web installers and the [FM-1 Firmware Hub](https://thefirmwarehub.com) reach your firmware over USB, so you (and your users) can always install the next build, or go back to the official firmware. |
| **USB rescue** | Hold **OCT-** while switching on: no sound, only the updater. If your firmware crashes twice at boot, the FM-1 goes there by itself. |
| **MIDI** | USB in and out (class compliant) and the FM-1's TRS MIDI IN, in one queue: `midi_get()` says where a message came from, `midi_send()`. Clock, start, stop and continue reach your app where they arrive (`MIDI_RT_HOOK`). |
| **MIDI clock sync** | `kit_clock.h`: a tick 24 times a quarter in the audio ISR, to the frame; our own tempo (PLAY, tap tempo) or a master's, locked to its beat (SYNC AUTO / INTERNAL). |
| **MIDI basics** | `kit_midi.h`: the channel (OMNI or 1..16, in and out), pitch bend slewed, mod wheel, sustain pedal, volume (CC 7), all notes off, program change, the other CCs handed to you. |
| **FM-1 Mirror** | `kit_mirror.h`: your screen, live and big on a computer in Patrick F. Kellogg's [FM-1 Mirror](https://github.com/pfkellogg/fm1-mirror). |
| **Backup** | `kit_backup.h`: settings, blobs and slots to a file on the computer and back, over SysEx (OberVave's protocol). |
| **VIBE LINK** | `kit_link.h`: the FM-1 as a controller for the VIBE FM, beside your sound or instead of it. |
| **USB audio** | The FM-1 shows up as a 16-bit stereo audio input (44.1 or 48 kHz): record it into any DAW or phone. Nothing to do. |
| **Panel** | 27 keys, 14 buttons, 7 encoders, the MASTER knob, the LEDs, by name (`BTN_PLAY`, `ENC_KNOB1`, ...). |
| **Screen** | 240 x 240, text in two sizes, rectangles, lines, pixels. |
| **Storage** | `settings_*` (4 KB), 8 blobs of 4 KB (`blob_*`), 8 slots of 16 KB (`slot_*`), each with a CRC, in places no other part of the flash is in reach of. |
| **Never waits for the screen** | `LCD_IDLE`: your app reads MIDI and the keys while the screen's DMA runs, so a chord never stumbles over a redraw. |
| **The SMK-37 too** | `./build.sh --board smk37` (Pro, Elite, MKE-P37): the same app on M-Vave's 37-key keyboard, with velocity, outer keys, 16 coloured pads, faders and wheels. [docs/SMK37.md](docs/SMK37.md) |
| **An update screen** | The update loader draws your name in your colour, a progress bar and what to do, also after an install was cut off (FM-1). |
| **A crash screen** | A fault shows where it happened (the PC), then the FM-1 restarts. |
| **Host mode** | The same `dinghy.c` on your computer: the screen as an image, the sound as a WAV, scripted keys, knobs, MIDI (USB and TRS, a clock), SMK-37 pads and wheels. No FM-1 needed to try an idea. |
| **Tests and CI** | `tests/run_tests.sh`: the host app, the flash maps, the update path, the loader, the installer. A tag `vX.Y` on GitHub builds, tests and releases the packages with a build attestation. |
| **Checks** | The build fails on what bricks or breaks an FM-1 firmware: a 64-bit division, a call into the chip ROM, too much RAM, a register touched outside `hal/`. |

## Build your own

From nothing to your own firmware on the FM-1, step by step. Each step works before you go to the next.

### 1. Copy it

On GitHub: **Use this template** (top right on this page) or fork it, then clone your copy. Rename nothing yet:
first make sure the unchanged Dinghy builds on your machine.

### 2. Set up once

You need Linux on x86-64 (or macOS / Windows with Docker or WSL), Python 3 with Pillow, the JieLi toolchain
and three files of the JieLi AC79 SDK:

```sh
pip3 install Pillow mido python-rtmidi
tools/get_toolchain.sh                      # JieLi's clang for the chip, to ~/.jieli/toolchain
git clone --depth 1 --branch AC79NN_SDK_V1.2.1_2023-12-13 \
    https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git ~/fw-AC79_AIoT_SDK
```

On macOS the build runs the toolchain in a `linux/amd64` Docker container by itself (have Docker running).
`JIELI_TOOLCHAIN` and `AC79_SDK` point elsewhere if your copies live somewhere else.

### 3. Hear it without an FM-1

```sh
tests/run_host.sh                           # -> build/host/dinghy.wav and screen PNGs
```

Host mode runs the same `dinghy.c` on your computer: the sound as a WAV, the screen as images. Most ideas can be
tried here first, in seconds.

### 4. Your first change

Open [firmware/src/dinghy.c](firmware/src/dinghy.c) (~200 lines). The sound is `app_audio()`: it gets an empty
buffer of stereo frames and adds to it. Make the sine a square:

```c
s = ((int32_t)ph < 0 ? 8000 : -8000) * amp >> 15;     /* instead of s = (sine(ph) * amp) >> 15; */
```

Run `tests/run_host.sh` again and listen to `build/host/dinghy.wav`. The screen is drawn in `app_main()`, the keys
are read there too: change the text, add a knob ([docs/API.md](docs/API.md) has every call).

### 5. Onto the FM-1

```sh
./build.sh                                       # -> build/bonsai.fwsc (fails on what would brick the FM-1)
python3 tools/fm1_install.py build/bonsai.fwsc   # over USB; asks before it writes, restarts into your build
python3 tools/fm1_install.py --info              # what runs on the connected FM-1
```

That is the whole loop: change, hear it on the host, build, install. Back to another firmware, or to the official
one, with the [FM-1 Firmware Hub](https://thefirmwarehub.com) in Chrome or Edge: Dinghy (and every copy of it)
answers the hub's updater like every firmware there. Installing firmware is at your own risk.

### 6. When it goes wrong

- **It crashes:** the screen shows where (the PC), then the FM-1 restarts. Twice at boot and it goes to the
  USB rescue by itself.
- **It won't start at all:** hold **OCT-** while switching on: the USB rescue, no sound, only the updater. Install
  a working build (or another firmware from the hub) from there.
- **The build refuses:** it checks for a 64-bit division, a call into the chip ROM, too much RAM, a register touched
  outside `hal/`. [docs/RULES.md](docs/RULES.md) says why each one matters; read it before your first crash.

### 7. Make it yours, release it, get into the hub

Your name and logo, your own package identity (so the FM-1 and the installers tell your firmware from Dinghy),
a GitHub release with the `.fwsc`, and how to get listed next to the others in the
[FM-1 Firmware Hub](https://thefirmwarehub.com): **[docs/MAKE-IT-YOURS.md](docs/MAKE-IT-YOURS.md)**.

## Where to go next

- **[docs/API.md](docs/API.md)**: everything `platform.c` gives you, with the panel's ids, the screen calls, the
  audio contract, MIDI, storage, the flash map, timing, the SMK-37.
- **[docs/SMK37.md](docs/SMK37.md)**: building and installing for the M-Vave SMK-37.
- **[docs/MAKE-IT-YOURS.md](docs/MAKE-IT-YOURS.md)**: turn Dinghy into your firmware: the name, the package
  identity, releases, getting into the FM-1 Firmware Hub.
- **[docs/RULES.md](docs/RULES.md)**: the chip's rules (no FPU, no libgcc, the audio ISR's budget) and what the build
  checks for you. Read it before your first crash, not after.

## License

GPL-3.0-only, as Felucca and SLOOP: you may change and share it, and whoever gets your firmware gets its source.
Details, credits and third-party parts in [LICENSING.md](LICENSING.md).

The platform is Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments, with SLOOP's changes (isod89);
the SMK-37 layer by M. Geisler (genkigenki); the loader's screen after Skiff (illuminus5). Dinghy (the app, the host
mode, the docs) by zvenson.
