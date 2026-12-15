#include "pch.h"
#include "PapyrusEvents.h"
#include "Repair/VendorRepair.h"
#include "ConditionCore.h"
#include "ConditionUI.h"
#include "ConditionWorkbench.h"
#include "ProfileManager.h"
#include "Repair/RepairSystem.h"

#include <fusionframework/Condition.h>

#include "LegacyCondition.h"
#include "InstanceSave.h"
#include <cmath>
#include <RE/T/TES.h>
#include <unordered_map>
#include <shared_mutex>


namespace ConditionSystem
{
    namespace {
        LegacyCondition::Evidence storage;
        using namespace InstanceSave;
        constexpr std::uint32_t kInstanceRecord = 'WSTA';
        std::vector<Record> pendingStates;

        Key StackKey(std::uint32_t form, RE::ExtraDataList* extra, bool equipped)
        {
            Key key{};
            key.form = form;
            key.equipped = equipped;
            if (auto* unique = extra->GetByType<RE::ExtraUniqueID>()) {
                key.uidBase = unique->baseID;
                key.uid = unique->uniqueID;
            }
            const auto* health = extra->GetByType<RE::ExtraHealth>();
            key.condition = health ? health->health : 1.0f;
            if (auto* mods = extra->GetByType<RE::BGSObjectInstanceExtra>();
                mods && mods->values && mods->itemIndex != static_cast<std::uint16_t>(-1)) {
                for (const auto& mod : mods->GetIndexData()) {
                    if (mod.disabled || !mod.objectID) continue;
                    if (key.modCount == key.mods.size()) { ++key.modCount; break; }
                    key.mods[key.modCount++] = mod.objectID;
                }
                if (key.modCount > key.mods.size()) return {};
                std::sort(key.mods.begin(), key.mods.begin() + key.modCount);
            }
            return key;
        }

        struct Departure {
            WeaponInstanceIdentity owner;
            Key key;
            std::uint32_t container;
            std::uint64_t expires;
        };
        std::vector<Departure> departures;
        std::atomic_uint64_t transferGeneration{};

        std::vector<Candidate> InventoryStates(RE::PlayerCharacter& player, std::uint32_t filter = 0)
        {
            std::vector<Candidate> result;
            if (!player.inventoryList) return result;
            RE::BSAutoReadLock lock{player.inventoryList->rwLock};
            for (auto& item : player.inventoryList->data) {
                auto* weapon = item.object ? item.object->As<RE::TESObjectWEAP>() : nullptr;
                if (!weapon || (filter && weapon->GetFormID() != filter)) continue;
                for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    auto* extra = stack->extra.get();
                    if (!extra || stack->count != 1) continue;
                    const auto key = StackKey(weapon->GetFormID(), extra, stack->IsEquipped());
                    if (!key.form) continue;
                    result.push_back({key, BuildWeaponInstanceIdentity(weapon, stack)});
                }
            }
            return result;
        }

        void TraceState(const char* action, const Record& row)
        {
            if (g_mcmSettings.enableLogging.load())
                REX::INFO("[CSF][StateSave] R57 action={} form={:08X} uidBase={:08X} uid={} equipped={} condition={:.7f} mods={} fault={} heat={:.5f} remaining={:.3f}",
                    action, row.key.form, row.key.uidBase, row.key.uid, row.key.equipped, row.key.condition,
                    row.key.modCount, row.fault, row.heat, row.remaining);
        }

        void SaveStates(const F4SE::SerializationInterface& io)
        {
            const auto states = g_weaponFaultController.PersistentStates();
            auto* player = RE::PlayerCharacter::GetSingleton();
            std::vector<Record> rows;
            if (player && !states.empty()) {
                const auto inventory = InventoryStates(*player);
                for (const auto& state : states) {
                    const auto it = std::find_if(inventory.begin(), inventory.end(),
                        [&](const auto& item) { return item.owner == state.currentWeapon; });
                    if (it == inventory.end()) {
                        CS_LOG("[CSF][StateSave] R57 skip=unbound form={:08X}", state.currentWeapon.weaponFormID);
                        continue;
                    }
                    Record row{it->key, static_cast<std::uint32_t>(state.faultType), state.weaponHeat, state.energyFaultRemaining};
                    if (!row.Valid() || !Unique(inventory, row.key) ||
                        std::count_if(inventory.begin(), inventory.end(), [&](const auto& item) {
                            return item.owner == state.currentWeapon;
                        }) != 1) {
                        TraceState("skip_ambiguous_or_invalid", row);
                        continue;
                    }
                    rows.push_back(row);
                }
            }
            if (!rows.empty() && !io.WriteRecord(kInstanceRecord, 1, rows.data(),
                    static_cast<std::uint32_t>(rows.size() * sizeof(Record)))) {
                REX::WARN("[CSF][StateSave] R57 WSTA write failed");
                return;
            }
            for (const auto& row : rows) TraceState("saved", row);
            CS_LOG("[CSF][StateSave] R57 save tracked={} written={} skipped={}", states.size(), rows.size(), states.size() - rows.size());
        }

        bool ResolveKey(const F4SE::SerializationInterface& io, Key& key)
        {
            auto remap = [&](std::uint32_t& id) {
                const auto resolved = io.ResolveFormID(id);
                if (!resolved || !*resolved) return false;
                id = *resolved;
                return true;
            };
            if (!remap(key.form) || (key.uidBase && !remap(key.uidBase))) return false;
            for (std::uint32_t i = 0; i < key.modCount; ++i)
                if (!remap(key.mods[i])) return false;
            std::sort(key.mods.begin(), key.mods.begin() + key.modCount);
            return true;
        }

        void ReadStates(const F4SE::SerializationInterface& io, std::uint32_t version, std::uint32_t length)
        {
            if (version != 1 || !length || length % sizeof(Record) || length / sizeof(Record) > WeaponFaultController::kSaveLimit) {
                REX::WARN("[CSF][StateSave] R57 ignored WSTA version={} bytes={}", version, length);
                return;
            }
            std::vector<Record> rows(length / sizeof(Record));
            if (io.ReadRecordData(rows.data(), length) != length) {
                REX::WARN("[CSF][StateSave] R57 truncated WSTA");
                return;
            }
            for (auto& row : rows) {
                if (!row.Valid() || !ResolveKey(io, row.key)) {
                    TraceState("skip_invalid_or_missing_form", row);
                    continue;
                }
                pendingStates.push_back(row);
            }
            CS_LOG("[CSF][StateSave] R57 load records={} pending={}", rows.size(), pendingStates.size());
        }

        void RestoreStates(RE::PlayerCharacter& player)
        {
            std::unique_lock lock(g_cacheMutex);
            auto rows = std::exchange(pendingStates, std::vector<Record>{});
            lock.unlock();
            if (rows.empty()) return;
            const auto inventory = InventoryStates(player);
            const auto active = GetEquippedWeaponInstanceIdentity();
            std::vector<WeaponFaultSnapshot> states;
            for (const auto& row : rows) {
                const auto* match = Unique(inventory, row.key);
                if (!match || std::count_if(inventory.begin(), inventory.end(), [&](const auto& item) {
                        return item.owner == match->owner;
                    }) != 1 || std::count_if(rows.begin(), rows.end(), [&](const auto& other) { return row.key == other.key; }) != 1) {
                    TraceState("skip_missing_or_ambiguous", row);
                    continue;
                }
                states.push_back(row.Bind(match->owner));
                TraceState(match->owner == active ? "restore_active" : "restore_inactive", row);
            }
            g_weaponFaultController.RestoreStates(active, states);
            CS_LOG("[CSF][StateSave] R57 restore matched={} skipped={} active={:08X}", states.size(), rows.size() - states.size(), active.weaponFormID);
        }

        LegacyCondition::InventoryCounts CountMatchingStacks(RE::TESObjectREFR& owner,
            const fusionframework::condition::EquipmentSelection& source, float target)
        {
            LegacyCondition::InventoryCounts result;
            if (!owner.inventoryList || source.health == target) return result;
            std::uint32_t slots{};
            {
                RE::BSAutoReadLock lock{owner.inventoryList->rwLock};
                for (const auto& item : owner.inventoryList->data) {
                    if (item.object != source.object) continue;
                    for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) ++slots;
                    break;
                }
            }
            for (std::uint32_t index = 0; index < slots; ++index) {
                const auto stack = fusionframework::condition::SelectEquipment(owner, source.object, index);
                if (!stack || stack->generation != source.generation) return result;
                if (stack->attachments != source.attachments) continue;
                ++result.stacks;
                result.total += stack->count;
                if (stack->health == source.health) result.original += stack->count;
                if (stack->health == target) result.target += stack->count;
                if (stack->stack.get() == source.stack.get()) result.sourcePresent = true;
            }
            result.complete = true;
            return result;
        }
    }

    // =========================================================================
    // 回档回调
    // =========================================================================

    void QueueInstanceTransfer(std::uint32_t form, std::uint32_t container, bool outbound)
    {
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks) return;
        tasks->AddTask([form, container, outbound, epoch = transferGeneration.load()] {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || epoch != transferGeneration.load()) return;
            const auto states = g_weaponFaultController.PersistentStates();
            const auto tracked = [&](const auto& owner) {
                return std::ranges::any_of(states, [&](const auto& state) { return state.currentWeapon == owner; });
            };
            if (std::ranges::none_of(states, [&](const auto& state) { return state.currentWeapon.weaponFormID == form; })) return;
            const auto inventory = InventoryStates(*player, form);
            std::unique_lock lock(g_cacheMutex);
            if (epoch != transferGeneration.load()) return;
            std::erase_if(departures, [&](const auto& d) {
                return GetTickCount64() >= d.expires || !tracked(d.owner) || std::ranges::any_of(inventory, [&](const auto& c) { return c.owner == d.owner; });
            });
            if (outbound) {
                for (const auto& state : states) {
                    const auto& owner = state.currentWeapon;
                    if (owner.weaponFormID != form || !owner.extra ||
                        std::ranges::any_of(departures, [&](const auto& d) { return d.owner == owner; })) continue;
                    const auto key = StackKey(form, owner.extra.get(), false);
                    if (!SameTransferItem(key, key) || std::ranges::any_of(inventory, [&](const auto& c) {
                            return c.owner == owner || SameTransferItem(key, c.key);
                        })) continue;
                    departures.push_back({owner, key, container, GetTickCount64() + 120000});
                    if (g_mcmSettings.enableLogging.load()) REX::INFO("[CSF][R89a] departed form={:08X} container={:08X} condition={:.7f}", form, container, key.condition);
                }
                return;
            }
            for (const auto& candidate : inventory) {
                const auto matches = [&](const auto& d) { return SameTransferItem(d.key, candidate.key); };
                const auto found = std::find_if(departures.begin(), departures.end(), matches);
                if (found == departures.end()) continue;
                const bool unique = std::count_if(departures.begin(), departures.end(), matches) == 1 &&
                    std::count_if(inventory.begin(), inventory.end(), [&](const auto& other) {
                        return SameTransferItem(candidate.key, other.key);
                    }) == 1;
                const bool rebound = unique && found->container == container && !tracked(candidate.owner) &&
                    g_weaponFaultController.RebindTransferred(found->owner, candidate.owner);
                if (g_mcmSettings.enableLogging.load())
                    REX::INFO("[CSF][R89a] return form={:08X} container={:08X} condition={:.7f} unique={} rebound={}",
                        form, container, candidate.key.condition, unique, rebound);
                std::erase_if(departures, matches);
            }
        });
    }

    void OnRevert(const F4SE::SerializationInterface*)
    {
        VendorRepair::Reset();
        ClearNpcDeaths();
        storage = {};
        CancelFullUnjam();
        std::unique_lock<std::shared_mutex> lock(g_cacheMutex);
        ++transferGeneration;
        departures.clear();
        pendingStates.clear();
        g_baseDamageCache.clear();

        ResetWeaponFaultState();
        g_isWeaponDrawn.store(false);
        g_isRepairMenuOpen.store(false);
        g_hoveredObject.store(nullptr);
        g_hoveredStackIndex.store(0);
        g_hoveredSelectedIndex.store(0);
        g_highlightedItem.store(nullptr);
        g_highlightedStack.store(nullptr);
        g_pipboyHighlightedUID.store(0);
        g_pipboyTransitionTimer.store(0);
        g_hoveredHandleID.store(0);
        Repair::ResetRuntimeState();
        ScriptEvents::Reset();

        g_customUIDCounter.store(0x8000);

        // 清空配方缓存，读档后自动重新构建
        Workbench::ResetRecipeCache();

        CS_LOG("Serialization: 回档清空缓存。");
    }

    // =========================================================================
    // 存档回调
    // =========================================================================

    void OnSave(const F4SE::SerializationInterface* a_intfc)
    {
        // Presence of this record means ExtraHealth uses Fusion Framework's normalized 0..2 condition scale.
        if (!a_intfc->OpenRecord('CNDF', 1)) {
            REX::WARN("[CSF][Migration] CNDF write failed; omitting BDMG to prevent false legacy detection");
            return;
        }
        CS_LOG("[CSF][Migration] save CNDF=true version=1 resetThisLoad={}", storage.resetThisLoad);
        SaveStates(*a_intfc);
        std::shared_lock<std::shared_mutex> lock(g_cacheMutex);

        if (a_intfc->OpenRecord('BDMG', 1)) {
            std::size_t size = g_baseDamageCache.size();
            a_intfc->WriteRecordData(&size, sizeof(size));
            for (const auto& [uid, dmg] : g_baseDamageCache) {
                a_intfc->WriteRecordData(&uid, sizeof(uid));
                a_intfc->WriteRecordData(&dmg, sizeof(dmg));
            }
        }

    }

    // =========================================================================
    // 读档回调
    // =========================================================================

    void OnLoad(const F4SE::SerializationInterface* a_intfc)
    {
        CancelFullUnjam();
        std::unique_lock<std::shared_mutex> lock(g_cacheMutex);
        std::uint32_t type, version, length;

        // 先清理前一份存档留下的运行时缓存，再逐个读取当前存档记录。
        g_baseDamageCache.clear();
        g_customUIDCounter.store(0x8000);
        storage = {};

        ++transferGeneration;
        departures.clear();
        pendingStates.clear();
        bool sawStates = false;
        while (a_intfc->GetNextRecordInfo(type, version, length)) {
            if (type == kInstanceRecord) {
                if (!sawStates) ReadStates(*a_intfc, version, length);
                else pendingStates.clear();
                sawStates = true;
            } else if (type == 'CNDF') {
                storage.normalized = true;
                CS_LOG("[CSF][Migration] load CNDF=true version={} length={}", version, length);
            } else if (type == 'BDMG') {
                if (length < sizeof(std::size_t)) {
                    storage.invalid = true;
                    REX::WARN("Serialization: ignoring truncated BDMG record ({} bytes).", length);
                    continue;
                }

                std::size_t size = 0;
                if (a_intfc->ReadRecordData(&size, sizeof(size)) != sizeof(size)) {
                    storage.invalid = true;
                    REX::WARN("Serialization: failed to read BDMG entry count.");
                    continue;
                }

                storage.ObserveCache(version, length, size);
                constexpr std::size_t entrySize = sizeof(std::uint32_t) + sizeof(std::uint16_t);
                const auto maxEntries = (static_cast<std::size_t>(length) - sizeof(std::size_t)) / entrySize;
                if (size > maxEntries) {
                    REX::WARN("Serialization: clamping BDMG entry count from {} to {}.", size, maxEntries);
                    size = maxEntries;
                }

                for (std::size_t i = 0; i < size; ++i) {
                    std::uint32_t uid;
                    std::uint16_t dmg;
                    if (a_intfc->ReadRecordData(&uid, sizeof(uid)) != sizeof(uid) || a_intfc->ReadRecordData(&dmg, sizeof(dmg)) != sizeof(dmg)) {
                        storage.invalid = true;
                        REX::WARN("Serialization: truncated BDMG entry {}.", i);
                        break;
                    }
                    g_baseDamageCache[uid] = dmg;
                }
            } else if (type == 'DMGF') {
                // DamageFormula is installation configuration. Consume legacy
                // save data for forward iteration, but never let an old save
                // override the current JSON provider.
                std::uint32_t remaining = length;
                char discard[256]{};
                while (remaining > 0) {
                    const auto chunk = (std::min)(remaining, static_cast<std::uint32_t>(sizeof(discard)));
                    if (a_intfc->ReadRecordData(discard, chunk) != chunk) {
                        REX::WARN("Serialization: failed to consume legacy DMGF record ({} bytes).", length);
                        break;
                    }
                    remaining -= chunk;
                }
                REX::INFO("Serialization: ignored legacy DMGF record; JSON remains authoritative.");
            }
        }
        if (!sawStates) CS_LOG("[CSF][StateSave] R57 load records=0 pending=0");
        ResetWeaponFaultState();
        g_isWeaponDrawn.store(false);
        g_isRepairMenuOpen.store(false);
        g_hoveredObject.store(nullptr);
        g_hoveredStackIndex.store(0);
        g_hoveredSelectedIndex.store(0);
        g_highlightedItem.store(nullptr);
        g_highlightedStack.store(nullptr);
        g_pipboyHighlightedUID.store(0);
        g_pipboyTransitionTimer.store(0);
        g_hoveredHandleID.store(0);
        Repair::ResetRuntimeState();
        ScriptEvents::Reset();
    }

    void ResetLegacyConditionStorage()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        REX::INFO("[CSF][Migration] R47 reset CNDF={} BDMG={} invalid={} reset={}",
            storage.normalized, storage.legacy, storage.invalid, player && storage.ShouldReset());
        if (!player || !LegacyCondition::Consume(storage)) return;

        const auto equipment = [](RE::TESBoundObject* obj) {
            return obj && (obj->As<RE::TESObjectWEAP>() || obj->As<RE::TESObjectARMO>());
        };
        const auto excluded = [](RE::TESBoundObject* obj, RE::ExtraDataList* extra) {
            if (auto* weapon = obj->As<RE::TESObjectWEAP>()) return GetProfileForWeapon(weapon, extra).isExcluded;
            return GetProfileForArmor(obj->As<RE::TESObjectARMO>(), extra).isExcluded;
        };
        std::unordered_map<RE::TESObjectREFR*, RE::ObjectRefHandle> owners;
        std::unordered_map<RE::TESObjectREFR*, RE::ObjectRefHandle> world;
        owners.emplace(player, player->GetHandle());
        if (auto* inventory = RE::BGSInventoryInterface::GetSingleton()) {
            for (const auto& agent : inventory->agentArray) {
                if (auto owner = agent.itemOwner.get())
                    owners.try_emplace(owner.get(), owner->GetHandle());
            }
        }
        // Collect handles first. Inventory writes may change the lists being traversed.
        if (auto* game = RE::TES::GetSingleton()) {
            game->ForEachReference([&](RE::TESObjectREFR* ref) {
                if (ref && !ref->IsDeleted() && !ref->IsDisabled()) {
                    if (ref->inventoryList) owners.try_emplace(ref, ref->GetHandle());
                    if (equipment(ref->GetObjectReference()) && ref->extraList &&
                        ref->extraList->GetByType<RE::ExtraHealth>())
                        world.try_emplace(ref, ref->GetHandle());
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }

        std::size_t applied{}, matched{}, merged{}, unchanged{}, stale{}, failed{}, loose{};
        for (const auto& [ref, handle] : owners) {
            const auto owner = handle.get();
            if (!owner || owner.get() != ref || !owner->inventoryList) continue;
            const auto* ownership = ref == player ? nullptr : owner->GetOwner();
            const bool full = ref == player || (ownership && (ownership == player ||
                ownership == player->GetObjectReference()));
            std::vector<fusionframework::condition::EquipmentSelection> candidates;
            for (const auto& item : owner->inventoryList->data) {
                if (!equipment(item.object) || !GetItemFlagsRaw(item.object).enableDurabilitySystem) continue;
                std::uint32_t index{};
                for (auto stack = item.stackData; stack; stack = stack->nextStack, ++index) {
                    if (!full && (!stack->extra || !stack->extra->GetByType<RE::ExtraHealth>())) continue;
                    if (excluded(item.object, stack->extra.get())) continue;
                    auto selected = fusionframework::condition::SelectEquipment(*owner, item.object, index);
                    if (selected && selected->stack.get() == stack.get()) candidates.push_back(std::move(*selected));
                    else ++stale;
                }
            }
            for (const auto& candidate : candidates) {
                const auto current = fusionframework::condition::RefreshSelection(candidate);
                if (!current || current->count != candidate.count || current->health != candidate.health) {
                    ++stale;
                    continue;
                }
                const float target = full ? 1.0f : GenerateInitialDurabilityCondition(current->object, true, owner.get());
                if (current->health == target && current->stack->extra &&
                    current->stack->extra->GetByType<RE::ExtraHealth>()) {
                    ++unchanged;
                    continue;
                }
                const auto before = CountMatchingStacks(*owner, *current, target);
                const auto written = fusionframework::condition::WriteCondition(*current, target);
                if (!written.applied) ++failed;
                else {
                    ++applied;
                    if (written.selected && written.selected->health == target) ++matched;
                    else if (!written.selected) {
                        const auto after = CountMatchingStacks(*owner, *current, target);
                        const bool verified = LegacyCondition::VerifiedMerge(before, after, current->count);
                        if (verified) ++merged;
                        CS_LOG("[CSF][Migration] merge owner={:08X} form={:08X} verified={} stacks={}->{} total={}->{} original={}->{} targetCount={}->{}",
                            owner->GetFormID(), current->object->GetFormID(), verified, before.stacks, after.stacks,
                            before.total, after.total, before.original, after.original, before.target, after.target);
                    }
                }
                CS_LOG("[CSF][Migration] owner={:08X} form={:08X} full={} count={} before={} target={} applied={} observed={}",
                    owner->GetFormID(), current->object->GetFormID(), full, current->count, current->health, target,
                    written.applied, written.selected ? written.selected->health : -1.0f);
            }
        }
        for (const auto& [ref, handle] : world) {
            const auto item = handle.get();
            if (!item || item.get() != ref || !item->extraList) continue;
            auto* base = item->GetObjectReference();
            if (!equipment(base) || !GetItemFlagsRaw(base).enableDurabilitySystem ||
                excluded(base, item->extraList.get())) continue;
            const auto target = GenerateInitialDurabilityCondition(base, true, nullptr);
            if (SetExistingEngineHealth(*item->extraList, target)) ++loose;
            else ++failed;
        }
        REX::INFO("[CSF][Migration] reset owners={} applied={} matched={} merged={} unverified={} unchanged={} world={} stale={} failed={}",
            owners.size(), applied, matched, merged, applied - matched - merged, unchanged, loose, stale, failed);
    }

    void RegisterSerialization(const F4SE::SerializationInterface* a_intfc)
    {
        a_intfc->SetUniqueID('CNDS');
        a_intfc->SetRevertCallback(OnRevert);
        a_intfc->SetSaveCallback(OnSave);
        a_intfc->SetLoadCallback(OnLoad);
    }

    // =========================================================================
    // 读档后同步武器拔出状态 & UI
    // =========================================================================

    void SyncAfterGameLoad()
    {
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        // 1. 通过 ActorState 直接读取武器拔出状态
        bool isDrawn = player->GetWeaponMagicDrawn();
        g_isWeaponDrawn.store(isDrawn);
        RestoreStates(*player);

    }
}
