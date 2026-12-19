// Unscrambler: an oscillator made of sorting algorithms stopped partway. With
// nothing patched to IN it sorts one fixed cycle of 256 values. With audio
// patched in, it sorts that audio, one cycle at a time.

#include "plugin.hpp"
#include "UnscramblerEngine.hpp"
#include <cmath>

struct Unscrambler : Module
{
    enum ParamId
    {
        PITCH_PARAM,
        ORDER_PARAM,
        SORT_PARAM,
        PARAMS_LEN
    };
    enum InputId
    {
        IN_INPUT,
        PITCH_INPUT,
        ORDER_INPUT,
        SORT_INPUT,
        INPUTS_LEN
    };
    enum OutputId
    {
        OUT_OUTPUT,
        OUTPUTS_LEN
    };

    // MetaModule cables carry one channel.
#ifdef METAMODULE
    static constexpr int MAX_CHANNELS = 1;
#else
    static constexpr int MAX_CHANNELS = PORT_MAX_CHANNELS;
#endif
    // Crossfade time when the oscillator's wave changes.
    static constexpr float FADE_SECONDS = 0.004f;
    // Keeps a CV sitting between two algorithms from flipping back and forth.
    static constexpr float HYSTERESIS = 0.1f;
    // After the engine's decks: white noise, sorted as if it were patched in.
    static constexpr int NOISE_DECK = unscrambler::NUM_DECKS;

    unscrambler::Scratch scratch;
    unscrambler::Decimator decimator;
    unscrambler::WindowSorter sorters[MAX_CHANNELS];
    unscrambler::DeckOscillator oscillators[MAX_CHANNELS];
    int algorithms[MAX_CHANNELS];
    int deck = unscrambler::POWERS;
    bool snapToPasses = false;
    bool sorting = false; // playing the sorters rather than the oscillators
    int sorterChannels = 0; // sorters in use, the rest hold old audio

    Unscrambler()
    {
        config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN);
        configParam(PITCH_PARAM, -54.f, 54.f, 0.f, "Pitch", " Hz", dsp::FREQ_SEMITONE, dsp::FREQ_C4);
        configParam(ORDER_PARAM, 0.f, 1.f, 0.86f, "Order", "%", 0.f, 100.f);
        std::vector<std::string> labels(unscrambler::ALGORITHM_LABELS,
                                        unscrambler::ALGORITHM_LABELS + unscrambler::NUM_ALGORITHMS);
        configSwitch(SORT_PARAM, 0.f, (float)(unscrambler::NUM_ALGORITHMS - 1), (float)unscrambler::MERGE,
                     "Sorting algorithm", labels);
        configInput(IN_INPUT, "Audio");
        configInput(PITCH_INPUT, "1V/octave pitch");
        configInput(ORDER_INPUT, "Order CV");
        configInput(SORT_INPUT, "Sorting algorithm CV");
        configOutput(OUT_OUTPUT, "Audio");
        configBypass(IN_INPUT, OUT_OUTPUT);
        clear();
    }

    void clear()
    {
        for (int c = 0; c < MAX_CHANNELS; c++)
        {
            oscillators[c].reset();
            algorithms[c] = -100; // far from every step, so hysteresis can't hold it
        }
        sorterChannels = 0;
    }

    void onReset(const ResetEvent &e) override
    {
        deck = unscrambler::POWERS;
        snapToPasses = false;
        clear();
        Module::onReset(e);
    }

    // Don't play what was going through before the bypass.
    void onUnBypass(const UnBypassEvent &e) override
    {
        sorterChannels = 0;
        Module::onUnBypass(e);
    }

    // NaN or infinite CV reads as 0 V.
    float cv(int inputId, int channel)
    {
        float v = inputs[inputId].getPolyVoltage(channel);
        return std::isfinite(v) ? v : 0.f;
    }

    void process(const ProcessArgs &args) override
    {
        bool patched = inputs[IN_INPUT].isConnected();
        sorting = patched || deck == NOISE_DECK;

        int channels = 1;
        for (int i = 0; i < INPUTS_LEN; i++)
            channels = std::max(channels, inputs[i].getChannels());
        channels = std::min(channels, (int)MAX_CHANNELS);

        for (int c = 0; c < channels; c++)
        {
            float pitch = params[PITCH_PARAM].getValue() / 12.f + cv(PITCH_INPUT, c);
            float frequency = dsp::FREQ_C4 * std::pow(2.f, clamp(pitch, -20.f, 10.f));

            // 0-10 V spans every algorithm, and the whole range of Order.
            const int last = unscrambler::NUM_ALGORITHMS - 1;
            float position = clamp(params[SORT_PARAM].getValue() + cv(SORT_INPUT, c) * (last / 10.f), 0.f, (float)last);
            if (std::fabs(position - (float)algorithms[c]) >= 0.5f + HYSTERESIS)
                algorithms[c] = (int)std::round(position);
            int algorithm = algorithms[c];
            float order = clamp(params[ORDER_PARAM].getValue() + cv(ORDER_INPUT, c) / 10.f, 0.f, 1.f);

            float out;
            if (sorting)
            {
                if (c >= sorterChannels)
                    sorters[c].reset((float)c / MAX_CHANNELS);
                float in = patched ? inputs[IN_INPUT].getPolyVoltage(c) : random::uniform() * 10.f - 5.f;
                out = sorters[c].process(in, args.sampleRate / frequency, order, snapToPasses, algorithm, scratch);
            }
            else
                out = 5.f * oscillators[c].process(frequency * args.sampleTime, deck, algorithm, order, snapToPasses,
                                                   args.sampleTime / FADE_SECONDS, decimator, scratch);
            outputs[OUT_OUTPUT].setVoltage(out, c);
        }
        sorterChannels = sorting ? channels : 0;
        outputs[OUT_OUTPUT].setChannels(channels);
    }

    json_t *dataToJson() override
    {
        json_t *root = json_object();
        json_object_set_new(root, "deck", json_integer(deck));
        json_object_set_new(root, "snapToPasses", json_boolean(snapToPasses));
        return root;
    }

    void dataFromJson(json_t *root) override
    {
        if (json_t *j = json_object_get(root, "deck"))
            deck = clamp((int)json_integer_value(j), 0, (int)NOISE_DECK);
        if (json_t *j = json_object_get(root, "snapToPasses"))
            snapToPasses = json_is_true(j);
    }
};

struct UnscramblerWidget : ModuleWidget
{
    UnscramblerWidget(Unscrambler *module)
    {
        setModule(module);
        setPanel(createPanel(asset::plugin(pluginInstance, "res/Unscrambler.svg")));

        addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10, 32)), module, Unscrambler::PITCH_PARAM));
        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.64, 32)), module, Unscrambler::PITCH_INPUT));

        addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10, 56)), module, Unscrambler::ORDER_PARAM));
        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.64, 56)), module, Unscrambler::ORDER_INPUT));

        addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10, 80)), module, Unscrambler::SORT_PARAM));
        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.64, 80)), module, Unscrambler::SORT_INPUT));

        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(10, 108)), module, Unscrambler::IN_INPUT));
        addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(30.64, 108)), module, Unscrambler::OUT_OUTPUT));
    }

    void appendContextMenu(Menu *menu) override
    {
        Unscrambler *module = getModule<Unscrambler>();
        menu->addChild(new MenuSeparator);
        menu->addChild(createIndexPtrSubmenuItem(
            "Sorts when IN is unpatched",
            {"Powers of 3 mod 257", "Bit reversal", "Sine", "White noise"}, &module->deck));
        menu->addChild(createBoolPtrMenuItem("Snap Order to whole passes (Quick, Merge, Bitonic, Radix)", "",
                                             &module->snapToPasses));
    }
};

Model *modelUnscrambler = createModel<Unscrambler, UnscramblerWidget>("Unscrambler");
