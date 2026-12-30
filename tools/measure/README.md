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

## Instruments out of music, singers, pipes and the guqin

Most of these are recordings of music, not of single notes. All of them are on Zenodo:

- Korean winds and strings: *Gugak Acoustic Descriptor Corpus*, zenodo.org/records/23156135 (CC BY 4.0)
- suona, sheng, dongxiao, pipa and zhongruan: *China traditional music instrument dataset* by Li, Zhou, Xing and Wang, zenodo.org/records/8012071 (CC BY 4.0)
- erhu: *Erhu Playing Technique Dataset* by Wang and Li, zenodo.org/records/4320991 (CC BY 4.0)
- dizi: *CBFdataset: A Dataset of Chinese Bamboo Flute Performances*, zenodo.org/records/5744336 (CC BY 4.0)
- singers: *VocalSet: A Singing Voice Dataset*, zenodo.org/records/1442513 (CC BY 4.0)
- organ pipes: *Cuntz Positiv, Virtual Acoustic Object*, zenodo.org/records/22151203 (CC BY-SA 4.0). The open flue pipes of the principal
- guqin: *GuqinSonGest*, zenodo.org/records/14962054 (CC BY 4.0)

```
python3 phrases.py out lowest highest most file ...      # cuts the held notes out of music, for learned.cpp
python3 vibs.py file ...                                 # report: vibrato, how fast, how wide, how different from note to note
FOLK=<what learned.cpp wrote> OLD=<the header so far> OUT=FolkData.h python3 folk.py    # keeps what it isn't given anew
python3 plucks.py out lowest highest most least file ... # cuts single plucks out of music, for learnpluck.cpp
python3 singers.py                                       # the resonances of the voices, singer by singer
python3 guqin.py                                         # reports: strings, vibratos, slides and the sound of the finger
```

`learnpluck.cpp` teaches a plucked string and prints its entry for `Source/engine/Pluck.h`. The voices were typed into `Source/engine/World.h`, the slides and
ornaments of the erhu, the dizi and the guqin into `Source/engine/Engine.cpp`. The recordings of the Korean corpus stop at about 9 kHz, so what lies above is a slope.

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

## What the instrument browser knows

Icons, tags and which instruments sound alike. Every instrument was played by the plugin itself, alone and dry, over its whole range and at three loudnesses,
and measured.

```
python3 alike_ren.py && python3 alike_ana.py && python3 alike_dist.py    # play, measure, compare every pair
python3 browsetags.py                                                    # report: dark, bright, breathy, rough and nasal, each against others at the same height
python3 browse.py                                                        # data.js, the table in ui/index.html; the icons are drawn in icons.py
```

*Soft* and *loud* are not measured, because the plugin levels its instruments against each other. They say how loud the real instrument is.
