#pragma once
#include <JuceHeader.h>
#include "TempoCore.h"

class TempoSyncProcessor final : public juce::AudioProcessor {
public:
    enum Status { learning, masterReady, followerReady, hostReady, noReference, groupBusy, sidechainReady, noHost };
    TempoSyncProcessor();
    ~TempoSyncProcessor() override;
    void prepareToPlay(double, int) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Tempo.Sync"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return .16; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    juce::AudioProcessorValueTreeState state;
    std::atomic<float> referenceBpm{0}, inputBpm{0}, lastShiftMs{0}, phaseErrorMs{0}, confidence{0};
    std::atomic<int> status{learning};
private:
    static juce::AudioProcessorValueTreeState::ParameterLayout makeParameters();
    std::atomic<float> *mode{}, *quality{}, *group{}, *source{}, *strength{}, *tolerance{}, *smooth{}, *sensitivity{}, *division{};
    temposync::OnsetDetector mainDetector, sideDetector;
    temposync::BeatTracker mainTracker, sideTracker;
    temposync::DelayAligner delay;
    double rate = 48000, localFrame = 0, expectedFrame = 0;
    bool haveFrame = false, previousHostClock = false;
    int ownedGroup = -1, previousMode = -1, previousGroup = -1, previousSource = -1;
    float shift = 0;
    double lastEvent = -1e12;
    uintptr_t ownerID() const { return reinterpret_cast<uintptr_t>(this); }
    void releaseGroup();
    void clearHistory();
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TempoSyncProcessor)
};
