#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include <memory>

class PluginEditor final : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit PluginEditor (PluginProcessor& p);
    ~PluginEditor() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshGroupSelector();
    void refreshPresetSelector();
    void syncControls();
    void openSettingsPopup();
    void openPresetManagerPopup();
    void openGroupManagerPopup();

    PluginProcessor& processor;

    juce::ComboBox groupSelector;
    juce::ComboBox presetSelector;
    juce::TextButton presetsBtn { "PRESETS" };
    juce::TextButton settingsBtn { "SETTINGS" };

    juce::TextButton analyzeBtn { "ANALYZE" };
    juce::TextButton analyzeGroupBtn { "ANALYZE GROUP" };
    juce::TextButton analyzeAllBtn { "ANALYZE ALL" };
    juce::TextButton setTargetsBtn { "SET TARGETS" };
    juce::TextButton lockBtn { "LOCK" };
    juce::TextButton lockGroupBtn { "LOCK GROUP" };
    juce::TextButton lockAllBtn { "LOCK ALL" };

    juce::TextButton speedSlowBtn { "SLOW" };
    juce::TextButton speedMedBtn  { "MED" };
    juce::TextButton speedFastBtn { "FAST" };

    juce::TextButton meterModeBtn { "LUFS" };
    juce::ToggleButton autoHpfToggle { "AUTO HPF" };
    juce::Slider hpfCutoffKnob;

    juce::TextButton monitorContinuousBtn { "CONTINUOUS" };
    juce::TextButton monitorLockedBtn     { "LOCKED" };
    juce::TextButton monitorContAllBtn    { "CONT. ALL" };
    juce::TextButton monitorLockAllBtn    { "LOCK ALL" };

    juce::Rectangle<int> shortNumBounds;
    juce::Rectangle<int> integratedNumBounds;
    juce::Rectangle<int> longNumBounds;
    juce::Rectangle<int> meterBounds;
    juce::Rectangle<int> hpfBoxBounds;

    using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAtt = juce::AudioProcessorValueTreeState::ButtonAttachment;
    std::unique_ptr<SliderAtt> hpfCutoffAtt;
    std::unique_ptr<ButtonAtt> autoHpfAtt;

    int meterMode = 1; // 0 = dB Peak, 1 = LUFS, 2 = RMS
    float cachedShortDb = -100.0f;
    float cachedIntegratedDb = -100.0f;
    float cachedLongDb = -100.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginEditor)
};
