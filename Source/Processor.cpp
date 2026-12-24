#include "Processor.h"

namespace songe
{
Processor::Processor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, &undo, "SONGE", createLayout())
{
}

Processor::~Processor() { cancelPendingUpdate(); finishRecording(); }

bool Processor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet(), in = l.getMainInputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    return in == out || (in == juce::AudioChannelSet::mono() && out == juce::AudioChannelSet::stereo());
}

void Processor::prepareToPlay (double rate, int block)
{
    finishRecording();
    sr = rate; maxBlock = juce::jmax (1, block);
    const int ch = juce::jmax (1, getTotalNumOutputChannels());
    for (auto* b : { &voice, &dryIn, &scratch, &work }) b->setSize (ch, maxBlock);
    gate.prepare (sr); eq.prepare (sr); comp.prepare (sr);
    saturation.prepare (sr, maxBlock, ch); delay.prepare (sr); reverb.prepare (sr);
    tune.prepare (sr); harmony.prepare (sr); noise.prepare (sr); deess.prepare (sr); spatial.prepare (sr, maxBlock);
    warm = {}; running = {};
    bypassLine.prepare ({ sr, (juce::uint32) maxBlock, (juce::uint32) ch });
    latencyNow = computeLatency();
    bypassLine.setDelay ((float) latencyNow.load());
    setLatencySamples (latencyNow.load());
    for (auto& e : enable) e.reset (sr, 0.015);
    for (auto* v : { &inG, &outG, &wet, &vol }) v->reset (sr, 0.02);
    inG.setCurrentAndTargetValue (fromDb (get ("inGain")));
    outG.setCurrentAndTargetValue (fromDb (get ("outGain")));
    wet.setCurrentAndTargetValue (get ("bypass") > 0.5f ? 0.0f : get ("mix") * 0.01f);
    for (int m = 0; m < numModules; ++m) enable[(size_t) m].setCurrentAndTargetValue (get (moduleOnId[m]) > 0.5f ? 1.0f : 0.0f);
    sliceLen = juce::jmax (32, (int) (sr / 100.0)); sliceCount = 0; slice = {};
    load.reset (sr, maxBlock);
    inMeter.reset(); outMeter.reset();
}

void Processor::releaseResources() { finishRecording(); playing = false; }

std::array<int, numModules> Processor::getOrder() const
{
    std::array<int, numModules> o {}; const auto v = order.load();
    for (int i = 0; i < numModules; ++i) o[(size_t) i] = (int) ((v >> (4 * i)) & 0xf);
    return o;
}

void Processor::setOrder (const std::array<int, numModules>& o)
{
    juce::uint64 v = 0; int seen = 0;
    for (int i = 0; i < numModules; ++i)
    {
        const int m = o[(size_t) i];
        if (m < 0 || m >= numModules || (seen & (1 << m)) != 0) return;   // permutacion invalida
        seen |= 1 << m; v |= (juce::uint64) m << (4 * i);
    }
    order = v;
}

void Processor::moveModule (int module, int before)
{
    if (module == before) return;
    auto o = getOrder();
    std::vector<int> v (o.begin(), o.end());
    const auto from = std::find (v.begin(), v.end(), module) - v.begin();
    const auto to   = std::find (v.begin(), v.end(), before) - v.begin();
    v.erase (v.begin() + from);
    v.insert (v.begin() + to, module);
    std::copy (v.begin(), v.end(), o.begin());
    setOrder (o);
}

int Processor::computeLatency() const
{
    int n = saturation.latency;
    if (get ("nrOn") > 0.5f) n += NoiseReduction::latency();
    if (get ("atOn") > 0.5f) n += tune.latency();
    if (get ("hmOn") > 0.5f) n += harmony.latency();
    return n;
}

void Processor::handleMidi (const juce::MidiBuffer& midi)
{
    auto& notes = harmony.midiNotes;
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (m.isNoteOn())
        {
            if (std::find (notes.begin(), notes.end(), m.getNoteNumber()) != notes.end()) continue;
            auto free = std::find (notes.begin(), notes.end(), 0);
            if (free != notes.end()) *free = m.getNoteNumber();
        }
        else if (m.isNoteOff()) std::replace (notes.begin(), notes.end(), m.getNoteNumber(), 0);
        else if (m.isAllNotesOff() || m.isAllSoundOff()) notes.fill (0);
    }
}

void Processor::runModule (int m, Buf& b, double bpm)
{
    if (m == mSat)   // gestiona su propio fundido y latencia constante
    {
        saturation.process (b, { get ("satOn") > 0.5f, (int) get ("satType"), get ("satDrive"), get ("satMix"), get ("satTone"), get ("satOut") });
        active[mSat] = get ("satOn") > 0.5f;
        return;
    }
    auto& e = enable[(size_t) m];
    const bool on = get (moduleOnId[m]) > 0.5f;
    const int lag = m == mNoise ? NoiseReduction::latency() : m == mTune ? tune.latency() : m == mHarm ? harmony.latency() : 0;
    if (on && ! running[(size_t) m]) { warm[(size_t) m] = lag; running[(size_t) m] = true; }
    active[(size_t) m] = on;

    const bool warming = on && warm[(size_t) m] > 0;   // llenando el buffer: aun suena la senal seca
    e.setTargetValue (on && ! warming ? 1.0f : 0.0f);
    if (! on && (lag > 0 || ! e.isSmoothing()))
    {
        e.setCurrentAndTargetValue (0.0f);
        if (running[(size_t) m])
        {
            running[(size_t) m] = false;
            switch (m)
            {
                case mNoise: noise.reset(); break;    case mGate: gate.reset(); break;     case mTune: tune.reset(); break;
                case mHarm: harmony.reset(); break;   case mEq: eq.reset(); break;         case mDeess: deess.reset(); break;
                case mComp: comp.reset(); break;      case mSpatial: spatial.reset(); break;
                case mDelay: delay.reset(); break;    default: reverb.reset(); break;
            }
        }
        return;
    }
    const bool fading = warming || e.isSmoothing();
    if (fading) for (int c = 0; c < b.getNumChannels(); ++c) scratch.copyFrom (c, 0, b, c, 0, b.getNumSamples());
    if (warming) warm[(size_t) m] -= b.getNumSamples();

    switch (m)
    {
        case mNoise:
            noise.process (b, { get ("nrAmount"), get ("nrThresh"), get ("nrReduce"), get ("nrAttack"), get ("nrRelease"), get ("nrProfile") > 0.5f });
            break;
        case mTune:
        {
            int custom = 0;
            static const auto ids = [] { std::array<juce::String, 12> a; for (int n = 0; n < 12; ++n) a[(size_t) n] = "note" + juce::String (n); return a; }();
            for (int n = 0; n < 12; ++n) if (get (ids[(size_t) n]) > 0.5f) custom |= 1 << n;
            tune.process (b, { (int) get ("key"), (int) get ("scale"), custom, get ("atRetune"), get ("atHuman"), get ("atFlex"),
                               get ("atRef"), get ("atFormant") > 0.5f, get ("atMode") > 0.5f });
            break;
        }
        case mHarm:
        {
            static const auto ids = []
            {
                const char* what[] = { "Vol", "Pan", "Pitch", "Octave", "Detune", "Formant", "Width", "Delay", "Human", "Interval",
                                       "Vib", "Sync", "Rate", "Depth", "VDelay", "Fade", "VHuman", "Phase", "Div" };
                std::array<std::array<juce::String, 19>, 4> a;
                for (int v = 0; v < 4; ++v) for (int k = 0; k < 19; ++k) a[(size_t) v][(size_t) k] = voiceId (v, what[k]);
                return a;
            }();
            int custom = 0;
            static const auto noteIds = [] { std::array<juce::String, 12> a; for (int n = 0; n < 12; ++n) a[(size_t) n] = "note" + juce::String (n); return a; }();
            for (int n = 0; n < 12; ++n) if (get (noteIds[(size_t) n]) > 0.5f) custom |= 1 << n;
            Harmonizer::P p { get ("hmMix"), get ("hmSpread"), get ("hmDetune"), (int) get ("hmVoices") + 1, (int) get ("hmKey"),
                              (int) get ("hmScale"), custom, (int) get ("hmMode"), get ("atRef"), bpm, {} };
            for (size_t v = 0; v < 4; ++v)
            {
                auto g = [this, v] (size_t k) { return get (ids[v][k]); };
                p.v[v] = { g (0), g (1), g (2), std::round (g (3)), g (4), g (5), g (6), g (7), g (8), (int) g (9),
                           g (10) > 0.5f, g (11) > 0.5f, g (12), g (13), g (14), g (15), g (16), g (17), (int) g (18) };
            }
            harmony.process (b, p);
            break;
        }
        case mDeess:
            deess.process (b, { get ("dsFreq"), get ("dsThresh"), get ("dsAmount"), get ("dsWidth"), get ("dsMode") < 0.5f });
            break;
        case mSpatial:
            spatial.process (b, { get ("spWidth"), get ("spDepth"), get ("spPresence"), get ("spAir"), get ("spWarmth"),
                                  get ("spSpread"), get ("spEarly"), get ("spPre"), get ("spMix") });
            break;
        case mGate:
            gate.process (b, { get ("gateThresh"), get ("gateRange"), get ("gateAttack"), get ("gateHold"), get ("gateRelease"), get ("gateHyst") });
            break;
        case mEq:
        {
            std::array<Eq::Band, 6> bands;
            static const std::array<std::array<juce::String, 5>, 6> names = []
            {
                std::array<std::array<juce::String, 5>, 6> n;
                for (int i = 0; i < 6; ++i)
                    n[(size_t) i] = { bandId (i, "On"), bandId (i, "Type"), bandId (i, "Freq"), bandId (i, "Gain"), bandId (i, "Q") };
                return n;
            }();
            for (size_t i = 0; i < 6; ++i)
                bands[i] = { get (names[i][0]) > 0.5f, (int) get (names[i][1]), get (names[i][2]), get (names[i][3]), get (names[i][4]) };
            eq.process (b, bands);
            break;
        }
        case mComp:
            comp.process (b, { get ("compThresh"), get ("compRatio"), get ("compAttack"), get ("compRelease"),
                               get ("compKnee"), get ("compMakeup"), get ("compMix"), get ("compAuto") > 0.5f });
            break;
        case mDelay:
        {
            float ms = get ("dlyTime");
            if (get ("dlySync") > 0.5f)
            {
                static constexpr double beats[] = { 1.0, 0.5, 0.75, 0.25, 0.375, 0.125 };
                ms = (float) (60000.0 / bpm * beats[juce::jlimit (0, 5, (int) get ("dlyDiv"))]);
            }
            delay.process (b, voice, { ms, get ("dlyFb"), get ("dlyMix"), get ("dlyLoCut"), get ("dlyHiCut"), get ("dlyWidth"),
                                       (int) get ("dlyMode"), get ("dlyPing") > 0.5f, get ("duckOn") > 0.5f,
                                       get ("duckSens"), get ("duckThresh"), get ("duckAmt"), get ("duckAtk"), get ("duckRel") });
            break;
        }
        default:
            reverb.process (b, voice, { (int) get ("revType"), get ("revDecay"), get ("revPre"), get ("revSize"), get ("revDamp"),
                                        get ("revDiff"), get ("revWidth"), get ("revLoCut"), get ("revHiCut"), get ("revMix"), get ("revDuck") });
            break;
    }

    if (fading)
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float g = e.getNextValue();
            for (int c = 0; c < b.getNumChannels(); ++c)
            {
                const float d = scratch.getSample (c, i);
                b.setSample (c, i, d + g * (b.getSample (c, i) - d));
            }
        }
}

void Processor::processBlock (Buf& io, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    handleMidi (midi);
    if (const int lat = computeLatency(); lat != latencyNow.load())
    {
        latencyNow = lat;
        bypassLine.setDelay ((float) lat);
        triggerAsyncUpdate();
    }
    const int total = io.getNumSamples(), ch = juce::jmin (io.getNumChannels(), work.getNumChannels());
    if (total == 0 || ch == 0) return;
    juce::AudioProcessLoadMeasurer::ScopedTimer timer (load, total);

    if (getTotalNumInputChannels() == 1 && ch > 1) io.copyFrom (1, 0, io, 0, 0, total);

    double bpm = 120.0;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto t = pos->getBpm()) bpm = juce::jlimit (30.0, 300.0, *t);

    // Algunos DAW entregan bloques mayores que el anunciado: se trocea.
    for (int start = 0; start < total; start += maxBlock)
    {
        const int n = juce::jmin (maxBlock, total - start);
        work.setSize (ch, n, false, false, true);
        voice.setSize (ch, n, false, false, true);
        dryIn.setSize (ch, n, false, false, true);
        for (int c = 0; c < ch; ++c) work.copyFrom (c, 0, io, c, start, n);

        if (recording)
        {
            const juce::SpinLock::ScopedTryLockType l (writerLock);
            if (l.isLocked() && writer != nullptr)
            {
                const float* ptrs[2] = { work.getReadPointer (0), work.getReadPointer (ch > 1 ? 1 : 0) };
                writer->write (ptrs, n);
            }
        }

        if (playing)   // el archivo reemplaza a la entrada en vivo y pasa por toda la cadena
        {
            const juce::SpinLock::ScopedTryLockType l (clipLock);
            if (l.isLocked() && clip != nullptr)
            {
                const auto& a = clip->audio;
                const double step = clip->rate / sr; double p = position.load();
                vol.setTargetValue (playerVolume);
                for (int i = 0; i < n; ++i)
                {
                    const int k = (int) p; const float g = vol.getNextValue(), f = (float) (p - k);
                    for (int c = 0; c < ch; ++c)
                    {
                        const int src = juce::jmin (c, a.getNumChannels() - 1);
                        const float s0 = k < a.getNumSamples() ? a.getSample (src, k) : 0.0f;
                        const float s1 = k + 1 < a.getNumSamples() ? a.getSample (src, k + 1) : 0.0f;
                        work.setSample (c, i, g * (s0 + f * (s1 - s0)));
                    }
                    p += step;
                }
                if (p >= a.getNumSamples()) { playing = false; p = 0; }
                position = p;
            }
            else work.clear();
        }

        inG.setTargetValue (fromDb (get ("inGain")));
        inG.applyGain (work, n);
        inMeter.push (work, sr);

        for (int c = 0; c < ch; ++c)
        {
            voice.copyFrom (c, 0, work, c, 0, n);
            for (int i = 0; i < n; ++i)
            {
                bypassLine.pushSample (c, io.getSample (c, start + i));
                dryIn.setSample (c, i, bypassLine.popSample (c));
            }
        }

        for (int m : getOrder()) runModule (m, work, bpm);

        outG.setTargetValue (fromDb (get ("outGain")));
        outG.applyGain (work, n);

        const bool bypass = get ("bypass") > 0.5f;
        wet.setTargetValue (bypass ? 0.0f : get ("mix") * 0.01f);
        for (int i = 0; i < n; ++i)
        {
            const float w = wet.getNextValue();
            for (int c = 0; c < ch; ++c)
            {
                const float d = dryIn.getSample (c, i);
                work.setSample (c, i, d + w * (work.getSample (c, i) - d));
            }
        }

        if (get ("protect") > 0.5f && ! bypass)   // limitador suave: nunca supera 0 dBFS
            for (int c = 0; c < ch; ++c)
            {
                auto* d = work.getWritePointer (c);
                for (int i = 0; i < n; ++i)
                {
                    const float a = std::abs (d[i]);
                    if (a > 0.9f) d[i] = std::copysign (0.9f + 0.098f * std::tanh ((a - 0.9f) / 0.098f), d[i]);
                }
            }

        outMeter.push (work, sr);

        for (int i = 0; i < n; ++i)
        {
            const float in = voice.getSample (0, i), out = work.getSample (0, i);
            slice.inMin = juce::jmin (slice.inMin, in);   slice.inMax = juce::jmax (slice.inMax, in);
            slice.outMin = juce::jmin (slice.outMin, out); slice.outMax = juce::jmax (slice.outMax, out);
            if (++sliceCount >= sliceLen) { scope.push (slice); slice = {}; sliceCount = 0; }
            spectrum.push (ch > 1 ? 0.5f * (out + work.getSample (1, i)) : out);
        }

        for (int c = 0; c < ch; ++c) io.copyFrom (c, start, work, c, 0, n);
    }
    cpu = (float) load.getLoadAsProportion();
}

void Processor::processBlockBypassed (Buf& io, juce::MidiBuffer&)
{
    for (int c = 0; c < juce::jmin (io.getNumChannels(), dryIn.getNumChannels()); ++c)
    {
        auto* d = io.getWritePointer (c);
        for (int i = 0; i < io.getNumSamples(); ++i) { bypassLine.pushSample (c, d[i]); d[i] = bypassLine.popSample (c); }
    }
}

//============================================================================== estado y presets
juce::ValueTree Processor::copyState()
{
    auto s = apvts.copyState();
    s.setProperty ("order", (juce::int64) order.load(), nullptr);
    s.setProperty ("noiseProfile", noise.saveProfile(), nullptr);
    s.setProperty ("presetName", currentPreset, nullptr);
    return s;
}

void Processor::applyState (const juce::ValueTree& s)
{
    if (! s.hasType (apvts.state.getType())) return;
    apvts.replaceState (s.createCopy());
    const auto v = (juce::uint64) (juce::int64) s.getProperty ("order", (juce::int64) 0xA9876543210LL);
    noise.loadProfile (s.getProperty ("noiseProfile", "").toString());
    currentPreset = s.getProperty ("presetName", "Default Preset").toString();
    std::array<int, numModules> o {};
    for (int i = 0; i < numModules; ++i) o[(size_t) i] = (int) ((v >> (4 * i)) & 0xf);
    setOrder (o);
}

void Processor::getStateInformation (juce::MemoryBlock& m)
{
    if (auto xml = copyState().createXml()) copyXmlToBinary (*xml, m);
}

void Processor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        applyState (juce::ValueTree::fromXml (*xml));
        undo.clearUndoHistory();
    }
}

void Processor::set (const juce::String& id, float value)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
}

void Processor::toggleAB()
{
    auto current = copyState();
    if (otherState.isValid()) applyState (otherState);
    otherState = current;
    abIsB = ! abIsB;
    undo.clearUndoHistory();
}

juce::StringArray Processor::factoryPresets()
{
    return { "Modern Rap Vocal", "Trap Vocal", "Melodic Rap", "Hard Autotune", "Clean Studio Vocal", "Warm Vocal",
             "Aggressive Vocal", "Dark Vocal", "Bright Vocal", "Radio Vocal", "Lo-Fi Vocal", "Ambient Vocal" };
}

void Processor::applyCompPreset (int i)
{
    //                      thr  ratio atk  rel  knee makeup
    static const float t[6][6] = { { -18, 2.5f, 15, 120, 9, 2 },  { -22, 4, 5, 80, 6, 4 },   { -28, 8, 2, 60, 3, 7 },
                                   { -20, 2, 25, 200, 12, 1.5f }, { -24, 5, 8, 150, 6, 5 },  { -34, 12, 1, 100, 3, 10 } };
    if (i < 0 || i > 5) return;
    undo.beginNewTransaction ("Comp preset");
    const char* ids[] = { "compThresh", "compRatio", "compAttack", "compRelease", "compKnee", "compMakeup" };
    for (int k = 0; k < 6; ++k) set (ids[k], t[i][k]);
    set ("compOn", 1); set ("compMix", 100); set ("compAuto", 0);
}

void Processor::loadFactoryPreset (int i)
{
    if (i < 0 || i >= factoryPresets().size()) return;
    currentPreset = factoryPresets()[i];
    undo.beginNewTransaction ("Preset");
    for (auto* p : getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (const auto id = r->getParameterID(); id != "bypass" && id != "inGain" && id != "key" && id != "scale" && id != "hmKey" && id != "hmScale"
                && ! id.startsWith ("note") && ! id.startsWith ("nr") && id != "atRef")
                r->setValueNotifyingHost (r->getDefaultValue());
    setOrder ({ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 });

    auto band = [this] (int b, float freq, float gain, float q) { set (bandId (b, "Freq"), freq); set (bandId (b, "Gain"), gain); set (bandId (b, "Q"), q); };
    auto compres = [this] (float th, float ra, float at, float re, float mk)
    { set ("compThresh", th); set ("compRatio", ra); set ("compAttack", at); set ("compRelease", re); set ("compMakeup", mk); };
    auto sat = [this] (int type, float drive, float mix) { set ("satOn", 1); set ("satType", (float) type); set ("satDrive", drive); set ("satMix", mix); };
    auto dly = [this] (int div, float fb, float mix) { set ("dlyOn", 1); set ("dlyDiv", (float) div); set ("dlyFb", fb); set ("dlyMix", mix); };
    auto rev = [this] (int type, float decay, float mix) { set ("revOn", 1); set ("revType", (float) type); set ("revDecay", decay); set ("revMix", mix); };

    auto tuneTo = [this] (bool hard, float retune, float human) { set ("atOn", 1); set ("atMode", hard ? 1.0f : 0.0f); set ("atRetune", retune); set ("atHuman", human); };
    if (i == 0) tuneTo (false, 30, 20);
    if (i == 1) tuneTo (false, 5, 0);
    if (i == 2) tuneTo (false, 12, 25);
    if (i != 10) { set ("dsOn", 1); }

    switch (i)
    {
        case 3:  tuneTo (true, 0, 0); set ("gateOn", 1); band (0, 100, 0, 0.71f); band (5, 11000, 3, 0.71f); compres (-24, 5, 3, 80, 5);
                 sat (2, 25, 35); dly (1, 30, 16); rev (2, 1.5f, 16); break;
        case 0:  set ("gateOn", 1); band (0, 90, 0, 0.71f); band (1, 250, -2.5f, 1); band (4, 4500, 2.5f, 0.9f); band (5, 11000, 2, 0.71f);
                 compres (-22, 4, 5, 80, 4); sat (0, 25, 40); rev (0, 0.6f, 8); break;
        case 1:  set ("gateOn", 1); band (0, 110, 0, 0.71f); band (2, 500, -2, 1.2f); band (5, 10000, 4, 0.71f);
                 compres (-26, 6, 2, 70, 6); sat (2, 30, 45); dly (1, 30, 18); rev (2, 1.4f, 14); break;
        case 2:  band (0, 90, 0, 0.71f); band (1, 300, -2, 1); band (5, 12000, 3, 0.71f);
                 compres (-22, 3.5f, 8, 120, 4); sat (3, 20, 40); dly (2, 35, 20); rev (2, 2.2f, 24); set ("revDuck", 6); break;
        case 4:  band (0, 75, 0, 0.71f); band (1, 280, -1.5f, 1); band (4, 5000, 1.5f, 0.8f); compres (-18, 2.5f, 15, 120, 2); rev (0, 0.5f, 6); break;
        case 5:  band (1, 180, 2.5f, 0.8f); band (3, 3000, -1.5f, 1); band (5, 10000, -1, 0.71f);
                 compres (-20, 3, 12, 150, 3); sat (1, 30, 50); rev (3, 1.1f, 12); break;
        case 6:  set ("gateOn", 1); band (0, 100, 0, 0.71f); band (3, 2500, 3.5f, 1); band (4, 5500, 2, 1);
                 compres (-30, 8, 1.5f, 60, 8); sat (4, 35, 35); break;
        case 7:  band (3, 2500, -2, 0.9f); band (4, 6000, -3, 0.8f); band (5, 9000, -5, 0.71f); band (1, 200, 1.5f, 0.8f);
                 compres (-22, 4, 8, 120, 4); sat (0, 30, 50); rev (0, 0.9f, 14); set ("revHiCut", 4000); break;
        case 8:  band (0, 110, 0, 0.71f); band (1, 300, -3, 1); band (4, 5000, 3, 0.8f); band (5, 11000, 5, 0.71f); compres (-20, 3, 6, 100, 3); rev (2, 1.2f, 12); break;
        case 9:  band (0, 150, 0, 0.71f); band (1, 250, -3, 1); band (3, 2000, 3, 0.8f); band (5, 10000, 1.5f, 0.71f); compres (-28, 6, 5, 120, 8); sat (2, 25, 40); break;
        case 10: band (0, 350, 0, 0.9f); band (3, 1500, 4, 1); set (bandId (5, "Type"), 4); band (5, 3500, 0, 0.9f);
                 compres (-24, 5, 5, 100, 5); sat (4, 45, 55); break;
        case 11: band (0, 110, 0, 0.71f); band (5, 12000, 3, 0.71f); compres (-20, 3, 10, 150, 3);
                 dly (0, 45, 22); set ("dlyPing", 1); rev (1, 4.5f, 38); set ("revDuck", 8); break;
        default: break;
    }
}

void Processor::applyHarmonyStyle (int i)
{
    if (i < 0 || i > 7) return;
    undo.beginNewTransaction ("Harmony style");
    struct V { int interval; float octave, pan, detune, delay, human, formant, width, vol; };
    //   Natural, Tight, Wide, Choir, Robotic, Vintage, Ethereal, Experimental
    static const V styles[8][4] = {
        { { 4, 0, -40, 6, 12, 30, 0, 20, -8 },   { 6, 0, 40, -6, 18, 30, 0, 20, -9 },   { 11, -1, 0, 0, 10, 20, 0, 0, -14 },  { 3, 0, 0, 0, 0, 0, 0, 0, -12 } },
        { { 4, 0, -20, 3, 2, 5, 0, 0, -8 },      { 6, 0, 20, -3, 4, 5, 0, 0, -9 },      { 0, 0, 0, 8, 6, 5, 0, 0, -12 },      { 11, 0, 0, 0, 0, 0, 0, 0, -12 } },
        { { 4, 0, -100, 14, 18, 30, 0, 60, -7 }, { 6, 0, 100, -14, 24, 30, 0, 60, -7 }, { 11, -1, -50, 8, 12, 20, 0, 40, -12 }, { 11, 0, 50, -8, 30, 20, 0, 40, -14 } },
        { { 0, 0, -80, 18, 22, 60, 0.7f, 50, -8 }, { 0, 0, 80, -18, 31, 60, -0.7f, 50, -8 }, { 4, 0, -40, 10, 17, 50, 0.4f, 40, -10 }, { 6, 0, 40, -10, 26, 50, -0.4f, 40, -10 } },
        { { 0, 0, -30, 0, 0, 0, -3, 0, -6 },     { 6, 0, 30, 0, 0, 0, 3, 0, -8 },       { 11, -1, 0, 0, 0, 0, -4, 0, -8 },    { 11, 0, 0, 0, 0, 0, 4, 0, -12 } },
        { { 4, 0, -50, 12, 28, 40, -1, 10, -9 }, { 8, -1, 50, -10, 36, 40, -1, 10, -10 }, { 6, -1, 0, 5, 20, 30, -1, 0, -12 },  { 0, 0, 0, 0, 0, 0, 0, 0, -12 } },
        { { 11, 0, -70, 9, 45, 40, 1.5f, 80, -10 }, { 6, 0, 70, -9, 60, 40, 1.5f, 80, -10 }, { 4, 1, -30, 12, 75, 40, 2, 80, -16 }, { 11, 1, 30, -12, 80, 40, 2, 80, -18 } },
        { { 1, 0, -100, 30, 33, 70, 3, 40, -9 }, { 5, 0, 100, -40, 55, 70, -3, 40, -9 }, { 10, -1, -50, 20, 70, 70, 4, 20, -12 }, { 2, 1, 50, -25, 12, 70, -4, 20, -14 } } };
    set ("hmOn", 1);
    set ("hmVoices", (i == 3 || i == 2 || i == 6 || i == 7) ? 3.0f : (i == 0 ? 1.0f : 2.0f));
    for (int v = 0; v < 4; ++v)
    {
        const auto& s = styles[i][v];
        set (voiceId (v, "Interval"), (float) s.interval); set (voiceId (v, "Octave"), s.octave); set (voiceId (v, "Pan"), s.pan);
        set (voiceId (v, "Detune"), s.detune); set (voiceId (v, "Delay"), s.delay); set (voiceId (v, "Human"), s.human);
        set (voiceId (v, "Formant"), s.formant); set (voiceId (v, "Width"), s.width); set (voiceId (v, "Vol"), s.vol);
        set (voiceId (v, "Pitch"), 0);
        set (voiceId (v, "Vib"), (i == 3 || i == 6 || i == 5) ? 1.0f : 0.0f);
    }
}

//============================================================================== reproductor
std::shared_ptr<const Clip> Processor::getClip() const { const juce::SpinLock::ScopedLockType l (clipLock); return clip; }

bool Processor::loadAudio (const juce::File& f)
{
    juce::AudioFormatManager formats; formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0 || r->lengthInSamples > (juce::int64) (r->sampleRate * 60 * 20)) return false;
    auto c = std::make_shared<Clip>();
    c->rate = r->sampleRate;
    c->audio.setSize ((int) juce::jlimit (1u, 2u, r->numChannels), (int) r->lengthInSamples);
    r->read (&c->audio, 0, c->audio.getNumSamples(), 0, true, true);
    playing = false;
    std::shared_ptr<const Clip> old;   // se libera fuera del lock
    { const juce::SpinLock::ScopedLockType l (clipLock); old = clip; clip = c; position = 0; }
    return true;
}

void Processor::play()   { finishRecording(); if (getClip() != nullptr) playing = true; }
void Processor::pause()  { playing = false; }
void Processor::stop()   { playing = false; position = 0; finishRecording(); }
void Processor::seek (double x) { if (auto c = getClip()) position = juce::jlimit (0.0, 1.0, x) * c->audio.getNumSamples(); }
double Processor::positionSeconds() const { auto c = getClip(); return c ? position.load() / c->rate : 0.0; }
double Processor::durationSeconds() const { auto c = getClip(); return c ? c->audio.getNumSamples() / c->rate : 0.0; }

void Processor::record()
{
    if (recording) { finishRecording(); return; }
    playing = false;
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("SONGE STUDIO/Recordings");
    if (! dir.createDirectory()) return;
    recordFile = dir.getNonexistentChildFile ("Take " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S"), ".wav");
    auto stream = recordFile.createOutputStream();
    if (stream == nullptr) return;
    juce::WavAudioFormat wav;
    auto* w = wav.createWriterFor (stream.get(), sr, 2, 24, {}, 0);
    if (w == nullptr) return;
    stream.release();
    writerThread.startThread();
    auto tw = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w, writerThread, 1 << 17);
    { const juce::SpinLock::ScopedLockType l (writerLock); writer = std::move (tw); }
    recording = true;
}

void Processor::finishRecording()
{
    if (! recording.exchange (false)) return;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> done;
    { const juce::SpinLock::ScopedLockType l (writerLock); done = std::move (writer); }
    done.reset();   // vuelca a disco
    loadAudio (recordFile);
}
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new songe::Processor(); }
