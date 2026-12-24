#pragma once
// Motor DSP: sin dependencias de la interfaz.
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <vector>

namespace songe
{
using Buf = juce::AudioBuffer<float>;

inline float timeCoeff (float ms, double sr) { return ms <= 0.0f ? 0.0f : std::exp (-1.0f / (0.001f * ms * (float) sr)); }
inline float toDb (float g) { return juce::Decibels::gainToDecibels (g, -120.0f); }
inline float fromDb (float d) { return juce::Decibels::decibelsToGain (d, -120.0f); }

struct Meter
{
    std::atomic<float> peak { 0 }, rms { 0 };
    std::atomic<bool> clip { false };
    float ms = 0;
    void push (const Buf& b, double sr)
    {
        const int n = b.getNumSamples();
        if (n == 0) return;
        float p = 0, sum = 0;
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            auto* d = b.getReadPointer (c);
            for (int i = 0; i < n; ++i) { p = juce::jmax (p, std::abs (d[i])); sum += d[i] * d[i]; }
        }
        const float a = std::exp (-(float) n / (0.3f * (float) sr));
        ms = a * ms + (1 - a) * sum / (float) (n * b.getNumChannels());
        rms = std::sqrt (ms);
        peak = juce::jmax (p, peak.load() * std::exp (-(float) n / (0.4f * (float) sr)));
        if (p >= 0.999f) clip = true;
    }
    void reset() { peak = 0; rms = 0; ms = 0; clip = false; }
};

//==============================================================================
struct Gate
{
    struct P { float thresh, range, attack, hold, release, hyst; };
    double sr = 44100; float env = 0, gain = 1; int holdLeft = 0; bool open = false;
    std::atomic<float> reductionDb { 0 };
    void prepare (double s) { sr = s; reset(); }
    void reset() { env = 0; gain = 1; holdLeft = 0; open = false; reductionDb = 0; }
    void process (Buf& b, const P& p)
    {
        const float openT = fromDb (p.thresh), closeT = fromDb (p.thresh - p.hyst), floorG = fromDb (-p.range);
        const float atk = timeCoeff (p.attack, sr), rel = timeCoeff (p.release, sr), envRel = timeCoeff (10.0f, sr);
        float minG = 1;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            float x = 0;
            for (int c = 0; c < b.getNumChannels(); ++c) x = juce::jmax (x, std::abs (b.getSample (c, i)));
            env = x > env ? x : envRel * env + (1 - envRel) * x;
            if (env >= openT)               { open = true; holdLeft = (int) (p.hold * 0.001f * sr); }
            else if (open && env < closeT)  { if (holdLeft > 0) --holdLeft; else open = false; }
            const float target = open ? 1.0f : floorG;
            const float a = target > gain ? atk : rel;
            gain = a * gain + (1 - a) * target;
            minG = juce::jmin (minG, gain);
            for (int c = 0; c < b.getNumChannels(); ++c) b.getWritePointer (c)[i] *= gain;
        }
        reductionDb = -toDb (minG);
    }
};

//==============================================================================
struct Eq
{
    struct Band { bool on; int type; float freq, gain, q; };
    static std::array<float, 6> coeffs (const Band& b, double sr)
    {
        using C = juce::dsp::IIR::ArrayCoefficients<float>;
        const float f = juce::jlimit (20.0f, (float) sr * 0.45f, b.freq), g = fromDb (b.gain);
        switch (b.type)
        {
            case 1:  return C::makeLowShelf  (sr, f, b.q, g);
            case 2:  return C::makeHighShelf (sr, f, b.q, g);
            case 3:  return C::makeHighPass  (sr, f, b.q);
            case 4:  return C::makeLowPass   (sr, f, b.q);
            default: return C::makePeakFilter(sr, f, b.q, g);
        }
    }
    static float magnitude (const Band& b, double sr, float hz)
    {
        if (! b.on) return 1.0f;
        const auto k = coeffs (b, sr);
        const auto z = std::polar (1.0f, -juce::MathConstants<float>::twoPi * hz / (float) sr);
        return std::abs ((k[0] + k[1] * z + k[2] * z * z) / (k[3] + k[4] * z + k[5] * z * z));
    }
    struct State { float z1 = 0, z2 = 0; };
    std::array<std::array<State, 2>, 6> st {};
    std::array<Band, 6> cur {};
    double sr = 44100; bool primed = false;
    void prepare (double s) { sr = s; reset(); }
    void reset() { st = {}; primed = false; }
    void process (Buf& buf, const std::array<Band, 6>& target)
    {
        if (! primed) { cur = target; primed = true; }
        const int n = buf.getNumSamples();
        for (int start = 0; start < n; start += 32)
        {
            const int len = juce::jmin (32, n - start);
            const float a = 1.0f - std::exp (-(float) len / (0.02f * (float) sr));
            for (int b = 0; b < 6; ++b)
            {
                auto& c = cur[(size_t) b]; const auto& t = target[(size_t) b];
                if (c.on != t.on || c.type != t.type) st[(size_t) b] = {};
                c.on = t.on; c.type = t.type;
                c.freq += a * (t.freq - c.freq); c.gain += a * (t.gain - c.gain); c.q += a * (t.q - c.q);
                if (! c.on) continue;
                const auto k = coeffs (c, sr);
                const float i0 = 1.0f / k[3], b0 = k[0] * i0, b1 = k[1] * i0, b2 = k[2] * i0, a1 = k[4] * i0, a2 = k[5] * i0;
                for (int ch = 0; ch < buf.getNumChannels(); ++ch)
                {
                    auto* d = buf.getWritePointer (ch) + start;
                    auto s = st[(size_t) b][(size_t) ch];
                    for (int i = 0; i < len; ++i)
                    {
                        const float x = d[i], y = b0 * x + s.z1;
                        s.z1 = b1 * x - a1 * y + s.z2;
                        s.z2 = b2 * x - a2 * y;
                        d[i] = y;
                    }
                    st[(size_t) b][(size_t) ch] = s;
                }
            }
        }
    }
};

//==============================================================================
struct Compressor
{
    struct P { float thresh, ratio, attack, release, knee, makeup, mix; bool autoMakeup; };
    double sr = 44100; float grState = 0;
    std::atomic<float> reductionDb { 0 };
    void prepare (double s) { sr = s; reset(); }
    void reset() { grState = 0; reductionDb = 0; }
    static float reductionFor (float inDb, float thresh, float ratio, float knee)
    {
        const float over = inDb - thresh, slope = 1.0f - 1.0f / ratio;
        if (2.0f * over <= -knee) return 0.0f;
        if (2.0f * over >= knee || knee <= 0.0f) return slope * over;
        const float t = over + knee * 0.5f;
        return slope * t * t / (2.0f * knee);
    }
    static float makeupDb (const P& p) { return p.makeup + (p.autoMakeup ? 0.5f * reductionFor (0.0f, p.thresh, p.ratio, p.knee) : 0.0f); }
    void process (Buf& b, const P& p)
    {
        const float atk = timeCoeff (p.attack, sr), rel = timeCoeff (p.release, sr);
        const float mk = fromDb (makeupDb (p)), wet = p.mix * 0.01f;
        float maxGr = 0;
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            float x = 0;
            for (int c = 0; c < b.getNumChannels(); ++c) x = juce::jmax (x, std::abs (b.getSample (c, i)));
            const float want = reductionFor (toDb (x), p.thresh, p.ratio, p.knee);
            const float a = want > grState ? atk : rel;
            grState = a * grState + (1 - a) * want;
            maxGr = juce::jmax (maxGr, grState);
            const float g = (1.0f - wet) + wet * fromDb (-grState) * mk;
            for (int c = 0; c < b.getNumChannels(); ++c) b.getWritePointer (c)[i] *= g;
        }
        reductionDb = maxGr;
    }
};

//==============================================================================
// Saturacion con oversampling x4. Siempre introduce la misma latencia (activa o no).
struct Saturation
{
    struct P { bool on; int type; float drive, mix, tone, out; };
    std::unique_ptr<juce::dsp::Oversampling<float>> os;
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> dry { 4096 };
    Buf dryBuf, wetBuf;
    juce::SmoothedValue<float> onMix, mix, drive, outG;
    double sr = 44100; int latency = 0;
    std::array<float, 2> lp {}, dcX {}, dcY {};

    void prepare (double s, int block, int ch)
    {
        sr = s;
        os = std::make_unique<juce::dsp::Oversampling<float>> ((size_t) ch, 2,
                 juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        os->initProcessing ((size_t) block);
        latency = (int) std::lround (os->getLatencyInSamples());
        dry.prepare ({ s, (juce::uint32) block, (juce::uint32) ch });
        dry.setDelay ((float) latency);
        dryBuf.setSize (ch, block); wetBuf.setSize (ch, block);
        for (auto* v : { &onMix, &mix, &drive, &outG }) v->reset (s, 0.02);
        drive.setCurrentAndTargetValue (1.0f); outG.setCurrentAndTargetValue (1.0f);
        reset();
    }
    void reset() { if (os) os->reset(); dry.reset(); lp = {}; dcX = {}; dcY = {}; }

    static float shape (int type, float x)
    {
        switch (type)
        {
            case 0:  return std::tanh (x);                                              // Tape
            case 1:  return std::tanh (x + 0.25f) - std::tanh (0.25f);                  // Tube (pares)
            case 2:  return x / (1.0f + std::abs (x));                                  // Analog
            case 3:  { const float c = juce::jlimit (-1.5f, 1.5f, x); return c - c * c * c * (4.0f / 27.0f); } // Warm
            default: return juce::jlimit (-0.7f, 0.7f, x * 1.5f);                       // Distortion
        }
    }
    void process (Buf& b, const P& p)
    {
        const int n = b.getNumSamples(), ch = b.getNumChannels();
        for (int c = 0; c < ch; ++c)
            for (int i = 0; i < n; ++i)
            {
                dry.pushSample (c, b.getSample (c, i));
                dryBuf.setSample (c, i, dry.popSample (c));
                wetBuf.setSample (c, i, b.getSample (c, i));
            }
        onMix.setTargetValue (p.on ? 1.0f : 0.0f);
        mix.setTargetValue (p.mix * 0.01f);
        drive.setTargetValue (fromDb (p.drive * 0.3f));
        outG.setTargetValue (fromDb (p.out));

        juce::dsp::AudioBlock<float> block (wetBuf.getArrayOfWritePointers(), (size_t) ch, (size_t) n);
        auto up = os->processSamplesUp (block);
        const float g0 = drive.getCurrentValue(), g1 = drive.skip (n);
        const int un = (int) up.getNumSamples();
        for (int c = 0; c < ch; ++c)
        {
            auto* d = up.getChannelPointer ((size_t) c);
            for (int i = 0; i < un; ++i)
            {
                const float g = g0 + (g1 - g0) * (float) i / (float) un;
                d[i] = shape (p.type, d[i] * g) / std::sqrt (g);   // compensa volumen
            }
        }
        os->processSamplesDown (block);

        const float cutoff = juce::jmin (1000.0f * std::pow (20.0f, p.tone * 0.01f), (float) sr * 0.45f);
        const float a = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * cutoff / (float) sr);
        const bool filter = p.tone < 99.9f;
        for (int i = 0; i < n; ++i)
        {
            const float on = onMix.getNextValue(), m = mix.getNextValue() * on, og = outG.getNextValue();
            for (int c = 0; c < ch; ++c)
            {
                float w = wetBuf.getSample (c, i);
                const float y = w - dcX[(size_t) c] + 0.999f * dcY[(size_t) c];
                dcX[(size_t) c] = w; dcY[(size_t) c] = y;
                lp[(size_t) c] += a * (y - lp[(size_t) c]);
                w = (filter ? lp[(size_t) c] : y) * og;
                const float d = dryBuf.getSample (c, i);
                b.setSample (c, i, d + m * (w - d));
            }
        }
    }
};

//==============================================================================
struct Ducker
{
    float env = 0, gr = 0;
    void reset() { env = 0; gr = 0; }
    // Devuelve ganancia (<=1) para los efectos segun la voz seca.
    float next (float voiceAbs, float sens, float threshDb, float amountDb, float atk, float rel, float envCoef)
    {
        env = voiceAbs > env ? voiceAbs : envCoef * env + (1 - envCoef) * voiceAbs;
        const float want = toDb (env * sens) > threshDb ? amountDb : 0.0f;
        const float a = want > gr ? atk : rel;
        gr = a * gr + (1 - a) * want;
        return fromDb (-gr);
    }
};

struct OnePole
{
    float z = 0;
    float lp (float x, float a) { z += a * (x - z); return z; }
    float hp (float x, float a) { return x - lp (x, a); }
};
inline float poleFor (float hz, double sr) { return 1.0f - std::exp (-juce::MathConstants<float>::twoPi * juce::jmin (hz, (float) sr * 0.45f) / (float) sr); }

//==============================================================================
struct Delay
{
    struct P { float timeMs, fb, mix, loCut, hiCut, width; int mode; bool ping, duck; float sens, thresh, amt, atk, rel; };
    double sr = 44100; std::array<std::vector<float>, 2> line; int w = 0;
    std::array<OnePole, 2> hp, lp, tone; juce::SmoothedValue<float> time, mix, fb;
    Ducker ducker; float wowPhase = 0; bool primed = false;
    void prepare (double s)
    {
        sr = s;
        for (auto& l : line) l.assign ((size_t) (s * 4.1) + 8, 0.0f);
        time.reset (s, 0.15); mix.reset (s, 0.02); fb.reset (s, 0.02);
        reset();
    }
    void reset() { for (auto& l : line) std::fill (l.begin(), l.end(), 0.0f); w = 0; hp = {}; lp = {}; tone = {}; ducker.reset(); primed = false; }
    float read (int c, float samples) const
    {
        const int size = (int) line[0].size();
        float r = (float) w - samples; while (r < 0) r += (float) size;
        const int i = (int) r % size; const float f = r - std::floor (r);
        return line[(size_t) c][(size_t) i] * (1 - f) + line[(size_t) c][(size_t) ((i + 1) % size)] * f;
    }
    void process (Buf& b, const Buf& voice, const P& p)
    {
        const int n = b.getNumSamples(), ch = b.getNumChannels(), size = (int) line[0].size();
        const float target = juce::jlimit (1.0f, (float) size - 4.0f, (float) (p.timeMs * 0.001 * sr));
        if (! primed) { time.setCurrentAndTargetValue (target); primed = true; }
        time.setTargetValue (target); mix.setTargetValue (p.mix * 0.01f); fb.setTargetValue (p.fb * 0.01f);
        const float aHp = poleFor (p.loCut, sr), aLp = poleFor (p.hiCut, sr), aTone = poleFor (p.mode == 0 ? 3500.0f : 6000.0f, sr);
        const float atk = timeCoeff (p.atk, sr), rel = timeCoeff (p.rel, sr), envC = timeCoeff (30.0f, sr);
        const float sens = fromDb (p.sens), width = p.width * 0.01f;
        for (int i = 0; i < n; ++i)
        {
            float t = time.getNextValue();
            if (p.mode == 2)
            {
                wowPhase += (float) (0.7 / sr); wowPhase -= std::floor (wowPhase);
                t += (float) (0.0008 * sr) * (1.0f + std::sin (juce::MathConstants<float>::twoPi * wowPhase));
            }
            std::array<float, 2> in {}, wet {};
            in[0] = b.getSample (0, i); in[1] = b.getSample (ch > 1 ? 1 : 0, i);
            for (int c = 0; c < 2; ++c)
            {
                float y = read (c, t);
                y = lp[(size_t) c].lp (hp[(size_t) c].hp (y, aHp), aLp);
                if (p.mode != 1) y = std::tanh (tone[(size_t) c].lp (y, aTone));
                wet[(size_t) c] = y;
            }
            const float f = fb.getNextValue();
            if (p.ping)
            {
                line[0][(size_t) w] = 0.5f * (in[0] + in[1]) + f * wet[1];
                line[1][(size_t) w] = f * wet[0];
            }
            else
                for (int c = 0; c < 2; ++c) line[(size_t) c][(size_t) w] = in[(size_t) c] + f * wet[(size_t) c];
            w = (w + 1) % size;

            float v = 0;
            for (int c = 0; c < voice.getNumChannels(); ++c) v = juce::jmax (v, std::abs (voice.getSample (c, i)));
            const float dg = ducker.next (v, sens, p.thresh, p.duck ? p.amt : 0.0f, atk, rel, envC);
            const float mid = 0.5f * (wet[0] + wet[1]), side = 0.5f * (wet[0] - wet[1]) * width;
            const float m = mix.getNextValue() * dg;
            if (ch > 1) { b.addSample (0, i, m * (mid + side)); b.addSample (1, i, m * (mid - side)); }
            else          b.addSample (0, i, m * mid);
        }
    }
};

//==============================================================================
// Reverb FDN de 8 lineas con difusores de entrada.
struct Reverb
{
    struct P { int type; float decay, pre, size, damp, diff, width, loCut, hiCut, mix, duck; };
    struct Ring
    {
        std::vector<float> d; int w = 0;
        void init (int n) { d.assign ((size_t) n, 0.0f); w = 0; }
        float read (int delay) const { int r = w - delay; if (r < 0) r += (int) d.size(); return d[(size_t) r]; }
        void push (float x) { d[(size_t) w] = x; if (++w == (int) d.size()) w = 0; }
        float allpass (float x, int delay, float g) { const float z = read (delay), v = x + g * z; push (v); return z - g * v; }
    };
    double sr = 44100;
    Ring preL; std::array<Ring, 4> diffusers; std::array<Ring, 6> spring; std::array<Ring, 8> lines;
    std::array<OnePole, 8> dampers; OnePole hp, lpL, lpR, hpR;
    juce::SmoothedValue<float> mix, size; Ducker ducker; int lastType = -1;

    void prepare (double s)
    {
        sr = s;
        preL.init ((int) (s * 0.25) + 8);
        for (auto& r : diffusers) r.init ((int) (s * 0.03) + 8);
        for (auto& r : spring)    r.init ((int) (s * 0.01) + 8);
        for (auto& r : lines)     r.init ((int) (s * 0.25) + 8);
        mix.reset (s, 0.02); size.reset (s, 0.2);
        reset();
    }
    void reset()
    {
        for (auto* g : { &preL }) std::fill (g->d.begin(), g->d.end(), 0.0f);
        for (auto& r : diffusers) std::fill (r.d.begin(), r.d.end(), 0.0f);
        for (auto& r : spring)    std::fill (r.d.begin(), r.d.end(), 0.0f);
        for (auto& r : lines)     std::fill (r.d.begin(), r.d.end(), 0.0f);
        dampers = {}; hp = {}; hpR = {}; lpL = {}; lpR = {}; ducker.reset(); lastType = -1;
    }
    void process (Buf& b, const Buf& voice, const P& p)
    {
        if (p.type != lastType) { reset(); lastType = p.type; size.setCurrentAndTargetValue (p.size * 0.01f); }
        //                                  Room   Hall   Plate  Chamber Spring
        static constexpr float scale[5]  = { 0.45f, 1.45f, 0.75f, 0.9f,  0.6f };
        static constexpr float baseMs[8] = { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.9f, 67.3f, 73.7f };
        static constexpr float difMs[4]  = { 4.77f, 3.59f, 12.73f, 9.31f };
        const int n = b.getNumSamples(), ch = b.getNumChannels(), type = juce::jlimit (0, 4, p.type);
        size.setTargetValue (p.size * 0.01f); mix.setTargetValue (p.mix * 0.01f);
        const float diff = p.diff * 0.0075f * (type == 2 ? 1.0f : 0.9f);
        const float aDamp = poleFor (20000.0f * std::pow (0.05f, p.damp * 0.01f), sr);
        const float aHp = poleFor (p.loCut, sr), aLp = poleFor (p.hiCut, sr), width = p.width * 0.01f;
        const int pre = juce::jmax (1, (int) (p.pre * 0.001 * sr));
        const float atk = timeCoeff (10.0f, sr), rel = timeCoeff (300.0f, sr), envC = timeCoeff (30.0f, sr);
        std::array<int, 8> len {}; std::array<float, 8> gain {};
        for (int i = 0; i < n; ++i)
        {
            const float sz = size.getNextValue();
            if (i % 32 == 0)
                for (int k = 0; k < 8; ++k)
                {
                    const float sec = baseMs[k] * 0.001f * scale[type] * (0.5f + sz);
                    len[(size_t) k] = juce::jmax (1, (int) (sec * sr));
                    gain[(size_t) k] = std::pow (10.0f, -3.0f * sec / p.decay);
                }
            float in = b.getSample (0, i);
            if (ch > 1) in = 0.5f * (in + b.getSample (1, i));
            preL.push (in);
            float x = preL.read (pre + 1);
            for (int k = 0; k < 4; ++k) x = diffusers[(size_t) k].allpass (x, (int) (difMs[k] * 0.001 * sr), diff);
            if (type == 4) for (int k = 0; k < 6; ++k) x = spring[(size_t) k].allpass (x, (int) ((0.6 + 0.37 * k) * 0.001 * sr), -0.65f);

            std::array<float, 8> o {}; float sum = 0;
            for (int k = 0; k < 8; ++k)
            {
                o[(size_t) k] = dampers[(size_t) k].lp (lines[(size_t) k].read (len[(size_t) k]), aDamp) * gain[(size_t) k];
                sum += o[(size_t) k];
            }
            sum *= 0.25f;   // Householder 2/N
            for (int k = 0; k < 8; ++k) lines[(size_t) k].push (x + o[(size_t) k] - sum);

            float l = (o[0] - o[1] + o[2] - o[3] + o[4] - o[5] + o[6] - o[7]) * 0.35f;
            float r = (o[0] + o[1] - o[2] - o[3] + o[4] + o[5] - o[6] - o[7]) * 0.35f;
            l = lpL.lp (hp.hp (l, aHp), aLp); r = lpR.lp (hpR.hp (r, aHp), aLp);
            const float mid = 0.5f * (l + r), side = 0.5f * (l - r) * width;

            float v = 0;
            for (int c = 0; c < voice.getNumChannels(); ++c) v = juce::jmax (v, std::abs (voice.getSample (c, i)));
            const float m = mix.getNextValue() * ducker.next (v, 1.0f, -35.0f, p.duck, atk, rel, envC);
            if (ch > 1) { b.addSample (0, i, m * (mid + side)); b.addSample (1, i, m * (mid - side)); }
            else          b.addSample (0, i, m * mid);
        }
    }
};
}
