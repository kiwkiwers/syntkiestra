# syntkiestra

A synth instrument with the vibe of an orchestra. You play chords; an arranger hands the notes to
nine sections seated on a stage (violins I and II, violas, celli, basses, woodwinds, horns,
trumpets, and trombones with tuba), a soloist can step out in front, and up to 56 individual players perform them, each with their own timing, tuning, vibrato, bow changes
and breathing. It isn't a sample library and doesn't try to sound like one: every player is a
synth voice, shaped by the habits of real players.

VST3 for Windows, made for Ableton Live 12. MPE ready (ROLI Seaboard BLOCK).

## Install

1. Download the latest release:
   **[syntkiestra-windows.zip](https://github.com/kiwkiwers/syntkiestra/releases/latest/download/syntkiestra-windows.zip)**.
   This link always points at the newest version that passed every test. Older versions are on the
   [releases page](https://github.com/kiwkiwers/syntkiestra/releases).
2. Unzip it and copy the `syntkiestra.vst3` folder to `C:\Program Files\Common Files\VST3\`.
3. In Ableton: **Options → Settings → Plug-Ins**, turn on **Use VST3 Plug-In System Folders**, then
   **Rescan**. syntkiestra appears under **Plug-Ins → kiwkiwers**.

`syntkiestra.exe` is a standalone version for playing without a DAW.

To update, close Ableton, replace the `syntkiestra.vst3` folder and open Ableton again. Projects
saved with an older version load with the new controls at their defaults. `CHANGELOG.md` lists
what changed.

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
| Strike | velocity | the start of each note (bite, accent, attack; hard strikes are sforzati, see *start and end*) |
| Press | pressure | dynamics of that note (or swell, or vibrato: Settings → Press) |
| Glide | pitch bend | bends that note only; held notes around it stay in tune |
| Slide | CC 74 | moves the bow from sul tasto to sul ponticello (or colour, vibrato, or blends into each section's technique: Settings → Slide). With a choir on stage it opens and closes the vowel of that note, from oo through ah to ee |
| Lift | release velocity | a fast lift shortens the release |

Every finger can also move any other control: drag strike, press, slide, glide, lift, moved, lean or shake from the modulators onto it.

## Keyswitches

Nine keys starting at **C-1** (MIDI note 12; C0 in standard naming) set the technique of every
section at once:

| Key (Ableton) | Strings | Woodwinds | Brass |
|---|---|---|---|
| C-1 | normale | normale | normale |
| C♯-1 | flautando | breathy | normale |
| D-1 | tremolo | flutter tongue | flutter tongue |
| D♯-1 | pizzicato | key clicks | normale |
| E-1 | harmonics | normale | normale |
| F-1 | col legno | growl | growl |
| F♯-1 | trill ½ | trill ½ | trill ½ |
| G-1 | trill 1 | trill 1 | trill 1 |
| G♯-1 | rebow | normale | rip |

The six keys after them set the **chord motion** of every section at once:

| Key (Ableton) | Chord motion |
|---|---|
| A-1 | still (off) |
| A♯-1 | trill |
| B-1 | flutter |
| C0 | alternate |
| C♯0 | glide |
| D0 | harmonics (overtones for winds and brass) |

The change goes back to the host as a parameter change, so it shows up in the interface, records as
automation and saves with the project. **Settings → MIDI** moves the keys (or turns them off) and can
assign a controller to the techniques instead: its range is split into the same nine slots. The strip
above the on-screen keyboard does the same with a click; click its first word for the next set:
techniques, quiet techniques, chord motion and long notes. It also switches by itself to the set you last played.

## Separate outputs

syntkiestra has eleven stereo outputs: main, then one per section (violins i, violins ii, violas, celli,
basses, woodwinds, horns, trumpets, low brass) and one for the soloist. **Settings → Engine → Outputs**:

- **main**: everything on the main output (the default).
- **sections**: every section on its own output, with its reflections; the hall tail and the bleed
  between sections stay on the main output.
- **sections dry**: the section outputs carry only the direct sound, and the main output carries the
  whole room. Use the main output as a reverb return.

In Ableton, add an audio track per section, set **Audio From** to the syntkiestra track and pick the
section below it, and set **Monitor** to **In**. This setting is saved with each project, so other
projects keep everything on the main output.

## The open fader

The upright fader left of the keys opens everything that unfolds in time. It is there on every page.

| | fader down | fader up |
|---|---|---|
| fog | on the note | far apart |
| sinking | in tune | sunk |
| waves | silence | the top of the swell |
| blossom | straight | vibrato wide open |
| evolve | the plain sound | far into another colour, a new one every time |
| feathered | one player on each note | everybody |
| sudden | nothing | a quick push sets off the flare |
| trills, tremolo | slow | fast |
| falls, rips | short and small | long and far |
| ricochet | a few bounces, wide apart | many, closing up quickly |

Left alone, everybody keeps their own time, and the fader shows how far open they are. Move it and they follow you: up is further, down is back, and how
fast you move it is how fast they go. They start from where they are, so nothing jumps. A double-click gives them back their own time. Glass, episodes,
ice, patter and whistle tones always keep their own time.

It is one automatable parameter (*open*). Right-click it for MIDI learn: a wheel that stands somewhere else doesn't pull it over, the two
meet as you move. From the modulators you can drag press or slide onto it, and then every note of a Seaboard opens by itself.

With fog on, the textures page also has **fog**: both ways, only up or only down; anywhere, on quarter tones or on semitones.

## Choosing instruments

One browser serves the seats, morphing, the soloist and the workshop. Click a seat in the list on the players page or the name on a section's page,
or right-click a section on the stage.

- **Search** finds names, countries, other spellings and other names (*er hu*, *mellotron*, *horsehead fiddle*) and forgives a wrong letter. Enter takes
  the first one.
- **Tags** can be combined: how it is played, how high it goes, what it sounds like. *Dark*, *bright*, *breathy*, *rough* and *nasal* are measured, each
  against others at the same height. *Soft* and *loud* say how loud the real instrument is.
- **Orchestra** groups them by where they come from, **sound** by what they are, with those that sound alike side by side. Favourites and the last
  ones you used come first.
- **Hear**: rest the pointer on one and it plays a few notes by itself, but not while you hold keys.
- Pale names lie mostly outside the range of that seat. **Sounds closest to** lists the nearest relatives by ear.

## The workshop

**Workshop**, in the header, makes instruments that don't exist. It opens beside the stage with the instrument of the chosen seat, and your keys play
what you see, alone. Every instrument in the plugin is described in three parts, and here you can take each part from a different one:

- **string, reed or voice**: what vibrates, and what sets it going. Bowed, plucked, blown or sung, how the harmonics
  fall away, how much brighter it gets when played louder, the noise of the bow or the breath, drones if it has any.
- **body**: what the sound passes through. The box of a cello, the skin of an erhu, the throat of a singer (whose
  vowel still follows *vowel* and Slide), the strings that ring along.
- **habits**: how it is played. Vibrato, slides, ornaments, unsteadiness.

The picture shows all three: what vibrates and its harmonics, the body and its resonances, and one note from start to end. **Click** a part to swap it,
**drag** in it to change it: brightness and noise on the left, size in the middle, start and vibrato on the right. Pale dots show where you began, and the
line below says the difference in words. The first change makes it one of your own; a project has eight places.

- **Hear** the string alone, the string in its body, or all of it; **alone** or **with the others**.
- **Blend** mixes in a second body, every resonance as strong as its share, or a second player's habits. With habits, vibrato, slides and starts lie in
  between, and the ornaments are those of whoever has the larger share. Strings and reeds themselves can't be blended: a plucked and a bowed string work too
  differently. Neither can the moving vowel of a singer; in a blend the throat holds one vowel.
- **Four variations** changes everything that isn't locked, two of them a little and two a lot. Try them on your keys and keep one.
- **Give it to** a seat, the soloist or everyone. **Save** writes it to `Documents\syntkiestra\instruments`, and **start from** brings it into any
  project. Presets carry the instruments they use.

### Teaching it an instrument

**Teach** builds one from recordings. Four to twelve single notes from low to high work best, each a
second or longer, close and dry, one at a time. Plucked strings should ring out by themselves. Several notes in one
file are fine with a short silence between them. Wav, aiff, flac, mp3 and ogg can be read; drop the files on the
plugin or choose them.

Record each note softly and loudly as well, if you can. Then the instrument grows brighter and starts faster as you play
harder, by as much as the real one does. File names with pp, mf or ff (or soft, medium, loud) are understood. Without
them it judges by level, and you can say so yourself in the list.

It guesses whether the instrument is bowed, blown or plucked. If it guesses wrong, or for a voice, choose it yourself and listen again.
What it finds: the pitch of every note, all of its harmonics at every height and loudness, the noise between them, vibrato, how a note begins
and how still it is held; and for plucked strings the decay of every harmonic, stiffness and the place where they were plucked. It can't learn what isn't in the notes: ornaments
and slides come from the habits of an instrument you choose. Chords, drums and noises have no steady pitch, so it can't use them.

Afterwards the notes it heard are marked on the keys. Click one in the list to hear your recording, and then the same note from the instrument.

The recordings are only measured. Until you close the window you can still listen to them. After that nothing of them is kept, in the project or anywhere else.

## The arrangement as MIDI

The **midi** button under the stage holds what every section has played since playback last started (or since the
first note after a few seconds of silence): the arranger's voicing, divisi, harmony, counter-line, figures and
walk-ins, with the dynamics as mod wheel. Drag the button into an empty part of Ableton's arrangement or session
view for one track per section, or click it and drag a single section. The files are also kept in
`Documents\syntkiestra\midi`. The clip starts on the bar in which you began to play.

## Reading ahead

**Ahead**, on the entries page, sets how the players know what is coming:

- **memory** (the default) adds no delay. The orchestra listens to your chords, and when a progression comes round
  a second time it expects the next one. *Expects* with a chord name appears on the stage.
- **½ s** and **1 s** delay everything you hear by that much, and the players read the notes in between. Ableton
  compensates on playback, so a finished clip stays in time with the rest of the set. It cannot compensate for
  notes you are playing, so switch it to memory while you record. The choice is saved with the project.

**Foresight** sets what they do with it: an audible breath before an entrance, a swell into the next chord, a taper
at the end of a phrase, slides that arrive on the beat, bow changes kept clear of the change. **Walk-ins** lets
celli, violas and basses step to the next chord through a passing note.

## Arranger off

The **arranger** switch (on the arrange page, and next to the keyboard) turns syntkiestra into a
playable tutti patch: what you play is what sounds, with no added octaves or harmony.

- **Zones**: **ranges** gives each section its own part of the keyboard with soft handovers between
  them; **split** puts basses, celli, horns and low brass in the left hand and violins, violas,
  woodwinds and trumpets in the right (click **split point**, then play a key to move it);
  **unison** lets every section that can reach a note play it.
- **Orchestra** chooses which sections are in the patch.
- **Layers** brings sections in as you play louder: strings from pp, woodwinds around mp, horns at
  mf, low brass and trumpets at f. At zero every section plays at every dynamic.

Techniques, keyswitches, figures, chord motion, legato and MPE all work the same either way.

## Legato

With legato on (the **lines** page), a line moves legato when you join its notes: overlap them, or
leave a gap shorter than **legato gap** (100 ms by default). Leave a longer gap and the next note
starts fresh. Each line moves on its own, so a note you hold stays exactly where it is while you play
a melody against it, and sections whose line ends rest rather than jumping onto the held note.

Several lines at once connect too: thirds, sixths, whole chords. Notes pressed together are matched to
the notes before them as a group, upper to upper and lower to lower, without crossing. Your hands
don't have to be exact; when two notes land a few milliseconds apart, the first waits up to 26 ms for
the other while the old notes keep sounding. A note added to a held chord starts normally, and the notes you
already hold stay as loud as they are: whoever plays a held note goes on playing it, and those who stay make up for those who leave for the new one.

**Transition** sets how long a move takes and **drama** how it sounds. At 0% notes melt together. Around
35% they change the way recorded players change them: the tone dips, the pitch jumps, the tone comes back,
and up is not the same as down, nor a step the same as a leap. Higher up strings slide, horns smear and
trombones use the slide. Every instrument moves its own way.

## Exporting

Exports and freezes render at the best quality, and the same part comes out the same every time,
however you played before. Eco quality (for big sessions) also lightens the hall while you play.

## Presets

Your presets are files in **Documents\syntkiestra\presets** (`.skpreset`, plain JSON), so you can
back them up, share them and keep them in sync between computers. The preset browser imports and
exports them and opens the folder. Presets saved with 1.0 move there by themselves the first time
1.1 opens. Presets and projects from 1.1 and earlier load their brass settings into horns, trumpets
and low brass alike.

**Blank**, the first preset, is an empty stage for an orchestra of your own. Click a seat on the stage and choose who sits there. The arranger is off,
so everybody plays exactly the notes you play, as far as the instrument goes; a note that nobody can reach is taken by the nearest one in its own
octave. Switch the arranger on and it shares your chords out among the ones who are there. In any other sound, *nobody* in the list of instruments
empties a seat. As soon as one seat is empty, everyone who is left plays at any **Size**, which then only sets how many players sit in each seat, and one
harp, lute, piano or accordion is enough for a whole chord. Save the result like any other sound.

**Morph** in the header blends what you hear towards the other A/B slot. Automate it in Ableton to
move between two sounds during a piece.

## Tuning

The **tuning** page retunes the whole plugin: every section, slides, trills, ornaments, plucked and
ringing strings, and the overtones of the throat singers.

- **Scale**: equal; just, Pythagorean, late medieval, meantone and baroque tunings; an old Norwegian one; Irish
  pipes; Korean folk; the natural
  overtones; Arab, Turkish and Persian scales with their neutral seconds and thirds; Indian ones; and
  5, 7, 17, 19, 22, 24, 31 or 53 equal steps to the octave.
- **Root**: the note the scale is built on. It keeps its usual pitch, so you stay in tune with the rest
  of your set. In the maqam and Persian scales the half-flat notes are on the white keys: bayati on D is
  the white keys with B flat.
- **Amount**: how far the notes move towards the scale. It can be modulated.
- **Your own offsets**: drag a note in the graph up or down, up to 100 cents, on top of any scale.
  Double-click takes it back.
- **Scala files**: load a `.scl` or `.ascl` file with the button, or drop it on the plugin. It is saved
  with your project and your presets. With twelve notes to the octave every key keeps its place; with any
  other number, neighbouring keys play neighbouring notes.
- Right-click the tuning tab to lock it: presets then leave your tuning alone.

Live 12 has tuning systems of its own, and syntkiestra follows them too when the track sends it MPE with a
bend range of ±48. Use one or the other, not both at once.

The numbers in the regional scales are averages. Neutral intervals differ from country to country and from
player to player, which is what your own offsets are for.

## Finding your way

The pages are in four groups: **who** (players, mix), **notes** (arrange, lines, figures, tuning), **playing** (techniques, textures, entries, start and
end, life) and **sound** (tone, synth, hall). Keys **1** to **4** open them and **0** is home; press a number again for the next page of its
group. **Backspace** or the arrow goes back. Key **5** opens the modulators.

- Click a **section on the stage** for everything about it on one page: who sits there, level, technique, what it does with a held note, its rhythm, its
  synth. It stays chosen on every page.
- **In use**, on the right, lists what this sound uses. Click a word to go there.
- Presets, workshop, instruments, settings and help open beside the stage. The players and the keys stay in reach.

## The pages

- **home** (the house): the eight controls that matter most for the sound you loaded, from whichever page they live
  on. What the preset changed comes first. Hover one and the graph shows its page; click the name below it to go
  there. Right-click any control to **pin it to home**.
- **find** (the lens, or `/`): type a word and go straight to a control, an instrument, a technique, a rhythm or a
  setting. *Reverb*, *portamento* and *staccato* work too.
- **players**: who sits on the stage. **Orchestra** seats one of fourteen:
  - *symphony*;
  - *chinese*: erhu, zhonghu, gehu, pipa, dizi, sheng, suona (also gaohu, guzheng, guqin, ruan, xiao, guan). On the guqin, a legato step goes on along the string without a new pluck;
  - *mongolian*: morin khuur, ikh khuur, yatga, limbe, throat singers, long song (also ever buree);
  - *choir*: sopranos, altos, tenors, basses, trebles;
  - *balkan choir*: Bulgarian women's voices, over a bass drone in the two lowest seats;
  - *old north*: Hardanger fiddle, nyckelharpa, tagelharpa, viola da gamba, willow flute, goat horn, lur, kantele;
  - *indian*: sarangi, esraj, bansuri, harmonium, shehnai, sitar, and a tanpura that keeps its drone turning
    for as long as you hold a note (also sarod);
  - *middle east*: kemenche, kamancheh, yayli tanbur, ney, duduk, qanun, oud (also zurna);
  - *irish*: fiddles, concertina, wooden flute, uilleann pipes, tin whistle and wire-strung harp over soft
    symphonic celli and basses (also low whistle, button accordion, harp, bouzouki, tenor banjo,
    sean-nós singer);
  - *korean*: haegeum, ajaeng, daegeum, piri, gayageum, geomungo (also danso, taepyeongso, pansori voice);
  - *medieval*: vielle, rebec, hurdy-gurdy, recorder, portative organ, shawm, bray harp (also crumhorn,
    bagpipe, psaltery, lute, chant voices);
  - *parlour*: a small string group, glass harmonica, harmonium, ondes and a felt piano, with a musical saw as the
    soloist (also upright piano);
  - *early electric*: tape violins, celli, flutes and choir, string machine, ondes Martenot, theremin;
  - *carpathian*: village fiddles, kontra, basy, kaval, fujara, gajdy, cimbalom.

  Every list of instruments also has twelve *solo players* of the symphony orchestra (violin to tuba, each measured from
  recordings of one player) and your own from the [workshop](#the-workshop). *Nobody* empties the seat.

  The list below it shows every seat: click a name on the left to give
  that seat another instrument, or on the right to choose what it morphs to. **Morph** slides every
  player from the first instrument to the second, harmonic by harmonic. **Style** sets how strongly
  the instruments follow their own habits (slides, grace notes, trills). **Loose unison** lets players
  decorate the same melody each in their own way. **Overtones** sets what the throat singers do: with
  *played*, the lowest key is their drone and the highest key picks the overtone they sing above it.
  They can only sing the natural overtones of the drone, so the root, second, third and fifth of its
  key are the best notes; a fourth or sixth lands on the nearest overtone, a little out of tune.
  **Drones** appears when uilleann pipes, a bagpipe, gajdy or a hurdy-gurdy are on stage. With *low key*, a lowest
  key below A2 holds the drones, your top note is the tune, and on the uilleann pipes the notes between go to
  the regulators, the keyed pipes that play chords. With *key note* the drones sound under every note, on the
  root of your tuning (or of the key). *Off* leaves only the tune.
  **Soloist** puts a tenth player in front of the orchestra who takes your *top note* or the *newest* one; the others
  share the rest. Choose the instrument in the last row of the list, and its technique, figures and long notes on
  their pages. **Ducking** sets how far the orchestra steps back while the soloist plays. The commands for every
  section at once (keyswitches, the words above the keyboard, *all*) leave the soloist alone.
  In the host the orchestra is called *instruments*, because *orchestra* is the arranger-off control
  that chooses which families play.
- **arrange**: who plays which note. Mode, style, voicing, doubling, lift for the melody. Sections
  divide into up to four parts (violins, horns, low brass), three (violas, celli, winds, trumpets) or
  two (basses), as long as enough players are seated; on the stage each part has its own shade.
  **Harmonize** turns single notes into thirds, triads or full chords, or adds a *tintinnabuli* voice that
  only touches the notes of the home chord, in the **key** and **scale**
  (Auto listens to what you play).
- **lines**: legato, transition, drama and legato gap (see Legato above), and the **counter-line**:
  one section of your choice walks through the scale on its own, at a rate locked to your tempo, and
  lands on a chord note when the harmony changes.
- **entries**: how a chord comes in: bloom from the basses up, cascade down, ripple across the stage,
  shimmer, swell, or rise (every player glides up into the chord). Spread, tempo sync, pedal point, 4–3 suspensions, humanise,
  and **foresight**, **walk-ins** and **ahead** (see [Reading ahead](#reading-ahead)).
- **life**: breath, drift, vibrato and its delay, staggered bow changes, just-intonation tuning that
  settles as chords are held, weight, and **intensity**: a multiplier (×1 to ×4) on all of them plus
  timing, detune and colour wander, for players far more restless than real ones.
- **tone**: colour, body resonance, **air** (bow and breath noise; a quarter of the way up is what a microphone hears), bite (at 40% notes start as on the real instrument), detune, octave. **Vowel** is what the choirs sing, from
  humming through oo, oh, ah and eh to ee; every section can lean its own way with *vowel* on the techniques page.
  **Ringing** is the second set of strings under Hardanger fiddle, nyckelharpa, sarangi and sitar, which
  nobody plays, and the open strings of harps, zithers, folk fiddles and hurdy-gurdy; its upper half gives them
  to every instrument, the symphony orchestra included.
  **Buzz** is the curved bridge of sitar and tanpura, the pins of the bray harp and the loose bridge of the
  hurdy-gurdy; its upper half adds a buzzing bridge to other plucked strings.
- **synth**: **character** goes from orchestra (left: more body, air, articulation and spread) to
  synth (right: each player becomes a synth voice). Everything that makes it an orchestra (seating, room, legato, techniques,
  life) still applies to the synth voices. The page has five views:
  - **source**: **layers** decide which part of a note is real and which is synth. *Blend* mixes them throughout. *Real start* is a bow or a breath
    that turns into a synth while the note is held, *synth start* the other way round. *Real lows* keeps the lower harmonics real and makes the upper ones
    synth, *synth lows* the reverse. *Together* has both at once. **Handover** is when (25 ms to 10 s) or where (80 Hz to 8 kHz).
    **Wave** and **to wave** are two of twenty-five waves, **path** is the way from one to the other, and **wave spread** puts every player at
    a point of their own on it. The waves *caught from players* are the harmonics of this plugin's own violins, cellos, flutes, oboes, clarinets, bassoons, horns and
    trumpets, held still. **Draw on the graph** to make a wave of your own out of 32 harmonics.
  - **harmonics**: **stretch** moves the harmonics out of their places: up through bells to the bars of a metallophone, down until they
    crowd together. **Drift apart** lets each one wander on its own. **Unfold** brings them in one by one, over up to sixteen seconds,
    upwards, downwards, scattered, or rolling round for as long as the note is held. Stretch, drift apart and unfold work on real players as well.
  - **filter**: lowpass (24 or 12 dB), highpass, bandpass, notch, **vowel** and **comb** on every player, with a full envelope (attack, decay,
    sustain, release) and **key**, how far it follows the notes. It opens at every note and figure stroke.
  - **circuits**: **age** makes each player a slightly different old synth, out of tune, with its own filter and envelope. **Faults** are the
    moments when one of them fails. **Power sag** dims all of them when you play many loud notes. Also **chorus** and **drive**.
  - **sections**: every section can lean its own way: how much synth, where on the path, how far open. Synth violins over real cellos, for example.
- **techniques**: technique, per section. Strings: normale, flautando, col legno, tremolo, harmonics, pizzicato,
  half- and whole-step trills, measured rebowing, **whisper** (the bow barely touching, high over the fingerboard),
  **air only** (toneless), **ice** (fingers brushing over natural harmonics), **ricochet** (a dropped bow: every bounce comes sooner and softer than the last, until it lies still),
  **patter** (soft strokes in little flurries, like rain), **frost** (harmonics in tremolo), **dragged wood** (the wood of the bow drawn along
  the string: a thin note under a low rubbing noise), **behind bridge** (four thin, fixed notes on the short ends of the strings; your
  keys only choose the string, and with amount below half they come to the nearest octave of your keys), bow position (sul tasto ↔ sul ponticello), con sordino or the heavy **practice** mute. Woodwinds: flutter tongue, breathy, growl, key clicks, trills, air only, **colour trill** (one note, two fingerings),
  **whistle tones** with soft multiphonics, embouchure. Horns, trumpets
  and low brass (each on their own): flutter tongue, growl, fall, cuivré, trills, rip, air only, colour trill, and straight,
  cup and harmon mutes (horns are **stopped** with the hand instead of harmon). Rate sets tremolo,
  flutter, growl and trill speed. Changing technique while you play crossfades smoothly.
- **figures**: rhythms each section repeats on the notes it plays, locked to your project tempo:
  pulse, offbeat, gallop, syncopated (3+3+2), arpeggios that walk through the chord you hold, **portato** (the bow leans into every step
  without starting the note again), **bariolage** (the bow rocks over four strings through your chord, an open string
  among them if one fits), or a
  custom rhythm you draw in the graph (click a step for a note, again for an accent). Rate (quarters
  down to sixteenth triplets), stroke length, and shift (to make sections answer each other) per
  section; swing, **lilt** (long and short pairs in eighths and sixteenths, long, short, middling in
  triplets; the rolls and triplets of Irish players lean the same way), accents and **follow dyn** (sections hold below a dynamic and play their figures
  above it) for all of them.
- **textures**: two views, *long notes* and *motion*. **All** in the section list sets every section at once.

  **Long notes** is what players do with a note that is simply held:
  - *waves*: each swells out of silence and back. The bow is heard before the tone is.
  - *evolve*: each wanders slowly through colours and techniques.
  - *episodes*: nearly everyone holds still; now and then one player does something small.
  - *sinking*: the pitch sags by up to a quarter tone and comes home.
  - *blossom*: straight at first, the vibrato opens late.
  - *feathered*: half of the players on each note play while the others rest, and they change places where nobody hears it.
  - *sudden*: nothing happens. Then a flare, gone within a second, and it leaves a hole.
  - *fog*: the players on a note drift apart into a cloud of quarter tones around it, and back.
  - *glass*: a finger lightly on the string. Notes flicker into their harmonics or slide across them.

  **And also** is a second one at the same time: waves of glass, a fog that sinks. **Amount** and **pace** are per section.
  **Together** is how much the players listen to each other. At zero thirty of them average out and the chord stands
  still. From there on they fall in with one another, and the movement rolls across the stage from desk to desk. At the
  top they breathe as one. **Touch** gives it to your finger: pressing the key (or the pressure of a Seaboard, note by note) makes
  the swell, opens the fog and calls the glints. **Follow** ties one turn to half a bar, or to 1, 2, 4 or 8 bars.

  **Motion**: players move between the notes of the chord you hold, each
  at their own moment: trills up to the nearest chord note, flutters (short, uneven trill bursts),
  alternations (a slur over and back), glides (slow slides) or harmonics now and then above the
  chord (also on the chord-motion keyswitches). Density and wander per section, speed for all, and Trills: smart (trill techniques go to a
  chord note) or fixed (half and whole steps).
- **tuning**: see [Tuning](#tuning) below.
- **start and end**: attack (around the way each instrument starts by itself), swell and its time, release, dynamic range, velocity, shorts (quick notes are
  played detached, with crisp lifted ends) and scoop (brass and winds lip up into each note, hard
  brass notes blat, strings catch with a short scrape). **Sforzato** is how far a hard strike jumps out of the note that is held after it. In the
  middle it does what recorded players do: strings jump by 9 to 12 dB, horns, trumpets and trombones by 7 to 9, tubas by 11, oboes and bassoons by 5, and brass flares bright. It needs a velocity
  above 90 to show, and is there in full at 127.
- **hall**: studio, hall or cathedral; decay, pre-delay, distance, width, bleed, mix.
- **mix**: section levels, mute and solo.

### Modulators

**Mod**, at the right end of the pages, or the thin edge on the right, opens a drawer. The window gets wider for it, so nothing is covered, and it opens again
with the project. In the drawer are 32 things that can move something:

| | |
|---|---|
| macros | four knobs of your own. Give them names, let each move as many things as you like, automate them or put them on real knobs |
| waves | four LFOs with six shapes and one you draw yourself. In hertz or in your tempo, from sixteenths to eight bars, with triplets and dotted notes. They run freely, begin again with each note, or go through once. **Spread** lets every player be at another point of the wave |
| each note | three envelopes, with a wait before them, a bend in the rise and a repeat. **Key** is the height of the note |
| chance | random, two to sixteen steps (**canon** lets the players follow each other through them), **dice** for a new value with every note, and **turns**, in which every second, third or fourth note gets the same value |
| fingers | strike, press, slide, glide and lift, for each finger of an MPE keyboard. **Moved** is how far a finger has moved on its key since it landed, **lean** how far it leans off the key, up to a whole tone, and **shake** how much it shakes |
| hands | the wheel, the pedal, breath, and **pace**, how fast you play |
| orchestra | **chair** from the first desk to the last, **place** in the chord from bass to top, how many notes are **held**, and how **loud** the orchestra is |

**Drag one onto a control** and it moves it. Everything that can be moved gets an outline while you drag. Hold it over the name of a page and that page opens;
hold it over a section on the stage and you get everything about that section. When you let go, a small window lets you set how far.

**See what moves what.** Small coloured squares beside the name of a control say which modulators move it, and a coloured mark beside its bar shows how far.
Drag the mark to change that, click the squares to see all of them. Point at a modulator, a control or a link, and lines run from one to the other. The list
at the bottom of the drawer has every link: drag its bar for the amount, double-click to turn it over, click it for the finer points.

- **One way or both**: whether it swings around the value you set or only goes in one direction.
- **Bend**: whether it comes early or late. Good for press and strike.
- **Turned up by**: a second modulator that turns the link up and down, such as the wheel for the depth of an LFO. Or drop a modulator onto the link.

Most of what the players do (tone, vibrato, bow, dynamics, level, attack, the synth) follows for every player and every finger separately. What everybody
shares, such as the hall, follows the finger that presses hardest and the newest note. The line at the bottom of the window says which it is. Up to 48 links.

The small arrow beside each bar points at the value you hear now (modulation included); the faint
tick on the left marks the default, which a double-click goes back to.

Macros: **size** (soloists to full tutti; winds, then horns, low brass and trumpets join as it
grows), **dynamics** (follows the mod wheel by default), **motion**, **space**.

Drag sections on the stage to reseat them; drag **you** to move where you listen from.
Right-click any control for MIDI learn, typing a value, copy and paste. Presets, A/B, undo and
redo, random (right-click a page name to lock it) are in the header. Everything in the interface is
explained in the line at the bottom as you hover it.

## How it sounds the way it does

- **Players** are additive: a harmonic series computed with the Chebyshev recurrence
  `sin(kθ) = 2cos θ · sin((k−1)θ) − sin((k−2)θ)` from one quadrature oscillator, eight players at a
  time with AVX2 (four with SSE on older processors), plus bow and breath noise (deterministic + stochastic modelling, after Serra
  and Smith). Amplitudes are interpolated per sample; partials fade out before Nyquist, so nothing
  aliases.
- **Bow and breath noise** (`Source/engine/Air.h`) is made by every player for themselves and let through once per
  vibration, when the string slips or the reed, lips or jet open, because only then does the ear hear it as part of
  the tone (Chafe, 1990). It also rings for a moment in the string or the pipe. Level and colour of strings,
  woodwinds and brass are fitted, instrument by instrument, to OrchideaSOL and to the CC0 recordings of the
  [VSCO 2 Community Edition](https://github.com/sgossner/VSCO-2-CE), measured halfway between the harmonics. Most of it is heard
  where a note sets out: the bow catching the string, the breath before a trombone speaks. Those of erhu, viola da gamba, recorder, organ
  and daegeum to recordings of their own; the others borrow from their nearest relative. No recordings are included.
- **Techniques** (`Source/engine/Technique.h`) are measured too, on every instrument by itself: mute and practice mute, bridge,
  fingerboard, tremolo, harmonics, plucked, the wood of the bow, flutter tongue, the other fingering of a colour trill, brass
  forced until it blares, straight, cup and harmon mutes, the hand in the bell of a horn, the wood drawn along the string, the short
  ends of the strings behind the bridge. They come from
  [OrchideaSOL](https://forum.ircam.fr/projects/detail/orchideasol/), Ircam's collection of extended techniques, and from the Philharmonia's
  players, who recorded the same notes both ways. The difference is taken apart into what belongs to the number of the harmonic and
  what belongs to its frequency, and laid over the ordinary tone. Plucked, struck and touched strings get a tone of their own, and
  fade part by part as fast as the recorded ones do. Whisper, ice, growl and whistle tones follow the gesture; nobody recorded enough of them.
- **The players of the symphony orchestra** (`Source/engine/Players.h`) are measured. About 6,000 single notes played by
  members of the [Philharmonia Orchestra](https://philharmonia.co.uk/resources/sound-samples/) say how strong each
  harmonic is at every height and four loudnesses. One fit takes them apart into the resonances of the body and a grid over
  height and loudness; it leaves 2 to 3 dB from note to note. The sections and soloists of the
  [VSCO 2 Community Edition](https://github.com/sgossner/VSCO-2-CE) (CC0) and the
  [Sonatina Symphonic Orchestra](https://github.com/peastman/sso) balance out what belongs to one player or one microphone.
  A second player of every instrument (`Source/engine/PlayersB.h`) comes from the ordinary notes of OrchideaSOL. The two differ by 3 to 9 dB, as
  two people do, and every chair is its own mix of them. Then every note of every chair is its own: from one semitone to the next a
  harmonic changes by 4 to 5 dB in strings and woodwinds and by 2 to 3 in brass, as it does on the real instruments.
  Against recorded string sections the engine stays within about 3 dB in every band. No recordings are included; the tools are in
  `tools/measure`.
- **The start of a note** is measured from the same recordings, part by part: a horn's fundamental is there after 15 ms,
  its upper harmonics after 100, and they overshoot before they settle. Soft notes take longer than loud ones.
- **The end of a note** is measured as well. Players let go in their own time, and high harmonics stop before low ones: a
  violin rings on in its body, a clarinet is simply gone. Short notes don't reach full strength.
- **Vibrato** follows the height and the loudness of the note, in speed and in depth, as those players do it.
- **Legato** comes from the same players' slurs over every interval, up and down. The pitch takes about 10 ms, even over
  an octave, at the bottom of a dip of 5 to 12 dB that falls quickly and recovers slowly; in winds and brass the high
  harmonics dip further and come back last. In a section nobody moves at quite the same moment. Slides are laid over it
  by drama, and by the habits of instruments that slide anyway.
- **Held notes**: the level of every harmonic wanders by itself, by as much as measured, slowly in winds and brass,
  quickly under a bow. So does the pitch, by one or two cents, even in a note without vibrato.
- **Sforzato**: how far the start of a hard note stands above what follows, how long it takes to come down and how much brighter it is, from
  900 recorded notes, for each of the twelve instruments.
- **Bodies**: every player carries the resonances of the instrument in its own harmonics. Brass gets an anti-aliased saturator for cuivré.
- **Listening to each other** (`Source/engine/Texture.h`): slow movements are coupled the way fireflies or pendulum clocks
  are, after Kuramoto: each player keeps a time of their own and is drawn towards the time of the orchestra. Single gestures start
  somewhere on the stage and reach the others a little later.
- **The Chinese and Mongolian instruments** (`Source/engine/World.h`) are additive too, but every player
  carries their own resonances: a response curve with fine, narrow peaks that differ from player to
  player, read at the frequency of every partial. Vibrato and slides move the partials across those
  peaks, so each one shimmers its own way. Erhu, suona, xiao, dizi and ruan are fitted to notes cut out of recorded music, gaohu and zhonghu are the
  same fiddle in other sizes, and the guan is fitted to its Korean sister, the daepiri. How the erhu slides, trills, shakes and turns its bow follows the
  Erhu Playing Technique Dataset, the grace notes, runs and flutter of the dizi ten players of the CBFdataset. Horsehead
  fiddle, throat singing and long song follow published measurements; sheng, limbe
  and ever buree are modelled from descriptions and related instruments. No recordings are included.
- **Plucked instruments** (`Source/engine/Pluck.h`) are digital waveguides: two loops per string for its two
  directions of vibration, a loss filter set from two decay times, allpass filters for the stiffness,
  and a pluck as wide as the distance from the plucking point to the bridge. Decay and stiffness of the
  guzheng are fitted to a CC0 recording.
- **The guqin** is such a string too, learned from 54 single notes of GuqinSonGest. The rest of it is the left hand: its slides begin before the pluck, after it, or go on
  along the string to the next note without a pluck; its four vibratos lie around the note, below it or above it; the string goes sharp as it is plucked and settles; and the finger
  whispers on the winding, louder the faster it moves. All of these were measured. Seven strings are open and ring longest.
- **The choirs** are computed from the vocal tract: five resonances for the vowel, four more for the rest of
  the tube, a little different for every singer, and a voice source whose brightness follows the dynamics.
  The lowest resonance follows the pitch: high voices open their mouths so that it never falls below the
  note (after Joliveau, Garnier and Wolfe), Bulgarian voices keep it near the second harmonic, which gives
  the open, piercing sound (Henrich and others, 2007). Sopranos, altos, tenors and basses are fitted to nineteen singers of VocalSet, vowel by vowel,
  and so are their vibrato, the unsteadiness of a held note and how far beside the note each one lands.
- **The old north, Indian and Middle Eastern instruments** work like the ones above. Viol, harmonium, shehnai,
  sitar, tanpura, oud and kantele were compared with recordings, nyckelharpa and zurna are fitted to them (`Source/engine/FolkData.h`); the duduk follows Maugeais and Dalmont (2024). Hardanger
  fiddle, sarangi, esraj, bansuri, ney, kemenche, kamancheh, yayli tanbur, sarod, qanun, lur,
  goat horn and willow flute are modelled from descriptions and from related instruments: no free recordings of single
  notes were good enough to measure. Where the recordings come from is listed in `tools/measure`.
- **The Irish, Korean and medieval instruments**: Irish fiddle, uilleann pipes, accordion, bagpipe, recorder,
  harp, banjo, psaltery, gayageum, daegeum, wooden flute and tin whistle were fitted to recordings (the low whistle is the same whistle, twice as long); crumhorn and shawm follow
  published measurements. Haegeum, ajaeng, piri and taepyeongso follow notes cut out of music in the Gugak Acoustic Descriptor Corpus: tone, noise, starts and vibrato.
  The portative organ follows the open pipes of the Cuntz Positiv, and every pipe is an instrument of its own, a little beside its neighbours in colour, loudness, tuning
  and speech. The accordion follows 568 recorded notes in four registers, the harp 240 (`Source/engine/HarpData.h`): how strong each partial
  is just after the pluck and how long it rings, nine seconds in the bass and one at the top. Concertina, geomungo, danso, vielle,
  rebec, hurdy-gurdy, wire-strung harp, bouzouki, lute, bray harp and the three voices are modelled
  from descriptions and related instruments. The lengths of cuts and taps, the lilt of a reel and the speed and
  depth of Korean vibrato come from published studies.
- **The parlour, early electric and Carpathian instruments.** The upright piano is measured from 126 notes of two uprights (`Source/engine/PianoData.h`): how
  strong each partial is after the hammer, how stiff the strings are, how the first part of a note fades faster than the rest, and the
  knock of the wood. The felt piano is the same one with what a strip of felt takes away; that part is an estimate. Glass harmonica (rubbed wine
  glasses), tape violins, celli, flutes and choir are fitted to recordings, and so are the wow and flutter of the tapes. The fujara has the measured voice of a bass
  recorder, an octave lower and with more air. The ondes follow a technical study of their timbres (Francois, 2008), the string machine the
  circuit of three moving delays, the cimbalom the modes of a hammered dulcimer (Brigham Young University, 2011). Theremin, musical saw,
  village fiddle, kontra, basy, kaval and gajdy are modelled from descriptions and related instruments.
- **Teaching** (`Source/engine/Learn.cpp`): each note is straightened to a constant pitch, so that vibrato doesn't smear its
  harmonics, and every harmonic and the noise between them is measured. A harmonic's strength depends on its number (the
  source) and on its frequency (the body); with notes of different pitch, both are solved for together by least squares.
  What is left over is spread over a grid of height and loudness, smoothly, and only where notes were heard. A plucked string
  is played back, compared with the recording and corrected, several times over. Taught its own erhu, oboe, bansuri, lute, guzheng and
  trumpet, what it builds stays within about 4 dB of the original in every half octave that matters (`Tests/learn.cpp`).
- **Put-together instruments** (`Source/engine/Own.cpp`) take the source, the response and the habits from different descriptions.
  A plucked string goes through a bowed body as ten resonances fitted to its curve. Each result is levelled against the others.
- **Reading ahead** (`Source/engine/Ahead.h`): notes wait in a queue while the players look at it. Without delay, the
  chords you have played are compared with the ones before them, and once two in a row have come round again at about the same
  pace, the next is expected.
- **Ringing strings** (`Source/engine/Ringing.h`): up to 24 string loops per section, one to a semitone, fed by
  the section itself through its bridge. What rings, and for how long, follows from what is played.
- **The buzzing bridge**: the string of a sitar or tanpura lies down on its curved bridge with every swing. The
  length of the string loop follows its own motion, which keeps moving energy up into the high harmonics.
- **Scales** of twelve notes bend the pitch axis itself, so whatever happens between two keys ends on the
  tuned note.
- **Morphing** blends two instruments harmonic by harmonic on a decibel scale, so the resonances of one
  turn into those of the other instead of two sounds crossfading.
- **The room**: direct sound and early reflections come from an image-source model of a shoebox
  room, computed for each section's seat and heard through an ORTF microphone pair. Every instrument sends its sound its own way
  (after Meyer): a horn plays at the wall behind it, a trumpet straight at you, a tuba at the ceiling, a violin up and to the side, and
  high notes more narrowly than low ones. So the seat, the direction and the walls colour each section. Moving a section
  crossfades to the new reflections. The tail is **CloudSeedCore** (Ghost Note Audio), run in fixed
  64-sample blocks; its latency is taken off the pre-delay.
- **Tuning on the life page**: held chords drift towards just intonation relative to the bass, as real players
  adjust. With a scale of your own chosen on the tuning page, they stay on that scale instead.
- **Articulation**: notes scoop into pitch, brass blats when struck hard, strings scrape, and every
  release ends with the sound of the bow leaving the string or the breath stopping.
- A no-lookahead safety limiter keeps playing immediate (no added latency).
- **CPU**: the spectrum of each player is recomputed every few milliseconds rather than every block
  unless something fast is happening, quiet release tails lose their top partials first, and the
  nine body resonators run side by side. Whole spectra, vocal tracts, reflections and the reverb's diffusers are worked out four samples or harmonics at a time. 1.1 uses about half the CPU of 1.0, and the reverb about
  9 MB of memory at 48 kHz instead of 67 MB.

## Building from source

Requirements: Windows, Visual Studio 2022 or later with C++, CMake 3.22+, NuGet.

```
nuget install Microsoft.Web.WebView2 -Version 1.0.3485.44 -OutputDirectory %TEMP%\nuget
cmake -S . -B build -A x64 -DJUCE_WEBVIEW2_PACKAGE_LOCATION=%TEMP%\nuget
cmake --build build --config Release --target syntkiestra_VST3
```

JUCE 8.0.18 is downloaded automatically (or pass `-DSYNTKIESTRA_JUCE_DIR=path\to\JUCE`). The engine
has no JUCE dependency; `syntkiestra_render` renders test phrases to WAV files headlessly.
`-DSYNTKIESTRA_HOST_TEST=ON` adds `syntkiestra_host_test`, which loads the built VST3 like a DAW and
checks the audio, the outputs, keyswitches and saving, and `syntkiestra_workshop_test`, which saves a taught
instrument and reads it back.

Every push runs the engine tests, the host test and [pluginval](https://github.com/Tracktion/pluginval)
at its strictest level. A push to `main` that passes them becomes a release.

The interface is a single web page, `ui/index.html`. Opened in a browser it runs as a preview with
simulated players, without sound.

## Third-party code

- [JUCE](https://juce.com) 8: used under the JUCE 8 licence (free Starter tier for personal use) or
  AGPLv3.
- [CloudSeedCore](https://github.com/GhostNoteAudio/CloudSeedCore): MIT. Patches for real-time
  safety are listed in `third_party/CloudSeedCore/PATCHES.md`.
- VST3 SDK (through JUCE): MIT.
- Hanken Grotesk typeface: SIL Open Font License 1.1 (`third_party/fonts`).
