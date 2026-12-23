// syntkiestra: knowing what comes next.
// Players in an orchestra have read the next bar before they play it. A plugin only hears of a note when it
// starts, so it gets that knowledge in one of two ways:
//  - reading: everything is played a little later than it arrives (the host makes up for it), and the notes
//    waiting in the queue are what the players can already see;
//  - memory: without any delay, a progression that comes round again is recognised, and the next chord expected.
// The view is the same for both: when the next notes come and what they are, and when what you hold will end.
#pragma once
#include "Dsp.h"
#include <algorithm>
#include <cstdint>

namespace sk::ahead
{
enum Mode { OFF, MEMORY, HALF, SECOND };
inline int lookSamples (int mode, double sr) { return mode == HALF ? (int) (0.5 * sr + 0.5) : mode == SECOND ? (int) (sr + 0.5) : 0; }

struct View
{
    bool sure = false;          // read, not remembered
    double nextOn = -1.0;       // ms on the engine's clock, -1: unknown
    float nextVel = 0.6f; int nextTop = -1, nextLow = -1; uint32_t nextMask = 0;
    double phraseEnd = -1.0;    // everything you hold ends then, and nothing follows at once
};

struct Queued { uint64_t due = 0; int pos = 0; uint8_t status = 0, d1 = 0, d2 = 0; bool done = true; };

// Events waiting to be played, in order.
struct Queue
{
    static constexpr int kSize = 8192;
    Queued q[kSize]; int head = 0, count = 0;
    void clear() { head = count = 0; }
    Queued& at (int i) { return q[(head + i) & (kSize - 1)]; }
    const Queued& at (int i) const { return q[(head + i) & (kSize - 1)]; }
    bool push (uint64_t due, uint8_t st, uint8_t a, uint8_t b)
    {
        if (count >= kSize) return false;
        Queued& e = at (count++); e.due = due; e.status = st; e.d1 = a; e.d2 = b; e.done = false;
        return true;
    }
    void trim() { while (count > 0 && at (0).done) { head = (head + 1) & (kSize - 1); --count; } }
    static bool isOn (const Queued& e) { return (e.status & 0xF0) == 0x90 && e.d2 > 0; }
    static bool isOff (const Queued& e) { return (e.status & 0xF0) == 0x80 || ((e.status & 0xF0) == 0x90 && e.d2 == 0); }
};

// The groups of notes played so far, and whether they are going round in a circle.
struct Memory
{
    struct Group { double t = 0.0; uint32_t mask = 0; int top = -1, low = 200; float vel = 0.0f; int n = 0; };
    static constexpr int kMax = 64;
    Group h[kMax]; int n = 0; Group cur; bool open = false;
    void clear() { n = 0; open = false; }
    const Group& last (int back) const { return h[((n - 1 - back) % kMax + kMax) % kMax]; }
    int have() const { return std::min (n, kMax); }

    void note (double now, int midi, float vel)
    {
        if (open && now - cur.t > 60.0) close();
        if (! open)
        {
            if (n > 0 && now - last (0).t > 9000.0) clear();   // a new piece
            cur = {}; cur.t = now; open = true;
        }
        cur.mask |= 1u << (((midi % 12) + 12) % 12); cur.top = std::max (cur.top, midi); cur.low = std::min (cur.low, midi); cur.vel += vel; ++cur.n;
    }
    void close() { if (! open) return; cur.vel /= (float) std::max (1, cur.n); h[n % kMax] = cur; ++n; open = false; if (n > 1 << 20) n -= 1 << 20 & ~(kMax - 1); }
    // call often; true when a group has just been completed
    bool update (double now) { if (open && now - cur.t > 60.0) { close(); return true; } return false; }

    static bool same (const Group& a, const Group& b) { return a.mask == b.mask && a.top == b.top; }
    bool predict (View& v) const
    {
        const int m = have();
        for (int lag = 1; lag <= 32 && lag + 2 < m; ++lag)
        {
            const int need = lag == 1 ? 3 : 2;
            if (lag + need >= m) break;
            bool ok = true;
            for (int j = 0; j < need && ok; ++j)
            {
                ok = same (last (j), last (j + lag));
                if (ok && j + 1 < need)
                {
                    const double a = last (j).t - last (j + 1).t, b = last (j + lag).t - last (j + lag + 1).t;
                    ok = a < 1.25 * b && b < 1.25 * a;
                }
            }
            if (! ok) continue;
            const Group& x = last (lag - 1);
            v.sure = false; v.nextOn = last (0).t + (x.t - last (lag).t); v.nextVel = x.vel; v.nextTop = x.top; v.nextLow = x.low; v.nextMask = x.mask; v.phraseEnd = -1.0;
            return true;
        }
        return false;
    }
};
} // namespace sk::ahead
