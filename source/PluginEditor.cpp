#include "PluginEditor.h"
#include <cmath>

namespace
{
    const juce::Colour kBgDark     { 0xff121316 };
    const juce::Colour kPanelDark  { 0xff1a1c22 };
    const juce::Colour kBorderCol  { 0xff2c303a };
    const juce::Colour kYellow     { 0xfff5c542 };
    const juce::Colour kRed        { 0xffef4444 };
    const juce::Colour kCyan      { 0xff38bdf8 };
    const juce::Colour kGreen     { 0xff22c55e };

    class SweetSpotSettingsPopup final : public juce::Component
    {
    public:
        SweetSpotSettingsPopup (PluginProcessor& proc, std::function<void()> onSync)
            : processor (proc), syncCallback (std::move (onSync))
        {
            setSize (280, 220);

            intensityBox.addItem ("Gentle", 1);
            intensityBox.addItem ("Moderate", 2);
            intensityBox.addItem ("Strict", 3);
            intensityBox.setSelectedId (processor.getHpfIntensity() + 1, juce::dontSendNotification);
            intensityBox.onChange = [this]
            {
                processor.setHpfIntensity (intensityBox.getSelectedId() - 1);
                if (syncCallback) syncCallback();
            };
            addAndMakeVisible (intensityBox);

            roleBox.addItem ("Standard", 1);
            roleBox.addItem ("Master (Top)", 2);
            roleBox.addItem ("Monitor (Bottom)", 3);
            roleBox.setSelectedId (processor.getChainRole() + 1, juce::dontSendNotification);
            roleBox.onChange = [this]
            {
                processor.setChainRole (roleBox.getSelectedId() - 1);
                if (syncCallback) syncCallback();
            };
            addAndMakeVisible (roleBox);

            hpfLockToggle.setToggleState (processor.isHpfLocked(), juce::dontSendNotification);
            hpfLockToggle.onClick = [this]
            {
                processor.setHpfLocked (hpfLockToggle.getToggleState());
                if (syncCallback) syncCallback();
            };
            addAndMakeVisible (hpfLockToggle);

            safeResetBtn.onClick = [this]
            {
                processor.applyLevelPlanePresetDelta (-12.0f, "Init Safe -12db", 0.0f, true);
                if (syncCallback) syncCallback();
            };
            addAndMakeVisible (safeResetBtn);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (kPanelDark);
            g.setColour (kBorderCol);
            g.drawRect (getLocalBounds(), 1);
            g.setColour (kYellow);
            g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
            g.drawText ("HPF & CHAIN SETTINGS", 12, 8, getWidth() - 24, 22, juce::Justification::centredLeft);
            g.setColour (juce::Colours::lightgrey);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawText ("HPF Intensity", 12, 36, 120, 16, juce::Justification::centredLeft);
            g.drawText ("Chain Role", 12, 88, 120, 16, juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            r.removeFromTop (24);
            r.removeFromTop (18);
            intensityBox.setBounds (r.removeFromTop (28));
            r.removeFromTop (24);
            roleBox.setBounds (r.removeFromTop (28));
            r.removeFromTop (12);
            hpfLockToggle.setBounds (r.removeFromTop (24));
            r.removeFromTop (8);
            safeResetBtn.setBounds (r.removeFromTop (28));
        }

    private:
        PluginProcessor& processor;
        std::function<void()> syncCallback;
        juce::ComboBox intensityBox;
        juce::ComboBox roleBox;
        juce::ToggleButton hpfLockToggle { "Lock HPF Cutoff/Slope" };
        juce::TextButton safeResetBtn { "Safe -12 dB" };
    };
}

PluginEditor::PluginEditor (PluginProcessor& p)
    : AudioProcessorEditor (&p), processor (p)
{
    setResizable (true, true);
    setResizeLimits (460, 460, 1100, 1100);
    getConstrainer()->setFixedAspectRatio (1.0);
    setSize (620, 620);

    refreshGroupSelector();
    groupSelector.onChange = [this]
    {
        const int id = groupSelector.getSelectedId();
        if (id == 9999)
        {
            openGroupManagerPopup();
            return;
        }
        if (id > 0)
        {
            processor.setGroupIndex (id - 1);
            syncControls();
        }
    };
    addAndMakeVisible (groupSelector);

    refreshPresetSelector();
    presetSelector.onChange = [this]
    {
        const int idx = presetSelector.getSelectedId() - 1;
        const auto presets = processor.groupManager->getPresets();
        if (idx >= 0 && idx < static_cast<int> (presets.size()))
        {
            const auto& pr = presets[static_cast<size_t> (idx)];
            processor.applyLevelPlanePresetDelta (pr.targetLUFS, pr.name, pr.gainDb, ! pr.isBuiltIn);
            syncControls();
        }
    };
    addAndMakeVisible (presetSelector);

    presetsBtn.onClick = [this] { openPresetManagerPopup(); };
    addAndMakeVisible (presetsBtn);

    settingsBtn.onClick = [this] { openSettingsPopup(); };
    addAndMakeVisible (settingsBtn);

    analyzeBtn.onClick = [this] { processor.setSingleChannelListening (true); syncControls(); };
    analyzeGroupBtn.onClick = [this] { processor.groupManager->setGroupListening (processor.getGroupIndex(), true); syncControls(); };
    analyzeAllBtn.onClick = [this] { processor.groupManager->triggerAnalyzeAll(); syncControls(); };
    for (auto* b : { &analyzeBtn, &analyzeGroupBtn, &analyzeAllBtn })
        addAndMakeVisible (*b);

    lockBtn.onClick = [this]
    {
        auto& grp = processor.groupManager->getGroup (processor.getGroupIndex());
        const bool next = grp.satelliteMode.load() != GroupManager::SatLocked;
        grp.satelliteMode.store (next ? GroupManager::SatLocked : GroupManager::SatContinuous);
        processor.setSingleChannelListening (false);
        syncControls();
    };
    lockGroupBtn.onClick = [this]
    {
        processor.groupManager->setGroupSatellitesMode (processor.getGroupIndex(), GroupManager::SatLocked);
        processor.groupManager->setGroupListening (processor.getGroupIndex(), false);
        syncControls();
    };
    lockAllBtn.onClick = [this]
    {
        processor.groupManager->setAllSatellitesMode (GroupManager::SatLocked);
        processor.groupManager->stopAllListening();
        syncControls();
    };
    for (auto* b : { &lockBtn, &lockGroupBtn, &lockAllBtn })
        addAndMakeVisible (*b);

    speedSlowBtn.onClick = [this] { processor.setGainSpeedMode (PluginProcessor::SpeedSlow); syncControls(); };
    speedMedBtn.onClick  = [this] { processor.setGainSpeedMode (PluginProcessor::SpeedMed);  syncControls(); };
    speedFastBtn.onClick = [this] { processor.setGainSpeedMode (PluginProcessor::SpeedFast); syncControls(); };
    for (auto* b : { &speedSlowBtn, &speedMedBtn, &speedFastBtn })
        addAndMakeVisible (*b);

    meterModeBtn.onClick = [this]
    {
        meterMode = (meterMode + 1) % 3;
        meterModeBtn.setButtonText (meterMode == 0 ? "dB PK" : (meterMode == 1 ? "LUFS" : "RMS"));
        repaint();
    };
    addAndMakeVisible (meterModeBtn);

    addAndMakeVisible (autoHpfToggle);
    autoHpfAtt = std::make_unique<ButtonAtt> (processor.apvts, "autoHpfEnable", autoHpfToggle);

    hpfCutoffKnob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    hpfCutoffKnob.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 20);
    hpfCutoffKnob.setTextValueSuffix (" Hz");
    hpfCutoffKnob.setColour (juce::Slider::rotarySliderFillColourId, kCyan);
    addAndMakeVisible (hpfCutoffKnob);
    hpfCutoffAtt = std::make_unique<SliderAtt> (processor.apvts, "hpfCutoffHz", hpfCutoffKnob);

    processor.setEditorVisible (true);
    syncControls();
    startTimerHz (20);
}

PluginEditor::~PluginEditor()
{
    stopTimer();
    processor.setEditorVisible (false);
}

void PluginEditor::refreshGroupSelector()
{
    groupSelector.clear (juce::dontSendNotification);
    const auto list = processor.groupManager->getGroupList (true);
    for (const auto& entry : list)
        groupSelector.addItem (entry.second, entry.first + 1);
    groupSelector.addSeparator();
    groupSelector.addItem ("+ Add Group...", 9999);
    groupSelector.setSelectedId (processor.getGroupIndex() + 1, juce::dontSendNotification);
}

void PluginEditor::refreshPresetSelector()
{
    presetSelector.clear (juce::dontSendNotification);
    const auto presets = processor.groupManager->getPresets();
    const juce::String activeName = processor.getSelectedPresetName();
    const float target = processor.groupManager->getGroup (processor.getGroupIndex()).targetLUFS.load();
    int selectedId = 1;

    for (int i = 0; i < static_cast<int> (presets.size()); ++i)
    {
        const auto& pr = presets[static_cast<size_t> (i)];
        const int id = i + 1;
        presetSelector.addItem (pr.name, id);
        if (pr.name.equalsIgnoreCase (activeName))
            selectedId = id;
    }

    if (! presets.empty())
        presetSelector.setSelectedId (selectedId, juce::dontSendNotification);
    presetSelector.setText (activeName + " (" + juce::String (target, 1) + ")", juce::dontSendNotification);
}

void PluginEditor::syncControls()
{
    refreshGroupSelector();
    refreshPresetSelector();

    const int speed = processor.getGainSpeedMode();
    auto styleBtn = [] (juce::TextButton& b, bool active, juce::Colour col)
    {
        b.setColour (juce::TextButton::buttonColourId, active ? col : kPanelDark);
        b.setColour (juce::TextButton::textColourOffId, active ? juce::Colours::black : juce::Colours::white);
    };

    styleBtn (speedSlowBtn, speed == PluginProcessor::SpeedSlow, kCyan);
    styleBtn (speedMedBtn,  speed == PluginProcessor::SpeedMed,  kCyan);
    styleBtn (speedFastBtn, speed == PluginProcessor::SpeedFast, kCyan);

    const auto& grp = processor.groupManager->getGroup (processor.getGroupIndex());
    const bool locked = grp.satelliteMode.load() == GroupManager::SatLocked;
    styleBtn (lockBtn,      locked, kYellow);
    styleBtn (lockGroupBtn, locked, kYellow);
    styleBtn (lockAllBtn,   locked, kYellow);

    const bool listening = grp.isListening.load() || processor.isSingleChannelListening();
    styleBtn (analyzeBtn,      listening, kGreen);
    styleBtn (analyzeGroupBtn, listening, kGreen);
    styleBtn (analyzeAllBtn,   listening, kGreen);

    repaint();
}

void PluginEditor::openSettingsPopup()
{
    auto* popup = new SweetSpotSettingsPopup (processor, [this] { syncControls(); });
    juce::CallOutBox::launchAsynchronously (std::unique_ptr<juce::Component> (popup), settingsBtn.getScreenBounds(), this);
}

void PluginEditor::openPresetManagerPopup()
{
    juce::PopupMenu menu;
    const auto presets = processor.groupManager->getPresets();
    for (int i = 0; i < static_cast<int> (presets.size()); ++i)
    {
        const auto& pr = presets[static_cast<size_t> (i)];
        menu.addItem (i + 1, pr.name + "  [" + juce::String (pr.targetLUFS, 1) + " LUFS]");
    }
    menu.addSeparator();
    menu.addItem (1000, "Save Current Target (-12 dB Safe)");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetsBtn),
        [this, presets] (int res)
        {
            if (res >= 1 && res <= static_cast<int> (presets.size()))
            {
                const auto& pr = presets[static_cast<size_t> (res - 1)];
                processor.applyLevelPlanePresetDelta (pr.targetLUFS, pr.name, pr.gainDb, ! pr.isBuiltIn);
                syncControls();
            }
            else if (res == 1000)
            {
                const float t = processor.groupManager->getGroup (processor.getGroupIndex()).targetLUFS.load();
                processor.groupManager->savePreset ("Custom (" + juce::String (t, 1) + " LUFS)", t, processor.appliedGainDb.load());
                syncControls();
            }
        });
}

void PluginEditor::openGroupManagerPopup()
{
    juce::PopupMenu menu;
    const auto list = processor.groupManager->getGroupList (true);
    for (const auto& entry : list)
        menu.addItem (entry.first + 1, entry.second);
    menu.addSeparator();
    menu.addItem (500, "New Custom Group");
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (groupSelector),
        [this, list] (int res)
        {
            if (res == 500)
            {
                const int newId = processor.groupManager->addGroup ("Bus " + juce::String (list.size()));
                processor.setGroupIndex (newId);
                syncControls();
            }
            else if (res > 0)
            {
                processor.setGroupIndex (res - 1);
                syncControls();
            }
        });
}

void PluginEditor::timerCallback()
{
    if (! isShowing())
        return;

    processor.applyPendingGlobalAutoHpf();
    cachedShortDb      = processor.shortWindowDb.load();
    cachedIntegratedDb = processor.integratedWindowDb.load();
    cachedLongDb       = processor.longWindowDb.load();
    repaint();
}

void PluginEditor::paint (juce::Graphics& g)
{
    if (! isShowing())
        return;

    g.fillAll (kBgDark);

    // Header: "Sweet" in yellow, "Spot" in red
    auto header = getLocalBounds().removeFromTop (52).reduced (12, 8);
    g.setColour (kPanelDark);
    g.fillRoundedRectangle (header.toFloat(), 6.0f);
    g.setColour (kBorderCol);
    g.drawRoundedRectangle (header.toFloat(), 6.0f, 1.0f);

    auto titleArea = header.removeFromLeft (180).withTrimmedLeft (10);
    g.setFont (juce::Font (juce::FontOptions (24.0f, juce::Font::bold)));
    g.setColour (kYellow);
    g.drawText ("Sweet", titleArea.removeFromLeft (86), juce::Justification::centredLeft);
    g.setColour (kRed);
    g.drawText ("Spot", titleArea, juce::Justification::centredLeft);

    const int role = processor.getChainRole();
    const juce::String roleText = (role == GroupManager::RoleMaster) ? "MASTER"
        : (role == GroupManager::RoleMonitor) ? "MONITOR" : "STANDARD";
    g.setFont (juce::Font (juce::FontOptions (11.5f, juce::Font::bold)));
    g.setColour (kCyan);
    g.drawText (roleText, header.reduced (8, 0), juce::Justification::centredRight);

    // Numeric Short / Integrated / Long readouts
    auto drawNumBox = [&] (juce::Rectangle<int> r, const juce::String& label, float val)
    {
        g.setColour (kPanelDark);
        g.fillRoundedRectangle (r.toFloat(), 6.0f);
        g.setColour (kBorderCol);
        g.drawRoundedRectangle (r.toFloat(), 6.0f, 1.0f);

        g.setColour (juce::Colours::lightgrey);
        g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
        g.drawText (label, r.removeFromTop (20), juce::Justification::centred);

        g.setColour (kYellow);
        g.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
        const juce::String txt = (val > -90.0f) ? juce::String (val, 1) : "--.-";
        g.drawText (txt, r, juce::Justification::centred);
    };

    drawNumBox (shortNumBounds,      "SHORT",      cachedShortDb);
    drawNumBox (integratedNumBounds, "INTEGRATED", cachedIntegratedDb);
    drawNumBox (longNumBounds,       "LONG",       cachedLongDb);

    // Meter (RMS / dB Peak / LUFS)
    g.setColour (kPanelDark);
    g.fillRoundedRectangle (meterBounds.toFloat(), 6.0f);
    g.setColour (kBorderCol);
    g.drawRoundedRectangle (meterBounds.toFloat(), 6.0f, 1.0f);

    const float val = (meterMode == 0) ? processor.peakDb.load()
        : (meterMode == 1) ? processor.lufsDb.load()
        : processor.rmsDb.load();
    const float norm = juce::jlimit (0.0f, 1.0f, (val + 60.0f) / 60.0f);
    auto bar = meterBounds.toFloat().reduced (10.0f, 12.0f);
    const float fillH = norm * bar.getHeight();
    g.setColour (val > -1.0f ? kRed : kGreen);
    g.fillRect (bar.getX(), bar.getBottom() - fillH, bar.getWidth(), fillH);
}

void PluginEditor::resized()
{
    auto r = getLocalBounds().reduced (12);
    r.removeFromTop (56);

    auto row1 = r.removeFromTop (34);
    groupSelector.setBounds  (row1.removeFromLeft (120).reduced (2));
    presetSelector.setBounds (row1.removeFromLeft (170).reduced (2));
    presetsBtn.setBounds     (row1.removeFromLeft (86).reduced (2));
    settingsBtn.setBounds    (row1.removeFromRight (92).reduced (2));

    r.removeFromTop (8);
    auto row2 = r.removeFromTop (34);
    const int w2 = row2.getWidth() / 6;
    analyzeBtn.setBounds      (row2.removeFromLeft (w2).reduced (2));
    analyzeGroupBtn.setBounds (row2.removeFromLeft (w2).reduced (2));
    analyzeAllBtn.setBounds   (row2.removeFromLeft (w2).reduced (2));
    lockBtn.setBounds         (row2.removeFromLeft (w2).reduced (2));
    lockGroupBtn.setBounds    (row2.removeFromLeft (w2).reduced (2));
    lockAllBtn.setBounds      (row2.reduced (2));

    r.removeFromTop (8);
    auto row3 = r.removeFromTop (32);
    const int w3 = row3.getWidth() / 4;
    speedSlowBtn.setBounds (row3.removeFromLeft (w3).reduced (2));
    speedMedBtn.setBounds  (row3.removeFromLeft (w3).reduced (2));
    speedFastBtn.setBounds (row3.removeFromLeft (w3).reduced (2));
    meterModeBtn.setBounds (row3.reduced (2));

    r.removeFromTop (12);
    auto meterCol = r.removeFromRight (76);
    meterBounds = meterCol;

    r.removeFromRight (10);
    auto numRow = r.removeFromTop (96);
    const int nw = numRow.getWidth() / 3;
    shortNumBounds      = numRow.removeFromLeft (nw).reduced (4);
    integratedNumBounds = numRow.removeFromLeft (nw).reduced (4);
    longNumBounds       = numRow.reduced (4);

    r.removeFromTop (16);
    autoHpfToggle.setBounds (r.removeFromTop (28).withSizeKeepingCentre (140, 28));
    r.removeFromTop (8);
    hpfCutoffKnob.setBounds (r.withSizeKeepingCentre (160, 150));
}
