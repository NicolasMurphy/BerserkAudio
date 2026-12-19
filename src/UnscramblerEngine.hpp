#pragma once
// Unscrambler's engine (no Rack dependency).
//
// partialSort() runs a sorting algorithm on a window of samples and stops it
// part of the way through. Order 0 leaves the window untouched, order 1 sorts
// it completely, and everything between is the real intermediate state of that
// algorithm. Samples only ever move: none are changed, added or lost.
//
// WindowSorter applies it to a live signal, one window per cycle.
// DeckOscillator applies it to a fixed set of values, as a plain oscillator.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace unscrambler {

enum Algorithm
{
    INSERTION,
    BUBBLE,
    CYCLE,
    HEAP,
    QUICK,
    MERGE,
    BITONIC,
    RADIX,
    NUM_ALGORITHMS
};

static const char *const ALGORITHM_LABELS[NUM_ALGORITHMS] = {
    "Insertion", "Bubble", "Cycle", "Heap", "Quick", "Merge", "Bitonic", "Radix",
};

// Some algorithms do most of their audible work early and some save it for
// the end. Raising the knob position to this power evens that out. Fitted to
// the change in spectrum over 24 shuffled windows, then adjusted by hand where
// that left a dead end on the knob (Bubble, Quick) or lost the note for most
// of it (Radix).
static const float ORDER_CURVE[NUM_ALGORITHMS] = {
    0.6f, 1.7f, 0.7f, 1.1f, 2.4f, 0.55f, 0.8f, 0.3f,
};

inline float curveOrder(int algorithm, float knob)
{
    if (!(knob > 0.f))
        return 0.f;
    if (knob >= 1.f)
        return 1.f;
    return std::pow(knob, ORDER_CURVE[algorithm]);
}

#ifdef METAMODULE
static const int MAX_WINDOW = 2048; // 23 Hz at 48 kHz
#else
static const int MAX_WINDOW = 16384; // 12 Hz at 192 kHz
#endif

// A sample and where it started. Ties keep their original order, so every
// algorithm ends on the same result.
struct Card
{
    float value;
    int32_t index;
    bool operator<(const Card &o) const
    {
        return value < o.value || (value == o.value && index < o.index);
    }
};

// Working memory for partialSort. One can be shared by every voice.
struct Scratch
{
    Card a[MAX_WINDOW];
    Card b[MAX_WINDOW];
    int32_t rank[MAX_WINDOW];
    uint8_t flag[MAX_WINDOW];
};

inline int ceilLog2(int n)
{
    int bits = 0;
    while ((1 << bits) < n)
        bits++;
    return bits;
}

// --- Algorithms -------------------------------------------------------------
// Each takes the window in s.a and leaves the result there. `order` is in
// (0, 1) and is turned into a number of steps.

inline int stepsFor(float order, int total)
{
    return std::max(0, std::min(total, (int)(order * (float)total + 0.5f)));
}

// The first k samples are sorted, the rest haven't been looked at.
inline void insertionSort(Scratch &s, int n, float order)
{
    std::sort(s.a, s.a + stepsFor(order, n));
}

// rank[i] is where sample i belongs.
inline void computeRanks(Scratch &s, int n)
{
    std::copy(s.a, s.a + n, s.b);
    std::sort(s.b, s.b + n);
    for (int r = 0; r < n; r++)
        s.rank[s.b[r].index] = r;
}

struct Later
{
    bool operator()(const Card &x, const Card &y) const { return y < x; }
};

// k passes of bubble sort give the same result as streaming the window through
// a min-heap of k + 1 samples, in O(n log k) instead of O(nk). Each pass moves
// a sample at most one place left, so the sample with furthest to go left sets
// how many passes are needed.
inline void bubbleSort(Scratch &s, int n, float order)
{
    computeRanks(s, n);
    int passes = 0;
    for (int i = 0; i < n; i++)
        passes = std::max(passes, (int)(i - s.rank[i]));
    int k = stepsFor(order, passes);
    if (k <= 0)
        return;
    int size = 0, out = 0;
    for (int i = 0; i < n; i++)
    {
        s.b[size++] = s.a[i];
        std::push_heap(s.b, s.b + size, Later());
        if (size > k)
        {
            std::pop_heap(s.b, s.b + size, Later());
            s.a[out++] = s.b[--size];
        }
    }
    while (size > 0)
    {
        std::pop_heap(s.b, s.b + size, Later());
        s.a[out++] = s.b[--size];
    }
}

// Follows each cycle of the permutation, sending samples straight home. Every
// swap puts one sample in place, and a cycle of length L needs L - 1 of them.
inline void cycleSort(Scratch &s, int n, float order)
{
    computeRanks(s, n);
    int swaps = n;
    std::fill(s.flag, s.flag + n, (uint8_t)0);
    for (int i = 0; i < n; i++)
    {
        if (s.flag[i])
            continue;
        swaps--;
        for (int j = i; !s.flag[j]; j = s.rank[j])
            s.flag[j] = 1;
    }
    int k = stepsFor(order, swaps);
    for (int start = 0; start < n && k > 0; start++)
    {
        int home;
        while (k > 0 && (home = s.rank[s.a[start].index]) != start)
        {
            std::swap(s.a[start], s.a[home]);
            k--;
        }
    }
}

// One level at a time, always pivoting on the true median: halves, then
// quarters, then eighths.
inline void quickSort(Scratch &s, int n, float order)
{
    computeRanks(s, n);
    int levels = ceilLog2(n);
    int k = stepsFor(order, levels * n);
    for (int level = 0; level < levels; level++)
    {
        int parts = 1 << level;
        for (int p = 0; p < parts; p++)
        {
            int lo = (int)((int64_t)n * p / parts);
            int hi = (int)((int64_t)n * (p + 1) / parts);
            int mid = (int)((int64_t)n * (2 * p + 1) / (2 * parts));
            if (k <= 0)
                return;
            // Stopping inside a block splits only the part already visited.
            int end = std::min(hi, lo + k);
            k -= hi - lo;
            int high = lo;
            for (int i = lo; i < end; i++)
                high += s.rank[s.a[i].index] < mid;
            int low = lo;
            for (int i = lo; i < end; i++)
                s.b[(s.rank[s.a[i].index] < mid) ? low++ : high++] = s.a[i];
            std::copy(s.b + lo, s.b + end, s.a + lo);
        }
    }
}

inline void siftDown(Card *a, int root, int n)
{
    Card card = a[root];
    for (;;)
    {
        int child = 2 * root + 1;
        if (child >= n)
            break;
        if (child + 1 < n && a[child] < a[child + 1])
            child++;
        if (!(card < a[child]))
            break;
        a[root] = a[child];
        root = child;
    }
    a[root] = card;
}

// Builds a max-heap, then moves the top to the end one sample at a time.
inline void heapSort(Scratch &s, int n, float order)
{
    int build = n / 2;
    int k = stepsFor(order, build + n - 1);
    for (int root = build - 1; root >= 0; root--)
    {
        if (k-- <= 0)
            return;
        siftDown(s.a, root, n);
    }
    for (int end = n - 1; end > 0; end--)
    {
        if (k-- <= 0)
            return;
        std::swap(s.a[0], s.a[end]);
        siftDown(s.a, 0, end);
    }
}

// Sorted runs double in length on each pass. The window is split evenly at
// every size, so that the last pass always joins two equal halves.
inline void mergeSort(Scratch &s, int n, float order)
{
    int passes = ceilLog2(n);
    int k = stepsFor(order, passes * n);
    for (int parts = 1 << (passes - 1); parts > 0; parts /= 2)
    {
        for (int p = 0; p < parts; p++)
        {
            if (k <= 0)
                return;
            int lo = (int)((int64_t)n * p / parts);
            int hi = (int)((int64_t)n * (p + 1) / parts);
            int mid = (int)((int64_t)n * (2 * p + 1) / (2 * parts));
            // Stopping inside a merge leaves the rest of both runs as they are.
            int take = std::min(k, hi - lo);
            k -= hi - lo;
            int i = lo, j = mid, out = lo;
            while (out < lo + take)
                s.b[out++] = (j >= hi || (i < mid && s.a[i] < s.a[j])) ? s.a[i++] : s.a[j++];
            while (i < mid)
                s.b[out++] = s.a[i++];
            while (j < hi)
                s.b[out++] = s.a[j++];
            std::copy(s.b + lo, s.b + hi, s.a + lo);
        }
    }
}

// A fixed network of compare-and-swaps that works for any length. Each pair of
// runs is one falling and one rising until the last stage. `k` is how many
// comparisons to make; with a null `a` it only counts them.
struct Bitonic
{
    Card *a;
    int k;
    int count;

    void merge(int lo, int n, bool up)
    {
        if (n < 2)
            return;
        int m = 1;
        while (2 * m < n)
            m *= 2;
        count += n - m;
        if (a)
        {
            int end = lo + std::min(n - m, std::max(0, k));
            k -= n - m;
            for (int i = lo; i < end; i++)
            {
                Card x = a[i], y = a[i + m];
                bool swap = (y < x) == up;
                a[i] = swap ? y : x;
                a[i + m] = swap ? x : y;
            }
        }
        merge(lo, m, up);
        merge(lo + m, n - m, up);
    }

    // Merges every block `depth` splits below the root.
    void level(int lo, int n, bool up, int depth)
    {
        if (n < 2)
            return;
        if (depth == 0)
        {
            merge(lo, n, up);
            return;
        }
        int half = n / 2;
        level(lo, half, !up, depth - 1);
        level(lo + half, n - half, up, depth - 1);
    }

    // Every pass, or just the first few.
    void run(int n, int passes = 100)
    {
        for (int depth = ceilLog2(n) - 1; depth >= 0 && passes-- > 0; depth--)
            level(0, n, true, depth);
    }
};

inline void bitonicSort(Scratch &s, int n, float order)
{
    Bitonic counter = {nullptr, 0, 0};
    counter.run(n);
    Bitonic sorter = {s.a, stepsFor(order, counter.count), 0};
    sorter.run(n);
}

// Sorts by the last binary digit of each sample's rank, then the next one up.
// Looks random until the final digits.
inline void radixSort(Scratch &s, int n, float order)
{
    computeRanks(s, n);
    int bits = ceilLog2(n);
    int k = stepsFor(order, bits * n);
    for (int bit = 0; bit < bits && k > 0; bit++)
    {
        // Stopping inside a pass sorts only the part already visited.
        int m = std::min(k, n);
        k -= n;
        int ones = 0;
        for (int i = 0; i < m; i++)
            ones += (s.rank[s.a[i].index] >> bit) & 1;
        int out[2] = {0, m - ones};
        for (int i = 0; i < m; i++)
            s.b[out[(s.rank[s.a[i].index] >> bit) & 1]++] = s.a[i];
        std::copy(s.b, s.b + m, s.a);
    }
}

// Quick, Merge, Bitonic and Radix work in passes over the whole window, where
// each pass halves or doubles something. This is the order that stops at the
// end of a pass.
inline float passEnd(int algorithm, int pass, int n)
{
    int passes = ceilLog2(n);
    if (pass <= 0)
        return 0.f;
    if (pass >= passes)
        return 1.f;
    if (algorithm != BITONIC)
        return (float)pass / (float)passes;
    Bitonic counter = {nullptr, 0, 0};
    counter.run(n, pass);
    int done = counter.count;
    counter.count = 0;
    counter.run(n);
    return (float)done / (float)counter.count;
}

// Turns the knob into an order: along the algorithm's curve or, when snapping,
// to the nearest end of a pass. Passes are evenly spaced on the knob. The other
// algorithms have no such landmarks and always follow their curve.
class OrderKnob
{
public:
    float read(float knob, bool snap, int algorithm, int n)
    {
        if (!snap || algorithm < QUICK || n < 2 || !(knob > 0.f) || knob >= 1.f)
            return curveOrder(algorithm, knob);
        // A pitch between two whole lengths alternates between them. If one
        // needs an extra pass, keep to the same count for both.
        if (passes < ceilLog2(n - 1) || passes > ceilLog2(n + 1))
        {
            passes = ceilLog2(n);
            left = -100;
        }
        // Counted from the sorted end, where each pass left is an octave.
        float position = (1.f - knob) * (float)passes;
        if (std::fabs(position - (float)left) >= 0.5f + HYSTERESIS)
            left = (int)(position + 0.5f);
        return passEnd(algorithm, ceilLog2(n) - left, n);
    }

private:
    // Keeps noisy CV from flickering between two passes.
    static constexpr float HYSTERESIS = 0.1f;
    int passes = 0;
    int left = -100;
};

// Sorts `in` into `out` with `algorithm`, stopping at `order` (0 to 1).
// Non-finite samples count as 0.
inline void partialSort(int algorithm, float order, const float *in, float *out, int n, Scratch &s)
{
    n = std::max(0, std::min(n, MAX_WINDOW));
    for (int i = 0; i < n; i++)
    {
        float v = in[i];
        s.a[i].value = std::isfinite(v) ? v : 0.f;
        s.a[i].index = i;
    }
    if (order >= 1.f)
        std::sort(s.a, s.a + n);
    else if (order > 0.f && n > 1)
    {
        switch (algorithm)
        {
        case INSERTION: insertionSort(s, n, order); break;
        case BUBBLE: bubbleSort(s, n, order); break;
        case CYCLE: cycleSort(s, n, order); break;
        case QUICK: quickSort(s, n, order); break;
        case HEAP: heapSort(s, n, order); break;
        case MERGE: mergeSort(s, n, order); break;
        case BITONIC: bitonicSort(s, n, order); break;
        case RADIX: radixSort(s, n, order); break;
        default: break;
        }
    }
    for (int i = 0; i < n; i++)
        out[i] = s.a[i].value;
}

// --- Live signal ------------------------------------------------------------

// Collects one cycle of the input, sorts it, and plays it during the next
// cycle. At order 0 the output is the input, one to two windows late.
class WindowSorter
{
public:
    // `stagger` (0 to 1) shortens the first window, so that voices at the same
    // pitch don't all sort on the same sample.
    void reset(float stagger = 0.f)
    {
        firstLength = 1.f - stagger;
        collected = 0;
        playing = 0;
        played = 0;
        windows[0].length = windows[1].length = 0;
        hasReady = false;
        replaying = false;
        late = 0.f;
        held = 0.f;
        pending = 0.f;
    }

    // `period` is the window length in samples.
    float process(float in, float period, float knob, bool snap, int algorithm, Scratch &scratch)
    {
        if (!std::isfinite(in))
            in = 0.f;
        period = std::max(2.f, std::min(period, (float)(MAX_WINDOW - 1)));
        if (collected == 0)
            startWindow(period);
        else if (collected < collectLength && (float)collected >= 2.f * period)
        {
            // The pitch jumped up by an octave or more. Don't make it wait for
            // the long window to fill.
            collectLength = collected + 1;
            late = 0.f;
        }
        collect[collected++] = in;

        float out = held;
        pending = 0.f;
        // A finished window waits for the one before it to end, which absorbs
        // small changes in length. The delay settles at the longest window.
        const Window &now = windows[playing];
        if (hasReady && (replaying || played >= now.length))
            held = startReady(held);
        else if (now.length > 0)
        {
            // Nothing to play yet, because the pitch dropped. Hold through a
            // short gap, go round again for a long one.
            if (played >= now.length && collectLength - collected > now.length / 4)
            {
                played = 0;
                replaying = true;
            }
            if (played < now.length)
                held = now.samples[played++];
        }

        if (collected >= collectLength)
        {
            // Still waiting when the next one is done: the pitch jumped up, so
            // cut in.
            if (hasReady)
                held = startReady(out);
            Window &next = windows[playing ^ 1];
            float order = orderKnob.read(knob, snap, algorithm, collectLength);
            partialSort(algorithm, order, collect, next.samples, collectLength, scratch);
            next.length = collectLength;
            next.moved = !std::equal(collect, collect + collectLength, next.samples);
            next.lastIn = collect[collectLength - 1];
            next.late = collectLate;
            hasReady = true;
            collected = 0;
        }
        return out + pending;
    }

private:
    struct Window
    {
        float samples[MAX_WINDOW];
        int length;
        float lastIn; // last sample before sorting
        float late;
        bool moved; // whether sorting changed anything
    };

    OrderKnob orderKnob;
    Window windows[2];
    float collect[MAX_WINDOW];
    float firstLength = 1.f;
    int collectLength = 0;
    int collected = 0;
    float collectLate = 0.f;
    int playing = 0;
    int played = 0;
    bool hasReady = false;
    bool replaying = false; // filling time with a window that has already played
    float late = 0.f;    // how far the latest edge is behind its true time, 0 to 1
    float held = 0.f;    // the output, held back a sample for the edge correction
    float pending = 0.f; // correction for the sample before an edge

    void startWindow(float period)
    {
        collectLate = late;
        float end = std::max(2.f, period * firstLength) - late;
        firstLength = 1.f;
        collectLength = (int)std::ceil(end);
        late = (float)collectLength - end;
    }

    // Switches to the finished window and returns its first sample. `before` is
    // the sample ahead of the edge. Windows are whole samples long but the
    // pitch isn't, so each edge lands up to a sample late, and PolyBLEP moves
    // it back. Between two windows that sorting left as they were, the edge is
    // just the input carrying on, so it is left alone.
    float startReady(float before)
    {
        const Window &last = windows[playing];
        const Window &next = windows[playing ^ 1];
        float after = next.samples[0];
        bool untouched = last.length > 0 && !last.moved && !next.moved && before == last.lastIn;
        float step = untouched ? 0.f : after - before;
        float d = next.late;
        pending = step * 0.5f * d * d;
        playing ^= 1;
        played = 1;
        hasReady = false;
        replaying = false;
        return after - step * 0.5f * (1.f - d) * (1.f - d);
    }
};

// --- Oscillator -------------------------------------------------------------

static const int DECK_SIZE = 256;

enum Deck
{
    POWERS,
    BIT_REVERSAL,
    SINE,
    NUM_DECKS
};

// The values being sorted, in their unsorted order. All but SINE are the same
// 256 evenly spaced values, so they all sort into the same rising saw.
inline void fillDeck(int deck, float *out)
{
    int power = 1;
    for (int i = 0; i < DECK_SIZE; i++)
    {
        int card = i;
        switch (deck)
        {
        case POWERS:
            // 3 is a primitive root of the prime 257, so its powers visit
            // every number from 1 to 256 once before repeating.
            card = power - 1;
            power = power * 3 % 257;
            break;
        case BIT_REVERSAL:
            card = 0;
            for (int bit = 0; bit < 8; bit++)
                card |= ((i >> bit) & 1) << (7 - bit);
            break;
        default:
            break;
        }
        out[i] = (float)(2 * card + 1) / DECK_SIZE - 1.f;
        if (deck == SINE)
            out[i] = std::sin(6.28318530717959f * ((float)i + 0.5f) / DECK_SIZE);
    }
}

// One cycle of a stepped waveform, stored with its running total so that any
// stretch of it can be averaged in constant time.
struct Wave
{
    float value[DECK_SIZE];
    double total[DECK_SIZE + 1];

    void build(int deck, int algorithm, float order, Scratch &scratch)
    {
        float cards[DECK_SIZE];
        fillDeck(deck, cards);
        partialSort(algorithm, order, cards, value, DECK_SIZE, scratch);
        total[0] = 0.0;
        for (int i = 0; i < DECK_SIZE; i++)
            total[i + 1] = total[i] + value[i];
    }

    // Total up to `position`, in cards from 0 to DECK_SIZE.
    double upTo(double position) const
    {
        int i = std::min((int)position, DECK_SIZE - 1);
        return total[i] + (position - i) * value[i];
    }
};

// Windowed-sinc lowpass for 4x decimation, shared by every voice.
struct Decimator
{
    static const int OVERSAMPLE = 4;
    static const int TAPS = 96;
    float taps[TAPS];

    Decimator()
    {
        const double PI = 3.14159265358979;
        const double CUTOFF = 0.46 / OVERSAMPLE; // of the oversampled rate
        double sum = 0.0;
        double h[TAPS];
        for (int i = 0; i < TAPS; i++)
        {
            double t = i - (TAPS - 1) * 0.5;
            double x = 2.0 * PI * (i + 0.5) / TAPS;
            double window = 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) - 0.01168 * std::cos(3 * x);
            h[i] = std::sin(2.0 * PI * CUTOFF * t) / (PI * t) * window;
            sum += h[i];
        }
        for (int i = 0; i < TAPS; i++)
            taps[i] = (float)(h[i] / sum);
    }
};

// Plays a deck, sorted as far as `order`, at a steady pitch.
class DeckOscillator
{
public:
    void reset()
    {
        position = 0.0;
        fade = 1.f;
        started = false;
        head = 0;
        std::fill(history, history + 2 * Decimator::TAPS, 0.f);
    }

    // `cyclesPerSample` is frequency / sample rate. `fadeStep` is how much of
    // the crossfade to a new wave happens per sample.
    float process(float cyclesPerSample, int deck, int algorithm, float knob, bool snap, float fadeStep,
                  const Decimator &decimator, Scratch &scratch)
    {
        float order = orderKnob.read(knob, snap, algorithm, DECK_SIZE);
        // A wave only depends on these three, so it is only rebuilt when one
        // of them changes. A change during a crossfade waits for it to end.
        if (!started || (fade >= 1.f && (deck != lastDeck || algorithm != lastAlgorithm || order != lastOrder)))
        {
            current ^= 1;
            waves[current].build(deck, algorithm, order, scratch);
            lastDeck = deck;
            lastAlgorithm = algorithm;
            lastOrder = order;
            fade = started ? 0.f : 1.f;
            started = true;
        }

        const int OS = Decimator::OVERSAMPLE;
        double step = std::max(1e-7, std::min((double)cyclesPerSample, 0.45)) * DECK_SIZE / OS;
        for (int i = 0; i < OS; i++)
        {
            double from = position;
            position += step;
            bool wrapped = position >= DECK_SIZE;
            if (wrapped)
                position -= DECK_SIZE;
            float y = average(waves[current], from, step, wrapped);
            if (fade < 1.f)
            {
                float old = average(waves[current ^ 1], from, step, wrapped);
                y = old + (y - old) * fade;
            }
            // Written twice so the newest TAPS samples are always contiguous.
            history[head] = history[head + Decimator::TAPS] = y;
            if (++head >= Decimator::TAPS)
                head = 0;
        }
        if (fade < 1.f)
            fade = std::min(1.f, fade + fadeStep);

        float out = 0.f;
        for (int i = 0; i < Decimator::TAPS; i++)
            out += decimator.taps[i] * history[head + i];
        return out;
    }

private:
    OrderKnob orderKnob;
    Wave waves[2];
    int current = 0;
    double position = 0.0;
    float fade = 1.f;
    bool started = false;
    int lastDeck = 0;
    int lastAlgorithm = 0;
    float lastOrder = 0.f;
    float history[2 * Decimator::TAPS] = {};
    int head = 0;

    // Mean of the wave between `from` and `position`. Averaging, rather than
    // picking a point, is what keeps the hard steps from aliasing.
    float average(const Wave &w, double from, double step, bool wrapped) const
    {
        double sum = w.upTo(position) - w.upTo(from);
        if (wrapped)
            sum += w.total[DECK_SIZE];
        return (float)(sum / step);
    }
};

} // namespace unscrambler
