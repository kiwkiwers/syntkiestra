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
