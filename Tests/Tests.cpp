#include "Processor.h"
#include "Editor.h"
#include <iostream>

using namespace songe;
static int failures = 0;
#define CHECK(c, m) do { const bool ok_ = (c); std::cout << (ok_ ? "  ok    " : "  FALLA ") << m << std::endl; if (! ok_) ++failures; } while (false)

static void setP (Processor& p, const juce::String& id, float v)
{ auto* a = p.apvts.getParameter (id); a->setValueNotifyingHost (a->convertTo0to1 (v)); }
static void flat (Processor& p)
{ for (auto* id : moduleOnId) setP (p, id, 0); setP (p, "protect", 0); }

// Procesa un seno (o silencio) y devuelve la salida completa.
static Buf run (Processor& p, double sr, int block, float amp, float hz, double seconds)
{
    const int total = (int) (sr * seconds);
    Buf out (2, total); juce::MidiBuffer midi;
    for (int s = 0; s < total; s += block)
    {
        const int n = juce::jmin (block, total - s);
        Buf b (2, n);
        for (int i = 0; i < n; ++i)
        { const float v = amp * std::sin (juce::MathConstants<double>::twoPi * hz * (s + i) / sr); b.setSample (0, i, v); b.setSample (1, i, v); }
        p.processBlock (b, midi);
        for (int c = 0; c < 2; ++c) out.copyFrom (c, s, b, c, 0, n);
    }
    return out;
}
static float levelDb (const Buf& b) { return toDb (b.getRMSLevel (0, b.getNumSamples() / 2, b.getNumSamples() / 2)) + 3.01f; }
static bool finite (const Buf& b)
{ for (int c = 0; c < b.getNumChannels(); ++c) for (int i = 0; i < b.getNumSamples(); ++i) if (! std::isfinite (b.getSample (c, i)) || std::abs (b.getSample (c, i)) > 4) return false; return true; }

// Frecuencia dominante por autocorrelacion en la segunda mitad.
static float pitchOf (const Buf& b, double sr, float lo = 80, float hi = 1000)
{
    const int start = b.getNumSamples() / 2, n = 8192;
    std::vector<double> c;
    const int minL = (int) (sr / hi), maxL = (int) (sr / lo);
    double best = -1;
    for (int lag = minL; lag <= maxL; ++lag)
    {
        double s = 0, e1 = 0, e2 = 0;
        for (int i = 0; i < n; ++i) { const double x = b.getSample (0, start + i), y = b.getSample (0, start + i + lag); s += x * y; e1 += x * x; e2 += y * y; }
        c.push_back (s / std::sqrt (e1 * e2 + 1e-20)); best = std::max (best, c.back());
    }
    for (size_t i = 1; i + 1 < c.size(); ++i)
        if (c[i] > 0.9 * best && c[i] >= c[i - 1] && c[i] >= c[i + 1])
        {
            const double den = c[i - 1] - 2 * c[i] + c[i + 1], frac = den != 0 ? 0.5 * (c[i - 1] - c[i + 1]) / den : 0;
            return (float) (sr / (minL + (double) i + frac));
        }
    return 0;
}
static float cents (float f, float ref) { return 1200.0f * std::log2 (f / ref); }

static void vocalTests (double sr)
{
    std::cout << "--- modulos vocales " << sr << " Hz" << std::endl;
    Processor p; p.setRateAndBufferSizeDetails (sr, 512); p.prepareToPlay (sr, 512); flat (p);
    const int base = p.latencySamples();
    auto sineAt = [sr] (float hz, int i) { return (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / sr); };

    setP (p, "atOn", 1); setP (p, "scale", 2); setP (p, "atRetune", 0); setP (p, "atHuman", 0); p.prepareToPlay (sr, 512);
    auto o = run (p, sr, 512, 0.4f, 226.0f, 1.5);   // A3 + 47 cents
    float f = pitchOf (o, sr);
    CHECK (std::abs (cents (f, 220)) < 8, "autotune corrige 226 Hz a A3 (" << f << " Hz)");
    CHECK (std::abs (levelDb (o) + 7.96f) < 2.0f, "autotune conserva el nivel (" << levelDb (o) << " dB)");
    CHECK (p.latencySamples() > base, "latencia con autotune: " << p.latencySamples());
    setP (p, "scale", 0); setP (p, "key", 0); p.prepareToPlay (sr, 512);
    o = run (p, sr, 512, 0.4f, 311.13f * 1.004f, 1.5); f = pitchOf (o, sr);   // D# no esta en C mayor
    CHECK (std::abs (cents (f, 329.63f)) < 10 || std::abs (cents (f, 293.66f)) < 10, "escala C mayor saca el D# de la voz (" << f << " Hz)");

    setP (p, "atOn", 0); setP (p, "hmOn", 1); setP (p, "hmMode", 2); setP (p, "hmVoices", 0); setP (p, "hmMix", 100);
    setP (p, "v1Interval", 6); setP (p, "v1Detune", 0); setP (p, "v1Human", 0); setP (p, "v1Vol", 0); setP (p, "v1Pan", 0); setP (p, "v1Delay", 0); setP (p, "v1Width", 0);
    auto removeLead = [&] (Buf y, float hz)   // resta la voz principal (retrasada) para dejar solo la armonia
    {
        const int lat = p.latencySamples();
        for (int i = lat; i < y.getNumSamples(); ++i) y.addSample (0, i, -0.3f * sineAt (hz, i - lat));
        return y;
    };
    auto voiceOnly = [&] (float hz) { p.prepareToPlay (sr, 512); return removeLead (run (p, sr, 512, 0.3f, hz, 1.5), hz); };
    f = pitchOf (voiceOnly (220), sr);
    CHECK (std::abs (cents (f, 329.63f)) < 12, "harmonizer manual: quinta justa (" << f << " Hz)");
    setP (p, "hmMode", 0); setP (p, "v1Interval", 4); setP (p, "hmKey", 0); setP (p, "hmScale", 0);
    f = pitchOf (voiceOnly (293.66f), sr);
    CHECK (std::abs (cents (f, 349.23f)) < 15, "harmonizer automatico: tercera diatonica de D = F (" << f << " Hz)");
    setP (p, "hmMode", 1); p.prepareToPlay (sr, 512);
    { juce::MidiBuffer midi; midi.addEvent (juce::MidiMessage::noteOn (1, 64, 0.8f), 0); Buf b (2, 512); b.clear(); p.processBlock (b, midi); }
    o = removeLead (run (p, sr, 512, 0.3f, 220, 1.5), 220); f = pitchOf (o, sr);
    CHECK (std::abs (cents (f, 329.63f)) < 15, "harmonizer MIDI: sigue la nota E4 (" << f << " Hz)");
    { juce::MidiBuffer midi; midi.addEvent (juce::MidiMessage::noteOff (1, 64), 0); Buf b (2, 512); b.clear(); p.processBlock (b, midi); }
    setP (p, "hmMode", 2); setP (p, "v1Vib", 1); setP (p, "v1Depth", 100); setP (p, "v1Rate", 2); setP (p, "v1VDelay", 0); setP (p, "v1Fade", 0); setP (p, "v1Interval", 0);
    p.prepareToPlay (sr, 512);
    {
        float lo = 1e9f, hi = 0; juce::MidiBuffer midi; int at = 0;   // senal continua
        for (int k = 0; k < (int) (sr * 2 / 512); ++k)
        {
            Buf blk (2, 512);
            for (int i = 0; i < 512; ++i, ++at) { const float v = 0.3f * sineAt (220, at); blk.setSample (0, i, v); blk.setSample (1, i, v); }
            p.processBlock (blk, midi);
            const float n = p.harmony.shown[0];
            if (k * 512 > sr * 0.5 && n > 0) { lo = std::min (lo, n); hi = std::max (hi, n); }
        }
        CHECK (hi - lo > 1.7f && hi - lo < 2.3f, "vibrato modifica la afinacion (" << (hi - lo) * 100 << " cents pico a pico)");
    }

    flat (p); setP (p, "dsOn", 1); setP (p, "dsFreq", 6500); setP (p, "dsThresh", -30); setP (p, "dsAmount", 100);
    o = run (p, sr, 512, 0.3f, 6500, 1); const float hiLvl = levelDb (o);
    o = run (p, sr, 512, 0.3f, 300, 1);
    CHECK (hiLvl < -18 && std::abs (levelDb (o) + 10.46f) < 0.3f, "de-esser: 6.5 kHz a " << hiLvl << " dB, 300 Hz intacto " << levelDb (o));

    flat (p); setP (p, "nrOn", 1); setP (p, "nrAmount", 100); setP (p, "nrReduce", 30);
    p.prepareToPlay (sr, 512);
    juce::Random rnd (7);
    auto noisy = [&] (float tone, double secs)
    {
        const int total = (int) (sr * secs); Buf b (2, total); juce::MidiBuffer midi;
        for (int i = 0; i < total; ++i)
        { const float v = 0.01f * (rnd.nextFloat() * 2 - 1) + tone * sineAt (500, i); b.setSample (0, i, v); b.setSample (1, i, v); }
        for (int s = 0; s < total; s += 512) { float* d[2] = { b.getWritePointer (0, s), b.getWritePointer (1, s) }; Buf part (d, 2, juce::jmin (512, total - s)); p.processBlock (part, midi); }
        return b;
    };
    noisy (0, 0.2); p.noise.learning = true; noisy (0, 1.5); p.noise.learning = false;
    o = noisy (0, 1); const float floorDb = levelDb (o);
    CHECK (floorDb < -55, "reduccion de ruido aprendido: -44.8 dB -> " << floorDb << " dB");
    o = noisy (0.3f, 1);
    CHECK (std::abs (levelDb (o) + 10.46f) < 0.6f, "la voz se conserva (" << levelDb (o) << " dB)");
    Processor q; juce::MemoryBlock mb; p.getStateInformation (mb); q.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (q.noise.hasProfile.load(), "perfil de ruido se guarda con el proyecto");

    flat (p); setP (p, "spOn", 1); setP (p, "spWidth", 100); setP (p, "spSpread", 100); setP (p, "spDepth", 0); setP (p, "spEarly", 0);
    p.prepareToPlay (sr, 512);
    o = run (p, sr, 512, 0.3f, 437, 1);
    float side = 0, monoErr = 0; const int lat = p.latencySamples();
    for (int i = o.getNumSamples() / 2; i < o.getNumSamples(); ++i)
    {
        side = std::max (side, std::abs (o.getSample (0, i) - o.getSample (1, i)));
        monoErr = std::max (monoErr, std::abs (0.5f * (o.getSample (0, i) + o.getSample (1, i)) - 0.3f * sineAt (437, i - lat)));
    }
    CHECK (side > 0.05f && monoErr < 0.01f, "spatial ensancha sin alterar la suma mono (error " << monoErr << ")");
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        std::cout << "--- " << sr << " Hz" << std::endl;
        Processor p; p.setRateAndBufferSizeDetails (sr, 512); p.prepareToPlay (sr, 512);
        const int lat = p.getLatencySamples();
        flat (p);
        auto o = run (p, sr, 512, 0.25f, 1000, 1);
        CHECK (std::abs (levelDb (o) + 12.04f) < 0.1f, "cadena plana: ganancia unitaria (" << levelDb (o) << " dB, latencia " << lat << ")");
        float err = 0; for (int i = 4096; i < o.getNumSamples(); ++i)
            err = juce::jmax (err, std::abs (o.getSample (0, i) - 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000 * (i - lat) / sr)));
        CHECK (finite (o) && err < 0.002f, "latencia declarada coincide con la real (error " << err << ")");

        setP (p, "eqOn", 1); setP (p, "eq1On", 0); setP (p, "eq3Freq", 1000); setP (p, "eq3Gain", 6);
        o = run (p, sr, 512, 0.25f, 1000, 1);
        CHECK (std::abs (levelDb (o) + 6.04f) < 0.3f, "EQ +6 dB a 1 kHz (" << levelDb (o) << ")");
        setP (p, "eqOn", 0); setP (p, "compOn", 1); setP (p, "compThresh", -24); setP (p, "compRatio", 4); setP (p, "compKnee", 0); setP (p, "compRelease", 500);
        o = run (p, sr, 512, 0.5f, 1000, 1.5);   // -6 dB pico -> reduccion teorica 13.5 dB
        CHECK (std::abs (levelDb (o) + 19.5f) < 1.5f, "compresor 4:1 (" << levelDb (o) << " dB, teorico -19.5)");
        setP (p, "compOn", 0); setP (p, "gateOn", 1); setP (p, "gateThresh", -40); setP (p, "gateRange", 40);
        o = run (p, sr, 512, 0.003f, 1000, 1.5);
        CHECK (levelDb (o) < -85, "gate atenua ruido bajo el umbral (" << levelDb (o) << ")");
        o = run (p, sr, 512, 0.25f, 1000, 1);
        CHECK (std::abs (levelDb (o) + 12.04f) < 0.2f, "gate deja pasar la voz");

        flat (p); setP (p, "satOn", 1); setP (p, "satDrive", 100); setP (p, "satMix", 100);
        for (int t = 0; t < 5; ++t)
        {
            setP (p, "satType", (float) t); o = run (p, sr, 512, 0.5f, 220, 0.5);
            CHECK (finite (o) && o.getMagnitude (0, o.getNumSamples()) > 0.05f, "saturacion tipo " << t);
        }
        flat (p); setP (p, "dlyOn", 1); setP (p, "dlySync", 0); setP (p, "dlyTime", 100); setP (p, "dlyMix", 100); setP (p, "duckOn", 0);
        p.prepareToPlay (sr, 512);
        { Buf b (2, (int) (sr * 0.2)); b.clear(); b.setSample (0, 0, 0.8f); b.setSample (1, 0, 0.8f); juce::MidiBuffer m; p.processBlock (b, m);
          const int at = lat + (int) (0.1 * sr);
          CHECK (b.getMagnitude (0, at - 8, 16) > 0.1f && b.getMagnitude (0, lat + 64, (int) (0.08 * sr)) < 0.01f, "delay: eco exactamente a 100 ms"); }
        flat (p); setP (p, "revOn", 1); setP (p, "revMix", 100);
        for (int t = 0; t < 5; ++t)
        {
            setP (p, "revType", (float) t); setP (p, "revDecay", 10); p.prepareToPlay (sr, 512);
            run (p, sr, 512, 0.5f, 330, 0.5);
            const auto tail = run (p, sr, 512, 0, 330, 3);
            const float early = tail.getRMSLevel (0, 0, (int) sr / 2), late = tail.getRMSLevel (0, (int) (2.5 * sr), (int) sr / 2);
            CHECK (finite (tail) && early > 1e-4f && late < early, "reverb tipo " << t << ": cola estable que decae");
        }
        // todo encendido, al maximo, con bloques irregulares mayores que el anunciado
        for (auto* id : moduleOnId) setP (p, id, 1); setP (p, "protect", 1); setP (p, "hmVoices", 3);
        setP (p, "inGain", 24); setP (p, "outGain", 24); setP (p, "dlyFb", 95);
        o = run (p, sr, 1777, 0.9f, 500, 2);
        CHECK (finite (o) && o.getMagnitude (0, o.getNumSamples()) <= 1.0f, "estres: sin NaN y la proteccion no supera 0 dBFS");
        setP (p, "bypass", 1); o = run (p, sr, 512, 0.25f, 1000, 1);
        CHECK (std::abs (levelDb (o) + 12.04f) < 0.1f, "bypass global = senal seca");
    }

    for (double sr : { 44100.0, 48000.0, 96000.0 }) vocalTests (sr);

    std::cout << "--- estado, orden, presets, reproductor" << std::endl;
    Processor p; p.prepareToPlay (48000, 512);
    p.moveModule (mReverb, mGate); setP (p, "compRatio", 9);
    juce::MemoryBlock mb; p.getStateInformation (mb);
    Processor q; q.setStateInformation (mb.getData(), (int) mb.getSize());
    CHECK (q.getOrder() == p.getOrder() && q.getOrder()[1] == mReverb, "orden de cadena se guarda y recupera");
    CHECK (std::abs (q.apvts.getRawParameterValue ("compRatio")->load() - 9) < 0.02f, "parametros se guardan y recuperan");
    for (int i = 0; i < 12; ++i)
        { p.loadFactoryPreset (i); CHECK (finite (run (p, 48000, 512, 0.4f, 440, 0.3)), "preset " << Processor::factoryPresets()[i]); }
    const float before = p.apvts.getRawParameterValue ("compRatio")->load();
    p.toggleAB(); setP (p, "compRatio", 12); p.toggleAB(); p.toggleAB();
    CHECK (std::abs (p.apvts.getRawParameterValue ("compRatio")->load() - 12) < 0.02f, "A/B conserva ambos lados (A=" << before << ")");

    auto wavFile = juce::File::createTempFile (".wav");
    { Buf b (1, 22050); for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, 0.5f * std::sin (i * 0.06f) * (0.3f + 0.7f * std::abs (std::sin (i * 0.0011f))));
      juce::WavAudioFormat w; std::unique_ptr<juce::AudioFormatWriter> wr (w.createWriterFor (new juce::FileOutputStream (wavFile), 44100, 1, 16, {}, 0)); wr->writeFromAudioSampleBuffer (b, 0, b.getNumSamples()); }
    flat (p); CHECK (p.loadAudio (wavFile), "cargar WAV 44.1k en sesion 48k");
    p.play(); auto o = run (p, 48000, 512, 0, 100, 0.25);
    CHECK (o.getMagnitude (0, o.getNumSamples()) > 0.3f && p.positionSeconds() > 0.2, "reproduccion pasa por la cadena");
    p.stop(); CHECK (p.positionSeconds() == 0.0 && ! p.isPlaying(), "stop");
    p.record(); run (p, 48000, 512, 0.3f, 440, 0.5); p.record();
    CHECK (std::abs (p.durationSeconds() - 0.5) < 0.02, "grabacion de la entrada en vivo (" << p.durationSeconds() << " s)");

    {
        auto pump = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (700); };
        flat (p); pump(); p.undo.clearUndoHistory();
        auto ratio = [&p] { return p.apvts.getRawParameterValue ("compRatio")->load(); };
        setP (p, "compRatio", 3); pump(); p.undo.beginNewTransaction(); setP (p, "compRatio", 7); pump();
        p.undo.undo(); CHECK (std::abs (ratio() - 3) < 0.02f, "undo (" << ratio() << ")");
        p.undo.redo(); CHECK (std::abs (ratio() - 7) < 0.02f, "redo (" << ratio() << ")");
    }

    if (argc > 1)   // capturas de la interfaz real
    {
        p.loadFactoryPreset (1); p.applyHarmonyStyle (0); setP (p, "spOn", 1); setP (p, "nrOn", 1);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        ed->setSize (1672, 941);
        p.play();
        for (int i = 0; i < 40; ++i) { run (p, 48000, 512, 0, 100, 0.01); juce::MessageManager::getInstance()->runDispatchLoopUntil (35); }
        auto shot = [&] (const juce::String& name)
        {
            const auto img = ed->createComponentSnapshot (ed->getLocalBounds());
            juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]).getChildFile (name)); f.deleteFile();
            juce::FileOutputStream s (f); juce::PNGImageFormat().writeImageToStream (img, s);
        };
        shot ("ui.png");
        static_cast<Editor*> (ed.get())->openModule (mEq); juce::MessageManager::getInstance()->runDispatchLoopUntil (100); shot ("ui_eq.png");
        static_cast<Editor*> (ed.get())->openModule (mHarm); juce::MessageManager::getInstance()->runDispatchLoopUntil (100); shot ("ui_harm.png");
        static_cast<Editor*> (ed.get())->openModule (mDelay); juce::MessageManager::getInstance()->runDispatchLoopUntil (100); shot ("ui_delay.png");
    }
    wavFile.deleteFile();
    std::cout << (failures == 0 ? "TODO OK" : "FALLOS: " + std::to_string (failures)) << std::endl;
    return failures == 0 ? 0 : 1;
}
