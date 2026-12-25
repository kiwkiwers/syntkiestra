# Measuring the players

`Source/engine/PlayersData.h` is made here. It holds numbers, not sound: how strong each harmonic is at ten heights
and three loudnesses, the resonances of the body, and in which order the harmonics arrive when a note begins. The
slurs and the unsteadiness of held notes were read off the reports of `slur2.py`, `slur3.py` and `wander.py` and
typed into `Source/engine/Players.h`.

Put these in one folder and point `REC` at it:

- `philharmonia`: the single notes of the Philharmonia Orchestra, from github.com/jurihock/philharmonia
- `vsco`: the VSCO 2 Community Edition, from github.com/sgossner/VSCO-2-CE
- `sso`: the Sonatina Symphonic Orchestra, from github.com/peastman/sso

Then, with Python, numpy, scipy and ffmpeg:

```
export REC=/path/to/that/folder
python3 decode.py                                  # mp3 to wav
python3 an.py violin viola cello double-bass flute oboe clarinet bassoon french-horn trumpet trombone tuba
python3 an2.py                                     # sections and a second set of soloists
python3 fitD.py && python3 export.py && python3 gen.py
python3 onset.py; python3 wander.py; python3 slur.py; python3 slur2.py; python3 slur3.py    # reports
```

## Techniques, endings, vibrato

`Source/engine/TechData.h` holds what a technique changes: one curve over the number of the harmonic and one over its
frequency, for each technique and instrument. Two sets of recordings, both with the same notes played ordinarily by the same players:

- the Philharmonia Orchestra's, as above
- [OrchideaSOL](https://forum.ircam.fr/projects/detail/orchideasol/) by Ircam: 13,265 notes in about 200 ways of playing, string by string
  (Cella, Ghisi, Lostanlen, Lévy, Fineberg and Maresz, *OrchideaSOL: a dataset of extended instrumental techniques for
  computer-aided orchestration*, 2020). It is free with an account at the Ircam Forum. Point `SOL` at the zip; it is read without unpacking.

```
python3 dect.py                                    # the Philharmonia's techniques, to wav
python3 tech.py && python3 pluckm.py               # their harmonics; how plucked and struck notes fade
export SOL=/path/to/OrchideaSOL2020.zip
python3 sol.py && python3 solpl.py                 # the same for OrchideaSOL
python3 solfit.py; python3 solfit2.py              # reports: what each technique changes, instrument by instrument
python3 solgen.py                                  # fits both together and writes TechData.h
python3 am.py; python3 short.py; python3 ends.py; python3 vib.py    # reports: flutter and tremolo, short notes, endings, vibrato
```

The endings, the short notes, the vibrato, how long plucked strings ring, and the speed and depth of tremolo and flutter tongue were
typed into `Source/engine/Players.h` and `Engine.cpp`.

## The second player, noise, movement, sforzato, harp and accordion

All from OrchideaSOL, with `SOL` set as above and `sol.py` done:

```
python3 fitB.py && OUT=PlayersB.h python3 genB.py  # a second set of players: Source/engine/PlayersB.h
python3 harpm.py && OUT=HarpData.h python3 harpfit.py    # the harp: every partial after the pluck, and how it fades
python3 accfit.py                                  # the accordion, for folk.py
python3 nz.py && python3 nzfit.py                  # the noise of held notes by instrument, and the colours for Air.h
python3 moves.py                                   # how a held note moves, by speed
python3 sfz.py; python3 dragged.py; python3 behind.py    # reports: sforzati, dragged wood, behind the bridge
```

`nz.py`, `moves.py`, `evl.py` and `sev.py` also take test programs (`Tests/render.cpp`) as arguments and measure them in the same way as the recordings. Life
and sforzato were typed into `Source/engine/Players.h`, the noise into `Air.h`, the strings behind the bridge into `Technique.h`.

## Folk instruments

`Source/engine/FolkData.h` was made by the plugin's own teaching (`Source/engine/Learn.cpp`) from free recordings of single notes:

- wooden flute: github.com/zulfikarbarbora-outl/adc-iflu (CC0)
- dizi: github.com/zulfikarbarbora-outl/adc-dizi, sliced from Freesound (CC BY 4.0)
- zurna: github.com/zulfikarbarbora-outl/adc-zur (public domain)
- tin whistle: the Creative Commons library of Fiedler Audio, fiedler-audio.de/creative-commons-library
- nyckelharpa: the Nyckelharpa Interactive Spatial Drone Project of the ATLAS Institute, played by Sandra Wong,
  github.com/ATLAS-Institute/Nyckelharpa-Interactive-Spatial-Drone-Project

`learned.cpp` teaches from raw 32-bit float files at 48 kHz and writes down what it heard; `folk.py` turns those into the header.

## Pianos, glasses and tapes

- upright pianos, wine glasses and bass recorder: the Versilian Community Sample Library, github.com/sgossner/VCSL (CC0). Point `VCSL` at it.
- tape violins, celli, flutes and choir: github.com/ExistentiaVirae/Mellotron-SFZ, the samples of leisureland.us. Free to use, but not in commercial
  software. Only measurements of them are used here.

```
python3 pianom.py && OUT=PianoData.h python3 pianofit.py    # the upright piano: partials after the hammer, stiffness, fading
python3 thump.py                                            # report: the knock of the hammer
python3 tape.py tviol tcel tflute tchoir gfast gslow        # report: wow, flutter and unsteadiness
```

The glasses, the tapes and the recorder went through `learned.cpp` and `folk.py` like the folk instruments. Wow and flutter were typed into `Source/engine/Engine.cpp`, the
knock into `Source/engine/Pluck.h`.
