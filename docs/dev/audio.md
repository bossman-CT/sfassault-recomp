# Audio quality

What the port does to the game's sound between the voices and the speakers, what this game
asks of the DSP, and how the changes for issue #47 were measured. Names, numbers and
descriptions only: no game code, no disassembly, no audio. Captures stay outside the repo.
Issue #172 added the loudness measurements, the compressor and the sound groups (below).

## What the game asks for

The game's sound library (Namco's NU Sound, on the April 2004 SDK's AX) sets every voice to
**linear** sample-rate conversion. With `GCN_AXSTATS` the fork now counts, every 2 s, the
voice-milliseconds per conversion and the voice-frames with the per-voice low-pass filter on.
Over the whole `fortuna` route:

| Conversion | Voice-milliseconds |
| --- | --- |
| Polyphase, 8 / 12 / 16 kHz tables | 0 / 0 / 0 |
| Linear | 4,609,374 |
| None | 0 |
| Low-pass filter on | 0 voice-frames (its four PB words stay zero) |

Pitch ratios run from 0.5 (a 16 kHz sound played at 32 kHz) to about 1.38. So the console
itself interpolates this game's voices linearly. The fork's polyphase filter and low-pass
filter are right for games that use them, but they change nothing here: the 32 kHz mix
(`GCN_AIDWAV`) of the old build and the new one is byte-identical over 13 minutes of the route.

## Where the port was worse than the console: 32 to 48 kHz

The console's DAC takes the 32 kHz mix directly. The port has to bring it to the device's
48 kHz, and did that by linear interpolation, which the console never does. That step was
the clarity problem the port added. It is now a 64-tap windowed sinc (`gcn-recomp`
`runtime/audio.cpp`, `runtime/sinc.h`), on by default with no option.
`GCN_AUDIO_RESAMPLE=linear` brings back the old step, for comparing by ear.

Test tones through the two steps, at -6 dBFS (dB re the input; spur is the strongest other
component, dBc):

| Tone | Linear: level | Linear: spur (below 16 kHz) | Sinc: level | Sinc: spur |
| --- | --- | --- | --- | --- |
| 1 kHz | -0.02 | -60 (-60) | 0.00 | -97 |
| 4 kHz | -0.40 | -35 (-37) | 0.00 | -97 |
| 10 kHz | -2.57 | -16 (-22) | 0.00 | -97 |
| 12 kHz | -3.77 | -12 (-20) | 0.00 | -103 |
| 14 kHz | -5.25 | -7 (-18) | -0.01 | -97 |
| 15 kHz | -6.10 | -5 (-16) | -3.56 | -94 |

The linear step's worst spurs are images at 32 kHz minus the tone (20-22 kHz), and it also
folds aliases into the audible band (a 10 kHz tone gets one at 6 kHz). On the game's own
title-screen music (`title-short`, 35 s, captured at the device with `GCN_WAV`, against the
32 kHz mix it was made from):

| Band | Linear vs the 32 kHz mix | Sinc vs the 32 kHz mix |
| --- | --- | --- |
| 6-8 kHz | -1.5 dB | 0.0 dB |
| 8-10 kHz | -2.3 dB | 0.0 dB |
| 10-12 kHz | -3.5 dB | 0.0 dB |
| 12-13 kHz | -4.7 dB | -0.1 dB |
| 13-14 kHz | -5.6 dB | 0.0 dB |
| 14-15 kHz | -6.5 dB | -0.7 dB |
| 16-24 kHz (nothing real) | 9-14 dB of image energy | 25-30 dB less |

## Audio > Quality > Enhanced

Because the console interpolates every voice linearly, the console's own sound has the same
weaknesses at the voice stage: a 16 kHz sound played at 32 kHz keeps images of itself above
8 kHz only a few dB down, and pitched-up sounds alias. Enhanced (off by default) resamples
the voices with a 32-tap windowed sinc instead, for what the speakers play only. The game
never sees it: its aux buses (which drive the talking portraits' mouths, see
[lip-sync.md](lip-sync.md)) and the mix in guest memory stay the console's, and the AI DMA
plays the enhanced copy in their place. Replays and netplay are unaffected by the setting.

Over the whole `fortuna` route (the 32 kHz mix as played, `GCN_AIDWAV`), Enhanced against
Console:

| Band | Enhanced vs Console |
| --- | --- |
| below 2 kHz | 0.0 dB |
| 2-4 kHz | +0.5 dB |
| 4-6 kHz | +1.8 dB |
| 6-8 kHz | +2.2 dB |
| 8-10 kHz | -2.1 dB |
| 10-12 kHz | -1.7 dB |
| 12-14 kHz | -1.1 to -1.8 dB |
| 14-16 kHz | -3.6 to -5.4 dB |

Many of the game's sounds are recorded at 16 kHz and played at about 32. Below 8 kHz,
Enhanced keeps the top of what they hold, which linear interpolation dulls. Above 8 kHz,
where such a sound holds nothing, it removes most of the images linear interpolation leaves
there. Some of the 14-16 kHz drop is real content of full-rate sounds above the sinc's
cutoff (0.9 of Nyquist). The most changed stretches are the mission briefing (about 1:00
into the route, 10-16 kHz down 4.5 dB) and the radio chatter in the space battle (about
3:40, down 5 dB).

The setting is safe for replays and netplay because nothing the guest can read changes:
`tools\regress.ps1 -Set audio.quality=enhanced` reports the same frames as Console, and
`GCN_STATE_HASH` gives the same digest of RAM and ARAM at every frame checked (see the
pull request for the run).

Cost, on this PC: the output step takes 82 ms of CPU per minute of audio (0.14% of a core),
and Enhanced 31 ms per minute per voice it resamples.

## Loudness (issue #172)

Players said that the start of the game is very loud. These measurements use the 32 kHz mix
as the DMA plays it (`GCN_AIDWAV`), over the `fortuna` route (boot, title, briefing, mission
1), and the levels script in the hand-over notes. LUFS is the BS.1770 integrated loudness;
"short-term max" is the loudest 3 s.

### The compressor that the port did not apply

The game turns on the AX library's compressor (`AXSetCompressor`). The library then sends
AX command 0x12 in every frame, with a threshold of 32768, a release of 10 frames and the
library's gain table. On the console, a frame whose main mix goes over full scale is faded
down to -4.1 dB and then faded back up over 10 frames. The fork's AX HLE skipped the
command, so the port played those stretches up to 4 dB louder than the console, and
clipped them. Over `fortuna` the compressor acts on 27,106 frames (135 s of 850 s), most
of them in the briefing and in the mission.

The fork now applies it, with the table from guest memory, as the console's ucode and
Dolphin's AX HLE do. This changes Original toward the console. Over the first 850 s of
`fortuna`:

| | Before | After |
| --- | --- | --- |
| Clipped samples (at full scale) | 817,249 | 70,150 |
| Integrated loudness | -8.5 LUFS | -10.5 LUFS |
| Short-term max | -2.9 LUFS | -5.7 LUFS |
| True peak (4x oversampled) | +0.73 dBTP | +0.43 dBTP |
| 4x-oversampled samples over full scale | 1,502,525 | 119,847 |

By part of the route (route time; the route skips the opening movie with Start at about
17 s). Each cell is integrated loudness, short-term max and clipped samples:

| Part | Before | After |
| --- | --- | --- |
| Boot, logos, start of the movie (0-17 s) | -11.3 LUFS, -12.2, 86 | the same |
| Title and menus (17-105 s) | -10.9 LUFS, -7.2, 3,186 | -11.6 LUFS, -9.0, 35 |
| Briefing (105-190 s) | -5.6 LUFS, -2.9, 265,126 | -8.3 LUFS, -5.8, 28,604 |
| Start of mission 1 (190-330 s) | -6.8 LUFS, -2.9, 260,841 | -9.0 LUFS, -5.7, 25,179 |

Up to the compressor's first action (37.12 s into the route) the new build's mix is byte
for byte the old one's.

The clipping that is left is the console's too: the compressor needs one frame to react,
and a mix more than 4.1 dB over full scale still clips after it.

### The loud start is the game's own mix

With no buttons pressed, the game plays its opening movie after the logos. Its sound is a
44.1 kHz PCM16 stream mixed at full scale: about -10.4 dB RMS, with peaks at 0 dBFS, while
the title music is at about -15 to -17 dB RMS. Dolphin (HLE, Null video, no audio output,
its own audio dump) plays the same movie at the same level: over the 38 s of the movie the
two correlate at 0.989, and their RMS is the same to 0.01 dB in every 5 s window. So that
loud start is the game's own mix, not a port fault. Dolphin was compared only over the
boot and the movie, because it cannot replay the port's routes.

The 32-to-48 kHz step after the mix can add a small inter-sample overshoot (the true peak
above) and clamp it. This is less than 0.5 dB, at the places that clip anyway.

### Voices

- Speech is 4-bit DSP ADPCM at 16 kHz (pitch ratio 0.5 at the mixer's 32 kHz), so it holds
  nothing above 8 kHz. This is how it is stored on the disc. Enhanced (above) gives the best
  that the port can do with it.
- Each line is mixed twice. It goes to the main mix and to the AuxA bus, whose level moves
  the portraits' mouths ([lip-sync.md](lip-sync.md)). The game's AuxA callback leaves the
  bus unchanged, so the AX mixes the same speech back in 10 ms later: the speech's
  autocorrelation has a peak of 0.43 at 10.0 ms, a copy at about -4 dB. That is a comb
  filter, heard as a hollow, "compressed" voice. The delay comes from the guest's own aux
  buffers, so the console very likely does the same; this was not compared on hardware or
  in Dolphin. An option to take the copy out is left to #47.

## Sound groups: Music, Effects and Voices (issue #172)

Audio > Volume has Music, Effects and Voices sliders under Master volume. The fork scales
each group in what the device plays only (see `gcn-recomp` `docs/diagnostics.md`, "Sound
groups"); `src/sound_groups.cpp` says which voice is in which group. A census of every sound
over `fortuna` (`GCN_AXVOICES`) shows that the sound library marks the kinds itself:

| Group | Voices | How they are told apart |
| --- | --- | --- |
| Voices | 62 lines over the route, 16 kHz ADPCM, played one after another | the only voices with AuxA bits in their mixer control |
| Music | the `/bgm` streams, two looping voices per track (one left, one right); the movies' 44.1 kHz PCM16 stream | looping, hard left or hard right, no aux sends |
| Effects | everything else, about 2,600 sounds | both sides, most with an AuxB send (the reverb) |

What each aux bus adds back into the main mix follows the groups that send to it: AuxA
carries only speech, AuxB only effects. Checks over `fortuna`:

- At 100% each, the mix is byte for byte the mix without the groups: nothing of them runs.
  `tools\regress.ps1` reports the routes the same.
- With one group at 0%, what it takes away, as RMS over each part (dBFS):

  | Part | Whole mix | Music 0% takes | Effects 0% takes | Voices 0% takes |
  | --- | --- | --- | --- | --- |
  | Boot and movie (0-17 s) | -20.6 | -20.6 (all of it) | nothing | nothing |
  | Title and menus (17-105 s) | -15.4 | -18.8 | -28.9 | -18.4 |
  | Briefing (105-190 s) | -10.1 | -18.4 | -11.7 | -18.1 |
  | Start of mission 1 (190-330 s) | -10.4 | -13.9 | -13.9 | -20.5 |

- The three parts taken away add up to the whole mix: what is left is at -62 dBFS RMS
  where the mix does not clip (rounding), and at -46 dBFS over the whole route (the
  console's clipping, which is not linear). So every sound is in exactly one group.

## Even out loudness (issue #172)

Audio > Volume > Even out loudness, off by default, is a slow compressor (threshold -24 dBFS,
3:1, 20 ms down and 500 ms up, then +4 dB) and a limiter at -1 dBFS, after the whole mix and
before Master volume. It adds no delay. Measured at the device, in real time, over the first
330 s of `fortuna`:

| Part | Off: LUFS, loudest 3 s, peak | On: LUFS, loudest 3 s, peak |
| --- | --- | --- |
| Boot and movie (0-17 s) | -11.3, -12.2, 0.0 dBFS | -16.5, -17.5, -1.0 dBFS |
| Title and menus (17-105 s) | -11.6, -9.0, 0.0 dBFS | -16.5, -14.6, -2.2 dBFS |
| Briefing (105-190 s) | -8.3, -5.8, 0.0 dBFS | -15.1, -14.1, -1.9 dBFS |
| Start of mission 1 (190-330 s) | -9.0, -5.7, 0.0 dBFS | -15.6, -14.3, -4.0 dBFS |
| Clipped samples (330 s) | 53,904 | 0 |

The parts are 3.3 LU apart without it and 1.4 LU apart with it. It plays about 6 dB
quieter overall: turn Master volume or the system's volume up to match.

## Listening test

Use headphones if you can: the differences are in the top octaves. Run from the project
folder with a build of this branch.

1. **The output step (always on now).** Start the game and let it sit on the title screen
   music for 20 seconds. Then quit and start it again with the old step:

   ```powershell
   $env:GCN_AUDIO_RESAMPLE = 'linear'; .\build\sfassault.exe
   ```

   (Clear it afterwards with `Remove-Item Env:GCN_AUDIO_RESAMPLE`.) The old step should
   sound duller, with less air on the hi-hats and the top of the strings (3-6 dB less
   above 10 kHz), and with a faint gritty haze on bright sounds. The new one is closer to
   what a console's DAC plays.

2. **Enhanced (optional, off by default).** Replay the `fortuna` route at normal speed:

   ```powershell
   .\build\sfassault.exe --replay=saves\routes\fortuna
   ```

   Listen to the mission briefing at about 1:00 (Falco and Fox talking over the
   briefing screen) and the space battle at about 2:00 to 3:40 (Peppy and an ape soldier on
   the radio, lasers, explosions). Then run it again with
   `--set=audio.quality=enhanced` added, or switch Audio > Quality in the menu (F1) and
   listen again. Enhanced should give the voices cleaner "s" and "t" sounds without a fizzy
   edge, and slightly fuller lasers and explosions in the 4-8 kHz range. Console is how the
   game sounds on a GameCube.
