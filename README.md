# syntkiestra

A synth instrument with the vibe of an orchestra. You play chords; an arranger hands the notes to
seven sections seated on a stage (violins I and II, violas, celli, basses, woodwinds, brass), and
up to 48 individual players perform them, each with their own timing, tuning, vibrato, bow changes
and breathing. It isn't a sample library and doesn't try to sound like one: every player is a
synth voice, shaped by the habits of real players.

VST3 for Windows, made for Ableton Live 12. MPE ready (ROLI Seaboard BLOCK).

## Install

1. Open the **Actions** tab of this repository, pick the latest green **build** run and download the
   **syntkiestra-windows** artifact.
2. Unzip it and copy the `syntkiestra.vst3` folder to `C:\Program Files\Common Files\VST3\`.
3. In Ableton: **Options → Settings → Plug-Ins**, turn on **Use VST3 Plug-In System Folders**, then
   **Rescan**. syntkiestra appears under **Plug-Ins → kiwkiwers**.

`syntkiestra.exe` is a standalone version for playing without a DAW.

The interface uses Microsoft Edge WebView2, which is already part of Windows 10 and 11. If the
window stays blank, install the "Evergreen" WebView2 runtime from Microsoft.

## Playing with a Seaboard BLOCK (MPE)

1. In ROLI Dashboard (or ROLI Connect), keep the Seaboard in MPE mode with a pitch bend range of 48.
2. In Ableton, put syntkiestra on a MIDI track with the Seaboard as input.
3. Right-click the plugin's device title bar and choose **Enable MPE Mode**.
4. In syntkiestra, **Settings → MPE** is on **Auto**: it switches itself on as soon as notes arrive
   on separate channels. Glide range should match the Seaboard (±48).

What the five dimensions do:

| Seaboard | MPE message | syntkiestra |
|---|---|---|
| Strike | velocity | the start of each note (bite, accent, attack) |
| Press | pressure | dynamics of that note (or swell, or vibrato: Settings → Press) |
| Glide | pitch bend | bends that note only; held notes around it stay in tune |
| Slide | CC 74 | moves the bow from sul tasto to sul ponticello (or colour, or vibrato: Settings → Slide) |
| Lift | release velocity | a fast lift shortens the release |

Every MPE source can also be routed anywhere on the **mod** page.

## The pages

- **arrange**: who plays which note. Mode, style, voicing, doubling, legato (poly legato glides each
  player to the nearest new note), glide, lift for the melody.
- **gesture**: how a chord enters: bloom from the basses up, cascade down, ripple across the stage,
  shimmer, swell. Spread, tempo sync, pedal point, 4–3 suspensions, humanise.
- **life**: breath, drift, vibrato and its delay, staggered bow changes, just-intonation tuning that
  settles as chords are held, weight.
- **tone**: colour, body resonance, air, bite, detune, octave.
- **technique**: per section. Strings: normale, flautando, col legno, tremolo, harmonics, pizzicato,
  bow position (sul tasto ↔ sul ponticello), con sordino. Woodwinds: flutter tongue, breathy, growl,
  key clicks, embouchure. Brass: flutter tongue, growl, fall, cuivré, and straight, cup and harmon
  mutes. Rate sets tremolo, flutter and growl speed.
- **shape**: attack, swell and its time, release, dynamic range, velocity.
- **hall**: studio, hall or cathedral; decay, pre-delay, distance, width, bleed, mix.
- **mix**: section levels, mute and solo.
- **mod**: three LFOs, two envelopes, a random source and a 16-step sequencer, each running per
  player (spread lets the orchestra move like a crowd instead of in lockstep). Up to 16 routes, from
  any modulator or MIDI/MPE source to any continuous control. Right-click any control → Modulate.

Macros: **size** (soloists to full tutti; winds and brass join as it grows), **dynamics** (follows the
mod wheel by default), **motion**, **space**.

Drag sections on the stage to reseat them; drag **you** to move where you listen from.
Right-click any control for MIDI learn, typing a value, copy and paste. Presets, A/B, undo and
redo, random (right-click a page name to lock it) are in the header. Everything in the interface is
explained in the line at the bottom as you hover it.

## How it sounds the way it does

- **Players** are additive: a harmonic series computed with the Chebyshev recurrence
  `sin(kθ) = 2cos θ · sin((k−1)θ) − sin((k−2)θ)` from one quadrature oscillator, four players at a
  time in SIMD, plus shaped bow and breath noise (deterministic + stochastic modelling, after Serra
  and Smith). Amplitudes are interpolated per sample; partials fade out before Nyquist, so nothing
  aliases.
- **Techniques** reshape that series the way the physical gesture does: bow position moves a
  low-pass (tasto) or a high boost with a bow-point comb (pont); the sordino lowers and damps the
  bridge resonances; tremolo, flutter and growl modulate each player at its own speed.
- **Bodies** are banks of resonant filters per section (violin, viola, cello, bass, wind and brass
  formants). Brass gets an anti-aliased saturator for cuivré and loud playing.
- **The room**: direct sound and early reflections come from an image-source model of a shoebox
  room, computed for each section's seat and heard through an ORTF microphone pair. Moving a section
  crossfades to the new reflections. The tail is **CloudSeedCore** (Ghost Note Audio), run in fixed
  64-sample blocks; its latency is taken off the pre-delay.
- **Tuning**: held chords drift towards just intonation relative to the bass, as real players adjust.
- A no-lookahead safety limiter keeps playing immediate (no added latency).

## Building from source

Requirements: Windows, Visual Studio 2022 or later with C++, CMake 3.22+, NuGet.

```
nuget install Microsoft.Web.WebView2 -Version 1.0.3485.44 -OutputDirectory %TEMP%\nuget
cmake -S . -B build -A x64 -DJUCE_WEBVIEW2_PACKAGE_LOCATION=%TEMP%\nuget
cmake --build build --config Release --target syntkiestra_VST3
```

JUCE 8.0.18 is downloaded automatically (or pass `-DSYNTKIESTRA_JUCE_DIR=path\to\JUCE`). The engine
has no JUCE dependency; `syntkiestra_render` renders test phrases to WAV files headlessly.

The interface is a single web page, `ui/index.html`. Opened in a browser it runs as a preview with
simulated players, without sound.

## Third-party code

- [JUCE](https://juce.com) 8: used under the JUCE 8 licence (free Starter tier for personal use) or
  AGPLv3.
- [CloudSeedCore](https://github.com/GhostNoteAudio/CloudSeedCore): MIT. Patches for real-time
  safety are listed in `third_party/CloudSeedCore/PATCHES.md`.
- VST3 SDK (through JUCE): MIT.
- Hanken Grotesk typeface: SIL Open Font License 1.1 (`third_party/fonts`).
