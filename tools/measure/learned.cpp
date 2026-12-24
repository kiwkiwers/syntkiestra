// learns an instrument from raw recordings and says what it heard
#include "../../Source/engine/Learn.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
using namespace sk;
int main (int c, char** v)
{
    std::vector<learn::Clip> clips; const int as = atoi (v[1]);
    for (int i = 3; i < c; ++i) { std::string f = v[i]; int lv = -1; if (f[1] == ':') { lv = f[0] - '0'; f = f.substr (2); } std::ifstream s (f, std::ios::binary); std::vector<char> b ((std::istreambuf_iterator<char> (s)), {}); learn::Clip q; q.level = lv; q.x.resize (b.size() / 4); std::memcpy (q.x.data(), b.data(), q.x.size() * 4); clips.push_back (std::move (q)); }
    const auto R = learn::learn (clips, as); if (! R.ok) { printf ("no: %s\n", R.error.c_str()); return 1; }
    const auto& I = R.inst; const auto& M = I.model;
    printf ("notes %d, %.1f to %.1f, vib %.0f c %.1f Hz, air %.1f dB, attack %.0f ms, soft %d medium %d loud %d, grid %d regs %d (%.0f..%.0f), starts %d\n", R.notes, R.lowest, R.highest, R.vibCents, R.vibHz, R.airDb, R.attackMs, R.soft, R.medium, R.loud, I.grid, M.grid.regs, M.grid.lo, M.grid.hi, I.starts);
    for (auto& r : R.remarks) printf ("  - %s\n", r.c_str());
    if (v[2][0] == '-') return 0;
    using namespace players; using namespace players::data;
    FILE* o = fopen (v[2], "w"); auto line = [&] (const char* n, std::vector<int> q) { fprintf (o, "%s", n); for (int x : q) fprintf (o, " %d", x); fprintf (o, "\n"); };
    std::vector<float> g ((size_t) (M.grid.regs * kDyn * kKnots)); gather (M.grid, g.data()); std::vector<int> q; for (float x : g) q.push_back ((int) std::lround (10 * x)); line ("grid", q);
    fprintf (o, "range %.1f %.1f %d\n", M.grid.lo, M.grid.hi, M.grid.regs);
    q.clear(); for (int d = 0; d < kDyn; ++d) for (int h = 0; h < 2; ++h) q.push_back ((int) std::lround (M.start.ms[d][h])); line ("ms", q);
    q.clear(); for (int d = 0; d < kDyn; ++d) for (int h = 0; h < 2; ++h) for (int p = 0; p < kParts; ++p) for (int t = 0; t < kTimes; ++t) q.push_back ((int) std::lround (100 * M.start.part[d][h][p][t])); line ("start", q);
    fprintf (o, "life %.2f %.2f", M.life.slow, M.life.fast); for (float x : M.life.at) fprintf (o, " %.2f", x); fprintf (o, "\n");
    q.clear(); for (int j = 0; j < kBody; ++j) { const float hz = 50.0f * std::exp2 ((float) j / 12.0f); q.push_back ((int) std::lround (10.0f * I.body[(size_t) std::min (kBins, (int) std::lround (std::log2 (hz / 20.0f) * kBinsPerOct))])); } line ("body", q);
    fprintf (o, "def %.2f %.2f %.2f %.2f %.2f %.2f\n", I.def.airDb, I.def.vibCents, I.def.vibHz, I.def.tilt, I.def.attack, I.def.levelDb); fclose (o);
}
