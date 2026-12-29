#include "ConditionMath.h"
#include "BarrelHeat.h"
#include "HeatVisualConfig.h"
#include "HeatMesh.h"
#include <fstream>
#include "WeaponFaultController.h"
#include <string>
#include <string_view>
#include "ClassificationInstanceState.h"

#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace ConditionSystem;

void Require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}

int main(int argc, char** argv)
{
    try {
        {
            namespace mesh = BarrelHeat::Mesh;
            const auto barrel = mesh::Branch{}.Child("Barrel");
            const auto assembled = mesh::Branch{}.Child("Weapon WPNRU556 (16000F99)")
                .Child("ReceiverParentObject").Child("WEAPON").Child("HandmadeARReceiver").Child("Barrel");
            const auto muzzleNode = mesh::Branch{}.Child("Mod10mmCompensator");
            using enum mesh::Match;
            Require(!assembled.excluded && mesh::Identify(assembled, "BarrelTube:0", "HandGuard_Long.BGSM") == tube &&
                mesh::Identify(assembled, "BarrelMuzzle:0", "Muzzle_Long.BGSM") == muzzle &&
                mesh::Identify(assembled, "Barrel:0", "HandGuard_Long.BGSM") == none &&
                mesh::Identify(assembled, "Receiver:0", "Barrel.BGSM") == none &&
                mesh::Identify(assembled, "BarrelTube:0", "DummyReciever.BGSM") == none &&
                mesh::Branch{}.Child("Scope").Child("Receiver").Child("Barrel").excluded,
                "Assembled weapons traverse receiver containers without heating receivers or optics");
            Require(mesh::Identify(barrel, "BarrelTube:0", "HandGuard_Long.BGSM") == tube &&
                mesh::Identify(barrel, "Barrel:0", "HandGuard_Long.BGSM") == none &&
                mesh::Identify(barrel, "BarrelMuzzle:0", "Muzzle_Long.BGSM") != none &&
                mesh::Identify(barrel, "BarrelFlash:0", "Muzzle_Sopmod.BGSM") != none,
                "Shared handguard material and separate RU556 metal");
            Require(mesh::Identify(mesh::Branch{}.Child("CombatRifleFlutedBarrel"), "Cylinder.442",
                R"(Materials\weapons\rifle\BARREL_AR10_1.BGSM)") == material &&
                mesh::Identify(muzzleNode, "Cylinder.1507", "MUZZ_BayBrakes1_1.BGSM") == material &&
                mesh::Identify(mesh::Branch{}.Child("SuppressorPBS4"), "SuppressorPBS4:0", "Sil.BGSM") != none,
                "Material and parent names identify generic geometry");
            Require(mesh::Identify(barrel, "BarrelExtras:0", "Barrel.BGSM") == none &&
                mesh::Identify(barrel, "AK74MBarrel:2", "AK74M.BGSM") == none &&
                mesh::Identify(barrel, "Foregrip", "MachineGunBarrelShort01.BGSM") == none &&
                mesh::Identify(muzzleNode, "MuzzleFlash:0", "Muzzle.BGSM") == none &&
                mesh::Identify(barrel.Child("Sight").Child("Barrel"), "Tube", "Barrel.BGSM") == none &&
                mesh::Identify({}, "Cylinder", "Materials/Barrel/Receiver.BGSM") == none,
                "Exclude unrelated components, effects and ambiguous groups");
            Require(mesh::Identify(barrel, "SRBarrel1", "BARREL_M16A1_1.BGSM") == material &&
                mesh::Identify(barrel, "CSF_Handguard", "BARREL_M16A1_1.BGSM") == none &&
                mesh::Identify(barrel, "SRFrontPost1", "SIGHT_IRONS_1.BGSM") == none &&
                mesh::Identify(barrel.Child("P-Muzzle"), "Cylinder.1291", "MUZZ_FlashAll_1.BGSM") == material,
                "Split A1 barrel and compensator glow without heating the shared-material handguard");
            if (argc > 3) {
                std::ifstream input(argv[3]);
                Require(input.good(), "Open NIF name inventory");
                std::string shape, surface, nodes;
                while (std::getline(input, shape, '\t') && std::getline(input, surface, '\t') && std::getline(input, nodes)) {
                    mesh::Branch branch;
                    std::string_view path = nodes;
                    while (!path.empty()) {
                        const auto end = path.rfind('/');
                        branch = branch.Child(path.substr(end == path.npos ? 0 : end + 1));
                        if (end == path.npos) break;
                        path = path.substr(0, end);
                    }
                    std::cout << "[Mesh] " << static_cast<int>(mesh::Identify(branch, shape, surface)) << '\n';
                }
            }
            using BarrelHeat::Intensity;
            using BarrelHeat::Incandescence;
            Require(Incandescence(.06f).red == 0 && Incandescence(-1.f).red == 0 &&
                Incandescence(std::numeric_limits<float>::quiet_NaN()).red == 0, "Cold or invalid material heat");
            Require(Incandescence(2.f).red == Incandescence(1.f).red, "Material intensity is bounded");
            Require(Incandescence(.3f).green < .03f * Incandescence(.3f).red &&
                Incandescence(1.f).green > .15f * Incandescence(1.f).red, "Dark red to orange-red");
            Require(Incandescence(.4f, .4f, 1.f).red == 0 && Incandescence(.04f, .01f, 1.f).red > 0 &&
                Incandescence(1.f, 0.f, .5f).red == .5f * Incandescence(1.f).red, "Configured emission");
            if (argc > 1) {
                const auto config = BarrelHeat::ReadVisuals(argv[1]);
                Require(config.issues.empty() && !config.profiles.empty(), "Read packaged heat profiles");
                bool found = false;
                for (const auto& p : config.profiles) {
                    if (p.name != "RU556") continue;
                    const BarrelHeat::Names expected{ "BarrelTube:0", "BarrelMuzzle:0", "BarrelFlash:0", "Muzzle:0" };
                    Require(!p.autoDetect && p.formIDs == BarrelHeat::Names{ "RU556.esp|0x00000F99" } &&
                        p.Meshes(true) == expected && p.Meshes(false) == expected &&
                        p.emissionStart == .06f && p.emissionScale == 1 && p.lightScale == 1 && p.hazeScale == 1,
                        "RU556 barrel and muzzle baseline");
                    found = true;
                }
                Require(found, "RU556 profile missing");
            }
            if (argc > 2) {
                const auto config = BarrelHeat::ReadVisuals(argv[2]);
                Require(config.issues.size() == 6 && config.profiles.size() == 3 && config.profiles[1].autoDetect, "Isolate invalid profiles");
                const auto& p = config.profiles.front();
                Require(p.name == "Custom" && p.formIDs.size() == 2 && p.priority == 5 &&
                    p.Meshes(true) == BarrelHeat::Names{ "Tube:1" } && p.Meshes(false).empty() &&
                    p.muzzleNodes == BarrelHeat::Names{ "CustomNode" } && p.emissionStart == .2f &&
                    p.emissionScale == 2.f && p.lightScale == 0 && p.hazeScale == .5f, "Custom visual profile");
                Require(config.profiles.back().Meshes(false) == BarrelHeat::Names{ "Common" },
                    "Use common mesh names by default");
            }
            Require(Intensity(0.f, .06f) == 0 && Intensity(.06f, .06f) == 0, "Cold barrel");
            Require(Intensity(1.f, .06f) == 1 && Intensity(2.f, .06f) == 1, "Maximum glow");
            Require(Intensity(std::numeric_limits<float>::quiet_NaN(), .06f) == 0, "Invalid heat");
            for (int step = 1; step <= 100; ++step) {
                const float heat = step / 100.f;
                const auto emission = Incandescence(heat);
                const auto cooler = Incandescence(heat - .01f);
                Require(emission.red >= cooler.red && emission.green >= cooler.green && emission.blue >= cooler.blue &&
                    emission.red >= emission.green && emission.green >= emission.blue, "Monotonic emissive cooling");
                Require(Intensity(heat, .2f) <= Intensity(heat, .06f), "Haze starts after glow");
                Require(Intensity(heat, .06f) >= Intensity(heat - .01f, .06f), "Cooling never brightens");
            }
        }
        {
            using namespace std::chrono_literals;
            const auto start = HeatClock::time_point{} + 1s;
            WeaponFaultController gun;
            const WeaponInstanceIdentity a{0x100, 1, 10}, b{0x200, 2, 20}, copy{0x100, 3, 30};
            WeaponHeatConfig config;
            config.weapons[b.weaponFormID] = {.1f, .5f, .1f};
            const auto& base = config.For(a.weaponFormID);
            const auto& custom = config.For(b.weaponFormID);
            gun.SetActiveWeapon(a);
            const auto first = gun.RecordShot(a, false, base, .15f, start);
            Require(first.weaponHeat == .02f, "Default heat per shot");
            gun.CoolActive(a, .4f, base, .15f, start + 400ms);
            const auto second = gun.RecordShot(a, false, base, .15f, start + 400ms);
            Require(std::abs(second.weaponHeat - .03986f) < .00001f, "Shot damping during grace period");
            gun.RecordShot(b, true, custom, .15f, start + 400ms);
            gun.TickEnergyFault(.15f, config, .15f, start + 550ms);
            Require(std::abs(gun.SnapshotFor(b).weaponHeat - .075f) < .00001f, "Offhand delay and rate");
            gun.SetActiveWeapon(copy);
            gun.RecordShot(copy, false, base, .15f, start + 600ms);
            gun.TickEnergyFault(.1f, config, .15f, start + 900ms);
            Require(gun.SnapshotFor(a).weaponHeat == second.weaponHeat, "Last shot restarts delay across swap");
            gun.TickEnergyFault(.05f, config, .15f, start + 925ms);
            Require(std::abs(gun.SnapshotFor(a).weaponHeat - .03236f) < .00001f, "Only cool after delay expires");
            Require(gun.CoolActive(copy, .1f, base, .15f, start + 925ms).weaponHeat == .02f, "Identical guns delay independently");
            Require(std::abs(gun.CoolActive(copy, .05f, base, .15f, start + 1125ms).weaponHeat - .0125f) < .00001f,
                "Active cooldown partial tick");
            gun.ResetHeatForWeapon(copy);
            gun.RecordShot(copy, false, {.1f, .5f, 0.f}, .15f, start + 1200ms);
            Require(std::abs(gun.CoolActive(copy, .05f, {.1f, .5f, 0.f}, .15f, start + 1250ms).weaponHeat - .075f) < .00001f,
                "Zero delay cools immediately");
            gun.Reset();
            gun.SetActiveWeapon(a);
            auto now = start;
            for (int i = 1; i <= 65; ++i) {
                now += 89ms;
                gun.CoolActive(a, .089f, base, .15f, now);
                const auto shot = gun.RecordShot(a, false, base, .15f, now);
                if (i == 4) Require(shot.weaponHeat > .06f, "RU556 reaches glow");
                if (i == 11) Require(shot.weaponHeat > .20f, "RU556 reaches haze");
                if (shot.IsOverheated()) break;
            }
            Require(gun.CoolActive(a, .1f, base, .15f, now + 500ms).IsOverheated(), "Sustained fire reaches lockout");
            Require(gun.CoolActive(a, .1f, base, .15f, now + 500ms).weaponHeat == 1.f, "Delay at full heat");
            Require(!gun.CoolActive(a, 3.f, base, .15f, now + 3500ms).IsOverheated(), "Unlock after cooling");
            std::cout << "[PASS] Per-weapon heat, sustained fire, delayed cooling, hand and stack isolation\n";
        }
        {
            WeaponFaultController dual;
            const WeaponInstanceIdentity right{0x4822, 1, 10}, left{0x4822, 2, 20};
            dual.SetActiveWeapon(right);
            dual.ApplyHeat(right, .6f, .15f);
            dual.RecordShot(left, true, {1.f, 2.f, 0.f}, .15f, HeatClock::now());
            Require(dual.SnapshotFor(left).IsOverheated() && dual.Snapshot().weaponHeat == .6f, "Separate hand heat");
            dual.TickEnergyFault(.5f, WeaponHeatConfig{{.02f, 2.f, 0.f}, {}}, .15f, HeatClock::now() + std::chrono::seconds(1));
            Require(!dual.SnapshotFor(left).IsOverheated(), "Offhand cooled");
            Require(dual.StartBallisticJam(left, true) && dual.StartBallisticJam(right), "Separate hand jams");
            const auto jam = dual.SnapshotFor(left);
            Require(jam.IsWeaponJammed() && dual.Snapshot().IsWeaponJammed(), "Both jams retained");
            Require(dual.ClearFaultIfMatches(left, jam.faultType, jam.faultRevision, true), "Clear offhand");
            Require(!dual.SnapshotFor(left).IsWeaponJammed() && dual.Snapshot().IsWeaponJammed(), "Main jam retained");
        }
        {
            WeaponFaultController dual;
            const WeaponInstanceIdentity right{0x4822, 1, 10}, left{0x4822, 2, 20};
            MagazineState mags[2];
            Require(!mags[0].Observe(right, 8) && !mags[1].Observe(left, 8), "Equip establishes both baselines");
            Require(!mags[0].Observe(right, 8) && mags[1].Observe(left, 7) < 0, "Only left fired");
            Require(mags[0].Observe(right, 7) < 0 && mags[1].Observe(left, 8) > 0, "Right shot and left reload");
            Require(!mags[1].Observe(right, 15), "Replacement is not a reload");
            dual.SetActiveWeapon(right);
            Require(dual.StartBallisticJam(right) && dual.StartEnergyFault(left, .5f, true), "Mixed hand faults");
            const auto primary = dual.Snapshot();
            Require(primary.IsWeaponJammed() && dual.SnapshotFor(left).IsEnergyFault(), "Energy fault only on left");
            dual.TickEnergyFault(.6f, WeaponHeatConfig{}, .15f, HeatClock::now());
            Require(!dual.SnapshotFor(left).IsEnergyFault() && dual.Snapshot().IsWeaponJammed(), "Left expiry isolated");
            Require(dual.StartBallisticJam(left, true), "Left jam");
            const auto old = dual.SnapshotFor(left);
            Require(!dual.StartEnergyFault(left, 1.f, true) && dual.Snapshot().currentWeapon == right,
                "Rejected left fault keeps active owner");
            Require(dual.ClearFaultForWeapon(left) && dual.StartBallisticJam(left, true), "New left jam");
            Require(!dual.ClearFaultIfMatches(left, old.faultType, old.faultRevision, true), "Stale left unjam rejected");
            Require(dual.ClearFaultIfMatches(right, primary.faultType, primary.faultRevision) &&
                dual.SnapshotFor(left).IsWeaponJammed(), "Right unjam leaves left jam");
            dual.SetActiveWeapon(left);
            const auto jam = dual.Snapshot();
            Require(jam.IsWeaponJammed() && !dual.ClearFaultIfMatches(left, jam.faultType, jam.faultRevision, true),
                "Left unjam cancelled after hand swap");
            dual.Reset();
            dual.SetActiveWeapon(right);
            dual.ApplyHeat(right, .7f, .15f);
            dual.RecordShot(left, true, {1.f, .3f, .5f}, .15f, HeatClock::now());
            Require(dual.SnapshotFor(left).IsOverheated() && !dual.SnapshotFor(right).IsOverheated(),
                "Only the overheated instance takes extra wear");
            dual.ResetHeatForWeapon(left);
            Require(dual.SnapshotFor(left).weaponHeat == 0.f && !dual.SnapshotFor(left).IsOverheated() &&
                dual.Snapshot().weaponHeat == .7f, "Offhand reset leaves active heat intact");
            std::cout << "[PASS] Dual magazines, mixed faults, stale unjam and independent heat reset\n";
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
        std::cout << "[PASS] armor phases, skill tiers, finite repair maxima, and instance cache state\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << e.what() << '\n';
        return 1;
    }
}
