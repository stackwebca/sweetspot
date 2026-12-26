#include "GroupManager.h"

GroupManager::GroupManager()
{
    instanceGroups.fill (noGroupIndex);
    instanceRoles.fill (RoleStandard);
    activeInstances.fill (false);
    lastConsumedHpfSeq.fill (0);

    seedDefaultGroupsUnlocked();
    seedDefaultPresetsUnlocked();
    loadPresetsFromDiskUnlocked();
}

float GroupManager::clampSafeTargetDb (float db) noexcept
{
    return juce::jlimit (-60.0f, 0.0f, db);
}

int GroupManager::clampGroupUnlocked (int index) const noexcept
{
    if (index < 0 || index >= static_cast<int> (groups.size()))
        return noGroupIndex;
    return index;
}

void GroupManager::recomputeGroupRolesUnlocked (int groupIndex)
{
    const int gid = clampGroupUnlocked (groupIndex);
    auto& grp = *groups[static_cast<size_t> (gid)];

    int firstActive = -1;
    int lastActive = -1;
    int explicitMaster = -1;
    int explicitMonitor = -1;

    for (int i = 0; i < maxInstances; ++i)
    {
        if (! activeInstances[static_cast<size_t> (i)])
            continue;
        if (instanceGroups[static_cast<size_t> (i)] != gid)
            continue;

        if (firstActive < 0) firstActive = i;
        lastActive = i;

        const int role = instanceRoles[static_cast<size_t> (i)];
        if (role == RoleMaster && explicitMaster < 0)
            explicitMaster = i;
        if (role == RoleMonitor)
            explicitMonitor = i;
    }

    grp.masterInstanceId.store (explicitMaster >= 0 ? explicitMaster : firstActive);
    grp.monitorInstanceId.store (explicitMonitor >= 0 ? explicitMonitor : lastActive);
}

void GroupManager::seedDefaultGroupsUnlocked()
{
    groups.clear();
    auto noGroup = std::make_shared<GroupEntry>();
    noGroup->id = 0;
    noGroup->name = "No Group";
    noGroup->reserved = true;
    noGroup->targetLUFS.store (-12.0f);
    noGroup->masterOutputLufs.store (-12.0f);
    groups.push_back (noGroup);
    nextGroupId = 1;
}

void GroupManager::seedDefaultPresetsUnlocked()
{
    presets = {
        { "Init Safe -12db",            -12.0f,  0.0f, true },
        { "Lead / Solo (-22 LUFS)",     -22.0f,  0.0f, true },
        { "Primary (-25 LUFS)",         -25.0f,  0.0f, true },
        { "Doubled Tracks (-28 LUFS)",  -28.0f,  0.0f, true },
        { "Secondary #1 (-30 LUFS)",    -30.0f,  0.0f, true },
        { "Secondary #2 (-35 LUFS)",    -35.0f,  0.0f, true },
        { "Transparent #1 (-40 LUFS)",  -40.0f,  0.0f, true },
        { "Transparent #2 (-45 LUFS)",  -45.0f,  0.0f, true },
        { "Neutral (-50 LUFS)",         -50.0f,  0.0f, true }
    };
}

juce::File GroupManager::getPresetFile() const
{
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("SweetSpot");
    dir.createDirectory();
    return dir.getChildFile ("presets.xml");
}

void GroupManager::loadPresetsFromDiskUnlocked()
{
    const auto file = getPresetFile();
    if (! file.existsAsFile())
        return;

    std::unique_ptr<juce::XmlElement> root (juce::XmlDocument::parse (file));
    if (root == nullptr || ! root->hasTagName ("SWEETSPOT_PRESETS"))
        return;

    for (auto* child : root->getChildIterator())
    {
        if (! child->hasTagName ("PRESET"))
            continue;
        PresetEntry entry;
        entry.name = child->getStringAttribute ("name").trim();
        entry.targetLUFS = clampSafeTargetDb ((float) child->getDoubleAttribute ("targetLUFS", -12.0));
        entry.gainDb = juce::jlimit (-24.0f, 24.0f, (float) child->getDoubleAttribute ("gainDb", 0.0));
        entry.isBuiltIn = false;
        if (entry.name.isNotEmpty())
            presets.push_back (entry);
    }
}

void GroupManager::savePresetsToDiskUnlocked() const
{
    juce::XmlElement root ("SWEETSPOT_PRESETS");
    for (const auto& p : presets)
    {
        if (p.isBuiltIn)
            continue;
        auto* el = root.createNewChildElement ("PRESET");
        el->setAttribute ("name", p.name);
        el->setAttribute ("targetLUFS", (double) p.targetLUFS);
        el->setAttribute ("gainDb", (double) p.gainDb);
    }
    root.writeTo (getPresetFile());
}

GroupManager::Registration GroupManager::registerInstance()
{
    const std::lock_guard<std::mutex> lock (mutex);
    for (int i = 0; i < maxInstances; ++i)
    {
        const size_t idx = static_cast<size_t> (i);
        if (! activeInstances[idx])
        {
            activeInstances[idx] = true;
            instanceGroups[idx] = noGroupIndex;
            instanceRoles[idx] = RoleStandard;
            lastConsumedHpfSeq[idx] = hpfRequestSeq;
            recomputeGroupRolesUnlocked (noGroupIndex);
            return { i, noGroupIndex };
        }
    }
    return { -1, noGroupIndex };
}

void GroupManager::unregisterInstance (int instanceId)
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (instanceId < 0 || instanceId >= maxInstances)
        return;
    const size_t idx = static_cast<size_t> (instanceId);
    const int prevGroup = instanceGroups[idx];
    activeInstances[idx] = false;
    instanceGroups[idx] = noGroupIndex;
    instanceRoles[idx] = RoleStandard;
    recomputeGroupRolesUnlocked (prevGroup);
}

void GroupManager::setInstanceGroup (int instanceId, int groupIndex)
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (instanceId < 0 || instanceId >= maxInstances)
        return;
    const size_t idx = static_cast<size_t> (instanceId);
    const int prevGroup = instanceGroups[idx];
    const int nextGroup = clampGroupUnlocked (groupIndex);
    instanceGroups[idx] = nextGroup;
    recomputeGroupRolesUnlocked (prevGroup);
    recomputeGroupRolesUnlocked (nextGroup);
}

int GroupManager::getInstanceGroup (int instanceId) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (instanceId < 0 || instanceId >= maxInstances)
        return noGroupIndex;
    return instanceGroups[static_cast<size_t> (instanceId)];
}

int GroupManager::getGroupMemberCount (int groupIndex) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    const int gid = clampGroupUnlocked (groupIndex);
    int count = 0;
    for (int i = 0; i < maxInstances; ++i)
    {
        const size_t idx = static_cast<size_t> (i);
        if (activeInstances[idx] && instanceGroups[idx] == gid)
            ++count;
    }
    return count;
}

void GroupManager::setInstanceRole (int instanceId, int role)
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (instanceId < 0 || instanceId >= maxInstances)
        return;
    const size_t idx = static_cast<size_t> (instanceId);
    instanceRoles[idx] = juce::jlimit (int (RoleStandard), int (RoleMonitor), role);
    recomputeGroupRolesUnlocked (instanceGroups[idx]);
}

int GroupManager::getInstanceRole (int instanceId) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (instanceId < 0 || instanceId >= maxInstances)
        return RoleStandard;
    return instanceRoles[static_cast<size_t> (instanceId)];
}

int GroupManager::addGroup (const juce::String& name)
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (static_cast<int> (groups.size()) >= maxGroups)
        return noGroupIndex;

    const juce::String trimmed = name.trim();
    if (trimmed.isEmpty())
        return noGroupIndex;

    auto entry = std::make_shared<GroupEntry>();
    entry->id = nextGroupId++;
    entry->name = trimmed;
    entry->reserved = false;
    entry->targetLUFS.store (-12.0f);
    entry->masterOutputLufs.store (-12.0f);
    groups.push_back (entry);
    return static_cast<int> (groups.size()) - 1;
}

bool GroupManager::dissolveGroup (int groupIndex)
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (groupIndex <= 0 || groupIndex >= static_cast<int> (groups.size()))
        return false;
    if (groups[static_cast<size_t> (groupIndex)]->reserved)
        return false;

    for (int i = 0; i < maxInstances; ++i)
    {
        const size_t idx = static_cast<size_t> (i);
        if (instanceGroups[idx] == groupIndex)
            instanceGroups[idx] = noGroupIndex;
        else if (instanceGroups[idx] > groupIndex)
            instanceGroups[idx] -= 1;
    }

    groups.erase (groups.begin() + groupIndex);
    recomputeGroupRolesUnlocked (noGroupIndex);
    return true;
}

bool GroupManager::isValidGroup (int groupIndex) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return groupIndex >= 0 && groupIndex < static_cast<int> (groups.size());
}

bool GroupManager::isReservedGroup (int groupIndex) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    const int gid = clampGroupUnlocked (groupIndex);
    return groups[static_cast<size_t> (gid)]->reserved;
}

std::vector<std::pair<int, juce::String>> GroupManager::getGroupList (bool includeNoGroup) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    std::vector<std::pair<int, juce::String>> out;
    const size_t start = includeNoGroup ? 0 : 1;
    for (size_t i = start; i < groups.size(); ++i)
        out.emplace_back (static_cast<int> (i), groups[i]->name);
    return out;
}

GroupManager::GroupEntry& GroupManager::getGroup (int groupIndex)
{
    const std::lock_guard<std::mutex> lock (mutex);
    return *groups[static_cast<size_t> (clampGroupUnlocked (groupIndex))];
}

const GroupManager::GroupEntry& GroupManager::getGroup (int groupIndex) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return *groups[static_cast<size_t> (clampGroupUnlocked (groupIndex))];
}

juce::String GroupManager::getGroupName (int groupIndex) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return groups[static_cast<size_t> (clampGroupUnlocked (groupIndex))]->name;
}

void GroupManager::setGroupListening (int groupIndex, bool shouldListen)
{
    const std::lock_guard<std::mutex> lock (mutex);
    const int gid = clampGroupUnlocked (groupIndex);
    groups[static_cast<size_t> (gid)]->isListening.store (shouldListen);
}

void GroupManager::triggerAnalyzeAll()
{
    const std::lock_guard<std::mutex> lock (mutex);
    for (auto& g : groups)
        g->isListening.store (true);
}

void GroupManager::stopAllListening()
{
    const std::lock_guard<std::mutex> lock (mutex);
    for (auto& g : groups)
        g->isListening.store (false);
}

bool GroupManager::isInstanceListening (int instanceId) const
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (instanceId < 0 || instanceId >= maxInstances)
        return false;
    const int gid = instanceGroups[static_cast<size_t> (instanceId)];
    return groups[static_cast<size_t> (clampGroupUnlocked (gid))]->isListening.load();
}

void GroupManager::setGroupSatellitesMode (int groupIndex, int mode)
{
    const std::lock_guard<std::mutex> lock (mutex);
    const int gid = clampGroupUnlocked (groupIndex);
    groups[static_cast<size_t> (gid)]->satelliteMode.store (mode);
}

void GroupManager::setAllSatellitesMode (int mode)
{
    const std::lock_guard<std::mutex> lock (mutex);
    for (auto& g : groups)
        g->satelliteMode.store (mode);
}

void GroupManager::requestGlobalAutoHpf (float hz, int slopeIndex, int targetGroupId, bool allInstances, bool respectLocks)
{
    const std::lock_guard<std::mutex> lock (mutex);
    latestHpfRequest.seq = ++hpfRequestSeq;
    latestHpfRequest.hz = juce::jlimit (20.0f, 500.0f, hz);
    latestHpfRequest.slopeIndex = juce::jlimit (0, 3, slopeIndex);
    latestHpfRequest.targetGroupId = clampGroupUnlocked (targetGroupId);
    latestHpfRequest.allInstances = allInstances;
    latestHpfRequest.respectLocks = respectLocks;
}

bool GroupManager::consumeGlobalAutoHpf (int instanceId, int groupId, bool isHpfLocked, float& outHz, int& outSlopeIndex)
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (instanceId < 0 || instanceId >= maxInstances)
        return false;
    const size_t idx = static_cast<size_t> (instanceId);
    if (latestHpfRequest.seq == 0 || lastConsumedHpfSeq[idx] >= latestHpfRequest.seq)
        return false;
    if (! latestHpfRequest.allInstances && groupId != latestHpfRequest.targetGroupId)
        return false;
    if (latestHpfRequest.respectLocks && isHpfLocked)
        return false;

    lastConsumedHpfSeq[idx] = latestHpfRequest.seq;
    outHz = latestHpfRequest.hz;
    outSlopeIndex = latestHpfRequest.slopeIndex;
    return true;
}

std::vector<GroupManager::PresetEntry> GroupManager::getPresets() const
{
    const std::lock_guard<std::mutex> lock (mutex);
    return presets;
}

bool GroupManager::savePreset (const juce::String& name, float targetLUFS, float gainDb)
{
    const std::lock_guard<std::mutex> lock (mutex);
    const juce::String trimmed = name.trim();
    if (trimmed.isEmpty())
        return false;

    for (const auto& p : presets)
        if (p.isBuiltIn && p.name.equalsIgnoreCase (trimmed))
            return false;

    PresetEntry entry { trimmed, clampSafeTargetDb (targetLUFS), juce::jlimit (-24.0f, 24.0f, gainDb), false };
    for (auto& p : presets)
    {
        if (p.name.equalsIgnoreCase (trimmed))
        {
            p = entry;
            savePresetsToDiskUnlocked();
            return true;
        }
    }

    presets.push_back (entry);
    savePresetsToDiskUnlocked();
    return true;
}

bool GroupManager::deletePreset (int index)
{
    const std::lock_guard<std::mutex> lock (mutex);
    if (index < 0 || index >= static_cast<int> (presets.size()))
        return false;
    if (presets[static_cast<size_t> (index)].isBuiltIn)
        return false;

    presets.erase (presets.begin() + index);
    savePresetsToDiskUnlocked();
    return true;
}
