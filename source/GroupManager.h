#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class GroupManager
{
public:
    static constexpr int noGroupIndex = 0;
    static constexpr int maxGroups = 64;
    static constexpr int maxInstances = 128;

    enum LufsWindowMode
    {
        ShortTerm = 0,
        Integrated = 1,
        MediumTerm = Integrated,
        LongTerm = 2
    };

    enum SatelliteMode
    {
        SatContinuous = 0,
        SatLocked = 1
    };

    enum ChainRole
    {
        RoleStandard = 0,
        RoleMaster = 1,
        RoleMonitor = 2
    };

    struct GroupEntry
    {
        int id = 0;
        juce::String name;
        bool reserved = false;
        std::atomic<float> targetLUFS { -12.0f };
        std::atomic<float> masterOutputLufs { -12.0f };
        std::atomic<float> masterHpfHz { 30.0f };
        std::atomic<int> masterHpfSlope { 2 };
        std::atomic<int> masterHpfIntensity { 1 };
        std::atomic<int> lufsMode { LongTerm };
        std::atomic<bool> isListening { false };
        std::atomic<int> satelliteMode { SatContinuous };
        std::atomic<int> masterInstanceId { -1 };
        std::atomic<int> monitorInstanceId { -1 };
    };

    struct PresetEntry
    {
        juce::String name;
        float targetLUFS = -12.0f;
        float gainDb = 0.0f;
        bool isBuiltIn = false;
    };

    struct Registration
    {
        int instanceId = -1;
        int groupIndex = noGroupIndex;
    };

    GroupManager();

    Registration registerInstance();
    void unregisterInstance (int instanceId);

    void setInstanceGroup (int instanceId, int groupIndex);
    int getInstanceGroup (int instanceId) const;
    int getGroupMemberCount (int groupIndex) const;

    void setInstanceRole (int instanceId, int role);
    int getInstanceRole (int instanceId) const;

    int addGroup (const juce::String& name);
    bool dissolveGroup (int groupIndex);
    bool isValidGroup (int groupIndex) const;
    bool isReservedGroup (int groupIndex) const;
    std::vector<std::pair<int, juce::String>> getGroupList (bool includeNoGroup = true) const;

    GroupEntry& getGroup (int groupIndex);
    const GroupEntry& getGroup (int groupIndex) const;
    juce::String getGroupName (int groupIndex) const;

    void setGroupListening (int groupIndex, bool shouldListen);
    void triggerAnalyzeAll();
    void stopAllListening();
    bool isInstanceListening (int instanceId) const;

    void setGroupSatellitesMode (int groupIndex, int mode);
    void setAllSatellitesMode (int mode);

    void requestGlobalAutoHpf (float hz, int slopeIndex, int targetGroupId, bool allInstances, bool respectLocks);
    bool consumeGlobalAutoHpf (int instanceId, int groupId, bool isHpfLocked, float& outHz, int& outSlopeIndex);

    std::vector<PresetEntry> getPresets() const;
    bool savePreset (const juce::String& name, float targetLUFS, float gainDb);
    bool deletePreset (int index);

private:
    struct GlobalHpfRequest
    {
        uint64_t seq = 0;
        float hz = 30.0f;
        int slopeIndex = 2;
        int targetGroupId = noGroupIndex;
        bool allInstances = false;
        bool respectLocks = true;
    };

    int clampGroupUnlocked (int index) const noexcept;
    void recomputeGroupRolesUnlocked (int groupIndex);
    void seedDefaultGroupsUnlocked();
    void seedDefaultPresetsUnlocked();
    juce::File getPresetFile() const;
    void loadPresetsFromDiskUnlocked();
    void savePresetsToDiskUnlocked() const;
    static float clampSafeTargetDb (float db) noexcept;

    mutable std::mutex mutex;
    std::vector<std::shared_ptr<GroupEntry>> groups;
    std::vector<PresetEntry> presets;
    int nextGroupId = 1;
    std::array<int, maxInstances> instanceGroups {};
    std::array<int, maxInstances> instanceRoles {};
    std::array<bool, maxInstances> activeInstances {};

    uint64_t hpfRequestSeq = 0;
    GlobalHpfRequest latestHpfRequest;
    std::array<uint64_t, maxInstances> lastConsumedHpfSeq {};
};
