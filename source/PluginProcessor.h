#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "GroupManager.h"
#include <array>
#include <atomic>
#include <memory>
#include <vector>

class PluginProcessor final : public juce::AudioProcessor
{
public:
    enum GainSpeedMode
    {
        SpeedSlow = 0,
        SpeedMed = 1,
        SpeedFast = 2
    };

    enum HpfIntensityMode
    {
        IntensityGentle = 0,
        IntensityModerate = 1,
        IntensityStrict = 2
    };

    enum TargetUnitMode
    {
        UnitDb = 0,
        UnitRms = 1,
        UnitLufs = 2
    };

    PluginProcessor();
    ~PluginProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "SweetSpot"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void applyPendingGlobalAutoHpf();
    void applyLevelPlanePresetDelta (float newPlaneDb, const juce::String& presetName, float explicitGainDb, bool useExplicitGain);
    void commitTargetsAndStopListening (bool groupOnly = false);

    void setGroupIndex (int index);
    int getGroupIndex() const noexcept { return groupIndex.load(); }

    void setChainRole (int role);
    int getChainRole() const noexcept { return chainRole.load(); }

    void setGainSpeedMode (int mode);
    int getGainSpeedMode() const noexcept { return gainSpeedMode.load(); }

    void setHpfIntensity (int mode);
    int getHpfIntensity() const noexcept { return hpfIntensity.load(); }

    void setTargetUnitMode (int mode) noexcept { targetUnitMode.store (juce::jlimit (0, 2, mode)); }
    int getTargetUnitMode() const noexcept { return targetUnitMode.load(); }

    void setHpfLocked (bool locked) noexcept { hpfLocked.store (locked); }
    bool isHpfLocked() const noexcept { return hpfLocked.load(); }

    void setMonitorLpfEnabled (bool enabled) noexcept { monitorLpfEnabled.store (enabled); }
    bool isMonitorLpfEnabled() const noexcept { return monitorLpfEnabled.load(); }

    void setMonitorLpfCutoffHz (float hz) noexcept { monitorLpfCutoffHz.store (juce::jlimit (500.0f, 20000.0f, hz)); }
    float getMonitorLpfCutoffHz() const noexcept { return monitorLpfCutoffHz.load(); }

    void setMonitorLpfSlope (int slope) noexcept { monitorLpfSlope.store (juce::jlimit (0, 3, slope)); }
    int getMonitorLpfSlope() const noexcept { return monitorLpfSlope.load(); }

    void setSingleChannelListening (bool listening) noexcept { singleChannelListening.store (listening); }
    bool isSingleChannelListening() const noexcept { return singleChannelListening.load(); }

    void setSelectedPresetName (const juce::String& name);
    juce::String getSelectedPresetName() const;

    void setEditorVisible (bool visible) noexcept { editorVisible.store (visible); }
    bool isEditorVisible() const noexcept { return editorVisible.load(); }

    void resetHeldMeters() noexcept;
    static float dbFromLinear (float value) noexcept;

    std::shared_ptr<GroupManager> groupManager { std::make_shared<GroupManager>() };
    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float> appliedGainDb { 0.0f };
    std::atomic<float> pendingGainDeltaDb { 0.0f };
    std::atomic<bool> hasPendingGainDelta { false };
    std::atomic<bool> needsReanalysis { false };
    std::atomic<bool> hasCompletedAnalysis { false };

    std::atomic<float> peakDb { -100.0f };
    std::atomic<float> rmsDb { -100.0f };
    std::atomic<float> lufsDb { -100.0f };
    std::atomic<float> heldPeakDb { -100.0f };
    std::atomic<float> heldRmsDb { -100.0f };
    std::atomic<float> heldLufsDb { -100.0f };

    std::atomic<float> shortWindowDb { -100.0f };
    std::atomic<float> integratedWindowDb { -100.0f };
    std::atomic<float> longWindowDb { -100.0f };

private:
    void finishAnalysis();
    float readParam (const juce::String& id, float fallback) const noexcept;
    float getSpeedTauSeconds() const noexcept;
    float getIntensityQ() const noexcept;

    GroupManager::Registration registration;
    std::atomic<int> groupIndex { GroupManager::noGroupIndex };
    std::atomic<int> chainRole { GroupManager::RoleStandard };
    std::atomic<int> gainSpeedMode { SpeedMed };
    std::atomic<int> hpfIntensity { IntensityModerate };
    std::atomic<int> targetUnitMode { UnitLufs };
    std::atomic<bool> hpfLocked { false };
    std::atomic<bool> monitorLpfEnabled { false };
    std::atomic<float> monitorLpfCutoffHz { 18000.0f };
    std::atomic<int> monitorLpfSlope { 2 };
    std::atomic<bool> singleChannelListening { false };
    std::atomic<bool> editorVisible { false };

    mutable juce::CriticalSection presetNameLock;
    juce::String selectedPresetName { "Init Safe -12db" };

    double currentSampleRate = 44100.0;
    juce::AudioBuffer<float> kWeightedBuffer;

    using SVF = juce::dsp::StateVariableTPTFilter<float>;
    using ShelfFilter = juce::dsp::IIR::Filter<float>;
    ShelfFilter kShelfL, kShelfR, kHighPassL, kHighPassR;
    SVF hpfL1, hpfL2, hpfL3, hpfL4;
    SVF hpfR1, hpfR2, hpfR3, hpfR4;
    SVF lpfL1, lpfL2, lpfL3, lpfL4;
    SVF lpfR1, lpfR2, lpfR3, lpfR4;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> gainSmoothed;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> guardGainSmoothed;

    std::vector<float> rollingEnergyRing;
    size_t rollingWritePos = 0;
    double rollingSum10s = 0.0;
    double rollingSum3s = 0.0;

    double analysisEnergy = 0.0;
    uint64_t analysisSamples = 0;
    double gatedEnergy = 0.0;
    uint64_t gatedSamples = 0;
    float lowestStableF0 = 0.0f;
    bool wasListening = false;

    std::array<float, 2048> pitchBuffer {};
    int pitchWritePos = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginProcessor)
};
