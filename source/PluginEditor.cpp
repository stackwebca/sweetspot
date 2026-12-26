#include "PluginEditor.h"
#include <cmath>
#include <vector>

namespace
{
    const juce::Colour kBgDark     { 0xff121316 };
    const juce::Colour kPanelDark  { 0xff1a1c22 };
    const juce::Colour kBorderCol  { 0xff2c303a };
    const juce::Colour kYellow     { 0xfff5c542 };
    const juce::Colour kRed        { 0xffef4444 };
    const juce::Colour kCyan       { 0xff38bdf8 };
    const juce::Colour kGreen      { 0xff22c55e };

    class PresetManagerModal final : public juce::Component,
                                     private juce::ListBoxModel
    {
    public:
        struct Row
        {
            juce::String name;
            float targetLUFS;
            float gainDb;
            bool isBuiltIn;
        };

        PresetManagerModal (float initialTargetLufs,
                          float initialGainDb,
                          int initialUnitMode,
                          std::function<std::vector<Row>()> loader,
                          std::function<bool (const juce::String&, float, float, int)> onSave,
                          std::function<bool (int)> onDelete,
                          std::function<void (const Row&)> onApply)
            : unitMode (juce::jlimit (0, 2, initialUnitMode)),
              loadRows (std::move (loader)),
              saveCallback (std::move (onSave)),
              deleteCallback (std::move (onDelete)),
              applyCallback (std::move (onApply))
        {
            setSize (540, 380);

            targetEditor.setText (juce::String (initialTargetLufs, 1));
            targetEditor.setColour (juce::TextEditor::backgroundColourId, kBgDark);
            targetEditor.setColour (juce::TextEditor::textColourId, juce::Colours::white);
            targetEditor.setColour (juce::TextEditor::outlineColourId, kBorderCol);
            addAndMakeVisible (targetEditor);

            unitBox.addItem ("LUFS", 1);
            unitBox.addItem ("RMS", 2);
            unitBox.addItem ("dB", 3);
            unitBox.setSelectedId (unitMode + 1, juce::dontSendNotification);
            unitBox.onChange = [this] { unitMode = unitBox.getSelectedId() - 1; };
            addAndMakeVisible (unitBox);

            gainEditor.setText (juce::String (initialGainDb, 1));
            gainEditor.setColour (juce::TextEditor::backgroundColourId, kBgDark);
            gainEditor.setColour (juce::TextEditor::textColourId, juce::Colours::white);
            gainEditor.setColour (juce::TextEditor::outlineColourId, kBorderCol);
            addAndMakeVisible (gainEditor);

            nameEditor.setTextToShowWhenEmpty ("Preset name...", juce::Colours::grey);
            nameEditor.setColour (juce::TextEditor::backgroundColourId, kBgDark);
            nameEditor.setColour (juce::TextEditor::textColourId, juce::Colours::white);
            nameEditor.setColour (juce::TextEditor::outlineColourId, kBorderCol);
            addAndMakeVisible (nameEditor);

            saveBtn.onClick = [this]
            {
                const float rawVal = juce::jlimit (-60.0f, 12.0f, targetEditor.getText().getFloatValue());
                const float targetLufs = (unitMode == 0) ? rawVal
                    : (unitMode == 1) ? (rawVal - 0.691f)
                    : (rawVal - 3.7f);
                const float gainDb = juce::jlimit (-24.0f, 24.0f, gainEditor.getText().getFloatValue());
                if (saveCallback && saveCallback (nameEditor.getText(), targetLufs, gainDb, unitMode))
                {
                    nameEditor.clear();
                    reload();
                }
            };
            addAndMakeVisible (saveBtn);

            applyBtn.onClick = [this]
            {
                const int row = listBox.getSelectedRow();
                if (row >= 0 && row < static_cast<int> (rows.size()) && applyCallback)
                    applyCallback (rows[static_cast<size_t> (row)]);
            };
            addAndMakeVisible (applyBtn);

            deleteBtn.onClick = [this]
            {
                const int row = listBox.getSelectedRow();
                if (row >= 0 && row < static_cast<int> (rows.size()) && deleteCallback && deleteCallback (row))
                    reload();
            };
            addAndMakeVisible (deleteBtn);

            closeBtn.onClick = [this]
            {
                if (auto* cb = findParentComponentOfClass<juce::CallOutBox>())
                    cb->exitModalState (0);
            };
            addAndMakeVisible (closeBtn);

            listBox.setModel (this);
            listBox.setColour (juce::ListBox::backgroundColourId, kBgDark);
            addAndMakeVisible (listBox);

            reload();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (kPanelDark);
            g.setColour (kBorderCol);
            g.drawRect (getLocalBounds(), 1);

            g.setColour (kYellow);
            g.setFont (juce::Font (juce::FontOptions (14.0f, juce::Font::bold)));
            g.drawText ("Preset Manager", 12, 10, getWidth() - 100, 24, juce::Justification::centredLeft);

            g.setColour (juce::Colours::lightgrey);
            g.setFont (juce::Font (juce::FontOptions (10.5f)));
            g.drawText ("Target", 12, 42, 74, 16, juce::Justification::centredLeft);
            g.drawText ("Unit",   90, 42, 72, 16, juce::Justification::centredLeft);
            g.drawText ("Gain (dB)", 166, 42, 74, 16, juce::Justification::centredLeft);
            g.drawText ("Name", 244, 42, 190, 16, juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            auto top = r.removeFromTop (28);
            closeBtn.setBounds (top.removeFromRight (78));

            r.removeFromTop (26);
            auto form = r.removeFromTop (28);
            targetEditor.setBounds (form.removeFromLeft (74).withTrimmedRight (4));
            unitBox.setBounds      (form.removeFromLeft (72).withTrimmedRight (4));
            gainEditor.setBounds   (form.removeFromLeft (74).withTrimmedRight (4));
            saveBtn.setBounds      (form.removeFromRight (76));
            nameEditor.setBounds   (form.withTrimmedRight (4));

            r.removeFromTop (10);
            auto bottom = r.removeFromBottom (32);
            applyBtn.setBounds  (bottom.removeFromLeft (96));
            deleteBtn.setBounds (bottom.removeFromLeft (96).withTrimmedLeft (8));

            r.removeFromBottom (8);
            listBox.setBounds (r);
        }

        int getNumRows() override { return static_cast<int> (rows.size()); }

        void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override
        {
            if (rowNumber < 0 || rowNumber >= static_cast<int> (rows.size()))
                return;
            const auto& item = rows[static_cast<size_t> (rowNumber)];
            if (rowIsSelected)
                g.fillAll (kCyan.withAlpha (0.24f));
            g.setColour (item.isBuiltIn ? juce::Colours::lightgrey : juce::Colours::white);
            g.setFont (juce::Font (juce::FontOptions (12.0f, rowIsSelected ? juce::Font::bold : juce::Font::plain)));
            const juce::String left = item.name + (item.isBuiltIn ? "  [Default]" : "");
            g.drawText (left, 8, 0, width - 200, height, juce::Justification::centredLeft);

            const juce::String gainStr = (item.gainDb >= 0.0f ? "+" : "") + juce::String (item.gainDb, 1) + " dB";
            g.setColour (kYellow);
            g.drawText (juce::String (item.targetLUFS, 1) + " LUFS | " + gainStr, width - 196, 0, 188, height, juce::Justification::centredRight);
        }

        void listBoxItemClicked (int row, const juce::MouseEvent&) override
        {
            updateDeleteState (row);
        }

    private:
        void updateDeleteState (int row)
        {
            const bool locked = (row < 0 || row >= static_cast<int> (rows.size())) || rows[static_cast<size_t> (row)].isBuiltIn;
            deleteBtn.setEnabled (! locked);
            deleteBtn.setAlpha (locked ? 0.45f : 1.0f);
        }

        void reload()
        {
            rows = loadRows ? loadRows() : std::vector<Row> {};
            listBox.updateContent();
            if (! rows.empty())
            {
                listBox.selectRow (0);
                updateDeleteState (0);
            }
            else
            {
                updateDeleteState (-1);
            }
            repaint();
        }

        int unitMode = 2;
        std::function<std::vector<Row>()> loadRows;
        std::function<bool (const juce::String&, float, float, int)> saveCallback;
        std::function<bool (int)> deleteCallback;
        std::function<void (const Row&)> applyCallback;
        std::vector<Row> rows;

        juce::TextEditor targetEditor;
        juce::ComboBox unitBox;
        juce::TextEditor gainEditor;
        juce::TextEditor nameEditor;
        juce::TextButton saveBtn   { "SAVE" };
        juce::TextButton applyBtn  { "APPLY" };
        juce::TextButton deleteBtn { "DELETE" };
        juce::TextButton closeBtn  { "CLOSE" };
        juce::ListBox listBox;
    };

    class SweetSpotSettingsPopup final : public juce::Component
    {
    public:
        SweetSpotSettingsPopup (PluginProcessor& proc, std::function<void()> onSync)
            : processor (proc), syncCallback (std::move (onSync))
        {
            setSize (296, 332);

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

            monLpfToggle.setToggleState (processor.isMonitorLpfEnabled(), juce::dontSendNotification);
            monLpfToggle.onClick = [this]
            {
                processor.setMonitorLpfEnabled (monLpfToggle.getToggleState());
                if (syncCallback) syncCallback();
            };
            addAndMakeVisible (monLpfToggle);

            monLpfCutoffEditor.setText (juce::String (processor.getMonitorLpfCutoffHz(), 0));
            monLpfCutoffEditor.setColour (juce::TextEditor::backgroundColourId, kBgDark);
            monLpfCutoffEditor.setColour (juce::TextEditor::textColourId, juce::Colours::white);
            monLpfCutoffEditor.setColour (juce::TextEditor::outlineColourId, kBorderCol);
            monLpfCutoffEditor.onTextChange = [this]
            {
                processor.setMonitorLpfCutoffHz (monLpfCutoffEditor.getText().getFloatValue());
            };
            addAndMakeVisible (monLpfCutoffEditor);

            monLpfSlopeBox.addItem ("6 dB/oct", 1);
            monLpfSlopeBox.addItem ("12 dB/oct", 2);
            monLpfSlopeBox.addItem ("24 dB/oct", 3);
            monLpfSlopeBox.addItem ("Brickwall", 4);
            monLpfSlopeBox.setSelectedId (processor.getMonitorLpfSlope() + 1, juce::dontSendNotification);
            monLpfSlopeBox.onChange = [this]
            {
                processor.setMonitorLpfSlope (monLpfSlopeBox.getSelectedId() - 1);
            };
            addAndMakeVisible (monLpfSlopeBox);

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
            g.drawText ("HPF, LPF & CHAIN SETTINGS", 12, 8, getWidth() - 24, 22, juce::Justification::centredLeft);

            g.setColour (juce::Colours::lightgrey);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawText ("HPF Intensity", 12, 36, 140, 16, juce::Justification::centredLeft);
            g.drawText ("Chain Role", 12, 88, 140, 16, juce::Justification::centredLeft);
            g.drawText ("Monitor LPF Hz / Slope", 12, 198, 220, 16, juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            r.removeFromTop (24);
            r.removeFromTop (18);
            intensityBox.setBounds (r.removeFromTop (28));
            r.removeFromTop (24);
            roleBox.setBounds (r.removeFromTop (28));
            r.removeFromTop (10);
            hpfLockToggle.setBounds (r.removeFromTop (24));
            r.removeFromTop (4);
            monLpfToggle.setBounds (r.removeFromTop (24));
            r.removeFromTop (20);
            auto lpfRow = r.removeFromTop (28);
            monLpfCutoffEditor.setBounds (lpfRow.removeFromLeft (112).withTrimmedRight (6));
            monLpfSlopeBox.setBounds (lpfRow);
            r.removeFromTop (12);
            safeResetBtn.setBounds (r.removeFromTop (28));
        }

    private:
        PluginProcessor& processor;
        std::function<void()> syncCallback;
        juce::ComboBox intensityBox;
        juce::ComboBox roleBox;
        juce::ToggleButton hpfLockToggle { "Lock HPF Cutoff/Slope" };
        juce::ToggleButton monLpfToggle { "Independent Monitor LPF" };
        juce::TextEditor monLpfCutoffEditor;
        juce::ComboBox monLpfSlopeBox;
        juce::TextButton safeResetBtn { "Safe -12 dB" };
    };
}

PluginEditor::PluginEditor (PluginProcessor& p)
    : AudioProcessorEditor (&p), processor (p)
{
    setResizable (true, true);
    setResizeLimits (480, 480, 1100, 1100);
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
    setTargetsBtn.onClick = [this] { processor.commitTargetsAndStopListening (false); syncControls(); };
    for (auto* b : { &analyzeBtn, &analyzeGroupBtn, &analyzeAllBtn, &setTargetsBtn })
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

    monitorContinuousBtn.onClick = [this]
    {
        processor.groupManager->setGroupSatellitesMode (processor.getGroupIndex(), GroupManager::SatContinuous);
        syncControls();
    };
    monitorLockedBtn.onClick = [this]
    {
        processor.groupManager->setGroupSatellitesMode (processor.getGroupIndex(), GroupManager::SatLocked);
        syncControls();
    };
    monitorContAllBtn.onClick = [this]
    {
        processor.groupManager->setAllSatellitesMode (GroupManager::SatContinuous);
        syncControls();
    };
    monitorLockAllBtn.onClick = [this]
    {
        processor.groupManager->setAllSatellitesMode (GroupManager::SatLocked);
        syncControls();
    };
    for (auto* b : { &monitorContinuousBtn, &monitorLockedBtn, &monitorContAllBtn, &monitorLockAllBtn })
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
    hpfCutoffKnob.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 22);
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

    styleBtn (monitorContinuousBtn, ! locked, kGreen);
    styleBtn (monitorLockedBtn,     locked,   kYellow);
    styleBtn (monitorContAllBtn,    false,    kPanelDark);
    styleBtn (monitorLockAllBtn,    false,    kPanelDark);

    const bool listening = grp.isListening.load() || processor.isSingleChannelListening();
    styleBtn (analyzeBtn,      listening, kGreen);
    styleBtn (analyzeGroupBtn, listening, kGreen);
    styleBtn (analyzeAllBtn,   listening, kGreen);
    styleBtn (setTargetsBtn,   processor.hasCompletedAnalysis.load(), kCyan);

    repaint();
}

void PluginEditor::openSettingsPopup()
{
    auto* popup = new SweetSpotSettingsPopup (processor, [this] { syncControls(); });
    juce::CallOutBox::launchAsynchronously (std::unique_ptr<juce::Component> (popup), settingsBtn.getScreenBounds(), this);
}

void PluginEditor::openPresetManagerPopup()
{
    const float target = processor.groupManager->getGroup (processor.getGroupIndex()).targetLUFS.load();
    const float gain = processor.appliedGainDb.load();
    const int unitMode = processor.getTargetUnitMode();

    auto* popup = new PresetManagerModal (
        target,
        gain,
        unitMode,
        [this]
        {
            std::vector<PresetManagerModal::Row> rows;
            for (const auto& p : processor.groupManager->getPresets())
                rows.push_back ({ p.name, p.targetLUFS, p.gainDb, p.isBuiltIn });
            return rows;
        },
        [this] (const juce::String& name, float targetLUFS, float gainDb, int mode)
        {
            processor.setTargetUnitMode (mode);
            const bool ok = processor.groupManager->savePreset (name, targetLUFS, gainDb);
            if (ok)
            {
                processor.setSelectedPresetName (name.trim());
                syncControls();
            }
            return ok;
        },
        [this] (int index)
        {
            const bool ok = processor.groupManager->deletePreset (index);
            if (ok)
                syncControls();
            return ok;
        },
        [this] (const PresetManagerModal::Row& row)
        {
            processor.applyLevelPlanePresetDelta (row.targetLUFS, row.name, row.gainDb, ! row.isBuiltIn);
            syncControls();
        });

    juce::CallOutBox::launchAsynchronously (std::unique_ptr<juce::Component> (popup), presetsBtn.getScreenBounds(), this);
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

    const int role = processor.getChainRole();
    const bool isMonitorView = (role == GroupManager::RoleMonitor);

    // Header: contiguous "SweetSpot" branding (yellow + red, no space)
    auto header = getLocalBounds().removeFromTop (52).reduced (12, 8);
    g.setColour (kPanelDark);
    g.fillRoundedRectangle (header.toFloat(), 6.0f);
    g.setColour (kBorderCol);
    g.drawRoundedRectangle (header.toFloat(), 6.0f, 1.0f);

    auto titleArea = header.removeFromLeft (210).withTrimmedLeft (10);
    const juce::Font titleFont (juce::FontOptions (24.0f, juce::Font::bold));
    g.setFont (titleFont);
    const int sweetWidth = juce::GlyphArrangement::getStringWidth (titleFont, "Sweet");
    g.setColour (kYellow);
    g.drawText ("Sweet", titleArea.getX(), titleArea.getY(), sweetWidth + 4, titleArea.getHeight(), juce::Justification::centredLeft, false);
    g.setColour (kRed);
    g.drawText ("Spot", titleArea.getX() + sweetWidth, titleArea.getY(), titleArea.getWidth() - sweetWidth, titleArea.getHeight(), juce::Justification::centredLeft, false);

    const juce::String roleText = (role == GroupManager::RoleMaster) ? "MASTER"
        : isMonitorView ? "MONITOR" : "STANDARD";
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

    // Boxed HPF container
    if (! hpfBoxBounds.isEmpty())
    {
        g.setColour (kPanelDark);
        g.fillRoundedRectangle (hpfBoxBounds.toFloat(), 6.0f);
        g.setColour (kBorderCol);
        g.drawRoundedRectangle (hpfBoxBounds.toFloat(), 6.0f, 1.0f);
    }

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
    const bool isMonitorView = (processor.getChainRole() == GroupManager::RoleMonitor);

    groupSelector.setVisible (! isMonitorView);
    presetSelector.setVisible (! isMonitorView);
    presetsBtn.setVisible (! isMonitorView);
    analyzeBtn.setVisible (! isMonitorView);
    analyzeGroupBtn.setVisible (! isMonitorView);
    analyzeAllBtn.setVisible (! isMonitorView);
    setTargetsBtn.setVisible (! isMonitorView);
    lockBtn.setVisible (! isMonitorView);
    lockGroupBtn.setVisible (! isMonitorView);
    lockAllBtn.setVisible (! isMonitorView);

    monitorContinuousBtn.setVisible (isMonitorView);
    monitorLockedBtn.setVisible (isMonitorView);
    monitorContAllBtn.setVisible (isMonitorView);
    monitorLockAllBtn.setVisible (isMonitorView);

    auto r = getLocalBounds().reduced (12);
    r.removeFromTop (56);

    auto row1 = r.removeFromTop (34);
    settingsBtn.setBounds (row1.removeFromRight (96).reduced (2));
    if (! isMonitorView)
    {
        groupSelector.setBounds  (row1.removeFromLeft (114).reduced (2));
        presetSelector.setBounds (row1.removeFromLeft (168).reduced (2));
        presetsBtn.setBounds     (row1.removeFromLeft (84).reduced (2));
    }

    r.removeFromTop (8);
    auto row2 = r.removeFromTop (34);
    if (! isMonitorView)
    {
        const int w2 = row2.getWidth() / 7;
        analyzeBtn.setBounds      (row2.removeFromLeft (w2).reduced (2));
        analyzeGroupBtn.setBounds (row2.removeFromLeft (w2).reduced (2));
        analyzeAllBtn.setBounds   (row2.removeFromLeft (w2).reduced (2));
        setTargetsBtn.setBounds   (row2.removeFromLeft (w2).reduced (2));
        lockBtn.setBounds         (row2.removeFromLeft (w2).reduced (2));
        lockGroupBtn.setBounds    (row2.removeFromLeft (w2).reduced (2));
        lockAllBtn.setBounds      (row2.reduced (2));
    }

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

    r.removeFromTop (14);
    const int blockW = juce::jmin (300, r.getWidth());
    const int monGridH = isMonitorView ? 78 : 0;
    const int hpfH = juce::jmax (150, juce::jmin (228, r.getHeight() - monGridH - 12));

    auto centerCol = r.withSizeKeepingCentre (blockW, juce::jmin (r.getHeight(), hpfH + monGridH + 12));
    hpfBoxBounds = centerCol.removeFromTop (hpfH);
    auto hpfInner = hpfBoxBounds.reduced (10);
    autoHpfToggle.setBounds (hpfInner.removeFromTop (28).withSizeKeepingCentre (140, 28));
    hpfInner.removeFromTop (6);
    hpfCutoffKnob.setBounds (hpfInner.withSizeKeepingCentre (160, 152));

    if (isMonitorView)
    {
        centerCol.removeFromTop (8);
        auto gTop = centerCol.removeFromTop (34);
        const int halfW = gTop.getWidth() / 2;
        monitorContinuousBtn.setBounds (gTop.removeFromLeft (halfW).reduced (2));
        monitorLockedBtn.setBounds     (gTop.reduced (2));

        centerCol.removeFromTop (4);
        auto gBot = centerCol.removeFromTop (34);
        monitorContAllBtn.setBounds (gBot.removeFromLeft (halfW).reduced (2));
        monitorLockAllBtn.setBounds (gBot.reduced (2));
    }
}
