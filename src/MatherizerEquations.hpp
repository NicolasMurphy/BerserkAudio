#pragma once
// Matherizer's equations (no Rack dependency). Samples are normalised so
// 5 V == 1. Each equation runs on |x| and restores the sign, so 0 maps to 0
// and a symmetric input stays free of DC.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace matherizer {

enum Equation
{
    MINKOWSKI,
    CANTOR,
    FAREY,
    GRAY_CODE,
    THUE_MORSE,
    TAKAGI,
    WEIERSTRASS,
    CHEBYSHEV,
    LOGISTIC,
    RULE_30,
    DIGIT_REVERSAL,
    COLLATZ,
    NUM_EQUATIONS
};

static const int MAX_N = 8;
static const float PI = 3.14159265358979f;

// Knob labels. MetaModule's fonts are ASCII-only, hence the second set.
// ⌊y⌉ is the nearest integer, ⊕ is XOR, bᵢ are binary digits.
#ifndef METAMODULE
static const char *const EQUATION_LABELS[NUM_EQUATIONS] = {
    "?ⁿ(x),  ?([0; a₁, a₂, …]) = 2·Σ (−1)ᵏ⁺¹ · 2^−(a₁+…+aₖ)",
    "Cⁿ(x),  C(Σ aᵢ·3⁻ⁱ) = Σ (aᵢ/2)·2⁻ⁱ",
    "argmin |x − p/q|,  q ≤ n",
    "x ⊕ ⌊x/2⁹⁻ⁿ⌋",
    "x · (−1)^(Σ bᵢ),  ⌊2ⁿx⌋ = Σ bᵢ·2ⁱ",
    "1.5 · Σ |2ᵏx − ⌊2ᵏx⌉| / 2ᵏ,  k = 0 … n−1",
    "Σ 2⁻ᵏ·sin(3ᵏ·πx/2) / Σ 2⁻ᵏ,  k = 0 … n−1",
    "cos((2n+1)·arccos x)",
    "Lⁿ(x),  L(x) = 3.9·x(1 − x)",
    "Rⁿ(x),  R(b)ᵢ = bᵢ₊₁ ⊕ (bᵢ ∨ bᵢ₋₁)",
    "0.d₁d₂…dₙ ↦ 0.dₙ…d₂d₁",
    "Tⁿ(x),  T(2m) = m,  T(2m+1) = 6m+4",
};
#else
static const char *const EQUATION_LABELS[NUM_EQUATIONS] = {
    "?^n(x), ?([0;a1,a2,...]) = 2 sum (-1)^(k+1) 2^-(a1+...+ak)",
    "C^n(x), C(sum ai 3^-i) = sum (ai/2) 2^-i",
    "argmin |x - p/q|, q <= n",
    "x XOR floor(x/2^(9-n))",
    "x (-1)^(sum bi), floor(2^n x) = sum bi 2^i",
    "1.5 sum |2^k x - round(2^k x)| / 2^k, k = 0..n-1",
    "sum 2^-k sin(3^k pi x/2) / sum 2^-k, k = 0..n-1",
    "cos((2n+1) arccos x)",
    "L^n(x), L(x) = 3.9 x(1 - x)",
    "R^n(x), R(b)_i = b_(i+1) XOR (b_i OR b_(i-1))",
    "0.d1d2...dn -> 0.dn...d2d1",
    "T^n(x), T(2m) = m, T(2m+1) = 6m+4",
};
#endif

// Triangle fold of v >= 0 into [0, 1].
inline float fold01(float v)
{
    float m = std::fmod(v, 2.f);
    return m > 1.f ? 2.f - m : m;
}

// Minkowski's ?(x) from the continued fraction of x, extended past 1 as
// floor(v) + ?(frac(v)).
inline double minkowski1(double v)
{
    double whole = std::floor(v);
    double x = v - whole;
    int32_t sum = 0; // in units of 2^-26; smaller terms are lost in the float result
    int sign = 1;
    int exponent = 0;
    while (x > 1e-12)
    {
        double inv = 1.0 / x;
        double a = std::floor(inv); // at least 1, so the loop ends
        x = inv - a;
        if (exponent + a > 26.0)
            break;
        exponent += (int)a;
        sum += sign * (1 << (26 - exponent));
        sign = -sign;
    }
    return whole + 2.0 * sum / (1 << 26);
}

inline float minkowski(float v, int n)
{
    double y = v;
    for (int i = 0; i < n; i++)
        y = minkowski1(y);
    return (float)y;
}

// Cantor function: ternary digits 0/2 become binary 0/1; the first 1 ends it.
static const int CANTOR_DEPTH = 12;

inline float cantor1(float v)
{
    float whole = std::floor(v);
    float x = v - whole;
    float result = 0.f;
    float scale = 0.5f;
    for (int i = 0; i < CANTOR_DEPTH; i++)
    {
        x *= 3.f;
        if (x >= 2.f)
        {
            result += scale;
            x -= 2.f;
        }
        else if (x >= 1.f)
        {
            result += scale;
            break;
        }
        scale *= 0.5f;
    }
    return whole + result;
}

inline float cantor(float v, int n)
{
    for (int i = 0; i < n; i++)
        v = cantor1(v);
    return v;
}

// Snaps the fractional part to the nearest p/q with q <= n.
inline float farey(float v, int n)
{
    float whole = std::floor(v);
    float x = v - whole;
    float best = 0.f;
    float bestErr = 2.f;
    for (int q = 1; q <= n; q++)
    {
        float snapped = std::floor(x * q + 0.5f) / q;
        float err = std::fabs(snapped - x);
        if (err < bestErr)
        {
            bestErr = err;
            best = snapped;
        }
    }
    return whole + best;
}

// On the sample as a 15-bit integer; n = 8 is the Gray code x ^ (x >> 1).
inline float grayCode(float v, int n)
{
    const int32_t FULL = 32767;
    int32_t x = (int32_t)(fold01(v) * FULL + 0.5f);
    return (float)(x ^ (x >> (9 - n))) / FULL;
}

// Flips the sign when the binary digits of floor(2^n |x|) have odd parity.
inline float thueMorse(float v, int n)
{
    uint32_t m = (uint32_t)(v * (float)(1 << n));
    int parity = 0;
    while (m)
    {
        parity ^= 1;
        m &= m - 1;
    }
    return parity ? -v : v;
}

// Takagi (blancmange) function, scaled by 1.5 so its limit peaks at 1.
inline float takagi(float v, int n)
{
    float sum = 0.f;
    float scale = 1.f;
    for (int i = 0; i < n; i++)
    {
        float y = v * scale;
        sum += std::fabs(y - std::floor(y + 0.5f)) / scale;
        scale *= 2.f;
    }
    return sum * 1.5f;
}

// Weierstrass sum, divided by the sum of its amplitudes.
inline float weierstrass(float v, int n)
{
    float sum = 0.f;
    float norm = 0.f;
    float amp = 1.f;
    float freq = PI / 2.f;
    for (int i = 0; i < n; i++)
    {
        sum += amp * std::sin(freq * v);
        norm += amp;
        amp *= 0.5f;
        freq *= 3.f;
    }
    return sum / norm;
}

// Chebyshev polynomial of odd order (even orders map 0 to +/-1).
inline float chebyshev(float v, int n)
{
    float x = fold01(v);
    if (x <= 0.f)
        return 0.f; // cos(odd * pi/2) is ~1e-7 in float, not 0
    return std::cos((float)(2 * n + 1) * std::acos(x));
}

// Logistic map; r = 3.9 is in the chaotic region.
static const float LOGISTIC_R = 3.9f;

inline float logistic(float v, int n)
{
    float x = fold01(v);
    for (int i = 0; i < n; i++)
        x = LOGISTIC_R * x * (1.f - x);
    return x;
}

// Rule 30 on the sample's 15 bits, with empty cells beyond both edges.
inline float rule30(float v, int n)
{
    const uint32_t MASK = 0x7FFF;
    uint32_t m = (uint32_t)(fold01(v) * MASK + 0.5f);
    for (int i = 0; i < n; i++)
        m = ((m >> 1) ^ (m | (m << 1))) & MASK;
    return (float)m / MASK;
}

// Reverses the first n decimal digits: 0.4831 -> 0.1384 for n = 4. 1 counts
// as 0.99...9, and the result is scaled so that 1 maps to 1.
// Eight digits fit in 32 bits (64-bit division is slow on MetaModule).
inline float digitReversal(float v, int n)
{
    int32_t scale = 1;
    for (int i = 0; i < n; i++)
        scale *= 10;
    int32_t full = scale - 1;
    // Floats can land just below a decimal (0.29f < 0.29), so add a little
    // over half a float step (2^-24) before dropping the remaining digits.
    // The 0.5 cap keeps exact values such as 0.5 unchanged at n = 8.
    double scaled = fold01(v) * (double)scale;
    int32_t x = std::min((int32_t)(scaled + std::min(scaled * 6e-8, 0.5)), full);
    int32_t r = 0;
    for (int i = 0; i < n; i++)
    {
        r = r * 10 + x % 10;
        x /= 10;
    }
    return (float)((double)r / (double)full);
}

// Collatz steps on the sample scaled to an integer.
static const int32_t COLLATZ_SCALE = 4096;

inline float collatz(float v, int n)
{
    int32_t x = (int32_t)(fold01(v) * COLLATZ_SCALE + 0.5f);
    for (int i = 0; i < n; i++)
        x = (x & 1) ? 3 * x + 1 : x >> 1;
    return fold01((float)x / COLLATZ_SCALE);
}

// Keeps Thue-Morse's float-to-integer conversion in range.
static const float INPUT_LIMIT = 1000.f;

// NaN or infinite input gives 0; the output is always finite.
inline float apply(int eq, float u, int n)
{
    if (!std::isfinite(u))
        return 0.f;
    n = std::max(1, std::min(n, MAX_N));
    float v = std::min(std::fabs(u), INPUT_LIMIT);
    float y;
    switch (eq)
    {
    case MINKOWSKI: y = minkowski(v, n); break;
    case CANTOR: y = cantor(v, n); break;
    case FAREY: y = farey(v, n); break;
    case GRAY_CODE: y = grayCode(v, n); break;
    case THUE_MORSE: y = thueMorse(v, n); break;
    case TAKAGI: y = takagi(v, n); break;
    case WEIERSTRASS: y = weierstrass(v, n); break;
    case CHEBYSHEV: y = chebyshev(v, n); break;
    case LOGISTIC: y = logistic(v, n); break;
    case RULE_30: y = rule30(v, n); break;
    case DIGIT_REVERSAL: y = digitReversal(v, n); break;
    case COLLATZ: y = collatz(v, n); break;
    default: y = v; break;
    }
    return u < 0.f ? -y : y;
}

// f(g(x)); g < 0 means plain x.
inline float compose(int f, int g, float u, int n)
{
    return apply(f, g < 0 ? u : apply(g, u, n), n);
}

} // namespace matherizer
