#include "Editor.h"
#include <BinaryData.h>

namespace songe
{
using juce::Graphics; using juce::Rectangle; using juce::String; using juce::Colour; using juce::Justification;

namespace col
{
    const Colour bg { 0xff080808 }, panel { 0xff111111 }, panel2 { 0xff191919 }, red { 0xffff1728 }, redDark { 0xff8f101a },
                 border { 0xff382326 }, text { 0xfff2f2f2 }, text2 { 0xff929292 }, off { 0xff414141 };
}
static juce::Font font (float h, bool bold = false) { return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain)); }

static void drawPanel (Graphics& g, Rectangle<float> r)
{
    g.setColour (col::panel); g.fillRoundedRectangle (r, 10);
    g.setColour (col::border); g.drawRoundedRectangle (r.reduced (0.5f), 10, 1.2f);
}

//==============================================================================
struct Lnf : juce::LookAndFeel_V4
{
    Lnf()
    {
        setColour (juce::PopupMenu::backgroundColourId, col::panel2);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, col::redDark);
        setColour (juce::PopupMenu::textColourId, col::text);
        setColour (juce::ComboBox::textColourId, col::text);
        setColour (juce::Label::textColourId, col::text);
        setColour (juce::TextButton::textColourOffId, col::text);
        setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        setColour (juce::TextEditor::backgroundColourId, col::bg);
        setColour (juce::TextEditor::textColourId, col::text);
        setColour (juce::TextEditor::highlightColourId, col::redDark);
        setColour (juce::Slider::trackColourId, col::red);
        setColour (juce::Slider::thumbColourId, col::text);
        setColour (juce::Slider::backgroundColourId, col::off);
    }
    void drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s) override
    {
        const auto r = Rectangle<int> (x, y, w, h).toFloat().reduced (3);
        const float rad = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f, a = a0 + pos * (a1 - a0);
        const auto c = r.getCentre();
        juce::Path back, arc;
        back.addCentredArc (c.x, c.y, rad, rad, 0, a0, a1, true);
        g.setColour (col::off); g.strokePath (back, juce::PathStrokeType (3));
        arc.addCentredArc (c.x, c.y, rad, rad, 0, a0, a, true);
        g.setColour (s.isEnabled() ? col::red : col::off); g.strokePath (arc, juce::PathStrokeType (3));
        const float br = rad - 5;
        g.setGradientFill ({ Colour (0xff2a2a2a), c.x, c.y - br, Colour (0xff050505), c.x, c.y + br, false });
        g.fillEllipse (c.x - br, c.y - br, br * 2, br * 2);
        juce::Path p; p.addRoundedRectangle (-1.5f, -br + 2, 3, br * 0.55f, 1.5f);
        g.setColour (col::red); g.fillPath (p, juce::AffineTransform::rotation (a).translated (c.x, c.y));
    }
    void drawButtonBackground (Graphics& g, juce::Button& b, const Colour&, bool over, bool down) override
    {
        const auto r = b.getLocalBounds().toFloat().reduced (1);
        g.setColour (b.getToggleState() ? col::redDark : (down ? col::border : (over ? col::panel2 : col::bg)));
        g.fillRoundedRectangle (r, 6);
        g.setColour (b.getToggleState() ? col::red : col::border); g.drawRoundedRectangle (r, 6, 1.3f);
    }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return font (juce::jmin (15.0f, h * 0.55f), true); }
    void drawToggleButton (Graphics& g, juce::ToggleButton& b, bool, bool) override
    {
        auto r = Rectangle<float> (36, 18).withCentre ({ 20, b.getHeight() * 0.5f });
        g.setColour (b.getToggleState() ? col::red : col::off); g.fillRoundedRectangle (r, 9);
        g.setColour (col::text);
        const float x = b.getToggleState() ? r.getRight() - 16 : r.getX() + 2;
        g.fillEllipse (x, r.getY() + 2, 14, 14);
        g.setFont (font (14, true));
        g.drawText (b.getButtonText(), b.getLocalBounds().withTrimmedLeft (44), Justification::centredLeft);
    }
    void drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox&) override
    {
        const auto r = Rectangle<int> (w, h).toFloat().reduced (1);
        g.setColour (col::bg); g.fillRoundedRectangle (r, 6);
        g.setColour (col::border); g.drawRoundedRectangle (r, 6, 1.2f);
        juce::Path p; const float cx = w - 14.0f, cy = h * 0.5f;
        p.startNewSubPath (cx - 4, cy - 2); p.lineTo (cx, cy + 2); p.lineTo (cx + 4, cy - 2);
        g.setColour (col::text2); g.strokePath (p, juce::PathStrokeType (1.5f));
    }
};

//==============================================================================
// Perilla: arrastrar para girar, doble clic para escribir el valor, clic derecho para restablecer.
struct Knob : juce::Component
{
    struct Dial : juce::Slider
    {
        std::function<void()> onEdit, onReset;
        void mouseDown (const juce::MouseEvent& e) override { if (e.mods.isPopupMenu()) { if (onReset) onReset(); } else juce::Slider::mouseDown (e); }
        void mouseDrag (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu()) juce::Slider::mouseDrag (e); }
        void mouseDoubleClick (const juce::MouseEvent&) override { if (onEdit) onEdit(); }
    } dial;
    juce::Label name, value;
    juce::RangedAudioParameter& param;
    std::unique_ptr<juce::SliderParameterAttachment> att;

    Knob (Processor& p, const String& id, const String& label) : param (*p.apvts.getParameter (id))
    {
        dial.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        dial.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        dial.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        name.setText (label, juce::dontSendNotification);
        name.setColour (juce::Label::textColourId, col::text2);
        for (auto* l : { &name, &value }) { l->setJustificationType (Justification::centred); l->setFont (font (14)); l->setMinimumHorizontalScale (0.7f); }
        value.onTextChange = [this]
        {
            const auto t = value.getText().replaceCharacter (',', '.').trim();
            if (t.containsAnyOf ("0123456789"))
            {
                const float v = param.getNormalisableRange().getRange().clipValue (t.getFloatValue());
                att = nullptr;   // evita reentrada al escribir el valor exacto
                param.beginChangeGesture(); param.setValueNotifyingHost (param.convertTo0to1 (v)); param.endChangeGesture();
                attach();
            }
            refresh();
        };
        dial.onEdit = [this] { value.showEditor(); };
        dial.onReset = [this] { param.beginChangeGesture(); param.setValueNotifyingHost (param.getDefaultValue()); param.endChangeGesture(); };
        for (auto* c : std::initializer_list<juce::Component*> { &dial, &name, &value }) addAndMakeVisible (c);
        um = &p.undo;
        attach();
    }
    juce::UndoManager* um = nullptr;
    void attach()
    {
        att = std::make_unique<juce::SliderParameterAttachment> (param, dial, um);
        dial.onValueChange = [this] { refresh(); };
        refresh();
    }
    void refresh() { value.setText (param.getCurrentValueAsText(), juce::dontSendNotification); }
    void resized() override
    {
        auto r = getLocalBounds();
        value.setBounds (r.removeFromBottom (18));
        name.setBounds (r.removeFromBottom (18));
        dial.setBounds (r);
    }
};

struct Choice : juce::ComboBox
{
    std::unique_ptr<juce::ComboBoxParameterAttachment> att;
    Choice (Processor& p, const String& id)
    {
        auto* c = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (id));
        addItemList (c->choices, 1);
        att = std::make_unique<juce::ComboBoxParameterAttachment> (*c, *this, &p.undo);
    }
};

struct Toggle : juce::ToggleButton
{
    std::unique_ptr<juce::ButtonParameterAttachment> att;
    Toggle (Processor& p, const String& id, const String& label)
    {
        setButtonText (label);
        att = std::make_unique<juce::ButtonParameterAttachment> (*p.apvts.getParameter (id), *this, &p.undo);
    }
};

//==============================================================================
struct Spectrum
{
    static constexpr int order = 11, size = 1 << order;
    juce::dsp::FFT fft { order };
    juce::dsp::WindowingFunction<float> window { size, juce::dsp::WindowingFunction<float>::hann };
    std::array<float, size> ring {}; std::array<float, size * 2> data {}; std::array<float, size / 2> db {};
    int pos = 0;
    Spectrum() { db.fill (-100.0f); }
    void update (Processor& p)
    {
        float v; bool got = false;
        while (p.spectrum.pop (v)) { ring[(size_t) pos] = v; pos = (pos + 1) % size; got = true; }
        if (got)
        {
            data.fill (0);
            for (int i = 0; i < size; ++i) data[(size_t) i] = ring[(size_t) ((pos + i) % size)];
            window.multiplyWithWindowingTable (data.data(), size);
            fft.performFrequencyOnlyForwardTransform (data.data());
        }
        for (int i = 0; i < size / 2; ++i)
        {
            const float now = got ? juce::Decibels::gainToDecibels (data[(size_t) i] * 4.0f / size, -100.0f) : -100.0f;
            db[(size_t) i] = juce::jmax (now, db[(size_t) i] - 2.5f);
        }
    }
    float at (float hz, double sr) const
    {
        return db[(size_t) juce::jlimit (0, size / 2 - 1, (int) (hz * size / sr))];
    }
};
static float hzToX (float hz, float w) { return w * std::log (hz / 20.0f) / std::log (1000.0f); }
static float xToHz (float x, float w) { return 20.0f * std::pow (1000.0f, x / w); }

struct EqGraph : juce::Component
{
    Processor& proc; Spectrum& spec; int drag = -1;
    EqGraph (Processor& p, Spectrum& s) : proc (p), spec (s) {}
    float get (int b, const char* w) const { return proc.apvts.getRawParameterValue (bandId (b, w))->load(); }
    juce::RangedAudioParameter& par (int b, const char* w) const { return *proc.apvts.getParameter (bandId (b, w)); }
    float sr() const { return (float) (proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000.0); }
    float dbToY (float db) const { return getHeight() * (0.5f - db / 40.0f); }
    juce::Point<float> point (int b) const
    {
        const bool cut = get (b, "Type") > 2.5f;
        return { hzToX (get (b, "Freq"), (float) getWidth()), dbToY (cut ? 0.0f : get (b, "Gain")) };
    }
    void paint (Graphics& g) override
    {
        const float w = (float) getWidth(), h = (float) getHeight();
        g.setColour (col::bg); g.fillRoundedRectangle (getLocalBounds().toFloat(), 6);
        g.setColour (col::border.withAlpha (0.7f));
        for (float f : { 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f }) g.drawVerticalLine ((int) hzToX (f, w), 0, h);
        for (float d : { -12.f, -6.f, 0.f, 6.f, 12.f }) g.drawHorizontalLine ((int) dbToY (d), 0, w);
        juce::Path sp; sp.startNewSubPath (0, h);
        for (float x = 0; x <= w; x += 3) sp.lineTo (x, juce::jlimit (0.0f, h, -spec.at (xToHz (x, w), sr()) / 90.0f * h));
        sp.lineTo (w, h); g.setColour (col::text2.withAlpha (0.18f)); g.fillPath (sp);

        std::array<Eq::Band, 6> bands;
        for (int b = 0; b < 6; ++b) bands[(size_t) b] = { get (b, "On") > 0.5f, (int) get (b, "Type"), get (b, "Freq"), get (b, "Gain"), get (b, "Q") };
        juce::Path curve;
        for (float x = 0; x <= w; x += 2)
        {
            float m = 1; for (auto& b : bands) m *= Eq::magnitude (b, sr(), juce::jmin (xToHz (x, w), sr() * 0.49f));
            const float y = juce::jlimit (-2.0f, h + 2.0f, dbToY (juce::Decibels::gainToDecibels (m, -60.0f)));
            if (x == 0) curve.startNewSubPath (x, y); else curve.lineTo (x, y);
        }
        g.setColour (col::red); g.strokePath (curve, juce::PathStrokeType (2.0f));
        g.setFont (font (10, true));
        for (int b = 0; b < 6; ++b)
        {
            const auto p = point (b);
            g.setColour (bands[(size_t) b].on ? col::red : col::off); g.fillEllipse (p.x - 6, p.y - 6, 12, 12);
            g.setColour (col::text); g.drawText (String (b + 1), Rectangle<float> (12, 12).withCentre (p), Justification::centred);
        }
    }
    int hit (juce::Point<float> m) const
    {
        int best = -1; float d = 18;
        for (int b = 0; b < 6; ++b) if (point (b).getDistanceFrom (m) < d) { d = point (b).getDistanceFrom (m); best = b; }
        return best;
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = hit (e.position);
        if (drag < 0) return;
        if (e.mods.isPopupMenu()) { auto& p = par (drag, "Gain"); p.setValueNotifyingHost (p.getDefaultValue()); drag = -1; return; }
        par (drag, "Freq").beginChangeGesture(); par (drag, "Gain").beginChangeGesture();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag < 0) return;
        auto& f = par (drag, "Freq"); auto& gn = par (drag, "Gain");
        f.setValueNotifyingHost (f.convertTo0to1 (juce::jlimit (20.0f, 20000.0f, xToHz (e.position.x, (float) getWidth()))));
        if (get (drag, "Type") < 2.5f)
            gn.setValueNotifyingHost (gn.convertTo0to1 (juce::jlimit (-18.0f, 18.0f, (0.5f - e.position.y / getHeight()) * 40.0f)));
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag >= 0) { par (drag, "Freq").endChangeGesture(); par (drag, "Gain").endChangeGesture(); }
        drag = -1;
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int b = hit (e.position);
        if (b >= 0) { auto& p = par (b, "On"); p.setValueNotifyingHost (p.getValue() > 0.5f ? 0.0f : 1.0f); }
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& d) override
    {
        const int b = hit (e.position);
        if (b >= 0) { auto& q = par (b, "Q"); q.setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, q.getValue() + d.deltaY * 0.15f)); }
    }
};

struct CompGraph : juce::Component
{
    Processor& proc;
    explicit CompGraph (Processor& p) : proc (p) {}
    void paint (Graphics& g) override
    {
        auto get = [this] (const char* id) { return proc.apvts.getRawParameterValue (id)->load(); };
        const float w = (float) getWidth(), h = (float) getHeight() - 12;
        g.setColour (col::bg); g.fillRoundedRectangle (0, 0, w, h, 6);
        g.setColour (col::border.withAlpha (0.7f));
        for (int i = 1; i < 8; ++i) g.drawVerticalLine ((int) (w * i / 8), 0, h);
        for (int i = 1; i < 4; ++i) g.drawHorizontalLine ((int) (h * i / 4), 0, w);
        juce::Path p;
        for (float x = 0; x <= w; x += 2)
        {
            const float in = -60 + 60 * x / w;
            const float out = in - Compressor::reductionFor (in, get ("compThresh"), get ("compRatio"), get ("compKnee"));
            const float y = juce::jlimit (0.0f, h, -out / 60 * h);
            if (x == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (col::red); g.strokePath (p, juce::PathStrokeType (2));
        const float gr = proc.comp.reductionDb;
        g.setColour (col::panel2); g.fillRect (0.f, h + 4, w, 7.f);
        g.setColour (col::red); g.fillRect (0.f, h + 4, w * juce::jmin (1.0f, gr / 24.0f), 7.f);
        g.setColour (col::text2); g.setFont (font (11));
        g.drawText ("GR " + String (gr, 1) + " dB", getLocalBounds().withHeight (18).reduced (6, 2), Justification::topLeft);
    }
};

struct GateMeter : juce::Component
{
    Processor& proc;
    explicit GateMeter (Processor& p) : proc (p) {}
    void paint (Graphics& g) override
    {
        const float gr = proc.gate.reductionDb;
        auto r = getLocalBounds().toFloat();
        auto bar = r.removeFromTop (10);
        g.setColour (col::bg); g.fillRoundedRectangle (bar, 3);
        g.setColour (col::red); g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jmin (1.0f, gr / 60.0f)), 3);
        g.setColour (col::text2); g.setFont (font (11));
        g.drawText (String::fromUTF8 ("Reducción ") + String (gr, 1) + " dB", r, Justification::centred);
    }
};

//==============================================================================
struct LevelBar : juce::Component
{
    Meter& m; String title;
    LevelBar (Meter& meter, String t) : m (meter), title (std::move (t)) {}
    static float norm (float g) { return juce::jlimit (0.0f, 1.0f, (toDb (g) + 60.0f) / 60.0f); }
    void paint (Graphics& g) override
    {
        const float w = (float) getWidth();
        g.setColour (col::text); g.setFont (font (16, true)); g.drawText (title, 0, 0, (int) w, 22, Justification::centred);
        g.setColour (m.clip ? col::red : col::off); g.fillRoundedRectangle (w * 0.5f - 22, 26, 44, 9, 3);
        const float top = 42, h = getHeight() - top - 40;
        const float pk = norm (m.peak), rm = norm (m.rms);
        for (int i = 0; i < 32; ++i)
        {
            const float level = (i + 1) / 32.0f, y = top + h - level * h;
            g.setColour (level <= rm ? col::red : col::panel2.brighter (0.1f)); g.fillRect (w * 0.5f - 22, y, 18.0f, h / 32 - 2);
            g.setColour (level <= pk ? (level > 0.9f ? col::red : col::redDark) : col::panel2.brighter (0.1f)); g.fillRect (w * 0.5f + 4, y, 18.0f, h / 32 - 2);
        }
        g.setFont (font (11)); g.setColour (col::text2);
        auto txt = [] (float v) { const float d = toDb (v); return d <= -100 ? String ("-inf") : String (d, 1); };
        g.drawText ("PK " + txt (m.peak), 0, getHeight() - 34, (int) w, 15, Justification::centred);
        g.drawText ("RMS " + txt (m.rms), 0, getHeight() - 18, (int) w, 15, Justification::centred);
    }
    void mouseDown (const juce::MouseEvent&) override { m.clip = false; }
};

struct Waveform : juce::Component
{
    Processor& proc; bool live = true;
    std::array<Slice, 900> hist {}; int head = 0;
    std::shared_ptr<const Clip> cached; std::vector<float> peaks;
    explicit Waveform (Processor& p) : proc (p) {}
    void update()
    {
        Slice s; while (proc.scope.pop (s)) { hist[(size_t) head] = s; head = (head + 1) % (int) hist.size(); }
        auto c = proc.getClip();
        if (c != cached)
        {
            cached = c; live = c == nullptr; peaks.assign (900, 0.0f);
            if (c)
                for (int i = 0; i < 900; ++i)
                {
                    const int a = (int) ((juce::int64) c->audio.getNumSamples() * i / 900);
                    const int b = (int) ((juce::int64) c->audio.getNumSamples() * (i + 1) / 900);
                    peaks[(size_t) i] = c->audio.getMagnitude (a, juce::jmax (1, juce::jmin (b - a, c->audio.getNumSamples() - a)));
                }
        }
        repaint();
    }
    void paint (Graphics& g) override
    {
        const float w = (float) getWidth(), mid = getHeight() * 0.5f;
        if (live || proc.isRecording())
        {
            for (int i = 0; i < 900; ++i)
            {
                const auto& s = hist[(size_t) ((head + i) % 900)];
                const float x = w * i / 900.0f;
                g.setColour (col::text2.withAlpha (0.55f));
                g.drawVerticalLine ((int) x, mid - juce::jmin (1.0f, s.inMax) * mid, mid - juce::jmax (-1.0f, s.inMin) * mid + 1);
                g.setColour (col::red.withAlpha (0.75f));
                g.drawVerticalLine ((int) x, mid - juce::jmin (1.0f, s.outMax) * mid * 0.999f, mid - juce::jmax (-1.0f, s.outMin) * mid * 0.999f + 1);
            }
        }
        else
        {
            g.setColour (col::text2);
            for (int i = 0; i < (int) peaks.size(); ++i)
            { const float a = juce::jmin (1.0f, peaks[(size_t) i]) * mid; g.fillRect (w * i / 900.0f, mid - a, juce::jmax (1.0f, w / 900.0f - 0.4f), 2 * a + 1); }
            const double d = proc.durationSeconds();
            g.setColour (col::red); g.fillRect (d > 0 ? (float) (proc.positionSeconds() / d) * (w - 2) : 0.0f, 0.0f, 2.0f, (float) getHeight());
        }
        g.setFont (font (11, true)); g.setColour (proc.isRecording() ? col::red : col::text2);
        g.drawText (proc.isRecording() ? String::fromUTF8 ("● GRABANDO") : (live ? String ("LIVE INPUT  (gris: entrada / rojo: salida)") : String ("PLAYBACK")),
                    getLocalBounds().reduced (4), Justification::topLeft);
    }
    void mouseDown (const juce::MouseEvent& e) override { if (! live) proc.seek (e.position.x / getWidth()); }
    void mouseDrag (const juce::MouseEvent& e) override { mouseDown (e); }
};

struct Transport : juce::Button
{
    int kind;   // 0 play, 1 pause, 2 stop, 3 record
    Transport (int k) : juce::Button (String (k)), kind (k) {}
    void paintButton (Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (2);
        g.setColour (getToggleState() ? col::redDark : (down ? col::border : (over ? col::panel2 : col::bg))); g.fillEllipse (r);
        g.setColour (getToggleState() ? col::red : col::border); g.drawEllipse (r, 1.5f);
        const auto c = r.getCentre(); const float s = r.getWidth() * 0.18f;
        g.setColour (kind == 3 ? col::red : col::text);
        if (kind == 0) { juce::Path p; p.addTriangle (c.x - s * 0.8f, c.y - s, c.x - s * 0.8f, c.y + s, c.x + s, c.y); g.fillPath (p); }
        else if (kind == 1) { g.fillRect (c.x - s * 0.8f, c.y - s, s * 0.55f, s * 2); g.fillRect (c.x + s * 0.25f, c.y - s, s * 0.55f, s * 2); }
        else if (kind == 2) g.fillRect (Rectangle<float> (s * 1.7f, s * 1.7f).withCentre (c));
        else g.fillEllipse (Rectangle<float> (s * 2, s * 2).withCentre (c));
    }
};

//==============================================================================
// Medidor de reduccion en dB para Noise Reduction y De-Esser.
struct GrBar : juce::Component
{
    std::function<float()> value; float range;
    GrBar (std::function<float()> v, float r) : value (std::move (v)), range (r) {}
    void paint (Graphics& g) override
    {
        const float gr = value();
        auto r = getLocalBounds().toFloat();
        auto bar = r.removeFromTop (juce::jmin (14.0f, r.getHeight() - 14));
        g.setColour (col::bg); g.fillRoundedRectangle (bar, 3);
        g.setColour (col::red); g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, gr / range)), 3);
        g.setColour (col::text2); g.setFont (font (11));
        g.drawText (String::fromUTF8 ("Reducción ") + String (gr, 1) + " dB", r, Justification::centred);
    }
};

static String noteName (float midi)
{
    if (midi < 0) return "--";
    const int n = (int) std::lround (midi);
    return noteNames[((n % 12) + 12) % 12] + String (n / 12 - 1);
}

// Historial de notas: gris = voz original, rojos = notas generadas / corregidas.
struct NoteView : juce::Component
{
    static constexpr int len = 150;
    std::function<std::array<float, 5>()> read; bool labels;
    std::array<std::array<float, 5>, len> hist; int head = 0; float centre = 60;
    NoteView (std::function<std::array<float, 5>()> r, bool l) : read (std::move (r)), labels (l) { for (auto& h : hist) h.fill (-1); }
    void update()
    {
        const auto now = read();
        hist[(size_t) head] = now; head = (head + 1) % len;
        if (now[0] >= 0) centre += 0.08f * (now[0] - centre);
        repaint();
    }
    void paint (Graphics& g) override
    {
        const float w = (float) getWidth(), h = (float) getHeight(), range = 34;
        g.setColour (col::bg); g.fillRoundedRectangle (getLocalBounds().toFloat(), 6);
        const Colour cols[5] = { col::text2, col::red, Colour (0xffff6b75), Colour (0xffffa8ae), col::redDark };
        for (int i = 0; i < len; ++i)
        {
            const auto& f = hist[(size_t) ((head + i) % len)];
            for (int k = 0; k < 5; ++k)
                if (f[(size_t) k] >= 0)
                {
                    const float y = h * 0.5f - (f[(size_t) k] - centre) / range * h;
                    if (y > 1 && y < h - 2) { g.setColour (cols[k]); g.fillRect (w * i / len, y, w / len + 1, 2.5f); }
                }
        }
        if (labels)
        {
            const auto now = hist[(size_t) ((head + len - 1) % len)];
            String t = "Voz: " + noteName (now[0]);
            if (now[1] >= 0) t << "  >  " << noteName (now[1]);
            g.setColour (col::text); g.setFont (font (13, true)); g.drawText (t, getLocalBounds().reduced (6, 3), Justification::topLeft);
        }
    }
};

struct StereoView : juce::Component
{
    Processor& proc;
    explicit StereoView (Processor& p) : proc (p) {}
    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        auto text = r.removeFromBottom (14);
        const float rad = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f - 1; const auto c = r.getCentre();
        g.setColour (col::bg); g.fillEllipse (c.x - rad, c.y - rad, rad * 2, rad * 2);
        g.setColour (col::border);
        g.drawEllipse (c.x - rad, c.y - rad, rad * 2, rad * 2, 1); g.drawEllipse (c.x - rad / 2, c.y - rad / 2, rad, rad, 1);
        g.drawLine (c.x - rad, c.y, c.x + rad, c.y); g.drawLine (c.x, c.y - rad, c.x, c.y + rad);
        g.setColour (col::red.withAlpha (0.7f));
        if (proc.active[mSpatial])
            for (int i = 0; i < 2048; i += 4)
            {
                const float l = proc.spatial.scope[(size_t) i], rr = proc.spatial.scope[(size_t) i + 1];
                const float x = juce::jlimit (-1.0f, 1.0f, (rr - l) * 1.4f), y = juce::jlimit (-1.0f, 1.0f, (l + rr) * 0.9f);
                g.fillRect (c.x + x * rad * 0.7f, c.y - y * rad * 0.7f, 1.5f, 1.5f);
            }
        g.setColour (proc.spatial.correlation < 0 ? col::red : col::text2); g.setFont (font (11));
        g.drawText ("Fase " + String (proc.spatial.correlation.load(), 2), text, Justification::centred);
    }
};

struct Panel : juce::Component
{
    Processor& proc; int module; bool minimised = false;
    Toggle power; juce::TextButton mini { "-" }, expand { "+" };
    juce::OwnedArray<juce::Component> owned;
    std::vector<std::pair<juce::Component*, Rectangle<int>>> body;
    std::function<void (int)> onExpand;

    Panel (Processor& p, int m, const String& title, const String& onId) : proc (p), module (m), power (p, onId, title)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &power, &mini, &expand }) addAndMakeVisible (c);
        mini.setTooltip ("Minimizar"); expand.setTooltip ("Expandir");
        mini.onClick = [this] { minimised = ! minimised; for (auto& b : body) b.first->setVisible (! minimised); mini.setButtonText (minimised ? "v" : "-"); repaint(); };
        expand.onClick = [this] { if (onExpand) onExpand (module); };
    }
    template <typename T> T& add (T* c, Rectangle<int> r) { owned.add (c); addAndMakeVisible (c); c->setBounds (r); body.push_back ({ c, r }); return *c; }
    void resized() override
    {
        power.setBounds (8, 8, getWidth() - 72, 32);
        mini.setBounds (getWidth() - 58, 13, 22, 22); expand.setBounds (getWidth() - 32, 13, 22, 22);
        for (auto& b : body) b.first->setBounds (b.second);
    }
    void paint (Graphics& g) override
    {
        drawPanel (g, getLocalBounds().toFloat());
        g.setColour (proc.active[(size_t) module] ? col::red : col::off); g.fillEllipse (getWidth() - 74.0f, 20, 8, 8);
        if (minimised) { g.setColour (col::text2); g.setFont (font (13)); g.drawText ("Minimizado", getLocalBounds(), Justification::centred); }
    }
    // arrastrar el titulo sobre otro modulo cambia el orden de la cadena
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.getMouseDownY() < 44 && e.getDistanceFromDragStart() > 8)
            if (auto* d = juce::DragAndDropContainer::findParentDragContainerFor (this))
                if (! d->isDragAndDropActive()) d->startDragging (module, this);
    }
};

// Barra inferior: orden real de la cadena, reordenable.
struct ChainStrip : juce::Component, juce::DragAndDropTarget
{
    Processor& proc;
    explicit ChainStrip (Processor& p) : proc (p) {}
    static String nameOf (int m) { const char* n[] = { "NOISE", "GATE", "TUNE", "HARM", "EQ", "DE-ESS", "COMP", "SAT", "SPACE", "DELAY", "REVERB" }; return n[m]; }
    static constexpr int perRow = 6;
    Rectangle<float> chip (int slot) const
    { const float w = (float) getWidth() / perRow, h = (getHeight() - 16) / 2.0f; return { (slot % perRow) * w + 2, 16 + (slot / perRow) * h + 1, w - 4, h - 2 }; }
    int slotAt (juce::Point<int> p) const
    {
        const int column = juce::jlimit (0, perRow - 1, p.x * perRow / juce::jmax (1, getWidth()));
        return juce::jmin (numModules - 1, column + (p.y > 16 + (getHeight() - 16) / 2 ? perRow : 0));
    }
    void paint (Graphics& g) override
    {
        g.setColour (col::text2); g.setFont (font (11)); g.drawText (String::fromUTF8 ("CADENA DE PROCESAMIENTO · arrastrar para reordenar"), 0, 0, getWidth(), 14, Justification::centredLeft);
        const auto o = proc.getOrder();
        for (int i = 0; i < numModules; ++i)
        {
            const auto r = chip (i);
            g.setColour (col::bg); g.fillRoundedRectangle (r, 5);
            g.setColour (proc.active[(size_t) o[(size_t) i]] ? col::red : col::border); g.drawRoundedRectangle (r, 5, 1.2f);
            g.setColour (col::text); g.setFont (font (11, true)); g.drawText (nameOf (o[(size_t) i]), r, Justification::centred);
        }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (auto* d = juce::DragAndDropContainer::findParentDragContainerFor (this))
            if (! d->isDragAndDropActive()) d->startDragging (proc.getOrder()[(size_t) slotAt (e.getMouseDownPosition())], this);
    }
    bool isInterestedInDragSource (const SourceDetails& s) override { return s.description.isInt(); }
    void itemDropped (const SourceDetails& s) override
    {
        const auto o = proc.getOrder(); const int from = (int) s.description, to = slotAt (s.localPosition);
        std::vector<int> v (o.begin(), o.end());
        v.erase (std::find (v.begin(), v.end(), from)); v.insert (v.begin() + to, from);
        std::array<int, numModules> n {}; std::copy (v.begin(), v.end(), n.begin()); proc.setOrder (n); repaint();
    }
};

struct BottomBar : juce::Component
{
    Processor& proc; Spectrum& spec;
    BottomBar (Processor& p, Spectrum& s) : proc (p), spec (s) {}
    void paint (Graphics& g) override
    {
        drawPanel (g, getLocalBounds().toFloat());
        const float x0 = 70, w = 940, h = 82;
        const double sr = proc.getSampleRate() > 0 ? proc.getSampleRate() : 48000.0;
        for (float x = 0; x < w; x += 6)
        {
            const float v = juce::jlimit (0.0f, 1.0f, (spec.at (xToHz (x, w), sr) + 80) / 80);
            g.setColour (col::redDark.interpolatedWith (col::red, v)); g.fillRect (x0 + x, 8 + h * (1 - v), 4.0f, h * v + 1);
        }
        g.setColour (col::text2); g.setFont (font (12));
        for (auto f : { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 })
            g.drawText (f >= 1000 ? String (f / 1000) + "k" : String (f), (int) (x0 + hzToX ((float) f, w)) - 20, 96, 40, 16, Justification::centred);
        g.setColour (col::text); g.setFont (font (22, true)); g.drawText ("VOCAL MIXER", 1055, 6, 250, 26, Justification::centredLeft);
        g.setColour (col::text2); g.setFont (font (14)); g.drawText ("Professional Vocal Processing", 1055, 30, 260, 18, Justification::centredLeft);
        g.setFont (font (14)); g.drawText ("CPU", 1540, 14, 100, 16, Justification::centred);
        g.setColour (col::text); g.drawText (String (proc.cpu * 100.0f, 1) + " %", 1540, 32, 100, 18, Justification::centred);
        g.setColour (col::text2); g.drawText ("LATENCIA", 1540, 62, 100, 16, Justification::centred);
        g.setColour (col::text);
        g.drawText (String (proc.latencySamples()) + " smp, " + String (proc.latencySamples() * 1000.0 / sr, 0) + " ms", 1512, 80, 140, 18, Justification::centred);
    }
};

// Vista expandida: todos los parametros del modulo.
struct Overlay : juce::Component
{
    juce::OwnedArray<juce::Component> items; juce::TextButton close { "CERRAR" }; String title; EqGraph* graph = nullptr;
    Overlay() { addAndMakeVisible (close); close.onClick = [this] { setVisible (false); }; setVisible (false); }
    std::vector<std::unique_ptr<juce::TextButton>> tabs;
    using Ids = std::vector<std::pair<String, String>>;
    struct Page { String name; Ids ids; };

    // pages: una o varias pestanas. extra: lista de presets o estilos.
    void show (Processor& p, Spectrum& spec, const String& name, std::vector<Page> pages, bool eqGraph,
               juce::StringArray extra = {}, std::function<void (int)> onExtra = {}, int page = 0)
    {
        items.clear(); graph = nullptr; title = name;
        // se puede llamar desde el clic de una pestana: los botones existentes se conservan
        while (tabs.size() > pages.size()) tabs.pop_back();
        while (tabs.size() < pages.size()) { tabs.push_back (std::make_unique<juce::TextButton>()); addAndMakeVisible (*tabs.back()); }
        for (size_t t = 0; t < tabs.size(); ++t)
        {
            auto& b = *tabs[t];
            b.setVisible (pages.size() > 1); b.setButtonText (pages[t].name); b.setBounds (560 + (int) t * 116, 16, 110, 30);
            b.setToggleState ((int) t == page, juce::dontSendNotification);
            // fuera de las lambdas: MSVC confunde "this" en capturas de lambdas anidadas
            const juce::Component::SafePointer<Overlay> safe (this);
            b.onClick = [safe, &p, &spec, name, pages, extra, onExtra, t]
            {
                juce::MessageManager::callAsync ([safe, &p, &spec, name, pages, extra, onExtra, t]
                { if (safe != nullptr) safe->show (p, spec, name, pages, false, extra, onExtra, (int) t); });
            };
        }
        int y = 62;
        if (eqGraph) { graph = new EqGraph (p, spec); items.add (graph); graph->setBounds (139, 54, 1366, 206); addAndMakeVisible (graph); }
        if (! extra.isEmpty())
        {
            auto* c = new juce::ComboBox(); items.add (c); addAndMakeVisible (c);
            c->addItemList (extra, 1); c->setTextWhenNothingSelected ("Presets / estilos"); c->setBounds (1180, 16, 260, 30);
            c->onChange = [c, onExtra] { onExtra (c->getSelectedId() - 1); };
        }
        auto add = [this] (juce::Component* c, Rectangle<int> r) { items.add (c); addAndMakeVisible (c); c->setBounds (r); };
        if (eqGraph)
        {
            for (int b = 0; b < numBands; ++b)
            {
                const int x = 139 + b * 226;
                add (new Toggle (p, bandId (b, "On"), "Banda " + String (b + 1)), { x, 266, 200, 28 });
                add (new Choice (p, bandId (b, "Type")), { x, 298, 190, 28 });
                add (new Knob (p, bandId (b, "Freq"), "Frequency"), { x + 45, 330, 100, 104 });
                add (new Knob (p, bandId (b, "Gain"), "Gain"), { x, 436, 95, 100 });
                add (new Knob (p, bandId (b, "Q"), "Q"), { x + 100, 436, 95, 100 });
            }
        }
        else
        {
            int x = 60;
            const auto& ids = pages[(size_t) page].ids;
            for (auto& [id, label] : ids)   // switches y listas arriba
            {
                auto* par = p.apvts.getParameter (id);
                const bool isBool = dynamic_cast<juce::AudioParameterBool*> (par) != nullptr;
                const bool isChoice = dynamic_cast<juce::AudioParameterChoice*> (par) != nullptr;
                if (! isBool && ! isChoice) continue;
                const int w = isBool ? juce::jmax (110, 60 + label.length() * 9) : 170;
                if (x + w > 1590) { x = 60; y += 56; }
                if (isBool) add (new Toggle (p, id, label), { x, y + 18, w - 8, 30 });
                else
                {
                    auto* l = new juce::Label ({}, label); l->setFont (font (12)); l->setColour (juce::Label::textColourId, col::text2);
                    add (l, { x, y, w - 14, 16 }); add (new Choice (p, id), { x, y + 18, w - 14, 30 });
                }
                x += w;
            }
            if (x > 60) y += 70;
            x = 60;
            for (auto& [id, label] : ids)   // perillas debajo
            {
                if (dynamic_cast<juce::AudioParameterFloat*> (p.apvts.getParameter (id)) == nullptr) continue;
                if (x + 138 > 1590) { x = 60; y += 140; }
                add (new Knob (p, id, label), { x, y + 10, 120, 120 });
                x += 138;
            }
        }
        close.setBounds (1495, 16, 110, 30);
        setVisible (true); toFront (false); repaint();
    }
    void paint (Graphics& g) override
    {
        g.setColour (col::bg.withAlpha (0.97f)); g.fillRoundedRectangle (getLocalBounds().toFloat(), 12);
        g.setColour (col::red); g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1), 12, 1.5f);
        g.setColour (col::text); g.setFont (font (22, true)); g.drawText (title, 139, 14, 600, 30, Justification::centredLeft);
    }
};

//==============================================================================
class Content : public juce::Component, public juce::DragAndDropContainer, private juce::Timer
{
public:
    Processor& proc;
    Spectrum spec;
    juce::Image logo = juce::ImageCache::getFromMemory (BinaryData::logo_png, BinaryData::logo_pngSize);
    juce::TextButton presets { "Default Preset" }, save { "GUARDAR" }, load { "CARGAR" }, undoB { "UNDO" }, redoB { "REDO" },
                     ab { "A / B" }, bypass { "BYPASS" }, config { "CONFIG" }, openFile { "CARGAR AUDIO" }, liveB { "LIVE" };
    std::unique_ptr<juce::ButtonParameterAttachment> bypassAtt;
    Transport play { 0 }, pause { 1 }, stopB { 2 }, rec { 3 };
    Waveform wave { proc };
    juce::Slider volume { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
    juce::Label time;
    LevelBar inBar { proc.inMeter, "IN" }, outBar { proc.outMeter, "OUT" };
    Knob inGain { proc, "inGain", "GAIN" }, outGain { proc, "outGain", "GAIN" };
    juce::OwnedArray<juce::Component> panels;
    std::array<Panel*, numModules> mod {};
    ChainStrip chain { proc };
    NoteView* tuneView = nullptr; NoteView* harmView = nullptr; juce::TextButton* learn = nullptr;
    BottomBar bottom { proc, spec };
    Overlay overlay;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tips { this };

    struct DropPanel : Panel, juce::DragAndDropTarget
    {
        using Panel::Panel;
        bool isInterestedInDragSource (const SourceDetails& s) override { return s.description.isInt(); }
        void itemDropped (const SourceDetails& s) override { proc.moveModule ((int) s.description, module); }
    };

    explicit Content (Processor& p) : proc (p)
    {
        setSize (1672, 941);
        for (auto* c : std::initializer_list<juce::Component*> { &presets, &save, &load, &undoB, &redoB, &ab, &bypass, &config, &openFile, &liveB,
                 &play, &pause, &stopB, &rec, &wave, &volume, &time, &inBar, &outBar, &inGain, &outGain, &bottom })
            addAndMakeVisible (c);

        presets.setBounds (690, 40, 290, 40); save.setBounds (1040, 40, 90, 40); load.setBounds (1134, 40, 80, 40);
        undoB.setBounds (1222, 40, 66, 40); redoB.setBounds (1292, 40, 66, 40);
        ab.setBounds (1374, 40, 76, 40); bypass.setBounds (1462, 40, 96, 40); config.setBounds (1568, 40, 80, 40);
        bypass.setClickingTogglesState (true);
        bypassAtt = std::make_unique<juce::ButtonParameterAttachment> (*p.apvts.getParameter ("bypass"), bypass, &p.undo);
        presets.onClick = [this] { presetMenu(); };
        save.onClick = [this] { savePreset(); };
        load.onClick = [this] { loadPreset(); };
        undoB.onClick = [this] { proc.undo.undo(); };
        redoB.onClick = [this] { proc.undo.redo(); };
        ab.onClick = [this] { proc.toggleAB(); ab.setButtonText (proc.isB() ? "A / [B]" : "[A] / B"); };
        ab.setButtonText (proc.isB() ? "A / [B]" : "[A] / B");
        config.onClick = [this] { openModule (numModules); };

        play.setBounds (140, 133, 84, 84); pause.setBounds (238, 143, 64, 64); stopB.setBounds (312, 143, 64, 64); rec.setBounds (386, 143, 64, 64);
        play.onClick = [this] { proc.play(); wave.live = proc.getClip() == nullptr; };
        pause.onClick = [this] { proc.pause(); };
        stopB.onClick = [this] { proc.stop(); };
        rec.onClick = [this] { proc.record(); };
        wave.setBounds (470, 126, 920, 98);
        time.setBounds (1405, 130, 170, 30); time.setFont (font (20)); time.setJustificationType (Justification::centred);
        volume.setRange (0, 1.25); volume.setValue (proc.playerVolume, juce::dontSendNotification); volume.setBounds (1400, 162, 180, 24);
        volume.setTooltip ("Volumen del reproductor");
        volume.onValueChange = [this] { proc.playerVolume = (float) volume.getValue(); };
        openFile.setBounds (1410, 192, 110, 30); liveB.setBounds (1526, 192, 60, 30);
        openFile.onClick = [this] { chooseAudio(); };
        liveB.onClick = [this] { if (proc.getClip()) { wave.live = ! wave.live; if (wave.live) proc.pause(); } };

        inBar.setBounds (14, 254, 90, 250); inGain.setBounds (14, 506, 90, 94);
        outBar.setBounds (1568, 254, 90, 250); outGain.setBounds (1568, 506, 90, 94);

        auto make = [this] (int m, const char* t, const char* id, Rectangle<int> r)
        {
            auto* c = new DropPanel (proc, m, t, id); panels.add (c); addAndMakeVisible (c); c->setBounds (r); mod[(size_t) m] = c;
            c->onExpand = [this] (int i) { openModule (i); };
        };
        make (mTune, "AUTOTUNE", "atOn", { 112, 246, 298, 356 });
        make (mHarm, "HARMONIZER", "hmOn", { 418, 246, 286, 356 });
        make (mDeess, "DE-ESSER", "dsOn", { 1366, 246, 194, 356 });
        make (mNoise, "NOISE RED.", "nrOn", { 14, 610, 290, 192 });
        make (mSpatial, "SPATIAL", "spOn", { 824, 610, 226, 192 });
        make (mEq, "EQ", "eqOn", { 712, 246, 312, 356 });
        make (mComp, "COMPRESSOR", "compOn", { 1032, 246, 326, 356 });
        make (mGate, "NOISE GATE", "gateOn", { 312, 610, 258, 192 });
        make (mSat, "SATURATION", "satOn", { 578, 610, 238, 192 });
        make (mDelay, "DELAY", "dlyOn", { 1058, 610, 312, 192 });
        make (mReverb, "REVERB", "revOn", { 1378, 610, 280, 192 });

        auto knob = [this] (int m, const char* id, const char* label, int x, int y)
        { mod[(size_t) m]->add (new Knob (proc, id, label), { x, y, 76, 92 }); };

        auto caption = [this] (int m, const char* t, Rectangle<int> r)
        { auto& l = mod[(size_t) m]->add (new juce::Label ({}, t), r); l.setFont (font (12)); l.setColour (juce::Label::textColourId, col::text2); };
        caption (mTune, "Key", { 14, 46, 120, 16 }); caption (mTune, "Scale", { 150, 46, 130, 16 });
        mod[mTune]->add (new Choice (proc, "key"), { 14, 64, 120, 30 });
        mod[mTune]->add (new Choice (proc, "scale"), { 150, 64, 134, 30 });
        knob (mTune, "atRetune", "Retune", 18, 102); knob (mTune, "atHuman", "Humanize", 111, 102); knob (mTune, "atFlex", "Flex-Tune", 204, 102);
        mod[mTune]->add (new Choice (proc, "atMode"), { 14, 204, 270, 28 });
        tuneView = &mod[mTune]->add (new NoteView ([this] () -> std::array<float, 5> { return { proc.tune.detected.load(), proc.tune.target.load(), -1.0f, -1.0f, -1.0f }; }, true), { 14, 240, 270, 104 });

        caption (mHarm, "Voices", { 14, 46, 100, 16 }); caption (mHarm, "Modo", { 130, 46, 140, 16 });
        mod[mHarm]->add (new Choice (proc, "hmVoices"), { 14, 64, 100, 30 });
        mod[mHarm]->add (new Choice (proc, "hmMode"), { 130, 64, 142, 30 });
        knob (mHarm, "hmMix", "Mix", 18, 102); knob (mHarm, "hmSpread", "Spread", 105, 102); knob (mHarm, "hmDetune", "Detune", 192, 102);
        mod[mHarm]->add (new Choice (proc, "hmKey"), { 14, 204, 100, 28 });
        mod[mHarm]->add (new Choice (proc, "hmScale"), { 130, 204, 142, 28 });
        harmView = &mod[mHarm]->add (new NoteView ([this] () -> std::array<float, 5>
            { return { proc.harmony.input.load(), proc.harmony.shown[0].load(), proc.harmony.shown[1].load(), proc.harmony.shown[2].load(), proc.harmony.shown[3].load() }; }, false), { 14, 240, 258, 104 });

        mod[mDeess]->add (new GrBar ([this] { return proc.deess.reductionDb.load(); }, 24), { 14, 52, 166, 34 });
        knob (mDeess, "dsFreq", "Freq", 14, 102); knob (mDeess, "dsAmount", "Amount", 104, 102);
        knob (mDeess, "dsThresh", "Threshold", 59, 204);
        mod[mDeess]->add (new Choice (proc, "dsMode"), { 14, 312, 166, 30 });

        mod[mNoise]->add (new GrBar ([this] { return proc.noise.reductionDb.load(); }, 30), { 16, 46, 258, 30 });
        knob (mNoise, "nrAmount", "Amount", 14, 90); knob (mNoise, "nrThresh", "Threshold", 100, 90);
        learn = &mod[mNoise]->add (new juce::TextButton ("LEARN"), { 192, 112, 82, 34 });
        learn->setClickingTogglesState (true);
        learn->setTooltip (String::fromUTF8 ("Dejá sonar solo el ruido, pulsá, esperá 2 segundos y volvé a pulsar"));
        learn->setToggleState (proc.noise.learning, juce::dontSendNotification);
        learn->onClick = [this]
        {
            if (learn->getToggleState())
                for (auto* id : { "nrOn" }) proc.apvts.getParameter (id)->setValueNotifyingHost (1.0f);
            if (learn->getToggleState()) proc.apvts.getParameter ("nrProfile")->setValueNotifyingHost (0.0f);
            proc.noise.learning = learn->getToggleState();
        };

        mod[mSpatial]->add (new StereoView (proc), { 10, 44, 124, 140 });
        mod[mSpatial]->add (new Knob (proc, "spWidth", "Width"), { 140, 40, 76, 74 }); mod[mSpatial]->add (new Knob (proc, "spDepth", "Depth"), { 140, 115, 76, 74 });

        auto& eqP = *mod[mEq];
        eqP.add (new EqGraph (proc, spec), { 12, 48, 288, 176 });
        knob (mEq, "eq1Freq", "Low Cut", 22, 236); knob (mEq, "eq3Gain", "Low Mid", 118, 236); knob (mEq, "eq5Gain", "High Mid", 214, 236);
        mod[mComp]->add (new CompGraph (proc), { 12, 48, 296, 176 });
        knob (mComp, "compThresh", "Threshold", 8, 236); knob (mComp, "compRatio", "Ratio", 84, 236);
        knob (mComp, "compAttack", "Attack", 160, 236); knob (mComp, "compRelease", "Release", 236, 236);
        mod[mGate]->add (new GateMeter (proc), { 16, 48, 224, 34 });
        knob (mGate, "gateThresh", "Threshold", 8, 90); knob (mGate, "gateAttack", "Attack", 90, 90); knob (mGate, "gateRelease", "Release", 172, 90);
        mod[mSat]->add (new Choice (proc, "satType"), { 16, 48, 202, 30 });
        knob (mSat, "satDrive", "Drive", 30, 90); knob (mSat, "satMix", "Mix", 128, 90);
        mod[mDelay]->add (new Choice (proc, "dlyDiv"), { 16, 48, 120, 30 });
        mod[mDelay]->add (new Toggle (proc, "dlySync", "Sync BPM"), { 160, 48, 136, 30 });
        knob (mDelay, "dlyTime", "Time", 20, 90); knob (mDelay, "dlyFb", "Feedback", 117, 90); knob (mDelay, "dlyMix", "Mix", 214, 90);
        mod[mReverb]->add (new Choice (proc, "revType"), { 16, 48, 246, 30 });
        knob (mReverb, "revDecay", "Decay", 14, 90); knob (mReverb, "revMix", "Mix", 100, 90); knob (mReverb, "revDuck", "Ducking", 188, 90);

        bottom.setBounds (14, 810, 1644, 120);
        addAndMakeVisible (chain); chain.setBounds (1055, 858, 470, 68);
        addChildComponent (overlay); overlay.setBounds (14, 246, 1644, 556);
        startTimerHz (30);
    }

    void openModule (int m)
    {
        using V = Overlay::Ids;
        std::vector<Overlay::Page> pages;
        juce::StringArray extra; std::function<void (int)> onExtra;
        const char* names[] = { "NOISE REDUCTION", "NOISE GATE / EXPANDER", "AUTOTUNE / PITCH CORRECTION", "HARMONIZER", "PARAMETRIC EQ",
                                "DE-ESSER", "COMPRESSOR", "SATURATION", "SPATIAL PROCESSING", "DELAY", "REVERB", "CONFIGURACIÓN GENERAL" };
        switch (m)
        {
            case mNoise: pages = { { "", V { { "nrProfile", "Noise Profile" }, { "nrAmount", "Amount" }, { "nrThresh", "Threshold" }, { "nrReduce", "Reduction" }, { "nrAttack", "Attack" }, { "nrRelease", "Release" } } } }; break;
            case mGate: pages = { { "", V { { "gateThresh", "Threshold" }, { "gateRange", "Range" }, { "gateAttack", "Attack" }, { "gateHold", "Hold" }, { "gateRelease", "Release" }, { "gateHyst", "Hysteresis" } } } }; break;
            case mTune:
            {
                V v { { "key", "Key" }, { "scale", "Scale" }, { "atMode", "Modo" }, { "atFormant", "Formant Correction" },
                      { "atRetune", "Retune Speed" }, { "atHuman", "Humanize" }, { "atFlex", "Flex-Tune" }, { "atRef", "Reference Pitch" } };
                V notes; for (int n = 0; n < 12; ++n) notes.push_back ({ "note" + String (n), noteNames[n] });
                pages = { { "General", v }, { "Custom Scale", notes } };
                break;
            }
            case mHarm:
            {
                pages = { { "General", V { { "hmKey", "Key" }, { "hmScale", "Scale" }, { "hmMode", "Harmony Mode" }, { "hmVoices", "Voice Count" },
                                           { "hmMix", "Harmony Mix" }, { "hmSpread", "Stereo Spread" }, { "hmDetune", "Global Detune" } } } };
                for (int i = 0; i < 4; ++i)
                    pages.push_back ({ "Voz " + String (i + 1), V {
                        { voiceId (i, "Interval"), "Interval" }, { voiceId (i, "Div"), "Vib Division" }, { voiceId (i, "Vib"), "Vibrato" }, { voiceId (i, "Sync"), "BPM Sync" },
                        { voiceId (i, "Vol"), "Volume" }, { voiceId (i, "Pan"), "Pan" }, { voiceId (i, "Pitch"), "Pitch" }, { voiceId (i, "Octave"), "Octave" },
                        { voiceId (i, "Detune"), "Detune" }, { voiceId (i, "Formant"), "Formant" }, { voiceId (i, "Width"), "Stereo Width" }, { voiceId (i, "Delay"), "Delay Offset" }, { voiceId (i, "Human"), "Humanize" },
                        { voiceId (i, "Rate"), "Vib Rate" }, { voiceId (i, "Depth"), "Vib Depth" }, { voiceId (i, "VDelay"), "Vib Delay" }, { voiceId (i, "Fade"), "Vib Fade In" }, { voiceId (i, "VHuman"), "Vib Humanize" }, { voiceId (i, "Phase"), "Vib Phase" } } });
                extra = { "Natural Harmony", "Tight Harmony", "Wide Harmony", "Choir", "Robotic Harmony", "Vintage Harmony", "Ethereal Harmony", "Experimental Harmony" };
                onExtra = [this] (int i) { proc.applyHarmonyStyle (i); };
                break;
            }
            case mEq: pages = { { "", {} } }; break;
            case mDeess: pages = { { "", V { { "dsMode", "Modo" }, { "dsFreq", "Frequency" }, { "dsThresh", "Threshold" }, { "dsAmount", "Amount" }, { "dsWidth", "Bandwidth" } } } }; break;
            case mComp:
                pages = { { "", V { { "compThresh", "Threshold" }, { "compRatio", "Ratio" }, { "compAttack", "Attack" }, { "compRelease", "Release" }, { "compKnee", "Knee" }, { "compMakeup", "Makeup Gain" }, { "compMix", "Mix" }, { "compAuto", "Auto Makeup" } } } };
                extra = { "Natural Vocal", "Rap Vocal", "Aggressive Vocal", "Soft Vocal", "Broadcast", "Heavy Compression" };
                onExtra = [this] (int i) { proc.applyCompPreset (i); };
                break;
            case mSat: pages = { { "", V { { "satType", "Type" }, { "satDrive", "Drive" }, { "satMix", "Mix" }, { "satTone", "Tone" }, { "satOut", "Output" } } } }; break;
            case mSpatial: pages = { { "", V { { "spWidth", "Width" }, { "spDepth", "Depth" }, { "spPresence", "Presence" }, { "spAir", "Air" }, { "spWarmth", "Warmth" }, { "spSpread", "Stereo Spread" }, { "spEarly", "Early Refl." }, { "spPre", "Pre-delay" }, { "spMix", "Dry/Wet" } } } }; break;
            case mDelay: pages = { { "", V { { "dlyMode", "Mode" }, { "dlyDiv", "Division" }, { "dlySync", "BPM Sync" }, { "dlyPing", "Ping Pong" }, { "duckOn", "Ducking" },
                { "dlyTime", "Time" }, { "dlyFb", "Feedback" }, { "dlyMix", "Mix" }, { "dlyLoCut", "Low Cut" }, { "dlyHiCut", "High Cut" }, { "dlyWidth", "Stereo Width" },
                { "duckSens", "Duck Sens." }, { "duckThresh", "Duck Thresh." }, { "duckAmt", "Duck Amount" }, { "duckAtk", "Duck Attack" }, { "duckRel", "Duck Release" } } } }; break;
            case mReverb: pages = { { "", V { { "revType", "Type" }, { "revDecay", "Decay" }, { "revPre", "Pre-delay" }, { "revSize", "Size" }, { "revDamp", "Damping" }, { "revDiff", "Diffusion" }, { "revWidth", "Width" }, { "revLoCut", "Low Cut" }, { "revHiCut", "High Cut" }, { "revMix", "Mix" }, { "revDuck", "Ducking" } } } }; break;
            default: pages = { { "", V { { "protect", "Anti-clipping" }, { "inGain", "Input Gain" }, { "outGain", "Output Gain" }, { "mix", "Dry/Wet" } } } }; break;
        }
        overlay.show (proc, spec, String::fromUTF8 (names[m]), pages, m == mEq, extra, onExtra);
    }

    void presetMenu()
    {
        juce::PopupMenu m;
        m.setLookAndFeel (&getLookAndFeel());
        const auto names = Processor::factoryPresets();
        for (int i = 0; i < names.size(); ++i)
            m.addItem (i + 1, names[i]);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presets),
            [safe = juce::Component::SafePointer<Content> (this)] (int r)
            { if (safe != nullptr && r > 0) safe->proc.loadFactoryPreset (r - 1); });
    }
    static juce::File presetDir()
    {
        auto d = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("SONGE STUDIO/Presets");
        d.createDirectory(); return d;
    }
    void savePreset()
    {
        chooser = std::make_unique<juce::FileChooser> ("Guardar preset", presetDir().getChildFile ("Mi preset.songe"), "*.songe");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
            [this] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult(); if (f == juce::File()) return;
                f = f.withFileExtension ("songe");
                proc.currentPreset = f.getFileNameWithoutExtension();
                auto xml = proc.copyState().createXml();
                if (xml != nullptr && xml->writeTo (f)) {}
                else juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("SONGE STUDIO").withMessage ("No se pudo guardar el preset.").withButton ("OK").withAssociatedComponent (this), nullptr);
            });
    }
    void loadPreset()
    {
        chooser = std::make_unique<juce::FileChooser> ("Cargar preset", presetDir(), "*.songe");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (auto xml = juce::parseXML (f)) { proc.applyState (juce::ValueTree::fromXml (*xml)); proc.currentPreset = f.getFileNameWithoutExtension(); }
            });
    }
    void chooseAudio()
    {
        chooser = std::make_unique<juce::FileChooser> ("Cargar audio", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this] (const juce::FileChooser& fc) { if (fc.getResult().existsAsFile()) proc.loadAudio (fc.getResult()); });
    }

    void paint (Graphics& g) override
    {
        g.fillAll (col::bg);
        drawPanel (g, { 14, 12, 1644, 96 });
        drawPanel (g, { 14, 118, 1644, 114 });
        drawPanel (g, { 14, 246, 90, 360 });
        drawPanel (g, { 1568, 246, 90, 356 });
        g.drawImage (logo, { 52, 22, 288, 76 });
        g.setColour (col::text2); g.setFont (font (15)); g.drawText ("Presets:", 610, 40, 72, 40, Justification::centredRight);
    }

private:
    void timerCallback() override
    {
        // Cada gesto del raton es un paso de Undo.
        if (! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) proc.undo.beginNewTransaction();
        spec.update (proc);
        wave.update();
        auto fmt = [] (double s) { return String::formatted ("%02d:%02d.%03d", (int) s / 60, (int) s % 60, (int) (s * 1000) % 1000); };
        time.setText (fmt (proc.positionSeconds()) + " / " + fmt (proc.durationSeconds()).upToFirstOccurrenceOf (".", false, false), juce::dontSendNotification);
        time.setFont (font (16));
        play.setToggleState (proc.isPlaying(), juce::dontSendNotification);
        rec.setToggleState (proc.isRecording(), juce::dontSendNotification);
        liveB.setToggleState (wave.live, juce::dontSendNotification);
        undoB.setEnabled (proc.undo.canUndo()); redoB.setEnabled (proc.undo.canRedo());
        inBar.repaint(); outBar.repaint(); chain.repaint(); bottom.repaint();
        for (auto* p : mod) p->repaint();
        tuneView->update(); harmView->update();
        presets.setButtonText (proc.currentPreset);
        if (overlay.isVisible() && overlay.graph != nullptr) overlay.graph->repaint();
    }
};

//==============================================================================
Editor::Editor (Processor& p) : AudioProcessorEditor (p), proc (p), lnf (std::make_unique<Lnf>())
{
    setLookAndFeel (lnf.get());
    content = std::make_unique<Content> (p);
    addAndMakeVisible (*content);
    setResizable (true, true);
    setResizeLimits (836, 471, 2508, 1412);
    getConstrainer()->setFixedAspectRatio (1672.0 / 941.0);
    setSize (1254, 706);
}
Editor::~Editor() { content = nullptr; setLookAndFeel (nullptr); }
void Editor::paint (Graphics& g) { g.fillAll (col::bg); }
void Editor::resized() { content->setTransform (juce::AffineTransform::scale (getWidth() / 1672.0f, getHeight() / 941.0f)); }
void Editor::filesDropped (const juce::StringArray& f, int, int) { if (! f.isEmpty()) proc.loadAudio (juce::File (f[0])); }
void Editor::openModule (int m) { content->openModule (m); }

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
}
