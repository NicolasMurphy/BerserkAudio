// Mr Finger's engine: strings on a shared wooden box, played only by a finger.
//
// Each string is two delay lines, one per direction of travel, between a bridge
// (which is the box) and a nut. The finger is a damper at any point along it.
// What it does depends only on how hard it presses:
//   lightly   it soaks up every harmonic that moves under it, leaving the rest
//   halfway   it soaks up nearly everything
//   fully     nothing gets past, so one string becomes two
// The finger's grip can only take energy out, whatever it does and however fast
// it moves, so TOUCH and PRESS are safe at audio rate. See holdString().
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mrfinger
{

static constexpr float PI = 3.14159265359f;

#ifdef METAMODULE
static constexpr int MAX_STRINGS = 6;
static constexpr int RAIL_SIZE = 2048; // powers of two
static constexpr int AIR_SIZE = 8192;
#else
static constexpr int MAX_STRINGS = 16;
static constexpr int RAIL_SIZE = 8192;
static constexpr int AIR_SIZE = 32768;
#endif
static constexpr int MAX_ROUND_ROBIN = 6;
static constexpr int NUM_MODES = 10;
static constexpr int NUM_AIR = 4;

// A jump this big (in octaves) moves to the next string once the pitch has held
// still for SETTLE seconds. Slides longer than a few milliseconds bend.
static constexpr float JUMP = 0.8f / 12.f;
static constexpr float SETTLE = 0.001f;
// A press waits for the pitch to settle, so that a gate arriving a little ahead of
// its pitch doesn't land on the previous note's string.
static constexpr float PRESS_DELAY = 0.0015f;
// Pitch still moving after this long, or already moving before it jumped, bends.
static constexpr float RESTLESS = 0.004f;

inline float clampf(float x, float lo, float hi) { return std::max(lo, std::min(hi, x)); }

inline float flushed(float x) { return std::fabs(x) < 1e-15f ? 0.f : x; }

// Straight up to 1, then levels off below 2, so 5 V a unit stays within 10 V.
inline float softOut(float x)
{
    float a = std::fabs(x);
    if (a <= 1.f)
        return x;
    float y = 2.f - 1.f / a;
    return x < 0.f ? -y : y;
}

struct Rng
{
    uint32_t state = 0x9e3779b9u;
    float bipolar()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float)(state >> 8) * (2.f / 16777216.f) - 1.f;
    }
};

// Third-order Lagrange weights for a point f of the way from the second to the
// third of four samples.
inline void lagrangeWeights(float f, float *w)
{
    float a = f + 1.f, b = f, c = f - 1.f, d = f - 2.f;
    w[0] = b * c * d * (-1.f / 6.f);
    w[1] = a * c * d * 0.5f;
    w[2] = a * b * d * -0.5f;
    w[3] = a * b * c * (1.f / 6.f);
}

// Delay 1 is the newest sample. Finger and end reads all address it by delay.
template <int SIZE>
struct Line
{
    float data[SIZE] = {};
    int head = 0;

    float &at(int delay) { return data[(head - delay) & (SIZE - 1)]; }

    void push(float x)
    {
        data[head] = flushed(x);
        head = (head + 1) & (SIZE - 1);
    }

    float linear(float delay)
    {
        int i = (int)delay;
        float f = delay - (float)i;
        return at(i) * (1.f - f) + at(i + 1) * f;
    }

    // Its gain never exceeds 1, so it can't feed a loop.
    float lagrange(float delay)
    {
        int i = (int)delay;
        float w[4];
        lagrangeWeights(delay - (float)i, w);
        return at(i - 1) * w[0] + at(i) * w[1] + at(i + 1) * w[2] + at(i + 2) * w[3];
    }

    void clear() { std::fill(data, data + SIZE, 0.f); }
};

// The finger's grip, from 0 (off the string) to 1 (the string is cut in two).
// The lower half of PRESS is all light touches, where small differences matter.
// Above that it passes through a muted split to a clean one at 0.9, so a gate
// needn't be exact.
inline float gripFor(float press)
{
    if (press <= 0.5f)
        return press * (0.04f + 0.72f * press);
    if (press <= 0.7f)
        return 0.2f + 2.f * (press - 0.5f);
    if (press >= 0.9f)
        return 1.f;
    return 1.f - 0.4f * std::pow(0.005f, (press - 0.7f) / 0.2f);
}

// Between a touch and a split the whole pad of the finger lies on the string, so
// not even a harmonic with a still point under the tip gets through.
inline float padFor(float press)
{
    float p = clampf((press - 0.52f) / 0.33f, 0.f, 1.f);
    return 2.f * p * (1.f - p);
}

// How much a press has delivered by the time it reaches a given depth: to the
// string under the finger, and to the other hand's pluck near the bridge.
inline float hammerFor(float press) { return 0.9f * press * press; }
inline float pluckFor(float press)
{
    // Deaf to a few hundredths of a volt, so that hum on a cable can't play it.
    float p = clampf(press - 0.005f, 0.f, 0.6f);
    return 1.05f * p / std::sqrt(p + 0.01f);
}

// The finger soaks up most of a light touch's pluck, so it is plucked harder.
inline float lightFor(float press) { return 1.f + 1.0f * clampf(5.f * (0.75f - press), 0.f, 1.f); }

// Volts to the engine's units, levelling off so that patching an output back
// into IN howls instead of running away.
inline float softIn(float volts)
{
    float x = clampf(volts * 0.1f, -3.f, 3.f);
    return x * (27.f + x * x) / (27.f + 9.f * x * x);
}

// Where TOUCH puts the finger, as a fraction of the string from the bridge.
inline float fractionFor(float touch) { return 0.03f + 0.94f * touch; }

// The nearest fraction of the string where a harmonic has a still point, up to
// the seventh. Pressed hard, these give the halves a simple ratio.
inline float snapTouch(float touch)
{
    float want = fractionFor(touch), best = 0.5f;
    for (int n = 3; n <= 7; n++)
        for (int k = 1; k < n; k++)
        {
            float node = (float)k / (float)n;
            if (std::fabs(node - want) < std::fabs(best - want))
                best = node;
        }
    return (best - 0.03f) / 0.94f;
}

struct String
{
    Line<RAIL_SIZE> toNut, toBridge;
    float voct = 0.f;
    float f0 = 261.6256f;
    float lag = 0.f; // the loss filter's delay at each end, in samples
    float length = 100.f; // bridge to nut, in samples
    float targetLength = 100.f;
    float lossGain = 0.99f, lossPole = 0.2f;
    float bridgeLoss = 0.f, nutLoss = 0.f;
    float press = 0.f, touch = 0.5f, grip = 0.f, pad = 0.f;
    float aim = 0.5f; // the last TOUCH asked for, to tell a hop from a slide
    float hammer = 0.f, hammerRate = 0.02f;
    float pluck = 0.f, pluckRate = 0.06f;
    float lift = 0.f;
    // What a slow press has built up and the skin is still holding back.
    float strain = 0.f, strainPluck = 0.f, fastest = 0.f, sinceSlip = 0.f, patience = 0.08f;
    float tension = 0.f;
    float shake = 0.f; // where the string's own motion has pushed the finger
    float offset = 0.f; // DC on IN
    float saddle = 0.f; // IN, dulled by the wood on its way to the string
    int winding = 0;

    void clear()
    {
        toNut.clear();
        toBridge.clear();
        bridgeLoss = nutLoss = press = grip = pad = hammer = pluck = lift = strain = strainPluck = fastest = sinceSlip = tension = shake = offset = saddle = 0.f;
    }
};

struct Outputs
{
    float front, behind;
};

struct Engine
{
    String strings[MAX_STRINGS];
    Line<AIR_SIZE> air[NUM_AIR];
    float airLoss[NUM_AIR] = {};
    float airGain[NUM_AIR] = {};
    float airLength = 100.f, airTarget = 100.f;

    float modeG[NUM_MODES] = {}, modeK[NUM_MODES] = {}, modeA[NUM_MODES] = {}, modeBase[NUM_MODES] = {};
    float modeW[NUM_MODES] = {}, modeLoud[NUM_MODES] = {};
    float modeS1[NUM_MODES] = {}, modeS2[NUM_MODES] = {};

    float sampleRate = 48000.f;
    // How loosely the finger is held, 0 to 1. A loose finger is shaken along the
    // string by the string, so the two halves bend each other.
    float loose = 0.f;
    float box = -1.f;
    float knock = 0.f; // force still to be delivered to the box
    float scuff = 0.f; // skin noise, through the wood
    float clack = 0.f; // skin noise, heard directly
    float squeeze = 0.f; // how far the finger has squashed the box
    unsigned squeezeCount = 0;
    float hpFront = 0.f, hpBehind = 0.f;
    int current = 0; // the string under the finger, when there is one pitch
    int used = 0;
    Line<2048> pressed, heard; // recent PRESS and pitch
    int unsettled = 0;
    float lowest = 0.f; // PRESS as the last gate ended, for `late`
    bool late = false; // the finger got here as the gate was ending
    Rng rng;

    void reset()
    {
        for (int i = 0; i < MAX_STRINGS; i++)
            strings[i].clear();
        for (int i = 0; i < NUM_AIR; i++)
        {
            air[i].clear();
            airLoss[i] = 0.f;
        }
        for (int m = 0; m < NUM_MODES; m++)
            modeS1[m] = modeS2[m] = 0.f;
        knock = scuff = clack = squeeze = hpFront = hpBehind = 0.f;
        current = used = 0;
        pressed.clear();
        unsettled = 0;
        late = false;
    }

    void setSampleRate(float rate)
    {
        if (rate == sampleRate && box >= 0.f)
            return;
        sampleRate = rate;
        reset();
        box = -1.f;
    }

    // 0 is a matchbox, 1 a cave. A small box takes the strings' energy quickly
    // and is loud about it, like a banjo. A big one lets them ring.
    void setBox(float value)
    {
        value = clampf(value, 0.f, 1.f);
        if (std::fabs(value - box) < 1e-4f)
            return;
        bool first = box < 0.f;
        box = value;
        // Modes of a steel-string guitar's air and top, then scaled.
        static const float HZ[NUM_MODES] = {98.f, 187.f, 226.f, 371.f, 438.f, 552.f, 689.f, 861.f, 1130.f, 1490.f};
        static const float Q[NUM_MODES] = {14.f, 22.f, 28.f, 30.f, 34.f, 30.f, 28.f, 26.f, 22.f, 18.f};
        static const float WEIGHT[NUM_MODES] = {1.f, 1.5f, 0.9f, 0.8f, 0.7f, 0.6f, 0.6f, 0.5f, 0.45f, 0.4f};
        float scale = std::pow(2.f, 2.f - 4.f * box);
        for (int m = 0; m < NUM_MODES; m++)
        {
            float f = std::min(HZ[m] * scale, sampleRate * 0.45f);
            modeBase[m] = std::tan(PI * f / sampleRate);
            modeG[m] = modeBase[m] * (1.f + squeeze);
            modeK[m] = 1.f / (Q[m] * (0.6f + 0.8f * box));
            modeA[m] = 1.f / (1.f + modeG[m] * (modeG[m] + modeK[m]));
            // Falls with frequency, so that no mode drains a note landing on it much
            // faster than another: a wolf note, not a dead one.
            modeW[m] = std::min(0.016f, 0.0075f * WEIGHT[m] * 187.f / f);
            modeLoud[m] = 0.9f * modeK[m] * std::min(1.f, WEIGHT[m] * WEIGHT[m]);
        }
        static const float RATIO[NUM_AIR] = {1.f, 1.327f, 1.619f, 1.931f};
        float seconds = 0.0004f * std::pow(100.f, box);
        airTarget = seconds * sampleRate;
        if (first)
            airLength = airTarget;
        float decay = 0.06f * std::pow(45.f, box);
        for (int i = 0; i < NUM_AIR; i++)
            airGain[i] = std::pow(10.f, -3.f * seconds * RATIO[i] / decay);
        for (int i = 0; i < MAX_STRINGS; i++)
            tune(strings[i], strings[i].voct, false);
    }

    int ago(float seconds) { return std::max(1, std::min(2047, (int)(seconds * sampleRate))); }

    void tune(String &s, float voct, bool snap)
    {
        s.voct = voct;
        float f0 = clampf(261.6256f * std::pow(2.f, clampf(voct, -10.f, 8.f)), sampleRate / (2.f * (RAIL_SIZE - 8)),
                          sampleRate / 14.f);
        float low = 110.f / f0;
        float decay = (1.2f + 12.f * std::max(box, 0.f)) * std::pow(low, 0.35f);
        s.lossGain = std::pow(10.f, -1.5f / (decay * f0));
        // One-pole lowpass whose loss per second at a given frequency doesn't
        // depend on the sample rate.
        float ratio = sampleRate / 48000.f;
        float k = clampf((0.30f - 0.16f * std::max(box, 0.f)) * low, 0.01f, 1.2f) * ratio * ratio;
        s.lossPole = ((2.f * k + 1.f) - std::sqrt(4.f * k + 1.f)) / (2.f * k);
        s.f0 = f0;
        s.pluckRate = std::min(1.f, std::max(3000.f, 10.f * f0) / sampleRate);
        float w = 2.f * PI * f0 / sampleRate;
        s.lag = std::atan2(s.lossPole * std::sin(w), 1.f - s.lossPole * std::cos(w)) / w;
        s.targetLength = clampf(0.5f * sampleRate / f0 - s.lag, 5.f, (float)(RAIL_SIZE - 4));
        if (snap)
        {
            // Any string gained is silent, not an old recording of itself.
            for (int k = (int)s.length + 1; k <= (int)s.targetLength + 3; k++)
                s.toNut.at(k) = s.toBridge.at(k) = 0.f;
            s.length = s.targetLength;
        }
    }

    void hit(String &s, float hammer, float pluck)
    {
        s.hammer = std::min(1.5f, s.hammer + hammer);
        s.pluck = std::min(1.5f, s.pluck + pluck);
        // Harder is a shorter blow, and no blow outlasts a short string.
        s.hammerRate = std::min(1.f, std::max(1000.f / (1.6f - 1.1f * s.press), 4.f * s.f0) / sampleRate);
    }

    // Moves the finger. A press lands a hammer blow under the finger and lets the
    // other hand pluck near the bridge: mostly the pluck for a light touch, mostly
    // the hammer for a hard one. A slow press sticks and slips its way down like
    // creaking wood. Letting go snaps the string, hopping along it strikes again.
    void moveFinger(String &s, float touch, float press, bool playing)
    {
        press = clampf(press, 0.f, 1.f);
        touch = clampf(touch, 0.f, 1.f);
        float rate = std::min(1.f, 10000.f / sampleRate);
        float was = s.press;
        s.press += (press - s.press) * rate;
        s.touch += (touch - s.touch) * rate;
        s.grip = gripFor(s.press);
        s.pad = padFor(s.press);

        float rise = s.press - was;
        if (!playing)
            return;
        if (rise > 0.f)
        {
            float hammer = hammerFor(s.press) - hammerFor(was), pluck = pluckFor(s.press) - pluckFor(was);
            if (rise * sampleRate > 3000.f)
                hit(s, hammer, lightFor(press) * pluck);
            else
            {
                s.strain += hammer;
                s.strainPluck += pluck;
                s.fastest = std::max(s.fastest, rise);
            }
            knock = std::min(2.f, knock + 0.6f * rise);
            scuff = std::min(1.f, scuff + 0.1f * rise);
            clack = std::min(1.f, clack + s.press * s.press * rise);
        }
        else if (rise < 0.f)
            s.lift = std::min(1.5f, s.lift - 1.1f * rise * was);

        float held = s.strain + s.strainPluck;
        s.sinceSlip = held > 0.f ? s.sinceSlip + 1.f / sampleRate : 0.f;
        if (held > 1e-4f && (rise < 0.25f * s.fastest || (held > 0.04f && s.sinceSlip > s.patience)))
        {
            // Spread over many slips a press would lose most of its force.
            float gather = 1.f + 0.7f * std::min(1.f, 20.f * s.sinceSlip);
            hit(s, gather * s.strain, gather * lightFor(s.press) * s.strainPluck);
            s.patience = 0.08f + 0.04f * rng.bipolar();
            s.strain = s.strainPluck = s.fastest = s.sinceSlip = 0.f;
        }

        float hop = std::fabs(touch - s.aim);
        s.aim = touch;
        if (hop * sampleRate > 720.f)
        {
            float part = std::min(1.f, 6.f * hop);
            hit(s, part * hammerFor(s.press), part * 0.5f * lightFor(s.press) * pluckFor(s.press));
        }

        // Windings passing under a sliding finger.
        int winding = (int)(s.touch * 700.f);
        int crossed = std::abs(winding - s.winding);
        s.winding = winding;
        if ((crossed & 1) && (crossed == 1 || (float)crossed * sampleRate < 384000.f))
            s.pluck += 0.03f * s.grip * ((winding & 1) ? 1.f : -1.f);
    }

    // The finger. `moving` is the string's velocity under it, read with weights w
    // from both lines. Taking away c * moving * w changes the string's energy by
    // -c * moving^2 * (2 - c * |w|^2), which is never positive while c <= 2 / |w|^2.
    static void holdString(String &s, float position, float grip)
    {
        int a = (int)position, b = (int)(s.length - position);
        float wa[4], wb[4], moving = 0.f, norm = 0.f;
        lagrangeWeights(position - (float)a, wa);
        lagrangeWeights(s.length - position - (float)b, wb);
        for (int k = 0; k < 4; k++)
        {
            moving += s.toNut.at(a - 1 + k) * wa[k] + s.toBridge.at(b - 1 + k) * wb[k];
            norm += wa[k] * wa[k] + wb[k] * wb[k];
        }
        float push = -2.f * grip / norm * moving;
        for (int k = 0; k < 4; k++)
        {
            s.toNut.at(a - 1 + k) += push * wa[k];
            s.toBridge.at(b - 1 + k) += push * wb[k];
        }
    }

    // Adds x to the string's motion at a point, for both directions of travel.
    void strike(String &s, float position, float x)
    {
        int i = (int)position, j = (int)(s.length - position);
        float f = position - (float)i, g = s.length - position - (float)j;
        s.toNut.at(i) += x * (1.f - f);
        s.toNut.at(i + 1) += x * f;
        s.toBridge.at(j) += x * (1.f - g);
        s.toBridge.at(j + 1) += x * g;
    }

    // One pitch, shared out between up to `count` strings so notes ring over each
    // other. A bend stays on its string and a jump moves to the next.
    Outputs processMono(float voct, float touch, float press, float in, int count)
    {
        count = std::max(1, std::min(count, std::min(MAX_STRINGS, (int)MAX_ROUND_ROBIN)));
        bool fresh = used == 0;
        float now = press;
        pressed.push(press);
        heard.push(voct);
        if (count > 1)
            press = pressed.at(ago(PRESS_DELAY));
        float before = fresh ? voct : heard.at(ago(SETTLE));
        if (fresh)
        {
            for (int i = 0; i < ago(2.f * SETTLE) + 1; i++)
                heard.push(voct);
            tune(strings[current], voct, true);
        }
        if (current >= count)
            current = 0;
        if (used != count)
        {
            for (int i = used; i < count; i++)
            {
                strings[i].clear();
                tune(strings[i], voct, true);
            }
            used = count;
        }
        float move = std::fabs(voct - strings[current].voct);
        if (count == 1)
            unsettled = 0;
        int limit = (int)(RESTLESS * sampleRate);
        // Already moving before this: a bend or modulation, not a step.
        if (unsettled == 0 && std::fabs(voct - before) > JUMP &&
            std::max(std::fabs(before - heard.at(ago(2.f * SETTLE))), std::fabs(before - heard.at(ago(1.37f * SETTLE)))) > 0.15f / 12.f)
            unsettled = limit;
        if (count > 1 && std::fabs(voct - before) > JUMP && unsettled < limit)
        {
            // On its way somewhere: leave the old note as it was.
            if (unsettled++ == 0)
                tune(strings[current], before, false);
        }
        else if (count > 1 && move > JUMP && unsettled > 0 && unsettled < (int)(RESTLESS * sampleRate))
        {
            unsettled = 0;
            current = (current + 1) % count;
            String &s = strings[current];
            s.press = 0.f; // the finger arrives fresh, so it strikes
            s.strain = s.strainPluck = s.fastest = s.sinceSlip = 0.f;
            s.touch = s.aim = clampf(touch, 0.f, 1.f);
            s.winding = (int)(s.touch * 700.f);
            tune(s, voct, true);
            lowest = now;
            for (int k = ago(PRESS_DELAY); k > 0; k--)
                lowest = std::min(lowest, pressed.at(k));
            late = lowest < 0.5f * press;
        }
        else
        {
            if (std::fabs(voct - before) <= JUMP)
                unsettled = 0;
            if (move > 1e-6f)
                tune(strings[current], voct, false);
        }
        // A gate that ended as the pitch moved on was meant for the last note.
        if (late)
        {
            late = press > 1.1f * lowest + 0.01f;
            press = std::min(press, lowest);
        }
        for (int i = 0; i < count; i++)
        {
            if (i == current)
                moveFinger(strings[i], touch, press, true);
            else
                moveFinger(strings[i], strings[i].touch, 0.f, false);
        }
        float ins[MAX_STRINGS];
        // The string under the finger hears the most, so PRESS and TOUCH shape IN.
        std::fill(ins, ins + count, (0.3f - 0.2f * strings[current].grip) * softIn(in));
        ins[current] = softIn(in);
        return process(ins, count, ins[current]);
    }

    // One string per channel, all on the same box.
    Outputs processPoly(const float *voct, const float *touch, const float *press, const float *in, int count)
    {
        count = std::max(1, std::min(count, (int)MAX_STRINGS));
        for (int i = 0; i < count; i++)
        {
            if (i >= used)
            {
                strings[i].clear();
                tune(strings[i], voct[i], true);
            }
            else if (std::fabs(voct[i] - strings[i].voct) > 1e-6f)
                tune(strings[i], voct[i], false);
            moveFinger(strings[i], touch[i], press[i], true);
        }
        used = count;
        current = 0;
        // Keep mono mode's memory current, for when the cable changes.
        pressed.push(press[0]);
        heard.push(voct[0]);
        unsettled = 0;
        late = false;
        float ins[MAX_STRINGS];
        // Shared out, so that more channels isn't simply louder.
        float sum = 0.f, share = 1.f / std::sqrt((float)count);
        for (int i = 0; i < count; i++)
        {
            ins[i] = share * softIn(in[i]);
            sum += ins[i];
        }
        return process(ins, count, share * sum);
    }

    // in: what shakes each string's end. inSum: what shakes the box.
    Outputs process(const float *in, int count, float inSum)
    {
        float bridgeIn[MAX_STRINGS];
        float force = 0.f;
        float nutForce = 0.f;
        float glide = std::min(1.f, 1000.f / sampleRate);

        for (int i = 0; i < count; i++)
        {
            String &s = strings[i];
            // Big swings stretch the string sharp, then it settles. The finger is placed
            // on the string as it is read, so it never touches waves that already left.
            float before = s.length;
            s.length += std::min((s.targetLength * (1.f - 0.15f * std::min(s.tension, 0.2f)) - s.length) * glide, 0.5f);

            // Each end's filter delay counts as string, so the two halves' pitches
            // are exact fractions of the whole.
            float whole = s.length + s.lag;
            float position = clampf((fractionFor(s.touch) + s.shake) * whole - 0.5f * s.lag, 2.f, s.length - 2.f);
            if (s.grip > 1e-6f)
                holdString(s, position, s.grip);
            if (s.pad > 1e-4f)
            {
                float inward = position < 0.5f * whole ? 0.06f : -0.06f;
                holdString(s, clampf(position + inward * whole, 2.f, s.length - 2.f), s.pad);
            }
            if (s.hammer > 1e-7f)
            {
                // A blow beside a rigid end can't move the string far.
                float give = std::min(1.f, 8.f * std::min(position, s.length - position) / s.length);
                strike(s, position, s.hammer * give);
                s.hammer -= s.hammer * s.hammerRate;
            }
            if (s.lift > 1e-7f)
            {
                strike(s, position, -s.lift);
                s.lift -= s.lift * s.pluckRate;
            }
            if (std::fabs(s.pluck) > 1e-7f)
            {
                strike(s, clampf(0.13f * whole, 2.f, s.length - 2.f), s.pluck);
                s.pluck -= s.pluck * s.pluckRate;
            }

            // A string getting longer is read more slowly than it was written, which
            // plays some of it twice. The fade takes that extra energy back out, or
            // fast pitch modulation would pump the string up without limit.
            float fade = std::sqrt(clampf(1.f - (s.length - before), 0.f, 1.f));
            float atBridge = fade * s.toBridge.lagrange(s.length);
            float atNut = fade * s.toNut.lagrange(s.length);
            s.tension += (atNut * atNut - s.tension) * (20.f / sampleRate);

            s.bridgeLoss = flushed(atBridge * s.lossGain * (1.f - s.lossPole) + s.bridgeLoss * s.lossPole);
            s.nutLoss = flushed(atNut * s.lossGain * (1.f - s.lossPole) + s.nutLoss * s.lossPole);
            s.toBridge.push(-s.nutLoss);
            // Each half pushes the finger towards the other.
            float shove = 0.04f * loose * std::sqrt(loose) * clampf(s.bridgeLoss + s.nutLoss, -1.f, 1.f);
            s.shake += (shove - s.shake) * std::min(1.f, 6000.f / sampleRate);
            nutForce += 2.f * s.nutLoss;
            bridgeIn[i] = s.bridgeLoss;
            force += 2.f * s.bridgeLoss;
        }

        // The box: a velocity for the bridge that answers the total force on it,
        // solved without a delay so the strings and wood trade energy exactly.
        float hiss = std::sqrt(sampleRate / 48000.f); // the same noise per hertz at any rate
        float noise = hiss * scuff * rng.bipolar();
        scuff -= scuff * std::min(1.f, 250.f / sampleRate);
        float push = force + 2.5f * inSum + 8.f * knock + 10.f * noise;
        knock -= knock * std::min(1.f, 1500.f / sampleRate);
        // A hard press squeezes the box, and its pitch rises until the finger lets go.
        float most = 0.f;
        for (int i = 0; i < count; i++)
            most = std::max(most, strings[i].grip);
        squeeze += (0.5f * most * most - squeeze) * (60.f / sampleRate);
        if ((++squeezeCount & 15) == 0)
            for (int m = 0; m < NUM_MODES; m++)
            {
                modeG[m] = modeBase[m] * (1.f + squeeze);
                modeA[m] = 1.f / (1.f + modeG[m] * (modeG[m] + modeK[m]));
            }

        float direct = 0.f, held = 0.f;
        for (int m = 0; m < NUM_MODES; m++)
        {
            float w = modeW[m] * modeK[m] * modeA[m];
            direct += w * modeG[m];
            held += w * (modeS1[m] - modeG[m] * modeS2[m]);
        }
        float bridge = (held + direct * push) / (1.f + direct * (float)count);
        float net = push - bridge * (float)count;
        float woodFront = 0.f, woodBehind = 0.f;
        for (int m = 0; m < NUM_MODES; m++)
        {
            float band = modeA[m] * (modeS1[m] + modeG[m] * (net - modeS2[m]));
            float low = modeS2[m] + modeG[m] * band;
            modeS1[m] = flushed(2.f * band - modeS1[m]);
            modeS2[m] = flushed(2.f * low - modeS2[m]);
            float loud = band * modeLoud[m];
            woodFront += loud;
            woodBehind += (m & 1) ? -loud : loud;
        }
        for (int i = 0; i < count; i++)
        {
            String &s = strings[i];
            // Without this a steady voltage would lean on the string and detune it.
            s.offset = flushed(s.offset + (in[i] - s.offset) * (60.f / sampleRate));
            s.saddle = flushed(s.saddle + (in[i] - s.offset - s.saddle) * std::min(1.f, 5000.f / sampleRate));
            s.toNut.push(bridge - bridgeIn[i] + 0.35f * s.saddle + 0.05f * noise);
        }

        float crack = 1.2f * hiss * clack * rng.bipolar();
        clack -= clack * std::min(1.f, 400.f / sampleRate);
        float front = (force - bridge * (float)count) * 0.32f + woodFront + crack;
        float behind = nutForce * 0.32f + woodBehind - 0.6f * crack;

        // The air inside.
        static const float RATIO[NUM_AIR] = {1.f, 1.327f, 1.619f, 1.931f};
        airLength += (airTarget - airLength) * (20.f / sampleRate);
        float taps[NUM_AIR], sum = 0.f;
        for (int i = 0; i < NUM_AIR; i++)
        {
            float tap = air[i].linear(clampf(airLength * RATIO[i] / (1.f + squeeze), 1.f, (float)(AIR_SIZE - 2)));
            airLoss[i] = flushed(airLoss[i] + (tap - airLoss[i]) * std::min(1.f, 22000.f / sampleRate));
            taps[i] = airLoss[i] * airGain[i];
            sum += taps[i];
        }
        for (int i = 0; i < NUM_AIR; i++)
            air[i].push(((i & 1) ? behind : front) + taps[i] - 0.5f * sum);
        float room = 0.3f + 0.3f * box;
        front += room * (taps[0] + taps[2]);
        behind += room * (taps[1] + taps[3]);

        float dc = 60.f / sampleRate;
        hpFront += (front - hpFront) * dc;
        hpBehind += (behind - hpBehind) * dc;
        Outputs out = {softOut(front - hpFront), softOut(behind - hpBehind)};
        // Only a bug gets here, and the tests look for one. Without this it would
        // silence the module until it was reloaded.
        if (!(std::fabs(front) + std::fabs(behind) < 1e9f))
        {
            reset();
            out.front = out.behind = 0.f;
        }
        return out;
    }
};

} // namespace mrfinger
