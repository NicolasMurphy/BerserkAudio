// Tests for src/MatherizerEquations.hpp. See BUILDING.md for how to run them.

#include "MatherizerEquations.hpp"

#include <bitset>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>

using namespace matherizer;

static int failures = 0;
static long checks = 0;

#define CHECK(cond, ...)                         \
    do                                           \
    {                                            \
        checks++;                                \
        if (!(cond))                             \
        {                                        \
            if (++failures <= 25)                \
            {                                    \
                std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                std::printf(__VA_ARGS__);        \
                std::printf("\n");               \
            }                                    \
        }                                        \
    } while (0)

static bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

// --- Independent reference implementations, written from each formula ------

// Minkowski ?(x) by descending the Stern-Brocot tree: each step right adds
// the next binary digit.
static double refMinkowski(double v)
{
    double whole = std::floor(v), x = v - whole;
    double lp = 0, lq = 1, hp = 1, hq = 1, y = 0, step = 0.5;
    for (int i = 0; i < 60; i++)
    {
        double mp = lp + hp, mq = lq + hq, m = mp / mq;
        if (x == m)
            return whole + y + step;
        if (x < m)
            hp = mp, hq = mq;
        else
            lp = mp, lq = mq, y += step;
        step *= 0.5;
    }
    return whole + y;
}

// Cantor function by self-similarity: each outer third is a half-height copy
// of the whole, and the middle third is flat.
static double refCantor(double v)
{
    double whole = std::floor(v), x = v - whole, y = 0, scale = 1;
    for (int i = 0; i < 40; i++)
    {
        scale *= 0.5;
        if (x < 1.0 / 3)
            x = 3 * x;
        else if (x > 2.0 / 3)
            x = 3 * x - 2, y += scale;
        else
            return whole + y + scale;
    }
    return whole + y;
}

// Nearest p/q with q <= n, ties to the smaller q.
static double refFarey(double v, int n)
{
    double whole = std::floor(v), x = v - whole, best = 0, bestErr = 2;
    for (int q = 1; q <= n; q++)
        for (int p = 0; p <= q; p++)
            if (std::fabs(x - (double)p / q) < bestErr)
                bestErr = std::fabs(x - (double)p / q), best = (double)p / q;
    return whole + best;
}

// Rule 30 cell by cell: new = rule bit indexed by (left, self, right).
static uint32_t refRule30(uint32_t m, int n)
{
    for (int g = 0; g < n; g++)
    {
        uint32_t next = 0;
        for (int i = 0; i < 15; i++)
        {
            int left = i < 14 ? (m >> (i + 1)) & 1 : 0;
            int self = (m >> i) & 1;
            int right = i > 0 ? (m >> (i - 1)) & 1 : 0;
            next |= (uint32_t)((30 >> (left * 4 + self * 2 + right)) & 1) << i;
        }
        m = next;
    }
    return m;
}

// Chebyshev T_m (m >= 1) by the recurrence T_(k+1) = 2x T_k - T_(k-1).
static double refChebyshev(double x, int m)
{
    double a = 1, b = x;
    for (int k = 1; k < m; k++)
    {
        double c = 2 * x * b - a;
        a = b, b = c;
    }
    return b;
}

// Digit reversal of k / 10^n, by reversing k's n digits as text.
static double refDigitReversal(int k, int n)
{
    char digits[16];
    std::snprintf(digits, sizeof digits, "%0*d", n, k);
    std::string reversed(digits);
    reversed.assign(reversed.rbegin(), reversed.rend());
    return std::stod(reversed) / (std::pow(10.0, n) - 1);
}

int main()
{
    // --- Known values ---------------------------------------------------
    CHECK(near(minkowski(0.5f, 1), 0.5, 1e-6), "?(1/2)");
    CHECK(near(minkowski(1.f / 3, 1), 0.25, 1e-6), "?(1/3)");
    CHECK(near(minkowski(2.f / 3, 1), 0.75, 1e-6), "?(2/3)");
    CHECK(near(minkowski(0.25f, 2), 1.0 / 128, 1e-7), "?(?(1/4)) = ?(1/8)");
    CHECK(near(minkowski(1.f / 3, 3), 1.0 / 128, 1e-7), "?(?(?(1/3))) = ?(?(1/4))");
    CHECK(near(minkowski(1.25f, 1), 1.125, 1e-6), "?(1.25)");
    CHECK(near(cantor(0.25f, 1), 1.0 / 3, 1e-3), "C(1/4)");
    CHECK(near(cantor(0.4f, 1), 0.5, 1e-6), "C is flat on the middle third");
    CHECK(near(cantor(0.5f, 8), 0.5, 1e-6), "1/2 is a fixed point of C");
    CHECK(near(cantor(0.8f, 1), 0.75, 1e-6), "C(0.8)");
    CHECK(near(cantor(0.8f, 2), 2.0 / 3, 1e-3), "C(C(0.8)) = C(3/4)");
    CHECK(near(cantor(1.4f, 1), 1.5, 1e-6), "C keeps the integer part");
    CHECK(near(farey(0.3f, 1), 0, 1e-6), "Farey n=1");
    CHECK(near(farey(0.3f, 3), 1.0 / 3, 1e-6), "Farey n=3");
    CHECK(near(farey(0.3f, 8), 2.0 / 7, 1e-6), "Farey n=8");
    CHECK(near(farey(1.45f, 2), 1.5, 1e-6), "Farey keeps the integer part");
    CHECK(near(grayCode(1.f, 8), (32767 ^ (32767 >> 1)) / 32767.0, 1e-6), "n=8 is the Gray code");
    CHECK(near(grayCode(1.f, 1), (32767 ^ (32767 >> 8)) / 32767.0, 1e-6), "n=1 shifts by 8");
    CHECK(near(thueMorse(0.6f, 1), -0.6, 1e-6), "Thue-Morse: 1 has odd parity");
    CHECK(near(thueMorse(0.75f, 2), 0.75, 1e-6), "Thue-Morse: 3 = 11b, even");
    CHECK(near(takagi(0.25f, 1), 0.375, 1e-6), "Takagi n=1");
    CHECK(near(takagi(1.f / 3, 8), 1.0, 0.01), "Takagi(1/3) approaches 1");
    CHECK(near(weierstrass(1.f, 1), 1.0, 1e-6), "Weierstrass n=1 at 1");
    CHECK(near(weierstrass(1.f, 2), 1.0 / 3, 1e-6), "Weierstrass n=2 at 1: (1 - 1/2) / 1.5");
    CHECK(near(weierstrass(0.5f, 1), std::sqrt(0.5), 1e-6), "Weierstrass n=1 at 1/2");
    CHECK(near(chebyshev(0.5f, 1), -1.0, 1e-5), "T3(1/2)");
    CHECK(near(chebyshev(1.f, 8), 1.0, 1e-5), "T17(1)");
    CHECK(near(logistic(0.5f, 1), 0.975, 1e-6), "L(1/2)");
    CHECK(near(logistic(0.5f, 2), 3.9 * 0.975 * 0.025, 1e-6), "L(L(1/2))");
    CHECK(near(rule30(128.f / 32767, 1), 448.0 / 32767, 1e-7), "Rule 30: one cell -> three");
    CHECK(rule30(0.f, 8) == 0.f, "Rule 30: an empty row stays empty");
    CHECK(near(digitReversal(0.4831f, 4), 1384.0 / 9999, 1e-7), "0.4831 -> 0.1384");
    CHECK(near(digitReversal(0.0483f, 4), 3840.0 / 9999, 1e-7), "0.0483 -> 0.3840");
    CHECK(near(digitReversal(0.75f, 4), 57.0 / 9999, 1e-7), "0.7500 -> 0.0057");
    CHECK(near(digitReversal(0.9f, 4), 9.0 / 9999, 1e-7), "0.9000 -> 0.0009");
    CHECK(near(digitReversal(0.29f, 2), 92.0 / 99, 1e-7), "0.29f is just below 0.29");
    CHECK(near(digitReversal(0.5f, 8), 5.0 / 99999999, 1e-9), "0.50000000 -> 0.00000005");
    CHECK(near(digitReversal(1.25f, 2), 57.0 / 99, 1e-7), "1.25 folds to 0.75");
    for (int n = 1; n <= MAX_N; n++)
        CHECK(digitReversal(1.f, n) == 1.f, "Digit reversal n=%d at 1", n);
    CHECK(near(collatz(3.f / 4096, 1), 10.0 / 4096, 1e-7), "T(3) = 10");
    CHECK(near(collatz(3.f / 4096, 3), 16.0 / 4096, 1e-7), "T(T(T(3))) = 16");

    // f(g(x)): g runs first, both use n, and f sees g's sign.
    CHECK(near(compose(LOGISTIC, -1, 0.25f, 1), 0.73125, 1e-6), "L(1/4), g = x");
    CHECK(near(compose(LOGISTIC, TAKAGI, 0.25f, 1), 0.9140625, 1e-6), "L(Takagi(1/4)) = L(0.375)");
    CHECK(near(compose(TAKAGI, LOGISTIC, 0.25f, 1), 0.403125, 1e-6), "Takagi(L(1/4)) = Takagi(0.73125)");
    CHECK(near(compose(LOGISTIC, WEIERSTRASS, 1.f, 2), 0.4506667, 1e-5), "n=2 for both: L(L(1/3))");
    CHECK(near(compose(TAKAGI, THUE_MORSE, 0.6f, 1), -0.6, 1e-6), "Takagi(-0.6)");

    // --- Each equation against its reference ----------------------------
    std::mt19937 rng(12345); // the same inputs every run
    for (int i = 0; i < 20000; i++)
    {
        float v = (float)(2.5 * rng() / 4294967296.0);
        CHECK(near(minkowski(v, 1), refMinkowski(v), 1e-6), "Minkowski at %g", v);
        CHECK(near(cantor(v, 1), refCantor(v), 1e-3), "Cantor at %g", v);
        // Past n=1, check repeated single steps: both curves are steep enough
        // to magnify the small differences from the references.
        double minkowskiSteps = v;
        float cantorSteps = v;
        for (int n = 1; n <= MAX_N; n++)
        {
            minkowskiSteps = minkowski1(minkowskiSteps);
            cantorSteps = cantor1(cantorSteps);
            CHECK(near(minkowski(v, n), minkowskiSteps, 1e-6), "Minkowski n=%d at %g", n, v);
            CHECK(near(cantor(v, n), cantorSteps, 1e-6), "Cantor n=%d at %g", n, v);

            CHECK(near(farey(v, n), refFarey(v, n), 1e-6), "Farey n=%d at %g", n, v);

            float u = fold01(v);
            int32_t gi = (int32_t)(u * 32767 + 0.5f);
            CHECK(near(grayCode(v, n), (gi ^ (int32_t)std::floor(gi / std::pow(2.0, 9 - n))) / 32767.0, 1e-6),
                  "Gray n=%d at %g", n, v);

            int bits = (int)std::bitset<32>((unsigned long)std::floor(std::ldexp((double)v, n))).count();
            CHECK(near(thueMorse(v, n), bits % 2 ? -v : v, 1e-6), "Thue-Morse n=%d at %g", n, v);

            double t = 0, w = 0, norm = 0;
            for (int k = 0; k < n; k++)
            {
                double y = std::ldexp((double)v, k);
                t += std::fabs(y - std::round(y)) / std::ldexp(1.0, k);
                w += std::pow(2.0, -k) * std::sin(std::pow(3.0, k) * M_PI * v / 2);
                norm += std::pow(2.0, -k);
            }
            CHECK(near(takagi(v, n), 1.5 * t, 1e-5), "Takagi n=%d at %g", n, v);
            CHECK(near(weierstrass(v, n), w / norm, 1e-4), "Weierstrass n=%d at %g", n, v);
            CHECK(near(chebyshev(v, n), refChebyshev(u, 2 * n + 1), 1e-4), "Chebyshev n=%d at %g", n, v);

            double l = u;
            for (int k = 0; k < n; k++)
                l = 3.9 * l * (1 - l);
            CHECK(near(logistic(v, n), l, 1e-3), "Logistic n=%d at %g", n, v);

            int64_t c = (int64_t)(u * 4096 + 0.5f);
            for (int k = 0; k < n; k++)
                c = c % 2 == 0 ? c / 2 : 6 * (c / 2) + 4; // T(2m) = m, T(2m+1) = 6m+4
            CHECK(near(collatz(v, n), fold01((float)c / 4096), 1e-6), "Collatz n=%d at %g", n, v);
        }
    }
    // Digit reversal, on decimals a float can tell apart: up to 7 digits, so
    // n=8 stays below 0.1. Later digits are dropped, not rounded (checked
    // where a float has room for one more).
    for (int n = 1; n <= MAX_N; n++)
    {
        double scale = std::pow(10.0, n);
        for (int i = 0; i < 20000; i++)
        {
            int k = (int)(rng() % (uint32_t)std::min(scale, 1e7));
            double expected = refDigitReversal(k, n);
            CHECK(near(digitReversal((float)(k / scale), n), expected, 1e-7), "Digit reversal n=%d of %d", n, k);
            if (n <= 6)
                CHECK(near(digitReversal((float)((k + 0.5) / scale), n), expected, 1e-7), "Digit reversal n=%d of %d.5", n, k);
        }
    }
    // Rule 30, every 15-bit row
    for (uint32_t m = 0; m < 32768; m++)
        for (int n = 1; n <= MAX_N; n++)
            CHECK(std::lround(rule30(m / 32767.f, n) * 32767) == (long)refRule30(m, n), "Rule 30 n=%d row %u", n, m);

    // --- Labels belong to the right equations --------------------------
#ifndef METAMODULE
    const char *tokens[NUM_EQUATIONS] = {"?ⁿ", "3⁻ⁱ", "argmin", "2⁹⁻ⁿ", "(−1)^", "⌊2ᵏx⌉", "sin", "arccos", "3.9", "bᵢ₊₁", "0.d₁", "6m+4"};
#else
    const char *tokens[NUM_EQUATIONS] = {"?^n", "3^-i", "argmin", "2^(9-n)", "(-1)^", "round", "sin", "arccos", "3.9", "b_(i+1)", "0.d1", "6m+4"};
    for (int eq = 0; eq < NUM_EQUATIONS; eq++)
        for (const char *c = EQUATION_LABELS[eq]; *c; c++)
            CHECK((unsigned char)*c < 128, "MetaModule label %d is not ASCII", eq);
#endif
    for (int eq = 0; eq < NUM_EQUATIONS; eq++)
        CHECK(std::strstr(EQUATION_LABELS[eq], tokens[eq]) != nullptr, "label %d is \"%s\"", eq, EQUATION_LABELS[eq]);

    // ...and apply() runs the equation each label names (same order as tokens).
    float (*const functions[NUM_EQUATIONS])(float, int) = {
        minkowski, cantor, farey, grayCode, thueMorse, takagi,
        weierstrass, chebyshev, logistic, rule30, digitReversal, collatz};
    for (int eq = 0; eq < NUM_EQUATIONS; eq++)
        for (int n = 1; n <= MAX_N; n++)
            for (int i = 1; i <= 300; i++)
            {
                float v = i * 0.01f;
                CHECK(apply(eq, v, n) == functions[eq](v, n), "apply() runs the wrong equation: %d, n=%d at %g", eq, n, v);
            }

    // --- Every f(g(x)) at every n: finite, odd, 0 -> 0, bounded ---------
    for (int f = 0; f < NUM_EQUATIONS; f++)
        for (int g = -1; g < NUM_EQUATIONS; g++)
            for (int n = 1; n <= MAX_N; n++)
            {
                CHECK(compose(f, g, 0.f, n) == 0.f, "f=%d g=%d n=%d: 0 -> %g", f, g, n, compose(f, g, 0.f, n));
                for (int i = 1; i <= 3000; i++)
                {
                    float u = i * (3.f / 3000); // up to 15 V
                    float y = compose(f, g, u, n);
                    CHECK(std::isfinite(y) && std::fabs(y) <= 4.f, "f=%d g=%d n=%d at %g: %g", f, g, n, u, y);
                    CHECK(compose(f, g, -u, n) == -y, "f=%d g=%d n=%d: not odd at %g", f, g, n, u);
                }
                const float hostile[] = {NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 3e9f, 1e-40f};
                for (float b : hostile)
                {
                    float y = compose(f, g, b, n);
                    CHECK(std::isfinite(y), "f=%d g=%d n=%d: %g -> %g", f, g, n, b, y);
                    if (!std::isfinite(b))
                        CHECK(y == 0.f, "f=%d g=%d n=%d: %g should give 0", f, g, n, b);
                }
            }

    std::printf("%ld checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
