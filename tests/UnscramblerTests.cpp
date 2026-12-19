// Tests for src/UnscramblerEngine.hpp. See BUILDING.md for how to run them.

#include "UnscramblerEngine.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <random>
#include <vector>

using namespace unscrambler;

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

typedef std::vector<float> Vec;

static Scratch &scratch()
{
    static std::unique_ptr<Scratch> s(new Scratch);
    return *s;
}

static Vec sorted(Vec v)
{
    std::sort(v.begin(), v.end());
    return v;
}

static Vec run(int algorithm, float order, const Vec &in)
{
    Vec out(in.size());
    partialSort(algorithm, order, in.data(), out.data(), (int)in.size(), scratch());
    return out;
}

static Vec randomWindow(std::mt19937 &rng, int n, bool ties)
{
    std::uniform_real_distribution<float> d(-5.f, 5.f);
    Vec v(n);
    for (float &x : v)
        x = ties ? std::floor(d(rng)) : d(rng);
    return v;
}

// --- Naive reference versions, straight from each algorithm's definition ---

static Vec refInsertion(Vec v, int k)
{
    for (int i = 1; i < k; i++)
        for (int j = i; j > 0 && v[j] < v[j - 1]; j--)
            std::swap(v[j], v[j - 1]);
    return v;
}

static Vec refBubble(Vec v, int passes)
{
    for (int p = 0; p < passes; p++)
        for (int i = 0; i + 1 < (int)v.size(); i++)
            if (v[i + 1] < v[i])
                std::swap(v[i], v[i + 1]);
    return v;
}

// An even split into 2^left runs, each sorted.
static Vec refMerge(Vec v, int left)
{
    int n = (int)v.size(), parts = 1 << left;
    for (int p = 0; p < parts; p++)
        std::sort(v.begin() + n * p / parts, v.begin() + n * (p + 1) / parts);
    return v;
}

static void testEveryAlgorithm()
{
    std::mt19937 rng(1);
    const int sizes[] = {1, 2, 3, 4, 5, 7, 8, 16, 31, 48, 100, 183, 256, 257, 1000, 2048};
    for (int a = 0; a < NUM_ALGORITHMS; a++)
        for (int n : sizes)
            for (int ties = 0; ties < 2; ties++)
            {
                Vec in = randomWindow(rng, n, ties);
                Vec goal = sorted(in);
                CHECK(run(a, 0.f, in) == in, "%s n=%d changes the input at order 0", ALGORITHM_LABELS[a], n);
                CHECK(run(a, 1.f, in) == goal, "%s n=%d isn't sorted at order 1", ALGORITHM_LABELS[a], n);
                // The algorithm itself has to finish the job: order 1 takes a
                // shortcut, the value just below it doesn't.
                CHECK(run(a, std::nextafter(1.f, 0.f), in) == goal, "%s n=%d doesn't finish", ALGORITHM_LABELS[a], n);
                for (int i = 1; i < 40; i++)
                    CHECK(sorted(run(a, i / 40.f, in)) == goal, "%s n=%d order %d/40 changes the samples",
                          ALGORITHM_LABELS[a], n, i);
            }
}

static void testAgainstReferences()
{
    std::mt19937 rng(2);
    for (int trial = 0; trial < 60; trial++)
    {
        int n = 2 + (int)(rng() % 90);
        Vec in = randomWindow(rng, n, trial % 2);
        for (int k = 1; k < n; k++)
        {
            CHECK(run(INSERTION, (float)k / n, in) == refInsertion(in, k), "insertion n=%d k=%d", n, k);
        }
        int needed = 0;
        while (refBubble(in, needed) != sorted(in))
            needed++;
        for (int k = 1; k < needed; k++)
            CHECK(run(BUBBLE, (float)k / needed, in) == refBubble(in, k), "bubble n=%d pass %d of %d", n, k, needed);
        int passes = ceilLog2(n);
        for (int p = 1; p < passes; p++)
            CHECK(run(MERGE, (float)p / passes, in) == refMerge(in, passes - p), "merge n=%d pass %d", n, p);
    }
}

// What each intermediate state is supposed to look like.
static void testStructure()
{
    std::mt19937 rng(3);
    const int n = 256;
    Vec in = randomWindow(rng, n, false);
    Vec goal = sorted(in);

    // Bitonic: after p stages, every run of 2^p is sorted. A run rises if its
    // number has an even count of zeros (out of 8 - p binary digits), which
    // puts the directions in Thue-Morse order.
    const int comparisons = n / 2 * (8 * 9 / 2);
    for (int p = 1; p < 8; p++)
    {
        Vec v = run(BITONIC, (float)(n / 2 * (p * (p + 1) / 2)) / comparisons, in);
        int length = 1 << p;
        for (int block = 0; block < n / length; block++)
        {
            bool up = true;
            for (int bit = 0; bit < 8 - p; bit++)
                up ^= !((block >> bit) & 1);
            for (int i = block * length + 1; i < (block + 1) * length; i++)
                CHECK((v[i - 1] < v[i]) == up, "bitonic stage %d block %d", p, block);
        }
    }
    // Quick: after p levels, everything in a block is below the next block.
    for (int p = 1; p < 8; p++)
    {
        Vec v = run(QUICK, p / 8.f, in);
        int size = n >> p;
        for (int block = 0; block < (1 << p); block++)
            CHECK(sorted(Vec(v.begin() + block * size, v.begin() + (block + 1) * size)) ==
                      Vec(goal.begin() + block * size, goal.begin() + (block + 1) * size),
                  "quick level %d block %d", p, block);
    }
    // Radix: one digit from the end, two sorted halves are shuffled together.
    Vec v = run(RADIX, 7 / 8.f, in);
    Vec low, high;
    for (float x : v)
        (x < goal[n / 2] ? low : high).push_back(x);
    CHECK(low == sorted(low) && high == sorted(high), "radix before the last digit");
    CHECK(v != goal, "radix finishes early");
    // Heap: once built, every parent is at least as high as its children.
    v = run(HEAP, (n / 2) / (float)(n / 2 + n - 1), in);
    for (int i = 1; i < n; i++)
        CHECK(v[(i - 1) / 2] >= v[i], "heap order at %d", i);
}

// Bitonic splits in half at every level, so its runs are found the same way.
static void bitonicRuns(int lo, int n, int depth, std::vector<int> &starts)
{
    if (depth == 0 || n < 2)
        starts.push_back(lo);
    else
    {
        bitonicRuns(lo, n / 2, depth - 1, starts);
        bitonicRuns(lo + n / 2, n - n / 2, depth - 1, starts);
    }
}

static void testSnapping()
{
    std::mt19937 rng(8);
    // The end of a pass is a real landmark at every length.
    for (int n = 2; n < 420; n++)
    {
        Vec in = randomWindow(rng, n, false), goal = sorted(in);
        int passes = ceilLog2(n);
        for (int left = 0; left <= passes; left++)
        {
            CHECK(run(MERGE, passEnd(MERGE, passes - left, n), in) == refMerge(in, left), "merge n=%d, %d left", n, left);
            int parts = 1 << left;
            Vec v = run(QUICK, passEnd(QUICK, left, n), in);
            for (int p = 0; p < parts && left < passes; p++)
                CHECK(sorted(Vec(v.begin() + n * p / parts, v.begin() + n * (p + 1) / parts)) ==
                          Vec(goal.begin() + n * p / parts, goal.begin() + n * (p + 1) / parts),
                      "quick n=%d pass %d block %d", n, left, p);
            std::vector<int> starts;
            bitonicRuns(0, n, left, starts);
            starts.push_back(n);
            v = run(BITONIC, passEnd(BITONIC, passes - left, n), in);
            for (size_t r = 0; left < passes && r + 1 < starts.size(); r++)
            {
                Vec piece(v.begin() + starts[r], v.begin() + starts[r + 1]), back(piece.rbegin(), piece.rend());
                CHECK(piece == sorted(piece) || back == sorted(piece), "bitonic n=%d, %d left, run %d", n, left, (int)r);
            }
        }
    }
    // Evenly spaced steps, and the ends of the knob are the ends of the sort.
    for (int step = 0; step <= 8; step++)
        CHECK(OrderKnob().read(step / 8.f, true, MERGE, 256) == step / 8.f, "step %d", step);
    CHECK(OrderKnob().read(0.3f, true, BUBBLE, 256) == curveOrder(BUBBLE, 0.3f), "Bubble has no passes");
    // Noise on a boundary doesn't flicker. A real move gets through.
    OrderKnob k;
    float first = k.read(0.8125f, true, MERGE, 256);
    std::uniform_real_distribution<float> noise(-0.005f, 0.005f);
    for (int i = 0; i < 1000; i++)
        CHECK(k.read(0.8125f + noise(rng), true, MERGE, 256) == first, "snap flickers");
    CHECK(k.read(0.75f, true, MERGE, 256) == 0.75f && k.read(0.875f, true, MERGE, 256) == 0.875f, "snap sticks");
    // Windows of 256 and 257 need 8 and 9 passes. Both stop equally far from
    // the end, wherever the knob is.
    for (int i = 1; i < 100; i++)
    {
        OrderKnob both;
        int left[2];
        for (int j = 0; j < 6; j++)
        {
            int n = 256 + j % 2;
            left[j % 2] = ceilLog2(n) - (int)(both.read(i / 100.f, true, MERGE, n) * ceilLog2(n) + 0.5f);
            CHECK(j == 0 || left[0] == left[1] || j == 1, "knob %d%%: %d and %d left", i, left[0], left[1]);
        }
    }
    // Live: one pass from the end is an octave up at any pitch, so the
    // fundamental nearly disappears.
    std::uniform_real_distribution<float> loud(-5.f, 5.f);
    for (float period : {183.47f, 245.2f, 256.4f, 259.5f, 367.1f})
    {
        std::unique_ptr<WindowSorter> w(new WindowSorter);
        w->reset();
        double re[3] = {}, im[3] = {};
        for (int i = 0; i < 100000; i++)
        {
            float y = w->process(loud(rng), period, 0.86f, true, MERGE, scratch());
            for (int h = 1; h < 3; h++)
            {
                re[h] += y * std::cos(6.283185307179586 * h * i / period);
                im[h] += y * std::sin(6.283185307179586 * h * i / period);
            }
        }
        double h1 = std::sqrt(re[1] * re[1] + im[1] * im[1]) / 50000, h2 = std::sqrt(re[2] * re[2] + im[2] * im[2]) / 50000;
        CHECK(h1 < 0.1 && h2 > 2.5, "period %g: harmonics 1 and 2 are %.2f and %.2f V", period, h1, h2);
    }
}

static void testCurves()
{
    for (int a = 0; a < NUM_ALGORITHMS; a++)
    {
        CHECK(curveOrder(a, 0.f) == 0.f && curveOrder(a, 1.f) == 1.f, "%s curve ends", ALGORITHM_LABELS[a]);
        CHECK(curveOrder(a, -1.f) == 0.f && curveOrder(a, 5.f) == 1.f, "%s curve limits", ALGORITHM_LABELS[a]);
        CHECK(curveOrder(a, std::numeric_limits<float>::quiet_NaN()) == 0.f, "%s curve of NaN", ALGORITHM_LABELS[a]);
        for (int i = 1; i <= 100; i++)
            CHECK(curveOrder(a, i / 100.f) > curveOrder(a, (i - 1) / 100.f), "%s curve at %d", ALGORITHM_LABELS[a], i);
    }
}

static void testBadSamples()
{
    Vec in = {1.f, std::numeric_limits<float>::quiet_NaN(), -2.f, std::numeric_limits<float>::infinity(), 3.f,
              -std::numeric_limits<float>::infinity(), 0.5f};
    for (int a = 0; a < NUM_ALGORITHMS; a++)
        for (float order : {0.f, 0.3f, 0.7f, 1.f, 2.f, -1.f})
            for (float x : run(a, order, in))
                CHECK(std::isfinite(x), "%s passes on a non-finite sample", ALGORITHM_LABELS[a]);
}

static void testDecks()
{
    float ramp[DECK_SIZE], deck[DECK_SIZE];
    fillDeck(POWERS, ramp);
    Vec goal = sorted(Vec(ramp, ramp + DECK_SIZE));
    for (int d = 0; d < NUM_DECKS; d++)
    {
        fillDeck(d, deck);
        Vec v(deck, deck + DECK_SIZE);
        if (d != SINE)
            CHECK(sorted(v) == goal, "deck %d isn't the 256 even steps", d);
        double sum = 0;
        for (float x : v)
        {
            sum += x;
            CHECK(std::fabs(x) <= 1.f, "deck %d exceeds 1", d);
        }
        CHECK(std::fabs(sum) < 1e-3, "deck %d has DC", d);
    }
}

static void testWindowSorter()
{
    std::mt19937 rng(4);
    // Order 0 is the input, delayed, at any steady pitch.
    for (float period : {2.f, 7.3f, 48.f, 100.5f, 183.47f, 1467.9f})
    {
        std::unique_ptr<WindowSorter> w(new WindowSorter);
        w->reset();
        Vec in = randomWindow(rng, 20000, false), out;
        for (float x : in)
            out.push_back(w->process(x, period, 0.f, false, MERGE, scratch()));
        // The delay is the first window, and one more sample. It can grow by a
        // sample the first time a longer window comes round, so compare after
        // finding it.
        int start = 6000, delay = -1;
        for (int d = 0; d <= 2 * (int)period + 3 && delay < 0; d++)
            if (out[start] == in[start - d] && out[start + 1] == in[start + 1 - d])
                delay = d;
        CHECK(delay >= 0, "period %g: no matching delay", period);
        int wrong = 0;
        for (int i = start; delay >= 0 && i < (int)in.size(); i++)
            wrong += std::fabs(out[i] - in[i - delay]) > 1e-4f;
        CHECK(wrong == 0, "period %g: %d samples differ at order 0", period, wrong);
    }
    // Vibrato at order 0 doesn't click once the delay has settled.
    {
        std::unique_ptr<WindowSorter> v(new WindowSorter);
        v->reset();
        float last = 0, worst = 0;
        for (int i = 0; i < 96000; i++)
        {
            float period = 183.47f * std::pow(2.f, 0.3f * std::sin(i * 0.0008f));
            float y = v->process(5 * std::sin(i * 0.02f), period, 0.f, false, MERGE, scratch());
            if (i > 16000)
                worst = std::max(worst, std::fabs(y - last));
            last = y;
        }
        CHECK(worst < 0.11f, "vibrato steps by %g V, the input by 0.1 V", worst);
    }
    // Pitch jumping around never reads outside the window or misbehaves.
    std::unique_ptr<WindowSorter> w(new WindowSorter);
    w->reset();
    std::uniform_real_distribution<float> octave(0.f, 14.f), unit(0.f, 1.f);
    float period = 100, order = 0;
    int algorithm = 0;
    for (int i = 0; i < 300000; i++)
    {
        if (i % 97 == 0)
            period = std::pow(2.f, octave(rng)), order = unit(rng), algorithm = rng() % NUM_ALGORITHMS;
        float y = w->process(unit(rng) * 10 - 5, period, order, false, algorithm, scratch());
        CHECK(std::isfinite(y) && std::fabs(y) <= 5.f, "window output %g, input within 5", y);
    }
}

// How much of `y` isn't at a multiple of `cycles` per sample, in dB.
static double inharmonic(const Vec &y, double cycles)
{
    const double TAU = 6.283185307179586;
    int n = (int)y.size();
    double total = 0, tonal = 0, norm = 0;
    Vec w(n);
    for (int i = 0; i < n; i++)
    {
        double window = 0.5 - 0.5 * std::cos(TAU * i / n);
        w[i] = (float)(y[i] * window);
        total += (double)w[i] * w[i];
        norm += window * window;
    }
    for (int h = 1; h * cycles < 0.5; h++)
    {
        double re = 0, im = 0;
        for (int i = 0; i < n; i++)
        {
            re += w[i] * std::cos(TAU * h * cycles * i);
            im += w[i] * std::sin(TAU * h * cycles * i);
        }
        double amplitude = std::sqrt(re * re + im * im) * 2 / (0.5 * n);
        tonal += amplitude * amplitude / 2 * norm;
    }
    return 10 * std::log10(std::max(1e-9, (total - tonal) / total));
}

// Frequency from upward zero crossings, in cycles per sample.
static double measurePitch(const Vec &y)
{
    double first = -1, last = -1;
    int count = 0;
    for (size_t i = 1; i < y.size(); i++)
        if (y[i - 1] < 0 && y[i] >= 0)
        {
            last = i - y[i] / (y[i] - y[i - 1]);
            if (first < 0)
                first = last;
            else
                count++;
        }
    return count / (last - first);
}

static void testSortedPitch()
{
    std::mt19937 rng(6);
    std::uniform_real_distribution<float> noise(-5.f, 5.f);
    for (float period : {45.87f, 100.5f, 183.47f, 733.9f})
    {
        std::unique_ptr<WindowSorter> w(new WindowSorter);
        w->reset();
        Vec y;
        for (int i = 0; i < 100000; i++)
        {
            float out = w->process(noise(rng), period, 1.f, false, MERGE, scratch());
            if (i > 4000)
                y.push_back(out);
        }
        double cents = 1200 * std::log2(measurePitch(y) * period);
        CHECK(std::fabs(cents) < 2, "sorted noise at period %g is %g cents off", period, cents);
    }
    // Every window of this holds the same values, so all that's left to be
    // inharmonic is the edges missing their true time. Without the correction
    // it is about -23 dB.
    const float period = 183.47f;
    std::unique_ptr<WindowSorter> w(new WindowSorter);
    w->reset();
    Vec y;
    for (int i = 0; i < 40000; i++)
    {
        float out = w->process(std::fmod(i * 0.618034f, 1.f) * 10 - 5, period, 1.f, false, MERGE, scratch());
        if (i >= 4000)
            y.push_back(out);
    }
    // The same, but every window starts and ends on the value that belongs
    // there. Its edges still need correcting, because the rest has moved.
    w->reset();
    Vec z;
    double edge = 0;
    int length = 0, at = 0;
    for (int i = 0; i < 40000; i++)
    {
        if (at == length)
        {
            length = (int)std::ceil((std::floor(edge + 1e-9) + 1) * period) - (int)std::ceil(std::floor(edge + 1e-9) * period);
            edge += 1, at = 0;
        }
        float x = at == 0 ? -5.f : at == length - 1 ? 5.f : std::fmod(at * 0.618034f, 1.f) * 9.9f - 4.95f;
        at++;
        float out = w->process(x, period, 1.f, false, MERGE, scratch());
        if (i >= 4000)
            z.push_back(out);
    }
    double pinned = inharmonic(z, 1.0 / period);
    CHECK(pinned < -30, "pinned edges aren't corrected: %g dB inharmonic", pinned);
    double db = inharmonic(y, 1.0 / period);
    CHECK(db < -33, "edges aren't corrected: %g dB inharmonic", db);
    if (std::getenv("VERBOSE"))
        std::printf("edges: %.1f dB inharmonic\n", db);
}

// Samples until `w` plays back a marker sent in now.
static int delayOf(WindowSorter &w, float period)
{
    for (int i = 0; i < 40000; i++)
        if (std::fabs(w.process(i == 0 ? 5.f : 0.f, period, 0.f, false, MERGE, scratch())) > 2.5f)
            return i;
    return -1;
}

static void testDelay()
{
    // Every voice is equally late, however its first window was staggered.
    for (int c = 0; c < 16; c++)
    {
        std::unique_ptr<WindowSorter> w(new WindowSorter);
        w->reset(c / 16.f);
        for (int i = 0; i < 5000; i++)
            w->process(0.f, 183.47f, 0.f, false, MERGE, scratch());
        int delay = delayOf(*w, 183.47f);
        CHECK(delay == 185, "voice %d is %d samples late, not 185", c, delay);
    }
    // The stagger does put the sorts on different samples: the first windows
    // end at different times.
    int firstSound[2];
    for (int c = 0; c < 2; c++)
    {
        std::unique_ptr<WindowSorter> w(new WindowSorter);
        w->reset(c * 0.5f);
        firstSound[c] = -1;
        for (int i = 0; i < 1000 && firstSound[c] < 0; i++)
            if (w->process(1.f, 200.f, 0.f, false, MERGE, scratch()) != 0.f)
                firstSound[c] = i;
    }
    CHECK(firstSound[0] - firstSound[1] == 100, "stagger: %d and %d", firstSound[0], firstSound[1]);
    // A jump up from a very long window is heard within a few new cycles.
    for (int at = 0; at < 2000; at += 250)
    {
        std::unique_ptr<WindowSorter> w(new WindowSorter);
        w->reset();
        for (int i = 0; i < 8000 + at; i++)
            w->process(0.f, 2000.f, 0.f, false, MERGE, scratch());
        // What was in the long window is dropped. What comes after isn't.
        for (int i = 0; i < 300; i++)
            w->process(0.f, 100.f, 0.f, false, MERGE, scratch());
        int delay = delayOf(*w, 100.f);
        CHECK(delay >= 0 && delay <= 201, "after a jump up at %d the delay is %d samples", at, delay);
    }
    // A drop in pitch keeps sounding while the first long window fills.
    std::unique_ptr<WindowSorter> w(new WindowSorter);
    w->reset();
    for (int i = 0; i < 2000; i++)
        w->process(std::fmod(i * 0.618034f, 1.f) - 0.5f, 100.f, 1.f, false, MERGE, scratch());
    float low = 1, high = -1;
    for (int i = 0; i < 1900; i++)
    {
        float y = w->process(std::fmod(i * 0.618034f, 1.f) - 0.5f, 2000.f, 1.f, false, MERGE, scratch());
        if (i > 1000)
            low = std::min(low, y), high = std::max(high, y);
    }
    CHECK(high - low > 0.8f, "silent after a drop in pitch");
}

static void testOscillatorControls()
{
    static Decimator decimator;
    for (float cycles : {0.0005f, 0.00545f, 0.04f})
    {
        DeckOscillator osc;
        osc.reset();
        Vec y;
        for (int i = 0; i < 60000; i++)
        {
            float out = osc.process(cycles, POWERS, MERGE, 1.f, false, 1.f, decimator, scratch());
            if (i > 1000)
                y.push_back(out);
        }
        double cents = 1200 * std::log2(measurePitch(y) / cycles);
        CHECK(std::fabs(cents) < 1, "oscillator at %g is %g cents off", cycles, cents);
    }
    // Changing any control ends up exactly where starting there would, and
    // gets there gradually.
    struct State
    {
        int deck, algorithm;
        float order;
    };
    const State from = {POWERS, MERGE, 1.f};
    const State targets[] = {{SINE, MERGE, 1.f}, {POWERS, MERGE, 0.6f}};
    for (const State &to : targets)
    {
        DeckOscillator a, b, c;
        a.reset(), b.reset(), c.reset();
        double during = 0, after = 0, moved = 0;
        for (int i = 0; i < 4000; i++)
        {
            const State &now = i < 1000 ? from : to;
            float ya = a.process(0.005f, now.deck, now.algorithm, now.order, false, 0.002f, decimator, scratch());
            float yb = b.process(0.005f, to.deck, to.algorithm, to.order, false, 0.002f, decimator, scratch());
            float yc = c.process(0.005f, from.deck, from.algorithm, from.order, false, 0.002f, decimator, scratch());
            // Halfway through the 500-sample fade (the filter is 12 samples late).
            if (i == 1262)
                during = std::fabs(ya - (yc + (yb - yc) * 0.5f));
            if (i > 1700)
                after = std::max(after, (double)std::fabs(ya - yb)), moved = std::max(moved, (double)std::fabs(yb - yc));
        }
        CHECK(after < 1e-3 && moved > 0.1, "a change isn't picked up: %g off", after);
        CHECK(during < 0.02, "crossfade is %g from halfway", during);
    }
}

static void testOscillator()
{
    static Decimator decimator;
    for (int a = 0; a < NUM_ALGORITHMS; a++)
        for (float order : {0.f, 0.4f, 1.f})
            for (int cycle : {24, 100, 480})
            {
                // Pitches that fit the sample rate exactly, so every cycle of
                // the output has to be the same.
                DeckOscillator osc;
                osc.reset();
                Vec y;
                for (int i = 0; i < cycle * 8 + 200; i++)
                    y.push_back(osc.process(1.f / cycle, POWERS, a, order, false, 1.f, decimator, scratch()));
                double worst = 0, dc = 0;
                for (int i = 100; i < 100 + cycle * 4; i++)
                    worst = std::max(worst, (double)std::fabs(y[i] - y[i + cycle])), dc += y[i] / (cycle * 4);
                CHECK(worst < 1e-3, "%s order %g cycle %d isn't periodic: %g", ALGORITHM_LABELS[a], order, cycle, worst);
                CHECK(std::fabs(dc) < 2e-3, "%s order %g cycle %d has DC %g", ALGORITHM_LABELS[a], order, cycle, dc);
            }
    // Silly pitches and constant changes stay finite and in range.
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> unit(0.f, 1.f);
    DeckOscillator osc;
    osc.reset();
    for (int i = 0; i < 200000; i++)
    {
        float f = std::pow(10.f, unit(rng) * 12 - 8);
        float y = osc.process(f, rng() % NUM_DECKS, rng() % NUM_ALGORITHMS, unit(rng), rng() % 2, 1.f / 96, decimator, scratch());
        CHECK(std::isfinite(y) && std::fabs(y) < 2.f, "oscillator output %g", y);
    }
}

int main()
{
    testEveryAlgorithm();
    testAgainstReferences();
    testStructure();
    testSnapping();
    testCurves();
    testBadSamples();
    testDecks();
    testWindowSorter();
    testSortedPitch();
    testDelay();
    testOscillatorControls();
    testOscillator();
    std::printf("%ld checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
