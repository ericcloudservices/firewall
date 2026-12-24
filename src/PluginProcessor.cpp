#include "PluginProcessor.h"
#include "PluginEditor.h"
using namespace juce;

AudioProcessorValueTreeState::ParameterLayout FireWallProcessor::layout()
{
    AudioProcessorValueTreeState::ParameterLayout l;
    const auto add = [&l] (const String& id, const String& name, float lo, float hi, float def, const String& unit, int decimals, float centre = 0)
    {
        NormalisableRange<float> r (lo, hi); if (centre > 0) r.setSkewForCentre (centre);
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def, AudioParameterFloatAttributes().withLabel (unit)
            .withStringFromValueFunction ([decimals, unit] (float v, int)
            {
                if (unit == "Hz" && v >= 1000) return String (v / 1000, 2) + " kHz";
                return (decimals == 0 ? String (roundToInt (v)) : String (v, decimals)) + (unit.isEmpty() ? "" : " " + unit);
            })
            .withValueFromStringFunction ([] (const String& s) { return s.getFloatValue() * (s.containsIgnoreCase ("k") ? 1000.0f : 1.0f); })));
    };
    const auto flag = [&l] (const String& id, const String& name, bool def) { l.add (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def)); };
    const auto pick = [&l] (const String& id, const String& name, StringArray c, int def) { l.add (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, c, def)); };

    StringArray styles; for (auto& s : firewall::kStyles) styles.add (s.name);
    add ("gain", "Gain", 0, 30, 0, "dB", 1, 9);
    add ("ceiling", "Output Ceiling", -24, 0, -1, "dB", 2);
    pick ("style", "Style", styles, 0);
    add ("lookahead", "Lookahead", 0.1f, 5, 1.5f, "ms", 2, 1.2f);
    add ("attack", "Attack", 1, 2000, 120, "ms", 0, 120);
    add ("release", "Release", 10, 2000, 250, "ms", 0, 250);
    add ("linkT", "Link Transients", 0, 100, 75, "%", 0);
    add ("linkR", "Link Release", 0, 100, 100, "%", 0);
    pick ("os", "Oversampling", { "Off", "2x", "4x", "8x", "16x", "32x" }, 2);
    flag ("tp", "True Peak Limiting", true);
    flag ("unity", "Unity Gain", false);
    flag ("audition", "Audition Limiting", false);
    flag ("dc", "DC Filter", false);
    pick ("dither", "Dither", { "Off", "24 bit", "20 bit", "18 bit", "16 bit" }, 0);
    pick ("shape", "Noise Shaping", { "None", "Light", "Strong" }, 1);
    flag ("bypass", "Bypass", false);

    flag ("mbOn", "Multiband", false);
    pick ("mbBands", "Bands", { "2", "3", "4", "5" }, 2);
    add ("mbLink", "Band Link", 0, 100, 0, "%", 0);
    add ("mbLook", "Band Lookahead", 0.5f, 5, 3, "ms", 2);
    const float x[] = { 100, 500, 2500, 8000 };
    for (int i = 0; i < 4; ++i) add ("x" + String (i + 1), "Crossover " + String (i + 1), 30, 16000, x[i], "Hz", 0, 700);
    for (int i = 0; i < firewall::kMbBands; ++i)
    {
        const String n (i + 1);
        add ("bc" + n, "Band " + n + " Ceiling", -24, 6, -3, "dB", 1);
        add ("bg" + n, "Band " + n + " Gain", -12, 12, 0, "dB", 1);
        add ("br" + n, "Band " + n + " Release", 0.25f, 4, 1, "x", 2, 1);
    }
    flag ("impOn", "Impact", false);
    add ("impAmount", "Impact Amount", 0, 100, 60, "%", 0);
    add ("impAdapt", "Impact Adapt", 0, 100, 80, "%", 0);
    add ("impTrans", "Impact Transients", 0, 100, 30, "%", 0);
    add ("impSpeed", "Impact Speed", 0, 100, 50, "%", 0);
    add ("impClip", "Impact Clip", 0, 100, 40, "%", 0);
    return l;
}

FireWallProcessor::FireWallProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo()).withOutput ("Output", AudioChannelSet::stereo())),
      apvts (*this, nullptr, "FireWall", layout()) {}

bool FireWallProcessor::isBusesLayoutSupported (const BusesLayout& b) const
{
    const auto o = b.getMainOutputChannelSet();
    return ! o.isDisabled() && o == b.getMainInputChannelSet() && o.size() <= firewall::kMaxCh;
}

firewall::Settings FireWallProcessor::read (bool forceBypass) const
{
    firewall::Settings s;
    s.gainDb = value ("gain"); s.ceilingDb = value ("ceiling"); s.style = (int) value ("style");
    s.lookaheadMs = value ("lookahead"); s.attackMs = value ("attack"); s.releaseMs = value ("release");
    s.linkTransients = value ("linkT") * 0.01f; s.linkRelease = value ("linkR") * 0.01f;
    s.oversampling = (int) value ("os"); s.truePeak = value ("tp") > 0.5f; s.unityGain = value ("unity") > 0.5f;
    s.audition = value ("audition") > 0.5f; s.dcFilter = value ("dc") > 0.5f; s.bypass = forceBypass || value ("bypass") > 0.5f;
    const int bits[] = { 0, 24, 20, 18, 16 }; s.ditherBits = bits[(int) value ("dither")]; s.noiseShaping = (int) value ("shape");
    s.mbOn = value ("mbOn") > 0.5f; s.mbBands = 2 + (int) value ("mbBands"); s.mbLink = value ("mbLink") * 0.01f; s.mbLookaheadMs = value ("mbLook");
    static const char* xs[] = { "x1", "x2", "x3", "x4" }; static const char* bc[] = { "bc1", "bc2", "bc3", "bc4", "bc5" };
    static const char* bg[] = { "bg1", "bg2", "bg3", "bg4", "bg5" }; static const char* br[] = { "br1", "br2", "br3", "br4", "br5" };
    for (size_t i = 0; i < 4; ++i) s.crossover[i] = value (xs[i]);
    for (size_t i = 0; i < 5; ++i) { s.mbCeilingDb[i] = value (bc[i]); s.mbGainDb[i] = value (bg[i]); s.mbRelease[i] = value (br[i]); }
    s.impactOn = value ("impOn") > 0.5f; s.impactAmount = value ("impAmount") * 0.01f; s.impactAdapt = value ("impAdapt") * 0.01f;
    s.impactTransients = value ("impTrans") * 0.01f; s.impactSpeed = value ("impSpeed") * 0.01f; s.impactClip = value ("impClip") * 0.01f;
    return s;
}

void FireWallProcessor::prepareToPlay (double rate, int)
{
    float w[firewall::kMaxCh] {}; const auto set = getChannelLayoutOfBus (false, 0);
    for (int c = 0; c < jmin (set.size(), firewall::kMaxCh); ++c)
    {
        const auto t = set.getTypeOfChannel (c);
        const bool lfe = t == AudioChannelSet::LFE || t == AudioChannelSet::LFE2;
        const bool side = t == AudioChannelSet::leftSurround || t == AudioChannelSet::rightSurround || t == AudioChannelSet::leftSurroundSide || t == AudioChannelSet::rightSurroundSide;
        w[c] = lfe ? 0.0f : side ? 1.41f : 1.0f;
    }
    engine.prepare (rate, jmax (1, getTotalNumOutputChannels()), w); engine.set (read (false));
    frameLength = jmax (32, (int) (rate * 0.005)); pendingCount = 0; pending = { 0, 0, 0 };
    latency = engine.latency(); setLatencySamples (latency);
}

void FireWallProcessor::reset() { engine.reset(); }
void FireWallProcessor::handleAsyncUpdate() { setLatencySamples (latency); }

void FireWallProcessor::run (AudioBuffer<float>& b, bool forceBypass)
{
    ScopedNoDenormals nd;
    if (engine.set (read (forceBypass)) && latency != engine.latency()) { latency = engine.latency(); triggerAsyncUpdate(); }
    if (b.getNumChannels() < engine.channels()) return;
    engine.process (b.getArrayOfWritePointers(), b.getNumSamples(), [this] (firewall::Frame f, int n)
    {
        pending.in = jmax (pending.in, f.in); pending.out = jmax (pending.out, f.out); pending.gr = jmax (pending.gr, f.gr);
        if ((pendingCount += n) >= frameLength) { frames.push (pending); pending = { 0, 0, 0 }; pendingCount = 0; }
    });
}
void FireWallProcessor::processBlock (AudioBuffer<float>& b, MidiBuffer&) { run (b, false); }
void FireWallProcessor::processBlockBypassed (AudioBuffer<float>& b, MidiBuffer&) { run (b, true); }

void FireWallProcessor::getStateInformation (MemoryBlock& m) { if (auto x = apvts.copyState().createXml()) copyXmlToBinary (*x, m); }
void FireWallProcessor::setStateInformation (const void* d, int n)
{
    if (auto x = getXmlFromBinary (d, n)) if (x->hasTagName (apvts.state.getType())) apvts.replaceState (ValueTree::fromXml (*x));
}

namespace
{
struct Preset { const char* name; std::vector<std::pair<const char*, float>> v; };
const std::vector<Preset>& presets()
{
    static const std::vector<Preset> p {
        { "Default", {} },
        { "Clean master", { { "style", 1 }, { "gain", 4 }, { "lookahead", 2.5f }, { "attack", 90 }, { "release", 400 }, { "os", 3 } } },
        { "Loud EDM master", { { "style", 0 }, { "gain", 8 }, { "lookahead", 1.0f }, { "attack", 160 }, { "release", 180 }, { "os", 3 } } },
        { "Very loud, keep the kick", { { "style", 5 }, { "gain", 9 }, { "lookahead", 0.8f }, { "attack", 250 }, { "release", 120 }, { "os", 3 }, { "impOn", 1 }, { "impAmount", 60 }, { "impAdapt", 80 }, { "impTrans", 40 }, { "impClip", 60 } } },
        { "Multiband master", { { "style", 4 }, { "gain", 6 }, { "os", 3 }, { "mbOn", 1 }, { "mbBands", 2 }, { "bc1", -2 }, { "bc2", -4 }, { "bc3", -6 }, { "bc4", -8 } } },
        { "Drum bus", { { "style", 2 }, { "gain", 6 }, { "lookahead", 0.5f }, { "attack", 400 }, { "release", 100 }, { "linkT", 50 } } },
        { "Bus glue", { { "style", 6 }, { "gain", 4 }, { "attack", 60 }, { "release", 300 } } },
        { "Safety net", { { "style", 7 }, { "gain", 0 }, { "ceiling", -1 }, { "lookahead", 4 }, { "release", 600 } } } };
    return p;
}
}
const StringArray& FireWallProcessor::presetNames() { static const StringArray n = [] { StringArray a; for (auto& p : presets()) a.add (p.name); return a; }(); return n; }
void FireWallProcessor::loadPreset (int i)
{
    if (! isPositiveAndBelow (i, (int) presets().size())) return;
    for (auto* q : getParameters()) if (auto* r = dynamic_cast<RangedAudioParameter*> (q))
    {
        float v = r->getDefaultValue();
        for (auto& [id, x] : presets()[(size_t) i].v) if (r->paramID == id) v = r->convertTo0to1 (x);
        r->beginChangeGesture(); r->setValueNotifyingHost (v); r->endChangeGesture();
    }
}
AudioProcessorEditor* FireWallProcessor::createEditor() { return new FireWallEditor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new FireWallProcessor(); }
