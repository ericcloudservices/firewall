#include "PluginEditor.h"
using namespace juce;
namespace ui
{
static Font font (float h, bool bold = false) { return bold ? Font (FontOptions (h, Font::bold)) : Font (FontOptions (h)); }

Look::Look()
{
    setColour (ComboBox::textColourId, text); setColour (ComboBox::arrowColourId, dim);
    setColour (PopupMenu::backgroundColourId, panel); setColour (PopupMenu::textColourId, text);
    setColour (PopupMenu::highlightedBackgroundColourId, accent); setColour (PopupMenu::highlightedTextColourId, bg);
    setColour (Slider::textBoxTextColourId, text); setColour (Slider::textBoxOutlineColourId, Colours::transparentBlack);
    setColour (TextEditor::backgroundColourId, bg); setColour (TextEditor::textColourId, text); setColour (TextEditor::focusedOutlineColourId, accent);
    setColour (CaretComponent::caretColourId, accent); setColour (Label::textColourId, text);
    setColour (TooltipWindow::backgroundColourId, line); setColour (TooltipWindow::textColourId, text); setColour (TooltipWindow::outlineColourId, line);
    setColour (TextButton::textColourOffId, dim); setColour (TextButton::textColourOnId, text);
}
Label* Look::createSliderTextBox (Slider& s) { auto* l = LookAndFeel_V4::createSliderTextBox (s); l->setFont (font (13.5f)); return l; }
void Look::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider& s)
{
    const auto r = Rectangle<int> (x, y, w, h).toFloat().reduced (5); const float d = jmin (r.getWidth(), r.getHeight()), rad = d * 0.5f - 2;
    const auto c = r.getCentre(); const float a = a0 + pos * (a1 - a0);
    Path track; track.addCentredArc (c.x, c.y, rad, rad, 0, a0, a1, true); g.setColour (line); g.strokePath (track, PathStrokeType (4, PathStrokeType::curved, PathStrokeType::rounded));
    const float from = s.getMinimum() < 0 && s.getMaximum() > 0 ? a0 + (float) s.valueToProportionOfLength (0) * (a1 - a0) : a0;
    Path v; v.addCentredArc (c.x, c.y, rad, rad, 0, jmin (from, a), jmax (from, a), true);
    g.setColour (s.findColour (Slider::rotarySliderFillColourId).withMultipliedAlpha (s.isEnabled() ? 1.0f : 0.35f)); g.strokePath (v, PathStrokeType (4, PathStrokeType::curved, PathStrokeType::rounded));
    const float in = rad - 8; g.setColour (Colour (0xff2b2f39)); g.fillEllipse (c.x - in, c.y - in, in * 2, in * 2);
    g.setColour (text); g.drawLine ({ c.getPointOnCircumference (in * 0.45f, a), c.getPointOnCircumference (in * 0.9f, a) }, 2.5f);
}
void Look::drawToggleButton (Graphics& g, ToggleButton& b, bool over, bool)
{
    const auto r = b.getLocalBounds().toFloat().reduced (1); const bool on = b.getToggleState();
    g.setColour (on ? accent : over ? line.brighter (0.1f) : line); g.fillRoundedRectangle (r, 6);
    g.setColour (on ? bg : text); g.setFont (font (13.5f, on)); g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (6, 0), Justification::centred, 1);
}
void Look::drawButtonBackground (Graphics& g, Button& b, const Colour&, bool over, bool)
{
    if (b.getToggleState() || over) { g.setColour (b.getToggleState() ? panel : line.withAlpha (0.4f)); g.fillRoundedRectangle (b.getLocalBounds().toFloat().reduced (1), 6); }
}
void Look::drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, ComboBox&)
{
    g.setColour (line); g.fillRoundedRectangle (1, 1, (float) w - 2, (float) h - 2, 6);
    Path p; const float cx = (float) w - 14, cy = (float) h / 2; p.startNewSubPath (cx - 4, cy - 2); p.lineTo (cx, cy + 2.5f); p.lineTo (cx + 4, cy - 2); g.setColour (dim); g.strokePath (p, PathStrokeType (1.6f));
}

Knob::Knob (FireWallProcessor& p, const String& id, const String& t, const String& tip, Colour c) : title (t)
{
    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag); slider.setTextBoxStyle (Slider::TextBoxBelow, false, 84, 18);
    slider.setColour (Slider::rotarySliderFillColourId, c); slider.setTooltip (tip); addAndMakeVisible (slider);
    auto* q = p.apvts.getParameter (id); link = std::make_unique<SliderParameterAttachment> (*q, slider);
    slider.setDoubleClickReturnValue (true, q->convertFrom0to1 (q->getDefaultValue())); slider.setTitle (q->getName (64));
}
void Knob::resized() { auto r = getLocalBounds(); r.removeFromTop (18); slider.setTextBoxStyle (Slider::TextBoxBelow, false, r.getWidth(), 18); slider.setBounds (r); }
void Knob::paint (Graphics& g) { g.setColour (dim); g.setFont (font (13)); g.drawText (title, getLocalBounds().removeFromTop (18), Justification::centred); }

Choice::Choice (FireWallProcessor& p, const String& id, const String& t, const String& tip) : title (t)
{
    auto* q = p.apvts.getParameter (id); box.addItemList (q->getAllValueStrings(), 1); box.setTooltip (tip); box.setTitle (t); addAndMakeVisible (box);
    link = std::make_unique<ComboBoxParameterAttachment> (*q, box);
}
void Choice::resized() { box.setBounds (getLocalBounds().withTrimmedTop (18).withHeight (28)); }
void Choice::paint (Graphics& g) { g.setColour (dim); g.setFont (font (13)); g.drawText (title, getLocalBounds().removeFromTop (18), Justification::centredLeft); }

Toggle::Toggle (FireWallProcessor& p, const String& id, const String& n, const String& tip) : ToggleButton (n)
{ setTooltip (tip); link = std::make_unique<ButtonParameterAttachment> (*p.apvts.getParameter (id), *this); }

History::History (FireWallProcessor& p) : proc (p), ring (1400, firewall::Frame { 0, 0, 0 }) { setTitle ("Level and gain reduction history"); }
bool History::pull()
{
    const auto s = proc.frames.fifo.read (proc.frames.fifo.getNumReady());
    const auto take = [&] (int start, int n) { for (int i = 0; i < n; ++i) { ring[head] = proc.frames.data[(size_t) (start + i)]; maxGr = jmax (maxGr, ring[head].gr); head = (head + 1) % ring.size(); } };
    take (s.startIndex1, s.blockSize1); take (s.startIndex2, s.blockSize2);
    return s.blockSize1 + s.blockSize2 > 0;
}
void History::paint (Graphics& g)
{
    constexpr float range = 24; const auto r = getLocalBounds().toFloat(); const float w = r.getWidth(), h = r.getHeight();
    g.setColour (panel); g.fillRoundedRectangle (r, 8); g.reduceClipRegion (getLocalBounds());
    // 0 dB sits a little below the top so overs are visible
    const auto y = [h] (float db) { return jlimit (0.0f, h, (6 - db) / (range + 6) * h); };
    const auto yGr = [h] (float db) { return jlimit (0.0f, h, db / (range + 6) * h); };
    const int n = (int) ring.size(); const auto at = [&] (int i) -> const firewall::Frame& { return ring[(head + (size_t) i) % ring.size()]; };
    Path in, out, gr; in.startNewSubPath (0, h); out.startNewSubPath (0, h); gr.startNewSubPath (0, 0);
    const int cols = jmax (2, (int) w);
    for (int c = 0; c <= cols; ++c)
    {
        const int a = c * n / (cols + 1), b = jmax (a + 1, (c + 1) * n / (cols + 1)); float i = 0, o = 0, d = 0;
        for (int k = a; k < b && k < n; ++k) { i = jmax (i, at (k).in); o = jmax (o, at (k).out); d = jmax (d, at (k).gr); }
        in.lineTo ((float) c, y (firewall::gainToDb (i))); out.lineTo ((float) c, y (firewall::gainToDb (o))); gr.lineTo ((float) c, yGr (d));
    }
    in.lineTo (w, h); out.lineTo (w, h); g.setColour (wave.withAlpha (0.55f)); g.fillPath (in); g.setColour (cool.withAlpha (0.55f)); g.fillPath (out);
    Path fill (gr); fill.lineTo (w, 0); fill.closeSubPath(); g.setColour (accent.withAlpha (0.22f)); g.fillPath (fill); g.setColour (accent); g.strokePath (gr, PathStrokeType (1.8f));
    g.setFont (font (12));
    for (int db : { 0, -6, -12, -18 }) { g.setColour (text.withAlpha (0.10f)); g.drawHorizontalLine ((int) y ((float) db), 0, w); g.setColour (text.withAlpha (0.75f)); g.drawText (String (db) + " dB", 8, (int) y ((float) db) + 1, 50, 14, Justification::left); }
    const float ce = proc.apvts.getRawParameterValue ("ceiling")->load(); g.setColour (text.withAlpha (0.7f)); const float dash[] = { 5, 4 }; g.drawDashedLine ({ 0, y (ce), w, y (ce) }, dash, 2, 1.0f);
    struct K { const char* t; Colour c; }; float lx = w - 262;
    for (auto k : { K { "Input", wave.brighter (0.6f) }, K { "Output", cool }, K { "Reduction", accent } }) { g.setColour (k.c); g.fillEllipse (lx, h - 19, 8, 8); g.setColour (text); g.drawText (k.t, (int) lx + 13, (int) h - 23, 70, 16, Justification::left); lx += 82; }
    if (hover >= 0 && hover < cols)
    {
        const auto& f = at (hover * n / (cols + 1)); g.setColour (text.withAlpha (0.5f)); g.drawVerticalLine (hover, 0, h);
        const String s = "in " + (f.in > 1e-5f ? String (firewall::gainToDb (f.in), 1) : String ("-inf")) + "   out " + (f.out > 1e-5f ? String (firewall::gainToDb (f.out), 1) : String ("-inf")) + "   reduction " + String (f.gr, 1) + " dB";
        auto box = Rectangle<int> (hover + 10, (int) h / 2 - 12, 250, 24); if (box.getRight() > (int) w) box.setX (hover - 260); g.setColour (bg.withAlpha (0.92f)); g.fillRoundedRectangle (box.toFloat(), 5); g.setColour (text); g.setFont (font (13)); g.drawText (s, box, Justification::centred);
    }
}
void Meters::paint (Graphics& g)
{
    auto r = getLocalBounds(); g.setColour (panel); g.fillRoundedRectangle (r.toFloat(), 8); r.reduce (12, 10);
    auto bars = r.removeFromLeft (52); const int ch = proc.engine.channels(); const float bw = (float) bars.getWidth() / (float) jmax (1, ch);
    for (int c = 0; c < ch; ++c)
    {
        auto b = Rectangle<float> ((float) bars.getX() + (float) c * bw, (float) bars.getY(), jmax (1.0f, bw - 2), (float) bars.getHeight()); g.setColour (bg); g.fillRect (b);
        const float db = firewall::gainToDb (proc.engine.outPeak[(size_t) c]); g.setColour (cool); g.fillRect (b.withTop (b.getBottom() - b.getHeight() * jlimit (0.0f, 1.0f, (db + 48) / 48)));
    }
    r.removeFromLeft (14);
    const auto lu = [] (float v) { return v > -70 ? String (v, 1) : String ("--"); }; auto& l = proc.engine.loud;
    const float tp = firewall::gainToDb (proc.engine.truePeakMax);
    struct Row { const char* n; String v; Colour c; };
    const Row rows[] = { { "Integrated LUFS", lu (l.integrated), text }, { "Short-term LUFS", lu (l.shortTerm), text }, { "Momentary LUFS", lu (l.momentary), text }, { "Range LU", String (l.range.load(), 1), text },
                         { "True peak dBTP", tp > -90 ? String (tp, 2) : String ("--"), tp > 0 ? Colour (0xffff5a5a) : text }, { "Max reduction dB", String (maxGr, 1), accent } };
    const int rh = r.getHeight() / 6; bool first = true;
    for (auto& w : rows) { auto q = r.removeFromTop (rh); g.setColour (dim); g.setFont (font (12)); g.drawText (w.n, q.removeFromTop (15), Justification::left); g.setColour (w.c); g.setFont (font (first ? 25.0f : 19.0f, first)); g.drawText (w.v, q.removeFromTop (26), Justification::left); first = false; }
}
void BandBars::paint (Graphics& g)
{
    auto r = getLocalBounds().toFloat(); g.setColour (bg); g.fillRoundedRectangle (r, 6); r.reduce (10, 8); auto cap = r.removeFromBottom (16); g.setColour (dim); g.setFont (font (12));
    g.drawText ("Low", cap, Justification::left); g.drawText ("Reduction per band, 0 to 12 dB", cap, Justification::centred); g.drawText ("High", cap, Justification::right);
    const int n = firewall::Impact::kBands; const float w = r.getWidth() / (float) n; const bool on = proc.apvts.getRawParameterValue ("impOn")->load() > 0.5f;
    for (int i = 0; i < n; ++i) { auto b = Rectangle<float> (r.getX() + (float) i * w, r.getY(), w - 3, r.getHeight()); g.setColour (line); g.fillRect (b.withHeight (2)); if (on) { g.setColour (accent); g.fillRect (b.withHeight (jlimit (2.0f, r.getHeight(), r.getHeight() * proc.engine.impactGr[(size_t) i] / 12))); } }
}
}

using namespace ui;
FireWallEditor::FireWallEditor (FireWallProcessor& p) : AudioProcessorEditor (p), proc (p), history (p), meters (p), bars (p),
    bypass (p, "bypass", "Bypass", "Hear the untouched input, time-aligned")
{
    setLookAndFeel (&look); addAndMakeVisible (root);
    for (auto* c : std::initializer_list<Component*> { &history, &meters, &presets, &bypass, &resetButton }) root.addAndMakeVisible (c);
    presets.setTextWhenNothingSelected ("Presets"); presets.addItemList (FireWallProcessor::presetNames(), 1); presets.onChange = [this] { proc.loadPreset (presets.getSelectedId() - 1); };
    resetButton.onClick = [this] { proc.engine.resetMeters(); history.maxGr = meters.maxGr = 0; };
    const auto knob = [&] (Component& pg, const String& id, const String& t, const String& tip, Rectangle<int> r, Colour c = accent) { auto* k = knobs.add (new Knob (p, id, t, tip, c)); pg.addAndMakeVisible (k); k->setBounds (r); return k; };
    const auto choice = [&] (Component& pg, const String& id, const String& t, const String& tip, Rectangle<int> r) { auto* k = choices.add (new Choice (p, id, t, tip)); pg.addAndMakeVisible (k); k->setBounds (r); };
    const auto toggle = [&] (Component& pg, const String& id, const String& t, const String& tip, Rectangle<int> r) { auto* k = toggles.add (new Toggle (p, id, t, tip)); pg.addAndMakeVisible (k); k->setBounds (r); };

    knob (root, "gain", "Gain", "Level pushed into the limiter", { 16, 392, 150, 150 });
    knob (root, "ceiling", "Ceiling", "The output never goes above this", { 30, 540, 122, 92 }, cool);

    const char* names[] = { "Limiter", "Multiband", "Impact", "Output" };
    for (int i = 0; i < 4; ++i)
    {
        root.addAndMakeVisible (tabs[i]); root.addChildComponent (pages[i]); tabs[i].setButtonText (names[i]); tabs[i].setBounds (182 + i * 112, 388, 108, 32); tabs[i].onClick = [this, i] { showPage (i); };
        pages[i].setBounds (182, 422, 802, 206);
    }
    auto& a = pages[0];
    choice (a, "style", "Style", "How the limiter reacts to transients and recovers", { 18, 16, 170, 50 });
    a.addAndMakeVisible (hint); hint.setBounds (14, 68, 180, 56); hint.setFont (font (13)); hint.setColour (Label::textColourId, dim); hint.setJustificationType (Justification::topLeft);
    toggle (a, "tp", "True peak", "Also limit peaks that fall between samples", { 18, 138, 170, 30 });
    knob (a, "lookahead", "Lookahead", "Short: louder and punchier. Long: cleaner", { 210, 20, 112, 140 });
    knob (a, "attack", "Attack", "How soon sustained limiting takes over from the fast transient stage", { 324, 20, 112, 140 });
    knob (a, "release", "Release", "How quickly sustained limiting lets go", { 438, 20, 112, 140 });
    knob (a, "linkT", "Link transients", "How much a peak in one channel also turns down the others", { 562, 20, 112, 140 }, cool);
    knob (a, "linkR", "Link release", "Channel linking of the slower stage. 100% keeps the image steady", { 676, 20, 112, 140 }, cool);

    auto& m = pages[1];
    toggle (m, "mbOn", "Multiband on", "Limit up to five bands separately before the main limiter. Adds about 80 ms of latency", { 14, 12, 118, 30 });
    choice (m, "mbBands", "Bands", "Number of bands", { 14, 46, 118, 48 });
    knob (m, "mbLink", "Band link", "How much one band's reduction is shared with the others", { 10, 98, 62, 100 }, cool);
    knob (m, "mbLook", "Lookahead", "Lookahead of the band limiters", { 74, 98, 62, 100 }, cool);
    for (int b = 0; b < firewall::kMbBands; ++b)
    {
        const String n (b + 1); int y = 0;
        for (auto& d : { std::array<String, 3> { "bc", "Ceiling", "This band is held below this level, relative to the main ceiling" }, { "bg", "Gain", "Level of the band after its limiter" }, { "br", "Release", "Multiplies the main release for this band" } })
        { auto* k = bandKnobs[b].add (new Knob (p, d[0] + n, d[1], d[2], d[0] == "bg" ? cool : accent)); m.addAndMakeVisible (k); ignoreUnused (y); }
        if (b < 4) { auto* k = crossKnobs.add (new Knob (p, "x" + n, "Split " + n, "Crossover frequency", dim)); m.addAndMakeVisible (k); }
    }
    auto& im = pages[2];
    toggle (im, "impOn", "Impact on", "Turns down only the bands that hit the ceiling, for more loudness with the hits intact. Adds about 80 ms of latency", { 14, 12, 118, 30 });
    im.addAndMakeVisible (bars); bars.setBounds (14, 54, 236, 140);
    const char* id[] = { "impAmount", "impAdapt", "impTrans", "impSpeed", "impClip" }; const char* nm[] = { "Amount", "Adapt", "Transients", "Speed", "Clip" };
    const char* tp[] = { "How much of the work Impact does before the main limiter", "0%: all bands turn down together. 100%: only the loudest ones do", "Lifts the start of hits in each band", "How quickly bands recover", "How much of each hit is soft-clipped instead of turned down" };
    for (int i = 0; i < 5; ++i) knob (im, id[i], nm[i], tp[i], { 262 + i * 106, 28, 104, 140 });

    auto& o = pages[3];
    choice (o, "os", "Oversampling", "Higher is cleaner and uses more CPU", { 18, 16, 170, 50 });
    choice (o, "dither", "Dither", "Use only on the final export, matching the file's bit depth", { 212, 16, 170, 50 });
    choice (o, "shape", "Noise shaping", "Moves dither noise to where it is harder to hear", { 406, 16, 170, 50 });
    toggle (o, "unity", "Unity gain", "Turns the output down by the added gain, for a fair before/after", { 18, 100, 170, 34 });
    toggle (o, "audition", "Audition limiting", "Hear only what the limiter takes away", { 212, 100, 170, 34 });
    toggle (o, "dc", "DC filter", "Removes DC offset that wastes headroom", { 406, 100, 170, 34 });

    history.setBounds (16, 54, 768, 322); meters.setBounds (796, 54, 188, 290); resetButton.setBounds (796, 348, 188, 28);
    presets.setBounds (560, 12, 230, 30); bypass.setBounds (886, 12, 98, 30);
    showPage (0); refreshStyleHint(); setResizable (true, true); getConstrainer()->setFixedAspectRatio (1000.0 / 640); setResizeLimits (700, 448, 2000, 1280); setSize (1000, 640); startTimerHz (30);
}
FireWallEditor::~FireWallEditor() { stopTimer(); setLookAndFeel (nullptr); }
void FireWallEditor::showPage (int i) { for (int k = 0; k < 4; ++k) { pages[k].setVisible (k == i); tabs[k].setToggleState (k == i, dontSendNotification); } repaint(); }
void FireWallEditor::refreshStyleHint()
{
    const int s = (int) proc.apvts.getRawParameterValue ("style")->load(); if (s != shownStyle) { shownStyle = s; hint.setText (firewall::kStyles[(size_t) s].hint, dontSendNotification); }
    const int n = 2 + (int) proc.apvts.getRawParameterValue ("mbBands")->load();
    if (n != shownBands)
    {
        shownBands = n; const int left = 146, w = (802 - left - 8) / n;
        for (int b = 0; b < firewall::kMbBands; ++b)
        {
            for (int k = 0; k < 3; ++k) { auto* q = bandKnobs[b][k]; q->setVisible (b < n); const int kw = jmin (76, (w - 6) / 2); const int x = left + b * w + (w - 2 * kw) / 2; q->setBounds (k == 0 ? Rectangle<int> (x, 24, kw, 88) : k == 1 ? Rectangle<int> (x + kw, 24, kw, 88) : Rectangle<int> (x, 114, kw, 88)); }
            if (b < 4) { const int kw = jmin (76, (w - 6) / 2); crossKnobs[b]->setVisible (b < n - 1); crossKnobs[b]->setBounds (left + b * w + (w - 2 * kw) / 2 + kw, 114, kw, 88); }
        }
        repaint();
    }
}
void FireWallEditor::timerCallback()
{
    const bool moved = history.pull(); refreshStyleHint(); if (moved) history.repaint(); meters.maxGr = history.maxGr; meters.repaint(); if (pages[2].isVisible()) bars.repaint();
    if (pages[1].isVisible()) root.repaint (182, 422, 802, 30), repaint();
}
void FireWallEditor::resized() { root.setTransform ({}); root.setBounds (0, 0, 1000, 640); root.setTransform (AffineTransform::scale ((float) getWidth() / 1000.0f)); }
void FireWallEditor::paint (Graphics& g)
{
    g.fillAll (bg); g.addTransform (AffineTransform::scale ((float) getWidth() / 1000.0f));
    g.setColour (text); g.setFont (font (22, true)); g.drawText ("FireWall", 18, 10, 200, 34, Justification::left);
    g.setColour (panel); g.fillRoundedRectangle (182, 418, 802, 210, 8);
    if (pages[1].isVisible())
    {
        const int left = 182 + 146, w = (802 - 146 - 8) / shownBands; const bool on = proc.apvts.getRawParameterValue ("mbOn")->load() > 0.5f;
        for (int b = 0; b < shownBands; ++b)
        {
            const auto r = Rectangle<int> (left + b * w, 424, w - 6, 20); g.setColour (line); g.fillRoundedRectangle (r.toFloat(), 4);
            const float d = on ? proc.engine.mbGr[(size_t) b].load() : 0; g.setColour (accent.withAlpha (0.6f)); g.fillRoundedRectangle (r.toFloat().withWidth ((float) r.getWidth() * jlimit (0.0f, 1.0f, d / 12)), 4);
            g.setColour (text); g.setFont (font (13)); g.drawText ("Band " + String (b + 1) + (on ? "   " + String (d < 0.05f ? "" : "-") + String (d, 1) + " dB" : String()), r, Justification::centred);
        }
    }
}
