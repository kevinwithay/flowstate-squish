#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    static const juce::StringArray ratioChoices {
        "1:1", "2:1", "3:1", "4:1", "6:1", "10:1", "20:1", "NUKE"
    };

    static const juce::StringArray distChoices {
        "Off", "Dist 2", "Dist 3"
    };

    struct PresetDef
    {
        const char* name;
        float input;
        float output;
        float attack;
        float release;
        float mix;
        int   ratio;
        bool  detHp;
        bool  detBell;
        bool  link;
        bool  audHp;
        int   dist;
        bool  opto;
    };

    static const PresetDef kPresets[] = {
        { "Default (4:1 Workhorse)",     5.0f, 5.0f, 5.0f, 5.0f, 100.0f, 3, false, false, true, false, 0, false },
        { "Drum Smash (4:1 Punch)",      7.5f, 4.2f, 3.0f, 2.5f, 100.0f, 3, true,  false, true, false, 2, false },
        { "Vocal Opto (10:1 Smooth)",    6.2f, 5.0f, 10.0f, 0.0f, 100.0f, 5, true,  true,  true, true,  1, true  },
        { "Mix Bus Glue (2:1 Gentle)",   4.8f, 5.2f, 8.0f, 6.0f, 80.0f,  1, true,  false, true, false, 1, false },
        { "Room Mic Nuker (NUKE Smash)", 8.5f, 3.5f, 2.0f, 1.5f, 100.0f, 7, true,  false, true, true,  2, false },
        { "Bass Tamer (6:1 Heavy)",      7.0f, 4.5f, 4.0f, 4.5f, 100.0f, 4, true,  false, true, false, 1, false },
        { "Acoustic Warmth (1:1 Color)", 6.0f, 5.0f, 5.0f, 5.0f, 100.0f, 0, false, false, true, false, 1, false }
    };
}

SquishAudioProcessor::SquishAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createParameterLayout())
{
    auto grab = [&] (const juce::String& id) -> std::atomic<float>*
    {
        return apvts.getRawParameterValue (id);
    };

    inputKnobParam    = grab ("input");
    outputKnobParam   = grab ("output");
    attackKnobParam   = grab ("attack");
    releaseKnobParam  = grab ("release");
    mixPctParam       = grab ("mix");
    ratioParam        = grab ("ratio");
    detectorHpParam   = grab ("detector_hp");
    detectorBellParam = grab ("detector_bell");
    linkParam         = grab ("link");
    audioHpParam      = grab ("audio_hp");
    distModeParam     = grab ("dist_mode");
    optoParam         = grab ("opto");
    modelParam        = grab ("model");
    ratio76Param      = grab ("ratio76");
    peakParam         = grab ("peak");
    hfParam           = grab ("hf");
    limitParam        = grab ("limit");
    autoGainParam     = grab ("autogain");
}

juce::AudioProcessorValueTreeState::ParameterLayout
SquishAudioProcessor::createParameterLayout()
{
    using P = juce::AudioProcessorValueTreeState;
    using F = juce::AudioParameterFloat;
    using B = juce::AudioParameterBool;
    using C = juce::AudioParameterChoice;

    P::ParameterLayout layout;

    // Disquish 0 to 10 scale knobs
    layout.add (std::make_unique<F> (
        juce::ParameterID { "input", 1 }, "Input",
        juce::NormalisableRange<float> (0.0f, 10.0f, 0.05f), 5.0f,
        juce::AudioParameterFloatAttributes().withLabel ("")));

    layout.add (std::make_unique<F> (
        juce::ParameterID { "output", 1 }, "Output",
        juce::NormalisableRange<float> (0.0f, 10.0f, 0.05f), 5.0f,
        juce::AudioParameterFloatAttributes().withLabel ("")));

    layout.add (std::make_unique<F> (
        juce::ParameterID { "attack", 1 }, "Attack",
        juce::NormalisableRange<float> (0.0f, 10.0f, 0.05f), 5.0f,
        juce::AudioParameterFloatAttributes().withLabel ("")));

    layout.add (std::make_unique<F> (
        juce::ParameterID { "release", 1 }, "Release",
        juce::NormalisableRange<float> (0.0f, 10.0f, 0.05f), 5.0f,
        juce::AudioParameterFloatAttributes().withLabel ("")));

    layout.add (std::make_unique<F> (
        juce::ParameterID { "mix", 1 }, "Mix",
        juce::NormalisableRange<float> (0.0f, 100.0f, 0.5f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    // 8 Ratios
    layout.add (std::make_unique<C> (
        juce::ParameterID { "ratio", 1 }, "Ratio", ratioChoices, 3)); // Default 4:1

    // Sidechain Detector filters
    layout.add (std::make_unique<B> (
        juce::ParameterID { "detector_hp", 1 }, "Detector HP (86 Hz)", false));

    layout.add (std::make_unique<B> (
        juce::ParameterID { "detector_bell", 1 }, "Detector Bell (6 kHz)", false));

    layout.add (std::make_unique<B> (
        juce::ParameterID { "link", 1 }, "Stereo Link", true));

    // Audio path filters and saturation
    layout.add (std::make_unique<B> (
        juce::ParameterID { "audio_hp", 1 }, "Audio HP (80 Hz)", false));

    layout.add (std::make_unique<C> (
        juce::ParameterID { "dist_mode", 1 }, "Distortion Mode", distChoices, 0));

    // Program-dependent Opto release
    layout.add (std::make_unique<B> (
        juce::ParameterID { "opto", 1 }, "Opto Release", false));

    // --- model switch and the controls that only exist on some circuits -------
    layout.add (std::make_unique<C> (
        juce::ParameterID { "model", 1 }, "Model",
        juce::StringArray { "76", "2A", "STRESS" }, 2));

    layout.add (std::make_unique<C> (
        juce::ParameterID { "ratio76", 1 }, "Ratio",
        juce::StringArray { "4:1", "8:1", "12:1", "20:1", "ALL" }, 0));

    layout.add (std::make_unique<F> (
        juce::ParameterID { "peak", 1 }, "Peak Reduction",
        juce::NormalisableRange<float> (0.0f, 10.0f, 0.05f), 5.0f));

    layout.add (std::make_unique<F> (
        juce::ParameterID { "hf", 1 }, "HF Emphasis",
        juce::NormalisableRange<float> (0.0f, 10.0f, 0.05f), 3.0f));

    layout.add (std::make_unique<B> (
        juce::ParameterID { "limit", 1 }, "Limit", false));

    layout.add (std::make_unique<B> (
        juce::ParameterID { "autogain", 1 }, "Auto Gain", false));

    return layout;
}

void SquishAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
    fetEngine.prepare (sampleRate, 2);
    optoEngine.prepare (sampleRate, 2);
    setLatencySamples (engine.getLatencyInSamples());

    const auto reset = [&] (juce::SmoothedValue<float>& sm, float target, float rampSec = 0.02f)
    {
        sm.reset (static_cast<float> (sampleRate), rampSec);
        sm.setCurrentAndTargetValue (target);
    };

    reset (inputSm,   inputKnobParam->load());
    reset (outputSm,  outputKnobParam->load());
    reset (attackSm,  attackKnobParam->load());
    reset (releaseSm, releaseKnobParam->load());
    reset (mixSm,     mixPctParam->load() / 100.0f);
    reset (peakSm,    peakParam->load());
    reset (hfSm,      hfParam->load());

    autoGainSm.reset (sampleRate, 0.15);
    autoGainSm.setCurrentAndTargetValue (1.0f);
    inRmsSm = outRmsSm = 0.0f;

    updateEngineKnobs();
    grDisplayDb = 0.0f;
    thd1Percent = 0.0f;
    thd3Percent = 0.0f;
}

bool SquishAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in  = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != out) return false;
    if (layouts.getMainOutputChannels() > 2) return false;
    return true;
}

void SquishAudioProcessor::updateSmoothedValues()
{
    inputSm.setTargetValue   (inputKnobParam->load());
    outputSm.setTargetValue  (outputKnobParam->load());
    attackSm.setTargetValue  (attackKnobParam->load());
    releaseSm.setTargetValue (releaseKnobParam->load());
    mixSm.setTargetValue     (mixPctParam->load() / 100.0f);
    peakSm.setTargetValue    (peakParam->load());
    hfSm.setTargetValue      (hfParam->load());
}

void SquishAudioProcessor::updateEngineKnobs()
{
    SquishCore::Knobs k;
    k.inputKnob    = inputSm.getCurrentValue();
    k.outputKnob   = outputSm.getCurrentValue();
    k.attackKnob   = attackSm.getCurrentValue();
    k.releaseKnob  = releaseSm.getCurrentValue();
    k.mix          = mixSm.getCurrentValue();

    const int rIdx = juce::jlimit (0, 7, static_cast<int> (ratioParam->load()));
    k.ratioIdx     = rIdx;
    k.detectorHp   = detectorHpParam->load() > 0.5f;
    k.detectorBell = detectorBellParam->load() > 0.5f;
    k.link         = linkParam->load() > 0.5f;
    k.audioHp      = audioHpParam->load() > 0.5f;
    k.distMode     = juce::jlimit (0, 2, static_cast<int> (distModeParam->load()));
    k.opto         = optoParam->load() > 0.5f;

    optoActive = k.opto || (rIdx == SquishCore::Ratio10_1);

    engine.setKnobs (k);
}

void SquishAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    if (getBypassParameter() != nullptr && getBypassParameter()->getValue() > 0.5f)
        return; // Host bypass

    updateSmoothedValues();

    // Input level for Auto Gain, measured before the circuit touches it.
    double inSq = 0.0;
    for (int c = 0; c < buffer.getNumChannels(); ++c)
    {
        const auto* d = buffer.getReadPointer (c);
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            inSq += (double) d[i] * (double) d[i];
    }

    const int model = getModel();
    float raw = 0.0f;

    if (model == (int) squish::Model::fet76)
    {
        squish::FetCompressor::Params p;
        p.inputDb   = (inputSm.getCurrentValue()  - 5.0f) * 4.8f;
        p.outputDb  = (outputSm.getCurrentValue() - 5.0f) * 4.8f;
        p.attackMs  = 0.02f * std::pow (40.0f, attackSm.getCurrentValue()  / 10.0f);  // 20 us .. 0.8 ms
        p.releaseMs = 50.0f  * std::pow (22.0f, releaseSm.getCurrentValue() / 10.0f); // 50 ms .. 1.1 s
        p.mix       = mixSm.getCurrentValue();

        static const float ratios76[] = { 4.0f, 8.0f, 12.0f, 20.0f, 40.0f };
        const int ri = juce::jlimit (0, 4, (int) ratio76Param->load());
        p.ratio      = ratios76[ri];
        p.allButtons = (ri == 4);

        fetEngine.process (buffer, 2, buffer.getNumSamples(), p);
        raw = fetEngine.getReductionDb();

        optoActive = false;
        thd1Percent = 0.0f;
        thd3Percent = 0.0f;
    }
    else if (model == (int) squish::Model::opto2a)
    {
        squish::OptoCompressor::Params p;
        p.peakReduction = peakSm.getCurrentValue() * 10.0f;
        p.gainDb        = (outputSm.getCurrentValue() - 5.0f) * 4.8f;
        p.limit         = limitParam->load() > 0.5f;
        p.hfEmphasis    = hfSm.getCurrentValue() * 10.0f;
        p.mix           = mixSm.getCurrentValue();

        optoEngine.process (buffer, 2, buffer.getNumSamples(), p);
        raw = optoEngine.getReductionDb();

        optoActive = true;
        thd1Percent = 0.0f;
        thd3Percent = 0.0f;
    }
    else
    {
        updateEngineKnobs();
        engine.process (buffer);

        raw = engine.rawGrDb.load();
        thd1Percent = engine.thd1Percent.load();
        thd3Percent = engine.thd3Percent.load();
    }

    // --- Auto Gain: match the loudness of the output back to the input ---------
    {
        double outSq = 0.0;
        for (int c = 0; c < buffer.getNumChannels(); ++c)
        {
            const auto* d = buffer.getReadPointer (c);
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                outSq += (double) d[i] * (double) d[i];
        }

        const double total = (double) juce::jmax (1, buffer.getNumSamples() * buffer.getNumChannels());
        const float inRms  = std::sqrt ((float) (inSq / total));
        const float outRms = std::sqrt ((float) (outSq / total));

        const float blockCoef = 1.0f - std::exp (-(float) buffer.getNumSamples()
                                                 / (float) (juce::jmax (8000.0, getSampleRate()) * 0.3));

        inRmsSm  += (inRms  - inRmsSm)  * blockCoef;
        outRmsSm += (outRms - outRmsSm) * blockCoef;

        float targetDb = 0.0f;
        if (autoGainParam->load() > 0.5f && inRmsSm > 1.0e-5f && outRmsSm > 1.0e-5f)
            targetDb = juce::jlimit (-18.0f, 18.0f,
                                     20.0f * std::log10 (inRmsSm / outRmsSm));

        autoGainSm.setTargetValue (std::pow (10.0f, targetDb * 0.05f));

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const float g = autoGainSm.getNextValue();
            for (int c = 0; c < buffer.getNumChannels(); ++c)
                buffer.getWritePointer (c)[i] *= g;
        }
    }

    // Smooth gain reduction meter: instant attack, graceful release
    const float shown = grDisplayDb.load();
    const float dt = static_cast<float> (buffer.getNumSamples()) / static_cast<float> (juce::jmax (8000.0, getSampleRate()));

    grDisplayDb = (raw >= shown)
                    ? juce::jmin (30.0f, shown + (raw - shown) * 0.95f)
                    : juce::jmax (raw, shown - shown * dt * 5.0f);

}

int SquishAudioProcessor::getNumPrograms()
{
    return static_cast<int> (std::size (kPresets));
}

int SquishAudioProcessor::getCurrentProgram()
{
    return currentProgramIndex;
}

void SquishAudioProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= getNumPrograms()) return;
    currentProgramIndex = index;
    const auto& p = kPresets[index];

    auto setParam = [&] (const char* id, float v)
    {
        if (auto* param = apvts.getParameter (id))
            param->setValueNotifyingHost (param->convertTo0to1 (v));
    };

    setParam ("input", p.input);
    setParam ("output", p.output);
    setParam ("attack", p.attack);
    setParam ("release", p.release);
    setParam ("mix", p.mix);
    setParam ("ratio", static_cast<float> (p.ratio));
    setParam ("detector_hp", p.detHp ? 1.0f : 0.0f);
    setParam ("detector_bell", p.detBell ? 1.0f : 0.0f);
    setParam ("link", p.link ? 1.0f : 0.0f);
    setParam ("audio_hp", p.audHp ? 1.0f : 0.0f);
    setParam ("dist_mode", static_cast<float> (p.dist));
    setParam ("opto", p.opto ? 1.0f : 0.0f);
    setParam ("model", 2.0f);   // presets belong to the STRESS circuit
    setParam ("autogain", 0.0f);
}

const juce::String SquishAudioProcessor::getProgramName (int index)
{
    if (index >= 0 && index < getNumPrograms())
        return kPresets[index].name;
    return {};
}

void SquishAudioProcessor::changeProgramName (int, const juce::String&)
{
}

void SquishAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void SquishAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* SquishAudioProcessor::createEditor()
{
    return new SquishAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SquishAudioProcessor();
}
