#include "pch.h"
#include "../PapyrusEvents.h"
#include <fusionframework/Condition.h>
#include <fusionframework/InputHandlers.h>
#include <RE/P/PipboyManager.h>
#include <RE/I/Interface3D.h>
#include <RE/I/Inventory3DManager.h>
#include <RE/N/NiCamera.h>
#include <RE/N/NiUpdateData.h>
#include <fusionframework/ModelPreview.h>
#include <fusionhud/Provider.h>
#include "RepairSettlement.h"
#include "RepairSystem.h"
#include "VendorRepair.h"
#include "../InspectRepair.h"
#include "../FusionHudCondition.h"
#include "RepairName.h"
#include "QuickRepair.h"
#include <RE/I/IMessageBoxCallback.h>
#include <RE/M/MessageMenuManager.h>
#include <fusionframework/Translations.h>
#include "../ConditionCore.h"
#include "../ConditionHooks.h"
#include "../ConditionMath.h"
#include "../ConditionUI.h"
#include "../ProfileManager.h" 
#include "../ConditionWorkbench.h"
#include "../Translation.h"

#include <nlohmann/json.hpp>
using json = nlohmann::json;
#include <fstream>
#include <filesystem>
#include <cstdio> 

#include <RE/C/ControlMap.h>
#include <algorithm>
#include <array>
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

    static std::optional<fusionframework::condition::EquipmentSelection> targetSnapshot;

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
        targetSnapshot.reset();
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
                            ScriptEvents::Changed(a_actor, item.object, stack, realPct, NormalizeCondition(item.object, alignedPercent), "kit", true);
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
                ScriptEvents::Changed(a_actor, lowest.obj, lowest.stack, lowest.totalHealth, NormalizeCondition(lowest.obj, alignedPercent), "kit", true);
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
                ScriptEvents::Changed(a_actor, lowest.obj, lowest.stack, lowest.totalHealth, NormalizeCondition(lowest.obj, alignedPercent), "kit", true);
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

        std::string CountedName(std::string name, std::uint32_t count)
        {
            if (count > 1) name += " (" + std::to_string(count) + ")";
            return name;
        }

        struct FusionRepairChoice {
            std::uint16_t id;
            std::string name;
            float condition;
            float after;
            RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> donor;
            RE::BSTSmartPointer<RE::ExtraDataList> donorExtra{};
            std::uint32_t donorCount{};
            float overflow{}, marker{-1.f};
            std::uint32_t form{}, stackIndex{0xFFFFFFFFu};
        };

        struct FusionRepairList {
            std::string title;
            float before{};
            float limit{};
            std::array<float, 6> typedStats{};
            bool weapon{};
            float marker{};
            int fullValue{};
            std::vector<FusionRepairChoice> choices;
        };

        const FUSIONHUD_Api* fusionRepairHost{};
        std::uint64_t fusionRepairRevision{};
        FusionRepairList fusionRepairList;
        std::uint64_t nextPrompt{};
        std::uint64_t pendingPrompt{};

        bool MaterialLocked(RE::TESBoundObject* object, RE::ExtraDataList* extra)
        {
            const auto* api = fusionRepairHost;
            return api && FUSIONHUD_HAS(FUSIONHUD_Api, api, itemLocked) && api->itemLocked && api->itemLocked(object, extra);
        }

        MaterialProtection ProtectionOf(RE::TESBoundObject* object, RE::BGSInventoryItem::Stack* stack)
        {
            auto* extra = stack->extra.get();
            return {MaterialLocked(object, extra),
                stack->IsEquipped() || stack->flags.any(RE::BGSInventoryItem::Stack::Flag::kInvShouldEquip),
                extra && extra->IsFavorite(), extra && extra->GetLegendaryMod()};
        }

        // Kit rows aggregate stacks. Only count and remove unlocked units.
        std::uint32_t AvailableKits(RE::BGSInventoryItem& item, std::uint32_t* first)
        {
            std::uint32_t count = 0, index = 0;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
                if (!stack->count || MaterialLocked(item.object, stack->extra.get())) continue;
                if (first && !count) *first = index;
                count += stack->count;
            }
            return count;
        }
        bool fusionRepairBusy{};
        enum class Source { Pipboy, Hotkey, Script };
        Source source{};

        const char* RepairSource() { return source == Source::Script ? "papyrus" : source == Source::Hotkey ? "hotkey" : "pipboy"; }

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
            native.weapon = isW;
            if (source == Source::Pipboy) {
                native.marker = ConditionMarkerThreshold(targetObj);
                native.fullValue = targetStack->extra ? Hooks::UndamagedValue(targetObj, *targetStack->extra) :
                    targetItem->GetInventoryValue(GetStackIndex(targetItem, targetStack), false);
                RE::BSScrapArray<RE::BSTTuple<std::uint32_t, float>> parts;
                if (isW) RE::PipboyInventoryUtils::FillDamageTypeInfo(*targetItem, targetStack, parts);
                else RE::PipboyInventoryUtils::FillResistTypeInfo(*targetItem, targetStack, parts, 1.0f);
                for (const auto& part : parts) {
                    if (!part.first || !std::isfinite(part.second) || part.second <= 0) continue;
                    if (part.first <= native.typedStats.size()) native.typedStats[part.first - 1] += part.second;
                }
            }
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

                const auto count = AvailableKits(item, nullptr);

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
                            native.choices.push_back({sID, source == Source::Pipboy ? CountedName(displayKitName, realCount) : displayKitName + " x" + std::to_string(realCount), -1.0f, previewPct, {}});
                            native.choices.back().form = item.object->GetFormID();
                            native.choices.back().overflow = std::max(0.f, targetTotalPct + amtPct - finalMaxLimit);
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
                            choice.donorExtra = s->extra;
                            choice.donorCount = s->count;
                            choice.overflow = std::max(0.f, targetTotalPct + add - juryLimit);
                            choice.form = item.object->GetFormID();
                            choice.stackIndex = currentStackIndex;
                            choice.marker = ConditionMarkerThreshold(item.object);
                            native.choices.push_back(std::move(choice));
                        }
                        continue;
                    }
                }
            }
        }
    }


    static void ApplyJuryRigging(const LedgerEntry& targetEntry, const LedgerEntry& matEntry,
        const fusionframework::condition::EquipmentSelection& selected, const FusionRepairChoice& choice, float previewBefore, const MaterialProtection& protection) {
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
        const auto countBefore = MaterialUnits(*player, materialObject);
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
                CS_LOG("[CSF][JuryMenu] R56 cancel=donor_changed form={:08X}", matEntry.objectFormID);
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
            CS_LOG("[CSF][JuryMenu] R56 cancel=quote_changed before={} current={} preview={} now={}",
                previewBefore, tTotalPct, choice.after, alignedPercent);
            return;
        }

        const auto identity = targetEntry.isWeapon
            ? BuildWeaponInstanceIdentity(targetObject->As<RE::TESObjectWEAP>(), tStack) : WeaponInstanceIdentity{};
        const float encoded = NormalizeCondition(targetObject, alignedPercent);
        if (!(encoded > tTotalPct) || encoded != alignedPercent) return;
        if (matEntry.isKit ? !AvailableKits(*materialItem, nullptr) :
            protection.locked || ProtectionOf(materialObject, mStack) != protection) return;
        const auto written = fusionframework::condition::WriteCondition(selected, encoded);
        if (!written.applied) return;
        auto* expected = tStack;
        g_lockedTargetStack.compare_exchange_strong(expected, written.selected ? written.selected->stack.get() : nullptr);

        targetSnapshot = written.selected;
        const auto settle = [&](bool attempted) {
            if (VerifyRemoval(*player, materialObject, countBefore, written, tTotalPct, encoded, attempted)) return true;
            g_lockedTargetStack.store(nullptr);
            NotifyJuryTargetChanged(targetObject);
            return false;
        };
        RE::TESObjectREFR::RemoveItemData removal(materialObject, 1);
        if (matEntry.isKit) {
            std::uint32_t index{};
            if (!ResolveLedgerEntry(matEntry, materialItem, mStack) || !AvailableKits(*materialItem, &index)) {
                settle(false);
                return;
            }
            removal.stackData.push_back(index);
        } else {
            // Framework writes may reorder or merge stacks, invalidating the menu index.
            std::uint32_t index = 0xFFFFFFFFu;
            if (player->inventoryList && (!written.selected || written.selected->stack.get() != choice.donor.get())) {
                for (auto& item : player->inventoryList->data) {
                    if (item.object != materialObject) continue;
                    index = GetStackIndex(&item, choice.donor.get());
                    break;
                }
            }
            if (index == 0xFFFFFFFFu || choice.donor->count != choice.donorCount ||
                choice.donor->extra.get() != choice.donorExtra.get() ||
                ProtectionOf(materialObject, choice.donor.get()) != protection) {
                REX::WARN("[CSF][JuryMenu] R56 write=applied removal=skipped reason=donor_lost form={:08X}", matEntry.objectFormID);
                settle(false);
                return;
            }
            removal.stackData.push_back(index);
            if (g_mcmSettings.enableLogging.load())
                REX::INFO("[CSF][JuryMenu] R56 donor={:08X} oldIndex={} currentIndex={}", matEntry.objectFormID, matEntry.stackIndex, index);
        }
        if (MaterialUnits(*player, materialObject) != countBefore) {
            settle(false);
            return;
        }
        player->RemoveItem(removal);
        if (!settle(true)) return;
        ScriptEvents::Changed(player, targetObject, selected.stack.get(), tTotalPct, encoded, matEntry.isKit ? "kit" : "jury", true);
        if (targetEntry.isWeapon) {
            float jamThreshold = ConditionSystem::g_mcmSettings.jamThreshold.load();
            if (alignedPercent > jamThreshold) {
                if (ConditionSystem::ClearWeaponFault(identity)) {
                    ConditionSystem::ConditionUI::ShowUnjammingUI(false);
                }
            }
        }
        if (g_mcmSettings.enableLogging.load())
            REX::INFO("[CSF][JuryMenu] R56 target={:08X} kit={} before={} after={} material={:08X} countBefore={} countAfter={}",
                targetEntry.objectFormID, matEntry.isKit, tTotalPct, encoded, matEntry.objectFormID, countBefore, MaterialUnits(*player, materialObject));
        NotifyJuryTargetChanged(targetObject);
    }

    namespace
    {
        constexpr char juryId[] = "csf.jury-rigging";
        struct JuryMarks {
            bool equipped{}, locked{}, favorite{}, legendary{};
            std::string favoriteKey;
        };

        JuryMarks InventoryMarks(RE::TESBoundObject* object, RE::BGSInventoryItem::Stack* stack)
        {
            JuryMarks marks{};
            if (!object || !stack) return marks;
            auto* extra = stack->extra.get();
            marks.equipped = stack->IsEquipped();
            marks.locked = MaterialLocked(object, extra);
            if (!extra) return marks;
            marks.legendary = extra->GetLegendaryMod() != nullptr;
            marks.favorite = extra->IsFavorite();
            const auto* favorite = extra->GetByType<RE::ExtraFavorite>();
            const auto* controls = RE::ControlMap::GetSingleton();
            if (!favorite || !controls || favorite->quickkeyIndex < 0 || favorite->quickkeyIndex >= 12) return marks;
            const auto event = "Quickkey" + std::to_string(favorite->quickkeyIndex + 1);
            const auto key = controls->GetMappedKey(event, RE::INPUT_DEVICE::kKeyboard);
            if (key >= 0x30 && key <= 0x39) marks.favoriteKey = static_cast<char>(key);
            if (key >= 0x60 && key <= 0x69) marks.favoriteKey = static_cast<char>('0' + key - 0x60);
            return marks;
        }

        struct JuryRow {
            std::uint32_t token, index;
            std::string name, condition, result;
            float durability, after;
            float statScale;
            int value;
            float overflow, marker;
            std::uint32_t form, stackIndex;
            std::string icon;
            JuryMarks marks;
        };
        struct JuryView {
            JuryMarks marks;
            std::uint64_t revision, session;
            std::string target, before, accept, back, current, material, result;
            std::vector<JuryRow> rows;
            std::array<float, 6> typedStats{};
            RE::TESBoundObject* apparel{};
            RE::BSTSmartPointer<RE::ExtraDataList> apparelExtra;
            std::string icon;
            std::uint32_t form{};
            std::string limit, statLabel, heading, item, gain, cnd, price;
            float marker;
            int value;
            float durability;
            float statScale;
        };
        std::atomic<std::shared_ptr<const JuryView>> juryView;
        std::uint32_t nextToken{};

        class JuryBackHandler final : public RE::BSInputEventUser {
            bool held{};

            bool ShouldHandleEvent(const RE::InputEvent* event) override
            {
                const auto* button = event ? event->As<RE::ButtonEvent>() : nullptr;
                return button && button->device == RE::INPUT_DEVICE::kKeyboard &&
                    button->GetBSButtonCode() == RE::BS_BUTTON_CODE::kTab;
            }

            void OnButtonEvent(const RE::ButtonEvent* event) override
            {
                if (event->QJustPressed()) {
                    held = false;
                    if (event->disabled || !juryView.load()) return;
                    const auto* controls = RE::ControlMap::GetSingleton();
                    if (controls && controls->byTextEntryCount) return;
                    auto* ui = RE::UI::GetSingleton();
                    auto menu = ui ? ui->GetMenu<RE::PipboyMenu>() : nullptr;
                    if (!menu || !menu->OnStack() || menu->disableInputCounter || menu->showingModalMessage ||
                        menu->pipboyHiddenByAnotherMenu || ui->GetMenuOpen("Console") || ui->GetMenuOpen("PauseMenu") ||
                        ui->GetMenuOpen("MessageBoxMenu") || ui->GetMenuOpen("ExamineMenu")) return;
                    held = true;
                    CS_LOG("[CSF][JuryMenu] Tab intercepted");
                    JuryInput(nullptr, juryId, "back", 0);
                }
                // The page can disappear before the release reaches MenuControls.
                if (!held) return;
                auto* button = const_cast<RE::ButtonEvent*>(event);
                button->disabled = true;
                button->handled = RE::InputEvent::HANDLED_RESULT::kStop;
                if (!button->QPressed()) held = false;
            }
        } juryBack;

        class ApparelPreview final : public Scaleform::GFx::FunctionHandler {
            std::atomic<bool> queued{};
            std::atomic<std::uint64_t> readySession{};
            RE::TESBoundObject* requested{};
            std::uint64_t session{};
            unsigned frames{};
            unsigned lastRequest{};
            RE::BSFixedString enabledRenderer;
            fusionframework::ModelPreview standalone;
            bool usingStandalone{};
            bool inventoryEnabled{};

            void DisplayStandalone(const JuryView& view, bool flat)
            {
                if (!usingStandalone)
                    CS_LOG("[CSF][JuryMenu] standalone apparel form={:08X}", view.form);
                usingStandalone = true;
                const bool ready = standalone.Show(view.apparel, view.apparelExtra.get(),
                    flat ? .67f : .54f, flat ? .30f : .35f, "CSFJuryApparel",
                    RE::UI_DEPTH_PRIORITY::kStandard3DModel, flat ? .225f : .17f);
                if (ready && readySession.load() != view.session) {
                    auto* scene = RE::Interface3D::Renderer::GetByName("CSFJuryApparel");
                    if (scene && scene->nativeAspect && !scene->directionalLight) {
                        scene->Offscreen_SetDirectionalLight(0, 0, { 1.f, 1.f, 1.f }, 4.f);
                        if (auto* light = reinterpret_cast<RE::NiAVObject*>(scene->directionalLight)) {
                            light->local.rotate = scene->nativeAspect->world.rotate;
                            RE::NiUpdateData update;
                            light->Update(update);
                            scene->needsLightSetupOffscreen = true;
                        }
                    }
                }
                standalone.Display();
                readySession.store(ready ? view.session : 0);
            }

            void Display(const JuryView& view)
            {
                auto* ui = RE::UI::GetSingleton();
                auto menu = ui ? ui->GetMenu<RE::PipboyMenu>() : nullptr;
                auto* manager = RE::PipboyManager::GetSingleton();
                if (!menu || !manager || !menu->OnStack() || menu->pipboyHiddenByAnotherMenu ||
                    menu->showingModalMessage || menu->disableInputCounter || ui->GetMenuOpen("PauseMenu") ||
                    ui->GetMenuOpen("ExamineMenu") || ui->GetMenuOpen("LoadingMenu")) {
                    if (usingStandalone) standalone.Hide();
                    return;
                }

                auto& items = manager->inv3DModelManager;
                static_assert(offsetof(RE::Inventory3DManager, loadTask) == 0xA8);
                static_assert(offsetof(RE::Inventory3DManager, itemBase) == 0xE0);
                auto* scene = RE::Interface3D::Renderer::GetByName(items.str3DRendererName);
                ++frames;
                if (frames == 1 || frames == 60)
                    CS_LOG("[CSF][JuryMenu] inventory preview renderer={} form={:08X} frame={} temp={} blocked={} pending={} published={} enabled={} scale={}",
                        items.str3DRendererName.c_str(), view.form, frames, items.tempRef != nullptr,
                        items.disableRendererUsers.size(), bool(items.loadTask), scene && scene->offscreenElement,
                        scene && scene->offscreen3DEnabled, items.modelScale);
                if (frames == 1 && scene && items.tempRef && items.disableRendererUsers.size() == 1) {
                    const auto blocker = *items.disableRendererUsers.begin();
                    CS_LOG("[CSF][JuryMenu] inventory preview blocker={}", blocker.c_str());
                    if (blocker == "InventoryMenu") {
                        items.EnableRendering(blocker);
                        inventoryEnabled = true;
                    }
                }
                const bool flat = items.str3DRendererName == "FusionHUDQuickBoy";
                if (usingStandalone || (!requested && (!scene || !items.tempRef || !items.disableRendererUsers.empty())))
                    return DisplayStandalone(view, flat);
                if (!scene || !items.tempRef || !items.disableRendererUsers.empty()) return;

                const bool first = session != view.session || requested != view.apparel;
                // Pip-Boy can clear itemBase while the published model keeps rotating.
                if (!first && !items.loadTask && !items.queueShowItem && !scene->offscreenElement &&
                    frames - lastRequest >= 45) return DisplayStandalone(view, flat);
                if (first) {
                    if (items.loadTask || items.queueShowItem) return;
                    session = view.session;
                    requested = view.apparel;
                    lastRequest = frames;
                    items.LoadInventoryItem(view.apparel, view.apparelExtra.get(), 1);
                    CS_LOG("[CSF][JuryMenu] inventory preview load form={:08X} session={}", view.form, session);
                }
                if (session != view.session) return;
                if (items.loadTask || frames == lastRequest) items.Display();
                const bool ready = !items.loadTask && !items.queueShowItem && scene->offscreenElement;
                if (ready && !scene->offscreen3DEnabled) {
                    enabledRenderer = items.str3DRendererName;
                    scene->Offscreen_Enable3D(true);
                }
                readySession.store(ready ? session : 0);
            }

            void Call(const Params& params) override
            {
                const auto view = juryView.load();
                auto* tasks = F4SE::GetTaskInterface();
                if (!view || !view->apparel || !tasks || !params.retVal) return;
                *params.retVal = Scaleform::GFx::Value(readySession.load() == view->session && view->session != 0);
                if (queued.exchange(true)) return;
                tasks->AddTask([this, view] {
                    if (juryView.load() == view) Display(*view);
                    queued.store(false);
                });
            }

        public:
            void Close()
            {
                readySession.store(0);
                auto* manager = RE::PipboyManager::GetSingleton();
                if (usingStandalone) standalone.Close();
                usingStandalone = false;
                if (inventoryEnabled && manager && manager->inv3DModelManager.tempRef)
                    manager->inv3DModelManager.DisableRendering("InventoryMenu");
                inventoryEnabled = false;
                if (requested && manager) {
                    auto& items = manager->inv3DModelManager;
                    if (items.tempRef && items.itemBase == requested) {
                        items.ClearModel();
                        if (!enabledRenderer.empty() && items.str3DRendererName == enabledRenderer) {
                            if (auto* scene = RE::Interface3D::Renderer::GetByName(enabledRenderer))
                                scene->Offscreen_Enable3D(false);
                        }
                    }
                }
                enabledRenderer = RE::BSFixedString{};
                requested = nullptr;
                session = 0;
                frames = lastRequest = 0;
            }
        } apparelPreview;

        bool SetPage(const JuryView* view)
        {
            using Value = Scaleform::GFx::Value;
            auto* ui = RE::UI::GetSingleton();
            auto menu = ui ? ui->GetMenu<RE::PipboyMenu>() : nullptr;
            Value code, page, ready;
            if (!menu || !menu->uiMovie || !menu->uiMovie->GetVariable(&code, "root.FusionHUD") ||
                !code.IsObject() || !code.GetMember("inlineReady", &ready) || !ready.IsBoolean() || !ready.GetBoolean()) return false;
            if (view) {
                if (!code.GetMember("inlineTab", &page) || !page.IsObject()) menu->uiMovie->CreateObject(&page);
                Value model;
                menu->uiMovie->CreateObject(&model);
                if (view->apparel) {
                    Value display;
                    menu->uiMovie->CreateFunction(&display, &apparelPreview);
                    model.SetMember("previewApparel", display);
                }
                model.SetMember("form", Value(double(view->form)));
                model.SetMember("icon", Value(view->icon.c_str()));
                model.SetMember("title", Value(view->target.c_str()));
                model.SetMember("heading", Value(view->heading.c_str()));
                model.SetMember("item", Value(view->item.c_str()));
                model.SetMember("gain", Value(view->gain.c_str()));
                model.SetMember("cnd", Value(view->cnd.c_str()));
                model.SetMember("price", Value(view->price.c_str()));
                model.SetMember("value", Value(view->value));
                model.SetMember("marker", Value(double(view->marker)));
                model.SetMember("limit", Value(view->limit.c_str()));
                model.SetMember("statLabel", Value(view->statLabel.c_str()));
                model.SetMember("before", Value(double(view->durability)));
                const auto setStats = [&](Value& dest, float scale) {
                    for (std::size_t i = 0; i < view->typedStats.size(); ++i) {
                        if (view->typedStats[i] <= 0) continue;
                        const auto key = "type" + std::to_string(i + 1);
                        dest.SetMember(key.c_str(), Value(static_cast<int>(std::lround(view->typedStats[i] * scale))));
                    }
                };
                const auto setMarks = [](Value& dest, const JuryMarks& marks) {
                    dest.SetMember("equipped", Value(marks.equipped));
                    dest.SetMember("locked", Value(marks.locked));
                    dest.SetMember("favorite", Value(marks.favorite));
                    dest.SetMember("legendary", Value(marks.legendary));
                    dest.SetMember("favoriteKey", Value(marks.favoriteKey.c_str()));
                };
                setMarks(model, view->marks);
                setStats(model, view->statScale);
                model.SetMember("warning", Value(""));
                model.SetMember("apply", Value(view->accept.c_str()));
                model.SetMember("back", Value(view->back.c_str()));
                for (const auto& row : view->rows) {
                    Value data;
                    menu->uiMovie->CreateObject(&data);
                    data.SetMember("icon", Value(row.icon.c_str()));
                    data.SetMember("form", Value(double(row.form)));
                    data.SetMember("stackIndex", Value(double(row.stackIndex)));
                    data.SetMember("condition", Value(double(row.durability)));
                    data.SetMember("after", Value(double(row.after)));
                    data.SetMember("overflow", Value(double(row.overflow)));
                    data.SetMember("marker", Value(double(row.marker)));
                    data.SetMember("value", Value(row.value));
                    setMarks(data, row.marks);
                    setStats(data, row.statScale);
                    model.SetMember(("r" + std::to_string(row.token)).c_str(), data);
                }
                page.SetMember("juryModel", model);
                page.SetMember("provider", Value(kFusionRepairProvider));
                page.SetMember("tab", Value(juryId));
            }
            return code.SetMember("inlineTab", page);
        }

        void CloseFusionRepair(bool hide)
        {
            if (auto previous = juryView.exchange(nullptr)) {
                hide = false;
                if (previous->apparel) apparelPreview.Close();
                if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddUITask([] {
                    if (!juryView.load()) SetPage(nullptr);
                });
            }
            const auto* host = std::exchange(fusionRepairHost, nullptr);
            if (!host) return;
            CS_LOG("[CSF][JuryMenu] source={} cleared revision={} hide={}", RepairSource(), fusionRepairRevision, hide);
            targetSnapshot.reset();
            source = Source::Pipboy;
            fusionRepairBusy = false;
            pendingPrompt = 0;
            fusionRepairList = {};
            g_isRepairMenuOpen.store(false);
            ScriptEvents::Menu("jury", false);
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
                pendingPrompt = 0;
                BuildFusionList(fusionRepairList);
            }
            if (fusionRepairList.title.empty()) {
                CS_LOG("[CSF][JuryMenu] source={} skipped reason=invalid_target", RepairSource());
                CloseFusionRepair(!opening);
                return;
            }
            const auto action = ResolveJuryMenu(opening, !fusionRepairList.choices.empty(),
                fusionRepairList.before, fusionRepairList.limit);
            if (action != JuryMenuAction::Show) {
                const bool capped = fusionRepairList.before >= fusionRepairList.limit;
                CS_LOG("[CSF][JuryMenu] source={} empty reason={} health={} limit={} opening={}",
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
            std::vector<FUSIONHUD_RepairRow> rows;
            std::vector<std::string> results;
            results.reserve(fusionRepairList.choices.size());
            for (const auto& choice : fusionRepairList.choices) {
                results.push_back(percent(choice.after));
                rows.push_back({sizeof(FUSIONHUD_RepairRow), choice.name.c_str(), choice.condition, true, results.back().c_str()});
            }
            const FUSIONHUD_RepairFrame frame{sizeof(frame), fusionRepairRevision, title.c_str(), help.c_str(),
                "", static_cast<std::uint32_t>(rows.size()), rows.data(), 0,
                fusionRepairList.before, -1, nullptr};
            CS_LOG("[CSF][JuryMenu] source={} show revision={} rows={} opening={}",
                RepairSource(), fusionRepairRevision, rows.size(), opening);
            if (source == Source::Pipboy) {
                auto view = std::make_shared<JuryView>();
                view->revision = fusionRepairRevision;
                const auto previous = juryView.load();
                view->session = previous ? previous->session : view->revision;
                view->heading = LOC("$CSF_FusionRepair");
                auto* targetStack = targetSnapshot ? targetSnapshot->stack.get() : nullptr;
                view->target = CountedName(fusionRepairList.title, targetStack ? targetStack->count : 1);
                const auto iconOf = [](RE::TESBoundObject* object, const void* extra) -> std::string {
                    const auto* api = fusionRepairHost;
                    if (!object || !api || !FUSIONHUD_HAS(FUSIONHUD_Api, api, itemIconKey) || !api->itemIconKey) return {};
                    char key[512]{};
                    const auto length = api->itemIconKey(object, extra, 1, key, sizeof(key));
                    return length < sizeof(key) ? std::string(key, length) : std::string{};
                };
                auto* targetObject = g_lockedTargetObject.load();
                if (targetObject && targetObject->As<RE::TESObjectARMO>() && targetSnapshot && targetSnapshot->stack) {
                    view->apparel = targetObject;
                    view->apparelExtra = targetSnapshot->stack->extra;
                }
                view->form = targetObject ? targetObject->GetFormID() : 0;
                view->marks = InventoryMarks(targetObject, targetStack);
                view->icon = iconOf(targetObject, targetSnapshot && targetSnapshot->stack ? targetSnapshot->stack->extra.get() : nullptr);
                view->item = LOC("$CSF_JuryItem");
                view->gain = LOC("$CSF_JuryGain");
                view->cnd = LOC("$CSF_JuryCnd");
                view->price = LOC("$CSF_JuryPrice");
                view->marker = fusionRepairList.marker;
                const bool affects = fusionRepairList.weapon ? g_mcmSettings.weaponConditionAffectsValue.load() :
                    g_mcmSettings.armorConditionAffectsValue.load();
                const auto value = [affects](float cnd) {
                    return affects ? Math::ConditionValue(fusionRepairList.fullValue, cnd) : fusionRepairList.fullValue;
                };
                view->value = value(fusionRepairList.before);
                view->before = percent(fusionRepairList.before);
                view->durability = fusionRepairList.before;
                const auto skill = GetJuryRiggingSkill(targetObject,
                    targetSnapshot && targetSnapshot->stack ? targetSnapshot->stack->extra.get() : nullptr);
                view->limit = LOC("$CSF_JuryLevel") + "  " + (skill ? std::to_string(static_cast<int>(*skill)) : "--");
                CS_LOG("[CSF][JuryMenu] skill={}", view->limit);
                view->statLabel = fusionRepairList.weapon ? "$dmg" : "$dr";
                view->typedStats = fusionRepairList.typedStats;
                const float skillFactor = fusionRepairList.weapon && targetStack ?
                    Hooks::PreviewSkillFactor(targetObject, targetStack->extra.get(), targetStack->IsEquipped()) : 1.f;
                const auto statScale = [targetObject, skillFactor](float cnd) {
                    return fusionRepairList.weapon ?
                        Hooks::PreviewConditionFactor(targetObject, cnd) * skillFactor :
                        ArmorRepairScale(cnd);
                };
                view->statScale = statScale(view->durability);
                view->current = LOC("$CSF_CurrentCondition");
                view->material = LOC("$CSF_JuryMaterial");
                view->result = LOC("$CSF_JuryResult");
                view->back = LOC("$CSF_JuryBack");
                view->accept = view->heading;
                for (std::uint32_t i = 0; i < fusionRepairList.choices.size(); ++i) {
                    const auto& choice = fusionRepairList.choices[i];
                    auto* form = RE::TESForm::GetFormByID(choice.form);
                    auto* object = form ? form->As<RE::TESBoundObject>() : nullptr;
                    view->rows.push_back({++nextToken, i, CountedName(choice.name, choice.donorCount), percent(choice.condition), results[i], choice.condition, choice.after, statScale(choice.after), value(choice.after), choice.overflow, choice.marker, choice.form, choice.stackIndex,
                        iconOf(object, choice.donorExtra.get()), InventoryMarks(object, choice.donor.get())});
                }
                if (view->rows.empty()) return CloseFusionRepair(true);
                juryView.store(view);
                F4SE::GetTaskInterface()->AddUITask([view, opening] {
                    if (juryView.load() != view) return;
                    const bool attached = SetPage(view.get());
                    if (opening && attached) {
                        fusionframework::input::RegisterFront(&juryBack);
                        RE::UIUtils::PlayMenuSound("UIPipBoyRotaryHorizontalRight");
                    }
                    CS_LOG("[CSF][JuryMenu] inline attached={}", attached);
                    if (!attached) CloseJuryPage();
                });
            } else {
                fusionRepairHost->repairShow(kFusionRepairProvider, &frame);
            }
            ScriptEvents::Menu("jury", true);
        }
    }

    namespace
    {
        std::optional<fusionframework::condition::EquipmentSelection> MainHand(RE::Actor& player)
        {
            if (!player.currentProcess || !player.inventoryList) return std::nullopt;
            RE::BGSObjectInstance equipped{nullptr, nullptr};
            player.GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
            return fusionframework::condition::SelectEquippedWeapon(player, equipped, 0);
        }

        void BeginRepair(const FUSIONHUD_Api& host,
            const fusionframework::condition::EquipmentSelection& selected, Source origin)
        {
            if (!g_mcmSettings.enablePipboyJuryRepair.load() || !GetItemFlags(selected.object).enableDurabilitySystem ||
                !host.repairShow || !host.repairHide || g_isRepairMenuOpen.exchange(true)) return;
            g_lockedTargetObject.store(selected.object);
            g_lockedTargetStack.store(selected.stack.get());
            targetSnapshot = selected;
            source = origin;
            fusionRepairHost = &host;
            CS_LOG("[CSF][JuryMenu] source={} requested form={:08X} health={}",
                RepairSource(), selected.object->GetFormID(), selected.health);
            ShowFusionRepair(true, true);
        }
    }

    void JuryPage(void*, const char* tab, std::uint32_t selected, FUSIONHUD_PipboyTabSink* sink)
    {
        const auto view = juryView.load();
        if (!view || !tab || std::string_view(tab) != juryId || !sink) return;
        const auto* choice = &view->rows.front();
        for (const auto& row : view->rows) {
            if (row.token == selected) choice = &row;
            const FUSIONHUD_PipboyTabRow item{sizeof(item), row.token, row.name.c_str(), 0, 0, 0, nullptr};
            sink->row(sink->host, &item);
        }
        const auto line = [sink](const std::string& name, const char* value) {
            const FUSIONHUD_PipboyTabLine detail{sizeof(detail), name.c_str(), -1, -1, value};
            sink->line(sink->host, &detail);
        };
        line(view->target, nullptr);
        line(view->current, view->before.c_str());
        line(view->material, choice->condition.c_str());
        line(view->result, choice->result.c_str());
        const FUSIONHUD_PipboyTabHint apply{sizeof(apply), "apply", "Space", "X", view->accept.c_str(),
            32u, static_cast<std::uint32_t>(RE::BS_BUTTON_CODE::kXButton), 1};
        const FUSIONHUD_PipboyTabHint back{sizeof(back), "back", "Tab", "Y", view->back.c_str(),
            9u, static_cast<std::uint32_t>(RE::BS_BUTTON_CODE::kYButton), 1};
        sink->hint(sink->host, &apply);
        sink->hint(sink->host, &back);
    }

    void CloseJuryPage()
    {
        const auto view = juryView.load();
        if (auto* tasks = F4SE::GetTaskInterface(); tasks && view)
            tasks->AddTask([view] {
                const auto active = juryView.load();
                if (active && active->session == view->session) FusionJuryRiggingAction(active->revision, "closed", 0);
            });
    }

    void JuryInput(void*, const char* tab, const char* action, std::uint32_t token)
    {
        if (!tab || std::string_view(tab) != juryId || !action) return;
        const std::string_view event(action);
        if (event == "hide") return CloseJuryPage();
        auto* tasks = F4SE::GetTaskInterface();
        const auto view = juryView.load();
        if (!view || !tasks) return;
        const bool back = event == "back";
        if (!back && event != "apply" && event != "accept") return;
        const auto row = std::ranges::find(view->rows, token, &JuryRow::token);
        if (!back && row == view->rows.end()) return;
        tasks->AddTask([view, back, index = back ? 0u : row->index] {
            if (juryView.load() != view) return;
            auto* ui = RE::UI::GetSingleton();
            if (!ui || !ui->GetMenuOpen("PipboyMenu")) return FusionJuryRiggingAction(view->revision, "closed", 0);
            if (back) RE::UIUtils::PlayMenuSound("UIPipBoyRotaryHorizontalLeft");
            FusionJuryRiggingAction(view->revision, back ? "close" : "repair", index);
        });
    }

    void OpenEquippedRepair(const FUSIONHUD_Api& host)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !RE::UI::GetSingleton() || !player->currentProcess || !player->inventoryList) {
            CS_LOG("[CSF][QuickRepair] skipped reason=player_unavailable");
            return;
        }
        if (IsMenuTransitionActive() || g_isRepairMenuOpen.load() || !g_mcmSettings.enablePipboyJuryRepair.load()) {
            CS_LOG("[CSF][QuickRepair] skipped reason=blocked busy={} enabled={}",
                g_isRepairMenuOpen.load(), g_mcmSettings.enablePipboyJuryRepair.load());
            return;
        }
        const auto selected = MainHand(*player);
        if (!selected) {
            CS_LOG("[CSF][QuickRepair] skipped reason=no_main_hand_stack");
            return;
        }
        if (!GetItemFlags(selected->object).enableDurabilitySystem ||
            GetProfileForWeapon(selected->object->As<RE::TESObjectWEAP>(), selected->stack->extra.get()).isExcluded) {
            CS_LOG("[CSF][QuickRepair] skipped reason=unmanaged_or_excluded form={:08X}", selected->object->GetFormID());
            return;
        }
        BeginRepair(host, *selected, Source::Hotkey);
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
            if (current) BeginRepair(*api, *current, Source::Pipboy);
        });
    }

    static void ProcessJuryChoice(std::uint64_t revision, std::uint32_t row, const MaterialProtection* approved);

    class JuryConfirmation final : public RE::IMessageBoxCallback {
    public:
        JuryConfirmation(std::uint64_t revision, std::uint32_t row, MaterialProtection state) :
            prompt(++nextPrompt), revision(revision), row(row), state(state), generation(g_deletionGeneration.load())
        {
            pendingPrompt = prompt;
        }

        void operator()(std::uint8_t button) override
        {
            auto* tasks = F4SE::GetTaskInterface();
            if (!tasks) return;
            tasks->AddTask([id = prompt, version = revision, index = row, snapshot = state, epoch = generation, button] {
                if (!fusionRepairHost || version != fusionRepairRevision || pendingPrompt != id) return;
                pendingPrompt = 0;
                if (epoch != g_deletionGeneration.load()) return CloseFusionRepair(true);
                if (source == Source::Pipboy) {
                    auto* ui = RE::UI::GetSingleton();
                    if (!juryView.load() || !ui || !ui->GetMenuOpen("PipboyMenu")) return CloseFusionRepair(false);
                }
                if (button == 1) ProcessJuryChoice(version, index, &snapshot);
                if (fusionRepairHost && version == fusionRepairRevision && source != Source::Pipboy)
                    ShowFusionRepair();
            });
        }

    private:
        std::uint64_t prompt, revision;
        std::uint32_t row;
        MaterialProtection state;
        std::uint64_t generation;
    };

    static void ConfirmMaterial(std::uint64_t revision, std::uint32_t row, MaterialProtection state)
    {
        auto* manager = RE::MessageMenuManager::GetSingleton();
        if (!manager || !F4SE::GetTaskInterface()) return;
        std::string body = fusionRepairList.choices[row].name + "\n";
        if (state.equipped) body += LOC("$CSF_JuryEquipped") + " ";
        if (state.favorite) body += LOC("$CSF_JuryFavorite") + " ";
        if (state.legendary) body += LOC("$CSF_JuryLegendary");
        body += "\n\n" + LOC("$CSF_JuryConsumeQuestion") + "\n" + fusionRepairList.title;
        auto* callback = new JuryConfirmation(revision, row, state);
        if (source != Source::Pipboy) fusionRepairHost->repairHide(kFusionRepairProvider);
        manager->Create(LOC("$CSF_JuryRiggingProtectedMaterialTitle").c_str(), body.c_str(), callback,
            static_cast<RE::WARNING_TYPES>(0), LOC("$CSF_JuryCancel").c_str(), LOC("$CSF_JuryConfirm").c_str(),
            nullptr, nullptr, false, 0);
    }

    void FusionJuryRiggingAction(std::uint64_t revision, std::string_view action, std::uint32_t row)
    {
        if (!fusionRepairHost || (revision != fusionRepairRevision && !(action == "closed" && revision == 0))) return;
        if (action == "closed") return CloseFusionRepair(false);
        if (pendingPrompt) return;
        if (action == "close") return CloseFusionRepair(true);
        if (action == "repair") ProcessJuryChoice(revision, row, nullptr);
    }

    static void ProcessJuryChoice(std::uint64_t revision, std::uint32_t row, const MaterialProtection* approved)
    {
        if (fusionRepairBusy || row >= fusionRepairList.choices.size()) return;
        const auto choice = fusionRepairList.choices[row];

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
        if (!selected || !targetSnapshot || !fusionframework::condition::SelectionIsCurrent(*targetSnapshot) ||
            selected->stack.get() != targetSnapshot->stack.get() || selected->count != targetSnapshot->count ||
            selected->health != targetSnapshot->health) {
            REX::WARN("[CSF][JuryMenu] cancelled stale target revision={}", revision);
            CloseFusionRepair(true);
            return;
        }
        if (source == Source::Hotkey) {
            const auto equipped = MainHand(*player);
            if (!equipped || !selected || equipped->object != object || equipped->stack.get() != selected->stack.get() ||
                equipped->stack.get() != g_lockedTargetStack.load()) {
                CS_LOG("[CSF][QuickRepair] cancelled selection changed");
                CloseFusionRepair(true);
                return;
            }
            CS_LOG("[CSF][QuickRepair] confirmed main hand form={:08X} revision={} row={}", object->GetFormID(), revision, row);
        }
        if (!selected || selected->stack.get() != g_lockedTargetStack.load()) {
            CloseFusionRepair(true);
            return;
        }

        RE::BGSInventoryItem* materialItem = nullptr;
        RE::BGSInventoryItem::Stack* materialStack = nullptr;
        if (!ResolveLedgerEntry(materialEntry, materialItem, materialStack) ||
            (!materialEntry.isKit && (!choice.donor || materialStack != choice.donor.get() ||
                materialStack->extra.get() != choice.donorExtra.get() || materialStack->count != choice.donorCount))) {
            ShowFusionRepair();
            return;
        }
        if (!g_mcmSettings.enablePipboyJuryRepair.load() ||
            (materialEntry.isKit && !g_mcmSettings.enableRepairKits.load())) {
            CloseFusionRepair(true);
            return;
        }

        if (!materialEntry.isKit && materialStack == selected->stack.get()) return;
        const auto protection = materialEntry.isKit ? MaterialProtection{} : ProtectionOf(materialItem->object, materialStack);
        switch (protection.Action(g_mcmSettings.confirmConsumeFavoriteMaterial.load(),
            g_mcmSettings.confirmConsumeLegendaryMaterial.load(), approved)) {
        case MaterialAction::Block:
            RE::SendHUDMessage::ShowHUDMessage(LOC("$CSF_JuryLocked").c_str(), "UIActionDeny", true, true);
            return ShowFusionRepair();
        case MaterialAction::Refresh:
            return ShowFusionRepair();
        case MaterialAction::Ask:
            return ConfirmMaterial(revision, row, protection);
        case MaterialAction::Consume:
            break;
        }

        CS_LOG("[CSF][JuryMenu] source={} apply form={:08X} revision={} row={} kit={}",
            RepairSource(), object->GetFormID(), revision, row, materialEntry.isKit);
        fusionRepairBusy = true;
        ApplyJuryRigging(targetEntry, materialEntry, *selected, choice, fusionRepairList.before, protection);
        fusionRepairBusy = false;
        ShowFusionRepair();
    }


    namespace
    {
        using Selection = fusionframework::condition::EquipmentSelection;
        std::atomic_bool profilesReady{false};

        bool Managed(RE::TESBoundObject* object, RE::ExtraDataList* extra)
        {
            if (!object || !GetItemFlags(object).enableDurabilitySystem) return false;
            if (auto* weapon = object->As<RE::TESObjectWEAP>()) return !GetProfileForWeapon(weapon, extra).isExcluded;
            auto* armor = object->As<RE::TESObjectARMO>();
            return armor && !GetProfileForArmor(armor, extra).isExcluded;
        }

        std::optional<Selection> Equipped(RE::Actor* actor)
        {
            if (!actor) return {};
            auto item = MainHand(*actor);
            if (!item || !Managed(item->object, item->stack->extra.get())) return {};
            return item;
        }

        struct ArmorStack {
            RE::TESBoundObject* object;
            RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> stack;
            std::uint32_t index;
        };

        std::vector<ArmorStack> WornArmor(RE::Actor* actor, int slot)
        {
            std::vector<ArmorStack> items;
            if (!actor || !actor->inventoryList) return items;
            {
                RE::BSAutoReadLock lock{actor->inventoryList->rwLock};
                for (auto& item : actor->inventoryList->data) {
                    auto* armor = item.object ? item.object->As<RE::TESObjectARMO>() : nullptr;
                    if (!armor || (slot && !(armor->bipedModelData.bipedObjectSlots & (1u << (slot - 30))))) continue;
                    std::uint32_t index{};
                    for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
                        if (stack->count && stack->IsEquipped()) items.emplace_back(item.object, nullptr, index).stack.reset(stack);
                    }
                }
            }
            std::erase_if(items, [](const auto& item) { return !Managed(item.object, item.stack->extra.get()); });
            return items;
        }

        std::optional<Selection> BySlot(RE::Actor* actor, int slot)
        {
            if (slot < 30 || slot > 61) return {};
            const auto items = WornArmor(actor, slot);
            if (items.size() != 1) return {};
            const auto& [object, stack, index] = items.front();
            auto selected = fusionframework::condition::SelectEquipment(*actor, object, index);
            if (!selected || selected->stack != stack || !stack->IsEquipped()) return {};
            return selected;
        }

        float Percent(const std::optional<Selection>& item)
        {
            return item ? GetStackDurabilityPercent(item->object, item->stack.get()) * 100.0f : -1.0f;
        }

        bool Update(RE::Actor* actor, const std::optional<Selection>& item, float value, bool relative)
        {
            if (!actor || !item || !std::isfinite(value)) return false;
            const auto current = fusionframework::condition::RefreshSelection(*item);
            if (!current || current->stack != item->stack || !current->stack->IsEquipped()) return false;
            if (relative) value += Percent(current);
            if (!std::isfinite(value)) return false;
            const float normalized = NormalizeCondition(current->object, value / 100.0f);
            auto* weapon = current->object->As<RE::TESObjectWEAP>();
            const auto identity = weapon ? BuildWeaponInstanceIdentity(weapon, current->stack.get()) : WeaponInstanceIdentity{};
            if (!fusionframework::condition::WriteCondition(*current, normalized).applied) return false;
            ScriptEvents::Changed(actor, current->object, current->stack.get(), current->health, normalized, "script", false);
            if (weapon && actor == RE::PlayerCharacter::GetSingleton() && normalized > g_mcmSettings.jamThreshold.load() &&
                ClearWeaponFault(identity)) ConditionUI::ShowUnjammingUI(false);
            return true;
        }
    }

    void MarkProfilesReady() { profilesReady.store(true); }
    int Papyrus_GetAPIVersion(std::monostate) { return 3; }
    bool Papyrus_IsReady(std::monostate) { return profilesReady.load() && g_isGameRunning.load(); }
    bool Papyrus_IsWeaponConditionEnabled(std::monostate) { return g_mcmSettings.enableWeaponCondition.load(); }
    bool Papyrus_IsArmorConditionEnabled(std::monostate) { return g_mcmSettings.enableArmorCondition.load(); }
    float Papyrus_GetMaxConditionPct(std::monostate) { return g_mcmSettings.enableOverCondition.load() ? 200.0f : 100.0f; }
    bool Papyrus_IsRepairMenuOpen(std::monostate)
    {
        return g_isRepairMenuOpen.load() || (Workbench::IsExamineMenuOpen() && Workbench::RepairMode());
    }

    int Papyrus_GetRepairServiceSkill(std::monostate, RE::Actor* actor)
    {
        return Papyrus_IsReady({}) ? VendorRepair::ServiceSkill(actor) : -1;
    }

    bool Papyrus_CanProvideRepairService(std::monostate, RE::Actor* actor)
    {
        return Papyrus_GetRepairServiceSkill({}, actor) >= 0;
    }

    bool Papyrus_IsConditionManaged(std::monostate, RE::TESBoundObject* object) { return Managed(object, nullptr); }
    float Papyrus_GetEquippedWeaponConditionPct(std::monostate, RE::Actor* actor) { return Percent(Equipped(actor)); }
    bool Papyrus_SetEquippedWeaponConditionPct(std::monostate, RE::Actor* actor, float value)
    {
        return Update(actor, Equipped(actor), value, false);
    }
    bool Papyrus_ModEquippedWeaponConditionPct(std::monostate, RE::Actor* actor, float value)
    {
        return Update(actor, Equipped(actor), value, true);
    }
    float Papyrus_GetEquippedArmorConditionPct(std::monostate, RE::Actor* actor)
    {
        const auto items = WornArmor(actor, 0);
        if (items.empty()) return -1.0f;
        float total = 0.0f;
        for (const auto& item : items) total += GetStackDurabilityPercent(item.object, item.stack.get());
        return total * 100.0f / static_cast<float>(items.size());
    }
    float Papyrus_GetEquippedArmorConditionPctBySlot(std::monostate, RE::Actor* actor, int slot)
    {
        return Percent(BySlot(actor, slot));
    }
    bool Papyrus_SetEquippedArmorConditionPctBySlot(std::monostate, RE::Actor* actor, int slot, float value)
    {
        return Update(actor, BySlot(actor, slot), value, false);
    }
    bool Papyrus_ModEquippedArmorConditionPctBySlot(std::monostate, RE::Actor* actor, int slot, float value)
    {
        return Update(actor, BySlot(actor, slot), value, true);
    }

    static bool QueryTarget(RE::TESBoundObject* target)
    {
        return Papyrus_IsReady({}) && RE::PlayerCharacter::GetSingleton() && Managed(target, nullptr);
    }

    float Papyrus_GetJuryRepairSkill(std::monostate, RE::TESBoundObject* target)
    {
        return QueryTarget(target) ? GetJuryRiggingSkill(target, nullptr).value_or(-1.0f) : -1.0f;
    }

    float Papyrus_GetJuryRepairLimitPct(std::monostate, RE::TESBoundObject* target)
    {
        return QueryTarget(target) ? GetJuryRepairLimit(target, nullptr) * 100.0f : -1.0f;
    }

    float Papyrus_GetWorkbenchRepairLimitPct(std::monostate, RE::TESBoundObject* target)
    {
        return QueryTarget(target) ? GetWorkbenchRepairLimit(target, nullptr) * 100.0f : -1.0f;
    }

    static RepairKitProfile QueryKit(RE::TESBoundObject* kit)
    {
        if (!Papyrus_IsReady({}) || !g_mcmSettings.enableRepairKits.load() || !kit) return {};
        return GetRepairKitProfile(kit);
    }

    float Papyrus_GetRepairKitLimitPct(std::monostate, RE::TESBoundObject* kit)
    {
        const auto profile = QueryKit(kit);
        return profile.isValid ? GetRepairKitLimit(profile.maxConditionLimit) * 100.0f : -1.0f;
    }

    bool Papyrus_CanRepairWithKit(std::monostate, RE::TESBoundObject* target, RE::TESBoundObject* kit)
    {
        if (target == kit || !QueryTarget(target)) return false;
        const auto profile = QueryKit(kit);
        if (!profile.isValid || GetRepairKitLimit(profile.maxConditionLimit) <= 0.0f) return false;
        const auto amount = CalculateRepairAmount(profile).value;
        if (!std::isfinite(amount) || amount <= 0.0f) return false;
        return target->As<RE::TESObjectWEAP>() ? profile.canRepairWeapon : profile.canRepairArmor;
    }

    static bool ScriptMenu(bool open)
    {
        if (!Papyrus_IsReady({})) return false;
        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* host = fusionhud::FindHost();
        auto* ui = RE::UI::GetSingleton();
        if (!player || !player->inventoryList || !host || !host->repairShow || !host->repairHide || !ui || Papyrus_IsRepairMenuOpen({}) ||
            !g_mcmSettings.enablePipboyJuryRepair.load()) return false;
        if (ui->GetMenuOpen("PipboyMenu")) {
            if (!open) return FusionHudCondition::CanOpenPipboyRepair();
            FusionHudCondition::OpenPipboyRepair();
            return true;
        }
        if (IsMenuTransitionActive()) return false;
        const auto eligible = [](const auto& selection) {
            if (!selection || !ShouldShowDurability(selection->object)) return false;
            auto* extra = selection->stack->extra.get();
            const auto pct = GetStackDurabilityPercent(selection->object, selection->stack.get());
            return pct < 1.0f && Managed(selection->object, extra) && pct < GetJuryRepairLimit(selection->object, extra);
        };
        auto selected = MainHand(*player);
        if (!eligible(selected)) {
            selected.reset();
            std::vector<std::pair<RE::TESBoundObject*, std::uint32_t>> candidates;
            {
                RE::BSAutoReadLock lock{player->inventoryList->rwLock};
                for (auto& item : player->inventoryList->data) {
                    if (!item.object || !item.object->As<RE::TESObjectWEAP>()) continue;
                    std::uint32_t index{};
                    for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index)
                        if (stack->count) candidates.emplace_back(item.object, index);
                }
            }
            for (const auto& [object, index] : candidates) {
                auto candidate = fusionframework::condition::SelectEquipment(*player, object, index);
                if (!eligible(candidate)) continue;
                selected = std::move(candidate);
                break;
            }
        }
        if (!selected) return false;
        if (open) BeginRepair(*host, *selected, Source::Script);
        return true;
    }

    bool Papyrus_CanOpenRepairMenu(std::monostate) { return ScriptMenu(false); }

    void Papyrus_OpenRepairMenu(std::monostate) {
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks) return;
        tasks->AddTask([generation = g_deletionGeneration.load()] {
            if (generation != g_deletionGeneration.load()) return;
            ScriptMenu(true);
        });
    }

    bool Papyrus_CanJuryRig(std::monostate, RE::TESBoundObject* a_target, RE::TESBoundObject* a_material)
    {
        return ConditionSystem::EvaluateJuryRigging(a_target, nullptr, a_material, nullptr).allowed;
    }

    bool RegisterPapyrusFunctions(RE::BSScript::IVirtualMachine* a_vm) {
        if (!a_vm) return false;
        ScriptEvents::RegisterProbe(a_vm);
        a_vm->BindNativeMethod("ConditionFramework", "OpenRepairMenu", Papyrus_OpenRepairMenu);
        a_vm->BindNativeMethod("ConditionFramework", "IsConditionManaged", Papyrus_IsConditionManaged);
        a_vm->BindNativeMethod("ConditionFramework", "GetEquippedWeaponConditionPct", Papyrus_GetEquippedWeaponConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "SetEquippedWeaponConditionPct", Papyrus_SetEquippedWeaponConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "ModEquippedWeaponConditionPct", Papyrus_ModEquippedWeaponConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "GetEquippedArmorConditionPct", Papyrus_GetEquippedArmorConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "CanJuryRig", Papyrus_CanJuryRig);
        a_vm->BindNativeMethod("ConditionFramework", "GetAPIVersion", Papyrus_GetAPIVersion);
        a_vm->BindNativeMethod("ConditionFramework", "IsReady", Papyrus_IsReady);
        a_vm->BindNativeMethod("ConditionFramework", "IsWeaponConditionEnabled", Papyrus_IsWeaponConditionEnabled);
        a_vm->BindNativeMethod("ConditionFramework", "IsArmorConditionEnabled", Papyrus_IsArmorConditionEnabled);
        a_vm->BindNativeMethod("ConditionFramework", "GetMaxConditionPct", Papyrus_GetMaxConditionPct);
        a_vm->BindNativeMethod("ConditionFramework", "GetEquippedArmorConditionPctBySlot", Papyrus_GetEquippedArmorConditionPctBySlot);
        a_vm->BindNativeMethod("ConditionFramework", "SetEquippedArmorConditionPctBySlot", Papyrus_SetEquippedArmorConditionPctBySlot);
        a_vm->BindNativeMethod("ConditionFramework", "ModEquippedArmorConditionPctBySlot", Papyrus_ModEquippedArmorConditionPctBySlot);
        a_vm->BindNativeMethod("ConditionFramework", "CanOpenRepairMenu", Papyrus_CanOpenRepairMenu);
        a_vm->BindNativeMethod("ConditionFramework", "IsRepairMenuOpen", Papyrus_IsRepairMenuOpen);
        a_vm->BindNativeMethod("ConditionFramework", "CanProvideRepairService", Papyrus_CanProvideRepairService);
        a_vm->BindNativeMethod("ConditionFramework", "GetRepairServiceSkill", Papyrus_GetRepairServiceSkill);
        a_vm->BindNativeMethod("ConditionFramework", "GetJuryRepairSkill", Papyrus_GetJuryRepairSkill);
        a_vm->BindNativeMethod("ConditionFramework", "GetJuryRepairLimitPct", Papyrus_GetJuryRepairLimitPct);
        a_vm->BindNativeMethod("ConditionFramework", "GetWorkbenchRepairLimitPct", Papyrus_GetWorkbenchRepairLimitPct);
        a_vm->BindNativeMethod("ConditionFramework", "GetRepairKitLimitPct", Papyrus_GetRepairKitLimitPct);
        a_vm->BindNativeMethod("ConditionFramework", "CanRepairWithKit", Papyrus_CanRepairWithKit);
        REX::INFO("[CSF][Papyrus] API 3 registration requested: 24 functions");
        return true;
    }
}
