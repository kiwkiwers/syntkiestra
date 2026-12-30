// syntkiestra: teach it an instrument.
//
// A few recorded notes go in; what comes out is not a sample but a description, in the same terms as every
// other instrument here (World.h, Pluck.h): how strong each harmonic is, separated into the vibrating part and
// the resonances of the body it passes through; the noise between the harmonics; vibrato, attack, unsteadiness;
// and for plucked strings how long each part of the spectrum rings. The recording itself is thrown away.
//
// How the body is told apart from the string: a harmonic's strength depends on its number (the source) and on
// its frequency (the body). Notes of different pitch put different harmonics on the same frequency, so with a
// handful of notes both can be solved for at once, by least squares over all harmonics of all notes.
//
// What that leaves over is not noise: a low note, a high one, a soft and a loud one really are different. So the
// remainder is spread over height and loudness (players::Grid), smoothly, and only as far as notes were heard there.
// The beginning of every note is measured as well: how long it takes, and which harmonics come first. A plucked
// string is then played back, compared with the recording and corrected, a few times over.
#pragma once
#include "Own.h"
#include <atomic>
#include <string>
#include <vector>

namespace sk::learn
{
struct Clip { std::vector<float> x; double sr = 48000.0; int level = -1; };   // level: 0 played softly, 1 medium, 2 loudly, -1 nobody said
enum As { A_GUESS, A_BOWED, A_BLOWN, A_SUNG, A_PLUCKED };

struct Result
{
    bool ok = false;
    std::string error;                     // why not, in words for the person at the screen
    own::Taught inst;                      // the instrument
    // what was heard
    int notes = 0; float lowest = 0.0f, highest = 0.0f;   // MIDI
    bool guessed = false; float vibCents = 0.0f, vibHz = 0.0f, airDb = -60.0f, attackMs = 0.0f, decayS = 0.0f, range = 0.0f, ripple = 0.0f;
    int soft = 0, medium = 0, loud = 0;    // how many notes of each
    std::vector<std::string> remarks;      // what would make it better
    struct Heard { float midi = 0.0f, dyn = 0.5f; std::vector<float> x; };
    std::vector<Heard> heard;              // the notes themselves, 48 kHz and at most two seconds of each, lowest first
};
Result learn (const std::vector<Clip>& clips, int as, std::atomic<float>* progress = nullptr, const std::atomic<bool>* cancel = nullptr);
} // namespace sk::learn
