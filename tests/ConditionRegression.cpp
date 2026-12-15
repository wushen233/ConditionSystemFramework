#include "ConditionMath.h"
#include "LegacyCondition.h"
#include "Repair/QuickRepair.h"
#include "ConditionWear.h"
#include "DurabilityProfiles.h"
#include "ClassificationInstanceState.h"
#include "UnjamLifecycle.h"
#include "WeaponFaultController.h"
#include "InstanceSave.h"
#include <cstring>
#include "ProviderStrength.h"
#include "ExternalAPIMessageRouting.h"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ConditionSystem;

void Require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}

int main()
{
    try {
        {
            using namespace ConditionSystem::Repair;
            Require(SimplifiedChinese("zhhans") && SimplifiedChinese("cn") && !SimplifiedChinese("en"), "Quick repair language");
            for (int bits = 0; bits < 16; ++bits) {
                const MaterialProtection state{bool(bits & 1), bool(bits & 2), bool(bits & 4), bool(bits & 8)};
                for (int settings = 0; settings < 4; ++settings) {
                    const bool favorite = settings & 1, legendary = settings & 2;
                    const int warnings = 2 | (settings << 2);
                    const auto expected = bits & 1 ? MaterialAction::Block :
                        (bits & warnings) ? MaterialAction::Ask : MaterialAction::Consume;
                    Require(state.Action(favorite, legendary, nullptr) == expected, "Jury material policy");
                    Require(state.Action(favorite, legendary, &state) == (state.locked ? MaterialAction::Block :
                        MaterialAction::Consume), "Jury approval cannot bypass lock");
                    auto changed = state;
                    changed.equipped = !state.equipped;
                    Require(state.Action(favorite, legendary, &changed) != MaterialAction::Consume, "Stale jury approval");
                }
            }
            std::cout << "[PASS] R97a material protection, confirmation and state changes\n";
            Require(ResolveJuryMenu(true, false, 1.f, 1.f) == JuryMenuAction::AtLimit, "Full at limit");
            Require(ResolveJuryMenu(true, false, 0.5f, 1.f) == JuryMenuAction::NoMaterials, "Missing donor or kit");
            Require(ResolveJuryMenu(true, true, 1.f, 1.25f) == JuryMenuAction::Show, "Allow overrepair at full");
            Require(ResolveJuryMenu(true, false, 1.f, 1.25f) == JuryMenuAction::NoMaterials, "Unfunded overrepair");
            Require(ResolveJuryMenu(true, false, 1.5f, 1.25f) == JuryMenuAction::AtLimit, "Above limit");
            Require(ResolveJuryMenu(true, true, 0.54f, 1.f) == JuryMenuAction::Show, "Normal repair");
            Require(ResolveJuryMenu(false, false, 1.f, 1.f) == JuryMenuAction::Close, "Close after reaching limit");
            Require(ResolveJuryMenu(false, false, 0.7f, 1.f) == JuryMenuAction::Close, "Close after last donor");
            Require(ResolveJuryMenu(false, true, 1.f, 1.5f) == JuryMenuAction::Show, "Keep overrepair choices on refresh");
        }
        {
            using namespace LegacyCondition;
            Evidence save;
            Require(!save.ShouldReset(), "No co-save evidence");
            save.ObserveCache(1, 8, 0);
            Require(save.ShouldReset(), "Legacy empty cache");
            save.normalized = true;
            Require(!save.ShouldReset(), "CNDF wins after cache");
            Evidence modern{true};
            modern.ObserveCache(1, 14, 1);
            Require(!modern.ShouldReset(), "CNDF wins before cache");
            Evidence populated;
            populated.ObserveCache(1, 20, 2);
            Require(populated.ShouldReset(), "Legacy populated cache");
            populated.ObserveCache(1, 8, 0);
            Require(!populated.ShouldReset(), "Duplicate cache");
            for (auto length : {0u, 7u, 8u, 13u, 15u, 20u}) {
                Evidence malformed;
                malformed.ObserveCache(1, length, 1);
                Require(!malformed.ShouldReset(), "Invalid cache length");
            }
            Evidence unknown;
            unknown.ObserveCache(2, 8, 0);
            Require(!unknown.ShouldReset(), "Unknown cache version");
            Evidence once;
            once.ObserveCache(1, 8, 0);
            Require(Consume(once) && !Consume(once), "Reset only once per legacy load");
            Require(!Consume(modern) && !Consume(unknown), "Preserve modern and unknown saves");
            Require(once.resetThisLoad && !modern.resetThisLoad, "Distinguish reset from loading normalized data");
            const InventoryCounts before{5, 2, 2, 4, true, true};
            const InventoryCounts after{5, 1, 3, 3, false, true};
            Require(VerifiedMerge(before, after, 1), "One stack merged without loss");
            Require(!VerifiedMerge(before, after, 2), "Partial merge must stay unverified");
            Require(!VerifiedMerge(before, before, 1), "Pre-existing full stack is insufficient");
            Require(!VerifiedMerge(before, {4, 1, 3, 3, false, true}, 1), "Inventory count changed");
            Require(!VerifiedMerge(before, {5, 1, 3, 3, false, false}, 1), "Incomplete inventory");
            Require(!VerifiedMerge(before, {5, 1, 3, 3, true, true}, 1), "Original stack survived");
            Require(!VerifiedMerge(before, {5, 1, 2, 3, false, true}, 1), "Target count did not increase");
            Require(!VerifiedMerge(before, {5, 2, 3, 3, false, true}, 1), "Original count did not fall");
            Require(Math::RepairLimit(4.f, true) == 2.f && Math::RepairLimit(2.f, false) == 1.f &&
                Math::RepairLimit(1.25f, true) == 1.25f && Math::RepairLimit(0.f, true) == 0.f &&
                Math::RepairLimit(std::numeric_limits<float>::quiet_NaN(), true) == 1.f, "Fusion repair caps");
        }
        Require(Math::ImpactWear(100, 10, 2) == 20, "Double armor impact once");
        Require(Math::ImpactWear(100, 10, 0.4f) == 4, "Reduced armor impact once");
        Require(Math::ImpactWear(100, 10, 1) == 10, "Neutral armor impact");
        Require(Math::WeaponWear(2, 0, 1, 1, 0.5f, 1, 2) == 0, "NeverBreak overrides flat wear");
        Require(Math::WeaponWear(2, 1.25f, 2, 0.5f, 0.5f, 1, 2) == 8, "Weapon modifier order");
        Require(Math::ArmorWear(0, 1, 1, 0, 0, 1) == 0, "No absorbed damage");
        Require(Math::ArmorWear(1, 1, 1, 0, -2, 1) == 0, "Negative net armor wear");
        Require(Math::ArmorWear(1, 0, 1, 1, 0, 1) == 0, "Armor attachment immunity");
        Require(Math::ArmorWear(1, 1, 1, 1, 0, 0) == 0, "Disabled global wear");
        Require(Math::ArmorWear(0.001f, 1, 1, 0, 0, 2) == 0.02f, "Positive floor before global scale");
        Require(Math::ChannelDamage(12, 8, 3) == 20, "Mixed hit counts raw channels once");
        Require(Math::ChannelDamage(0, 8, 8) == 8, "Fully resisted energy");
        Require(Math::ChannelDamage(12, 8, 9) == 0, "Invalid resisted amount requests fallback");
        Require(Math::ChannelDamage(12, 0, 0) == 0, "Physical only keeps existing total");
        Require(Math::HitThrottleKey(7, 1, 1, false) != Math::HitThrottleKey(7, 2, 1, false), "Separate shots");
        Require(Math::HitThrottleKey(7, 1, 6, false) == 7, "Group pellets");
        Require(Math::HitThrottleKey(7, 1, 1, true) == 7, "Group continuous hits");
        Require(Math::HitThrottleKey(7, 0, 1, false) == 7, "Missing projectile identity");
        Require(Math::WearableHit(3, false, false), "Physical armor hit");
        Require(Math::WearableHit(0, true, false), "Energy armor hit");
        Require(Math::WearableHit(0, false, true), "Explosion armor hit");
        Require(!Math::WearableHit(0, false, false), "Skip unrelated damage");
        const float arm = Math::AdjustRetained(15.58960f, 10.44798f, 10.44798f, 15.43371f);
        const auto armWear = Math::RegionalWear(15.58960f, arm, 0, 0);
        Require(armWear && std::abs(armWear->absorbed - 0.15589f) < 0.00002f, "R43 right arm absorption");
        const auto energyWear = Math::RegionalWear(0, 0, 24, 29.7f / 1.25f);
        Require(energyWear && std::abs(energyWear->absorbed - 0.24f) < 0.00001f, "Energy before health scaling");
        const auto mixed = Math::RegionalWear(12, 9, 8, 5);
        Require(mixed && mixed->raw == 20 && mixed->absorbed == 6, "Mixed channels before scaling");
        Require(Math::AdjustRetained(20, 12, 12, 6) == 6, "Stronger regional resistance");
        Require(Math::AdjustRetained(20, 12, 12, 12) == 12, "Unchanged resistance");
        Require(!Math::RegionalWear(0, 0, 0, 0), "Reject empty hit");
        Require(!Math::RegionalWear(1, std::numeric_limits<float>::quiet_NaN(), 0, 0), "Reject nonfinite damage");
        const auto explosion = Math::ObservedWear(9.09137f, 90.09544f, 0, 0, 0.09091f, 9.00045f);
        Require(explosion && std::abs(explosion->absorbed / explosion->raw - 0.01f) < 0.00001f, "R43 explosion denominator");
        const auto scaled = Math::ObservedWear(15.24548f, 0, 24, 11.80362f, 11.80362f, 15.24548f);
        Require(scaled && scaled->raw == 24, "Unadjusted typed damage uses original channels");
        Require(!Math::ObservedWear(0, 0, 0, 0, -1, 1), "Reject negative absorption");
        {
            using namespace DurabilityProfiles;
            WeaponProfile normal{};
            normal.formIDs = { 7, 8 };
            WeaponProfile excluded{};
            excluded.isExcluded = true;
            excluded.formIDs = { 7 };
            const std::vector weapons{ normal, excluded };
            Require(ExactExclusion(weapons, 7), "Explicit exclusion survives earlier profile");
            Require(!ExactExclusion(weapons, 8), "Other forms remain managed");
            ArmorProfile armor{};
            armor.appliesTo.all = { "Armor.Material.Rigid" };
            Require(MaterialBase(armor), "Generic armor material");
            armor.appliesTo.none = { "Armor.Grade.C" };
            Require(!MaterialBase(armor), "Keep restricted material rules");
            armor.appliesTo = {};
            armor.name = "Hazmat_Suit_Rubber";
            armor.keywords = { { "ArmorTypeHazmat" } };
            Require(LegacyArmorRule(armor, armor.name, "ArmorTypeHazmat"), "Recognize packaged hazmat rule");
            armor.formIDs = { 9 };
            armor.isExcluded = true;
            Require(!LegacyArmorRule(armor, armor.name, "ArmorTypeHazmat"), "Preserve customized selectors");
            Require(ExactExclusion(std::vector{ armor }, 9), "Armor exclusion");
            DurabilityCategoryModifier first{}, second{};
            first.maxDurabilityMult = 1.5f;
            first.degradeMult = 2;
            first.degradeRateFlat = 3;
            second.maxDurabilityMult = 0.5f;
            second.degradeMult = 4;
            second.degradeRateFlat = -1;
            for (bool reverse : { false, true }) {
                Modifiers mods;
                mods.Add(reverse ? second : first);
                mods.Add(reverse ? first : second);
                normal.degradeRate = 5;
                normal.maxDurability = 800;
                mods.Apply(normal);
                Require(normal.degradeRate == 42 && normal.maxDurability == 600, "Multiply before adding flat wear");
            }
        }
        using Phase = Math::ArmorWearPhase;
        // Reproduce the original branch order before exercising the production
        // selector. The legacy defaults cannot reach Normal at any ratio.
        int legacyNormal = 0;
        int fixedNormal = 0;
        for (int i = 0; i <= 100; ++i) {
            const float blocked = i / 100.0f;
            if (!(blocked >= 0.3f) && !(blocked <= 0.7f)) ++legacyNormal;
            if (Math::SelectArmorWearPhase(blocked, 0.3f, 0.7f) == Phase::Normal) ++fixedNormal;
        }
        Require(legacyNormal == 0 && fixedNormal > 0, "Normal interception must be reachable with legacy defaults");
        for (const auto reversed : {false, true}) {
            const float glance = reversed ? 0.3f : 0.7f;
            const float scratch = reversed ? 0.7f : 0.3f;
            Require(Math::SelectArmorWearPhase(0.1f, glance, scratch) == Phase::Scratch, "Low block phase");
            Require(Math::SelectArmorWearPhase(0.3f, glance, scratch) == Phase::Scratch, "Scratch boundary");
            Require(Math::SelectArmorWearPhase(0.5f, glance, scratch) == Phase::Normal, "Normal block phase");
            Require(Math::SelectArmorWearPhase(0.7f, glance, scratch) == Phase::Glance, "Glance boundary");
            Require(Math::SelectArmorWearPhase(0.9f, glance, scratch) == Phase::Glance, "High block phase");
        }
        Require(Math::SelectArmorWearPhase(0.25f, 0.95f, 0.1f) == Phase::Normal, "Custom thresholds must not be overridden by hardcoded limits");
        const auto nan = std::numeric_limits<float>::quiet_NaN();
        const auto inf = std::numeric_limits<float>::infinity();
        for (const float bad : {nan, inf, 0.5f}) {
            float glance = bad, scratch = bad;
            Math::NormalizePhaseThresholds(glance, scratch);
            Require(std::isfinite(glance) && scratch < glance, "Invalid thresholds must preserve a normal band");
        }
        for (const float bad : {0.0f, -1.0f, nan, inf}) {
            const auto maximum = Math::ValidMaximum(bad, 500.0f);
            Require(maximum == 500.0f && std::isfinite(std::round(0.6f * maximum) / maximum), "Repair maximum must not divide by zero or NaN");
        }
        Require(Math::ValidMaximum(750.0f, 500.0f) == 750.0f, "Valid custom maximum must survive");

        using DegradationMode = Math::WeaponDegradationMode;
        const auto nvMultiplier = [](float durability) {
            return Math::WeaponDamageMultiplier(DegradationMode::NewVegas, durability, 0.50f, 0.60f, 0.30f, 0.25f);
        };
        const auto fo76Multiplier = [](float durability) {
            return Math::WeaponDamageMultiplier(DegradationMode::Fallout76, durability, 0.50f, 0.60f, 0.30f, 0.25f);
        };
        Require(nvMultiplier(0.50f) == 1.0f, "NV model must have no penalty at its configured threshold");
        Require(nvMultiplier(0.25f) == 0.60f, "NV model must use the configured mid-durability multiplier");
        Require(nvMultiplier(0.10f) == 0.30f, "NV model must use the configured low-durability multiplier");
        Require(fo76Multiplier(0.0f) == 0.25f, "FO76 model must reach the configured minimum at zero durability");
        Require(fo76Multiplier(0.50f) == 0.625f, "FO76 model must linearly interpolate configured durability");
        Require(fo76Multiplier(1.0f) == 1.0f, "FO76 model must have full damage at full durability");
        Require(fo76Multiplier(1.50f) == 1.10f, "Over-repair bonus must be separate from degradation mode");
        Require(Math::WeaponDegradationThreshold(DegradationMode::Fallout76, 0.50f) == 1.0f,
            "FO76 HUD threshold must match degradation beginning below full durability");
        Require(Math::FiniteClamped(nan, 0.50f, 0.0f, 1.0f) == 0.50f,
            "Non-finite INI values must use the documented fallback");
        Require(Math::FiniteClamped(999.0f, 0.50f, 0.0f, 1.0f) == 1.0f,
            "Out-of-range INI values must be clamped");
        Require(Math::ClampedInteger(17, 0, 1) == 1 && Math::ClampedInteger(-1, 0, 1) == 0,
            "Invalid INI enums must be normalized to their supported range");
        float rangeMinimum = nan;
        float rangeMaximum = inf;
        Math::NormalizeRangePair(rangeMinimum, rangeMaximum, 0.25f, 0.80f, 0.0f, 2.0f);
        Require(rangeMinimum == 0.25f && rangeMaximum == 0.80f,
            "Invalid random durability endpoints must restore finite defaults");
        rangeMinimum = 2.0f;
        rangeMaximum = 1.0f;
        Math::NormalizeRangePair(rangeMinimum, rangeMaximum, 0.25f, 0.80f, 0.0f, 2.0f);
        Require(rangeMinimum == 1.0f && rangeMaximum == 2.0f,
            "Reversed random durability endpoints must be normalized");

        Require(UnjamDuration(0.0f) == 0.1f && UnjamDuration(6.0f) == 5.0f, "Unjam duration bounds");
        Require(UnjamDuration(std::numeric_limits<float>::quiet_NaN()) == 1.5f, "Invalid duration fallback");
        UnjamTimer timer{1.5f};
        Require(timer.Advance(0.05f, false) > 0.0f, "Unjam begins without holstering");
        Require(timer.Advance(2.0f, true) == 0.05f / 1.5f, "Pause freezes progress");
        Require(timer.Advance(2.0f, false) < 0.11f, "A long frame cannot finish clearing immediately");
        for (int i = 0; i < 27; ++i) timer.Advance(0.05f, false);
        Require(timer.Advance(0.05f, false) == 1.0f, "Progress completes and saturates");
        std::cout << "[PASS] R57b frame timing, pause and duration limits\n";

        const WeaponInstanceIdentity abaWeapon{0x100, 0x1000, 0xa};
        {
            WeaponFaultController tracker;
            const WeaponInstanceIdentity other{abaWeapon.weaponFormID, 0x2000, 0xb};
            const WeaponInstanceIdentity returned{abaWeapon.weaponFormID, 0x3000, 0xa};
            const WeaponInstanceIdentity reused{abaWeapon.weaponFormID, 0x1000, 0xc};
            tracker.SetActiveWeapon(abaWeapon);
            const auto cold = tracker.Snapshot();
            const auto warm = tracker.ApplyHeat(abaWeapon, 0.6f, 0.25f);
            const auto cooling = tracker.ApplyHeat(abaWeapon, 0.5f, 0.25f);
            Require(ShouldTraceWeaponState(cold, warm) && !ShouldTraceWeaponState(warm, cooling), "Trace heat onset only");
            const auto hot = tracker.ApplyHeat(abaWeapon, 1.0f, 0.25f);
            const auto hotAgain = tracker.ApplyHeat(abaWeapon, 0.99f, 0.25f);
            Require(hot.IsOverheated() && ShouldTraceWeaponState(cooling, hot) &&
                !ShouldTraceWeaponState(hot, hotAgain), "Suppress full heat oscillation");
            tracker.SetActiveWeapon(other);
            const auto switched = tracker.Snapshot();
            Require(switched.weaponHeat == 0 && !switched.IsOverheated(), "Other stack starts cold");
            tracker.ApplyHeat(other, 0.4f, 0.25f);
            tracker.ApplyHeat(abaWeapon, 0.8f, 0.25f);
            tracker.TickEnergyFault(0.5f, 0.4f, 0.25f);
            tracker.SetActiveWeapon(returned);
            const auto restored = tracker.Snapshot();
            Require(restored.IsOverheated() && restored.faultRevision == hot.faultRevision &&
                restored.heatOwner.stackAddress == returned.stackAddress &&
                std::abs(restored.weaponHeat - 0.79f) < 0.0001f, "Container return keeps cooled overheat");
            tracker.SetActiveWeapon(other);
            Require(tracker.Snapshot().weaponHeat == 0.4f, "Independent heat and stale write rejection");
            tracker.TickEnergyFault(1.5f, 0.4f, 0.25f);
            tracker.SetActiveWeapon(abaWeapon);
            Require(!tracker.Snapshot().IsOverheated() && tracker.Snapshot().weaponHeat > 0, "Background recovery threshold");
            tracker.SetActiveWeapon({});
            tracker.TickEnergyFault(1.0f, 0.4f, 0.25f);
            tracker.SetActiveWeapon(abaWeapon);
            Require(tracker.Snapshot().weaponHeat == 0, "Background cooldown to zero");
            Require(tracker.StartBallisticJam(abaWeapon), "Jam A");
            const auto jam = tracker.Snapshot();
            tracker.SetActiveWeapon(reused);
            Require(!tracker.Snapshot().IsWeaponJammed(), "Stack address reuse isolated by extra list");
            Require(tracker.StartBallisticJam(other), "Jam B");
            const auto jamB = tracker.Snapshot();
            Require(!tracker.ClearFaultIfMatches(abaWeapon, FaultType::BallisticJam, jam.faultRevision), "Reject inactive unjam");
            tracker.SetActiveWeapon({});
            tracker.SetActiveWeapon(returned);
            Require(tracker.Snapshot().IsWeaponJammed() && tracker.Snapshot().faultRevision == jam.faultRevision &&
                tracker.Snapshot().faultOwner.stackAddress == returned.stackAddress, "Jam survives container transfer");
            tracker.SetActiveWeapon(abaWeapon);
            Require(tracker.Snapshot().faultOwner.stackAddress == abaWeapon.stackAddress, "Direct stack rebind");
            Require(tracker.ClearFaultForWeapon(other) && tracker.Snapshot().faultRevision == jam.faultRevision,
                "Repair inactive B without clearing A");
            tracker.SetActiveWeapon(other);
            Require(!tracker.Snapshot().IsWeaponJammed() && jamB.faultRevision != jam.faultRevision, "Independent faults");
            Require(tracker.StartEnergyFault(other, 1.0f), "Energy fault B");
            tracker.SetActiveWeapon(abaWeapon);
            tracker.TickEnergyFault(0.5f, 0.4f, 0.25f);
            tracker.SetActiveWeapon(other);
            Require(tracker.Snapshot().energyFaultRemaining == 0.5f, "Energy timer continues while inactive");
            tracker.SetActiveWeapon(abaWeapon);
            tracker.TickEnergyFault(0.6f, 0.4f, 0.25f);
            Require(tracker.Snapshot().IsWeaponJammed(), "Inactive expiry preserves active jam");
            tracker.SetActiveWeapon(other);
            Require(!tracker.Snapshot().IsEnergyFault(), "Inactive energy fault expires");
            tracker.Reset();
            tracker.SetActiveWeapon(returned);
            Require(!tracker.Snapshot().IsWeaponJammed(), "Reset clears inactive entries");
            const WeaponInstanceIdentity transient{0x100, 0x1000};
            Require(tracker.StartBallisticJam(transient), "Transient jam");
            tracker.SetActiveWeapon({});
            tracker.SetActiveWeapon(transient);
            Require(!tracker.Snapshot().IsWeaponJammed(), "No address-only inheritance after unequip");
            for (std::uintptr_t id = 1; id <= 66; ++id)
                Require(tracker.StartBallisticJam({0x101, id, id}), "Populate inactive states");
            tracker.SetActiveWeapon({0x101, 1, 1});
            Require(!tracker.Snapshot().IsWeaponJammed(), "Oldest inactive entry evicted");
            tracker.SetActiveWeapon({0x101, 66, 66});
            Require(tracker.Snapshot().IsWeaponJammed(), "Recent entry retained");
            std::cout << "[PASS] R53 independent heat, faults, transfer, expiry, reset and trace filtering\n";
        }

        {
            using namespace InstanceSave;
            WeaponFaultController tracker;
            const WeaponInstanceIdentity other{0x100, 0x2000, 0xb};
            const WeaponInstanceIdentity energy{0x101, 0x3000, 0xc};
            Require(tracker.StartBallisticJam(abaWeapon), "Save jam");
            const auto oldRevision = tracker.Snapshot().faultRevision;
            tracker.SetActiveWeapon(other);
            tracker.ApplyHeat(other, 1.0f, 0.25f);
            tracker.ApplyHeat(other, 0.62f, 0.25f);
            Require(tracker.StartEnergyFault(energy, 2.0f), "Save energy fault");
            const auto snapshots = tracker.PersistentStates();
            Require(snapshots.size() == 3, "Save active and parked states");
            std::vector<Record> rows;
            for (const auto& state : snapshots) {
                Key key{};
                key.form = state.currentWeapon.weaponFormID;
                key.condition = state.currentWeapon == abaWeapon ? 0.42f : 0.7f;
                rows.push_back({key, static_cast<std::uint32_t>(state.faultType), state.weaponHeat, state.energyFaultRemaining});
            }
            std::vector<unsigned char> bytes(sizeof(Record) * rows.size());
            std::memcpy(bytes.data(), rows.data(), bytes.size());
            tracker.Reset();
            Require(tracker.PersistentStates().empty(), "Revert clears state");
            std::vector<Record> loaded(3);
            std::memcpy(loaded.data(), bytes.data(), bytes.size());
            const std::vector<Candidate> inventory{
                {rows[1].key, {0x100, 42, 52}}, {rows[0].key, {0x100, 41, 51}}, {rows[2].key, {0x101, 43, 53}} };
            std::vector<WeaponFaultSnapshot> rebound;
            for (const auto& row : loaded) {
                const auto* found = Unique(inventory, row.key);
                Require(found && row.Valid(), "Resolve reordered inventory");
                rebound.push_back(row.Bind(found->owner));
            }
            const auto active = inventory[1].owner;
            tracker.RestoreStates(active, rebound);
            Require(tracker.Snapshot().IsWeaponJammed() && tracker.Snapshot().faultRevision != oldRevision,
                "Rebind jam with new revision");
            tracker.SetActiveWeapon(inventory[0].owner);
            Require(tracker.Snapshot().IsOverheated() && tracker.Snapshot().weaponHeat == 0.62f, "Retain overheat hysteresis");
            tracker.SetActiveWeapon(inventory[2].owner);
            Require(tracker.Snapshot().IsEnergyFault() && tracker.Snapshot().energyFaultRemaining == 2.0f, "Energy time restored");
            tracker.TickEnergyFault(2.1f, 1.0f, 0.25f);
            Require(!tracker.Snapshot().IsEnergyFault() && tracker.PersistentStates().size() == 1, "Timers resume");
            auto duplicate = inventory;
            duplicate.push_back({rows[0].key, {0x100, 44, 54}});
            Require(!Unique(duplicate, rows[0].key), "Reject ambiguous copies");
            duplicate.back().key.uid = 17;
            Require(Unique(duplicate, duplicate.back().key) == &duplicate.back(), "Native UID distinguishes copies");
            loaded[0].heat = std::numeric_limits<float>::quiet_NaN();
            loaded[1].key.modCount = 65;
            loaded[2].fault = 255;
            Require(!loaded[0].Valid() && !loaded[1].Valid() && !loaded[2].Valid(), "Reject malformed state");
            std::cout << "[PASS] R57 binary round trip, identity, timers, ambiguity and invalid data\n";
        }

        {
            using namespace InstanceSave;
            Key original{};
            original.form = 0x4822;
            original.condition = 0.2497461f;
            original.modCount = 1;
            original.mods[0] = 44;
            auto returned = original;
            returned.equipped = 1;
            Require(SameTransferItem(original, returned), "Unequipped return");
            returned.condition = 1.1675029f;
            Require(!SameTransferItem(original, returned), "Distinct health");
            returned = original;
            ++returned.mods[0];
            Require(!SameTransferItem(original, returned), "Distinct attachments");
            returned = original;
            returned.uid = 3;
            Require(!SameTransferItem(original, returned), "Distinct unique ID");

            WeaponFaultController controller;
            const WeaponInstanceIdentity before{0x4822, 1, 10}, other{0x4822, 2, 20}, after{0x4822, 3, 30};
            Require(controller.StartBallisticJam(before), "Initial owner");
            const auto revision = controller.Snapshot().faultRevision;
            controller.SetActiveWeapon(other);
            Require(controller.RebindTransferred(before, after), "Rebind parked state");
            Require(!controller.Snapshot().IsWeaponJammed(), "Other copy unchanged");
            controller.SetActiveWeapon(after);
            Require(controller.Snapshot().IsWeaponJammed() && controller.Snapshot().faultRevision != revision, "Rebound state");
            Require(!controller.RebindTransferred(before, other), "No reuse of old binding");
            Require(controller.StartBallisticJam(other), "Second owner");
            Require(!controller.RebindTransferred(after, other), "Protect existing state");
            Require(controller.PersistentStates().size() == 2, "Keep both owners");
            std::cout << "[PASS] R89a transfer identity and conflicting owners\n";
        }

        WeaponFaultController faultA;
        Require(faultA.StartBallisticJam(abaWeapon), "A: install fault");
        const auto faultAInstalled = faultA.Snapshot();
        Require(faultAInstalled.faultOwner == abaWeapon && faultAInstalled.faultType == FaultType::BallisticJam &&
                faultAInstalled.faultRevision != 0,
            "A: snapshot must contain owner, type, and revision");
        Require(faultA.ClearFaultIfMatches(abaWeapon, FaultType::BallisticJam, faultAInstalled.faultRevision),
            "A: matching owner/type/revision must clear");
        Require(faultA.Snapshot().faultRevision == 0, "A: clear removes active revision");
        std::cout << "[PASS] ABA A: matching conditional clear\n";

        WeaponFaultController faultB;
        Require(faultB.StartBallisticJam(abaWeapon), "B: install R1");
        const auto revisionB1 = faultB.Snapshot().faultRevision;
        Require(faultB.ClearFaultIfMatches(abaWeapon, FaultType::BallisticJam, revisionB1), "B: remove R1");
        Require(faultB.StartBallisticJam(abaWeapon), "B: install same-owner/type R2");
        const auto faultB2 = faultB.Snapshot();
        Require(faultB2.faultRevision != revisionB1, "B: replacement must receive a new revision");
        Require(!faultB.ClearFaultIfMatches(abaWeapon, FaultType::BallisticJam, revisionB1),
            "B: stale R1 clear must be rejected");
        const auto retainedB2 = faultB.Snapshot();
        Require(retainedB2.faultOwner == abaWeapon && retainedB2.faultType == FaultType::BallisticJam &&
                retainedB2.faultRevision == faultB2.faultRevision,
            "B: stale clear must leave R2 active");
        Require(faultB.ClearFaultIfMatches(abaWeapon, FaultType::BallisticJam, faultB2.faultRevision),
            "B: current R2 clear must succeed");
        std::cout << "[PASS] ABA B: same-owner/type replacement rejects stale revision\n";

        WeaponFaultController faultC;
        Require(faultC.StartEnergyFault(abaWeapon, 1.0f), "C: install energy fault");
        const auto revisionC1 = faultC.Snapshot().faultRevision;
        Require(faultC.StartBallisticJam(abaWeapon), "C: replace with ballistic fault");
        const auto faultC2 = faultC.Snapshot();
        Require(!faultC.ClearFaultIfMatches(abaWeapon, FaultType::EnergySystemFault, faultC2.faultRevision),
            "C: same owner and revision with wrong type must be rejected");
        Require(!faultC.ClearFaultIfMatches(abaWeapon, FaultType::EnergySystemFault, revisionC1),
            "C: old type/revision must be rejected");
        Require(faultC.Snapshot().faultRevision == faultC2.faultRevision, "C: current fault remains active");
        std::cout << "[PASS] ABA C: same-owner type mismatch\n";

        WeaponFaultController faultD;
        const WeaponInstanceIdentity otherWeapon{0x101, 0x1010};
        Require(faultD.StartBallisticJam(abaWeapon), "D: install fault");
        const auto faultDInstalled = faultD.Snapshot();
        Require(!faultD.ClearFaultIfMatches(otherWeapon, FaultType::BallisticJam, faultDInstalled.faultRevision),
            "D: different owner must be rejected");
        Require(faultD.Snapshot().faultOwner == abaWeapon, "D: current owner fault remains active");
        std::cout << "[PASS] ABA D: owner mismatch\n";

        WeaponFaultController faultE;
        Require(faultE.StartBallisticJam(abaWeapon), "E: install R1");
        const auto revisionE1 = faultE.Snapshot().faultRevision;
        Require(faultE.ClearFaultIfMatches(abaWeapon, FaultType::BallisticJam, revisionE1), "E: remove R1");
        Require(faultE.StartBallisticJam(abaWeapon), "E: install same weapon's R2");
        const auto faultE2 = faultE.Snapshot();
        Require(faultE2.faultOwner == abaWeapon && faultE2.faultRevision != revisionE1,
            "E: weapon identity is unchanged while incarnation changes");
        Require(!faultE.ClearFaultIfMatches(abaWeapon, FaultType::BallisticJam, revisionE1),
            "E: stale completion cannot clear a replacement fault");
        Require(faultE.Snapshot().faultRevision == faultE2.faultRevision, "E: R2 remains active");
        std::cout << "[PASS] ABA E: stale completion rejected\n";

        WeaponFaultController faultF;
        Require(faultF.StartBallisticJam(abaWeapon), "F: initial install");
        const auto revisionF1 = faultF.Snapshot().faultRevision;
        Require(faultF.ClearFaultIfMatches(abaWeapon, FaultType::BallisticJam, revisionF1), "F: clear before reinstall");
        Require(faultF.StartBallisticJam(abaWeapon), "F: reinstall after clear");
        const auto revisionF2 = faultF.Snapshot().faultRevision;
        Require(revisionF2 > revisionF1, "F: revision must advance after clear");
        faultF.Reset();
        Require(faultF.Snapshot().faultRevision == 0, "F: reset clears active revision");
        Require(faultF.StartBallisticJam(abaWeapon), "F: install after reset");
        const auto revisionF3 = faultF.Snapshot().faultRevision;
        Require(revisionF3 > revisionF2, "F: reset must not rewind the revision allocator");
        std::cout << "[PASS] ABA F: revisions are not reused after clear or Reset\n";

        WeaponFaultController faultOverheat;
        faultOverheat.SetActiveWeapon(abaWeapon);
        const auto initialOverheat = faultOverheat.ApplyHeat(abaWeapon, 1.0f, 0.25f);
        Require(initialOverheat.faultType == FaultType::Overheat && initialOverheat.faultRevision != 0,
            "Overheat must allocate an incarnation revision");
        Require(faultOverheat.StartEnergyFault(abaWeapon, 1.0f), "Energy fault replaces overheat");
        const auto energyOverheat = faultOverheat.Snapshot();
        Require(energyOverheat.faultRevision != initialOverheat.faultRevision,
            "Energy fault replacement must allocate an incarnation revision");
        Require(faultOverheat.ClearFaultForWeapon(abaWeapon), "Clearing energy fault restores hot state");
        const auto restoredOverheat = faultOverheat.Snapshot();
        Require(restoredOverheat.faultType == FaultType::Overheat &&
                restoredOverheat.faultRevision != energyOverheat.faultRevision,
            "Restored overheat must allocate a new incarnation revision");
        const auto cooled = faultOverheat.ApplyHeat(abaWeapon, 0.25f, 0.25f);
        Require(cooled.faultType == FaultType::None && cooled.faultRevision == 0,
            "Cooling clears the active overheat revision");
        std::cout << "[PASS] ABA supplemental: overheat install and restoration revisions\n";

        const ProviderStrength lowPriority{ 1, 100, "z.json", "role:z" };
        const ProviderStrength highPriority{ 5, 10, "z.json", "role:z" };
        const ProviderStrength highLoadOrder{ 1, 200, "a.json", "role:a" };
        const ProviderStrength tieA{ 5, 10, "a.json", "role:a" };
        const ProviderStrength tieB{ 5, 10, "b.json", "role:b" };
        Require(CompareProviderStrength(highPriority, lowPriority, true) > 0,
            "JSONPriorityFirst must select the provider with higher JSON priority");
        Require(CompareProviderStrength(highLoadOrder, lowPriority, false) > 0,
            "PluginLoadOrderFirst must select the later plugin load order");
        Require(CompareProviderStrength(tieA, tieB, true) > 0,
            "Equal provider strength must use a stable lexical filename tie break");

        ExternalAPI::ResponseRoute route;
        Require(ExternalAPI::ResolveResponseRoute(ExternalAPI::kDurabilityRequest, "PluginA", route) &&
                route.messageType == ExternalAPI::kDurabilityResponse && std::string(route.receiver) == "PluginA",
            "Durability interface response must route back to the requesting plugin");
        Require(ExternalAPI::ResolveResponseRoute(ExternalAPI::kAnimationRequest, "PluginB", route) &&
                route.messageType == ExternalAPI::kAnimationResponse && std::string(route.receiver) == "PluginB",
            "Animation interface response must route back to the requesting plugin");
        Require(!ExternalAPI::ResolveResponseRoute(ExternalAPI::kDurabilityRequest, nullptr, route),
            "External API must ignore requests without a sender");
        Require(!ExternalAPI::ResolveResponseRoute(0, "PluginA", route),
            "External API router must ignore unrelated message types");

        struct Tier { float threshold; float wearMultiplier; };
        const std::vector<Tier> tiers{{75.0f, 0.8f}, {1.0f, 1.15f}, {25.0f, 1.0f}};
        Require(!Math::SelectSkillThreshold(tiers, 0.0f), "Missing perk must not grant wear bonus");
        Require(Math::SelectSkillThreshold(tiers, 1.0f)->wearMultiplier == 1.15f, "Built to Destroy wear");
        Require(Math::SelectSkillThreshold(tiers, 50.0f)->threshold == 25.0f, "Highest eligible unsorted tier");
        Require(Math::SelectSkillThreshold(tiers, 100.0f)->threshold == 75.0f, "Highest tier");
        Require(!Math::SelectSkillThreshold(tiers, nan), "Invalid skill must not match");

        Classification::InstanceState original{{10, 20}, {100, 200}};
        auto changed = original;
        const auto* oldAllocation = changed.omods.data();
        changed.omods[1] = 300;
        Require(oldAllocation == changed.omods.data() && original != changed, "OMOD replacement at the same address and length must invalidate cache");
        changed = original;
        changed.keywords[1] = 30;
        Require(original != changed, "Keyword replacement with the same count must invalidate cache");
        changed = original;
        changed.omods.pop_back();
        Require(original != changed, "Removed or disabled OMOD must invalidate cache");
        Require(original == original, "Unchanged instance must retain cache identity");
        std::cout << "[PASS] armor phases, skill tiers, repair maxima, weapon degradation, INI normalization, unjam lifecycle, provider strength, API routing, and instance cache state\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << e.what() << '\n';
        return 1;
    }
}
