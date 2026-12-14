#include "pch.h"
#include <fusionframework/Condition.h>
#include <fusionhud/Abi.h>
#include "RepairSystem.h"
#include "../FusionHudCondition.h"
#include "RepairName.h"
#include "QuickRepair.h"
#include <fusionframework/Translations.h>
#include "../ConditionCore.h"
#include "../ConditionUI.h"
#include "../ProfileManager.h" 
#include "../ConditionWorkbench.h"
#include "../Translation.h"

#include <nlohmann/json.hpp>
using json = nlohmann::json;
#include <fstream>
#include <filesystem>
#include <cstdio> 

#include <algorithm>
#include <string>
#include <cstdint>
#include <thread>
#include <chrono>
#include <utility>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <vector>
#include <sstream>
#include <iomanip>

namespace ConditionSystem::Repair
{
    std::atomic<RE::TESBoundObject*> g_lockedTargetObject{ nullptr };
    std::atomic<RE::BGSInventoryItem::Stack*> g_lockedTargetStack{ nullptr };

    struct LedgerEntry {
        std::uint32_t objectFormID{ 0 };
        std::uint32_t stackIndex{ 0xFFFFFFFFu };
        bool isWeapon{ false };
        bool isKit{ false };
    };

    std::shared_mutex g_ledgerMutex;
    std::unordered_map<std::uint16_t, LedgerEntry> g_sessionLedger;
    std::uint16_t g_ledgerCounter = 1;

    std::mutex g_deletionMutex;
    struct PendingDeletion {
        std::uint32_t objectFormID{ 0 };
        std::uint32_t stackIndex{ 0xFFFFFFFFu };
    };
    std::vector<PendingDeletion> g_pendingDeletions;
    std::atomic<std::uint64_t> g_deletionGeneration{ 0 };

    std::vector<ConditionSystem::RepairKitProfile> g_repairKitProfiles;
    std::shared_mutex g_kitMutex;

    static std::uint32_t GetStackIndex(RE::BGSInventoryItem* a_item, RE::BGSInventoryItem::Stack* a_stack)
    {
        if (!a_item || !a_stack) return 0xFFFFFFFFu;

        std::uint32_t index = 0;
        for (auto stack = a_item->stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
            if (stack == a_stack) return index;
        }

        return 0xFFFFFFFFu;
    }

    static RE::BGSInventoryItem::Stack* GetStackByIndexSafe(RE::BGSInventoryItem& a_item, std::uint32_t a_stackIndex)
    {
        auto stack = a_item.stackData.get();
        while (stack && a_stackIndex-- > 0) {
            stack = stack->nextStack.get();
        }
        return stack;
    }

    static bool ResolveLedgerEntry(const LedgerEntry& a_entry, RE::BGSInventoryItem*& a_item, RE::BGSInventoryItem::Stack*& a_stack)
    {
        a_item = nullptr;
        a_stack = nullptr;
        if (a_entry.objectFormID == 0) return false;

        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return false;

        for (auto& item : player->inventoryList->data) {
            if (!item.object || item.object->GetFormID() != a_entry.objectFormID) continue;
            a_item = &item;
            if (a_entry.stackIndex != 0xFFFFFFFFu) {
                a_stack = GetStackByIndexSafe(item, a_entry.stackIndex);
                if (!a_stack) {
                    a_item = nullptr;
                    return false;
                }
            }
            return true;
        }
        return false;
    }

    void ResetRuntimeState()
    {
        g_lockedTargetObject.store(nullptr);
        g_lockedTargetStack.store(nullptr);
        {
            std::unique_lock<std::shared_mutex> lock(g_ledgerMutex);
            g_sessionLedger.clear();
            g_ledgerCounter = 1;
        }
        {
            std::lock_guard<std::mutex> lock(g_deletionMutex);
            g_pendingDeletions.clear();
            g_deletionGeneration.fetch_add(1);
        }
    }

    static std::string LocalizedName(const char* name)
    {
        if (!name || !*name) return LOC("$CSF_UnnamedItem");
        return *name == '$' ? LOC(name) : std::string(name);
    }

    std::string GetSafeName(RE::TESBoundObject* a_obj, RE::BGSInventoryItem::Stack* a_stack) {
        if (!a_obj) return LOC("$CSF_UnnamedItem");

        if (a_stack && a_stack->extra) {
            auto textData = a_stack->extra->GetByType<RE::ExtraTextDisplayData>();
            if (!textData && a_stack->extra->GetByType<RE::ExtraInstanceData>()) {
                textData = ::ConditionSystem::SafeCreateExtraData<RE::ExtraTextDisplayData>(RE::EXTRA_DATA_TYPE::kTextDisplayData);
                if (textData) a_stack->extra->AddExtra(textData);
            }
            if (textData) {
                if (textData->displayName.c_str() && strlen(textData->displayName.c_str()) > 0) return LocalizedName(textData->displayName.c_str());
                auto dynName = textData->GetDisplayName(a_obj);
                if (dynName.c_str() && strlen(dynName.c_str()) > 0) return LocalizedName(dynName.c_str());
            }
        }
        auto fullNameObj = a_obj->As<RE::TESFullName>();
        if (fullNameObj && fullNameObj->GetFullName()) return LocalizedName(fullNameObj->GetFullName());
        return LOC("$CSF_UnnamedItem");
    }

    void LoadRepairKitProfiles() {
        std::unique_lock<std::shared_mutex> lock(g_kitMutex);
        g_repairKitProfiles.clear();
        auto dirKits = "Data\\F4SE\\Plugins\\ConditionSystemFramework\\Repair\\RepairKits";
        std::error_code ec;
        if (!std::filesystem::exists(dirKits, ec)) std::filesystem::create_directories(dirKits, ec);
        ::ConditionSystem::LoadRepairKitProfilesFromTemplate(g_repairKitProfiles);
    }

    ConditionSystem::RepairKitProfile GetRepairKitProfile(RE::TESBoundObject* a_kit) {
        if (!a_kit) return ConditionSystem::RepairKitProfile();
        std::shared_lock<std::shared_mutex> lock(g_kitMutex);
        for (const auto& profile : g_repairKitProfiles) {
            if (std::find(profile.formIDs.begin(), profile.formIDs.end(), a_kit->GetFormID()) != profile.formIDs.end()) return profile;
            for (const auto& kwd : profile.keywords) if (::ConditionSystem::HasKeywordString(a_kit, nullptr, kwd)) return profile;
        }
        return ConditionSystem::RepairKitProfile();
    }

    RepairAmountData CalculateRepairAmount(const ConditionSystem::RepairKitProfile& a_profile) {
        RepairAmountData data;
        data.isFlatPoints = a_profile.useFlatPoints;
        data.value = data.isFlatPoints ? a_profile.baseRepairPoints : a_profile.baseRepairPercent;
        return data;
    }

    bool ApplyRepairKitProfile(RE::Actor* a_actor, const ConditionSystem::RepairKitProfile& a_profile)
    {
        if (!a_actor || !a_profile.isValid || (!a_profile.canRepairWeapon && !a_profile.canRepairArmor)) return false;
        const auto amount = CalculateRepairAmount(a_profile);
        bool repaired = false;
        if (a_profile.canRepairWeapon)
            repaired |= RepairEquippedWeaponLogic(a_actor, amount, a_profile.maxConditionLimit);
        if (a_profile.canRepairArmor)
            repaired |= SmartCascadeArmorRepair(a_actor, amount, a_profile.maxConditionLimit);
        return repaired;
    }

    void ProcessPendingDeletions() {
        const auto generation = g_deletionGeneration.load();
        std::vector<PendingDeletion> pending;
        { std::lock_guard<std::mutex> lock(g_deletionMutex); if (g_pendingDeletions.empty()) return; pending = g_pendingDeletions; g_pendingDeletions.clear(); }
        if (auto task = F4SE::GetTaskInterface()) {
            task->AddTask([pending, generation]() {
                if (generation != g_deletionGeneration.load()) return;
                auto p = RE::PlayerCharacter::GetSingleton();
                if (p && p->inventoryList) {
                    for (const auto& pendingEntry : pending) {
                        auto rawForm = RE::TESForm::GetFormByID(pendingEntry.objectFormID);
                        auto object = rawForm ? rawForm->As<RE::TESBoundObject>() : nullptr;
                        if (!object) continue;

                        RE::TESObjectREFR::RemoveItemData rmData(object, 1);
                        std::uint32_t matIdx = 0; bool found = false;
                        for (auto& item : p->inventoryList->data) {
                            if (item.object == object) {
                                if (pendingEntry.stackIndex == 0xFFFFFFFFu) {
                                    found = true;
                                    break;
                                }
                                if (GetStackByIndexSafe(item, pendingEntry.stackIndex)) {
                                    found = true;
                                    matIdx = pendingEntry.stackIndex;
                                }
                                break;
                            }
                        }
                        if (found) { rmData.stackData.push_back(matIdx); p->RemoveItem(rmData); }
                    }
                }
                });
        }
    }

    static void EnsureRepairCondition(RE::Actor* a_owner, RE::TESBoundObject* a_object,
        RE::BGSInventoryItem::Stack* a_stack)
    {
        // The initializer itself preserves every existing CSF condition and
        // only initializes missing health or the engine's default sentinel.
        ConditionSystem::WakeUpAndRandomizeSingleStack(a_object, a_stack, false, a_owner);
    }

    bool RepairEquippedWeaponLogic(RE::Actor* a_actor, RepairAmountData a_amount, float a_materialLimit) {
        if (!a_actor || !a_actor->inventoryList) return false;
        if (!std::isfinite(a_amount.value) || a_amount.value <= 0.0f) return false;
        bool repaired = false;

        for (auto& item : a_actor->inventoryList->data) {
            if (item.object && item.object->Is(RE::ENUM_FORM_ID::kWEAP)) { // 修正为新版枚举
                if (!ConditionSystem::GetItemFlags(item.object).enableDurabilitySystem) continue;

                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    if (!stack->IsEquipped()) continue;
                    EnsureRepairCondition(a_actor, item.object, stack);
                    if (stack->extra) {
                        auto healthExtra = stack->extra->GetByType<RE::ExtraHealth>();
                        float realPct = 1.0f;
                        if (healthExtra) {
                            realPct = ConditionSystem::NormalizeCondition(item.object, healthExtra->health);
                        }

                        float finalMaxLimit = ConditionSystem::GetRepairKitLimit(a_materialLimit);

                        float amountToAdd = a_amount.value;
                        float maxDura = ConditionSystem::GetEffectiveMaxDurability(item.object, stack->extra.get());
                        if (!std::isfinite(maxDura) || maxDura <= 0.0f) continue;

                        if (a_amount.isFlatPoints) {
                            amountToAdd = maxDura > 0.0f ? (a_amount.value / maxDura) : 0.0f;
                        }

                        if (realPct < finalMaxLimit - 0.005f) {
                            float newTotal = realPct + amountToAdd;
                            if (newTotal > finalMaxLimit) newTotal = finalMaxLimit;

                            float currentPts = std::round(newTotal * maxDura);
                            float alignedPercent = currentPts / maxDura;
                            const auto identity = ConditionSystem::BuildWeaponInstanceIdentity(item.object->As<RE::TESObjectWEAP>(), stack);
                            if (!ConditionSystem::WriteConditionToFramework(*a_actor, item.object, stack,
                                    ConditionSystem::NormalizeCondition(item.object, alignedPercent))) continue;
                            repaired = true;

                            float jamThreshold = ConditionSystem::g_mcmSettings.jamThreshold.load();
                            if (alignedPercent > jamThreshold) {
                                if (ConditionSystem::ClearWeaponFault(identity)) {
                                    ConditionSystem::ConditionUI::ShowUnjammingUI(false);
                                }
                            }
                        }
                    }
                }
            }
        }
        return repaired;
    }

    bool SmartCascadeArmorRepair(RE::Actor* a_actor, RepairAmountData a_amount, float a_materialLimit) {
        if (!a_actor || !a_actor->inventoryList) return false;
        if (!std::isfinite(a_amount.value) || a_amount.value <= 0.0f) return false;

        struct ArmorData { RE::BGSInventoryItem::Stack* stack; float totalHealth; RE::TESBoundObject* obj; };
        std::vector<ArmorData> armorStacks;

        for (auto& item : a_actor->inventoryList->data) {
            if (item.object && item.object->Is(RE::ENUM_FORM_ID::kARMO)) { // 修正为新版枚举

                if (ConditionSystem::HasKeywordString(item.object, nullptr, "ArmorTypePower")) continue;
                if (!ConditionSystem::GetItemFlags(item.object).enableDurabilitySystem) continue;

                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    bool isEffectivelyEquipped = stack->IsEquipped() || stack->flags.any(RE::BGSInventoryItem::Stack::Flag::kInvShouldEquip); // Flags -> Flag

                    if (!isEffectivelyEquipped) continue;
                    EnsureRepairCondition(a_actor, item.object, stack);
                    if (stack->extra) {
                        auto hExtra = stack->extra->GetByType<RE::ExtraHealth>();
                        float realPct = 1.0f;
                        if (hExtra) {
                            realPct = ConditionSystem::NormalizeCondition(item.object, hExtra->health);
                        }

                        float finalMaxLimit = ConditionSystem::GetRepairKitLimit(a_materialLimit);

                        if (realPct < finalMaxLimit - 0.005f) {
                            armorStacks.push_back({ stack, realPct, item.object });
                        }
                    }
                }
            }
        }
        if (armorStacks.empty()) return false;

        bool repaired = false;
        if (a_amount.isFlatPoints) {
            float poolPoints = a_amount.value;
            while (poolPoints > 0.001f && !armorStacks.empty()) {
                std::sort(armorStacks.begin(), armorStacks.end(), [](auto& a, auto& b) { return a.totalHealth < b.totalHealth; });
                auto& lowest = armorStacks.front();

                float finalMaxLimit = ConditionSystem::GetRepairKitLimit(a_materialLimit);
                float maxDura = ConditionSystem::GetEffectiveMaxDurability(
                    lowest.obj, lowest.stack->extra ? lowest.stack->extra.get() : nullptr);

                float missingPct = finalMaxLimit - lowest.totalHealth;
                if (missingPct <= 0.0f || !std::isfinite(maxDura) || maxDura <= 0.0f) {
                    armorStacks.erase(armorStacks.begin());
                    continue;
                }

                float missingPts = missingPct * maxDura;
                float ptsToApply = (std::min)(poolPoints, missingPts);
                float pctToApply = ptsToApply / maxDura;

                const float newTotal = lowest.totalHealth + pctToApply;
                float currentPts = std::round(newTotal * maxDura);
                float alignedPercent = currentPts / maxDura;
                if (!ConditionSystem::WriteConditionToFramework(*a_actor, lowest.obj, lowest.stack,
                        ConditionSystem::NormalizeCondition(lowest.obj, alignedPercent))) {
                    armorStacks.erase(armorStacks.begin());
                    continue;
                }
                lowest.totalHealth = alignedPercent;
                poolPoints -= ptsToApply;
                repaired = true;

                if (alignedPercent >= finalMaxLimit - 0.001f) armorStacks.erase(armorStacks.begin());
            }
        }
        else {
            float a_repairPool = a_amount.value;
            while (a_repairPool > 0.001f && !armorStacks.empty()) {
                std::sort(armorStacks.begin(), armorStacks.end(), [](auto& a, auto& b) { return a.totalHealth < b.totalHealth; });
                auto& lowest = armorStacks.front();

                float finalMaxLimit = ConditionSystem::GetRepairKitLimit(a_materialLimit);
                float maxDura = ConditionSystem::GetEffectiveMaxDurability(
                    lowest.obj, lowest.stack->extra ? lowest.stack->extra.get() : nullptr);
                if (!std::isfinite(maxDura) || maxDura <= 0.0f) {
                    armorStacks.erase(armorStacks.begin());
                    continue;
                }

                float toApply = (std::min)(a_repairPool, finalMaxLimit - lowest.totalHealth);
                if (toApply <= 0.0f) {
                    armorStacks.erase(armorStacks.begin());
                    continue;
                }

                const float newTotal = lowest.totalHealth + toApply;
                float currentPts = std::round(newTotal * maxDura);
                float alignedPercent = currentPts / maxDura;
                if (!ConditionSystem::WriteConditionToFramework(*a_actor, lowest.obj, lowest.stack,
                        ConditionSystem::NormalizeCondition(lowest.obj, alignedPercent))) {
                    armorStacks.erase(armorStacks.begin());
                    continue;
                }
                lowest.totalHealth = alignedPercent;
                a_repairPool -= toApply;
                repaired = true;
                if (alignedPercent >= finalMaxLimit - 0.001f) armorStacks.erase(armorStacks.begin());
            }
        }
        return repaired;
    }

    class RepairKitEquipSink : public RE::BSTEventSink<RE::ActorEquipManagerEvent::Event>
    {
    public:
        static RepairKitEquipSink* GetSingleton() { static RepairKitEquipSink singleton; return &singleton; }

        RE::BSEventNotifyControl ProcessEvent(const RE::ActorEquipManagerEvent::Event& a_event, RE::BSTEventSource<RE::ActorEquipManagerEvent::Event>*) override {
            if (!a_event.actorAffected) return RE::BSEventNotifyControl::kContinue;
            auto player = RE::PlayerCharacter::GetSingleton();
            if (a_event.actorAffected != player) return RE::BSEventNotifyControl::kContinue;

            auto baseForm = a_event.itemAffected ? a_event.itemAffected->object : nullptr;
            if (!baseForm) return RE::BSEventNotifyControl::kContinue;

            bool isEquipped = (a_event.changeType == RE::ActorEquipManagerEvent::Type::kEquip);

            if (baseForm->Is(RE::ENUM_FORM_ID::kARMO)) {
                // Equip events can leave Actor::armorRating cached from the
                // previous loadout. Rebuild it on the game task thread.
                ConditionSystem::QueuePlayerArmorRatingRefresh(true);
            }

            if (baseForm->Is(RE::ENUM_FORM_ID::kWEAP)) {
                if (isEquipped) {
                    ConditionSystem::WeaponInstanceIdentity activeWeapon{};
                    auto weapon = baseForm->As<RE::TESObjectWEAP>();
                    for (auto& item : player->inventoryList->data) {
                        if (item.object == baseForm) {
                            for (auto s = item.stackData.get(); s; s = s->nextStack.get()) {
                                if (s->IsEquipped()) {
                                    activeWeapon = ConditionSystem::BuildWeaponInstanceIdentity(weapon, s);
                                    break;
                                }
                            }
                        }
                    }
                    ConditionSystem::SetActiveWeaponInstance(activeWeapon);
                }
                else {
                    ConditionSystem::SetActiveWeaponInstance({});
                    ConditionSystem::ConditionUI::ShowUnjammingUI(false);
                }
            }

            if (isEquipped && baseForm->Is(RE::ENUM_FORM_ID::kALCH)) {
                auto boundObj = baseForm->As<RE::TESBoundObject>();
                if (boundObj) {
                    auto profile = GetRepairKitProfile(boundObj);
                    if (profile.isValid) {
                        const bool didRepair = ApplyRepairKitProfile(player, profile);

                        if (didRepair) {
                            RE::SendHUDMessage::ShowHUDMessage("$CSF_ToolRepairDone", "UIPipBoySDCardEquip", true, true);
                            // 无需移除：kALCH 辅助品由引擎自动消耗
                        }
                        else {
                            RE::SendHUDMessage::ShowHUDMessage(
                                ConditionSystem::GetGameSettingText("sNoNeedToRepairMessage", "$CSF_ToolRepairNotNeeded"),
                                nullptr,
                                true,
                                true);
                            if (auto task = F4SE::GetTaskInterface()) {
                                task->AddTask([player, boundObj]() {
                                    if (player && boundObj) player->AddObjectToContainer(boundObj, nullptr, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
                                    });
                            }
                        }
                    }
                }
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    static RepairKitEquipSink g_equipEventSink;

    void RegisterEquipEventSink() {
        // Route equipment changes through the engine equipment manager.
        auto source = RE::ActorEquipManager::GetSingleton();
        if (source) source->RegisterSink(&g_equipEventSink);
    }

    uint32_t GetHudColor() {
        const auto readChannel = [](std::string_view a_name, std::int32_t a_fallback) {
            const auto setting = RE::GetINISetting(a_name);
            const auto value = setting ? setting->GetInt() : a_fallback;
            return static_cast<std::uint32_t>(std::clamp(value, 0, 255));
        };

        return (readChannel("iHUDColorR:Interface", 18) << 16) |
               (readChannel("iHUDColorG:Interface", 255) << 8) |
               readChannel("iHUDColorB:Interface", 21);
    }

    namespace
    {
        constexpr char kFusionRepairProvider[] = "ConditionSystemFramework";

        struct FusionRepairChoice {
            std::uint16_t id;
            std::string name;
            float condition;
            float after;
            RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> donor;
        };

        struct FusionRepairList {
            std::string title;
            float before{};
            float limit{};
            std::vector<FusionRepairChoice> choices;
        };

        const FUSIONHUD_Api* fusionRepairHost{};
        std::uint64_t fusionRepairRevision{};
        FusionRepairList fusionRepairList;
        std::optional<std::uint16_t> protectedChoice;
        bool fusionRepairBusy{};
        bool equippedRepair{};

        const char* RepairSource() { return equippedRepair ? "hotkey" : "pipboy"; }

        void ShowFusionRepair(bool rebuild = true, bool opening = false);
        void CloseFusionRepair(bool hide);
    }

    static float JuryRepairResult(float before, float added, float limit, float maximum)
    {
        if (!std::isfinite(before) || !std::isfinite(added) || !std::isfinite(limit) ||
            !std::isfinite(maximum) || maximum <= 0.0f || added <= 0.0f || limit <= before) return before;

        const float proposed = before + added;
        if (proposed >= limit) return limit;
        const float rounded = std::round(proposed * maximum) / maximum;
        return std::clamp(rounded, before, limit);
    }

    static void NotifyJuryTargetChanged(RE::TESBoundObject* object)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return;
        for (auto& item : player->inventoryList->data) {
            if (item.object != object) continue;
            Workbench::NotifyInventoryItemChanged(&item);
            return;
        }
    }

    static void BuildFusionList(FusionRepairList& native) {
        if (!ConditionSystem::g_mcmSettings.enablePipboyJuryRepair.load()) return;

        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return;

        RE::BSAutoReadLock invLock{ player->inventoryList->rwLock };

        RE::TESBoundObject* targetObj = g_lockedTargetObject.load();
        RE::BGSInventoryItem::Stack* targetStack = g_lockedTargetStack.load();
        if (!targetObj || !targetStack) return;

        RE::BGSInventoryItem* targetItem = nullptr;
        for (auto& item : player->inventoryList->data) { if (item.object == targetObj) { targetItem = &item; break; } }
        if (!targetItem) return;

        bool stackStillValid = false;
        for (auto s = targetItem->stackData.get(); s; s = s->nextStack.get()) {
            if (s == targetStack) { stackStillValid = true; break; }
        }
        if (!stackStillValid) return;

        bool isW = targetObj->Is(RE::ENUM_FORM_ID::kWEAP); // 修正为新版枚举
        { std::unique_lock<std::shared_mutex> lock(g_ledgerMutex); g_sessionLedger.clear(); g_ledgerCounter = 1; g_sessionLedger[0] = { targetObj->GetFormID(), GetStackIndex(targetItem, targetStack), isW, false }; }

        float targetMax = ::ConditionSystem::GetEffectiveMaxDurability(
            targetObj, targetStack->extra ? targetStack->extra.get() : nullptr);
        if (!std::isfinite(targetMax) || targetMax <= 0.0f) return;

        float targetTotalPct = 1.0f;
        if (targetStack->extra) {
            auto hExt = targetStack->extra->GetByType<RE::ExtraHealth>();
            if (hExt) targetTotalPct = ConditionSystem::NormalizeCondition(targetObj, hExt->health);
        }

        {
            native.title = GetSafeName(targetObj, targetStack);
            native.before = targetTotalPct;
            native.limit = GetJuryRepairLimit(targetObj, targetStack->extra.get());
        }
        const float juryLimit = native.limit;
        for (auto& item : player->inventoryList->data) {
            if (!item.object) continue;

            auto kitProf = ConditionSystem::g_mcmSettings.enableRepairKits.load() ? GetRepairKitProfile(item.object) : ConditionSystem::RepairKitProfile();
            if (kitProf.isValid && ((isW && kitProf.canRepairWeapon) || (!isW && kitProf.canRepairArmor))) {
                int pendingKitCount = 0;
                {
                    std::lock_guard<std::mutex> dLock(g_deletionMutex);
                    for (const auto& pending : g_pendingDeletions) {
                        if (pending.objectFormID == item.object->GetFormID() && pending.stackIndex == 0xFFFFFFFFu) pendingKitCount++;
                    }
                }

                std::uint32_t count = 0;
                for (auto s = item.stackData.get(); s; s = s->nextStack.get()) count += s->count;

                if (count > static_cast<std::uint32_t>(pendingKitCount)) {
                    std::uint32_t realCount = count - pendingKitCount;
                    RepairAmountData amtData = CalculateRepairAmount(kitProf);

                    float amtPct = amtData.value;
                    if (amtData.isFlatPoints) {
                        amtPct = targetMax > 0.0f ? (amtData.value / targetMax) : 0.0f;
                    }

                    const float finalMaxLimit = ConditionSystem::GetRepairKitLimit(kitProf.maxConditionLimit);
                    if (amtPct > 0.0f) native.limit = (std::max)(native.limit, finalMaxLimit);

                    std::uint16_t sID;
                    { std::unique_lock<std::shared_mutex> lock(g_ledgerMutex); sID = g_ledgerCounter++; g_sessionLedger[sID] = { item.object->GetFormID(), 0xFFFFFFFFu, isW, true }; }

                    std::string displayKitName = GetSafeName(item.object, item.stackData.get());

                    float previewPct = JuryRepairResult(targetTotalPct, amtPct, finalMaxLimit, targetMax);
                    {
                        if (amtPct > 0.0f && previewPct > targetTotalPct) {
                            native.choices.push_back({sID, displayKitName + " x" + std::to_string(realCount), -1.0f, previewPct, {}});
                        }
                        continue;
                    }
                }
                continue;
            }

            if (!item.object->Is(RE::ENUM_FORM_ID::kWEAP) && !item.object->Is(RE::ENUM_FORM_ID::kARMO)) continue; // 修正为新版枚举
            if (item.object->Is(RE::ENUM_FORM_ID::kWEAP) != isW) continue; // 修正为新版枚举
            if (!ConditionSystem::ShouldShowDurability(item.object)) continue;

            auto matFlags = ConditionSystem::GetItemFlags(item.object);
            if (!matFlags.enableDurabilitySystem) continue;

            int pendingKitCount = 0; std::vector<std::uint32_t> pendingStackIndices;
            {
                std::lock_guard<std::mutex> dLock(g_deletionMutex);
                for (const auto& pending : g_pendingDeletions) {
                    if (pending.objectFormID == item.object->GetFormID()) {
                        if (pending.stackIndex == 0xFFFFFFFFu) pendingKitCount++;
                        else pendingStackIndices.push_back(pending.stackIndex);
                    }
                }
            }

            for (auto s = item.stackData.get(); s; s = s->nextStack.get()) {
                if (item.object == targetObj && s == targetStack) continue;
                const auto currentStackIndex = GetStackIndex(&item, s);
                bool isPending = false; for (auto ps : pendingStackIndices) { if (ps == currentStackIndex) { isPending = true; break; } }
                if (isPending) continue;

                auto juryResult = ConditionSystem::EvaluateJuryRigging(targetObj, targetStack->extra.get(), item.object, s->extra.get());

                if (juryResult.allowed) {
                    float mTotalPct = 1.0f;
                    if (s->extra) {
                        auto mExt = s->extra->GetByType<RE::ExtraHealth>();
                        if (mExt) mTotalPct = ConditionSystem::NormalizeCondition(item.object, mExt->health);
                    }
                    if (mTotalPct <= 0.001f) continue;

                    std::string materialName = GetSafeName(item.object, s);
                    float matMax = ::ConditionSystem::GetEffectiveMaxDurability(
                        item.object, s->extra ? s->extra.get() : nullptr);

                    float efficiency = juryResult.efficiencyMult;
                    float add = (matMax * mTotalPct * efficiency) / targetMax;
                    if (add < 0.15f) add = 0.15f;

                    std::uint16_t sID; { std::unique_lock<std::shared_mutex> lock(g_ledgerMutex); sID = g_ledgerCounter++; g_sessionLedger[sID] = { item.object->GetFormID(), GetStackIndex(&item, s), isW, false }; }
                    float previewPct = JuryRepairResult(targetTotalPct, add, juryLimit, targetMax);
                    {
                        if (previewPct > targetTotalPct) {
                            FusionRepairChoice choice{sID, std::move(materialName), mTotalPct, previewPct, {}};
                            choice.donor.reset(s);
                            native.choices.push_back(std::move(choice));
                        }
                        continue;
                    }
                }
            }
        }
    }


    static void ApplyJuryRigging(const LedgerEntry& targetEntry, const LedgerEntry& matEntry,
        const fusionframework::condition::EquipmentSelection& selected, const FusionRepairChoice& choice, float previewBefore) {
        RE::BGSInventoryItem* targetItem = nullptr;
        RE::BGSInventoryItem::Stack* tStack = nullptr;
        if (!ResolveLedgerEntry(targetEntry, targetItem, tStack) || !targetItem || !tStack) return;

        RE::BGSInventoryItem* materialItem = nullptr;
        RE::BGSInventoryItem::Stack* mStack = nullptr;
        if (!ResolveLedgerEntry(matEntry, materialItem, mStack) || !materialItem) return;
        if (!matEntry.isKit && (!mStack || mStack == tStack || mStack != choice.donor.get() || !mStack->count)) return;
        auto* const targetObject = targetItem->object;
        auto* const materialObject = materialItem->object;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || selected.owner.get().get() != player || selected.object != targetObject || selected.stack.get() != tStack) return;
        if (matEntry.isKit && materialObject == targetObject) return;
        const auto materialCount = [player, materialObject]() {
            std::uint32_t count{};
            if (!player->inventoryList) return count;
            for (auto& item : player->inventoryList->data) {
                if (item.object != materialObject) continue;
                for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) count += stack->count;
                break;
            }
            return count;
        };
        const auto countBefore = materialCount();
        if (!countBefore) return;

        float tTotalPct = 1.0f;
        if (tStack->extra) {
            auto h = tStack->extra->GetByType<RE::ExtraHealth>();
            if (h) tTotalPct = ConditionSystem::NormalizeCondition(targetItem->object, h->health);
        }
        
        float added{};
        float finalMaxLimit{};
        float tMax = ::ConditionSystem::GetEffectiveMaxDurability(
            targetItem->object, tStack->extra ? tStack->extra.get() : nullptr);
        if (!std::isfinite(tMax) || tMax <= 0.0f) return;

        if (matEntry.isKit) {
            const auto kit = GetRepairKitProfile(materialObject);
            if (!kit.isValid || !(targetEntry.isWeapon ? kit.canRepairWeapon : kit.canRepairArmor)) return;
            const auto amount = CalculateRepairAmount(kit);
            added = amount.isFlatPoints ? amount.value / tMax : amount.value;
            finalMaxLimit = GetRepairKitLimit(kit.maxConditionLimit);
        } else {
            finalMaxLimit = GetJuryRepairLimit(targetObject, tStack->extra.get());
            float mMax = ::ConditionSystem::GetEffectiveMaxDurability(
                materialItem->object, mStack->extra ? mStack->extra.get() : nullptr);
            float mTotalPct = 1.0f;
            if (mStack->extra) {
                auto hExtra = mStack->extra->GetByType<RE::ExtraHealth>();
                if (hExtra) mTotalPct = ConditionSystem::NormalizeCondition(materialItem->object, hExtra->health);
            }

            if (mTotalPct != choice.condition || mTotalPct <= 0.001f) {
                REX::INFO("[CSF][JuryMenu] R56 cancel=donor_changed form={:08X}", matEntry.objectFormID);
                return;
            }
            auto juryResult = ConditionSystem::EvaluateJuryRigging(targetItem->object, tStack->extra.get(), materialItem->object, mStack->extra.get());
            if (!juryResult.allowed || !std::isfinite(mMax) || mMax <= 0.0f) return;
            float efficiency = juryResult.efficiencyMult;

            added = (mMax * mTotalPct * efficiency) / tMax;
            if (added < 0.15f) added = 0.15f;
        }

        const float alignedPercent = JuryRepairResult(tTotalPct, added, finalMaxLimit, tMax);
        if (tTotalPct != previewBefore || alignedPercent != choice.after || !(alignedPercent > tTotalPct)) {
            REX::INFO("[CSF][JuryMenu] R56 cancel=quote_changed before={} current={} preview={} now={}",
                previewBefore, tTotalPct, choice.after, alignedPercent);
            return;
        }

        const auto identity = targetEntry.isWeapon
            ? BuildWeaponInstanceIdentity(targetObject->As<RE::TESObjectWEAP>(), tStack) : WeaponInstanceIdentity{};
        const float encoded = NormalizeCondition(targetObject, alignedPercent);
        if (!(encoded > tTotalPct) || encoded != alignedPercent) return;
        const auto written = fusionframework::condition::WriteCondition(selected, encoded);
        if (!written.applied) return;
        auto* expected = tStack;
        g_lockedTargetStack.compare_exchange_strong(expected, written.selected ? written.selected->stack.get() : nullptr);

        if (targetEntry.isWeapon) {
            float jamThreshold = ConditionSystem::g_mcmSettings.jamThreshold.load();
            if (alignedPercent > jamThreshold) {
                if (ConditionSystem::ClearWeaponFault(identity)) {
                    ConditionSystem::ConditionUI::ShowUnjammingUI(false);
                }
            }
        }
        RE::TESObjectREFR::RemoveItemData removal(materialObject, 1);
        if (!matEntry.isKit) {
            // Framework writes may reorder or merge stacks, invalidating the menu index.
            std::uint32_t index = 0xFFFFFFFFu;
            if (player->inventoryList && (!written.selected || written.selected->stack.get() != choice.donor.get())) {
                for (auto& item : player->inventoryList->data) {
                    if (item.object != materialObject) continue;
                    index = GetStackIndex(&item, choice.donor.get());
                    break;
                }
            }
            if (index == 0xFFFFFFFFu || !choice.donor->count) {
                REX::WARN("[CSF][JuryMenu] R56 write=applied removal=skipped reason=donor_lost form={:08X}", matEntry.objectFormID);
                NotifyJuryTargetChanged(targetObject);
                return;
            }
            removal.stackData.push_back(index);
            if (g_mcmSettings.enableLogging.load())
                REX::INFO("[CSF][JuryMenu] R56 donor={:08X} oldIndex={} currentIndex={}", matEntry.objectFormID, matEntry.stackIndex, index);
        }
        player->RemoveItem(removal);
        if (g_mcmSettings.enableLogging.load())
            REX::INFO("[CSF][JuryMenu] R56 target={:08X} kit={} before={} after={} material={:08X} countBefore={} countAfter={}",
                targetEntry.objectFormID, matEntry.isKit, tTotalPct, encoded, matEntry.objectFormID, countBefore, materialCount());
        NotifyJuryTargetChanged(targetObject);
    }

    static bool IsProtectedFavoriteMaterial(const LedgerEntry& a_entry)
    {
        RE::BGSInventoryItem* item = nullptr;
        RE::BGSInventoryItem::Stack* stack = nullptr;
        return !a_entry.isKit && ResolveLedgerEntry(a_entry, item, stack) && stack && stack->extra && stack->extra->IsFavorite();
    }

    static bool IsProtectedLegendaryMaterial(const LedgerEntry& a_entry)
    {
        RE::BGSInventoryItem* item = nullptr;
        RE::BGSInventoryItem::Stack* stack = nullptr;
        return !a_entry.isKit && ResolveLedgerEntry(a_entry, item, stack) && stack && stack->extra && stack->extra->GetLegendaryMod() != nullptr;
    }

    static bool ShouldConfirmProtectedMaterial(const LedgerEntry& a_entry)
    {
        const bool warnFavorite = g_mcmSettings.confirmConsumeFavoriteMaterial.load() && IsProtectedFavoriteMaterial(a_entry);
        const bool warnLegendary = g_mcmSettings.confirmConsumeLegendaryMaterial.load() && IsProtectedLegendaryMaterial(a_entry);
        return warnFavorite || warnLegendary;
    }

    namespace
    {
        void CloseFusionRepair(bool hide)
        {
            const auto* host = std::exchange(fusionRepairHost, nullptr);
            if (!host) return;
            REX::INFO("[CSF][JuryMenu] source={} cleared revision={} hide={}", RepairSource(), fusionRepairRevision, hide);
            equippedRepair = false;
            fusionRepairBusy = false;
            protectedChoice.reset();
            fusionRepairList = {};
            g_isRepairMenuOpen.store(false);
            g_lockedTargetObject.store(nullptr);
            g_lockedTargetStack.store(nullptr);
            {
                std::unique_lock lock(g_ledgerMutex);
                g_sessionLedger.clear();
            }
            if (hide) host->repairHide(kFusionRepairProvider);
        }

        void ShowFusionRepair(bool rebuild, bool opening)
        {
            if (!fusionRepairHost) return;
            if (rebuild) {
                fusionRepairList = {};
                protectedChoice.reset();
                BuildFusionList(fusionRepairList);
            }
            if (fusionRepairList.title.empty()) {
                REX::INFO("[CSF][JuryMenu] source={} skipped reason=invalid_target", RepairSource());
                CloseFusionRepair(!opening);
                return;
            }
            const auto action = ResolveJuryMenu(opening, !fusionRepairList.choices.empty(),
                fusionRepairList.before, fusionRepairList.limit);
            if (action != JuryMenuAction::Show) {
                const bool capped = fusionRepairList.before >= fusionRepairList.limit;
                REX::INFO("[CSF][JuryMenu] source={} empty reason={} health={} limit={} opening={}",
                    RepairSource(), capped ? "at_limit" : "no_materials", fusionRepairList.before, fusionRepairList.limit, opening);
                CloseFusionRepair(action == JuryMenuAction::Close);
                if (action == JuryMenuAction::Close) return;
                const auto message = action == JuryMenuAction::AtLimit ? LOC("$CSF_RepairMaxLimit") :
                    fusionframework::translations::Text("$CSF_QuickRepairNoMaterials",
                        SimplifiedChinese(fusionframework::translations::ActiveLanguage()) ?
                            "没有可用的修理材料或维修套件。" : "No compatible repair materials or repair kits available.");
                RE::SendHUDMessage::ShowHUDMessage(message.c_str(), "UIActionDeny", true, true);
                return;
            }
            ++fusionRepairRevision;
            const auto title = LOC("$CSF_MCM_SectionJuryMenu") + " - " + fusionRepairList.title;
            const auto percent = [](float value) { return std::to_string(std::lround(value * 100.0f)) + "%"; };
            auto help = LOC("$CSF_CurrentCondition") + " " + percent(fusionRepairList.before) + "\n" + LOC("$CSF_JuryPreviewLegend");
            std::string notice;
            std::vector<FUSIONHUD_RepairRow> rows;
            std::vector<std::string> results;
            results.reserve(fusionRepairList.choices.size());
            for (const auto& choice : fusionRepairList.choices) {
                const bool enabled = !protectedChoice || *protectedChoice == choice.id;
                results.push_back(percent(choice.after));
                rows.push_back({sizeof(FUSIONHUD_RepairRow), choice.name.c_str(), choice.condition, enabled, results.back().c_str()});
                if (protectedChoice && enabled) {
                    auto* extra = choice.donor ? choice.donor->extra.get() : nullptr;
                    const bool favorite = extra && extra->IsFavorite();
                    const bool legendary = extra && extra->GetLegendaryMod();
                    notice = choice.name;
                    help = LOC(favorite && legendary ? "$CSF_JuryRiggingProtectedFavoriteLegendaryWarning" :
                        favorite ? "$CSF_JuryRiggingProtectedFavoriteWarning" : "$CSF_JuryRiggingProtectedLegendaryWarning");
                }
            }
            const FUSIONHUD_RepairFrame frame{sizeof(frame), fusionRepairRevision, title.c_str(), help.c_str(),
                notice.c_str(), static_cast<std::uint32_t>(rows.size()), rows.data(), 0,
                fusionRepairList.before, -1, nullptr};
            REX::INFO("[CSF][JuryMenu] source={} show revision={} rows={} opening={} protected={}",
                RepairSource(), fusionRepairRevision, rows.size(), opening, protectedChoice.has_value());
            fusionRepairHost->repairShow(kFusionRepairProvider, &frame);
        }
    }

    namespace
    {
        std::optional<fusionframework::condition::EquipmentSelection> MainHand(RE::PlayerCharacter& player)
        {
            if (!player.currentProcess || !player.inventoryList) return std::nullopt;
            RE::BGSObjectInstance equipped{nullptr, nullptr};
            player.GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
            return fusionframework::condition::SelectEquippedWeapon(player, equipped, 0);
        }

        void BeginRepair(const FUSIONHUD_Api& host,
            const fusionframework::condition::EquipmentSelection& selected, bool direct)
        {
            if (!g_mcmSettings.enablePipboyJuryRepair.load() || !GetItemFlags(selected.object).enableDurabilitySystem ||
                !host.repairShow || !host.repairHide || g_isRepairMenuOpen.exchange(true)) return;
            g_lockedTargetObject.store(selected.object);
            g_lockedTargetStack.store(selected.stack.get());
            equippedRepair = direct;
            fusionRepairHost = &host;
            REX::INFO("[CSF][JuryMenu] source={} requested form={:08X} health={}",
                RepairSource(), selected.object->GetFormID(), selected.health);
            ShowFusionRepair(true, true);
        }
    }

    void OpenEquippedRepair(const FUSIONHUD_Api& host)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !RE::UI::GetSingleton() || !player->currentProcess || !player->inventoryList) {
            REX::INFO("[CSF][QuickRepair] skipped reason=player_unavailable");
            return;
        }
        if (IsMenuTransitionActive() || g_isRepairMenuOpen.load() || !g_mcmSettings.enablePipboyJuryRepair.load()) {
            REX::INFO("[CSF][QuickRepair] skipped reason=blocked busy={} enabled={}",
                g_isRepairMenuOpen.load(), g_mcmSettings.enablePipboyJuryRepair.load());
            return;
        }
        const auto selected = MainHand(*player);
        if (!selected) {
            REX::INFO("[CSF][QuickRepair] skipped reason=no_main_hand_stack");
            return;
        }
        if (!GetItemFlags(selected->object).enableDurabilitySystem ||
            GetProfileForWeapon(selected->object->As<RE::TESObjectWEAP>(), selected->stack->extra.get()).isExcluded) {
            REX::INFO("[CSF][QuickRepair] skipped reason=unmanaged_or_excluded form={:08X}", selected->object->GetFormID());
            return;
        }
        BeginRepair(host, *selected, true);
    }

    void OpenFusionJuryRigging(const FUSIONHUD_Api& host, RE::TESBoundObject* object,
        const RE::ExtraDataList* extra, std::uint32_t stackIndex)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* tasks = F4SE::GetTaskInterface();
        if (!player || !tasks || !object) return;
        const auto selected = fusionframework::condition::SelectEquipment(*player, object, stackIndex);
        if (!selected || selected->stack->extra.get() != extra) return;

        tasks->AddTask([api = &host, selected] {
            auto* ui = RE::UI::GetSingleton();
            if (!ui || !ui->GetMenuOpen("PipboyMenu") || g_isRepairMenuOpen.load() ||
                !g_mcmSettings.enablePipboyJuryRepair.load()) return;
            const auto current = fusionframework::condition::RefreshSelection(*selected);
            if (current) BeginRepair(*api, *current, false);
        });
    }

    void FusionJuryRiggingAction(std::uint64_t revision, std::string_view action, std::uint32_t row)
    {
        if (!fusionRepairHost || (revision != fusionRepairRevision && !(action == "closed" && revision == 0))) return;
        if (action == "close" && protectedChoice) {
            protectedChoice.reset();
            ShowFusionRepair(false);
            return;
        }
        if (action == "closed" || action == "close") {
            CloseFusionRepair(action == "close");
            return;
        }
        if (fusionRepairBusy || action != "repair" || row >= fusionRepairList.choices.size()) return;
        const auto choice = fusionRepairList.choices[row];
        if (protectedChoice && *protectedChoice != choice.id) return;

        LedgerEntry targetEntry, materialEntry;
        {
            std::shared_lock lock(g_ledgerMutex);
            const auto target = g_sessionLedger.find(0);
            const auto material = g_sessionLedger.find(choice.id);
            if (target == g_sessionLedger.end() || material == g_sessionLedger.end()) return;
            targetEntry = target->second;
            materialEntry = material->second;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* object = g_lockedTargetObject.load();
        if (!player || !object) return;
        const auto selected = fusionframework::condition::SelectEquipment(*player, object, targetEntry.stackIndex);
        if (equippedRepair) {
            const auto equipped = MainHand(*player);
            if (!equipped || !selected || equipped->object != object || equipped->stack.get() != selected->stack.get() ||
                equipped->stack.get() != g_lockedTargetStack.load()) {
                REX::INFO("[CSF][QuickRepair] cancelled selection changed");
                CloseFusionRepair(true);
                return;
            }
            REX::INFO("[CSF][QuickRepair] confirmed main hand form={:08X} revision={} row={}", object->GetFormID(), revision, row);
        }
        if (!selected || selected->stack.get() != g_lockedTargetStack.load()) {
            CloseFusionRepair(true);
            return;
        }

        RE::BGSInventoryItem* materialItem = nullptr;
        RE::BGSInventoryItem::Stack* materialStack = nullptr;
        if (!ResolveLedgerEntry(materialEntry, materialItem, materialStack) ||
            (!materialEntry.isKit && (!choice.donor || materialStack != choice.donor.get()))) {
            ShowFusionRepair();
            return;
        }
        if (!protectedChoice && ShouldConfirmProtectedMaterial(materialEntry)) {
            protectedChoice = choice.id;
            ShowFusionRepair(false);
            return;
        }
        if (!g_mcmSettings.enablePipboyJuryRepair.load() ||
            (materialEntry.isKit && !g_mcmSettings.enableRepairKits.load())) {
            CloseFusionRepair(true);
            return;
        }

        REX::INFO("[CSF][JuryMenu] source={} apply form={:08X} revision={} row={} kit={}",
            RepairSource(), object->GetFormID(), revision, row, materialEntry.isKit);
        fusionRepairBusy = true;
        ApplyJuryRigging(targetEntry, materialEntry, *selected, choice, fusionRepairList.before);
        fusionRepairBusy = false;
        ShowFusionRepair();
    }


    void Papyrus_UseRepairKit(std::monostate, RE::Actor* akActor, RE::TESBoundObject* akKit) {
        if (!ConditionSystem::g_mcmSettings.enableRepairKits.load()) return;
        if (!akActor || !akKit) return;
        auto profile = GetRepairKitProfile(akKit);
        if (!profile.isValid) return;
        if (ApplyRepairKitProfile(akActor, profile)) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_KitUsed", "UIPipBoySDCardEquip", true, true);
            // 显式移除已使用的修理工具（Papyrus 路径不会触发引擎自动消耗）
            if (auto task = F4SE::GetTaskInterface()) {
                task->AddTask([akActor, akKit]() {
                    if (akActor && akKit) {
                        RE::TESObjectREFR::RemoveItemData rmData(akKit, 1);
                        akActor->RemoveItem(rmData);
                    }
                });
            }
        }
    }

    void Papyrus_OpenRepairMenu(std::monostate) {
        FusionHudCondition::OpenPipboyRepair();
    }

    namespace
    {
        struct EquippedWeaponStack
        {
            RE::TESBoundObject* object{ nullptr };
            RE::BGSInventoryItem::Stack* stack{ nullptr };
        };

        EquippedWeaponStack FindEquippedManagedWeapon(RE::Actor* a_actor)
        {
            if (!a_actor || !a_actor->inventoryList) return {};

            for (auto& item : a_actor->inventoryList->data) {
                if (!item.object || !item.object->Is(RE::ENUM_FORM_ID::kWEAP)) continue;
                if (!ConditionSystem::GetItemFlags(item.object).enableDurabilitySystem) continue;

                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    if (stack->IsEquipped()) return { item.object, stack };
                }
            }
            return {};
        }

    }

    bool Papyrus_IsConditionManaged(std::monostate, RE::TESBoundObject* a_item)
    {
        return a_item && ConditionSystem::GetItemFlags(a_item).enableDurabilitySystem;
    }

    float Papyrus_GetEquippedWeaponConditionPct(std::monostate, RE::Actor* a_actor)
    {
        const auto weapon = FindEquippedManagedWeapon(a_actor);
        if (!weapon.object || !weapon.stack) return -1.0f;
        return ConditionSystem::GetStackDurabilityPercent(weapon.object, weapon.stack) * 100.0f;
    }

    bool Papyrus_SetEquippedWeaponConditionPct(std::monostate, RE::Actor* a_actor, float a_percent)
    {
        if (!std::isfinite(a_percent)) return false;
        const auto weapon = FindEquippedManagedWeapon(a_actor);
        if (!weapon.object || !weapon.stack) return false;

        const float normalized = ConditionSystem::NormalizeCondition(weapon.object, a_percent / 100.0f);
        const auto identity = ConditionSystem::BuildWeaponInstanceIdentity(weapon.object->As<RE::TESObjectWEAP>(), weapon.stack);
        if (!ConditionSystem::WriteConditionToFramework(*a_actor, weapon.object, weapon.stack, normalized)) return false;

        if (normalized > ConditionSystem::g_mcmSettings.jamThreshold.load() &&
            ConditionSystem::ClearWeaponFault(identity)) {
            ConditionSystem::ConditionUI::ShowUnjammingUI(false);
        }

        return true;
    }

    bool Papyrus_ModEquippedWeaponConditionPct(std::monostate, RE::Actor* a_actor, float a_deltaPercent)
    {
        const float current = Papyrus_GetEquippedWeaponConditionPct({}, a_actor);
        return current >= 0.0f && Papyrus_SetEquippedWeaponConditionPct({}, a_actor, current + a_deltaPercent);
    }

    float Papyrus_GetEquippedArmorConditionPct(std::monostate, RE::Actor* a_actor)
    {
        if (!a_actor || !a_actor->inventoryList) return -1.0f;

        float total = 0.0f;
        std::uint32_t count = 0;
        for (auto& item : a_actor->inventoryList->data) {
            if (!item.object || !item.object->Is(RE::ENUM_FORM_ID::kARMO)) continue;
            if (!ConditionSystem::GetItemFlags(item.object).enableDurabilitySystem) continue;

            for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                if (!stack->IsEquipped()) continue;
                total += ConditionSystem::GetStackDurabilityPercent(item.object, stack);
                ++count;
                break;
            }
        }
        return count > 0 ? (total / static_cast<float>(count)) * 100.0f : -1.0f;
    }

    bool Papyrus_CanJuryRig(std::monostate, RE::TESBoundObject* a_target, RE::TESBoundObject* a_material)
    {
        return ConditionSystem::EvaluateJuryRigging(a_target, nullptr, a_material, nullptr).allowed;
    }

    bool RegisterPapyrusFunctions(RE::BSScript::IVirtualMachine* a_vm) {
        if (!a_vm) return false;
        a_vm->BindNativeMethod("WDF_NativeFunctions", "UseRepairKit", Papyrus_UseRepairKit);
        a_vm->BindNativeMethod("ConditionFramework", "OpenRepairMenu", Papyrus_OpenRepairMenu);
        a_vm->BindNativeMethod("ConditionFramework", "IsConditionManaged", Papyrus_IsConditionManaged);
        a_vm->BindNativeMethod("ConditionFramework", "GetEquippedWeaponConditionPct", Papyrus_GetEquippedWeaponConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "SetEquippedWeaponConditionPct", Papyrus_SetEquippedWeaponConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "ModEquippedWeaponConditionPct", Papyrus_ModEquippedWeaponConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "GetEquippedArmorConditionPct", Papyrus_GetEquippedArmorConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "CanJuryRig", Papyrus_CanJuryRig);
        return true;
    }
}
