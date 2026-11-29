// Matherizer: each sample becomes f(g(x)), with f and g chosen from the
// equations in MatherizerEquations.hpp and n shared by both.

#include "plugin.hpp"
#include "MatherizerEquations.hpp"
#include <cmath>

struct Matherizer : Module
{
    enum ParamId
    {
        F_PARAM,
        N_PARAM,
        G_PARAM,
        PARAMS_LEN
    };
    enum InputId
    {
        IN_INPUT,
        F_CV_INPUT,
        N_CV_INPUT,
        G_CV_INPUT,
        INPUTS_LEN
    };
    enum OutputId
    {
        OUT_OUTPUT,
        OUTPUTS_LEN
    };

    // Level-neutral at any volume, so a quiet source isn't silenced.
    static constexpr int DEFAULT_F = matherizer::THUE_MORSE;
    // g(x) has one more step than f(x): plain x at position 0.
    static constexpr int G_STEPS = matherizer::NUM_EQUATIONS + 1;
    // Crossfade time when f, g or n changes.
    static constexpr float FADE_SECONDS = 0.005f;

    struct Setting
    {
        int f, g, n; // g = -1 is plain x
        bool operator!=(const Setting &o) const { return f != o.f || g != o.g || n != o.n; }
        float apply(float u) const { return matherizer::compose(f, g, u, n); }
    };
    Setting current = {DEFAULT_F, -1, 1};
    Setting previous = {DEFAULT_F, -1, 1}; // being faded out
    float fade = 1.f;                      // 1 == fully on `current`
    Setting selected = {DEFAULT_F, -1, 1};
    bool started = false;

    Matherizer()
    {
        config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN);
        std::vector<std::string> fLabels(matherizer::EQUATION_LABELS,
                                         matherizer::EQUATION_LABELS + matherizer::NUM_EQUATIONS);
        std::vector<std::string> gLabels(1, "x");
        gLabels.insert(gLabels.end(), fLabels.begin(), fLabels.end());
        configSwitch(F_PARAM, 0.f, (float)(matherizer::NUM_EQUATIONS - 1), (float)DEFAULT_F, "f(x)", fLabels);
        configParam(N_PARAM, 1.f, (float)matherizer::MAX_N, 1.f, "n");
        paramQuantities[N_PARAM]->snapEnabled = true;
        configSwitch(G_PARAM, 0.f, (float)(G_STEPS - 1), 0.f, "g(x)", gLabels);
        configInput(IN_INPUT, "Audio");
        configInput(F_CV_INPUT, "f(x) CV");
        configInput(N_CV_INPUT, "n CV");
        configInput(G_CV_INPUT, "g(x) CV");
        configOutput(OUT_OUTPUT, "Audio");
        configBypass(IN_INPUT, OUT_OUTPUT);
    }

    // Keeps a CV sitting on a step boundary from flipping between steps.
    static constexpr float HYSTERESIS = 0.1f;

    static int stepWithHysteresis(float position, int last, int lo, int hi)
    {
        position = clamp(position, (float)lo, (float)hi);
        if (std::fabs(position - (float)last) < 0.5f + HYSTERESIS)
            return last;
        return (int)std::round(position);
    }

    // NaN or infinite CV reads as 0 V.
    float cv(int inputId)
    {
        float v = inputs[inputId].getVoltage();
        return std::isfinite(v) ? v : 0.f;
    }

    void process(const ProcessArgs &args) override
    {
        // f and g: 0-10 V spans every step. n: 1 V per step.
        const int fSteps = matherizer::NUM_EQUATIONS;
        float fPos = params[F_PARAM].getValue() + cv(F_CV_INPUT) * ((fSteps - 1) / 10.f);
        float gPos = params[G_PARAM].getValue() + cv(G_CV_INPUT) * ((G_STEPS - 1) / 10.f);
        float nPos = params[N_PARAM].getValue() + cv(N_CV_INPUT);
        if (!started)
            selected = {-100, -100, -100}; // far from every step, so each one is read fresh
        selected.f = stepWithHysteresis(fPos, selected.f, 0, fSteps - 1);
        selected.g = stepWithHysteresis(gPos, selected.g + 1, 0, G_STEPS - 1) - 1;
        selected.n = stepWithHysteresis(nPos, selected.n, 1, matherizer::MAX_N);

        // Start on the saved settings rather than fading in from the defaults.
        if (!started)
        {
            current = previous = selected;
            started = true;
        }

        // A new setting waits for the current fade to finish.
        if (fade >= 1.f && selected != current)
        {
            previous = current;
            current = selected;
            fade = 0.f;
        }

        int channels = std::max(1, inputs[IN_INPUT].getChannels());
        for (int c = 0; c < channels; c++)
        {
            float u = inputs[IN_INPUT].getVoltage(c) / 5.f;
            float y = current.apply(u);
            if (fade < 1.f)
                y = crossfade(previous.apply(u), y, fade);
            outputs[OUT_OUTPUT].setVoltage(clamp(y * 5.f, -10.f, 10.f), c);
        }
        outputs[OUT_OUTPUT].setChannels(channels);

        if (fade < 1.f)
            fade = std::min(1.f, fade + args.sampleTime / FADE_SECONDS);
    }
};

struct MatherizerWidget : ModuleWidget
{
    MatherizerWidget(Matherizer *module)
    {
        setModule(module);
        setPanel(createPanel(asset::plugin(pluginInstance, "res/Matherizer.svg")));

        addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10, 32)), module, Matherizer::F_PARAM));
        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.64, 32)), module, Matherizer::F_CV_INPUT));

        addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10, 56)), module, Matherizer::N_PARAM));
        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.64, 56)), module, Matherizer::N_CV_INPUT));

        addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10, 80)), module, Matherizer::G_PARAM));
        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.64, 80)), module, Matherizer::G_CV_INPUT));

        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(10, 108)), module, Matherizer::IN_INPUT));
        addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(30.64, 108)), module, Matherizer::OUT_OUTPUT));
    }
};

Model *modelMatherizer = createModel<Matherizer, MatherizerWidget>("Matherizer");
