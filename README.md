# Bonsai Markov

<p align="center">
  <img src="docs/screens/tree.png" width="240" alt="A bonsai in a pot on a table; a walk lights one branch">
  <img src="docs/screens/pot.png" width="240" alt="The pot screen: stones, a torii gate, a pagoda and a bridge as a chord loop">
  <img src="docs/screens/frost.png" width="240" alt="The tree with frost on its foliage">
</p>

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

**Status:** it runs on the FM-1. The SMK-37 packages build and pass the package tests, but nobody has tried them on
a keyboard.

## Install it

Installing firmware is at your own risk, and it replaces what is on your FM-1. Get `bonsai-X.Y.fwsc` from the
[releases](https://github.com/zdcthomas/bonsai-markov-fm1/releases), or build it. Then, in a copy of this repo on Linux or macOS:

```sh
pip3 install mido python-rtmidi
python3 tools/fm1_install.py bonsai-X.Y.fwsc      # over USB; asks before it writes, then restarts into it
```

The release has one package for each device:

| Device | Package |
| --- | --- |
| FM-1 | `bonsai-X.Y.fwsc` |
| SMK-37 Pro | `bonsai-X.Y-smk37.fwsc` |
| SMK-37 Elite | `bonsai-X.Y-smk37-elite.fwsc` |
| MKE-P37 | `bonsai-X.Y-smk37-mke.fwsc` |

Keep the cable in until it says done. If an install is cut off, run the same command again: the FM-1 waits in its
update mode. If a firmware does not start, hold **OCT-** while you switch on for the USB rescue, and install again. To
go back to M-VAVE's own firmware, use the [FM-1 Firmware Hub](https://thefirmwarehub.com).

## The controls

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

## What is kept, and what it costs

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

## Build it

On Linux (x86-64) with Python 3, Pillow and curl; the host mode and the tests also need a C compiler (`cc`):

```sh
tools/ci_setup.sh                # JieLi's toolchain and three SDK files, pinned by SHA-256
./build.sh                       # -> build/bonsai.fwsc; fails on what would brick an FM-1
./build.sh --board smk37         # the SMK-37 Pro's; --model elite or --model mke for the other two
tests/run_host.sh                # the same firmware on your computer: a WAV and the screens as PNG
sh tests/run_tests.sh            # all host tests, after a build
```

CI does the same for every push. A tag `vX.Y`, with a `## X.Y` section in [CHANGELOG.md](CHANGELOG.md), publishes a
release with a build attestation.

## The code

What this fork adds to Dinghy:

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

## Credits and licence

GPL-3.0-only. Bonsai Markov is a fork of [Dinghy](https://github.com/zvenson/dinghy) by zvenson, and nearly everything under
the instrument is Dinghy's: the start-up, updates, USB rescue, MIDI, USB audio, storage and the host mode. Dinghy in
turn stands on [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita (Hügelton Instruments) and
[SLOOP](https://github.com/isod89/sloop-fm1) by isod89. Who made what, and the third-party parts:
[LICENSING.md](LICENSING.md). Dinghy's own README is in [docs/DINGHY.md](docs/DINGHY.md); its docs on
[the calls](docs/API.md) and [the chip's rules](docs/RULES.md) hold here too.

Not made or endorsed by M-VAVE or by the projects above.
