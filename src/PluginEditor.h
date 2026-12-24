#pragma once
#include "PluginProcessor.h"

namespace ui
{
const juce::Colour bg { 0xff16181d }, panel { 0xff1f2229 }, line { 0xff30343e }, text { 0xffe9e4d8 }, dim { 0xff8b909c },
                   accent { 0xffff8a5c }, cool { 0xff6fc3b2 }, wave { 0xff4a5162 };

struct Look : juce::LookAndFeel_V4
{
    Look();
    void drawRotarySlider (juce::Graphics&, int, int, int, int, float, float, float, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool, bool) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawComboBox (juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::FontOptions (13.5f); }
    juce::Label* createSliderTextBox (juce::Slider&) override;
};

struct Knob : juce::Component
{
    Knob (FireWallProcessor&, const juce::String& id, const juce::String& title, const juce::String& tip, juce::Colour = accent);
    void resized() override;
    void paint (juce::Graphics&) override;
    juce::Slider slider; juce::String title;
    std::unique_ptr<juce::SliderParameterAttachment> link;
};
struct Choice : juce::Component
{
    Choice (FireWallProcessor&, const juce::String& id, const juce::String& title, const juce::String& tip);
    void resized() override;
    void paint (juce::Graphics&) override;
    juce::ComboBox box; juce::String title;
    std::unique_ptr<juce::ComboBoxParameterAttachment> link;
};
struct Toggle : juce::ToggleButton
{
    Toggle (FireWallProcessor&, const juce::String& id, const juce::String& name, const juce::String& tip);
    std::unique_ptr<juce::ButtonParameterAttachment> link;
};

struct History : juce::Component
{
    explicit History (FireWallProcessor&);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent& e) override { hover = e.x; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    bool pull();
    FireWallProcessor& proc; std::vector<firewall::Frame> ring; size_t head = 0; int hover = -1; float maxGr = 0;
};
struct Meters : juce::Component
{
    explicit Meters (FireWallProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    FireWallProcessor& proc; float maxGr = 0;
};
struct BandBars : juce::Component   // live reduction per Impact band
{
    explicit BandBars (FireWallProcessor& p) : proc (p) {}
    void paint (juce::Graphics&) override;
    FireWallProcessor& proc;
};
struct Page : juce::Component {};
}

class FireWallEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit FireWallEditor (FireWallProcessor&);
    ~FireWallEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void showPage (int);
    void timerCallback() override;

private:
    void refreshStyleHint();
    FireWallProcessor& proc; ui::Look look; juce::TooltipWindow tips { this, 500 };
    juce::Component root;                       // fixed 1000 x 640 layout, scaled to the window
    ui::History history; ui::Meters meters; ui::BandBars bars;
    ui::Page pages[4]; juce::TextButton tabs[4], resetButton { "Reset meters" };
    juce::ComboBox presets; juce::Label hint;
    ui::Toggle bypass;
    juce::OwnedArray<ui::Knob> knobs; juce::OwnedArray<ui::Choice> choices; juce::OwnedArray<ui::Toggle> toggles;
    juce::OwnedArray<ui::Knob> bandKnobs[firewall::kMbBands], crossKnobs; int shownBands = 0, shownStyle = -1;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FireWallEditor)
};
