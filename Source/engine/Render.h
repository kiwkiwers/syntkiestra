#pragma once

namespace sk::render
{
constexpr int kLanes = 8;

// Renders n samples for 8 players. A and D are [K][8] (amplitude at block start and its change
// over the block), oc/os the oscillator state (updated), rc/rs the per-sample rotation, y is [n][8].
// All pointers 32-byte aligned.
using Fn = void (*) (const float* A, const float* D, float* oc, float* os, const float* rc, const float* rs, int K, int n, float* y);

// The same for players whose harmonics are out of place: every one has its own oscillator. C, S, RC and RS are [K][8].
using FreeFn = void (*) (const float* A, const float* D, float* C, float* S, const float* RC, const float* RS, int K, int n, float* y);
FreeFn selectFree (bool allowAvx2);
FreeFn scalarFree();

// cosine and sine of K angles between 0 and pi, written with a step of 8
void rotations (const float* angle, int K, float* c8, float* s8);

Fn select (bool allowAvx2, const char** name = nullptr);   // fastest version this CPU supports
Fn scalar();                                                 // reference version, for tests
} // namespace sk::render
