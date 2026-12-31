#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"

class TempoSyncEditor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit TempoSyncEditor(TempoSyncProcessor&);
    ~TempoSyncEditor() override = default;
    void paint(juce::Graphics&) override;
    void resized() override;
private:
    TempoSyncProcessor& processor;
    using ComboAttachment=juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using SliderAttachment=juce::AudioProcessorValueTreeState::SliderAttachment;
    std::array<juce::ComboBox,5> combos;
    std::array<juce::Label,5> comboLabels;
    std::array<juce::Slider,4> sliders;
    std::array<juce::Label,4> sliderLabels;
    std::array<std::unique_ptr<ComboAttachment>,5> comboAttachments;
    std::array<std::unique_ptr<SliderAttachment>,4> sliderAttachments;
    void timerCallback() override { repaint(); }
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TempoSyncEditor)
};
