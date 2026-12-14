#include "pch.h"
#include "ConditionCore.h"
#include "ConditionUI.h"
#include "ProfileManager.h"
#include "ConditionMath.h"

#include <random>
#include <mutex>
#include <unordered_set>
#include <shared_mutex>

namespace ConditionSystem
{
    // =========================================================================
    // 战利品额外加成判定 (基于技能/属性)
    // =========================================================================

    static float RollForLootConditionBonus(RE::TESBoundObject* a_object, float baseRealPercent)
    {
        if (!GetItemFlagsRaw(a_object).enableDurabilitySystem) return baseRealPercent;

        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player) return baseRealPercent;

        std::shared_lock<std::shared_mutex> lock(g_profileMutex);
        if (g_lootBonusRule.tiers.empty()) return baseRealPercent;

        float skillValue = 0.0f;
        if (!TryGetSkillRequirementValue(g_lootBonusRule.requiredAV, player, skillValue)) {
            return baseRealPercent;
        }

        const LootBonusTier* activeTier = nullptr;
        for (const auto& tier : g_lootBonusRule.tiers) {
            if (skillValue >= tier.minLevel) {
                activeTier = &tier;
                break;
            }
        }

        if (!activeTier) return baseRealPercent;

        static thread_local std::mt19937 randEngine(std::random_device{}());
        std::uniform_real_distribution<float> chanceDist(0.0f, 100.0f);
        float roll = chanceDist(randEngine);

        if (roll <= activeTier->hitChance) {
            std::uniform_real_distribution<float> bonusDist(activeTier->bonusMin, activeTier->bonusMax);
            float bonus = bonusDist(randEngine);
            float newPercent = baseRealPercent + bonus;
            float maxAllowedDrop = g_lootBonusRule.globalCap;
            if (!g_mcmSettings.enableOverCondition.load() && maxAllowedDrop > 1.0f) {
                maxAllowedDrop = 1.0f;
            }
            if (newPercent > maxAllowedDrop) newPercent = maxAllowedDrop;
            return newPercent;
        }

        return baseRealPercent;
    }

    // =========================================================================
    // 单物品耐久初始化
    // =========================================================================

    namespace {
        std::mutex deathMutex;
        std::unordered_set<std::uint32_t> npcDeaths;

        bool UsesNpcRange(RE::TESObjectREFR* owner)
        {
            if (!owner || !owner->Is(RE::ENUM_FORM_ID::kACHR) || owner == RE::PlayerCharacter::GetSingleton()) return false;
            if (!owner->IsDead(false)) return true;
            std::lock_guard lock(deathMutex);
            return npcDeaths.contains(owner->GetFormID());
        }
    }

    bool IsLootContainer(RE::TESObjectREFR& ref)
    {
        const auto* base = ref.GetObjectReference();
        return ref.Is(RE::ENUM_FORM_ID::kACHR) || (base && base->Is(RE::ENUM_FORM_ID::kCONT));
    }

    void RecordNpcDeath(RE::TESObjectREFR& actor)
    {
        if (&actor == RE::PlayerCharacter::GetSingleton()) return;
        std::lock_guard lock(deathMutex);
        npcDeaths.insert(actor.GetFormID());
    }

    void ClearNpcDeaths()
    {
        std::lock_guard lock(deathMutex);
        npcDeaths.clear();
    }

    float GenerateInitialDurabilityCondition(RE::TESBoundObject* a_object, bool a_isLoot, RE::TESObjectREFR* owner)
    {
        if (!a_object) return 1.0f;
        float realPercent = 1.0f;

        if (g_mcmSettings.randomLootDurability.load()) {
            const bool npc = UsesNpcRange(owner);
            const bool weapon = a_object->Is(RE::ENUM_FORM_ID::kWEAP);
            if (!weapon && !a_object->Is(RE::ENUM_FORM_ID::kARMO)) return 1.0f;
            const auto& settings = g_mcmSettings;
            float minVal = npc ? (weapon ? settings.npcWeaponMin.load() : settings.npcArmorMin.load()) :
                (weapon ? settings.weaponLootDurabilityMin.load() : settings.armorLootDurabilityMin.load());
            float maxVal = npc ? (weapon ? settings.npcWeaponMax.load() : settings.npcArmorMax.load()) :
                (weapon ? settings.weaponLootDurabilityMax.load() : settings.armorLootDurabilityMax.load());
            if (npc) ApplyNpcConditionRule(*owner, weapon, minVal, maxVal);
            Math::NormalizeRangePair(minVal, maxVal, npc ? (weapon ? 0.40f : 0.50f) : (weapon ? 0.25f : 0.35f),
                npc ? 1.0f : (weapon ? 0.80f : 0.90f), 0.0f, 1.0f);

            static thread_local std::mt19937 randEngine(std::random_device{}());
            std::uniform_real_distribution<float> dist(minVal, maxVal);
            realPercent = std::min(dist(randEngine), 1.0f);

            const float rolled = realPercent;
            if (a_isLoot && !npc) realPercent = RollForLootConditionBonus(a_object, rolled);
            if (owner && g_mcmSettings.enableLogging.load())
                REX::INFO("[CSF][LootInit] owner={:08X} form={:08X} source={} rolled={:.5f} final={:.5f} skillEligible={}",
                    owner->GetFormID(), a_object->GetFormID(), npc ? "npc" : a_isLoot ? "loot" : "other",
                    rolled, realPercent, a_isLoot && !npc);
        }
        return NormalizeCondition(a_object, realPercent);
    }

    void WakeUpAndRandomizeSingleStack(RE::TESBoundObject* a_object, RE::BGSInventoryItem::Stack* a_stack,
        bool a_isLoot, RE::TESObjectREFR* a_owner)
    {
        if (!a_object || !a_stack) return;
        if (!GetItemFlagsRaw(a_object).enableDurabilitySystem) return;
        if (!a_stack->extra || !a_stack->extra->GetByType<RE::ExtraHealth>()) {
            const float condition = GenerateInitialDurabilityCondition(a_object, a_isLoot, a_owner);
            if (a_owner) {
                if (!WriteConditionToFramework(*a_owner, a_object, a_stack, condition)) {
                    REX::WARN("[CSF] Framework could not initialize condition for {:08X}.", a_object->formID);
                }
            } else {
                if (!a_stack->extra) a_stack->extra = RE::BSTSmartPointer<RE::ExtraDataList>(new RE::ExtraDataList());
                a_stack->extra->SetHealthPerc(condition);
                // World and detached stacks have no inventory owner for Framework selection.
                SetExistingEngineHealth(*a_stack->extra, condition);
            }
        }
    }

    // =========================================================================
    // 容器/生物库存耐久随机化
    // =========================================================================

    void RandomizeInventoryDurability(RE::TESObjectREFR* a_refr)
    {
        if (!a_refr || !a_refr->inventoryList) return;
        const bool isLoot = IsLootContainer(*a_refr);
        const bool npc = a_refr->Is(RE::ENUM_FORM_ID::kACHR) && a_refr != RE::PlayerCharacter::GetSingleton();
        const bool corpse = npc && a_refr->IsDead(false);
        const bool deferWeapons = npc && IsFrameworkNpcWeaponInitializationRegistered() && !corpse;
        struct Missing {
            RE::TESBoundObject* object;
            RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> stack;
        };
        std::vector<Missing> missing;
        // Framework writes may merge stacks. Finish enumerating before the first write.
        for (auto& item : a_refr->inventoryList->data) {
            if (!item.object || (deferWeapons && item.object->Is(RE::ENUM_FORM_ID::kWEAP))) continue;
            if (!GetItemFlagsRaw(item.object).enableDurabilitySystem) continue;
            for (auto stack = item.stackData; stack; stack = stack->nextStack) {
                if (!stack->count || (stack->extra && stack->extra->GetByType<RE::ExtraHealth>())) continue;
                missing.push_back({ item.object, stack });
            }
        }
        for (const auto& entry : missing) {
            auto* stack = entry.stack.get();
            if (!stack->count || (stack->extra && stack->extra->GetByType<RE::ExtraHealth>())) continue;
            if (corpse && entry.object->Is(RE::ENUM_FORM_ID::kWEAP)) {
                const float initial = GenerateInitialDurabilityCondition(entry.object, true, a_refr);
                const bool applied = WriteConditionToFramework(*a_refr, entry.object, stack, initial);
                if (g_mcmSettings.enableLogging.load())
                    REX::INFO("[CSF][Loot] R56b corpse={:08X} form={:08X} initial={:.7f} applied={}",
                        a_refr->GetFormID(), entry.object->GetFormID(), initial, applied);
                continue;
            }
            WakeUpAndRandomizeSingleStack(entry.object, stack, isLoot, a_refr);
        }
    }

    void RandomizeWorldObject(RE::TESObjectREFR* a_refr, RE::TESBoundObject* a_resolvedBase)
    {
        if (!a_refr || !a_resolvedBase) return;
        if (!GetItemFlagsRaw(a_resolvedBase).enableDurabilitySystem) return;

        if (!a_refr->extraList) a_refr->extraList = RE::BSTSmartPointer<RE::ExtraDataList>(new RE::ExtraDataList());

        auto healthExtra = a_refr->extraList->GetByType<RE::ExtraHealth>();
        bool isDefaultEngineHealth = !healthExtra;

        if (isDefaultEngineHealth) {
            float realPercent = 1.0f;
            if (g_mcmSettings.randomLootDurability.load()) {
                float minVal = 1.0f;
                float maxVal = 1.0f;
                if (a_resolvedBase->Is(RE::ENUM_FORM_ID::kWEAP)) {
                    minVal = g_mcmSettings.weaponLootDurabilityMin.load();
                    maxVal = g_mcmSettings.weaponLootDurabilityMax.load();
                }
                else if (a_resolvedBase->Is(RE::ENUM_FORM_ID::kARMO)) {
                    minVal = g_mcmSettings.armorLootDurabilityMin.load();
                    maxVal = g_mcmSettings.armorLootDurabilityMax.load();
                }
                const bool weapon = a_resolvedBase->Is(RE::ENUM_FORM_ID::kWEAP);
                const bool armor = a_resolvedBase->Is(RE::ENUM_FORM_ID::kARMO);
                Math::NormalizeRangePair(minVal, maxVal,
                    weapon ? 0.25f : (armor ? 0.35f : 1.0f),
                    weapon ? 0.80f : (armor ? 0.90f : 1.0f),
                    0.0f, 1.0f);

                static thread_local std::mt19937 randEngine(std::random_device{}());
                std::uniform_real_distribution<float> dist(minVal, maxVal);
                realPercent = dist(randEngine);
                if (realPercent > 1.0f) realPercent = 1.0f;
                realPercent = RollForLootConditionBonus(a_resolvedBase, realPercent);
            }
            else {
                realPercent = 1.0f;
            }
            float conditionValue = NormalizeCondition(a_resolvedBase, realPercent);
            a_refr->extraList->SetHealthPerc(conditionValue);
            SetExistingEngineHealth(*a_refr->extraList, conditionValue);
        }
    }

    // =========================================================================
    // 玩家背包初始化
    // =========================================================================

    void GrandfatherPlayerInventory()
    {
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return;

        for (auto& item : player->inventoryList->data) {
            if (item.object && GetItemFlagsRaw(item.object).enableDurabilitySystem) {
                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    auto healthExtra = stack->extra ? stack->extra->GetByType<RE::ExtraHealth>() : nullptr;
                    if (!stack->extra || !healthExtra) {
                        WakeUpAndRandomizeSingleStack(item.object, stack, false, player);
                    }
                }
            }
        }
    }

    void RandomizeNewPlayerItems()
    {
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return;

        auto ui = RE::UI::GetSingleton();
        if (ui) {
            if (ui->GetMenuOpen("ArmorMenu") || ui->GetMenuOpen("WeaponMenu") ||
                ui->GetMenuOpen("WorkshopMenu") || ui->GetMenuOpen("CookingMenu") ||
                ui->GetMenuOpen("ExamineMenu") || ui->GetMenuOpen("ConsoleMenu")) {
                return;
            }
            if (ui->GetMenuOpen("DialogueMenu") && g_mcmSettings.dialogueFullDurability.load()) return;
        }
        GrandfatherPlayerInventory();
    }

    void InitializeEquippedWeapon(RE::Actor* a_actor)
    {
        if (!a_actor || !a_actor->inventoryList) return;

        for (auto& item : a_actor->inventoryList->data) {
            if (item.object && item.object->Is(RE::ENUM_FORM_ID::kWEAP)) {
                auto weap = item.object->As<RE::TESObjectWEAP>();

                if (!weap || !GetItemFlags(weap).enableDurabilitySystem) continue;

                auto wType = weap->weaponData.type.get();
                if (wType == RE::WEAPON_TYPE::kGrenade || wType == RE::WEAPON_TYPE::kMine) continue;

                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    if (stack->IsEquipped()) {
                        const auto profile = GetProfileForWeapon(weap, stack->extra.get());
                        if (g_mcmSettings.enableLogging.load())
                            REX::INFO("[CSF][Profile] stage=equip weapon={:08X} profile={} excluded={} max={} rate={}",
                                weap->GetFormID(), profile.name, profile.isExcluded, profile.maxDurability, profile.degradeRate);
                        if (profile.isExcluded) continue;
                        if (!stack->extra) stack->extra = RE::BSTSmartPointer<RE::ExtraDataList>(new RE::ExtraDataList());

                        auto healthExtra = stack->extra->GetByType<RE::ExtraHealth>();

                        bool isDefaultEngineHealth = !healthExtra;

                        if (isDefaultEngineHealth) {
                            WakeUpAndRandomizeSingleStack(weap, stack, false, a_actor);
                        }

                        return;
                    }
                }
            }
        }
    }
}
