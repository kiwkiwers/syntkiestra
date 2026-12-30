// syntkiestra: instruments that don't exist, and instruments you taught it.
//
// Every instrument here is a description in three parts: what vibrates (a bowed or plucked string, a reed, lips,
// a voice), the body the vibration passes through, and the habits of the people who play it. The parts are
// independent, so they can come from different instruments: the bow and string of a haegeum in the throat of a
// soprano, bagpipe drones with Korean vibrato, a pipa with the body of a cello.
#pragma once
#include "Pluck.h"
#include <memory>
#include <vector>

namespace sk::own
{
// An instrument made from recordings (Learn.h)
struct Taught
{
    world::Def def {}; pluck::Def pluck {}; Mode modes[kBodyModes] {}; bool plucked = false;
    bool grid = false, starts = false; players::Model model {}; std::vector<float> body;   // its harmonics at several heights and loudnesses, how its notes begin, and the resonances that go with them
};

struct Part { int id = world::SOLO_VIOLIN; std::shared_ptr<const Taught> taught; };   // taught wins when it is there
struct Recipe
{
    bool on = false;
    Part source, body, habits;
    Part body2, habits2; float bodyMix = 0.0f, habitMix = 0.0f;   // a second body, and other players' habits, and how much of each
    bool bare = false, plain = false;                             // only to listen to the parts: a string without a body, notes without anybody's habits
    float size = 0.5f, bright = 0.5f, noise = 0.5f, vibrato = 0.5f, start = 0.5f;   // all neutral in the middle
    uint64_t key = 0;   // the same number: the same instrument, no need to work it out again (0: always)
};
using Recipes = std::array<Recipe, world::kOwn>;

// Works out everything the engine needs, levels included. Takes some milliseconds; not for the audio thread.
// Keeps what is in out already where the key says it is the same.
void compose (const Recipes& r, pluck::Bank& out, uint32_t serial);
// a response as ten resonances, and back
void modesFromCurve (const std::vector<world::Pt>& curve, Mode* out);
std::vector<world::Pt> curveFromModes (const Mode* m);
} // namespace sk::own
