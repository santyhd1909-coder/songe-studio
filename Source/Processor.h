#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Params.h"
#include "Vocal.h"

namespace songe
{
// FIFO sin bloqueos audio -> interfaz.
template <typename T, int N>
struct Fifo
{
    juce::AbstractFifo f { N }; std::array<T, N> data {};
    void push (const T& v) { const auto s = f.write (1); if (s.blockSize1 > 0) data[(size_t) s.startIndex1] = v; }
    bool pop (T& v) { const auto s = f.read (1); if (s.blockSize1 == 0) return false; v = data[(size_t) s.startIndex1]; return true; }
};
struct Slice { float inMin, inMax, outMin, outMax; };

struct Clip { Buf audio; double rate = 44100; };

class Processor : public juce::AudioProcessor, private juce::AsyncUpdater
{
public:
    Processor();
    ~Processor() override;

    void prepareToPlay (double, int) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (Buf&, juce::MidiBuffer&) override;
    void processBlockBypassed (Buf&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    using juce::AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "SONGE STUDIO"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter ("bypass"); }

    // --- API para la interfaz (hilo de mensajes) ---
    juce::UndoManager undo;
    juce::AudioProcessorValueTreeState apvts;

    std::array<int, numModules> getOrder() const;
    void moveModule (int module, int beforeModule);
    void setOrder (const std::array<int, numModules>&);

    juce::ValueTree copyState();
    void applyState (const juce::ValueTree&);
    static juce::StringArray factoryPresets();
    void loadFactoryPreset (int);
    void applyCompPreset (int);
    void toggleAB();
    bool isB() const { return abIsB; }

    bool loadAudio (const juce::File&);
    void play();   void pause();   void stop();   void record();
    void seek (double normalised);
    double positionSeconds() const;
    double durationSeconds() const;
    std::shared_ptr<const Clip> getClip() const;
    bool isPlaying() const { return playing; }
    bool isRecording() const { return recording; }
    std::atomic<float> playerVolume { 1.0f };

    Meter inMeter, outMeter;
    Gate gate; Compressor comp; AutoTune tune; Harmonizer harmony; NoiseReduction noise; DeEsser deess; Spatial spatial;
    juce::String currentPreset { "Default Preset" };
    void applyHarmonyStyle (int);
    Fifo<Slice, 2048> scope;
    Fifo<float, 16384> spectrum;
    std::atomic<float> cpu { 0 };
    std::array<std::atomic<bool>, numModules> active {};
    int latencySamples() const { return latencyNow.load(); }

private:
    float get (const char* id) const { return apvts.getRawParameterValue (id)->load(); }
    float get (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    void set (const juce::String& id, float value);
    void runModule (int, Buf&, double bpm);
    void finishRecording();
    void handleAsyncUpdate() override { setLatencySamples (latencyNow.load()); }
    int computeLatency() const;
    void handleMidi (const juce::MidiBuffer&);

    Eq eq; Saturation saturation; Delay delay; Reverb reverb;
    Buf voice, dryIn, scratch, work;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> bypassLine { 32768 };
    std::atomic<int> latencyNow { 0 };
    std::array<int, numModules> warm {};
    std::array<bool, numModules> running {};
    std::array<juce::SmoothedValue<float>, numModules> enable;
    juce::SmoothedValue<float> inG, outG, wet, vol;
    juce::AudioProcessLoadMeasurer load;
    std::atomic<juce::uint64> order { 0xA9876543210ULL };
    Slice slice {}; int sliceCount = 0, sliceLen = 512;
    double sr = 44100; int maxBlock = 512;

    // reproductor / grabacion
    mutable juce::SpinLock clipLock;
    std::shared_ptr<const Clip> clip;
    std::atomic<bool> playing { false }, recording { false };
    std::atomic<double> position { 0.0 };   // en muestras del clip
    juce::TimeSliceThread writerThread { "songe-rec" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
    juce::SpinLock writerLock;
    juce::File recordFile;

    juce::ValueTree otherState; bool abIsB = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Processor)
};
}
