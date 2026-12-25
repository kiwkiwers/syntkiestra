// syntkiestra: the oscillator bank. Eight players at a time; each player's harmonic series comes
// from one quadrature oscillator and the Chebyshev recurrence sin(k t) = 2 cos t sin((k-1) t) - sin((k-2) t).
// Amplitudes move linearly across the block: y = sum(A_k s_k) + t * sum(D_k s_k).
// Two versions: AVX2 + FMA (8 lanes per instruction) when the CPU has it, SSE otherwise.
#include "Render.h"
#include <cmath>

#if defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__) || defined(__i386__) || defined(_M_IX86)
 #define SK_X86 1
 #include <immintrin.h>
 #if defined(_MSC_VER) && ! defined(__clang__)
  #include <intrin.h>
  #define SK_TARGET_AVX2
 #else
  #define SK_TARGET_AVX2 __attribute__ ((target ("avx2,fma")))
 #endif
#endif

namespace sk::render
{
namespace
{
void renormalise (float* oc, float* os)
{
    for (int l = 0; l < kLanes; ++l)
    {
        const float m = 1.5f - 0.5f * (oc[l] * oc[l] + os[l] * os[l]);
        oc[l] *= m; os[l] *= m;
    }
}

#if SK_X86
void lanesSse (const float* A, const float* D, float* oc, float* os, const float* rc, const float* rs, int K, int n, float* y)
{
    const float invN = 1.0f / (float) n;
    for (int h = 0; h < 2; ++h)   // two halves of four lanes
    {
        const int o = h * 4;
        __m128 c = _mm_load_ps (oc + o), s = _mm_load_ps (os + o);
        const __m128 rcv = _mm_load_ps (rc + o), rsv = _mm_load_ps (rs + o);
        for (int i = 0; i < n; ++i)
        {
            const __m128 nc = _mm_sub_ps (_mm_mul_ps (c, rcv), _mm_mul_ps (s, rsv));
            const __m128 ns = _mm_add_ps (_mm_mul_ps (s, rcv), _mm_mul_ps (c, rsv));
            c = nc; s = ns;
            const __m128 two = _mm_add_ps (c, c);
            __m128 s0 = _mm_setzero_ps(), s1 = s;
            __m128 acc0 = _mm_mul_ps (_mm_load_ps (A + o), s1), acc1 = _mm_mul_ps (_mm_load_ps (D + o), s1);
            for (int k = 1; k < K; ++k)
            {
                const __m128 s2 = _mm_sub_ps (_mm_mul_ps (two, s1), s0);
                acc0 = _mm_add_ps (acc0, _mm_mul_ps (_mm_load_ps (A + k * kLanes + o), s2));
                acc1 = _mm_add_ps (acc1, _mm_mul_ps (_mm_load_ps (D + k * kLanes + o), s2));
                s0 = s1; s1 = s2;
            }
            _mm_store_ps (y + i * kLanes + o, _mm_add_ps (acc0, _mm_mul_ps (_mm_set1_ps ((float) (i + 1) * invN), acc1)));
        }
        _mm_store_ps (oc + o, c); _mm_store_ps (os + o, s);
    }
    renormalise (oc, os);
}

SK_TARGET_AVX2 void lanesAvx2 (const float* A, const float* D, float* oc, float* os, const float* rc, const float* rs, int K, int n, float* y)
{
    const float invN = 1.0f / (float) n;
    __m256 c = _mm256_load_ps (oc), s = _mm256_load_ps (os);
    const __m256 rcv = _mm256_load_ps (rc), rsv = _mm256_load_ps (rs);
    for (int i = 0; i < n; ++i)
    {
        const __m256 nc = _mm256_fmsub_ps (c, rcv, _mm256_mul_ps (s, rsv));
        const __m256 ns = _mm256_fmadd_ps (s, rcv, _mm256_mul_ps (c, rsv));
        c = nc; s = ns;
        const __m256 two = _mm256_add_ps (c, c);
        __m256 s0 = _mm256_setzero_ps(), s1 = s;
        __m256 acc0 = _mm256_mul_ps (_mm256_load_ps (A), s1), acc1 = _mm256_mul_ps (_mm256_load_ps (D), s1);
        for (int k = 1; k < K; ++k)
        {
            const __m256 s2 = _mm256_fmsub_ps (two, s1, s0);
            acc0 = _mm256_fmadd_ps (_mm256_load_ps (A + k * kLanes), s2, acc0);
            acc1 = _mm256_fmadd_ps (_mm256_load_ps (D + k * kLanes), s2, acc1);
            s0 = s1; s1 = s2;
        }
        _mm256_store_ps (y + i * kLanes, _mm256_fmadd_ps (_mm256_set1_ps ((float) (i + 1) * invN), acc1, acc0));
    }
    _mm256_store_ps (oc, c); _mm256_store_ps (os, s);
    _mm256_zeroupper();
    renormalise (oc, os);
}

SK_TARGET_AVX2 void freeAvx2 (const float* A, const float* D, float* C, float* S, const float* RC, const float* RS, int K, int n, float* y)
{
    const __m256 invN = _mm256_set1_ps (1.0f / (float) n), one = _mm256_set1_ps (1.0f), threeHalves = _mm256_set1_ps (1.5f), half = _mm256_set1_ps (0.5f);
    for (int i = 0; i < n * kLanes; i += kLanes) _mm256_store_ps (y + i, _mm256_setzero_ps());
    for (int k = 0; k < K; ++k)
    {
        const int o = k * kLanes;
        __m256 c = _mm256_load_ps (C + o), s = _mm256_load_ps (S + o), a = _mm256_load_ps (A + o);
        const __m256 rc = _mm256_load_ps (RC + o), rs = _mm256_load_ps (RS + o), da = _mm256_mul_ps (_mm256_load_ps (D + o), invN);
        for (int i = 0; i < n; ++i)
        {
            const __m256 nc = _mm256_fmsub_ps (c, rc, _mm256_mul_ps (s, rs));
            s = _mm256_fmadd_ps (s, rc, _mm256_mul_ps (c, rs)); c = nc; a = _mm256_add_ps (a, da);
            _mm256_store_ps (y + i * kLanes, _mm256_fmadd_ps (a, s, _mm256_load_ps (y + i * kLanes)));
        }
        const __m256 m = _mm256_sub_ps (threeHalves, _mm256_mul_ps (half, _mm256_fmadd_ps (c, c, _mm256_mul_ps (s, s)))); (void) one;
        _mm256_store_ps (C + o, _mm256_mul_ps (c, m)); _mm256_store_ps (S + o, _mm256_mul_ps (s, m));
    }
    _mm256_zeroupper();
}

void freeSse (const float* A, const float* D, float* C, float* S, const float* RC, const float* RS, int K, int n, float* y)
{
    const __m128 invN = _mm_set1_ps (1.0f / (float) n), threeHalves = _mm_set1_ps (1.5f), half = _mm_set1_ps (0.5f);
    for (int i = 0; i < n * kLanes; i += 4) _mm_store_ps (y + i, _mm_setzero_ps());
    for (int k = 0; k < K; ++k) for (int h = 0; h < 2; ++h)
    {
        const int o = k * kLanes + h * 4;
        __m128 c = _mm_load_ps (C + o), s = _mm_load_ps (S + o), a = _mm_load_ps (A + o);
        const __m128 rc = _mm_load_ps (RC + o), rs = _mm_load_ps (RS + o), da = _mm_mul_ps (_mm_load_ps (D + o), invN);
        for (int i = 0; i < n; ++i)
        {
            const __m128 nc = _mm_sub_ps (_mm_mul_ps (c, rc), _mm_mul_ps (s, rs));
            s = _mm_add_ps (_mm_mul_ps (s, rc), _mm_mul_ps (c, rs)); c = nc; a = _mm_add_ps (a, da);
            float* Y = y + i * kLanes + h * 4; _mm_store_ps (Y, _mm_add_ps (_mm_load_ps (Y), _mm_mul_ps (a, s)));
        }
        const __m128 m = _mm_sub_ps (threeHalves, _mm_mul_ps (half, _mm_add_ps (_mm_mul_ps (c, c), _mm_mul_ps (s, s))));
        _mm_store_ps (C + o, _mm_mul_ps (c, m)); _mm_store_ps (S + o, _mm_mul_ps (s, m));
    }
}

bool cpuHasAvx2Fma()
{
 #if defined(_MSC_VER) && ! defined(__clang__)
    int r[4];
    __cpuid (r, 0);
    if (r[0] < 7) return false;
    __cpuid (r, 1);
    const bool osxsave = (r[2] & (1 << 27)) != 0, avx = (r[2] & (1 << 28)) != 0, fma = (r[2] & (1 << 12)) != 0;
    if (! (osxsave && avx && fma)) return false;
    if ((_xgetbv (0) & 6) != 6) return false;   // the OS saves the YMM registers
    __cpuidex (r, 7, 0);
    return (r[1] & (1 << 5)) != 0;
 #else
    __builtin_cpu_init();
    return __builtin_cpu_supports ("avx2") && __builtin_cpu_supports ("fma");
 #endif
}
#endif

// portable fallback (non-x86 builds)
void lanesScalar (const float* A, const float* D, float* oc, float* os, const float* rc, const float* rs, int K, int n, float* y)
{
    const float invN = 1.0f / (float) n;
    for (int l = 0; l < kLanes; ++l)
    {
        float c = oc[l], s = os[l];
        for (int i = 0; i < n; ++i)
        {
            const float nc = c * rc[l] - s * rs[l], ns = s * rc[l] + c * rs[l];
            c = nc; s = ns;
            const float two = c + c;
            float s0 = 0.0f, s1 = s, a0 = A[l] * s1, a1 = D[l] * s1;
            for (int k = 1; k < K; ++k) { const float s2 = two * s1 - s0; a0 += A[k * kLanes + l] * s2; a1 += D[k * kLanes + l] * s2; s0 = s1; s1 = s2; }
            y[i * kLanes + l] = a0 + (float) (i + 1) * invN * a1;
        }
        oc[l] = c; os[l] = s;
    }
    renormalise (oc, os);
}
void freeScalar (const float* A, const float* D, float* C, float* S, const float* RC, const float* RS, int K, int n, float* y)
{
    const float invN = 1.0f / (float) n;
    for (int i = 0; i < n * kLanes; ++i) y[i] = 0.0f;
    for (int k = 0; k < K; ++k) for (int l = 0; l < kLanes; ++l)
    {
        const int o = k * kLanes + l; float c = C[o], s = S[o], a = A[o]; const float da = D[o] * invN;
        for (int i = 0; i < n; ++i) { const float nc = c * RC[o] - s * RS[o]; s = s * RC[o] + c * RS[o]; c = nc; a += da; y[i * kLanes + l] += a * s; }
        const float m = 1.5f - 0.5f * (c * c + s * s); C[o] = c * m; S[o] = s * m;
    }
}
} // namespace

FreeFn selectFree (bool allowAvx2)
{
#if SK_X86
    return allowAvx2 && cpuHasAvx2Fma() ? freeAvx2 : freeSse;
#else
    (void) allowAvx2; return freeScalar;
#endif
}
FreeFn scalarFree() { return freeScalar; }

void rotations (const float* angle, int K, float* c8, float* s8)
{
    for (int k = 0; k < K; ++k)
    {   // around a quarter turn both are short, quickly converging series
        const float x = angle[k] - 1.57079632679f, x2 = x * x;
        const float si = x * (1.0f + x2 * (-1.6666667163e-1f + x2 * (8.3333337680e-3f + x2 * (-1.9841270114e-4f + x2 * (2.7557314297e-6f - x2 * 2.4767e-8f)))));
        const float co = 1.0f + x2 * (-0.5f + x2 * (4.1666667908e-2f + x2 * (-1.3888889225e-3f + x2 * (2.4801587642e-5f + x2 * (-2.7557314297e-7f + x2 * 2.05e-9f)))));
        c8[k * kLanes] = -si; s8[k * kLanes] = co;
    }
}

Fn select (bool allowAvx2, const char** name)
{
#if SK_X86
    if (allowAvx2 && cpuHasAvx2Fma()) { if (name) *name = "avx2"; return lanesAvx2; }
    if (name) *name = "sse";
    return lanesSse;
#else
    (void) allowAvx2;
    if (name) *name = "scalar";
    return lanesScalar;
#endif
}

Fn scalar() { return lanesScalar; }
} // namespace sk::render
