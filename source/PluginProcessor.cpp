#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cmath>

namespace
{
    using BoolParam   = juce::AudioParameterBool;
    using FloatParam  = juce::AudioParameterFloat;
    using ChoiceParam = juce::AudioParameterChoice;
    using RangeF      = juce::NormalisableRange<float>;
    using IirCoeffsF  = juce::dsp::IIR::Coefficients<float>;

    float parsePresetLufsFallback (const juce::String& presetName, float fallbackDb)
    {
        const int openParen = presetName.lastIndexOfChar ('(');
        const int unitPos = presetName.indexOfIgnoreCase (openParen >= 0 ? openParen : 0, "lufs");
        if (openParen >= 0 && unitPos > openParen)
            return presetName.substring (openParen + 1, unitPos).trim().getFloatValue();
        if (presetName.containsIgnoreCase ("-12db"))
            return -12.0f;
        return fallbackDb;
    }
}

PluginProcessor::PluginProcessor()
    : AudioProcessor (BusesProperties()
        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout()),
      registration (groupManager->registerInstance())
{
    groupIndex.store (registration.groupIndex);
    pitchBuffer.fill (0.0f);
}

PluginProcessor::~PluginProcessor()
{
    groupManager->unregisterInstance (registration.instanceId);
}

float PluginProcessor::readParam (const juce::String& id, float fallback) const noexcept
{
    if (auto* p = apvts.getRawParameterValue (id))
        return p->load();
    return fallback;
}

float PluginProcessor::getSpeedTauSeconds() const noexcept
{
    switch (gainSpeedMode.load())
    {
        case SpeedSlow: return 0.35f;
        case SpeedFast: return 0.04f;
        default:        return 0.14f;
    }
}

float PluginProcessor::getIntensityQ() const noexcept
{
    switch (hpfIntensity.load())
    {
        case IntensityGentle: return 0.577f;
        case IntensityStrict: return 0.92f;
        default:              return 0.7071f;
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back (std::make_unique<BoolParam> ("autoHpfEnable", "Auto HPF", true));
    params.push_back (std::make_unique<FloatParam> ("hpfCutoffHz", "HPF Cutoff",
        RangeF (20.0f, 500.0f, 0.1f, 0.5f), 30.0f));
    params.push_back (std::make_unique<ChoiceParam> ("hpfSlope", "HPF Slope",
        juce::StringArray { "6 dB/oct", "12 dB/oct", "24 dB/oct", "Brickwall" }, 2));
    params.push_back (std::make_unique<ChoiceParam> ("hpfIntensity", "HPF Intensity",
        juce::StringArray { "Gentle", "Moderate", "Strict" }, 1));
    params.push_back (std::make_unique<ChoiceParam> ("gainSpeed", "Gain Speed",
        juce::StringArray { "Slow", "Med", "Fast" }, 1));
    params.push_back (std::make_unique<ChoiceParam> ("chainRole", "Chain Role",
        juce::StringArray { "Standard", "Master", "Monitor" }, 0));
    params.push_back (std::make_unique<BoolParam> ("lockSettings", "Lock Settings", false));

    return { params.begin(), params.end() };
}

bool PluginProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getChannelSet (true, 0);
    const auto out = layouts.getChannelSet (false, 0);
    return (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo())
        && out == juce::AudioChannelSet::stereo();
}

void PluginProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    kWeightedBuffer.setSize (2, samplesPerBlock, false, false, true);

    juce::dsp::ProcessSpec monoSpec { currentSampleRate, static_cast<juce::uint32> (samplesPerBlock), 1 };

    auto shelfCoeffs = IirCoeffsF::makeHighShelf (
        float (currentSampleRate), 1681.97f, 0.7071f, juce::Decibels::decibelsToGain (4.0f));
    auto hpCoeffs = IirCoeffsF::makeHighPass (float (currentSampleRate), 38.13f, 0.5003f);

    kShelfL.prepare (monoSpec);
    kShelfR.prepare (monoSpec);
    kHighPassL.prepare (monoSpec);
    kHighPassR.prepare (monoSpec);
    *kShelfL.coefficients = *shelfCoeffs;
    *kShelfR.coefficients = *shelfCoeffs;
    *kHighPassL.coefficients = *hpCoeffs;
    *kHighPassR.coefficients = *hpCoeffs;

    const float q = getIntensityQ();
    for (auto* f : { &hpfL1, &hpfL2, &hpfL3, &hpfL4, &hpfR1, &hpfR2, &hpfR3, &hpfR4 })
    {
        f->prepare (monoSpec);
        f->setType (juce::dsp::StateVariableTPTFilterType::highpass);
        f->setResonance (q);
    }

    for (auto* f : { &lpfL1, &lpfL2, &lpfL3, &lpfL4, &lpfR1, &lpfR2, &lpfR3, &lpfR4 })
    {
        f->prepare (monoSpec);
        f->setType (juce::dsp::StateVariableTPTFilterType::lowpass);
        f->setResonance (0.7071f);
    }

    gainSmoothed.reset (currentSampleRate, getSpeedTauSeconds());
    guardGainSmoothed.reset (currentSampleRate, getSpeedTauSeconds());

    const float initGain = juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 12.0f, appliedGainDb.load()));
    gainSmoothed.setCurrentAndTargetValue (initGain);
    guardGainSmoothed.setCurrentAndTargetValue (1.0f);

    const size_t ringLen = static_cast<size_t> (currentSampleRate * 10.0);
    rollingEnergyRing.assign (juce::jmax<size_t> (44100, ringLen), 0.0f);
    rollingWritePos = 0;
    rollingSum10s = 0.0;
    rollingSum3s = 0.0;

    analysisEnergy = 0.0;
    analysisSamples = 0;
    gatedEnergy = 0.0;
    gatedSamples = 0;
    lowestStableF0 = 0.0f;
    resetHeldMeters();
}

void PluginProcessor::releaseResources() {}

void PluginProcessor::resetHeldMeters() noexcept
{
    heldPeakDb.store (-100.0f);
    heldRmsDb.store (-100.0f);
    heldLufsDb.store (-100.0f);
}

void PluginProcessor::applyPendingGlobalAutoHpf()
{
    if (groupManager == nullptr)
        return;

    float outHz = 30.0f;
    int outSlope = 2;
    if (groupManager->consumeGlobalAutoHpf (registration.instanceId, groupIndex.load(), hpfLocked.load(), outHz, outSlope))
    {
        if (auto* pEn = apvts.getParameter ("autoHpfEnable"))
            pEn->setValueNotifyingHost (1.0f);
        if (auto* pHz = apvts.getParameter ("hpfCutoffHz"))
            pHz->setValueNotifyingHost (pHz->convertTo0to1 (outHz));
        if (auto* pSl = apvts.getParameter ("hpfSlope"))
            pSl->setValueNotifyingHost (pSl->convertTo0to1 (float (juce::jlimit (0, 3, outSlope))));
    }
}

void PluginProcessor::setSelectedPresetName (const juce::String& name)
{
    const juce::ScopedLock sl (presetNameLock);
    if (name.trim().isNotEmpty())
        selectedPresetName = name.trim();
}

juce::String PluginProcessor::getSelectedPresetName() const
{
    const juce::ScopedLock sl (presetNameLock);
    return selectedPresetName;
}

void PluginProcessor::applyLevelPlanePresetDelta (float newPlaneDb, const juce::String& presetName, float explicitGainDb, bool useExplicitGain)
{
    auto& grp = groupManager->getGroup (groupIndex.load());
    const float oldPlaneDb = grp.targetLUFS.load();
    const float deltaDb = newPlaneDb - oldPlaneDb;

    grp.targetLUFS.store (juce::jlimit (-60.0f, 0.0f, newPlaneDb));

    const float updatedGainDb = useExplicitGain
        ? juce::jlimit (-24.0f, 12.0f, explicitGainDb)
        : juce::jlimit (-24.0f, 12.0f, appliedGainDb.load() + deltaDb);

    appliedGainDb.store (updatedGainDb);
    pendingGainDeltaDb.store (updatedGainDb);
    hasPendingGainDelta.store (true);

    if (presetName.trim().isNotEmpty())
        setSelectedPresetName (presetName);

    needsReanalysis.store (true);
    hasCompletedAnalysis.store (false);
}

void PluginProcessor::commitTargetsAndStopListening (bool groupOnly)
{
    singleChannelListening.store (false);
    if (groupOnly)
        groupManager->setGroupListening (groupIndex.load(), false);
    else
        groupManager->stopAllListening();

    auto& grp = groupManager->getGroup (groupIndex.load());
    const float target = grp.targetLUFS.load();
    const float curLufs = lufsDb.load();
    if (curLufs > -65.0f)
    {
        const float neededDb = juce::jlimit (-24.0f, 12.0f, appliedGainDb.load() + (target - curLufs));
        appliedGainDb.store (neededDb);
        pendingGainDeltaDb.store (neededDb);
        hasPendingGainDelta.store (true);
    }
    needsReanalysis.store (false);
    hasCompletedAnalysis.store (true);
}

void PluginProcessor::setGroupIndex (int index)
{
    groupManager->setInstanceGroup (registration.instanceId, index);
    groupIndex.store (groupManager->getInstanceGroup (registration.instanceId));
}

void PluginProcessor::setChainRole (int role)
{
    const int clamped = juce::jlimit (int (GroupManager::RoleStandard), int (GroupManager::RoleMonitor), role);
    chainRole.store (clamped);
    groupManager->setInstanceRole (registration.instanceId, clamped);
    if (auto* p = apvts.getParameter ("chainRole"))
        p->setValueNotifyingHost (p->convertTo0to1 (float (clamped)));
}

void PluginProcessor::setGainSpeedMode (int mode)
{
    const int clamped = juce::jlimit (int (SpeedSlow), int (SpeedFast), mode);
    gainSpeedMode.store (clamped);
    if (auto* p = apvts.getParameter ("gainSpeed"))
        p->setValueNotifyingHost (p->convertTo0to1 (float (clamped)));
    gainSmoothed.reset (currentSampleRate, getSpeedTauSeconds());
    guardGainSmoothed.reset (currentSampleRate, getSpeedTauSeconds());
}

void PluginProcessor::setHpfIntensity (int mode)
{
    const int clamped = juce::jlimit (int (IntensityGentle), int (IntensityStrict), mode);
    hpfIntensity.store (clamped);
    if (auto* p = apvts.getParameter ("hpfIntensity"))
        p->setValueNotifyingHost (p->convertTo0to1 (float (clamped)));
}

void PluginProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();
    if (numSamples <= 0 || numChannels <= 0)
        return;
    if (numChannels == 1)
        buffer.copyFrom (1, 0, buffer, 0, 0, numSamples);

    auto& grp = groupManager->getGroup (groupIndex.load());
    const int role = chainRole.load();
    const bool isMaster = (role == GroupManager::RoleMaster) || (grp.masterInstanceId.load() == registration.instanceId);
    const bool isMonitor = (role == GroupManager::RoleMonitor) || (grp.monitorInstanceId.load() == registration.instanceId && ! isMaster);
    const bool settingsLocked = readParam ("lockSettings", 0.0f) > 0.5f;

    if (hasPendingGainDelta.exchange (false))
        gainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 12.0f, pendingGainDeltaDb.load())));

    const bool hpfOn = readParam ("autoHpfEnable", 1.0f) > 0.5f;
    float hpfHz = readParam ("hpfCutoffHz", 30.0f);
    int hpfSlope = juce::jlimit (0, 3, int (std::round (readParam ("hpfSlope", 2.0f))));

    if (isMaster && ! settingsLocked)
    {
        grp.masterHpfHz.store (hpfHz);
        grp.masterHpfSlope.store (hpfSlope);
        grp.masterHpfIntensity.store (hpfIntensity.load());
    }
    else if (isMonitor && ! hpfLocked.load() && std::abs (hpfHz - 30.0f) < 0.05f)
    {
        // Monitor respects its own adjusted cutoff once moved; only mirrors master before custom adjustment
        hpfSlope = grp.masterHpfSlope.load();
    }

    const float q = getIntensityQ();
    for (auto* f : { &hpfL1, &hpfL2, &hpfL3, &hpfL4, &hpfR1, &hpfR2, &hpfR3, &hpfR4 })
    {
        f->setCutoffFrequency (hpfOn ? hpfHz : 20.0f);
        f->setResonance (q);
    }

    const bool lpfOn = isMonitor && monitorLpfEnabled.load();
    const float lpfHz = monitorLpfCutoffHz.load();
    const int lpfSlope = monitorLpfSlope.load();
    for (auto* f : { &lpfL1, &lpfL2, &lpfL3, &lpfL4, &lpfR1, &lpfR2, &lpfR3, &lpfR4 })
    {
        f->setCutoffFrequency (lpfHz);
        f->setResonance (0.7071f);
    }

    const bool listening = ! settingsLocked && (grp.isListening.load() || singleChannelListening.load());
    if (listening && ! wasListening)
    {
        analysisEnergy = 0.0;
        analysisSamples = 0;
        gatedEnergy = 0.0;
        gatedSamples = 0;
        lowestStableF0 = 0.0f;
        resetHeldMeters();
    }

    // K-weighting and rolling energy (lock-free, zero allocations)
    kWeightedBuffer.copyFrom (0, 0, buffer, 0, 0, numSamples);
    kWeightedBuffer.copyFrom (1, 0, buffer, 1, 0, numSamples);
    juce::dsp::AudioBlock<float> kwL (kWeightedBuffer.getArrayOfWritePointers(), 1, static_cast<size_t> (numSamples));
    juce::dsp::AudioBlock<float> kwR (kWeightedBuffer.getArrayOfWritePointers() + 1, 1, static_cast<size_t> (numSamples));
    juce::dsp::ProcessContextReplacing<float> ctxKwL (kwL);
    juce::dsp::ProcessContextReplacing<float> ctxKwR (kwR);
    kShelfL.process (ctxKwL);
    kHighPassL.process (ctxKwL);
    kShelfR.process (ctxKwR);
    kHighPassR.process (ctxKwR);

    const size_t ringSize = rollingEnergyRing.size();
    const size_t samples3s = static_cast<size_t> (currentSampleRate * 3.0);
    double blockMeanSq = 0.0;

    for (int i = 0; i < numSamples; ++i)
    {
        const float l = kWeightedBuffer.getSample (0, i);
        const float r = kWeightedBuffer.getSample (1, i);
        const float meanSq = 0.5f * (l * l + r * r);
        blockMeanSq += double (meanSq);

        if (listening)
        {
            analysisEnergy += double (meanSq);
            ++analysisSamples;
        }
        if (ringSize > 0)
        {
            const float oldest10s = rollingEnergyRing[rollingWritePos];
            const size_t idx3s = (rollingWritePos + ringSize - juce::jmin (ringSize - 1, samples3s)) % ringSize;
            const float oldest3s = rollingEnergyRing[idx3s];
            rollingSum10s = std::max (0.0, rollingSum10s - double (oldest10s) + double (meanSq));
            rollingSum3s  = std::max (0.0, rollingSum3s  - double (oldest3s)  + double (meanSq));
            rollingEnergyRing[rollingWritePos] = meanSq;
            rollingWritePos = (rollingWritePos + 1) % ringSize;
        }
    }

    const float blockLufs = dbFromLinear (float (std::sqrt (blockMeanSq / double (numSamples)))) - 0.691f;
    if (blockLufs > -70.0f)
    {
        gatedEnergy += blockMeanSq;
        gatedSamples += static_cast<uint64_t> (numSamples);
    }

    // Apply HPF and independent Monitor LPF
    juce::dsp::AudioBlock<float> leftBlock (buffer.getArrayOfWritePointers(), 1, static_cast<size_t> (numSamples));
    juce::dsp::AudioBlock<float> rightBlock (buffer.getArrayOfWritePointers() + 1, 1, static_cast<size_t> (numSamples));
    juce::dsp::ProcessContextReplacing<float> leftCtx (leftBlock);
    juce::dsp::ProcessContextReplacing<float> rightCtx (rightBlock);

    if (hpfOn)
    {
        hpfL1.process (leftCtx);
        hpfR1.process (rightCtx);
        if (hpfSlope >= 1) { hpfL2.process (leftCtx); hpfR2.process (rightCtx); }
        if (hpfSlope >= 2) { hpfL3.process (leftCtx); hpfR3.process (rightCtx); }
        if (hpfSlope >= 3) { hpfL4.process (leftCtx); hpfR4.process (rightCtx); }
    }

    if (lpfOn)
    {
        lpfL1.process (leftCtx);
        lpfR1.process (rightCtx);
        if (lpfSlope >= 1) { lpfL2.process (leftCtx); lpfR2.process (rightCtx); }
        if (lpfSlope >= 2) { lpfL3.process (leftCtx); lpfR3.process (rightCtx); }
        if (lpfSlope >= 3) { lpfL4.process (leftCtx); lpfR4.process (rightCtx); }
    }

    // Auto-gain speed smoothing in Continuous / Locked modes
    const float targetLufs = isMonitor ? grp.masterOutputLufs.load() : grp.targetLUFS.load();
    const int satMode = settingsLocked ? GroupManager::SatLocked : grp.satelliteMode.load();
    const float tau = getSpeedTauSeconds();
    const float coeff = 1.0f - std::exp (-float (numSamples) / float (currentSampleRate * tau));

    if (! settingsLocked && satMode == GroupManager::SatContinuous && samples3s > 0 && rollingSum3s > 1e-8)
    {
        const float shortEst = dbFromLinear (float (std::sqrt (rollingSum3s / double (samples3s)))) - 0.691f;
        if (shortEst > -65.0f)
        {
            const float neededDb = juce::jlimit (-24.0f, 12.0f, targetLufs - shortEst);
            const float curDb = appliedGainDb.load();
            const float nextDb = curDb + coeff * (neededDb - curDb);
            appliedGainDb.store (nextDb);
            gainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (nextDb));
        }
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const float g = gainSmoothed.getNextValue();
        buffer.setSample (0, i, buffer.getSample (0, i) * g);
        buffer.setSample (1, i, buffer.getSample (1, i) * g);
    }

    // Output metering & monitor ceiling guard
    double outSq = 0.0;
    float maxPeak = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        const float l = buffer.getSample (0, i);
        const float r = buffer.getSample (1, i);
        outSq += 0.5 * (double (l) * double (l) + double (r) * double (r));
        maxPeak = juce::jmax (maxPeak, std::max (std::abs (l), std::abs (r)));
    }

    const float outRms = float (std::sqrt (outSq / double (numSamples)));
    const float curRmsDb = dbFromLinear (outRms);
    const float curPeakDb = dbFromLinear (maxPeak);
    const float curLufsDb = curRmsDb - 0.691f;

    float guardTargetLinear = 1.0f;
    if (curLufsDb > targetLufs && curLufsDb > -60.0f)
        guardTargetLinear = juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 0.0f, targetLufs - curLufsDb));
    guardGainSmoothed.setTargetValue (guardTargetLinear);

    const float ceilingLinear = juce::Decibels::decibelsToGain (-0.1f);
    outSq = 0.0;
    maxPeak = 0.0f;
    for (int i = 0; i < numSamples; ++i)
    {
        const float gg = guardGainSmoothed.getNextValue();
        float l = juce::jlimit (-ceilingLinear, ceilingLinear, buffer.getSample (0, i) * gg);
        float r = juce::jlimit (-ceilingLinear, ceilingLinear, buffer.getSample (1, i) * gg);
        buffer.setSample (0, i, l);
        buffer.setSample (1, i, r);
        outSq += 0.5 * (double (l) * double (l) + double (r) * double (r));
        maxPeak = juce::jmax (maxPeak, std::max (std::abs (l), std::abs (r)));
    }

    const float finalRmsDb = dbFromLinear (float (std::sqrt (outSq / double (numSamples))));
    const float finalPeakDb = dbFromLinear (maxPeak);
    const float finalLufsDb = finalRmsDb - 0.691f;

    if (isMaster)
        grp.masterOutputLufs.store (finalLufsDb);

    // Zero offscreen UI cost when editor is not visible
    if (editorVisible.load())
    {
        rmsDb.store (finalRmsDb);
        peakDb.store (finalPeakDb);
        lufsDb.store (finalLufsDb);

        const double mean3s  = rollingSum3s  / double (juce::jmax<size_t> (1, samples3s));
        const double mean10s = rollingSum10s / double (juce::jmax<size_t> (1, ringSize));
        shortWindowDb.store (mean3s > 1e-12 ? (dbFromLinear (float (std::sqrt (mean3s))) - 0.691f) : finalLufsDb);
        integratedWindowDb.store (gatedSamples > 0
            ? (dbFromLinear (float (std::sqrt (gatedEnergy / double (gatedSamples)))) - 0.691f)
            : (mean10s > 1e-12 ? (dbFromLinear (float (std::sqrt (mean10s))) - 0.691f) : finalLufsDb));
        longWindowDb.store (analysisSamples > 0
            ? (dbFromLinear (float (std::sqrt (analysisEnergy / double (analysisSamples)))) - 0.691f)
            : finalLufsDb);

        heldPeakDb.store (juce::jmax (heldPeakDb.load() - 0.15f, finalPeakDb));
        heldRmsDb.store  (juce::jmax (heldRmsDb.load()  - 0.15f, finalRmsDb));
        heldLufsDb.store (juce::jmax (heldLufsDb.load() - 0.15f, finalLufsDb));
    }

    if (! listening && wasListening)
        finishAnalysis();
    wasListening = listening;
}

void PluginProcessor::finishAnalysis()
{
    const auto& grp = groupManager->getGroup (groupIndex.load());
    const int mode = grp.lufsMode.load();
    const float target = grp.targetLUFS.load();

    double meanSq = 0.0;
    if (mode == GroupManager::ShortTerm)
        meanSq = rollingSum3s / double (juce::jmax (1.0, currentSampleRate * 3.0));
    else if (mode == GroupManager::Integrated && gatedSamples > 0)
        meanSq = gatedEnergy / double (gatedSamples);
    else if (analysisSamples > 0)
        meanSq = analysisEnergy / double (analysisSamples);

    if (meanSq > 1e-12)
    {
        const float measuredLufs = dbFromLinear (float (std::sqrt (meanSq))) - 0.691f;
        const float neededDb = juce::jlimit (-24.0f, 12.0f, target - measuredLufs);
        appliedGainDb.store (neededDb);
        gainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (neededDb));
    }

    analysisEnergy = 0.0;
    analysisSamples = 0;
    needsReanalysis.store (false);
    hasCompletedAnalysis.store (true);
}

float PluginProcessor::dbFromLinear (float value) noexcept
{
    return juce::Decibels::gainToDecibels (juce::jmax (value, 1e-7f));
}

void PluginProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
    {
        auto& grp = groupManager->getGroup (groupIndex.load());
        xml->setAttribute ("groupIndex", groupIndex.load());
        xml->setAttribute ("chainRole", chainRole.load());
        xml->setAttribute ("gainSpeedMode", gainSpeedMode.load());
        xml->setAttribute ("hpfIntensity", hpfIntensity.load());
        xml->setAttribute ("targetUnitMode", targetUnitMode.load());
        xml->setAttribute ("hpfLocked", hpfLocked.load() ? 1 : 0);
        xml->setAttribute ("monitorLpfEnabled", monitorLpfEnabled.load() ? 1 : 0);
        xml->setAttribute ("monitorLpfCutoffHz", (double) monitorLpfCutoffHz.load());
        xml->setAttribute ("monitorLpfSlope", monitorLpfSlope.load());
        xml->setAttribute ("selectedPresetName", getSelectedPresetName());
        xml->setAttribute ("targetLUFS", (double) grp.targetLUFS.load());
        xml->setAttribute ("appliedGainDb", (double) appliedGainDb.load());
        copyXmlToBinary (*xml, destData);
    }
}

void PluginProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));

            const int restoredGroup = xml->getIntAttribute ("groupIndex", GroupManager::noGroupIndex);
            setGroupIndex (restoredGroup);

            const int restoredRole = xml->getIntAttribute ("chainRole", GroupManager::RoleStandard);
            setChainRole (restoredRole);

            gainSpeedMode.store (juce::jlimit (0, 2, xml->getIntAttribute ("gainSpeedMode", SpeedMed)));
            hpfIntensity.store (juce::jlimit (0, 2, xml->getIntAttribute ("hpfIntensity", IntensityModerate)));
            targetUnitMode.store (juce::jlimit (0, 2, xml->getIntAttribute ("targetUnitMode", UnitLufs)));
            hpfLocked.store (xml->getBoolAttribute ("hpfLocked", false));
            monitorLpfEnabled.store (xml->getBoolAttribute ("monitorLpfEnabled", false));
            monitorLpfCutoffHz.store (juce::jlimit (500.0f, 20000.0f, (float) xml->getDoubleAttribute ("monitorLpfCutoffHz", 18000.0)));
            monitorLpfSlope.store (juce::jlimit (0, 3, xml->getIntAttribute ("monitorLpfSlope", 2)));

            const juce::String restoredPreset = xml->getStringAttribute ("selectedPresetName", "Init Safe -12db");
            setSelectedPresetName (restoredPreset);

            auto& grp = groupManager->getGroup (groupIndex.load());
            const float savedTarget = (float) xml->getDoubleAttribute (
                "targetLUFS", parsePresetLufsFallback (restoredPreset, -12.0f));
            grp.targetLUFS.store (juce::jlimit (-60.0f, 0.0f, savedTarget));

            const float restoredGain = juce::jlimit (-24.0f, 12.0f, (float) xml->getDoubleAttribute ("appliedGainDb", 0.0));
            appliedGainDb.store (restoredGain);
            pendingGainDeltaDb.store (0.0f);
            hasPendingGainDelta.store (false);

            const float gainLinear = juce::Decibels::decibelsToGain (restoredGain);
            gainSmoothed.setCurrentAndTargetValue (gainLinear);
            guardGainSmoothed.setCurrentAndTargetValue (1.0f);

            std::fill (rollingEnergyRing.begin(), rollingEnergyRing.end(), 0.0f);
            rollingWritePos = 0;
            rollingSum10s = 0.0;
            rollingSum3s = 0.0;
            analysisEnergy = 0.0;
            analysisSamples = 0;
            gatedEnergy = 0.0;
            gatedSamples = 0;
            resetHeldMeters();
        }
    }
}

juce::AudioProcessorEditor* PluginProcessor::createEditor()
{
    return new PluginEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PluginProcessor();
}
