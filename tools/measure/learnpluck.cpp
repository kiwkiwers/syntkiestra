// learns a plucked string from raw 32-bit float recordings (48 kHz) and prints what goes into Pluck.h: the string, and the body
#include "../../Source/engine/Learn.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
using namespace sk;
int main (int c, char** v)
{
    std::vector<learn::Clip> clips;
    for (int i = 1; i < c; ++i) { std::ifstream s (v[i], std::ios::binary); std::vector<char> b ((std::istreambuf_iterator<char> (s)), {}); learn::Clip q; q.x.resize (b.size() / 4); std::memcpy (q.x.data(), b.data(), q.x.size() * 4); clips.push_back (std::move (q)); }
    const auto R = learn::learn (clips, learn::A_PLUCKED); if (! R.ok) { std::printf ("no: %s\n", R.error.c_str()); return 1; }
    const auto& Q = R.inst.pluck;
    std::printf ("notes %d, %.1f to %.1f, rings %.1f s\nt60 %.2f pitch %.2f hf %.2f | stiff %.1e | beta %.3f | soft %.2f hard %.2f ms | nail %.2f | bloom %.1f second %.2f\nbody", R.notes, R.lowest, R.highest, R.decayS, Q.t60, Q.t60Pitch, Q.t60Hf, Q.stiff, Q.beta, Q.softMs, Q.hardMs, Q.nail, Q.bloom, Q.second);
    for (const auto& m : R.inst.modes) std::printf (" { %.0f, %.1f, %.1f },", m.hz, m.db, m.q);
    std::printf ("\n");
}
