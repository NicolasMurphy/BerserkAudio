// Mr Finger: a string on a wooden box, played by one finger. How hard the finger
// presses decides what it does: a light touch leaves harmonics, a firmer one
// chokes, a hard one cuts the string in two, and both sides ring.

#include "plugin.hpp"
#include "MrFingerEngine.hpp"
#include <cmath>

// Shows where the knob really puts the finger, including snapping.
struct TouchQuantity : ParamQuantity
{
    bool *snap = nullptr;
    float getDisplayValue() override
    {
        float touch = getValue();
        return 100.f * mrfinger::fractionFor(snap && *snap ? mrfinger::snapTouch(touch) : touch);
    }
};

struct MrFinger : Module
{
    enum ParamId
    {
        PITCH_PARAM,
        TOUCH_PARAM,
        PRESS_PARAM,
        LOOSE_PARAM,
        BOX_PARAM,
        PARAMS_LEN
    };
    enum InputId
    {
        PITCH_INPUT,
        TOUCH_INPUT,
        GATE_INPUT,
        LOOSE_INPUT,
        BOX_INPUT,
        IN_INPUT,
        INPUTS_LEN
    };
    enum OutputId
    {
        FRONT_OUTPUT,
        BEHIND_OUTPUT,
        OUTPUTS_LEN
    };

    // MetaModule cables carry one channel.
#ifdef METAMODULE
    static constexpr int MAX_CHANNELS = 1;
#else
    static constexpr int MAX_CHANNELS = mrfinger::MAX_STRINGS;
#endif
    static constexpr int BOX_DIVISION = 32;
    static constexpr int DEFAULT_STRINGS = 4;

    mrfinger::Engine engine;
    dsp::ClockDivider boxDivider;
    int stringsIndex = DEFAULT_STRINGS - 1;
    bool snap = false;

    MrFinger()
    {
        config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN);
        configParam(PITCH_PARAM, -54.f, 36.f, -12.f, "Pitch", " Hz", dsp::FREQ_SEMITONE, dsp::FREQ_C4);
        configParam<TouchQuantity>(TOUCH_PARAM, 0.f, 1.f, 0.394f, "Touch", "% along the string", 0.f, 94.f, 3.f);
        configParam(PRESS_PARAM, 0.f, 1.f, 0.f, "Press", "%", 0.f, 100.f);
        configParam(LOOSE_PARAM, 0.f, 1.f, 0.2f, "Loose finger", "%", 0.f, 100.f)
            ->description = "The string shakes the finger. Does most on a hard press.";
        configParam(BOX_PARAM, 0.f, 1.f, 0.5f, "Box size", "%", 0.f, 100.f);
        static_cast<TouchQuantity *>(getParamQuantity(TOUCH_PARAM))->snap = &snap;
        getParamQuantity(PRESS_PARAM)->description =
            "How hard the finger rests between gates. GATE adds to it.\n"
            "Up to 50%: harmonics. Around 65%: choked. 80%: a muted split. From 90%: two strings.";
        configInput(PITCH_INPUT, "1V/octave pitch");
        configInput(TOUCH_INPUT, "Touch CV");
        configInput(GATE_INPUT, "Gate");
        getInputInfo(GATE_INPUT)->description = "Presses the finger down to play a note. 10 V is a full press, less is lighter.";
        configInput(LOOSE_INPUT, "Loose finger CV (one channel for every string)");
        configInput(BOX_INPUT, "Box size CV (one box for every string)");
        configInput(IN_INPUT, "Audio to knock on the box");
        configOutput(FRONT_OUTPUT, "Bridge side (both sides if BEHIND is unpatched)");
        configOutput(BEHIND_OUTPUT, "Far side of the finger");
        configBypass(IN_INPUT, FRONT_OUTPUT);
        boxDivider.setDivision(BOX_DIVISION);
        engine.setSampleRate(48000.f);
        engine.setBox(0.5f);
    }

    void onReset(const ResetEvent &e) override
    {
        stringsIndex = DEFAULT_STRINGS - 1;
        snap = false;
        engine.reset();
        Module::onReset(e);
    }

    void onSampleRateChange(const SampleRateChangeEvent &e) override
    {
        engine.setSampleRate(e.sampleRate);
        engine.setBox(boxSize());
    }

    // Don't ring on from before the bypass.
    void onUnBypass(const UnBypassEvent &e) override
    {
        engine.reset();
        Module::onUnBypass(e);
    }

    // NaN or infinite CV reads as 0 V.
    float cv(int inputId, int channel)
    {
        float v = inputs[inputId].getPolyVoltage(channel);
        return std::isfinite(v) ? v : 0.f;
    }

    float boxSize() { return clamp(params[BOX_PARAM].getValue() + cv(BOX_INPUT, 0) / 10.f, 0.f, 1.f); }

    void process(const ProcessArgs &args) override
    {
        if (boxDivider.process())
            engine.setBox(boxSize());
        engine.loose = clamp(params[LOOSE_PARAM].getValue() + cv(LOOSE_INPUT, 0) / 10.f, 0.f, 1.f);

        int channels = 1;
        for (int id : {PITCH_INPUT, TOUCH_INPUT, GATE_INPUT, IN_INPUT})
            channels = std::max(channels, inputs[id].getChannels());
        channels = std::min(channels, (int)MAX_CHANNELS);

        float voct[MAX_CHANNELS], touch[MAX_CHANNELS], press[MAX_CHANNELS], in[MAX_CHANNELS];
        for (int c = 0; c < channels; c++)
        {
            voct[c] = params[PITCH_PARAM].getValue() / 12.f + cv(PITCH_INPUT, c);
            touch[c] = clamp(params[TOUCH_PARAM].getValue() + cv(TOUCH_INPUT, c) / 10.f, 0.f, 1.f);
            if (snap)
                touch[c] = mrfinger::snapTouch(touch[c]);
            press[c] = clamp(params[PRESS_PARAM].getValue() + cv(GATE_INPUT, c) / 10.f, 0.f, 1.f);
            in[c] = cv(IN_INPUT, c);
        }

        mrfinger::Outputs out = channels == 1
                                      ? engine.processMono(voct[0], touch[0], press[0], in[0], stringsIndex + 1)
                                      : engine.processPoly(voct, touch, press, in, channels);
        if (!outputs[BEHIND_OUTPUT].isConnected())
            out.front = mrfinger::softOut(0.7f * (out.front + out.behind));
        outputs[FRONT_OUTPUT].setVoltage(5.f * out.front);
        outputs[BEHIND_OUTPUT].setVoltage(5.f * out.behind);
    }

    json_t *dataToJson() override
    {
        json_t *root = json_object();
        json_object_set_new(root, "strings", json_integer(stringsIndex + 1));
        json_object_set_new(root, "snap", json_boolean(snap));
        return root;
    }

    void dataFromJson(json_t *root) override
    {
        json_t *j = json_object_get(root, "strings");
        if (json_is_integer(j))
            stringsIndex = clamp((int)json_integer_value(j), 1, (int)mrfinger::MAX_ROUND_ROBIN) - 1;
        j = json_object_get(root, "snap");
        if (json_is_boolean(j))
            snap = json_is_true(j);
    }
};

struct MrFingerWidget : ModuleWidget
{
    MrFingerWidget(MrFinger *module)
    {
        setModule(module);
        setPanel(createPanel(asset::plugin(pluginInstance, "res/MrFinger.svg")));

        // By id. PRESS and GATE sit apart, at the bottom.
        static const float ROWS[] = {24.5f, 39.5f, 89.6f, 54.5f, 69.5f};
        for (int i = 0; i < MrFinger::PARAMS_LEN; i++)
        {
            addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(10, ROWS[i])), module, i));
            addInput(createInputCentered<PJ301MPort>(mm2px(Vec(30.64, ROWS[i])), module, i));
        }
        addInput(createInputCentered<PJ301MPort>(mm2px(Vec(6.9, 110)), module, MrFinger::IN_INPUT));
        addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(19.6, 110)), module, MrFinger::FRONT_OUTPUT));
        addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(32.4, 110)), module, MrFinger::BEHIND_OUTPUT));
    }

    void appendContextMenu(Menu *menu) override
    {
        MrFinger *module = getModule<MrFinger>();
        menu->addChild(new MenuSeparator);
        menu->addChild(createIndexPtrSubmenuItem("Strings (notes that ring over each other)",
                                                 {"1", "2", "3", "4", "5", "6"}, &module->stringsIndex));
        menu->addChild(createBoolPtrMenuItem("Snap Touch to harmonics", "", &module->snap));
    }
};

Model *modelMrFinger = createModel<MrFinger, MrFingerWidget>("MrFinger");
