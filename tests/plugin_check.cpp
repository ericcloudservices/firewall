// Loads the processor the way a host does, checks it, and saves screenshots of the editor.
#include "../src/PluginEditor.h"
using namespace juce;
static int fails = 0;
static void check (bool ok, const String& s) { std::cout << (ok ? "PASS  " : "FAIL  ") << s << std::endl; fails += ! ok; }
int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui; const File dir (File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : ".")); dir.createDirectory();
    FireWallProcessor p; const double fs = 48000; p.enableAllBuses(); p.setRateAndBufferSizeDetails (fs, 256); p.prepareToPlay (fs, 256);
    Random r (1); int64 t = 0;
    const auto play = [&] (double secs)
    {
        AudioBuffer<float> b (2, 256); MidiBuffer m; float pk = 0;
        for (int k = 0; k < (int) (secs * fs / 256); ++k)
        {
            for (int i = 0; i < 256; ++i, ++t)
            {
                const double s = (double) t / fs, tb = std::fmod (s, 60.0 / 128), th = std::fmod (s + 0.234, 60.0 / 128);
                const float v = (float) (0.8 * std::exp (-tb * 9) * std::sin (6.283 * (50 * tb + 9 * (1 - std::exp (-tb * 30)))) + 0.2 * std::sin (6.283 * 110 * s) * (1 - std::exp (-tb * 12)) + 0.12 * std::sin (6.283 * 440 * s) + 0.15 * std::exp (-th * 30) * (r.nextFloat() * 2 - 1));
                b.setSample (0, i, v); b.setSample (1, i, v * 0.9f);
            }
            p.processBlock (b, m); pk = jmax (pk, b.getMagnitude (0, 256));
        }
        return pk;
    };
    const int before = p.getLatencySamples(); std::unique_ptr<AudioProcessorEditor> ed (p.createEditor()); auto* e = dynamic_cast<FireWallEditor*> (ed.get());
    const auto shot = [&] (const char* n) { e->timerCallback(); const auto img = e->createComponentSnapshot (e->getLocalBounds(), true, 2.0f); const auto f = dir.getChildFile (n); f.deleteFile(); FileOutputStream o (f); PNGImageFormat().writeImageToStream (img, o); };
    for (int i = 0; i < FireWallProcessor::presetNames().size(); ++i)
    {
        p.loadPreset (i); play (0.3); const float pk = play (1.5); const float ce = Decibels::decibelsToGain (p.apvts.getRawParameterValue ("ceiling")->load());
        check (pk > 0.1f && pk <= ce * 1.0001f, "preset \"" + FireWallProcessor::presetNames()[i] + "\" peaks at " + String (Decibels::gainToDecibels (pk), 2) + " dB");
        for (int k = 0; k < 20; ++k) e->timerCallback();
        if (i == 2) { play (5); shot ("limiter.png"); e->showPage (3); shot ("output.png"); e->showPage (0); }
        if (i == 3) { play (5); e->showPage (2); shot ("impact.png"); }
        if (i == 4) { play (5); e->showPage (1); shot ("multiband.png"); }
    }
    MemoryBlock mb; p.loadPreset (4); p.getStateInformation (mb); p.loadPreset (0); p.setStateInformation (mb.getData(), (int) mb.getSize());
    check (p.apvts.getRawParameterValue ("mbOn")->load() > 0.5f && std::abs (p.apvts.getRawParameterValue ("bc3")->load() + 6) < 0.01f, "settings survive save and reload");
    play (0.1); Timer::callAfterDelay (100, [] { MessageManager::getInstance()->stopDispatchLoop(); }); MessageManager::getInstance()->runDispatchLoop(); check (p.getLatencySamples() > before, "host is told the new latency: " + String (p.getLatencySamples()) + " samples");
    // Automate everything at random while playing.
    float worst = 0; for (int k = 0; k < 400; ++k) { auto& ps = p.getParameters(); auto* q = ps[r.nextInt (ps.size())]; if (q != p.getBypassParameter() && q->getName (32) != "Audition Limiting") q->setValueNotifyingHost (r.nextFloat()); worst = jmax (worst, play (0.02)); }
    check (std::isfinite (worst) && worst <= 1.0001f, "random automation stays finite and at or below 0 dBFS (" + String (Decibels::gainToDecibels (worst), 2) + ")");
    AudioProcessor::BusesLayout l; l.inputBuses.add (AudioChannelSet::create7point1point4()); l.outputBuses.add (AudioChannelSet::create7point1point4()); check (p.checkBusesLayoutSupported (l), "7.1.4 layout accepted");
    std::cout << fails << " failure(s)" << std::endl; return fails != 0;
}
