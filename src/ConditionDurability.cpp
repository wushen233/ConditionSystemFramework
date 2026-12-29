#include "pch.h"
#include "ConditionCore.h"
#include "ConditionUI.h"
#include "ProfileManager.h"
#include "ConditionMath.h"
#include "ConditionWear.h"
#include <fusionframework/WeaponTypes.h>

#include <random>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string_view>

#include <F4SE/Trampoline.h>
#include <fusionframework/Condition.h>
#include <fusionframework/Damage.h>
#include "RE/B/BGSObjectInstance.h"
#include "RE/B/BGSObjectInstanceExtra.h"
#include "RE/B/BGSDamageType.h"
#include "RE/B/BGSMod.h"
#include "RE/A/ActorEquipManager.h"

namespace ConditionSystem
{
    namespace {
        constexpr std::size_t kArmorResistanceTypes = 6;
        constexpr std::size_t kArmorHitZones = 6;

        struct ArmorResistancePieceSnapshot
        {
            std::uint32_t formID{};
            std::array<float, kArmorResistanceTypes> resistances{};
            std::array<bool, kArmorHitZones> covers{};
            float condition{ 1.0f };
            float nativeCondition{ 1.0f };
            bool conditionManaged{};
        };

        struct ArmorResistanceSnapshot
        {
            std::vector<ArmorResistancePieceSnapshot> pieces;
            std::uint64_t revision{};
            bool overrepairEnabled{};
            bool valid{};
        };

        std::shared_mutex g_armorResistanceSnapshotMutex;
        std::shared_ptr<const ArmorResistanceSnapshot> g_armorResistanceSnapshot;
        std::array<std::atomic<std::int64_t>, 72> g_armorResistanceLogTimes{};

        std::string_view ResistanceName(int a_position)
        {
            constexpr std::array<std::string_view, kArmorResistanceTypes> names{
                "DamageResist", "PoisonResist", "FireResist", "EnergyResist", "CryoResist", "RadResist"
            };
            return names[static_cast<std::size_t>(a_position)];
        }

        std::string_view HitZoneName(int a_zone)
        {
            constexpr std::array<std::string_view, kArmorHitZones> names{
                "head", "torso", "leftArm", "rightArm", "leftLeg", "rightLeg"
            };
            return names[static_cast<std::size_t>(a_zone)];
        }

        bool ShouldLogArmorResistance(int a_zone, int a_resistance, bool a_explosion)
        {
            const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            const auto index = (a_explosion ? 36u : 0u) + static_cast<std::size_t>(a_zone * 6 + a_resistance);
            auto previous = g_armorResistanceLogTimes[index].load(std::memory_order_relaxed);
            while (now - previous >= 500) {
                if (g_armorResistanceLogTimes[index].compare_exchange_weak(
                    previous, now, std::memory_order_relaxed)) return true;
            }
            return false;
        }

        int ResistancePosition(const RE::ActorValueInfo& a_resistance)
        {
            if (const auto* values = RE::ActorValue::GetSingleton()) {
                if (&a_resistance == values->damageResistance) return 0;
                if (&a_resistance == values->poisonResistance) return 1;
                if (&a_resistance == values->fireResistance) return 2;
                if (&a_resistance == values->energyResistance) return 3;
                if (&a_resistance == values->frostResistance) return 4;
                if (&a_resistance == values->radExposureResistance ||
                    &a_resistance == values->radIngestionResistance) return 5;
            }
            const std::string_view editorID{ a_resistance.formEditorID.c_str() ? a_resistance.formEditorID.c_str() : "" };
            if (editorID == "DamageResist") return 0;
            if (editorID == "PoisonResist") return 1;
            if (editorID == "FireResist") return 2;
            if (editorID == "EnergyResist") return 3;
            if (editorID == "CryoResist") return 4;
            if (editorID == "RadResistExposure" || editorID == "RadResistIngestion") return 5;
            return -1;
        }

        int HitZone(RE::BGSBodyPartDefs::LIMB_ENUM a_limb)
        {
            using enum RE::BGSBodyPartDefs::LIMB_ENUM;
            switch (a_limb) {
            case kHead1:
            case kHead2:
            case kEye1: return 0;
            case kLeftArm1:
            case kLeftArm2: return 2;
            case kRightArm1:
            case kRightArm2: return 3;
            case kLeftLeg1:
            case kLeftLeg2:
            case kLeftLeg3:
            case kLeftFoot: return 4;
            case kRightLeg1:
            case kRightLeg2:
            case kRightLeg3:
            case kRightFoot: return 5;
            default: return 1;
            }
        }

        std::array<bool, kArmorHitZones> ArmorHitZones(const RE::TESObjectARMO& a_armor)
        {
            const auto slots = static_cast<std::uint32_t>(a_armor.bipedModelData.bipedObjectSlots);
            const auto hasSlot = [slots](int a_slot) {
                return a_slot >= 30 && (slots & (1u << (a_slot - 30))) != 0;
            };
            const bool torso = hasSlot(33) || hasSlot(36) || hasSlot(41) || hasSlot(34) || hasSlot(35);
            return {
                hasSlot(30) || hasSlot(31) || hasSlot(32) || hasSlot(46) || hasSlot(47),
                torso,
                hasSlot(37) || hasSlot(42),
                hasSlot(38) || hasSlot(43),
                hasSlot(39) || hasSlot(44),
                hasSlot(40) || hasSlot(45)
            };
        }

        constexpr float kArmorPenaltyThreshold = 0.5f;

        float ArmorConditionResistanceScale(float a_condition)
        {
            if (a_condition < kArmorPenaltyThreshold) return std::clamp(a_condition / kArmorPenaltyThreshold, 0.0f, 1.0f);
            if (a_condition > 1.0f) return 1.0f + 0.2f * (a_condition - 1.0f);
            return 1.0f;
        }

        ArmorResistanceSnapshot BuildArmorResistanceSnapshot()
        {
            ArmorResistanceSnapshot snapshot;
            snapshot.revision = fusionframework::condition::Revision();
            snapshot.overrepairEnabled = g_mcmSettings.enableOverCondition.load();

            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || !player->inventoryList) return snapshot;

            RE::BSAutoReadLock inventoryLock{ player->inventoryList->rwLock };
            for (auto& item : player->inventoryList->data) {
                auto* armor = item.object ? item.object->As<RE::TESObjectARMO>() : nullptr;
                if (!armor) continue;

                for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    const bool equipped = stack->IsEquipped() ||
                        stack->flags.any(RE::BGSInventoryItem::Stack::Flag::kInvShouldEquip);
                    if (!equipped || stack->count > 1) continue;

                    ArmorResistancePieceSnapshot piece;
                    piece.formID = armor->GetFormID();
                    piece.covers = ArmorHitZones(*armor);
                    piece.conditionManaged = GetItemFlags(armor).enableDurabilitySystem;
                    const auto profile = GetProfileForArmor(armor, stack->extra ? stack->extra.get() : nullptr);
                    piece.conditionManaged = piece.conditionManaged && !profile.isExcluded;

                    RE::BSScrapArray<RE::BSTTuple<std::uint32_t, float>> resistanceValues;
                    RE::PipboyInventoryUtils::FillResistTypeInfo(item, stack, resistanceValues, 1.0f);
                    for (const auto& resistance : resistanceValues) {
                        if (resistance.first >= 1 && resistance.first <= kArmorResistanceTypes)
                            piece.resistances[resistance.first - 1] += resistance.second;
                    }

                    if (stack->extra) {
                        RE::BSAutoReadLock extraLock{ stack->extra->extraRWLock };
                        piece.nativeCondition = GetExtraDataDurabilityPercent(armor, stack->extra.get());
                        piece.condition = piece.nativeCondition;
                    }
                    snapshot.pieces.push_back(std::move(piece));
                }
            }
            snapshot.valid = true;
            return snapshot;
        }

        std::shared_ptr<const ArmorResistanceSnapshot> GetArmorResistanceSnapshot()
        {
            const auto revision = fusionframework::condition::Revision();
            const auto overrepairEnabled = g_mcmSettings.enableOverCondition.load();
            {
                std::shared_lock lock{ g_armorResistanceSnapshotMutex };
                if (g_armorResistanceSnapshot && g_armorResistanceSnapshot->valid &&
                    g_armorResistanceSnapshot->revision == revision &&
                    g_armorResistanceSnapshot->overrepairEnabled == overrepairEnabled)
                    return g_armorResistanceSnapshot;
            }

            std::unique_lock lock{ g_armorResistanceSnapshotMutex };
            if (!g_armorResistanceSnapshot || !g_armorResistanceSnapshot->valid ||
                g_armorResistanceSnapshot->revision != revision ||
                g_armorResistanceSnapshot->overrepairEnabled != overrepairEnabled)
                g_armorResistanceSnapshot = std::make_shared<ArmorResistanceSnapshot>(BuildArmorResistanceSnapshot());
            return g_armorResistanceSnapshot;
        }
    }

    static float CalculateRegionalHealth(const fusionframework::damage::HealthHit& a_hit,
        std::optional<Math::WearBasis>& regionalWear)
    {
        const float amount = a_hit.amount;
        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* source = a_hit.source;
        if (&a_hit.target != player || !source || !std::isfinite(amount) || amount <= 0.0f ||
            !g_mcmSettings.enableArmorCondition.load() ||
            !g_mcmSettings.armorConditionAffectsResistance.load())
            return amount;

        const bool explosion = (a_hit.flags & static_cast<std::uint32_t>(RE::HitData::Flag::kExplosion)) != 0;
        const auto limb = static_cast<RE::BGSBodyPartDefs::LIMB_ENUM>(a_hit.limb);
        if (limb == RE::BGSBodyPartDefs::LIMB_ENUM::kNone && !explosion) return amount;
        const int hitZone = HitZone(limb);
        const auto* actorValues = RE::ActorValue::GetSingleton();
        if (!actorValues || !actorValues->damageResistance) return amount;

        const auto snapshot = GetArmorResistanceSnapshot();
        if (!snapshot || !snapshot->valid) return amount;
        const bool logResistance = g_mcmSettings.enableLogging.load() &&
            ShouldLogArmorResistance(hitZone, 0, explosion);

        const auto resistancePair = [&](const RE::ActorValueInfo& resistance) {
            const int position = ResistancePosition(resistance);
            const float baseResistance = a_hit.target.GetActorValue(resistance);
            if (position < 0 || !std::isfinite(baseResistance) || baseResistance <= 0.0f) {
                if (logResistance)
                    REX::INFO("[CSF][ArmorResistancePost][Skip] av={:08X} position={} base={:.3f}",
                        resistance.GetFormID(), position, baseResistance);
                return std::pair{ baseResistance, baseResistance };
            }

            float allArmorResistance = 0.0f;
            float regionalArmorResistance = 0.0f;
            for (const auto& piece : snapshot->pieces) {
                const float pieceResistance = piece.resistances[static_cast<std::size_t>(position)];
                allArmorResistance += pieceResistance;
                if (!explosion && !piece.covers[static_cast<std::size_t>(hitZone)]) continue;
                const float conditionScale = piece.conditionManaged ?
                    ArmorConditionResistanceScale(piece.condition) : 1.0f;
                regionalArmorResistance += pieceResistance * conditionScale;
            }
            const float nonArmorResistance = std::max(0.0f, baseResistance - allArmorResistance);
            const float regionalResistance = nonArmorResistance + regionalArmorResistance;
            if (logResistance)
                REX::INFO("[CSF][ArmorResistancePost][Breakdown] zone={} av={:08X} type={} base={:.3f} armorSum={:.3f} residual={:.3f} regionArmor={:.3f} regional={:.3f}",
                    HitZoneName(hitZone), resistance.GetFormID(), ResistanceName(position), baseResistance,
                    allArmorResistance, nonArmorResistance, regionalArmorResistance, regionalResistance);
            return std::pair{ baseResistance, regionalResistance };
        };

        constexpr float damageFactor = 0.15f;
        constexpr float reductionExponent = 0.365f;
        const auto retainedDamage = [](float damage, float resistance) {
            if (!std::isfinite(damage) || damage <= 0.0f) return 0.0f;
            if (!std::isfinite(resistance) || resistance <= 0.0f) return damage * 0.99f;
            const float coefficient = std::clamp(
                std::pow(damageFactor * damage / resistance, reductionExponent), 0.01f, 0.99f);
            return damage * coefficient;
        };

        float typedDamage = 0.0f;
        if (source->damageTypes) {
            for (const auto& entry : *source->damageTypes) {
                if (!std::isfinite(entry.second.f) || entry.second.f < 0.0f) return amount;
                typedDamage += entry.second.f;
            }
        }
        if (!std::isfinite(source->totalDamage) || source->totalDamage <= 0.0f ||
            !std::isfinite(typedDamage)) return amount;
        // Typed entries and their absorption precede the scaling seen in totalDamage.
        const float physicalDamage = typedDamage > 0.0f ?
            source->physicalDamage + source->resistedPhysicalDamage : source->totalDamage;
        if (!std::isfinite(physicalDamage)) return amount;
        float baseDamage = 0.0f;
        float regionalDamage = 0.0f;
        const auto [basePhysicalResistance, regionalPhysicalResistance] = resistancePair(*actorValues->damageResistance);
        const float basePhysicalDamage = retainedDamage(physicalDamage, basePhysicalResistance);
        const float regionalPhysicalDamage = retainedDamage(physicalDamage, regionalPhysicalResistance);
        baseDamage += basePhysicalDamage;
        regionalDamage += regionalPhysicalDamage;
        if (logResistance) {
            REX::INFO("[CSF][ArmorResistancePost][Channel] type=physical damage={:.5f} baseResist={:.3f} regionalResist={:.3f} baseDamage={:.5f} regionalDamage={:.5f}",
                physicalDamage, basePhysicalResistance, regionalPhysicalResistance,
                basePhysicalDamage, regionalPhysicalDamage);
        }

        if (source->damageTypes) {
            for (const auto& entry : *source->damageTypes) {
                const float damage = std::max(0.0f, entry.second.f);
                auto* damageType = entry.first ? entry.first->As<RE::BGSDamageType>() : nullptr;
                const auto* resistance = damageType ? damageType->data.resistance : nullptr;
                if (!resistance) {
                    baseDamage += damage;
                    regionalDamage += damage;
                    continue;
                }
                const auto [base, regional] = resistancePair(*resistance);
                const float baseTypedDamage = retainedDamage(damage, base);
                const float regionalTypedDamage = retainedDamage(damage, regional);
                baseDamage += baseTypedDamage;
                regionalDamage += regionalTypedDamage;
                if (logResistance) {
                    REX::INFO("[CSF][ArmorResistancePost][Channel] type={:08X} damage={:.5f} baseResist={:.3f} regionalResist={:.3f} baseDamage={:.5f} regionalDamage={:.5f}",
                        entry.first->GetFormID(), damage, base, regional, baseTypedDamage, regionalTypedDamage);
                }
            }
        }

        if (!std::isfinite(baseDamage) || !std::isfinite(regionalDamage) || baseDamage <= 0.0f)
            return amount;
        const float physical = source->physicalDamage;
        const float absorbed = source->resistedPhysicalDamage;
        const float typedAbsorbed = source->resistedTypedDamage;
        const float tolerance = std::max(0.0001f, source->totalDamage * 0.0001f);
        if (!std::isfinite(physical) || !std::isfinite(absorbed) || !std::isfinite(typedAbsorbed) ||
            physical < 0.0f || absorbed < 0.0f || typedAbsorbed < 0.0f || typedAbsorbed > typedDamage ||
            (typedDamage == 0.0f && std::abs(physical + absorbed - physicalDamage) > tolerance)) {
            if (logResistance)
                REX::INFO("[CSF][ArmorResistancePost][Skip] inconsistent totals raw={:.5f} physical={:.5f} absorbed={:.5f} typed={:.5f} typedAbsorbed={:.5f}",
                    source->totalDamage, physical, absorbed, typedDamage, typedAbsorbed);
            return amount;
        }

        const float typedRetained = typedDamage - typedAbsorbed;
        const float typedOutput = source->totalDamage - physicalDamage;
        if (typedDamage > 0.0f && (typedOutput < 0.0f || typedRetained <= 0.0f)) {
            if (logResistance)
                REX::INFO("[CSF][ArmorResistancePost][Skip] typedOutput={:.5f} typedRetained={:.5f}", typedOutput, typedRetained);
            return amount;
        }
        const float typedScale = typedDamage > 0.0f ? typedOutput / typedRetained : 1.0f;
        const float observed = physical + typedOutput;
        if (observed <= 0.0f) return amount;
        const float adjustedTyped = Math::AdjustRetained(typedDamage, typedRetained,
            baseDamage - basePhysicalDamage, regionalDamage - regionalPhysicalDamage);
        const float adjustedPhysical = Math::AdjustRetained(physicalDamage, physical, basePhysicalDamage, regionalPhysicalDamage);
        const float adjusted = adjustedPhysical + adjustedTyped * typedScale;
        if (logResistance && typedDamage > 0.0f)
            REX::INFO("[CSF][ArmorResistancePost][Typed] raw={:.5f} absorbed={:.5f} retained={:.5f} output={:.5f} scale={:.5f} adjustedOutput={:.5f}",
                typedDamage, typedAbsorbed, typedRetained, typedOutput, typedScale, adjustedTyped * typedScale);
        const float factor = adjusted / observed;
        const float result = amount * factor;
        if (!std::isfinite(result) || result < 0.0f) return amount;

        // Health includes downstream scaling. Wear uses both channels before that scaling.
        regionalWear = Math::RegionalWear(physicalDamage, adjustedPhysical, typedDamage, adjustedTyped);

        if (logResistance) {
            REX::INFO("[CSF][ArmorResistancePost][Observed] retained={:.5f} adjusted={:.5f} absorbedPhysical={:.5f} absorbedTyped={:.5f}",
                observed, adjusted, absorbed, typedAbsorbed);
            REX::INFO("[CSF][ArmorResistancePost] target={:08X} limb={} zone={} explosion={} amountBefore={:.5f} amountAfter={:.5f} totalDamage={:.5f} physicalDamage={:.5f} typedDamage={:.5f} baseModeled={:.5f} regionalModeled={:.5f} factor={:.5f} typedCount={}",
                a_hit.target.GetFormID(), a_hit.limb, HitZoneName(hitZone), explosion, amount, result,
                source->totalDamage, physicalDamage, typedDamage, baseDamage, regionalDamage,
                factor, source->damageTypes ? source->damageTypes->size() : 0);
            for (const auto& piece : snapshot->pieces) {
                const bool covered = piece.covers[static_cast<std::size_t>(hitZone)];
                const bool contributes = explosion || covered;
                const float conditionScale = piece.conditionManaged ?
                    ArmorConditionResistanceScale(piece.condition) : 1.0f;
                REX::INFO("[CSF][ArmorResistancePost][Piece] armor={:08X} managed={} covered={} contributes={} condition={:.7f} nativeCondition={:.7f} physicalResistance={:.3f} appliedScale={:.7f} R55 scaledPhysical={:.5f}",
                    piece.formID, piece.conditionManaged, covered, contributes, piece.condition,
                    piece.nativeCondition, piece.resistances[0], contributes ? conditionScale : 0.0f,
                    contributes ? piece.resistances[0] * conditionScale : 0.0f);
            }
        }
        return result;
    }

    // =========================================================================
    // 武器性能衰减倍率
    // =========================================================================

    float GetWeaponDegradationMultiplier(float durabilityPercent)
    {
        const auto mode = g_mcmSettings.degradationMode.load() == 1 ?
            Math::WeaponDegradationMode::Fallout76 : Math::WeaponDegradationMode::NewVegas;
        return Math::WeaponDegradationMultiplier(
            mode,
            durabilityPercent,
            g_mcmSettings.penaltyThreshold.load(),
            g_mcmSettings.penaltyMultMid.load(),
            g_mcmSettings.penaltyMultLow.load(),
            g_mcmSettings.linearMinMult.load());
    }

    float GetWeaponDamageMultiplier(float durabilityPercent)
    {
        const auto mode = g_mcmSettings.degradationMode.load() == 1 ?
            Math::WeaponDegradationMode::Fallout76 : Math::WeaponDegradationMode::NewVegas;
        return Math::WeaponDamageMultiplier(
            mode,
            durabilityPercent,
            g_mcmSettings.penaltyThreshold.load(),
            g_mcmSettings.penaltyMultMid.load(),
            g_mcmSettings.penaltyMultLow.load(),
            g_mcmSettings.linearMinMult.load());
    }

    float ArmorRepairScale(float condition)
    {
        return g_mcmSettings.armorConditionAffectsResistance.load() ? ArmorConditionResistanceScale(condition) : 1.0f;
    }

    float ConditionMarkerThreshold(RE::TESBoundObject* object)
    {
        if (!object || !GetItemFlags(object).enableDurabilitySystem) return 0.0f;
        if (object->As<RE::TESObjectARMO>()) {
            return g_mcmSettings.enableArmorCondition.load() && g_mcmSettings.armorConditionAffectsResistance.load() ?
                kArmorPenaltyThreshold : 0.0f;
        }
        auto* weapon = object->As<RE::TESObjectWEAP>();
        if (!weapon || !g_mcmSettings.enableWeaponCondition.load() ||
            !g_mcmSettings.weaponConditionAffectsDamage.load() || g_mcmSettings.degradationMode.load() == 1) return 0.0f;
        const auto type = weapon->weaponData.type.get();
        if (type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine) return 0.0f;
        const float threshold = GetWeaponDegradationThreshold();
        if (g_mcmSettings.penaltyMultMid.load() < 1.0f) return threshold;
        return g_mcmSettings.penaltyMultLow.load() < 1.0f ? threshold * 0.5f : 0.0f;
    }

    float GetWeaponDegradationThreshold()
    {
        const auto mode = g_mcmSettings.degradationMode.load() == 1 ?
            Math::WeaponDegradationMode::Fallout76 : Math::WeaponDegradationMode::NewVegas;
        return Math::WeaponDegradationThreshold(mode, g_mcmSettings.penaltyThreshold.load());
    }

    // =========================================================================
    // 引擎原生抗性提取 (抛弃盲猜)
    // =========================================================================

    static float GetNativeEffectiveResistance(RE::BGSInventoryItem* a_item, RE::BGSInventoryItem::Stack* a_stack, RE::TESObjectARMO* a_armor, const RE::HitData* a_hitData, const std::vector<std::string>& a_magicKeywords)
    {
        if (!a_item || !a_armor) return 0.0f;

        RE::BSScrapArray<RE::BSTTuple<std::uint32_t, float>> resistValues;
        RE::PipboyInventoryUtils::FillResistTypeInfo(*a_item, a_stack, resistValues, 1.0f);

        float totalResist = 0.0f;
        bool hasTypedDamage = false;

        if (a_hitData && a_hitData->damageTypes) {
            for (const auto& dmgTuple : *a_hitData->damageTypes) {
                if (auto dmgType = dmgTuple.first->As<RE::BGSDamageType>()) {
                    if (auto avInfo = dmgType->data.resistance) {
                        hasTypedDamage = true;
                        std::string avName = avInfo->formEditorID.c_str() ? avInfo->formEditorID.c_str() : "";
                        std::uint32_t idx = 1;
                        if (avName == "PoisonResist") idx = 2;
                        else if (avName == "FireResist") idx = 3;
                        else if (avName == "EnergyResist") idx = 4;
                        else if (avName == "CryoResist") idx = 5;
                        else if (avName == "RadResistExposure" || avName == "RadResistIngestion") idx = 6;

                        for (const auto& res : resistValues) {
                            if (res.first == idx) { totalResist += res.second; break; }
                        }
                    }
                }
            }
        }
        else if (!a_magicKeywords.empty()) {
            for (const auto& kw : a_magicKeywords) {
                if (kw.find("DamageType") != std::string::npos && kw.find("DamageTypePhysical") == std::string::npos) {
                    hasTypedDamage = true;
                    std::uint32_t idx = 999;
                    if (kw.find("Energy") != std::string::npos || kw.find("Electrical") != std::string::npos) idx = 4;
                    else if (kw.find("Radiation") != std::string::npos) idx = 6;
                    else if (kw.find("Poison") != std::string::npos || kw.find("Acid") != std::string::npos) idx = 2;
                    else if (kw.find("Fire") != std::string::npos) idx = 3;
                    else if (kw.find("Cryo") != std::string::npos || kw.find("Frost") != std::string::npos) idx = 5;

                    for (const auto& res : resistValues) {
                        if (res.first == idx) { totalResist += res.second; break; }
                    }
                }
            }
        }

        if (!hasTypedDamage || (a_hitData && a_hitData->physicalDamage > 0.0f)) {
            float physResist = static_cast<float>(a_armor->armorData.rating);
            for (const auto& res : resistValues) {
                if (res.first == 1) { physResist = res.second; break; }
            }
            totalResist += physResist;
        }

        // 核心实战减伤：如果护甲耐久低于 50%，防御力随之崩塌
        float currentDurability = GetStackDurabilityPercent(a_armor, a_stack);
        if (currentDurability < kArmorPenaltyThreshold) {
            float penaltyMult = currentDurability / kArmorPenaltyThreshold; // 50%耐久=100%抗性，25%耐久=50%抗性，0%耐久=0抗性
            if (penaltyMult < 0.0f) penaltyMult = 0.0f;
            totalResist *= penaltyMult;

            if (g_mcmSettings.enableLogging.load()) {
                REX::INFO("  -> [破损惩罚] 护甲耐久不足 50% (当前:{:.1f}%), 原生抗性衰减至原本的 {:.1f}%", currentDurability * 100.0f, penaltyMult * 100.0f);
            }
        }

        return totalResist;
    }

    // =========================================================================
    // 共享工具：遍历 ExtraDataList 上的所有 omod，累积磨损效果
    // =========================================================================

    struct OmodAccumulator {
        float degradeMult = 1.0f;         // 累乘
        float degradeRateFlat = 0.0f;     // 累加
        float maxDurabilityMult = 1.0f;   // 累乘
        bool immuneToJam = false;         // 逻辑或
    };

    static OmodAccumulator AccumulateOmodEffects(RE::ExtraDataList* a_extra, const char* a_logPrefix)
    {
        OmodAccumulator result;
        if (!a_extra) return result;

        auto objInstExtra = a_extra->GetByType<RE::BGSObjectInstanceExtra>();
        if (!objInstExtra) return result;
        if (!objInstExtra->values || objInstExtra->itemIndex == static_cast<std::uint16_t>(-1)) return result;

        auto idxDataSpan = objInstExtra->GetIndexData();
        for (const auto& idxData : idxDataSpan) {
            if (idxData.disabled) continue;
            auto omodForm = RE::TESForm::GetFormByID(idxData.objectID);
            if (!omodForm) continue;
            auto omod = omodForm->As<RE::BGSMod::Attachment::Mod>();
            if (!omod) continue;

            OmodProfile omodProf = GetProfileForOmod(omod);
            result.degradeMult *= omodProf.degradeMult;
            result.degradeRateFlat += omodProf.degradeRateFlat;
            result.maxDurabilityMult *= omodProf.maxDurabilityMult;
            if (omodProf.immuneToJam) result.immuneToJam = true;

            if (g_mcmSettings.enableLogging.load()) {
                REX::INFO("  -> [{}] {}: degradeMult={:.2f}, rateFlat={:.2f}, maxDurMult={:.2f}{}",
                    a_logPrefix, omodProf.name, omodProf.degradeMult, omodProf.degradeRateFlat, omodProf.maxDurabilityMult,
                    omodProf.immuneToJam ? ", immuneToJam=true" : "");
            }
        }
        return result;
    }

    struct WeaponEffects : OmodAccumulator {
        RE::TESAmmo* ammo{};
    };

    static WeaponEffects ResolveWeaponEffects(RE::BGSInventoryItem::Stack* stack)
    {
        WeaponEffects result;
        if (stack->extra) {
            auto* extra = stack->extra.get();
            if (auto* legendary = extra->GetLegendaryMod()) {
                const auto modifier = GetProfileForModifier(static_cast<RE::TESForm*>(legendary));
                result.degradeMult *= modifier.degradeMult;
                result.immuneToJam = modifier.immuneToJam;
            }

            const auto omods = AccumulateOmodEffects(extra, "OMOD");
            result.degradeMult *= omods.degradeMult;
            result.degradeRateFlat += omods.degradeRateFlat;
            result.immuneToJam = result.immuneToJam || omods.immuneToJam;

            if (auto instance = extra->GetByType<RE::ExtraInstanceData>(); instance && instance->data) {
                auto* instanceData = static_cast<RE::TESObjectWEAP::InstanceData*>(instance->data.get());
                if (instanceData->keywords) {
                    std::shared_lock profileLock{ g_profileMutex };
                    for (const auto& modifier : g_modifierProfiles) {
                        if (modifier.keywords.empty()) continue;
                        for (const auto& andGroup : modifier.keywords) {
                            bool matched = true;
                            for (const auto& keyword : andGroup) {
                                bool found{};
                                for (std::uint32_t i = 0; i < instanceData->keywords->numKeywords; ++i) {
                                    auto* instanceKeyword = instanceData->keywords->keywords ? instanceData->keywords->keywords[i] : nullptr;
                                    const char* editorID = instanceKeyword ? instanceKeyword->GetFormEditorID() : nullptr;
                                    if (editorID && _stricmp(editorID, keyword.c_str()) == 0) {
                                        found = true;
                                        break;
                                    }
                                }
                                if (!found) { matched = false; break; }
                            }
                            if (matched) {
                                result.degradeMult *= modifier.degradeMult;
                                result.immuneToJam = result.immuneToJam || modifier.immuneToJam;
                                break;
                            }
                        }
                    }
                }
                result.ammo = instanceData->ammo;
            }
        }
        return result;
    }

    bool IsWeaponFaultImmune(RE::BGSInventoryItem::Stack* stack)
    {
        return stack && ResolveWeaponEffects(stack).immuneToJam;
    }

    // =========================================================================
    // 共享工具：耐久归零时发送 HUD 消息并钳制 ExtraHealth
    // =========================================================================

    static void NotifyDurabilityDepleted(RE::Actor* a_actor, const char* a_hudMessage)
    {
        if (a_actor == RE::PlayerCharacter::GetSingleton()) {
            RE::SendHUDMessage::ShowHUDMessage(a_hudMessage, "UIActionDeny", true, true);
        }
    }

    static std::optional<fusionframework::condition::EquipmentSelection> SelectFrameworkStack(
        RE::TESObjectREFR& a_owner, RE::TESBoundObject* a_object, RE::BGSInventoryItem::Stack* a_targetStack)
    {
        if (!a_owner.inventoryList || !a_object || !a_targetStack) return std::nullopt;
        for (auto& item : a_owner.inventoryList->data) {
            if (item.object != a_object) continue;
            std::uint32_t index{};
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
                if (stack == a_targetStack) {
                    return fusionframework::condition::SelectEquipment(a_owner, a_object, index);
                }
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    bool WriteConditionToFramework(RE::TESObjectREFR& a_owner, RE::TESBoundObject* a_object,
        RE::BGSInventoryItem::Stack* a_stack, float a_condition)
    {
        auto selected = SelectFrameworkStack(a_owner, a_object, a_stack);
        auto current = selected ? fusionframework::condition::RefreshSelection(*selected) : std::nullopt;
        return current && fusionframework::condition::WriteCondition(*current, a_condition).applied;
    }

    // =========================================================================
    // 武器耐久扣除 (远程/近战)
    // =========================================================================

    namespace {
        struct WeaponWearPlan
        {
            fusionframework::condition::EquipmentSelection selected;
            RE::TESObjectWEAP* weapon{};
            RE::TESAmmo* ammo{};
            WeaponProfile profile;
            WeaponInstanceIdentity identity;
            float initialHealth{};
            float finalHealth{};
            float loss{};
            float cost{};
            float remainingPoints{};
            bool immuneToJam{};
        };

        std::atomic<bool> frameworkWeaponWearRegistered{};
        std::atomic<bool> frameworkNpcWeaponInitializationRegistered{};

        bool NpcNonTeammate(RE::Actor& actor)
        {
            return !actor.IsPlayerRef() && !(actor.niFlags.flags & (1U << 26));
        }

        bool NpcWeaponActive(bool fired)
        {
            return g_mcmSettings.enableWeaponCondition.load() &&
                (g_mcmSettings.npcWear.load() || (fired && g_mcmSettings.npcFaults.load()));
        }

        void ApplyNpcWeapon(const fusionframework::condition::EquipmentSelection& captured, bool fired, std::uint32_t hand)
        {
            using namespace fusionframework::condition;
            if (!NpcWeaponActive(fired)) return;
            const auto owner = captured.owner.get();
            auto* actor = owner ? owner->As<RE::Actor>() : nullptr;
            if (!actor || !NpcNonTeammate(*actor)) return;
            auto current = RefreshSelection(captured);
            if (!current || !current->stack || !current->stack->IsEquipped() || current->count != 1 ||
                !std::isfinite(current->health) || current->health <= 0.0f) return;
            auto* weapon = current->object->As<RE::TESObjectWEAP>();
            auto* stack = current->stack.get();
            if (!weapon || !GetItemFlags(weapon).enableDurabilitySystem) return;
            if (!stack->extra || !stack->extra->GetByType<RE::ExtraHealth>()) {
                const auto initial = GenerateInitialDurabilityCondition(weapon, false, actor);
                const auto receipt = WriteCondition(*current, initial);
                if (!receipt.applied || !receipt.selected || receipt.selected->stack.get() != stack ||
                    !stack->IsEquipped() || !stack->extra || receipt.selected->health <= 0.0f) return;
                current = receipt.selected;
            }
            const auto profile = GetProfileForWeapon(weapon, stack->extra.get());
            if (profile.isExcluded) return;
            const auto effects = ResolveWeaponEffects(stack);
            auto* ammo = effects.ammo ? effects.ammo : weapon->weaponData.ammo;
            const float before = current->health;
            const float maximum = GetEffectiveMaxDurability(weapon, stack->extra.get());
            if (!std::isfinite(maximum) || maximum <= 0.0f) return;
            const float cost = g_mcmSettings.npcWear.load() ? Math::WeaponWear(profile.degradeRate,
                effects.degradeMult, GetProfileForAmmo(ammo).weaponWearMult, 1.0f, effects.degradeRateFlat,
                0.0f, g_mcmSettings.weaponWearMultiplier.load()) : 0.0f;
            if (!std::isfinite(cost)) return;
            if (cost > 0.0f) {
                const float remaining = before * maximum - cost;
                const float after = remaining < 0.5f ? 0.0f : remaining / maximum;
                const auto written = WriteCondition(*current, after);
                if (g_mcmSettings.enableLogging.load())
                    REX::INFO("[CSF][NpcWear] actor={:08X} weapon={:08X} fired={} before={:.7f} expected={:.7f} observed={:.7f} applied={}",
                        actor->GetFormID(), weapon->GetFormID(), fired, before, after,
                        written.selected ? written.selected->health : -1.0f, written.applied);
                if (!written.applied || !written.selected) return;
                if (written.selected->health <= 0.0f) {
                    if (!actor->IsDead(false)) UnequipBroken(written);
                    return;
                }
                current = written.selected;
            }
            if (!fired || actor->IsDead(false) || !g_mcmSettings.npcFaults.load() || effects.immuneToJam ||
                current->health >= g_mcmSettings.jamThreshold.load() || !current->stack->IsEquipped()) return;
            const auto mechanism = GetWeaponMechanism(weapon, ammo, &profile);
            if (mechanism == WeaponMechanism::Auto || !RollForJam(current->health, mechanism)) return;
            const RE::BGSObjectInstanceT<RE::TESObjectWEAP> equipped{ weapon, current->instance.get() };
            const bool accepted = actor->ReloadWeapon(equipped, RE::BGSEquipIndex{ hand });
            if (g_mcmSettings.enableLogging.load())
                REX::INFO("[CSF][NpcFault] actor={:08X} weapon={:08X} health={:.7f} reloadAccepted={}",
                    actor->GetFormID(), weapon->GetFormID(), current->health, accepted);
        }

        void QueueNpcWeapon(RE::Actor& actor, const RE::BGSObjectInstance& weapon, bool fired, std::uint32_t hand)
        {
            if (!NpcWeaponActive(fired) || !NpcNonTeammate(actor) || actor.IsDead(false)) return;
            auto* tasks = F4SE::GetTaskInterface();
            if (!tasks) return;
            auto selected = fusionframework::condition::SelectEquippedWeapon(actor, weapon, hand);
            if (selected) tasks->AddTask([captured = std::move(*selected), fired, hand] {
                ApplyNpcWeapon(captured, fired, hand);
            });
        }

        // Match Fusion's native event ABI. Its condition loss callback only receives player attacks.
        struct NpcFiredEvent {
            const RE::BGSObjectInstanceT<RE::TESObjectWEAP>* weapon;
            RE::NiPointer<RE::TESObjectREFR> shooter;
            const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>* projectiles;
        };
        static_assert(sizeof(NpcFiredEvent) == 0x18);

        class NpcFiredSink final : public RE::BSTEventSink<NpcFiredEvent> {
            RE::BSEventNotifyControl ProcessEvent(const NpcFiredEvent& event, RE::BSTEventSource<NpcFiredEvent>*) override
            {
                constexpr auto next = RE::BSEventNotifyControl::kContinue;
                if (!NpcWeaponActive(true) || !event.shooter || !event.weapon || !event.weapon->object || !event.projectiles) return next;
                auto* actor = event.shooter->As<RE::Actor>();
                auto* base = event.weapon->object->As<RE::TESObjectWEAP>();
                if (actor && base && fusionframework::itemrules::IsRangedWeaponType(*base->weaponData.type) &&
                    std::ranges::any_of(*event.projectiles, [](const auto& projectile) { return static_cast<bool>(projectile); }))
                    QueueNpcWeapon(*actor, *event.weapon, true, 0);
                return next;
            }
        };

        std::optional<float> FrameworkNpcWeaponStartingCondition(
            RE::Actor& actor, const fusionframework::condition::EquipmentSelection& selected)
        {
            if (!selected.object || !selected.object->As<RE::TESObjectWEAP>()) return 1.0f;
            if (!GetItemFlagsRaw(selected.object).enableDurabilitySystem) return 1.0f;
            return GenerateInitialDurabilityCondition(selected.object, true, &actor);
        }

        std::optional<WeaponWearPlan> BuildWeaponWearPlan(
            const fusionframework::condition::EquipmentSelection& captured, std::optional<bool> wasOverheatedOverride = std::nullopt)
        {
            using namespace fusionframework::condition;
            auto selected = RefreshSelection(captured);
            if (!selected || !selected->stack || !selected->stack->IsEquipped() || selected->health <= 0.0f) return std::nullopt;

            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || selected->owner.get().get() != player) return std::nullopt;
            auto* weapon = selected->object ? selected->object->As<RE::TESObjectWEAP>() : nullptr;
            auto* stack = selected->stack.get();
            if (!weapon || !stack || !GetItemFlags(weapon).enableDurabilitySystem) return std::nullopt;

            const auto profile = GetProfileForWeapon(weapon, stack->extra ? stack->extra.get() : nullptr);
            if (profile.isExcluded) {
                if (g_mcmSettings.enableLogging.load())
                    REX::INFO("[CSF][Profile] stage=wear weapon={:08X} profile={} excluded=true", weapon->GetFormID(), profile.name);
                return std::nullopt;
            }

            if (!stack->extra || !stack->extra->GetByType<RE::ExtraHealth>()) {
                WakeUpAndRandomizeSingleStack(weapon, stack, false, player);
                selected = RefreshSelection(*selected);
                if (!selected || !selected->stack || !selected->stack->IsEquipped()) return std::nullopt;
                stack = selected->stack.get();
            }

            const auto effects = ResolveWeaponEffects(stack);
            const auto attachmentWearMultiplier = effects.degradeMult;
            const auto flatOmodWear = effects.degradeRateFlat;
            const bool immuneToJam = effects.immuneToJam;
            auto* ammo = effects.ammo;
            if (!ammo) ammo = weapon->weaponData.ammo;

            const auto ammoProfile = GetProfileForAmmo(ammo);
            float skillWearMultiplier = 1.0f;
            float skillWearFlat{};
            GetSkillWearEffects(weapon, stack->extra.get(), true, skillWearMultiplier, skillWearFlat);
            const float globalWear = g_mcmSettings.weaponWearMultiplier.load();
            const float maximum = GetEffectiveMaxDurability(weapon, stack->extra ? stack->extra.get() : nullptr);
            float cost = Math::WeaponWear(profile.degradeRate, attachmentWearMultiplier, ammoProfile.weaponWearMult,
                skillWearMultiplier, flatOmodWear, skillWearFlat, globalWear);
            if (g_mcmSettings.enableLogging.load()) {
                REX::INFO("[CSF][WeaponWear] weapon={:08X} ammo={:08X} profile={} rate={} attachment={} ammoMult={} skill={} omodFlat={} skillFlat={} global={} max={} immune={} preHeatCost={:.6f} action={}",
                    weapon->GetFormID(), ammo ? ammo->GetFormID() : 0, profile.name, profile.degradeRate, attachmentWearMultiplier,
                    ammoProfile.weaponWearMult, skillWearMultiplier, flatOmodWear, skillWearFlat, globalWear, maximum, immuneToJam, cost, cost <= 0 ? "zero" : "calculate");
            }
            if (cost <= 0.0f) return std::nullopt;

            const auto identity = BuildWeaponInstanceIdentity(weapon, stack);
            const bool hot = wasOverheatedOverride ? *wasOverheatedOverride :
                g_weaponFaultController.SnapshotFor(identity).IsOverheated();
            if (hot) {
                cost *= std::clamp(g_mcmSettings.overheatWearMultiplier.load(), 1.0f, 10.0f);
            }

            if (!std::isfinite(maximum) || maximum <= 0.0f || !std::isfinite(cost)) return std::nullopt;

            // The first wear event may have initialized the stack above. Base
            // the returned loss on the refreshed value that Framework will
            // actually subtract from, not the stale event snapshot.
            const float initialHealth = selected->health;
            const float currentHealth = NormalizeCondition(weapon, selected->health);
            const float remaining = std::max(currentHealth * maximum - cost, 0.0f);
            const float remainingPoints = std::round(remaining);
            const float finalHealth = NormalizeCondition(weapon, remainingPoints <= 0.0f ? 0.0f : remaining / maximum);
            const float loss = std::max(initialHealth - finalHealth, 0.0f);
            if (!std::isfinite(loss) || loss <= 0.0f) return std::nullopt;

            return WeaponWearPlan{ *selected, weapon, ammo, profile, identity, initialHealth, finalHealth,
                loss, cost, remainingPoints, immuneToJam };
        }

        void ApplyWeaponWearSideEffects(const WeaponWearPlan& plan)
        {

            if (plan.remainingPoints <= 0.0f) {
                ClearWeaponFault(plan.identity);
                g_weaponFaultController.ResetHeatForWeapon(plan.identity);
                if (auto* tasks = F4SE::GetTaskInterface()) {
                    tasks->AddTask([] {
                        RE::SendHUDMessage::ShowHUDMessage(
                            GetGameSettingText("sWeaponBreak", "$CSF_WeaponDestroyed"), "UIActionDeny", true, true);
                    });
                }
                return;
            }

            if (g_mcmSettings.iJammingPhase.load() == 0) {
                const auto mechanism = GetWeaponMechanism(plan.weapon, plan.ammo, &plan.profile);
                const bool canJam = mechanism != WeaponMechanism::None && mechanism != WeaponMechanism::Overheat && !plan.immuneToJam;
                const float threshold = g_mcmSettings.jamThreshold.load();
                if (canJam && threshold > 0.0f && plan.finalHealth < threshold && plan.finalHealth > 0.0f &&
                    RollForJam(plan.finalHealth, mechanism)) {
                    const bool left = GetEquippedWeaponInstanceIdentity() != plan.identity;
                    if (left && GetEquippedWeaponInstanceIdentity(1) != plan.identity) {
                        if (g_mcmSettings.enableLogging.load())
                            REX::INFO("[CSF][InstanceAudit] R53 action=skip_stale_wear form={:08X} extra={:X}",
                                plan.identity.weaponFormID, plan.identity.ExtraKey());
                        return;
                    }
                    if (mechanism == WeaponMechanism::EnergyFault) {
                        if (g_weaponFaultController.StartEnergyFault(plan.identity, g_mcmSettings.energyFaultDuration.load(), left))
                            RE::SendHUDMessage::ShowHUDMessage("$CSF_EnergyFault", "WPNPistol10mmFireDry", true, true);
                    } else if (g_weaponFaultController.StartBallisticJam(plan.identity, left)) {
                        RE::SendHUDMessage::ShowHUDMessage("$CSF_JammedNeedReload", "WPNPistol10mmFireDry", true, true);
                    }
                }
            }

        }

        float FrameworkWeaponLoss(const fusionframework::condition::EquipmentSelection& selected, bool bash)
        {
            const auto plan = g_mcmSettings.enableWeaponCondition.load() ? BuildWeaponWearPlan(selected) : std::nullopt;
            if (plan) {
                ApplyWeaponWearSideEffects(*plan);
                if (g_mcmSettings.enableLogging.load()) {
                    static std::atomic<std::uint64_t> sequence{};
                    const auto id = ++sequence;
                    const auto form = plan->weapon->GetFormID();
                    REX::INFO("[CSF][WeaponWear] use={} weapon={:08X} bash={} before={:.7f} expected={:.7f} cost={:.6f}",
                        id, form, bash, plan->initialHealth, plan->finalHealth, plan->cost);
                    if (auto* tasks = F4SE::GetTaskInterface()) {
                        tasks->AddTask([id, form, selection = plan->selected, expected = plan->finalHealth] {
                            const auto fresh = fusionframework::condition::RefreshSelection(selection);
                            REX::INFO("[CSF][WeaponWear] use={} weapon={:08X} readback={} observed={:.7f}",
                                id, form, !fresh ? "unavailable" : std::abs(fresh->health - expected) < 0.00001f ? "matched" : "different",
                                fresh ? fresh->health : -1.0f);
                        });
                    }
                }
            }

            // Price this shot at the previous heat level, even if it crosses the threshold.
            if (!bash && selected.stack && (!plan || plan->remainingPoints > 0.0f)) {
                const auto* stack = plan ? plan->selected.stack.get() : selected.stack.get();
                ProcessWeaponHeat(RE::PlayerCharacter::GetSingleton(), stack);
            }
            return plan ? plan->loss : 0.0f;
        }

    }

    bool IsFrameworkWeaponWearRegistered()
    {
        return frameworkWeaponWearRegistered.load(std::memory_order_acquire);
    }

    bool RegisterFrameworkWeaponWear()
    {
        static fusionframework::condition::Rules rules{};
        rules.weaponLoss = FrameworkWeaponLoss;
        rules.startingCondition = FrameworkNpcWeaponStartingCondition;
        const bool registered = fusionframework::condition::SetRules(&rules);
        frameworkWeaponWearRegistered.store(registered, std::memory_order_release);
        frameworkNpcWeaponInitializationRegistered.store(registered, std::memory_order_release);
        if (!registered) {
            REX::WARN("[CSF] Framework weapon wear registration failed; CSF event fallback remains enabled.");
            return false;
        }
        static std::once_flag npcRegistration;
        std::call_once(npcRegistration, [] {
            static NpcFiredSink sink;
            using Register = void (*)(RE::BSTEventSink<NpcFiredEvent>*);
            REL::Relocation<Register>{ REL::VariantID{ 528622, 2198914 } }(&sink);
        });
        REX::INFO("[CSF] Weapon wear registered with Fusion Framework condition rules.");
        return true;
    }

    bool IsFrameworkNpcWeaponInitializationRegistered()
    {
        return frameworkNpcWeaponInitializationRegistered.load(std::memory_order_acquire);
    }

    static void WearSelectedWeapon(const fusionframework::condition::EquipmentSelection& captured, bool wasOverheated)
    {
        using namespace fusionframework::condition;
        const auto plan = BuildWeaponWearPlan(captured, wasOverheated);
        if (!plan) return;
        const auto written = WriteCondition(plan->selected, plan->finalHealth);
        if (g_mcmSettings.enableLogging.load()) REX::INFO("[CSF][WeaponWear] weapon={:08X} fallbackApplied={} before={:.7f} expected={:.7f} cost={:.6f}",
            plan->weapon->GetFormID(), written.applied, plan->initialHealth, plan->finalHealth, plan->cost);
        if (!written.applied) return;
        ApplyWeaponWearSideEffects(*plan);
        if (plan->remainingPoints <= 0.0f) {
            UnequipBroken(written);
        }
    }

    void DeductEquippedWeaponDurability(RE::Actor* actor, bool requireMelee, std::uint32_t hand)
    {
        if (frameworkWeaponWearRegistered.load(std::memory_order_acquire)) return;
        if (!actor || actor != RE::PlayerCharacter::GetSingleton() || !actor->currentProcess) return;
        RE::BGSObjectInstance equipped{ nullptr, nullptr };
        actor->GetEquippedItem(&equipped, RE::BGSEquipIndex{ hand });
        auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!weapon) return;

        const auto type = weapon->weaponData.type.get();
        if (type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine ||
            requireMelee != (weapon->weaponData.ammo == nullptr)) return;

        const auto selected = fusionframework::condition::SelectEquippedWeapon(*actor, equipped, hand);
        if (!selected || !selected->stack) return;
        const auto owner = BuildWeaponInstanceIdentity(weapon, selected->stack.get());
        const bool wasOverheated = g_weaponFaultController.SnapshotFor(owner).IsOverheated();
        if (!requireMelee) ProcessWeaponHeat(actor, selected->stack.get());
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks || !g_mcmSettings.enableWeaponCondition.load()) return;
        tasks->AddTask([selection = *selected, wasOverheated] { WearSelectedWeapon(selection, wasOverheated); });
    }

    // =========================================================================
    // 共享工具：检测玩家是否在动力甲中，并返回各部位的覆盖状态
    // =========================================================================

    struct PACoverageResult {
        bool isInPAFrame;
        std::array<bool, 6> paCovers;
    };

    static PACoverageResult DetectPowerArmorCoverage(RE::Actor* a_actor)
    {
        PACoverageResult result{ false, {false, false, false, false, false, false} };
        if (a_actor != RE::PlayerCharacter::GetSingleton()) return result;

        result.isInPAFrame = RE::PowerArmor::PlayerInPowerArmor();
        if (!result.isInPAFrame || !a_actor->inventoryList) return result;

        for (auto& item : a_actor->inventoryList->data) {
            if (item.object && item.object->Is(RE::ENUM_FORM_ID::kARMO)) {
                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    bool isEffectivelyEquipped = stack->IsEquipped() || stack->flags.any(RE::BGSInventoryItem::Stack::Flag::kInvShouldEquip);
                    if (!isEffectivelyEquipped) continue;

                    auto armor = item.object->As<RE::TESObjectARMO>();
                    if (armor && HasKeywordString(armor, nullptr, "ArmorTypePower")) {
                        if (HasKeywordString(armor, nullptr, "dn_PowerArmor_Helmet")) result.paCovers[0] = true;
                        if (HasKeywordString(armor, nullptr, "dn_PowerArmor_Torso")) result.paCovers[1] = true;
                        if (HasKeywordString(armor, nullptr, "dn_PowerArmor_LeftArm")) result.paCovers[2] = true;
                        if (HasKeywordString(armor, nullptr, "dn_PowerArmor_RightArm")) result.paCovers[3] = true;
                        if (HasKeywordString(armor, nullptr, "dn_PowerArmor_LeftLeg")) result.paCovers[4] = true;
                        if (HasKeywordString(armor, nullptr, "dn_PowerArmor_RightLeg")) result.paCovers[5] = true;
                    }
                }
            }
        }
        return result;
    }

    // =========================================================================
    // 共享工具：从玩家背包收集受击装甲，返回命中装甲列表和外层覆盖状态
    // =========================================================================

    struct HitArmorEntry {
        RE::BGSInventoryItem* item;
        RE::TESObjectARMO* armor;
        RE::BGSInventoryItem::Stack* stack;
        ArmorProfile profile;
        bool isInner;
    };

    struct ArmorCollectionResult {
        std::vector<HitArmorEntry> hitArmors;
        std::array<bool, 6> outerCovers;
    };

    static ArmorCollectionResult CollectHitArmors(RE::Actor* a_actor, int mainZone, bool isExplosion)
    {
        ArmorCollectionResult result{ {}, {false, false, false, false, false, false} };
        if (!a_actor || !a_actor->inventoryList) return result;

        for (auto& item : a_actor->inventoryList->data) {
            if (item.object && item.object->Is(RE::ENUM_FORM_ID::kARMO)) {
                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    bool isEffectivelyEquipped = stack->IsEquipped() || stack->flags.any(RE::BGSInventoryItem::Stack::Flag::kInvShouldEquip);
                    if (!isEffectivelyEquipped) continue;

                    auto armor = item.object->As<RE::TESObjectARMO>();
                    if (!armor || HasKeywordString(armor, nullptr, "ArmorTypePower") || !GetItemFlags(armor).enableDurabilitySystem) continue;

                    ArmorProfile currentArmorProfile = GetProfileForArmor(
                        armor, stack->extra ? stack->extra.get() : nullptr);
                    if (currentArmorProfile.isExcluded) {
                        if (g_mcmSettings.enableLogging.load())
                            REX::INFO("[CSF][Profile] stage=wear armor={:08X} profile={} excluded=true", armor->GetFormID(), currentArmorProfile.name);
                        continue;
                    }

                    if (stack->count > 1) continue;

                    const auto slots = static_cast<std::uint32_t>(armor->bipedModelData.bipedObjectSlots);
                    const bool isInner = (slots & (1u << (33 - 30))) != 0;
                    const auto coverage = ArmorHitZones(*armor);
                    const bool zoneMatched = isExplosion ||
                        (mainZone >= 0 && mainZone < static_cast<int>(kArmorHitZones) && coverage[static_cast<std::size_t>(mainZone)]);

                    if (zoneMatched) {
                        if (!isInner) {
                            if (isExplosion) {
                                for (int i = 0; i < 6; i++) result.outerCovers[i] = true;
                            } else {
                                result.outerCovers[mainZone] = true;
                            }
                        }
                        result.hitArmors.push_back({ &item, armor, stack, currentArmorProfile, isInner });
                    }
                }
            }
        }
        return result;
    }

    // =========================================================================
    // 物理受击核心：护甲耐久扣除 (原生抗性 + 动力甲 + 次世代公式)
    // =========================================================================

    using WearSelections = std::vector<fusionframework::condition::EquipmentSelection>;

    struct ArmorWearInput
    {
        std::uint64_t hitId;
        int mainZone;
        bool isExplosion;
        bool usesHitData;
        float baseDamage;
        float wearRaw;
        float wearAbsorbed;
        float wearBlocked;
        std::uint32_t ammoId;
    };

    static void ApplyArmorWear(RE::Actor* a_actor, const ArmorWearInput& input,
        const std::vector<std::string>& damageKeywords, const WearSelections* captured)
    {
        const auto& [hitId, mainZone, isExplosion, usesHitData, baseDamage, wearRaw, wearAbsorbed, wearBlocked, ammoId] = input;
        const bool logWear = hitId != 0;
        auto* form = ammoId ? RE::TESForm::GetFormByID(ammoId) : nullptr;
        auto* ammo = form ? form->As<RE::TESAmmo>() : nullptr;
        const float armorDamageMult = ammo ? GetProfileForAmmo(ammo).armorDamageMult : 1.0f;
        if (logWear) {
            REX::INFO("[CSF][ArmorWear] hit={} ammo={:08X} multiplier={:.4f}", hitId, ammo ? ammo->GetFormID() : 0, armorDamageMult);
        }
        if (!std::isfinite(armorDamageMult) || armorDamageMult <= 0.0f) {
            if (logWear) REX::INFO("[CSF][Wear] hit={} skip=ammo_multiplier", hitId);
            return;
        }

        auto [isInPAFrame, paCovers] = DetectPowerArmorCoverage(a_actor);
        auto [hitArmorsVec, outerCovers] = CollectHitArmors(a_actor, mainZone, isExplosion);
        auto& hitArmors = hitArmorsVec;
        if (logWear) REX::INFO("[CSF][Wear] hit={} pieces={} zone={} explosion={}", hitId, hitArmors.size(), mainZone, isExplosion);

        for (auto& hitData : hitArmors) {
            if (captured) {
                const auto found = std::find_if(captured->begin(), captured->end(), [&](const auto& selection) {
                    return selection.object == hitData.armor && selection.stack.get() == hitData.stack;
                });
                if (found == captured->end() || !fusionframework::condition::RefreshSelection(*found)) {
                    if (logWear) REX::INFO("[CSF][Wear] hit={} armor={:08X} skip=selection_changed", hitId, hitData.armor->GetFormID());
                    continue;
                }
            }
            std::string armorName = "未知服装";
            if (auto fullName = hitData.armor->As<RE::TESFullName>()) {
                if (fullName->GetFullName()) armorName = GameUTF8ToLocal(fullName->GetFullName());
            }

            int actualHitZone = mainZone;
            if (isExplosion) {
                if (hitData.isInner) {
                    actualHitZone = 1;
                }
                else {
                    std::uint32_t slots = static_cast<std::uint32_t>(hitData.armor->bipedModelData.bipedObjectSlots);
                    if (slots & (1 << (30 - 30)) || slots & (1 << (31 - 30))) actualHitZone = 0;
                    else if (slots & (1 << (37 - 30)) || slots & (1 << (42 - 30))) actualHitZone = 2;
                    else if (slots & (1 << (38 - 30)) || slots & (1 << (43 - 30))) actualHitZone = 3;
                    else if (slots & (1 << (39 - 30)) || slots & (1 << (44 - 30))) actualHitZone = 4;
                    else if (slots & (1 << (40 - 30)) || slots & (1 << (45 - 30))) actualHitZone = 5;
                    else actualHitZone = 1;
                }
            }

            const auto armorId = hitData.armor->GetFormID();
            if (isInPAFrame && paCovers[actualHitZone]) {
                if (logWear) REX::INFO("[CSF][Wear] hit={} armor={:08X} skip=pa_cover", hitId, armorId);
                if (g_mcmSettings.enableLogging.load()) REX::INFO("  -> [动力甲绝对防护] 完美吸收了打向内部 [{}] 的伤害！", armorName);
                continue;
            }

            float paFrameMultiplier = 1.0f;
            if (isInPAFrame) paFrameMultiplier = 0.5f;

            float layerMultiplier = 1.0f;
            if (hitData.isInner && outerCovers[actualHitZone]) layerMultiplier = 0.15f;

            float durabilityCost{};
            if (hitData.profile.useFlatDegrade) {
                durabilityCost = hitData.profile.degradeRate * armorDamageMult * layerMultiplier * paFrameMultiplier;
                if (g_mcmSettings.enableLogging.load()) REX::INFO("  -> [固定磨损] 触发，忽略机制使用固定值。");
            }
            else {
                if (usesHitData) {
                    const float totalResisted = wearAbsorbed;
                    const float totalRawDamage = wearRaw;
                    const float blockPercentage = wearBlocked;

                    float scratchMultiplier = 1.0f;
                    std::string resultStr = "常规拦截吸收";

                    const auto phase = Math::SelectArmorWearPhase(blockPercentage,
                        g_damageFormula.glanceThreshold, g_damageFormula.scratchThreshold);
                    if (phase == Math::ArmorWearPhase::Glance) {
                        resultStr = "完美防御/装甲全额承受冲击";
                        scratchMultiplier = g_damageFormula.glanceMultiplier;
                    }
                    else if (phase == Math::ArmorWearPhase::Scratch) {
                        resultStr = "护甲被贯穿/未起到有效拦截";
                        scratchMultiplier = g_damageFormula.scratchMultiplier;
                    }

                    durabilityCost = totalResisted * g_damageFormula.durabilityDamageConstant * scratchMultiplier * layerMultiplier * paFrameMultiplier * armorDamageMult;

                    if (g_mcmSettings.enableLogging.load()) {
                        REX::INFO("  -> [次世代拦截结算] 原始总伤: {:.1f} | 真实吸收: {:.1f} (拦截率: {:.1f}%)", totalRawDamage, totalResisted, blockPercentage * 100.0f);
                        REX::INFO("  -> [装甲损耗判定] {} -> 状态: [{}], 最终扣除外壳耐久: {:.3f}", armorName, resultStr, durabilityCost);
                    }
                }
                else {
                    float effectiveResist = GetNativeEffectiveResistance(hitData.item, hitData.stack, hitData.armor, nullptr, damageKeywords);
                    float hardness = g_damageFormula.baseHardness + effectiveResist;
                    if (hardness < 1.0f) hardness = 1.0f;

                    durabilityCost = Math::ImpactWear(baseDamage, hardness, armorDamageMult) *
                        g_damageFormula.durabilityDamageConstant * layerMultiplier * paFrameMultiplier;

                    if (g_mcmSettings.enableLogging.load()) {
                        REX::INFO("  -> [次世代引擎抗性联动] 提取护甲有效抗性: {:.1f} -> 计算得出最终硬度: {:.1f}", effectiveResist, hardness);
                        REX::INFO("  -> [装甲损耗判定] {} -> 扣除护甲耐久基数: {:.3f}", armorName, durabilityCost);
                    }
                }
            }

            // 共享 omod 遍历：护甲上已安装的改装件影响耐久损耗
            auto omodResult = AccumulateOmodEffects(hitData.stack->extra ? hitData.stack->extra.get() : nullptr, "OMOD-护甲");
            float skillWearMult = 1.0f;
            float skillWearFlat = 0.0f;
            if (a_actor == RE::PlayerCharacter::GetSingleton())
                GetSkillWearEffects(hitData.armor, hitData.stack->extra ? hitData.stack->extra.get() : nullptr, false, skillWearMult, skillWearFlat);
            const float baseCost = durabilityCost;
            const float globalWear = g_mcmSettings.armorWearMultiplier.load();
            durabilityCost = Math::ArmorWear(durabilityCost, omodResult.degradeMult, skillWearMult,
                omodResult.degradeRateFlat, skillWearFlat, globalWear);
            if (logWear) REX::INFO("[CSF][Wear] hit={} armor={:08X} profile={} zone={} inner={} mode={} layer={} frame={} base={:.6f} omod={} skill={} omodFlat={} skillFlat={} global={} cost={:.6f} action={}",
                hitId, armorId, hitData.profile.name, actualHitZone, hitData.isInner, hitData.profile.useFlatDegrade ? "flat" : usesHitData ? "absorbed" : "impact",
                layerMultiplier, paFrameMultiplier, baseCost, omodResult.degradeMult, skillWearMult, omodResult.degradeRateFlat,
                skillWearFlat, globalWear, durabilityCost, durabilityCost <= 0.0f ? "zero" : "calculate");
            if (durabilityCost <= 0.0f) continue;
            const float effectiveMaximum = GetEffectiveMaxDurability(
                hitData.armor, hitData.stack->extra ? hitData.stack->extra.get() : nullptr);

            if (!std::isfinite(effectiveMaximum) || effectiveMaximum <= 0.0f ||
                !std::isfinite(durabilityCost) || !GetItemFlags(hitData.armor).enableDurabilitySystem) continue;
            auto selected = SelectFrameworkStack(*a_actor, hitData.armor, hitData.stack);
            auto current = selected ? fusionframework::condition::RefreshSelection(*selected) : std::nullopt;
            if (!current || !current->stack) {
                if (logWear) REX::INFO("[CSF][Wear] hit={} armor={:08X} skip=selection_changed", hitId, armorId);
                continue;
            }
            if (!current->stack->extra || !current->stack->extra->GetByType<RE::ExtraHealth>()) {
                const float initial = GenerateInitialDurabilityCondition(hitData.armor, false, a_actor);
                const auto receipt = fusionframework::condition::WriteCondition(*current, initial);
                const bool verified = receipt.applied && receipt.selected &&
                    receipt.selected->stack.get() == current->stack.get() &&
                    std::abs(receipt.selected->health - initial) < 0.00001f;
                if (logWear) REX::INFO("[CSF][ArmorInit] R55 hit={} armor={:08X} initial={:.7f} applied={} verified={} action={}",
                    hitId, armorId, initial, receipt.applied, verified, verified ? "continue" : "skip");
                if (!verified) continue;
                current = receipt.selected;
            }
            const float before = NormalizeCondition(hitData.armor, current->health);
            const float remainingPoints = std::max(0.0f, before * effectiveMaximum - durabilityCost);
            const float finalRealPercent = remainingPoints / effectiveMaximum;
            const float conditionToWrite = remainingPoints <= 0.0f ?
                ARMOR_MIN_ENGINE_HEALTH : NormalizeCondition(hitData.armor, finalRealPercent);
            const auto written = fusionframework::condition::WriteCondition(*current, conditionToWrite);
            if (logWear) {
                const auto observed = written.selected ? written.selected->health : -1.0f;
                REX::INFO("[CSF][Wear] hit={} armor={:08X} write={} max={:.4f} before={:.7f} expected={:.7f} observed={:.7f}",
                    hitId, armorId, !written.applied ? "rejected" : !written.selected ? "unobserved" :
                        std::abs(observed - conditionToWrite) < 0.00001f ? "matched" : "different",
                    effectiveMaximum, current->health, conditionToWrite, observed);
            }
            if (!written.applied) continue;

            if (a_actor == RE::PlayerCharacter::GetSingleton() && ConditionSystem::g_mcmSettings.enableArmorCondition.load() &&
                ConditionSystem::g_mcmSettings.armorConditionAffectsResistance.load()) {
                ConditionSystem::QueuePlayerArmorRatingRefresh();
            }

            std::string layerTypeLog = hitData.isInner ? "内衬软甲" : "外层硬甲";
            if (g_mcmSettings.enableLogging.load()) {
                REX::INFO("  -> [最终结算] [{}] ({}) 最终扣除:{:.2f}, 当前剩余:{:.1f}%", armorName, layerTypeLog, durabilityCost, finalRealPercent * 100.0f);
            }

            // 护甲耐久归零保护：钳制到最低安全值，不再强制卸载
            if (remainingPoints <= 0.0f) {
                CS_LOG("  -> [耐久耗尽] [{}] 护甲已完全磨损(剩余0%)，但仍可穿戴。", armorName);
                NotifyDurabilityDepleted(a_actor, "$CSF_ArmorWornOut");
                // 不再强制卸载，玩家可继续穿戴残废护甲（属性衰减由 GetWeaponDegradationMultiplier 处理）
            }
        }
    }

    static WearSelections CaptureWornArmor(RE::Actor& player)
    {
        struct Candidate {
            RE::TESObjectARMO* armor;
            RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> stack;
            std::uint32_t index;
        };
        std::vector<Candidate> candidates;
        {
            RE::BSAutoReadLock lock{ player.inventoryList->rwLock };
            for (auto& item : player.inventoryList->data) {
                auto* armor = item.object ? item.object->As<RE::TESObjectARMO>() : nullptr;
                if (!armor) continue;
                std::uint32_t index{};
                for (auto stack = item.stackData; stack; stack = stack->nextStack, ++index) {
                    if (stack->count == 1 && (stack->IsEquipped() || stack->flags.any(RE::BGSInventoryItem::Stack::Flag::kInvShouldEquip)))
                        candidates.push_back({ armor, stack, index });
                }
            }
        }
        WearSelections selections;
        for (const auto& candidate : candidates) {
            auto selected = fusionframework::condition::SelectEquipment(player, candidate.armor, candidate.index);
            if (selected && selected->stack.get() == candidate.stack.get()) selections.push_back(std::move(*selected));
        }
        return selections;
    }

    static void PrepareArmorWear(RE::Actor* actor, const RE::HitData* source, RE::TESForm* sourceForm,
        float baseDamage, bool isExplosion, int mainZone, std::uint64_t hitId,
        const std::vector<std::string>& damageKeywords, bool fromFramework,
        const std::optional<Math::WearBasis>& regionalWear)
    {
        const bool logWear = hitId != 0;
        const auto limbName = HitZoneName(mainZone);
        const RE::TESAmmo* ammo = nullptr;
        if (source) {
            const auto& hit = *source;
            if (!hit.flags.any(RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash, RE::HitData::Flag::kMeleeAttack)) {
                ammo = hit.ammo;
                if (!ammo && hit.weapon.object) {
                    const auto* instance = static_cast<const RE::TESObjectWEAP::InstanceData*>(hit.weapon.instanceData.get());
                    const auto* weapon = hit.weapon.object->As<RE::TESObjectWEAP>();
                    if (weapon) ammo = instance ? instance->ammo : weapon->weaponData.ammo;
                }
            }
        } else if (sourceForm) {
            ammo = sourceForm->As<RE::TESAmmo>();
        }

        float wearRaw = 0.0f;
        float wearAbsorbed = 0.0f;
        float wearBlocked = 0.0f;
        if (source) {
            const auto& hit = *source;
            const float physicalRaw = hit.physicalDamage + hit.resistedPhysicalDamage;
            float typedRaw = 0.0f;
            bool energy = false;
            bool other = false;
            if (hit.damageTypes) {
                for (const auto& entry : *hit.damageTypes) {
                    const float value = entry.second.f;
                    if (!std::isfinite(value) || value <= 0.0f) continue;
                    typedRaw += value;
                    auto* type = entry.first ? entry.first->As<RE::BGSDamageType>() : nullptr;
                    const auto* av = type ? type->data.resistance : nullptr;
                    const int position = av ? ResistancePosition(*av) : -1;
                    if (position == 3) energy = true;
                    else other = true;
                    if (logWear) REX::INFO("[CSF][ArmorWear][Type] hit={} form={:08X} resistance={} raw={:.5f}", hitId,
                        entry.first ? entry.first->GetFormID() : 0,
                        position >= 0 ? ResistanceName(position) : std::string_view{"unknown"}, value);
                }
            }
            if (fromFramework && !Math::WearableHit(physicalRaw, energy, isExplosion)) {
                if (logWear) REX::INFO("[CSF][Wear] hit={} skip=unsupported_channel", hitId);
                return;
            }
            const float originalAbsorbed = hit.resistedPhysicalDamage + hit.resistedTypedDamage;
            const auto basis = regionalWear ? regionalWear : Math::ObservedWear(hit.totalDamage, physicalRaw,
                typedRaw, hit.resistedTypedDamage, originalAbsorbed, hit.healthDamage);
            if (!basis) {
                if (logWear) REX::INFO("[CSF][Wear] hit={} skip=invalid_damage", hitId);
                return;
            }
            wearRaw = basis->raw;
            wearAbsorbed = basis->absorbed;
            wearBlocked = std::clamp(wearAbsorbed / wearRaw, 0.0f, 1.0f);
            if (logWear) {
                const char* kind = typedRaw > 0.0f ?
                    (physicalRaw > 0.0f || (energy && other) ? "mixed" : energy ? "energy" : "typed") :
                    (hit.resistedTypedDamage > 0.0f ? "unknown" : "physical");
                REX::INFO("[CSF][ArmorWear] hit={} kind={} explosion={} zone={} basis={} physicalRaw={:.5f} typedRaw={:.5f} total={:.5f} originalAbsorbed={:.5f} absorbed={:.5f} denominator={:.5f} blocked={:.5f}", hitId,
                    kind, isExplosion, isExplosion ? "all" : limbName, regionalWear ? "regional" : "observed",
                    physicalRaw, typedRaw, hit.totalDamage, originalAbsorbed, wearAbsorbed, wearRaw, wearBlocked);
            }
        } else if (logWear) {
            REX::INFO("[CSF][ArmorWear] hit={} basis=impact baseDamage={:.3f} explosion={} zone={}", hitId, baseDamage, isExplosion, limbName);
        }
        const ArmorWearInput input{ hitId, mainZone, isExplosion, source != nullptr, baseDamage,
            wearRaw, wearAbsorbed, wearBlocked, ammo ? ammo->GetFormID() : 0 };
        if (!fromFramework) {
            ApplyArmorWear(actor, input, damageKeywords, nullptr);
            return;
        }
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks || !actor->inventoryList) {
            if (logWear) REX::INFO("[CSF][Wear] hit={} skip=unavailable", hitId);
            return;
        }
        auto selections = CaptureWornArmor(*actor);
        if (selections.empty()) {
            if (logWear) REX::INFO("[CSF][Wear] hit={} pieces=0", hitId);
            return;
        }
        const auto owner = selections.front().owner;
        tasks->AddTask([owner, input, selections = std::move(selections)] {
            const auto ref = owner.get();
            auto* target = ref ? ref->As<RE::Actor>() : nullptr;
            if (!target || !target->inventoryList || !g_mcmSettings.enableArmorCondition.load() ||
                (!target->IsPlayerRef() && (!g_mcmSettings.npcWear.load() || !NpcNonTeammate(*target)))) {
                if (input.hitId) REX::INFO("[CSF][Wear] hit={} skip=inactive", input.hitId);
                return;
            }
            ApplyArmorWear(target, input, {}, &selections);
        });
    }

    static void QueueArmorWear(const fusionframework::damage::HealthHit& hit,
        const std::optional<Math::WearBasis>& regionalWear)
    {
        if ((!hit.target.IsPlayerRef() && (!g_mcmSettings.npcWear.load() || !NpcNonTeammate(hit.target) || hit.target.IsDead(false))) || !hit.source ||
            !g_mcmSettings.enableArmorCondition.load() || !std::isfinite(hit.amount) || hit.amount <= 0.0f) return;

        static std::atomic<std::uint64_t> sequence{};
        const auto id = g_mcmSettings.enableLogging.load() ? ++sequence : 0;
        const bool explosion = hit.source->flags.any(RE::HitData::Flag::kExplosion);
        const auto limb = static_cast<RE::BGSBodyPartDefs::LIMB_ENUM>(hit.limb);
        if (id) {
            auto source = hit.source->sourceRef;
            REX::INFO("[CSF][Wear] hit={} target={:08X} attacker={:08X} provider=HealthHit limb={} explosion={} amount={:.5f} sourceHandle={:08X} flags={:08X}",
                id, hit.target.GetFormID(), hit.aggressor ? hit.aggressor->GetFormID() : 0, hit.limb, explosion, hit.amount, source.get_handle(), hit.flags);
        }
        if (!explosion && limb == RE::BGSBodyPartDefs::LIMB_ENUM::kNone) {
            if (id) REX::INFO("[CSF][Wear] hit={} skip=no_limb", id);
            return;
        }
        const auto damage = hit.source->totalDamage > 0.0f ? hit.source->totalDamage : hit.amount;
        if (!explosion && damage <= 1.5f) {
            if (id) REX::INFO("[CSF][Wear] hit={} skip=low_damage", id);
            return;
        }
        PrepareArmorWear(&hit.target, hit.source, nullptr, damage, explosion, HitZone(limb), id, {}, true, regionalWear);
    }

    float ProcessPlayerArmorHit(const fusionframework::damage::HealthHit& hit)
    {
        std::optional<Math::WearBasis> regionalWear;
        const float result = CalculateRegionalHealth(hit, regionalWear);
        if (NpcWeaponActive(false) && hit.aggressor && hit.source && hit.amount > 0.0f &&
            !hit.source->flags.any(RE::HitData::Flag::kExplosion) &&
            hit.source->flags.any(RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash, RE::HitData::Flag::kMeleeAttack))
            QueueNpcWeapon(*hit.aggressor, hit.source->weapon, false, hit.source->equipIndex.index);
        QueueArmorWear(hit, regionalWear);
        return result;
    }

    void DeductEquippedArmorDurability(RE::Actor* a_actor, const RE::TESHitEvent& a_event, std::uint64_t hitId)
    {
        const bool logWear = hitId != 0;
        if (!a_actor || !a_actor->inventoryList) {
            if (logWear) REX::INFO("[CSF][Wear] hit={} skip=no_inventory", hitId);
            return;
        }

        float baseDamage = 0.0f;
        bool isExplosion = false;

        if (a_event.usesHitData) {
            float hitTotal = a_event.hitData.totalDamage;
            if (hitTotal <= 0.0f) hitTotal = a_event.hitData.healthDamage;
            if (hitTotal <= 0.0f) hitTotal = a_event.hitData.physicalDamage;
            if (hitTotal > 0.0f) baseDamage = hitTotal;
            if (a_event.hitData.flags.any(RE::HitData::Flag::kExplosion)) isExplosion = true;
        }

        auto sourceForm = RE::TESForm::GetFormByID(a_event.sourceFormID);
        auto projForm = RE::TESForm::GetFormByID(a_event.projectileFormID);

        if (!sourceForm && a_event.usesHitData && a_event.hitData.sourceRef) {
            auto ref = a_event.hitData.sourceRef.get();
            if (ref) sourceForm = ref->GetObjectReference();
        }

        if (sourceForm && sourceForm->Is(RE::ENUM_FORM_ID::kEXPL)) {
            isExplosion = true;
            if (!a_event.usesHitData) {
                if (auto expl = sourceForm->As<RE::BGSExplosion>()) baseDamage = expl->data.damage;
            }
        }

        std::vector<std::string> damageKeywords;
        RE::TESForm* formToCheck = sourceForm ? sourceForm : projForm;

        if (formToCheck) {
            damageKeywords = ExtractKeywords(formToCheck);

            if (baseDamage <= 2.0f) {
                if (auto weap = formToCheck->As<RE::TESObjectWEAP>()) {
                    auto wType = weap->weaponData.type.get();
                    if (wType == RE::WEAPON_TYPE::kGrenade || wType == RE::WEAPON_TYPE::kMine) {
                        float explDamage = 0.0f;
                        if (weap->weaponData.rangedData && weap->weaponData.rangedData->overrideProjectile) {
                            auto proj = weap->weaponData.rangedData->overrideProjectile;
                            if (proj->data.explosionType) explDamage = proj->data.explosionType->data.damage;
                        }
                        if (isExplosion) baseDamage = explDamage > 0.0f ? explDamage : 100.0f;
                        else baseDamage = static_cast<float>(weap->weaponData.attackDamage);
                    }
                    else {
                        baseDamage = static_cast<float>(weap->weaponData.attackDamage);
                    }
                }
                else if (auto ammoForm = formToCheck->As<RE::TESAmmo>()) baseDamage = ammoForm->data.damage;
                else if (formToCheck->Is(RE::ENUM_FORM_ID::kPROJ)) baseDamage = 50.0f;
                else if (formToCheck->Is(RE::ENUM_FORM_ID::kSPEL) || formToCheck->Is(RE::ENUM_FORM_ID::kHAZD)) baseDamage = 20.0f;
            }
        }

        if (baseDamage <= 0.0f) baseDamage = isExplosion ? 50.0f : 1.0f;
        if (baseDamage <= 1.5f && !isExplosion) {
            if (logWear) REX::INFO("[CSF][Wear] hit={} skip=low_damage damage={:.5f}", hitId, baseDamage);
            return;
        }

        int mainZone = 1;
        if (!isExplosion && a_event.usesHitData) {
            mainZone = HitZone(a_event.hitData.damageLimb.get());
        } else if (!isExplosion) {
            static thread_local std::mt19937 randEngine(std::random_device{}());
            const int roll = std::uniform_int_distribution<int>(1, 100)(randEngine);
            constexpr std::array limits{ 10, 50, 65, 80, 90, 100 };
            mainZone = static_cast<int>(std::lower_bound(limits.begin(), limits.end(), roll) - limits.begin());
        }
        PrepareArmorWear(a_actor, a_event.usesHitData ? &a_event.hitData : nullptr, sourceForm,
            baseDamage, isExplosion, mainZone, hitId, damageKeywords, false, std::nullopt);
    }

}
