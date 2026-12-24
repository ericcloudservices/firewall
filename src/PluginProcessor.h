#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "dsp/Engine.h"

class FireWallProcessor : public juce::AudioProcessor, private juce::AsyncUpdater
{
public:
    FireWallProcessor();
    ~FireWallProcessor() override { cancelPendingUpdate(); }

    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    using juce::AudioProcessor::processBlock; using juce::AudioProcessor::processBlockBypassed;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter ("bypass"); }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "FireWall"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    static const juce::StringArray& presetNames();
    void loadPreset (int);

    juce::AudioProcessorValueTreeState apvts;
    firewall::Engine engine;

    // Display history: audio thread writes, editor reads.
    struct Fifo
    {
        juce::AbstractFifo fifo { 4096 }; std::array<firewall::Frame, 4096> data {};
        void push (firewall::Frame f) { const auto s = fifo.write (1); if (s.blockSize1 > 0) data[(size_t) s.startIndex1] = f; else if (s.blockSize2 > 0) data[(size_t) s.startIndex2] = f; }
    } frames;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    firewall::Settings read (bool forceBypass) const;
    void run (juce::AudioBuffer<float>&, bool forceBypass);
    void handleAsyncUpdate() override;
    float value (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    std::atomic<int> latency { 0 };
    firewall::Frame pending { 0, 0, 0 }; int pendingCount = 0, frameLength = 256;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FireWallProcessor)
};
