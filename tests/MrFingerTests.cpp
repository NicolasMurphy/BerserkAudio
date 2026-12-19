// Tests for src/MrFingerEngine.hpp. See BUILDING.md for how to run them.

#include "MrFingerEngine.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <vector>

using namespace mrfinger;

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

static std::unique_ptr<Engine> makeEngine(float rate, float box)
{
    std::unique_ptr<Engine> e(new Engine);
    e->setSampleRate(rate);
    e->setBox(box);
    return e;
}

static float voctOf(double hz) { return (float)std::log2(hz / 261.6256); }
static float touchOf(double fraction) { return (float)((fraction - 0.03) / 0.94); }

struct Take
{
    Vec front, behind;
};

// A press of a given depth held from 10 ms until `lift`.
static Take play(float rate, float box, double hz, double fraction, float depth, double lift, double seconds)
{
    std::unique_ptr<Engine> e = makeEngine(rate, box);
    Take t;
    for (int i = 0; i < (int)(seconds * rate); i++)
    {
        double now = i / rate;
        Outputs o = e->processMono(voctOf(hz), touchOf(fraction), now > 0.01 && now < lift ? depth : 0.f, 0.f, 1);
        t.front.push_back(o.front);
        t.behind.push_back(o.behind);
    }
    return t;
}

// Level at one frequency, Hann windowed.
static double level(const Vec &x, double rate, double hz, double from, double to)
{
    int a = (int)(from * rate), n = (int)((to - from) * rate);
    double re = 0, im = 0;
    for (int i = 0; i < n; i++)
    {
        double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / n), p = 2 * M_PI * hz * i / rate;
        re += x[a + i] * w * std::cos(p);
        im += x[a + i] * w * std::sin(p);
    }
    return 4 * std::sqrt(re * re + im * im) / n;
}

static double decibels(double x) { return 20 * std::log10(x + 1e-30); }

static double rms(const Vec &x, double rate, double from, double to)
{
    double s = 0;
    int a = (int)(from * rate), b = (int)(to * rate);
    for (int i = a; i < b; i++)
        s += (double)x[i] * x[i];
    return std::sqrt(s / (b - a));
}

// Cents from `hz` of the strongest partial within 80 cents.
static double centsOff(const Vec &x, double rate, double hz, double from, double to)
{
    double best = -1, at = 0;
    for (double c = -80; c <= 80; c += 1)
    {
        double l = level(x, rate, hz * std::pow(2., c / 1200), from, to);
        if (l > best)
            best = l, at = c;
    }
    return at;
}

// Level of a note that may still be settling from a hard hit.
static double levelNear(const Vec &x, double rate, double hz, double from, double to)
{
    double best = 0;
    for (double c = -10; c <= 40; c += 5)
        best = std::max(best, level(x, rate, hz * std::pow(2., c / 1200), from, to));
    return best;
}

static double energy(String &s, int slots)
{
    double e = 0;
    for (int i = 1; i <= slots; i++)
        e += (double)s.toNut.at(i) * s.toNut.at(i) + (double)s.toBridge.at(i) * s.toBridge.at(i);
    return e;
}

// Whatever the finger does, the string never ends up with more energy.
static void testFingerOnlyTakes()
{
    std::mt19937 rng(1);
    std::uniform_real_distribution<float> u(0.f, 1.f);
    std::unique_ptr<String> s(new String);
    for (int trial = 0; trial < 200; trial++)
    {
        s->clear();
        s->length = 5.f + u(rng) * 400.f;
        int slots = (int)s->length + 4;
        for (int i = 0; i < slots; i++)
        {
            s->toNut.push(u(rng) - 0.5f);
            s->toBridge.push(u(rng) - 0.5f);
        }
        for (int k = 0; k < 100; k++)
        {
            double before = energy(*s, slots);
            Engine::holdString(*s, 2.f + u(rng) * (s->length - 4.f), k % 3 ? u(rng) : 1.f);
            double after = energy(*s, slots);
            CHECK(after <= before * (1 + 1e-5), "finger added energy: %g to %g, length %g", before, after, s->length);
        }
    }
}

static void testOpenTuning()
{
    for (double hz : {41.2, 82.4, 110., 220., 440., 880.})
    {
        Take t = play(48000.f, 0.5f, hz, 0.3, 0.5f, 0.02, 1.2);
        double off = centsOff(t.front, 48000, hz, 0.3, 1.2);
        CHECK(std::fabs(off) <= 4, "open %.1f Hz is %.0f cents off", hz, off);
    }
}

// A light touch leaves only the harmonics with a still point under the finger.
static void testHarmonics()
{
    for (int node = 2; node <= 5; node++)
        for (float depth : {0.15f, 0.4f})
        {
            Take t = play(48000.f, 0.5f, 110, 1. / node, depth, 9, 1.2);
            double kept = 0, lost = 0;
            for (int h = 1; h <= 2 * node; h++)
            {
                double l = level(t.front, 48000, 110. * h, 0.5, 1.2);
                if (h % node == 0)
                    kept = std::max(kept, l);
                else
                    lost = std::max(lost, l);
            }
            CHECK(kept > 0.002, "1/%d at %.2f: harmonic only %.1f dB", node, depth, decibels(kept));
            CHECK(kept > 20 * lost, "1/%d at %.2f: others only %.1f dB down", node, depth, decibels(kept / lost));
        }
}

// A hard press gives each side of the finger its own pitch.
static void testSplit()
{
    for (double hz : {55., 110., 220.})
        for (double q : {0.3, 0.4, 0.5, 0.62, 0.7})
        {
            Take t = play(48000.f, 0.5f, hz, q, 1.f, 9, 1.2);
            double a = centsOff(t.front, 48000, hz / q, 0.2, 1.1), b = centsOff(t.behind, 48000, hz / (1 - q), 0.2, 1.1);
            CHECK(std::fabs(a) <= 12, "%.0f Hz at %.2f: front %.0f cents off", hz, q, a);
            CHECK(std::fabs(b) <= 12, "%.0f Hz at %.2f: behind %.0f cents off", hz, q, b);
        }
}

// Halfway down chokes the string, even on a harmonic's still point.
static void testChoke(double fraction)
{
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    Vec y;
    for (int i = 0; i < 48000; i++)
    {
        double now = i / 48000.;
        float press = now > 0.01 && now < 0.02 ? 1.f : now > 0.5 ? 0.66f : 0.f;
        y.push_back(e->processMono(voctOf(110), touchOf(fraction), press, 0.f, 1).behind);
    }
    double before = rms(y, 48000, 0.4, 0.5), after = rms(y, 48000, 0.8, 1.0);
    CHECK(after < before * 0.05, "choke at %.2f: %.1f dB to %.1f dB", fraction, decibels(before), decibels(after));
}

// Loudest 50 ms of a press that takes `attack` seconds.
static double loudest(float depth, double attack)
{
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    Vec y;
    for (int i = 0; i < (int)((attack + 0.6) * 48000); i++)
    {
        double now = i / 48000. - 0.01;
        y.push_back(e->processMono(voctOf(110), touchOf(0.37), depth * clampf((float)(now / attack), 0.f, 1.f), 0.f, 1).front);
    }
    double best = 0;
    for (double at = 0; at + 0.05 < attack + 0.6; at += 0.025)
        best = std::max(best, rms(y, 48000, at, at + 0.05));
    return decibels(best);
}

// An envelope has to play it too, not only a gate.
static void testSlowPress()
{
    double gate = loudest(1.f, 0.0001);
    const double ATTACKS[] = {0.005, 0.01, 0.03, 0.1, 0.3, 1, 3}, DROP[] = {5, 5, 9, 12, 15, 20, 25};
    for (int i = 0; i < 7; i++)
    {
        double l = loudest(1.f, ATTACKS[i]);
        CHECK(l > gate - DROP[i], "%.0f ms attack: %.1f dB, gate %.1f dB", 1000 * ATTACKS[i], l, gate);
    }
}

// In a matchbox, where a held note is gone within 3 s: hopping the finger along
// the string, or letting go of it, sounds a new one.
static void testHopAndLift()
{
    for (int hop = 0; hop < 2; hop++)
    {
        std::unique_ptr<Engine> e = makeEngine(48000.f, 0.f);
        Vec y;
        for (int i = 0; i < 168000; i++)
        {
            bool later = i >= 144000;
            y.push_back(e->processMono(voctOf(110), touchOf(hop && later ? 0.6 : 0.4), i > 480 && (hop || !later) ? 1.f : 0.f, 0.f, 1).front);
        }
        double before = decibels(rms(y, 48000, 2.8, 3.0)), after = decibels(rms(y, 48000, 3.0, 3.2));
        CHECK(before < -60 && after > -30, "%s: %.1f dB to %.1f dB", hop ? "hop" : "lift", before, after);
    }
}

// Energy-weighted mean frequency, roughly.
static double brightness(const Vec &x, double rate, double from, double to)
{
    double d = 0, s = 1e-30;
    for (int i = (int)(from * rate) + 1; i < (int)(to * rate); i++)
    {
        d += std::pow((double)x[i] - x[i - 1], 2);
        s += std::pow((double)x[i], 2);
    }
    return std::sqrt(d / s) * rate / (2 * M_PI);
}

static void testLoose()
{
    double bright[2];
    for (int l = 0; l < 2; l++)
    {
        std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
        e->loose = (float)l;
        Vec y;
        for (int i = 0; i < 24000; i++)
            y.push_back(e->processMono(voctOf(110), touchOf(0.4), i > 480 ? 1.f : 0.f, 0.f, 1).front);
        bright[l] = brightness(y, 48000, 0.05, 0.5);
    }
    CHECK(bright[1] > 1.2 * bright[0], "loose finger: %.0f Hz to %.0f Hz", bright[0], bright[1]);
}

// Skin: a hard press starts with a burst that a long-ringing string doesn't have.
static void testCrack()
{
    Take t = play(48000.f, 0.5f, 110, 0.4, 1.f, 9, 0.5);
    Vec top;
    for (size_t i = 2; i < t.front.size(); i++)
        top.push_back(t.front[i] - 2 * t.front[i - 1] + t.front[i - 2]);
    double attack = rms(top, 48000, 0.0105, 0.0145), later = rms(top, 48000, 0.1, 0.2);
    CHECK(attack > 0.04 && attack > 4 * later, "crack: %.4f, then %.4f", attack, later);
}

// A press beside either end mustn't boom below the string's own pitch.
static void testEnds()
{
    for (float touch : {0.f, 1.f})
    {
        Take t = play(48000.f, 0.5f, 110, fractionFor(touch), 1.f, 9, 0.5);
        double low = 0;
        for (double hz = 25; hz < 70; hz += 3)
            low = std::max(low, std::max(level(t.front, 48000, hz, 0.01, 0.2), level(t.behind, 48000, hz, 0.01, 0.2)));
        CHECK(decibels(low) < -55, "touch %.0f booms: %.1f dB", touch, decibels(low));
    }
}

// IN mostly shakes the string under the finger, so PRESS and TOUCH shape it.
static void testInputFocus()
{
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    Rng noise;
    for (int i = 0; i < 24000; i++)
        e->processMono(voctOf(110), 0.4f, 0.f, 5.f * noise.bipolar(), 4);
    double under = energy(e->strings[0], 218), other = energy(e->strings[1], 218);
    CHECK(under > 4 * other, "input: %.3g under the finger, %.3g beside it", under, other);
}

// The box on its own: IN knocks on it, its two sides differ, its pitch follows its
// size, and strings pulling on it never gain from it.
static void testWood()
{
    float none[MAX_STRINGS] = {};
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    double wood = 0, apart = 0;
    for (int i = 0; i < 150; i++) // before the air answers
    {
        Outputs o = e->process(none, 1, i < 20 ? 1.f : 0.f);
        wood = std::max(wood, (double)std::fabs(o.front));
        apart = std::max(apart, (double)std::fabs(o.front - o.behind));
    }
    CHECK(wood > 0.05 && apart > 0.2 * wood, "knock: %.3f, sides differ by %.3f", wood, apart);
    e->reset();
    for (int i = 0; i < 4800; i++)
    {
        Outputs o = e->process(none, 1, 0.f);
        CHECK(o.front == 0.f && o.behind == 0.f, "still ringing after a reset");
    }
    CHECK(makeEngine(48000.f, 0.f)->modeG[0] > 10 * makeEngine(48000.f, 1.f)->modeG[0], "a small box should be higher");

    std::mt19937 rng(4);
    std::uniform_real_distribution<float> u(-1.f, 1.f);
    e = makeEngine(48000.f, 0.5f);
    for (int m = 0; m < NUM_MODES; m++)
        e->modeW[m] = e->modeBase[m] = e->modeK[m] = 1.f; // a far livelier bridge than any real box
    double start = 0, most = 0, end = 0;
    for (int c = 0; c < MAX_STRINGS; c++)
    {
        e->tune(e->strings[c], -1.f, true);
        for (int i = 0; i < 200; i++)
            e->strings[c].toNut.push(u(rng));
        start += energy(e->strings[c], 180);
    }
    for (int i = 0; i < 4800; i++)
    {
        e->process(none, MAX_STRINGS, 0.f);
        if (i % 20)
            continue;
        end = 0;
        for (int c = 0; c < MAX_STRINGS; c++)
            end += energy(e->strings[c], 180);
        most = std::max(most, end);
    }
    // Ending at exactly nothing would mean it blew up and was reset.
    CHECK(most < 1.05 * start && end > 0, "bridge fed the strings: %g, peak %g, end %g", start, most, end);
}

// Hard hits start sharp, and a finger sliding on a silent string squeaks.
static void testQuirks()
{
    Take t = play(48000.f, 0.5f, 110, 0.3, 1.f, 0.015, 2.5);
    double first = centsOff(t.front, 48000, 330, 0.02, 0.2), later = centsOff(t.front, 48000, 330, 1.5, 2.4);
    CHECK(first > later + 2 && first < later + 40, "hard hit starts %.0f cents, settles at %.0f", first, later);

    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.f);
    Vec y;
    for (int i = 0; i < 168000; i++)
        y.push_back(e->processMono(voctOf(110), 0.3f + 0.4f * clampf((i - 144000) / 24000.f, 0.f, 1.f), i > 480 ? 1.f : 0.f, 0.f, 1).front);
    double before = decibels(rms(y, 48000, 2.9, 3)), during = decibels(rms(y, 48000, 3.1, 3.4));
    CHECK(before < -80 && during > -60 && during < -15, "squeak: %.1f dB to %.1f dB", before, during);
}

static void testBox()
{
    double tail[3];
    for (int b = 0; b < 3; b++)
    {
        Take t = play(48000.f, b * 0.5f, 110, 0.3, 1.f, 0.05, 2);
        tail[b] = decibels(rms(t.front, 48000, 0.02, 0.1)) - decibels(rms(t.front, 48000, 1, 2));
    }
    CHECK(tail[0] > tail[1] + 15 && tail[1] > tail[2] + 5, "box 0, 50, 100%% decays %.1f, %.1f, %.1f dB", tail[0], tail[1], tail[2]);

    // Pressing hard raises the box's pitch, and letting go drops it.
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    float rest = e->modeG[0], held = 0;
    for (int i = 0; i < 96000; i++)
    {
        e->processMono(voctOf(110), 0.4f, i < 24000 ? 1.f : 0.f, 0.f, 1);
        if (i == 23999)
            held = e->modeG[0];
    }
    CHECK(held > 1.4f * rest && e->modeG[0] < 1.01f * rest, "squeeze: %g, %g, %g", rest, held, e->modeG[0]);

    // No dead notes: every split keeps both halves' pitches for a while.
    for (float box : {0.2f, 0.5f, 0.8f})
        for (int s = -24; s <= 0; s += 2)
        {
            double hz = 261.6256 * std::pow(2., s / 12.);
            Take t = play(48000.f, box, hz, 0.4, 1.f, 9, 0.8);
            double a = decibels(levelNear(t.front, 48000, hz / 0.4, 0.2, 0.7)), b = decibels(levelNear(t.behind, 48000, hz / 0.6, 0.2, 0.7));
            CHECK(a > -48 && b > -48, "box %.1f, %.0f Hz: halves at %.1f and %.1f dB", box, hz, a, b);
        }
}

static void testSnap()
{
    for (int i = 0; i <= 1000; i++)
    {
        float q = fractionFor(snapTouch(i / 1000.f));
        bool node = false;
        for (int n = 2; n <= 7; n++)
            node = node || std::fabs(q * n - std::round(q * n)) < 1e-4f;
        CHECK(node && q > 0.1f && q < 0.9f, "touch %.3f snapped to %.4f", i / 1000.f, q);
    }
    CHECK(std::fabs(fractionFor(snapTouch(touchOf(0.34))) - 1 / 3.f) < 1e-4f, "0.34 should snap to a third");
}

static void testSilence()
{
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    for (int i = 0; i < 48000; i++)
    {
        Outputs o = e->processMono(-1.f, 0.3f + 0.2f * std::sin(i * 0.001f), 0.f, 0.f, 4);
        CHECK(o.front == 0.f && o.behind == 0.f, "sound with no finger and no input");
    }
}

static void testRotation()
{
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    Vec y;
    for (int i = 0; i < 96000; i++)
    {
        double now = i / 48000.;
        bool gate = (now > 0.01 && now < 0.05) || (now > 0.51 && now < 0.55);
        y.push_back(e->processMono(voctOf(now < 0.5 ? 110 : 155.56), 0.3f, gate ? 1.f : 0.f, 0.f, 4).front);
    }
    CHECK(level(y, 48000, 110, 0.8, 1.8) > 0.003, "first note didn't ring on");
    CHECK(level(y, 48000, 155.56, 0.8, 1.8) > 0.003, "second note missing");
    CHECK(e->current == 1, "jump should move one string along, at %d", e->current);

    // A gate that beats its pitch by a few samples mustn't play the old note (the
    // box always passes on a little).
    for (int late = 0; late < 2; late++)
    {
        e = makeEngine(48000.f, 0.5f);
        y.clear();
        for (int i = 0; i < 96000; i++)
            y.push_back(e->processMono(voctOf(i < 24000 + 20 * late ? 110 : 155.56), 0.3f, i >= 24000 && i < 26000 ? 1.f : 0.f, 0.f, 4).front);
        double old = decibels(level(y, 48000, 110, 0.7, 1.7)), wanted = decibels(level(y, 48000, 155.56, 0.7, 1.7));
        CHECK(old < wanted - 12, "gate %d samples early: old note %.1f dB, new one %.1f dB", 20 * late, old, wanted);
    }

    // Moving on with the gate still held lifts the finger off the old string.
    e = makeEngine(48000.f, 0.5f);
    for (int i = 0; i < 12000; i++)
        e->processMono(voctOf(i < 9600 ? 110 : 155.56), 0.3f, i > 480 ? 1.f : 0.f, 0.f, 4);
    CHECK(e->strings[0].press < 0.01f && e->strings[1].press > 0.9f, "legato: old finger at %.2f, new at %.2f",
          e->strings[0].press, e->strings[1].press);

    e = makeEngine(48000.f, 0.5f);
    for (int i = 0; i < 48000; i++)
        e->processMono(-1.f + i / 48000.f, 0.3f, 0.5f, 0.f, 4);
    CHECK(e->current == 0, "a bend changed string");
}

// Pitch that arrives late, early, or smeared over a few samples still makes one
// clean move to the next string.
static void testUntidyPitch()
{
    for (int slew : {1, 4, 12, 30})
        for (int offset : {-20, 0, 20})
        {
            std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
            Vec y;
            for (int i = 0; i < 72000; i++)
            {
                float way = clampf((i - 24000 - offset) / (float)slew, 0.f, 1.f);
                bool gate = (i > 480 && i < 2400) || (i >= 24000 && i < 26000);
                y.push_back(e->processMono(-1.25f + way, 0.3f, gate ? 1.f : 0.f, 0.f, 4).front);
            }
            CHECK(e->current == 1, "slew %d offset %d: ended on string %d", slew, offset, e->current);
            CHECK(std::fabs(e->strings[0].voct + 1.25f) < 0.005f, "slew %d offset %d: old note moved to %.3f", slew, offset, e->strings[0].voct);
            CHECK(std::fabs(e->strings[1].voct + 0.25f) < 1e-5f, "slew %d offset %d: new note at %.3f", slew, offset, e->strings[1].voct);
        }
    // Pitch moving on just before the gate ends doesn't sound the next note.
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    for (int i = 0; i < 26000; i++)
        e->processMono(voctOf(i < 23990 ? 110 : 164.8), 0.3f, i > 480 && i < 24000 ? 1.f : 0.f, 0.f, 4);
    CHECK(energy(e->strings[1], 140) < 0.02 * energy(e->strings[0], 210), "next note sounded early: %g against %g",
          energy(e->strings[1], 140), energy(e->strings[0], 210));
}

// Loudest 50 ms of a gate this deep, rising over this long.
static double gateLevel(float depth, double attack)
{
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    Vec y;
    for (int i = 0; i < 24000; i++)
    {
        float p = clampf((float)((i - 480) / std::max(1., attack * 48000)), 0.f, 1.f);
        y.push_back(e->processMono(voctOf(130.81), 0.394f, depth * p, 0.f, 4).front);
    }
    double best = 0;
    for (double from = 0; from < 0.4; from += 0.01)
        best = std::max(best, rms(y, 48000, from, from + 0.05));
    return decibels(best);
}

// Harmonics and splits can share a sequence without riding the volume.
static void testLevels()
{
    double full = gateLevel(1.f, 0);
    for (float depth : {0.2f, 0.35f, 0.5f, 0.65f})
        CHECK(gateLevel(depth, 0) > full - (depth < 0.3f ? 13 : 11), "press %.2f: %.1f dB, full press %.1f dB", depth, gateLevel(depth, 0), full);
    for (double attack : {0.001, 0.002, 0.005, 0.02})
        CHECK(std::fabs(gateLevel(1.f, attack) - full) < 4, "%.0f ms attack: %.1f dB, gate %.1f dB", 1000 * attack, gateLevel(1.f, attack), full);
}

// The engine only resets itself when something blew up, so it never should: not
// with plain gates near an end of the string, nor with its outputs patched back in.
static void testNeverResets()
{
    for (float touch : {0.f, 0.02f, 0.5f, 0.95f, 0.98f, 1.f})
    {
        for (int note = -24; note <= 36; note += 3)
        {
            std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
            e->loose = 0.2f;
            bool blew = false;
            for (int i = 0; i < 96000; i++)
            {
                e->processMono(note / 12.f, touch, i % 12000 > 100 && i % 12000 < 6000 ? 1.f : 0.f, 0.f, 4);
                blew = blew || e->used == 0;
            }
            CHECK(!blew, "gates at touch %.2f, note %d blew up", touch, note);
        }
        std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
        e->loose = 0.2f;
        float voct[MAX_STRINGS], touches[MAX_STRINGS], press[MAX_STRINGS], in[MAX_STRINGS] = {};
        bool blew = false;
        for (int i = 0; i < 96000; i++)
        {
            for (int c = 0; c < MAX_STRINGS; c++)
                voct[c] = -1.5f + c * 0.29f, touches[c] = touch, press[c] = i % 12000 < 6000 ? 1.f : 0.f;
            e->processPoly(voct, touches, press, in, MAX_STRINGS);
            blew = blew || e->used == 0;
        }
        CHECK(!blew, "chords at touch %.2f blew up", touch);
    }

    std::mt19937 rng(11);
    std::uniform_real_distribution<float> u(-1.f, 1.f);
    for (int patch = 0; patch < 60; patch++)
    {
        std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f + 0.5f * u(rng));
        e->loose = std::fabs(u(rng));
        float knob[4], gain[4][2];
        for (int k = 0; k < 4; k++)
            knob[k] = u(rng), gain[k][0] = u(rng), gain[k][1] = u(rng);
        Outputs o = {0.f, 0.f};
        bool blew = false;
        for (int i = 0; i < 48000; i++)
        {
            float cv[4];
            for (int k = 0; k < 4; k++)
                cv[k] = 5.f * (gain[k][0] * o.front + gain[k][1] * o.behind);
            float touch = clampf(0.5f + 0.5f * knob[1] + 0.1f * cv[1], 0.f, 1.f);
            float press = clampf((i % 12000 < 6000 ? 1.f : 0.f) * std::fabs(knob[2]) + 0.1f * cv[2], 0.f, 1.f);
            o = e->processMono(2.f * knob[0] + cv[0], touch, press, cv[3], 1 + patch % MAX_ROUND_ROBIN);
            blew = blew || e->used == 0;
        }
        CHECK(!blew, "feedback patch %d blew up", patch);
    }
}

// A low note is as loud after a high one as after silence.
static void testLowAfterHigh()
{
    double loud[2];
    for (int high = 0; high < 2; high++)
    {
        std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
        Vec y;
        for (int i = 0; i < 48000; i++)
            y.push_back(e->processMono(voctOf(i < 24000 && high ? 220 : 55), 0.3f, i >= 24000 && i < 30000 ? 1.f : 0.f, 0.f, 2).front);
        loud[high] = decibels(rms(y, 48000, 0.505, 0.95));
    }
    CHECK(std::fabs(loud[1] - loud[0]) < 2, "low note: %.1f dB, after a high one %.1f dB", loud[0], loud[1]);
}

// One gate is one strike, and nothing plays without one.
static void testNoExtraNotes()
{
    // Vibrato at audio rate under a held finger isn't a stream of new notes.
    for (double rate : {50., 220.})
    {
        std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
        int hops = 0, last = 0;
        for (int i = 0; i < 48000; i++)
        {
            e->processMono(0.25f * (float)std::sin(2 * M_PI * rate * i / 48000.), 0.3f, 1.f, 0.f, 4);
            hops += e->current != last;
            last = e->current;
        }
        CHECK(hops <= 1, "%.0f Hz vibrato played %d notes", rate, hops);
    }
    // The pitch moves as a gate ends, and the next gate follows within a moment.
    for (int gap : {12, 24, 48, 67, 96})
    {
        std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
        int strikes = 0;
        float last = 0.f;
        for (int i = 0; i < 14400; i++)
        {
            e->processMono(i < 9600 ? -1.f : -0.5f, 0.3f, i > 480 && (i < 9600 || i >= 9600 + gap) ? 1.f : 0.f, 0.f, 4);
            strikes += e->strings[1].hammer > last + 0.1f;
            last = e->strings[1].hammer;
        }
        CHECK(strikes == 1, "a %d sample gap made %d strikes", gap, strikes);
    }
    // Back from poly to mono with the finger up.
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    float voct[2] = {-1.f, -1.f}, touch[2] = {0.3f, 0.3f}, none[2] = {};
    float most = 0.f;
    for (int i = 0; i < 48000; i++)
    {
        if (i >= 9600 && i < 38400)
            e->processPoly(voct, touch, none, none, 2);
        else
            e->processMono(i < 9600 ? 0.f : -1.f, 0.3f, i < 9600 ? 1.f : 0.f, 0.f, 4);
        if (i >= 38400)
            most = std::max(most, std::max(e->strings[0].press, e->strings[1].press));
    }
    CHECK(most < 0.01f && e->current == 0, "poly to mono: press %.2f, string %d", most, e->current);
    // A swell cut short by a new note doesn't go off when its string is next used.
    e = makeEngine(48000.f, 0.5f);
    float wound = 0.f, struck = 0.f;
    for (int i = 0; i < 36000; i++)
    {
        e->processMono(i >= 1440 && i < 24000 ? -0.5f : -1.f, 0.3f, i < 1440 ? i / 2880.f : 0.f, 0.f, 2);
        const String &s = e->strings[0];
        if (i == 12000)
            wound = s.strain + s.strainPluck;
        if (i > 24000)
            struck = std::max(struck, s.hammer + std::fabs(s.pluck));
    }
    CHECK(wound > 0.1f && e->current == 0 && struck < 0.01f, "a swell left %.3f, which struck %.3f later", wound, struck);
}

// Audio-rate pitch modulation must not pump energy into a string.
static void testPitchModulation()
{
    const double CASES[][4] = {{1, 2, 5698, 2}, {1, 0, 9126, 1}, {0.5, 1, 390, 2}, {0.5, 0, 1700, 0.5}, {1, -1, 60, 1}};
    for (auto &c : CASES)
    {
        std::unique_ptr<Engine> e = makeEngine(48000.f, (float)c[0]);
        double peak = 0, early = 0;
        for (int i = 0; i < 48000 * 7; i++)
        {
            double now = i / 48000.;
            float voct = (float)(c[1] + c[3] * std::sin(2 * M_PI * std::fmod(c[2] * now, 1.)));
            e->processMono(voct, 0.3f, now > 0.01 && now < 0.05 ? 1.f : 0.f, 0.f, 1);
            double here = std::fabs(e->strings[0].toNut.at(1));
            if (now > 0.05)
                (now < 0.5 ? early : peak) = std::max(now < 0.5 ? early : peak, here);
        }
        CHECK(early < 5 && peak <= early && peak > 0, "FM %.0f Hz by %.1f oct: rail peak %g, then %g", c[2], c[3], early, peak);
    }
}

static void testInputOffsetAndHum()
{
    // A steady 5 V on IN leaves the tuning alone.
    double cents[2];
    for (int dc = 0; dc < 2; dc++)
    {
        std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
        Vec y;
        for (int i = 0; i < 96000; i++)
            y.push_back(e->processMono(voctOf(110), 0.3f, i > 48000 && i < 49000 ? 1.f : 0.f, 5.f * dc, 1).front);
        cents[dc] = centsOff(y, 48000, 110, 1.1, 1.9);
    }
    CHECK(std::fabs(cents[1] - cents[0]) <= 2, "DC on IN moves the pitch from %.0f to %.0f cents", cents[0], cents[1]);
    // 25 mV of hum on PRESS is silent.
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    Vec y;
    for (int i = 0; i < 96000; i++)
        y.push_back(e->processMono(voctOf(110), 0.3f, std::max(0.f, 0.0025f * (float)std::sin(2 * M_PI * 110 * i / 48000.)), 0.f, 1).front);
    CHECK(decibels(rms(y, 48000, 1, 2)) < -50, "hum on PRESS: %.1f dB", decibels(rms(y, 48000, 1, 2)));
}

// Each poly channel has its own pitch, finger and input, and one IN cable is about
// as loud however many strings it shakes.
static void testPoly()
{
    float voct[3] = {voctOf(110), voctOf(146.83), voctOf(196)}, touch[3] = {touchOf(0.4), touchOf(0.5), touchOf(0.3)};
    float press[3] = {0, 1, 0}, in[3] = {0, 0, 0};
    std::unique_ptr<Engine> e = makeEngine(48000.f, 0.5f);
    Vec y;
    for (int i = 0; i < 48000; i++)
        y.push_back(e->processPoly(voct, touch, press, in, 3).front);
    CHECK(level(y, 48000, 293.66, 0.2, 0.9) > 0.01, "channel 2's split is missing");
    CHECK(energy(e->strings[1], 160) > 20 * std::max(energy(e->strings[0], 210), energy(e->strings[2], 110)), "press reached other channels");
    double loud[2];
    for (int n = 0; n < 2; n++)
    {
        e = makeEngine(48000.f, 0.5f);
        y.clear();
        Rng noise;
        float v[8], t[8], p[8], x[8];
        for (int i = 0; i < 48000; i++)
        {
            float shared = 3.f * noise.bipolar();
            for (int c = 0; c < 8; c++)
                v[c] = -1.f + c * 0.21f, t[c] = 0.4f, p[c] = 0.f, x[c] = shared;
            y.push_back(e->processPoly(v, t, p, x, n ? 8 : 1).front);
        }
        loud[n] = decibels(rms(y, 48000, 0.5, 1));
    }
    CHECK(std::fabs(loud[0] - loud[1]) < 6 && loud[0] > -40, "IN: %.1f dB on 1 string, %.1f dB on 8", loud[0], loud[1]);
}

// Louder or quieter by sample rate would mean the physics isn't in seconds.
static void testSampleRates()
{
    double reference = 0;
    for (float rate : {48000.f, 44100.f, 96000.f, 192000.f})
    {
        if (110.f < rate / (2 * (RAIL_SIZE - 8)))
            continue;
        Take t = play(rate, 0.5f, 110, 0.3, 1.f, 0.05, 1.6);
        double l = decibels(rms(t.front, rate, 0.1, 0.6)), tail = decibels(rms(t.front, rate, 1.1, 1.6));
        if (rate == 48000.f)
            reference = l - tail;
        CHECK(l > -30 && l < -5, "%.0f Hz: level %.1f dB", rate, l);
        CHECK(std::fabs(l - tail - reference) < 6, "%.0f Hz: decays %.1f dB, 48 kHz %.1f dB", rate, l - tail, reference);
        // Once the sharp start of a hard hit has settled.
        double cents = centsOff(t.front, rate, 110, 1.0, 1.6);
        CHECK(std::fabs(cents) <= 4, "%.0f Hz: %.0f cents out of tune", rate, cents);
    }
}

// Everything moving at once at audio rate, loud input, outputs fed back in.
static void testAbuse()
{
    std::mt19937 rng(2);
    std::uniform_real_distribution<float> u(0.f, 1.f);
    for (float rate : {11025.f, 44100.f, 96000.f, 768000.f})
        for (int mode = 0; mode < 6; mode++)
        {
            std::unique_ptr<Engine> e = makeEngine(rate, u(rng));
            float peak = 0, rail = 0, fed = 0;
            float voct[MAX_STRINGS], touch[MAX_STRINGS], press[MAX_STRINGS], in[MAX_STRINGS];
            for (int i = 0; i < 150000; i++)
            {
                if (mode == 5 && i % 16 == 0)
                    e->setBox(u(rng));
                for (int c = 0; c < MAX_STRINGS; c++)
                {
                    voct[c] = mode & 1 ? u(rng) * 14.f - 7.f : -3.f + c * 0.3f;
                    touch[c] = u(rng);
                    press[c] = mode & 2 ? (float)(i / 3 & 1) : u(rng);
                    in[c] = mode >= 3 ? 10.f * fed : u(rng) * 24.f - 12.f;
                }
                Outputs o = mode == 4 ? e->processMono(voct[0], touch[0], press[0], in[0], 4)
                                      : e->processPoly(voct, touch, press, in, 1 + (i / 5000) % MAX_STRINGS);
                fed = o.front + o.behind;
                peak = std::max(peak, std::max(std::fabs(o.front), std::fabs(o.behind)));
                for (int c = 0; c < MAX_STRINGS; c++)
                    rail = std::max(rail, std::fabs(e->strings[c].toNut.at(1)));
                if (!std::isfinite(fed))
                    break;
            }
            CHECK(std::isfinite(fed) && peak <= 2.f && rail < 60.f, "rate %.0f mode %d: peak %g, rail %g", rate, mode, peak, rail);
        }
}

int main()
{
    testFingerOnlyTakes();
    testOpenTuning();
    testHarmonics();
    testSplit();
    for (double fraction : {0.2, 1 / 3., 0.37, 0.4, 0.5, 0.75})
        testChoke(fraction);
    testSlowPress();
    testHopAndLift();
    testLoose();
    testCrack();
    testEnds();
    testInputFocus();
    testWood();
    testQuirks();
    testBox();
    testSnap();
    testSilence();
    testRotation();
    testUntidyPitch();
    testNeverResets();
    testLowAfterHigh();
    testNoExtraNotes();
    testLevels();
    testPitchModulation();
    testInputOffsetAndHum();
    testPoly();
    testSampleRates();
    testAbuse();
    std::printf("%ld checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
