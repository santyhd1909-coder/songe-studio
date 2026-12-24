#pragma once
// Procesamiento vocal: deteccion de tono, PSOLA, AutoTune, Harmonizer, reduccion de ruido, De-Esser, Spatial.
#include "DSP.h"
#include <cmath>
#include <cstdint>

namespace songe
{
inline float hzToNote (float hz, float ref) { return 69.0f + 12.0f * std::log2 (hz / ref); }
inline float semis (float s) { return std::pow (2.0f, s / 12.0f); }

// scale: 0 mayor, 1 menor, 2 cromatica, 3 personalizada. mask = bits de las 12 notas absolutas (C=0).
inline int scaleMask (int key, int scale, int custom)
{
    if (scale == 2) return 0xfff;
    if (scale == 3) return custom == 0 ? 0xfff : custom;
    const int rel = scale == 0 ? 0xAB5 : 0x5AD;
    return ((rel << key) | (rel >> (12 - key))) & 0xfff;
}
inline bool inScale (int note, int mask) { return (mask >> (((note % 12) + 12) % 12)) & 1; }
inline int nearestInScale (float note, int mask)
{
    int best = (int) std::lround (note); float d = 100.0f;
    for (int n = (int) note - 12; n <= (int) note + 13; ++n)
        if (inScale (n, mask) && std::abs ((float) n - note) < d) { d = std::abs ((float) n - note); best = n; }
    return best;
}

//==============================================================================
// YIN sobre una version diezmada de la senal.
struct PitchTracker
{
    double sr = 44100, dsr = 14700; int decim = 3, window = 0, maxTau = 0, minTau = 0, w = 0, count = 0, dc = 0;
    std::vector<float> ring, frame, diff; float acc = 0; OnePole aa1, aa2; float aaCoef = 0.5f;
    float hz = 0;   // 0 = sin tono
    void prepare (double s)
    {
        sr = s; decim = juce::jmax (1, (int) std::lround (s / 15000.0)); dsr = s / decim;
        maxTau = (int) (dsr / 70.0); minTau = juce::jmax (2, (int) (dsr / 1000.0)); window = maxTau;
        ring.assign ((size_t) (window + maxTau + 1), 0.0f); frame = ring; diff.assign ((size_t) maxTau + 1, 0.0f);
        aaCoef = poleFor ((float) (dsr * 0.35), s); reset();
    }
    void reset() { std::fill (ring.begin(), ring.end(), 0.0f); w = count = dc = 0; acc = 0; hz = 0; aa1 = {}; aa2 = {}; }
    void push (float x)
    {
        x = aa2.lp (aa1.lp (x, aaCoef), aaCoef);
        acc += x;
        if (++dc < decim) return;
        ring[(size_t) w] = acc / (float) decim; acc = 0; dc = 0;
        if (++w == (int) ring.size()) w = 0;
        if (++count >= juce::jmax (1, (int) (dsr * 0.006))) { count = 0; analyse(); }
    }
    void analyse()
    {
        const int n = (int) ring.size(); float energy = 0;
        for (int i = 0; i < n; ++i) frame[(size_t) i] = ring[(size_t) ((w + i) % n)];
        for (int i = n - window; i < n; ++i) energy += frame[(size_t) i] * frame[(size_t) i];
        if (energy / (float) window < 1.0e-6f) { hz = 0; return; }
        const float* end = frame.data() + n - window;
        float running = 0; diff[0] = 1;
        for (int tau = 1; tau <= maxTau; ++tau)
        {
            float d = 0;
            const float* lag = end - tau;
            for (int i = 0; i < window; ++i) { const float e = end[i] - lag[i]; d += e * e; }
            running += d;
            diff[(size_t) tau] = running > 0 ? d * (float) tau / running : 1.0f;
        }
        int best = -1;
        for (int tau = minTau; tau < maxTau; ++tau)
            if (diff[(size_t) tau] < 0.15f)
            {
                while (tau + 1 < maxTau && diff[(size_t) tau + 1] < diff[(size_t) tau]) ++tau;
                best = tau; break;
            }
        if (best < 0) { hz = 0; return; }
        const float a = diff[(size_t) best - 1], b = diff[(size_t) best], c = diff[(size_t) best + 1];
        const float den = a - 2 * b + c;
        const float frac = std::abs (den) > 1.0e-9f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / den) : 0.0f;
        hz = (float) (dsr / ((float) best + frac));
    }
};

//==============================================================================
// Entrada compartida para los desplazadores PSOLA: historial de audio, periodo y latencia fija.
struct Source
{
    static constexpr int size = 1 << 15, mask = size - 1;
    std::array<std::vector<float>, 2> ch; std::vector<float> mono;
    PitchTracker tracker;
    double sr = 44100; int64_t now = 0; int latency = 0; float maxPeriod = 0;
    static int latencyFor (double s) { return (int) (s / 70.0 * 2.6); }
    void prepare (double s)
    {
        sr = s; for (auto& c : ch) c.assign (size, 0.0f); mono.assign (size, 0.0f);
        tracker.prepare (s); maxPeriod = (float) (s / 70.0); latency = latencyFor (s); reset();
    }
    void reset() { for (auto& c : ch) std::fill (c.begin(), c.end(), 0.0f); std::fill (mono.begin(), mono.end(), 0.0f); tracker.reset(); now = 0; }
    void push (float l, float r)
    {
        const int i = (int) (now & mask);
        ch[0][(size_t) i] = l; ch[1][(size_t) i] = r; mono[(size_t) i] = 0.5f * (l + r);
        tracker.push (mono[(size_t) i]); ++now;
    }
    bool voiced() const { return tracker.hz > 0; }
    float period() const { return voiced() ? juce::jlimit ((float) (sr / 1000.0), maxPeriod, (float) (sr / tracker.hz)) : (float) (sr * 0.005); }
    float at (const std::vector<float>& v, double pos) const
    {
        const int64_t i = (int64_t) std::floor (pos); const float f = (float) (pos - (double) i);
        if (i < 0) return 0.0f;
        return v[(size_t) (i & mask)] * (1 - f) + v[(size_t) ((i + 1) & mask)] * f;
    }
};

// TD-PSOLA: cambia el tono (ratio) y los formantes (formant) por separado. Salida retrasada src.latency muestras.
struct Shifter
{
    static constexpr int size = Source::size, mask = Source::mask;
    std::array<std::vector<float>, 2> ola; std::vector<float> weight;
    double synth = 0, mark = 0;
    void prepare() { for (auto& o : ola) o.assign (size, 0.0f); weight.assign (size, 0.0f); reset(); }
    void reset() { for (auto& o : ola) std::fill (o.begin(), o.end(), 0.0f); std::fill (weight.begin(), weight.end(), 0.0f); synth = mark = 0; }

    // Busca la marca siguiente alineada con la forma de onda anterior.
    double refine (const Source& s, double previous, double guess, float period) const
    {
        const int range = (int) (period * 0.12f), half = (int) (period * 0.5f);
        const int step = juce::jmax (1, half / 80);
        double best = guess; float score = -1.0e30f;
        for (int o = -range; o <= range; o += step)
        {
            float c = 0, e = 1.0e-9f;
            for (int i = -half; i < half; i += step)
            {
                const float a = s.at (s.mono, previous + i), b = s.at (s.mono, guess + o + i);
                c += a * b; e += b * b;
            }
            const float v = c / std::sqrt (e) - 1.0e-6f * (float) std::abs (o);
            if (v > score) { score = v; best = guess + o; }
        }
        return best;
    }
    // Llamar una vez por muestra despues de src.push().
    void process (const Source& s, float ratio, float formant, float& l, float& r, int channels = 2)
    {
        const int64_t out = s.now - 1 - s.latency;
        const float P = s.period();
        ratio = juce::jlimit (0.25f, 4.0f, ratio); formant = juce::jlimit (0.7f, 1.4f, formant);
        if (! s.voiced()) { ratio = 1.0f; formant = 1.0f; }
        while (synth <= (double) out + P + 1)
        {
            if (! s.voiced() || std::abs (mark - synth) > 2.0 * s.maxPeriod) mark = synth;
            else
                while (mark + P * 0.5 < synth && mark + P * (1.2 + formant) < (double) s.now)
                    mark = refine (s, mark, mark + P, P);
            const int half = juce::jmax (8, (int) P);
            const int64_t centre = (int64_t) std::floor (synth);
            const double frac = synth - (double) centre;
            for (int i = -half + 1; i <= half; ++i)
            {
                const int64_t t = centre + i;
                if (t < out || t < 0) continue;
                const double rel = (double) i - frac;
                const float x = (float) (rel / half);
                if (std::abs (x) >= 1.0f) continue;
                const float win = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * x);
                const size_t k = (size_t) (t & mask);
                for (int c = 0; c < channels; ++c) ola[(size_t) c][k] += win * s.at (s.ch[(size_t) c], mark + rel * formant);
                weight[k] += win;
            }
            synth += juce::jmax (8.0f, P / ratio);
        }
        l = r = 0;
        if (out < 0) return;
        const size_t k = (size_t) (out & mask);
        const float norm = 1.0f / juce::jmax (1.0f, weight[k]);
        l = ola[0][k] * norm; r = (channels > 1 ? ola[1][k] * norm : l);
        ola[0][k] = ola[1][k] = weight[k] = 0;
    }
};

//==============================================================================
struct AutoTune
{
    struct P { int key, scale, custom; float retune, humanize, flex, ref; bool formant, hard; };
    Source src; Shifter shifter;
    float correction = 0; int lastTarget = -1000; float held = 0;
    std::atomic<float> detected { -1 }, target { -1 };
    void prepare (double s) { src.prepare (s); shifter.prepare(); reset(); }
    void reset() { src.reset(); shifter.reset(); correction = 0; lastTarget = -1000; held = 0; detected = -1; target = -1; }
    int latency() const { return src.latency; }
    void process (Buf& b, const P& p)
    {
        const int ch = b.getNumChannels(), mask = scaleMask (p.key, p.scale, p.custom);
        const float dt = (float) (1.0 / src.sr);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            src.push (b.getSample (0, i), b.getSample (ch > 1 ? 1 : 0, i));
            float want = 0, tauMs = p.hard ? 0.0f : p.retune;
            if (src.voiced())
            {
                const float note = hzToNote (src.tracker.hz, p.ref);
                int t = nearestInScale (note, mask);
                // histeresis para que no oscile entre dos notas
                if (lastTarget > -1000 && inScale (lastTarget, mask) && std::abs (note - lastTarget) < std::abs (note - t) + 0.15f) t = lastTarget;
                held = t == lastTarget ? held + dt : 0.0f; lastTarget = t;
                want = (float) t - note;
                if (! p.hard)
                {
                    const float window = 1.0f - 0.8f * p.flex * 0.01f;   // Flex-Tune: lejos de la nota se corrige menos
                    if (p.flex > 0 && std::abs (want) > window) want *= window / std::abs (want) * juce::jmax (0.0f, 1.0f - (std::abs (want) - window) * 2.0f);
                    if (held > 0.15f) tauMs += p.humanize * 4.0f;        // Humanize: notas largas mas libres
                }
                detected = note; target = (float) t;
            }
            else { lastTarget = -1000; held = 0; detected = -1; target = -1; }
            const float a = tauMs <= 0.1f ? 0.0f : std::exp (-dt / (tauMs * 0.001f));
            correction = a * correction + (1 - a) * want;
            const float ratio = semis (correction);
            float l, r;
            shifter.process (src, ratio, p.formant ? 1.0f : ratio, l, r, ch);
            b.setSample (0, i, l); if (ch > 1) b.setSample (1, i, r);
        }
    }
};

//==============================================================================
struct Harmonizer
{
    struct Voice
    {
        float vol, pan, pitch, octave, detune, formant, width, delay, humanize;
        int interval;
        bool vib, vibSync; float rate, depth, vibDelay, fade, vibHuman, phase; int division;
    };
    struct P { float mix, spread, detune; int voices, key, scale, custom, mode; float ref; double bpm; std::array<Voice, 4> v; };
    static constexpr int intervalSemis[13] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 12, 0 };
    static constexpr int intervalSteps[13] = { 0, 1, 1, 2, 2, 3, 4, 5, 5, 6, 6, 7, 0 };

    struct State
    {
        Shifter shifter; std::vector<float> line; int w = 0;
        float phase = 0, vibAge = 0, drift = 0, driftTarget = 0, ratio = 1, gainL = 0, gainR = 0, onGain = 0; int driftCount = 0;
    };
    Source src; std::array<State, 4> st; Buf dryLine;
    juce::Random rng { 1234 };
    int dryW = 0; double sr = 44100; float noteAge = 0, lastNote = -1;
    std::array<int, 4> midiNotes {}; std::array<std::atomic<float>, 4> shown {}; std::atomic<float> input { -1 };

    void prepare (double s)
    {
        sr = s; src.prepare (s); dryLine.setSize (2, Source::size); 
        for (auto& v : st) { v.shifter.prepare(); v.line.assign ((size_t) (s * 0.12) + 8, 0.0f); }
        reset();
    }
    void reset()
    {
        src.reset(); dryLine.clear(); dryW = 0; noteAge = 0; lastNote = -1;
        for (auto& v : st) { v.shifter.reset(); std::fill (v.line.begin(), v.line.end(), 0.0f); v.w = 0; v.phase = v.vibAge = v.drift = v.driftTarget = v.onGain = 0; v.ratio = 1; v.driftCount = 0; }
        for (auto& x : shown) x = -1.0f;
        input = -1;
    }
    int latency() const { return src.latency; }

    // Nota destino de una voz (en escala MIDI, sin vibrato ni detune); < 0 = silencio.
    static float targetFor (const P& p, int index, float note, const std::array<int, 4>& midi)
    {
        const auto& v = p.v[(size_t) index];
        const float extra = 12.0f * v.octave + v.pitch;
        if (p.mode == 1) return midi[(size_t) index] > 0 ? (float) midi[(size_t) index] + extra : -1.0f;   // MIDI
        const int iv = juce::jlimit (0, 12, v.interval);
        if (p.mode == 2 || iv == 12) return note + (float) intervalSemis[iv] + extra;                     // Manual / Custom
        const int mask = scaleMask (p.key, p.scale, p.custom);                                           // Automatico
        if (p.scale == 2 || iv == 0 || iv == 11) return note + (float) intervalSemis[iv] + extra;
        int degree = nearestInScale (note, mask);
        const float offset = note - (float) degree;
        for (int steps = intervalSteps[iv]; steps > 0; --steps) { do ++degree; while (! inScale (degree, mask)); }
        return (float) degree + offset + extra;
    }

    void process (Buf& b, const P& p)
    {
        const int ch = b.getNumChannels(), lineMask = Source::mask;
        const float dt = (float) (1.0 / sr), smooth = 1.0f - std::exp (-dt / 0.012f), mix = p.mix * 0.01f;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float inL = b.getSample (0, i), inR = b.getSample (ch > 1 ? 1 : 0, i);
            src.push (inL, inR);
            dryLine.setSample (0, dryW, inL); dryLine.setSample (1, dryW, inR);
            const int rd = (dryW - src.latency) & lineMask;
            float outL = dryLine.getSample (0, rd), outR = dryLine.getSample (1, rd);
            dryW = (dryW + 1) & lineMask;

            float note = -1;
            if (src.voiced()) note = hzToNote (src.tracker.hz, p.ref);
            if (note < 0 || std::abs (note - lastNote) > 0.8f) noteAge = 0; else noteAge += dt;
            lastNote = note; input = note;

            float sumL = 0, sumR = 0;
            for (int k = 0; k < 4; ++k)
            {
                auto& s = st[(size_t) k]; const auto& v = p.v[(size_t) k];
                const float target = note >= 0 ? targetFor (p, k, note, midiNotes) : -1.0f;
                const bool enabled = k < p.voices && (p.mode != 1 || midiNotes[(size_t) k] > 0);
                s.onGain += smooth * ((enabled ? 1.0f : 0.0f) - s.onGain);

                if (--s.driftCount <= 0) { s.driftCount = (int) (sr * 0.12); s.driftTarget = rng.nextFloat() * 2.0f - 1.0f; }
                s.drift += (dt / 0.08f) * (s.driftTarget - s.drift);

                float vib = 0;
                if (v.vib && note >= 0)
                {
                    static constexpr double beats[] = { 1.0, 0.5, 0.75, 0.25, 0.375, 0.125 };
                    const float base = v.vibSync ? (float) (p.bpm / 60.0 / beats[juce::jlimit (0, 5, v.division)]) : v.rate;
                    s.phase += dt * base * (1.0f + 0.3f * v.vibHuman * 0.01f * s.drift); s.phase -= std::floor (s.phase);
                    const float since = noteAge - v.vibDelay * 0.001f;
                    const float env = since <= 0 ? 0.0f : (v.fade <= 0 ? 1.0f : juce::jmin (1.0f, since / (v.fade * 0.001f)));
                    vib = 0.01f * v.depth * env * (1.0f + 0.4f * v.vibHuman * 0.01f * s.drift)
                          * std::sin (juce::MathConstants<float>::twoPi * (s.phase + v.phase / 360.0f));
                }
                if (target >= 0)
                {
                    const float cents = v.detune + p.detune + 25.0f * v.humanize * 0.01f * s.drift;
                    const float wantRatio = semis (target - note + cents * 0.01f);
                    s.ratio += smooth * (wantRatio - s.ratio);
                }
                shown[(size_t) k] = (enabled && target >= 0) ? target + vib : -1.0f;

                float y = 0, unused = 0;
                s.shifter.process (src, s.ratio * semis (vib), semis (v.formant), y, unused, 1);

                const int n = (int) s.line.size();
                s.line[(size_t) s.w] = y;
                auto tap = [&] (float ms)
                {
                    const int d = juce::jlimit (0, n - 1, (int) (ms * 0.001 * sr));
                    return s.line[(size_t) ((s.w - d + n) % n)];
                };
                const float pan = juce::jlimit (-1.0f, 1.0f, v.pan * 0.01f * p.spread * 0.01f);
                const float g = v.vol <= -59.9f ? 0.0f : fromDb (v.vol) * s.onGain;
                s.gainL += smooth * (g * std::cos ((pan + 1) * 0.785398f) * 1.41421f - s.gainL);
                s.gainR += smooth * (g * std::sin ((pan + 1) * 0.785398f) * 1.41421f - s.gainR);
                sumL += s.gainL * tap (v.delay);
                sumR += s.gainR * tap (v.delay + v.width * 0.12f);   // hasta 12 ms de diferencia L/R
                s.w = (s.w + 1) % n;
            }
            outL += mix * (ch > 1 ? sumL : 0.5f * (sumL + sumR)); outR += mix * sumR;
            b.setSample (0, i, outL); if (ch > 1) b.setSample (1, i, outR);
        }
    }
};

//==============================================================================
// Reduccion de ruido espectral (STFT con ventana raiz-Hann, solape 75 %).
struct NoiseReduction
{
    struct P { float amount, thresh, reduction, attack, release; bool automatic; };
    static constexpr int order = 10, N = 1 << order, hop = N / 4, bins = N / 2 + 1;
    juce::dsp::FFT fft { order };
    std::array<float, N> win {};
    std::array<std::array<float, N>, 2> in {}, out {};
    std::array<std::array<float, N * 2>, 2> spec {};
    std::array<float, bins> gain {}, minTrack {}, smoothMag {}, learnSum {};
    std::array<std::atomic<float>, bins> profile {};
    std::atomic<bool> learning { false }, hasProfile { false };
    std::atomic<float> reductionDb { 0 };
    int pos = 0, fill = 0, learnFrames = 0; bool wasLearning = false; double sr = 44100;

    NoiseReduction() { for (int i = 0; i < N; ++i) win[(size_t) i] = std::sqrt (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / N)); }
    void prepare (double s) { sr = s; reset(); }
    void reset()
    {
        for (auto& a : in) a.fill (0);
        for (auto& a : out) a.fill (0);
        gain.fill (1); minTrack.fill (1.0e9f); smoothMag.fill (0); pos = fill = 0; reductionDb = 0;
    }
    static constexpr int latency() { return N; }

    void frame (int ch, const P& p)
    {
        for (int c = 0; c < ch; ++c)
        {
            auto& s = spec[(size_t) c]; s.fill (0);
            for (int i = 0; i < N; ++i) s[(size_t) i] = in[(size_t) c][(size_t) ((pos + i) % N)] * win[(size_t) i];
            fft.performRealOnlyForwardTransform (s.data(), true);
        }
        std::array<float, bins> mag {};
        for (int k = 0; k < bins; ++k)
        {
            float m = 0;
            for (int c = 0; c < ch; ++c) m = juce::jmax (m, std::hypot (spec[(size_t) c][(size_t) (2 * k)], spec[(size_t) c][(size_t) (2 * k + 1)]));
            mag[(size_t) k] = m;
        }
        const bool learn = learning;
        if (learn && ! wasLearning) { learnSum.fill (0); learnFrames = 0; }
        if (learn) { for (int k = 0; k < bins; ++k) learnSum[(size_t) k] += mag[(size_t) k]; ++learnFrames; }
        if (! learn && wasLearning && learnFrames > 4)
        {
            for (int k = 0; k < bins; ++k) profile[(size_t) k] = learnSum[(size_t) k] / (float) learnFrames;
            hasProfile = true;
        }
        wasLearning = learn;

        const float hopMs = 1000.0f * hop / (float) sr;
        const float atk = std::exp (-hopMs / juce::jmax (0.1f, p.attack)), rel = std::exp (-hopMs / juce::jmax (1.0f, p.release));
        const float floorG = fromDb (-p.reduction), over = fromDb (p.thresh), amt = p.amount * 0.01f;
        const float rise = fromDb (3.0f * hopMs / 1000.0f);   // el minimo sube 3 dB/s
        std::array<float, bins> want {};
        for (int k = 0; k < bins; ++k)
        {
            smoothMag[(size_t) k] = 0.8f * smoothMag[(size_t) k] + 0.2f * mag[(size_t) k];
            minTrack[(size_t) k] = juce::jmin (smoothMag[(size_t) k], juce::jmax (1.0e-7f, minTrack[(size_t) k]) * rise);
            const float noise = (p.automatic ? minTrack[(size_t) k] * 2.0f : (hasProfile ? profile[(size_t) k].load() : 0.0f)) * over;
            const float ratio = noise / (mag[(size_t) k] + 1.0e-9f);
            const float g = juce::jlimit (floorG, 1.0f, 1.0f - ratio * ratio);
            want[(size_t) k] = 1.0f - amt * (1.0f - g);
        }
        float inE = 0, outE = 0;
        for (int k = 0; k < bins; ++k)
        {
            const float w = 0.25f * want[(size_t) juce::jmax (0, k - 1)] + 0.5f * want[(size_t) k] + 0.25f * want[(size_t) juce::jmin (bins - 1, k + 1)];
            auto& g = gain[(size_t) k];
            const float a = w > g ? atk : rel;   // attack: se abre; release: se cierra
            g = a * g + (1 - a) * w;
            inE += mag[(size_t) k] * mag[(size_t) k]; outE += mag[(size_t) k] * mag[(size_t) k] * g * g;
        }
        reductionDb = inE > 1.0e-9f ? -toDb (std::sqrt (outE / inE)) : 0.0f;
        for (int c = 0; c < ch; ++c)
        {
            auto& s = spec[(size_t) c];
            for (int k = 0; k < bins; ++k) { s[(size_t) (2 * k)] *= gain[(size_t) k]; s[(size_t) (2 * k + 1)] *= gain[(size_t) k]; }
            fft.performRealOnlyInverseTransform (s.data());
            for (int i = 0; i < N; ++i) out[(size_t) c][(size_t) ((pos + i) % N)] += s[(size_t) i] * win[(size_t) i] * 0.5f;
        }
    }
    void process (Buf& b, const P& p)
    {
        const int ch = juce::jmin (2, b.getNumChannels());
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            for (int c = 0; c < ch; ++c)
            {
                const float x = b.getSample (c, i);
                b.setSample (c, i, out[(size_t) c][(size_t) pos]);
                out[(size_t) c][(size_t) pos] = 0;
                in[(size_t) c][(size_t) pos] = x;
            }
            pos = (pos + 1) % N;
            if (++fill == hop) { fill = 0; frame (ch, p); }
        }
    }
    juce::String saveProfile() const
    {
        if (! hasProfile) return {};
        std::array<float, bins> v {}; for (int k = 0; k < bins; ++k) v[(size_t) k] = profile[(size_t) k];
        return juce::Base64::toBase64 (v.data(), sizeof (v));
    }
    void loadProfile (const juce::String& s)
    {
        juce::MemoryOutputStream m;
        std::array<float, bins> v {};
        if (s.isEmpty() || ! juce::Base64::convertFromBase64 (m, s) || m.getDataSize() != sizeof (v)) { hasProfile = false; return; }
        std::memcpy (v.data(), m.getData(), sizeof (v));
        for (int k = 0; k < bins; ++k) profile[(size_t) k] = v[(size_t) k];
        hasProfile = true;
    }
};

//==============================================================================
struct DeEsser
{
    struct P { float freq, thresh, amount, width; bool split; };
    double sr = 44100; std::array<std::array<float, 2>, 2> z {}; float env = 0, gr = 0;
    std::atomic<float> reductionDb { 0 };
    void prepare (double s) { sr = s; reset(); }
    void reset() { z = {}; env = gr = 0; reductionDb = 0; }
    void process (Buf& b, const P& p)
    {
        const float f = juce::jmin (p.freq, (float) sr * 0.45f);
        const float g = std::tan (juce::MathConstants<float>::pi * f / (float) sr), k = 2.0f * std::sinh (0.34657f * p.width);
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float envRel = timeCoeff (15.0f, sr), atk = timeCoeff (1.0f, sr), rel = timeCoeff (60.0f, sr);
        const float maxRed = p.amount * 0.24f;   // hasta 24 dB
        float peak = 0;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            std::array<float, 2> band {}; float level = 0;
            for (int c = 0; c < b.getNumChannels(); ++c)
            {
                auto& s = z[(size_t) c];
                const float x = b.getSample (c, i), v3 = x - s[1];
                const float v1 = a1 * s[0] + a2 * v3, v2 = s[1] + a2 * s[0] + a3 * v3;
                s[0] = 2 * v1 - s[0]; s[1] = 2 * v2 - s[1];
                band[(size_t) c] = k * v1;   // ganancia unitaria en el centro
                level = juce::jmax (level, std::abs (band[(size_t) c]));
            }
            env = level > env ? level : envRel * env;
            const float want = juce::jlimit (0.0f, maxRed, toDb (env) - p.thresh);
            const float a = want > gr ? atk : rel;
            gr = a * gr + (1 - a) * want;
            peak = juce::jmax (peak, gr);
            const float gn = fromDb (-gr);
            for (int c = 0; c < b.getNumChannels(); ++c)
            {
                const float x = b.getSample (c, i);
                b.setSample (c, i, p.split ? x - (1 - gn) * band[(size_t) c] : x * gn);
            }
        }
        reductionDb = peak;
    }
};

//==============================================================================
// Todo lo estereo se anade como canal "side": la suma mono no cambia por el ensanchado.
struct Spatial
{
    struct P { float width, depth, presence, air, warmth, spread, early, pre, mix; };
    double sr = 44100; std::vector<float> line; int w = 0;
    std::array<std::array<Eq::State, 2>, 3> st {}; std::array<OnePole, 2> damp;
    std::array<float, 2048> scope {}; std::atomic<int> scopePos { 0 }; std::atomic<float> correlation { 1 };
    float cLR = 0, cLL = 0, cRR = 0; Buf dry;
    void prepare (double s, int block) { sr = s; line.assign ((size_t) (s * 0.2) + 8, 0.0f); dry.setSize (2, block); reset(); }
    void reset() { std::fill (line.begin(), line.end(), 0.0f); w = 0; st = {}; damp = {}; cLR = cLL = cRR = 0; correlation = 1; }
    float tap (float ms) const
    {
        const int n = (int) line.size(), d = juce::jlimit (0, n - 1, (int) (ms * 0.001 * sr));
        return line[(size_t) ((w - d + n) % n)];
    }
    void process (Buf& b, const P& p)
    {
        using C = juce::dsp::IIR::ArrayCoefficients<float>;
        const int n = b.getNumSamples(), ch = b.getNumChannels();
        const std::array<std::array<float, 6>, 3> k {
            C::makeLowShelf (sr, 220.0f, 0.7f, fromDb (p.warmth * 0.06f)),
            C::makePeakFilter (sr, 3500.0f, 0.8f, fromDb (p.presence * 0.06f)),
            C::makeHighShelf (sr, juce::jmin (11000.0f, (float) sr * 0.4f), 0.7f, fromDb (p.air * 0.08f)) };
        for (int c = 0; c < ch; ++c) dry.copyFrom (c, 0, b, c, 0, n);
        for (int f = 0; f < 3; ++f)
            for (int c = 0; c < ch; ++c)
            {
                auto* d = b.getWritePointer (c); auto s = st[(size_t) f][(size_t) c]; const auto& q = k[(size_t) f]; const float i0 = 1.0f / q[3];
                for (int i = 0; i < n; ++i)
                {
                    const float x = d[i], y = q[0] * i0 * x + s.z1;
                    s.z1 = q[1] * i0 * x - q[4] * i0 * y + s.z2;
                    s.z2 = q[2] * i0 * x - q[5] * i0 * y;
                    d[i] = y;
                }
                st[(size_t) f][(size_t) c] = s;
            }
        const float depth = p.depth * 0.01f, early = p.early * 0.01f, width = p.width * 0.01f, spread = p.spread * 0.01f, wet = p.mix * 0.01f;
        const float aDamp = poleFor (12000.0f - 9000.0f * depth, sr);
        int sp = scopePos.load();
        for (int i = 0; i < n; ++i)
        {
            float l = b.getSample (0, i), r = ch > 1 ? b.getSample (1, i) : l;
            line[(size_t) w] = 0.5f * (l + r);
            const float eL = damp[0].lp (tap (p.pre + 7.1f) * 0.6f + tap (p.pre + 17.3f) * 0.4f + tap (p.pre + 29.9f) * 0.25f, aDamp);
            const float eR = damp[1].lp (tap (p.pre + 11.3f) * 0.55f + tap (p.pre + 21.7f) * 0.38f + tap (p.pre + 37.1f) * 0.22f, aDamp);
            const float amount = early + depth * 0.5f;
            l += amount * eL; r += amount * eR;
            const float mid = 0.5f * (l + r);
            float side = 0.5f * (l - r);
            if (ch > 1)
            {
                side = side * width * 2.0f;                                   // 50 % = sin cambios
                side += 0.35f * juce::jmax (0.0f, width - 0.5f) * (tap (9.7f) - tap (14.3f));
                side += 0.45f * spread * (tap (13.0f) - tap (23.0f));
            }
            l = mid + side; r = mid - side;
            l = dry.getSample (0, i) + wet * (l - dry.getSample (0, i));
            if (ch > 1) r = dry.getSample (1, i) + wet * (r - dry.getSample (1, i));
            b.setSample (0, i, l); if (ch > 1) b.setSample (1, i, r); else r = l;
            w = (w + 1) % (int) line.size();
            cLR = 0.9995f * cLR + 0.0005f * l * r; cLL = 0.9995f * cLL + 0.0005f * l * l; cRR = 0.9995f * cRR + 0.0005f * r * r;
            if ((i & 3) == 0) { scope[(size_t) sp] = l; scope[(size_t) sp + 1] = r; sp = (sp + 2) % 2048; }
        }
        scopePos = sp;
        correlation = cLL * cRR > 1.0e-12f ? cLR / std::sqrt (cLL * cRR) : 1.0f;
    }
};
}
