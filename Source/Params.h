#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace songe
{
// Orden inicial de la cadena. El indice es el ID estable del modulo.
enum Module { mNoise = 0, mGate, mTune, mHarm, mEq, mDeess, mComp, mSat, mSpatial, mDelay, mReverb, numModules };
constexpr const char* moduleOnId[numModules] = { "nrOn", "gateOn", "atOn", "hmOn", "eqOn", "dsOn", "compOn", "satOn", "spOn", "dlyOn", "revOn" };
inline const juce::StringArray noteNames { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
inline juce::String voiceId (int v, const char* what) { return "v" + juce::String (v + 1) + what; }
constexpr int numBands = 6;

inline juce::String bandId (int b, const char* what) { return "eq" + juce::String (b + 1) + what; }

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;

    auto flt = [&l] (const String& id, const String& name, float lo, float hi, float def,
                     const String& unit, float skewMid = 0.0f)
    {
        NormalisableRange<float> r (lo, hi, 0.01f);
        if (skewMid > 0.0f) r.setSkewForCentre (skewMid);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def,
            AudioParameterFloatAttributes().withLabel (unit).withStringFromValueFunction (
                [unit] (float v, int) { return String (v, std::abs (v) < 10.0f ? 2 : (std::abs (v) < 100.0f ? 1 : 0)) + " " + unit; })));
    };
    auto tog = [&l] (const String& id, const String& name, bool def)
    { l.add (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def)); };
    auto cho = [&l] (const String& id, const String& name, StringArray items, int def)
    { l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def)); };

    flt ("inGain",  "Input Gain",  -24, 24, 0, "dB");
    flt ("outGain", "Output Gain", -24, 24, 0, "dB");
    flt ("mix",     "Global Dry/Wet", 0, 100, 100, "%");
    tog ("bypass",  "Global Bypass", false);
    tog ("protect", "Clipping Protection", true);

    tog ("gateOn", "Gate On", false);
    flt ("gateThresh", "Gate Threshold", -80, 0, -55, "dB");
    flt ("gateRange",  "Gate Range", 0, 80, 40, "dB");
    flt ("gateAttack", "Gate Attack", 0.1f, 50, 1, "ms", 5);
    flt ("gateHold",   "Gate Hold", 0, 500, 80, "ms", 100);
    flt ("gateRelease","Gate Release", 5, 1000, 150, "ms", 150);
    flt ("gateHyst",   "Gate Hysteresis", 0, 12, 4, "dB");

    tog ("eqOn", "EQ On", true);
    const float freqs[numBands] = { 80, 200, 600, 2000, 5000, 12000 };
    const int types[numBands]   = { 3, 0, 0, 0, 0, 2 };
    for (int b = 0; b < numBands; ++b)
    {
        auto n = "EQ " + String (b + 1) + " ";
        tog (bandId (b, "On"), n + "On", true);
        cho (bandId (b, "Type"), n + "Type", { "Bell", "Low Shelf", "High Shelf", "High Pass", "Low Pass" }, types[b]);
        flt (bandId (b, "Freq"), n + "Frequency", 20, 20000, freqs[b], "Hz", 1000);
        flt (bandId (b, "Gain"), n + "Gain", -18, 18, 0, "dB");
        flt (bandId (b, "Q"),    n + "Q", 0.1f, 12, 0.71f, "", 1);
    }

    tog ("compOn", "Compressor On", true);
    flt ("compThresh",  "Comp Threshold", -60, 0, -18, "dB");
    flt ("compRatio",   "Comp Ratio", 1, 20, 4, ":1", 4);
    flt ("compAttack",  "Comp Attack", 0.1f, 200, 5, "ms", 15);
    flt ("compRelease", "Comp Release", 10, 1000, 80, "ms", 150);
    flt ("compKnee",    "Comp Knee", 0, 24, 6, "dB");
    flt ("compMakeup",  "Comp Makeup", 0, 24, 0, "dB");
    flt ("compMix",     "Comp Mix", 0, 100, 100, "%");
    tog ("compAuto",    "Comp Auto Makeup", false);

    tog ("satOn", "Saturation On", false);
    cho ("satType",  "Saturation Type", { "Tape", "Tube", "Analog", "Warm", "Distortion" }, 0);
    flt ("satDrive", "Saturation Drive", 0, 100, 30, "%");
    flt ("satMix",   "Saturation Mix", 0, 100, 60, "%");
    flt ("satTone",  "Saturation Tone", 0, 100, 100, "%");
    flt ("satOut",   "Saturation Output", -24, 12, 0, "dB");

    tog ("dlyOn", "Delay On", false);
    tog ("dlySync", "Delay BPM Sync", true);
    cho ("dlyDiv",  "Delay Division", { "1/4", "1/8", "1/8D", "1/16", "1/16D", "1/32" }, 1);
    cho ("dlyMode", "Delay Mode", { "Analog", "Digital", "Tape" }, 1);
    flt ("dlyTime", "Delay Time", 1, 2000, 250, "ms", 300);
    flt ("dlyFb",   "Delay Feedback", 0, 95, 35, "%");
    flt ("dlyMix",  "Delay Mix", 0, 100, 25, "%");
    flt ("dlyLoCut","Delay Low Cut", 20, 2000, 150, "Hz", 200);
    flt ("dlyHiCut","Delay High Cut", 1000, 20000, 8000, "Hz", 5000);
    flt ("dlyWidth","Delay Width", 0, 100, 100, "%");
    tog ("dlyPing", "Delay Ping Pong", false);
    tog ("duckOn",  "Delay Ducking", true);
    flt ("duckSens","Duck Sensitivity", -12, 24, 0, "dB");
    flt ("duckThresh","Duck Threshold", -60, 0, -30, "dB");
    flt ("duckAmt", "Duck Reduction", 0, 40, 12, "dB");
    flt ("duckAtk", "Duck Attack", 1, 100, 10, "ms", 15);
    flt ("duckRel", "Duck Release", 20, 2000, 350, "ms", 300);

    tog ("revOn", "Reverb On", false);
    cho ("revType", "Reverb Type", { "Room", "Hall", "Plate", "Chamber", "Spring" }, 2);
    flt ("revDecay", "Reverb Decay", 0.2f, 10, 1.8f, "s", 2);
    flt ("revPre",   "Reverb Pre-delay", 0, 200, 20, "ms");
    flt ("revSize",  "Reverb Size", 0, 100, 50, "%");
    flt ("revDamp",  "Reverb Damping", 0, 100, 40, "%");
    flt ("revDiff",  "Reverb Diffusion", 0, 100, 70, "%");
    flt ("revWidth", "Reverb Width", 0, 100, 100, "%");
    flt ("revLoCut", "Reverb Low Cut", 20, 1000, 180, "Hz", 200);
    flt ("revHiCut", "Reverb High Cut", 1000, 20000, 10000, "Hz", 6000);
    flt ("revMix",   "Reverb Mix", 0, 100, 20, "%");
    flt ("revDuck",  "Reverb Ducking", 0, 24, 0, "dB");

    tog ("nrOn", "Noise Reduction On", false);
    cho ("nrProfile", "Noise Profile", { "Aprendido", "Automatico" }, 0);
    flt ("nrAmount", "NR Amount", 0, 100, 60, "%");
    flt ("nrThresh", "NR Threshold", -12, 18, 6, "dB");
    flt ("nrReduce", "NR Reduction", 0, 40, 18, "dB");
    flt ("nrAttack", "NR Attack", 1, 200, 10, "ms", 20);
    flt ("nrRelease","NR Release", 10, 1000, 120, "ms", 150);

    tog ("atOn", "AutoTune On", false);
    cho ("key", "Key", noteNames, 0);
    cho ("scale", "Scale", { "Major", "Minor", "Chromatic", "Custom" }, 0);
    for (int n = 0; n < 12; ++n) tog ("note" + String (n), "Custom Scale " + noteNames[n], true);
    cho ("atMode", "Tune Mode", { "Natural", "Hard Tune" }, 0);
    flt ("atRetune", "Retune Speed", 0, 400, 25, "ms", 60);
    flt ("atHuman", "Humanize", 0, 100, 30, "%");
    flt ("atFlex", "Flex-Tune", 0, 100, 0, "%");
    tog ("atFormant", "Formant Correction", true);
    flt ("atRef", "Reference Pitch", 415, 466, 440, "Hz");

    const StringArray intervals { "Unison", "Minor 2nd", "Major 2nd", "Minor 3rd", "Major 3rd", "Perfect 4th", "Perfect 5th",
                                  "Minor 6th", "Major 6th", "Minor 7th", "Major 7th", "Octave", "Custom" };
    const StringArray divisions { "1/4", "1/8", "1/8D", "1/16", "1/16D", "1/32" };
    tog ("hmOn", "Harmonizer On", false);
    flt ("hmMix", "Harmony Mix", 0, 100, 70, "%");
    cho ("hmVoices", "Voice Count", { "1", "2", "3", "4" }, 1);
    cho ("hmKey", "Harmony Key", noteNames, 0);
    cho ("hmScale", "Harmony Scale", { "Major", "Minor", "Chromatic", "Custom" }, 0);
    cho ("hmMode", "Harmony Mode", { "Automatic", "MIDI Control", "Manual" }, 0);
    flt ("hmSpread", "Stereo Spread", 0, 100, 80, "%");
    flt ("hmDetune", "Global Detune", -100, 100, 0, "cents");
    const int dIv[4] = { 4, 6, 11, 3 };
    const float dPan[4] = { -60, 60, -30, 30 }, dDet[4] = { 7, -7, 0, 5 }, dVol[4] = { -6, -6, -10, -10 };
    for (int v = 0; v < 4; ++v)
    {
        auto n = "Voice " + String (v + 1) + " ";
        flt (voiceId (v, "Vol"), n + "Volume", -60, 6, dVol[v], "dB");
        flt (voiceId (v, "Pan"), n + "Pan", -100, 100, dPan[v], "");
        flt (voiceId (v, "Pitch"), n + "Pitch", -24, 24, 0, "st");
        flt (voiceId (v, "Octave"), n + "Octave", -2, 2, 0, "oct");
        cho (voiceId (v, "Interval"), n + "Interval", intervals, dIv[v]);
        flt (voiceId (v, "Detune"), n + "Detune", -100, 100, dDet[v], "cents");
        flt (voiceId (v, "Formant"), n + "Formant", -5, 5, 0, "st");
        flt (voiceId (v, "Width"), n + "Stereo Width", 0, 100, 20, "%");
        flt (voiceId (v, "Delay"), n + "Delay Offset", 0, 80, 8.0f + 5.0f * (float) v, "ms");
        flt (voiceId (v, "Human"), n + "Humanize", 0, 100, 20, "%");
        tog (voiceId (v, "Vib"), n + "Vibrato", false);
        flt (voiceId (v, "Rate"), n + "Vibrato Rate", 0.1f, 12, 5.5f, "Hz");
        flt (voiceId (v, "Depth"), n + "Vibrato Depth", 0, 100, 20, "cents");
        flt (voiceId (v, "VDelay"), n + "Vibrato Delay", 0, 2000, 250, "ms");
        flt (voiceId (v, "Fade"), n + "Vibrato Fade In", 0, 2000, 300, "ms");
        flt (voiceId (v, "VHuman"), n + "Vibrato Humanize", 0, 100, 20, "%");
        flt (voiceId (v, "Phase"), n + "Vibrato Phase", 0, 360, 90.0f * (float) v, "deg");
        tog (voiceId (v, "Sync"), n + "Vibrato BPM Sync", false);
        cho (voiceId (v, "Div"), n + "Vibrato Division", divisions, 1);
    }

    tog ("dsOn", "De-Esser On", false);
    cho ("dsMode", "De-Esser Mode", { "Split Band", "Wideband" }, 0);
    flt ("dsFreq", "De-Esser Frequency", 2000, 12000, 6500, "Hz", 6000);
    flt ("dsThresh", "De-Esser Threshold", -60, 0, -28, "dB");
    flt ("dsAmount", "De-Esser Amount", 0, 100, 50, "%");
    flt ("dsWidth", "De-Esser Bandwidth", 0.2f, 2.5f, 1.0f, "oct");

    tog ("spOn", "Spatial On", false);
    flt ("spWidth", "Width", 0, 100, 60, "%");
    flt ("spDepth", "Depth", 0, 100, 20, "%");
    flt ("spPresence", "Presence", -100, 100, 0, "%");
    flt ("spAir", "Air", -100, 100, 0, "%");
    flt ("spWarmth", "Warmth", -100, 100, 0, "%");
    flt ("spSpread", "Spatial Stereo Spread", 0, 100, 20, "%");
    flt ("spEarly", "Early Reflections", 0, 100, 10, "%");
    flt ("spPre", "Spatial Pre-delay", 0, 100, 10, "ms");
    flt ("spMix", "Spatial Dry/Wet", 0, 100, 100, "%");
    return l;
}
}
