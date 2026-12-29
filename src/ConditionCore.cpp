#include "pch.h"
#include "BarrelHeat.h"
#include "FusionSettings.h"
#include <fusionframework/Condition.h>
#include "ConditionCore.h"
#include "ConditionUI.h"
#include "ClassificationManager.h"
#include "ProfileManager.h"

#include <Windows.h>
#include <random>
#include <optional>
#include <algorithm>
#include <chrono>
#include <mutex>
#include <cctype>
#include <cstdio>
#include <shared_mutex>
#include <sstream>

namespace ConditionSystem
{
    // =========================================================================
    // 模块 1：全局变量与绝对安全常量
    // =========================================================================

    MCMSettings g_mcmSettings;

    std::atomic<RE::BGSInventoryItem*> g_highlightedItem{ nullptr };
    std::atomic<RE::BGSInventoryItem::Stack*> g_highlightedStack{ nullptr };
    std::atomic<bool> g_isGameRunning{ true };

    std::atomic<bool> g_isWeaponJammed{ false };
    std::atomic<FaultType> g_faultType{ FaultType::None };
    std::atomic<float> g_weaponHeat{ 0.0f };
    std::atomic<std::uintptr_t> g_heatWeaponUniqueID{ 0 };
    std::atomic<float> g_energyFaultRemaining{ 0.0f };
    std::atomic<std::uintptr_t> g_jammedWeaponUniqueID{ 0 };
    std::atomic<bool> g_isWeaponDrawn{ false };
    std::atomic<bool> g_isUnjamming{ false };
    std::atomic<float> g_unjamProgress{ 0.0f };
    std::atomic<bool> g_isRepairMenuOpen{ false };
    std::atomic<RE::TESBoundObject*> g_hoveredObject{ nullptr };
    std::atomic<std::uint32_t> g_hoveredStackIndex{ 0 };
    std::atomic<std::uint32_t> g_hoveredSelectedIndex{ 0 };

    namespace {
        std::atomic<bool> g_armorRatingRefreshQueued{ false };
        std::atomic<std::int64_t> g_lastArmorRatingRefreshMs{ 0 };

        void RefreshPlayerArmorRatingImpl()
        {
            auto player = RE::PlayerCharacter::GetSingleton();
            if (!player || !player->inventoryList) return;

            for (auto& item : player->inventoryList->data) {
                if (!item.object || !item.object->Is(RE::ENUM_FORM_ID::kARMO)) continue;

                std::uint32_t stackIndex = 0;
                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++stackIndex) {
                    if (!stack->IsEquipped()) continue;

                    // This is the native path used when the engine applies a
                    // worn armor instance. It rebuilds the actor armor cache,
                    // allowing IIF to observe current durability and settings.
                    RE::BGSObjectInstance object(item.object, item.GetInstanceData(stackIndex));
                    player->WornArmorChanged(object);
                }
            }
        }
    }

    std::shared_mutex g_uiNameMutex;
    std::unordered_map<RE::TESBoundObject*, std::string> g_uiNameCache;


    std::atomic<std::uint16_t> g_pipboyHighlightedUID{ 0 };

    std::atomic<int> g_pipboyTransitionTimer{ -1 };
    std::atomic<std::uint32_t> g_hoveredHandleID{ 0 };

    std::shared_mutex g_cacheMutex;
    std::atomic<std::uint16_t> g_customUIDCounter{ 0x8000 };
    std::unordered_map<std::uint32_t, std::uint16_t> g_baseDamageCache;

    // =========================================================================
    // 模块 2：底层工具函数 & 动态抗性解析器
    // =========================================================================

    std::string GameUTF8ToLocal(const char* utf8Str) {
        if (!utf8Str) return "";
        int wideLen = MultiByteToWideChar(CP_UTF8, 0, utf8Str, -1, nullptr, 0);
        if (wideLen <= 0) return utf8Str;
        std::wstring wideStr(wideLen, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8Str, -1, wideStr.data(), wideLen);

        int localLen = WideCharToMultiByte(CP_ACP, 0, wideStr.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (localLen <= 0) return utf8Str;
        std::string localStr(localLen, '\0');
        WideCharToMultiByte(CP_ACP, 0, wideStr.c_str(), -1, localStr.data(), localLen, nullptr, nullptr);

        while (!localStr.empty() && localStr.back() == '\0') {
            localStr.pop_back();
        }
        return localStr;
    }



    const char* GetGameSettingText(const char* a_editorID, const char* a_fallback)
    {
        if (!a_editorID || !a_fallback) return a_fallback;

        auto settings = RE::GameSettingCollection::GetSingleton();
        auto setting = settings ? settings->GetSetting(a_editorID) : nullptr;
        const char* text = setting ? setting->GetString().data() : nullptr;
        return text && text[0] != '\0' ? text : a_fallback;
    }

    float GetWeaponFaultChance(float durability, WeaponMechanism a_mechanism) {
        float jamThreshold = g_mcmSettings.jamThreshold.load();
        if (jamThreshold <= 0.0f || durability > jamThreshold || durability < 0.0f) return 0.0f;

        if (a_mechanism == WeaponMechanism::Auto) {
            a_mechanism = GetEquippedWeaponMechanism();
        }
        // Overheat is a deterministic thermal state, never a random durability jam.
        if (a_mechanism == WeaponMechanism::Overheat || a_mechanism == WeaponMechanism::None) return 0.0f;

        float maxFaultChance = g_mcmSettings.maxJamChance.load();
        if (a_mechanism == WeaponMechanism::EnergyFault) {
            if (!g_mcmSettings.enableEnergyFault.load()) return 0.0f;
            const float multiplier = g_mcmSettings.iJammingPhase.load() == 1
                ? g_mcmSettings.energyReloadFaultChanceMultiplier.load()
                : g_mcmSettings.energyFaultChanceMultiplier.load();
            maxFaultChance *= std::clamp(multiplier, 0.0f, 5.0f);
        }
        return std::clamp(((jamThreshold - durability) / jamThreshold) * maxFaultChance, 0.0f, 1.0f);
    }

    bool RollForJam(float durability, WeaponMechanism a_mechanism) {
        const float chance = GetWeaponFaultChance(durability, a_mechanism);
        if (chance <= 0.0f) return false;

        static thread_local std::mt19937 randEngine(std::random_device{}());
        std::uniform_real_distribution<float> randDist(0.0f, 1.0f);
        return randDist(randEngine) < chance;
    }

    WeaponMechanism GetWeaponMechanism(RE::TESObjectWEAP* a_weapon, RE::TESAmmo* a_ammo, const WeaponProfile* a_profile)
    {
        if (!a_weapon) return WeaponMechanism::None;

        const WeaponProfile profile = a_profile ? *a_profile : GetProfileForWeapon(a_weapon);
        if (profile.mechanism != WeaponMechanism::Auto) return profile.mechanism;
        if (!profile.canJam) return WeaponMechanism::None;
        if (IsHeatManagedWeapon(a_weapon, a_ammo)) return WeaponMechanism::Overheat;
        if (IsEnergyWeapon(a_weapon, a_ammo)) return WeaponMechanism::EnergyFault;
        return WeaponMechanism::BallisticJam;
    }

    namespace
    {
        std::string JoinCategories(const Classification::Result& a_result)
        {
            std::string output;
            for (const auto& category : a_result.categories) {
                if (!output.empty()) output += ",";
                output += category;
            }
            return output.empty() ? "<none>" : output;
        }

        bool IsWeaponEnergyIdentity(RE::TESObjectWEAP* a_weapon)
        {
            if (!a_weapon) return false;

            auto containsEnergyTerm = [](std::string a_value) {
                std::transform(a_value.begin(), a_value.end(), a_value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                constexpr std::string_view terms[] = {
                    "laser", "plasma", "gamma", "cryo", "alienblaster", "fusioncell", "electronchargepack", "microfusioncell", "energy"
                };
                return std::any_of(std::begin(terms), std::end(terms), [&a_value](std::string_view term) { return a_value.find(term) != std::string::npos; });
            };

            for (const auto& keyword : ExtractKeywords(a_weapon)) {
                if (containsEnergyTerm(keyword)) return true;
            }

            return Classification::HasCategory(a_weapon, nullptr, "Weapon.Family.Energy");
        }
    }

    bool IsEnergyWeapon(RE::TESObjectWEAP* a_weapon, RE::TESAmmo* a_ammo)
    {
        if (!a_weapon) return false;

        auto containsEnergyTerm = [](std::string a_value) {
            std::transform(a_value.begin(), a_value.end(), a_value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            constexpr std::string_view terms[] = {
                "laser", "plasma", "gamma", "cryo", "alienblaster", "fusioncell", "electronchargepack", "microfusioncell", "energy"
            };
            return std::any_of(std::begin(terms), std::end(terms), [&a_value](std::string_view term) { return a_value.find(term) != std::string::npos; });
        };

        for (const auto& keyword : ExtractKeywords(a_weapon)) {
            if (containsEnergyTerm(keyword)) return true;
        }

        if (!a_ammo) a_ammo = a_weapon->weaponData.ammo;
        if (a_ammo) {
            if (containsEnergyTerm(a_ammo->GetFormEditorID())) return true;
            for (const auto& keyword : ExtractKeywords(a_ammo)) {
                if (containsEnergyTerm(keyword)) return true;
            }
        }
        return false;
    }

    bool IsEquippedWeaponEnergy()
    {
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return false;

        for (auto& item : player->inventoryList->data) {
            auto weapon = item.object ? item.object->As<RE::TESObjectWEAP>() : nullptr;
            if (!weapon) continue;
            for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                if (!stack->IsEquipped()) continue;
                RE::TESAmmo* ammo = weapon->weaponData.ammo;
                if (stack->extra) {
                    auto instExtra = stack->extra->GetByType<RE::ExtraInstanceData>();
                    if (instExtra && instExtra->data) {
                        auto instance = static_cast<RE::TESObjectWEAP::InstanceData*>(instExtra->data.get());
                        if (instance && instance->ammo) ammo = instance->ammo;
                    }
                }
                return IsEnergyWeapon(weapon, ammo);
            }
        }
        return false;
    }

    void StartEnergyFault()
    {
        const auto owner = GetEquippedWeaponInstanceIdentity();
        if (g_weaponFaultController.StartEnergyFault(owner, g_mcmSettings.energyFaultDuration.load())) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_EnergyFault", "WPNPistol10mmFireDry", true, true);
        }
    }

    void UpdateEnergyFault()
    {
        const auto now = std::chrono::steady_clock::now();
        static auto lastUpdate = now;
        constexpr auto kUpdateInterval = std::chrono::milliseconds(50);
        if (now - lastUpdate < kUpdateInterval) {
            return;
        }
        const float deltaSeconds = std::clamp(std::chrono::duration<float>(now - lastUpdate).count(), 0.0f, 0.10f);
        lastUpdate = now;

        const bool wasEnergyFault = IsCurrentWeaponEnergyFault();
        const auto snapshot = g_weaponFaultController.TickEnergyFault(deltaSeconds,
            *FusionSettings::HeatConfig(), g_mcmSettings.overheatRecoveryThreshold.load(), now);
        if (wasEnergyFault && !snapshot.IsEnergyFault()) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_EnergyRecovered", nullptr, true, true);
        }
    }

    bool IsHeatManagedWeapon(RE::TESObjectWEAP* a_weapon, RE::TESAmmo* a_ammo)
    {
        if (!a_weapon) return false;
        // Ammo can change energy-fault behavior, but it must not turn a
        // ballistic weapon such as the Minigun into a heat-managed weapon.
        (void)a_ammo;

        // Heavy energy weapons such as the Gatling Laser commonly expose only
        // a heavy-weapon keyword, so combine that with the energy classifier.
        const bool heavy = Classification::HasCategory(a_weapon, nullptr, "Weapon.Handling.Heavy");
        return heavy && IsWeaponEnergyIdentity(a_weapon);
    }

    namespace
    {
        struct EquippedHeatWeapon
        {
            RE::TESObjectWEAP* weapon{ nullptr };
            RE::TESAmmo* ammo{ nullptr };
            RE::BGSInventoryItem::Stack* stack{ nullptr };
        };

        void TraceEquippedInstance(const EquippedHeatWeapon& equipped, WeaponInstanceIdentity id)
        {
            struct Sample {
                std::uint32_t form{};
                std::uintptr_t stackKey{};
                std::uintptr_t extra{}, instance{};
                std::uint32_t uidBase{}, uid{}, count{}, mods{}, ammo{};
                bool operator==(const Sample&) const = default;
            };
            static thread_local std::optional<Sample> previous;
            if (!g_mcmSettings.enableLogging.load(std::memory_order_relaxed)) {
                previous.reset();
                return;
            }
            Sample sample{ id.weaponFormID, id.stackAddress };
            auto* stack = equipped.stack;
            auto* extra = stack ? stack->extra.get() : nullptr;
            sample.extra = reinterpret_cast<std::uintptr_t>(extra);
            sample.count = stack ? stack->count : 0;
            sample.ammo = equipped.ammo ? equipped.ammo->GetFormID() : 0;
            if (extra) {
                if (const auto* unique = extra->GetByType<RE::ExtraUniqueID>()) {
                    sample.uidBase = unique->baseID;
                    sample.uid = unique->uniqueID;
                }
                if (auto* inst = extra->GetByType<RE::ExtraInstanceData>())
                    sample.instance = reinterpret_cast<std::uintptr_t>(inst->data.get());
                if (auto* mods = extra->GetByType<RE::BGSObjectInstanceExtra>();
                    mods && mods->values && mods->itemIndex != static_cast<std::uint16_t>(-1)) {
                    for (const auto& entry : mods->GetIndexData())
                        if (!entry.disabled) sample.mods = (sample.mods ^ entry.objectID) * 16777619u;
                }
            }
            if (previous && *previous == sample) return;
            const auto* health = extra ? extra->GetByType<RE::ExtraHealth>() : nullptr;
            const char* change = !previous ? "initial" : !id.IsValid() ? "empty" :
                previous->form != id.weaponFormID ? "equip" :
                previous->extra == sample.extra && sample.extra && previous->stackKey != sample.stackKey ? "rebind" :
                previous->stackKey == sample.stackKey && previous->extra == sample.extra ? "metadata" : "same_form";
            REX::INFO("[CSF][InstanceAudit] R53 sample={} active={:08X}@{:X} extra={:X} instance={:X} "
                "uidBase={:08X} uid={} count={} modsHash={:08X} ammo={:08X} health={:.5f}",
                change, id.weaponFormID, id.stackAddress, sample.extra, sample.instance, sample.uidBase,
                sample.uid, sample.count, sample.mods, sample.ammo, health ? health->health : -1.0f);
            previous = sample;
        }

        EquippedHeatWeapon GetEquippedHeatWeapon(std::uint32_t hand = 0)
        {
            EquippedHeatWeapon result;
            auto player = RE::PlayerCharacter::GetSingleton();
            if (!player || !player->inventoryList) return result;

            auto isThrownWeapon = [](RE::TESObjectWEAP* a_weapon) {
                if (!a_weapon) return false;
                const auto type = a_weapon->weaponData.type.get();
                return type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine;
            };

            RE::BGSObjectInstance equipped{ nullptr, nullptr };
            player->GetEquippedItem(&equipped, RE::BGSEquipIndex{ hand });
            auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
            if (!weapon || isThrownWeapon(weapon)) return result;
            const auto selected = fusionframework::condition::SelectEquippedWeapon(*player, equipped, hand);
            if (!selected || !selected->stack) return result;
            result.weapon = weapon;
            result.stack = selected->stack.get();
            result.ammo = weapon->weaponData.ammo;
            if (auto* instance = static_cast<RE::TESObjectWEAP::InstanceData*>(selected->instance.get());
                instance && instance->ammo) result.ammo = instance->ammo;
            return result;
        }
    }

    bool IsEquippedWeaponHeatManaged()
    {
        auto equipped = GetEquippedHeatWeapon();
        return equipped.weapon && GetEquippedWeaponMechanism() == WeaponMechanism::Overheat;
    }

    WeaponInstanceIdentity BuildWeaponInstanceIdentity(RE::TESObjectWEAP* a_weapon, RE::BGSInventoryItem::Stack* a_stack)
    {
        if (!a_weapon || !a_stack) return {};
        return { a_weapon->GetFormID(), reinterpret_cast<std::uintptr_t>(a_stack), a_stack->extra };
    }

    WeaponInstanceIdentity GetEquippedWeaponInstanceIdentity(std::uint32_t hand)
    {
        const auto equipped = GetEquippedHeatWeapon(hand);
        return BuildWeaponInstanceIdentity(equipped.weapon, equipped.stack);
    }

    void SetActiveWeaponInstance(const WeaponInstanceIdentity& a_weapon)
    {
        g_weaponFaultController.SetActiveWeapon(a_weapon);
    }

    WeaponFaultSnapshot GetWeaponFaultSnapshot()
    {
        return g_weaponFaultController.Snapshot();
    }

    bool IsCurrentWeaponJammed()
    {
        return GetWeaponFaultSnapshot().IsWeaponJammed();
    }

    bool IsCurrentWeaponEnergyFault()
    {
        return GetWeaponFaultSnapshot().IsEnergyFault();
    }

    bool IsCurrentWeaponOverheated()
    {
        return GetWeaponFaultSnapshot().IsOverheated();
    }

    bool IsCurrentWeaponBlocked()
    {
        return GetWeaponFaultSnapshot().IsOperationallyBlocked();
    }

    bool StartBallisticJam()
    {
        const auto owner = GetEquippedWeaponInstanceIdentity();
        return g_weaponFaultController.StartBallisticJam(owner);
    }

    bool ClearCurrentWeaponFault()
    {
        return g_weaponFaultController.ClearCurrentFault();
    }

    bool ClearWeaponFault(const WeaponInstanceIdentity& a_weapon)
    {
        return g_weaponFaultController.ClearFaultForWeapon(a_weapon);
    }

    static MagazineState reloads[2];

    void ResetWeaponFaultState()
    {
        for (auto& magazine : reloads) magazine = {};
        BarrelHeat::ObserveOffhand(false);
        ConditionUI::UpdateOffhand(false, -1.f, false, false);
        g_weaponFaultController.Reset();
    }

    WeaponMechanism RollReloadFault(std::uint32_t hand)
    {
        const auto equipped = GetEquippedHeatWeapon(hand);
        if (!equipped.weapon || !equipped.stack) return WeaponMechanism::None;
        auto* extra = equipped.stack->extra.get();
        const auto profile = GetProfileForWeapon(equipped.weapon, extra);
        const auto mechanism = GetWeaponMechanism(equipped.weapon, equipped.ammo, &profile);
        const float condition = GetExtraDataDurabilityPercent(equipped.weapon, extra);
        const bool immune = IsWeaponFaultImmune(equipped.stack);
        const bool triggered = !immune && RollForJam(condition, mechanism);
        if (g_mcmSettings.enableLogging.load())
            REX::INFO("[CSF][ReloadFault] R55 weapon={:08X} condition={:.7f} mechanism={} immune={} chance={:.6f} triggered={}",
                equipped.weapon->GetFormID(), condition, static_cast<int>(mechanism), immune,
                immune ? 0.0f : GetWeaponFaultChance(condition, mechanism), triggered);
        return triggered ? mechanism : WeaponMechanism::None;
    }

    WeaponMechanism GetEquippedWeaponMechanism()
    {
        auto equipped = GetEquippedHeatWeapon();
        if (!equipped.weapon) return WeaponMechanism::None;
        const WeaponProfile profile = GetProfileForWeapon(
            equipped.weapon, equipped.stack && equipped.stack->extra ? equipped.stack->extra.get() : nullptr);
        return GetWeaponMechanism(equipped.weapon, equipped.ammo, &profile);
    }

    // The secondary magazine can refill without a right-hand reload animation.
    static void TrackDualReload(const WeaponInstanceIdentity& owner, std::uint32_t hand)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto& magazine = reloads[hand];
        if (!owner.IsValid() || !player || !g_isGameRunning.load()) {
            magazine = {};
            return;
        }
        const auto count = player->GetCurrentAmmoCount(RE::BGSEquipIndex{hand});
        if (magazine.Observe(owner, count) <= 0 || g_isUnjamming.load()) return;
        if (g_mcmSettings.enableLogging.load())
            REX::INFO("[CSF][DualReload] hand={} weapon={:08X} rounds={}", hand, owner.weaponFormID, count);
        const auto fault = g_weaponFaultController.SnapshotFor(owner);
        if (fault.IsWeaponJammed()) {
            if (g_weaponFaultController.ClearFaultIfMatches(owner, fault.faultType, fault.faultRevision, hand == 1))
                RE::SendHUDMessage::ShowHUDMessage("$CSF_UnjamSuccessAlt", nullptr, true, true);
            return;
        }
        if (g_mcmSettings.iJammingPhase.load() != 1) return;
        const auto mechanism = RollReloadFault(hand);
        if (mechanism == WeaponMechanism::EnergyFault) {
            if (g_weaponFaultController.StartEnergyFault(owner, g_mcmSettings.energyFaultDuration.load(), hand == 1))
                RE::SendHUDMessage::ShowHUDMessage("$CSF_EnergyFault", "WPNPistol10mmFireDry", true, true);
        } else if (mechanism == WeaponMechanism::BallisticJam && g_weaponFaultController.StartBallisticJam(owner, hand == 1)) {
            if (g_mcmSettings.quickUnjam.load()) RE::SendHUDMessage::ShowHUDMessage("$CSF_ReloadJamFailed", "UIActionDeny", true, true);
            else TriggerFullUnjam(player, hand);
        }
    }

    void UpdateWeaponHeat(bool a_force)
    {
        const auto now = std::chrono::steady_clock::now();
        static auto lastUpdate = now;
        constexpr auto kUpdateInterval = std::chrono::milliseconds(50);
        if (!a_force && now - lastUpdate < kUpdateInterval) {
            return;
        }
        const float deltaSeconds = std::clamp(std::chrono::duration<float>(now - lastUpdate).count(), 0.0f, 0.10f);
        lastUpdate = now;

        auto equipped = GetEquippedHeatWeapon();
        const auto currentIdentity = BuildWeaponInstanceIdentity(equipped.weapon, equipped.stack);
        TraceEquippedInstance(equipped, currentIdentity);
        const auto left = GetEquippedHeatWeapon(1);
        const auto leftID = BuildWeaponInstanceIdentity(left.weapon, left.stack);
        const bool dual = leftID.IsValid() && leftID != currentIdentity;
        SetActiveWeaponInstance(currentIdentity);
        TrackDualReload(dual ? currentIdentity : WeaponInstanceIdentity{}, 0);
        TrackDualReload(dual ? leftID : WeaponInstanceIdentity{}, 1);
        bool leftManaged = false;
        if (dual) {
            const auto profile = GetProfileForWeapon(left.weapon, left.stack->extra.get());
            leftManaged = GetWeaponMechanism(left.weapon, left.ammo, &profile) == WeaponMechanism::Overheat;
        }
        const bool thermal = leftManaged && g_mcmSettings.enableWeaponOverheat.load();
        const auto off = dual ? g_weaponFaultController.SnapshotFor(leftID) : WeaponFaultSnapshot{};
        if (!thermal && (off.weaponHeat > 0.f || off.IsOverheated()))
            g_weaponFaultController.ResetHeatForWeapon(leftID);
        BarrelHeat::ObserveOffhand(thermal && off.weaponHeat > 0.f);
        ConditionUI::UpdateOffhand(dual, thermal ? off.weaponHeat : -1.f, thermal && off.IsOverheated(),
            off.IsWeaponJammed() || off.IsEnergyFault());
        const auto currentID = currentIdentity.stackAddress;
        const WeaponProfile profile = equipped.weapon
            ? GetProfileForWeapon(equipped.weapon, equipped.stack && equipped.stack->extra ? equipped.stack->extra.get() : nullptr)
            : WeaponProfile{};
        const bool managed = equipped.weapon && GetWeaponMechanism(equipped.weapon, equipped.ammo, &profile) == WeaponMechanism::Overheat;
        FusionSettings::ObserveHeatWeapons(managed ? equipped.weapon : nullptr, leftManaged ? left.weapon : nullptr);
        static std::uintptr_t lastLoggedWeapon = 0;
        static std::uint32_t lastLoggedAmmo = 0;
        static bool lastManaged = false;
        static std::string lastLoggedProfile;
        const auto ammoID = equipped.ammo ? equipped.ammo->GetFormID() : 0;
        if (currentID != lastLoggedWeapon || ammoID != lastLoggedAmmo ||
            managed != lastManaged || profile.name != lastLoggedProfile) {
            lastLoggedWeapon = currentID;
            lastLoggedAmmo = ammoID;
            lastManaged = managed;
            lastLoggedProfile = profile.name;
            REX::INFO("[CSF-Heat] weapon={} mechanism={} enabled={} managed={}",
                equipped.weapon ? equipped.weapon->GetFormEditorID() : "<none>",
                equipped.weapon ? static_cast<int>(GetWeaponMechanism(equipped.weapon, equipped.ammo, &profile)) : static_cast<int>(WeaponMechanism::None),
                g_mcmSettings.enableWeaponOverheat.load() ? 1 : 0,
                managed ? 1 : 0);

            if (equipped.weapon) {
                const auto baseCategories = Classification::Evaluate(equipped.weapon, nullptr);
                const auto instanceCategories = Classification::Evaluate(
                    equipped.weapon, equipped.stack && equipped.stack->extra ? equipped.stack->extra.get() : nullptr);
                REX::INFO(
                    "[DEBUG-HEAT-9f2c] weapon={:08X}/{} ammo={:08X}/{} profile={} canJam={} profileMechanism={} "
                    "baseCategories=[{}] instanceCategories=[{}] finalMechanism={} managed={}",
                    equipped.weapon->GetFormID(), equipped.weapon->GetFormEditorID(),
                    ammoID, equipped.ammo ? equipped.ammo->GetFormEditorID() : "<none>",
                    profile.name, profile.canJam ? 1 : 0, static_cast<int>(profile.mechanism),
                    JoinCategories(baseCategories), JoinCategories(instanceCategories),
                    static_cast<int>(GetWeaponMechanism(equipped.weapon, equipped.ammo, &profile)), managed ? 1 : 0);
            }
        }


        if (!managed || !g_mcmSettings.enableWeaponOverheat.load()) {
            g_weaponFaultController.ResetHeatForWeapon(currentIdentity);
            ConditionUI::UpdateHeat(0.0f, false, false);
            return;
        }

        const auto before = GetWeaponFaultSnapshot();
        const auto snapshot = g_weaponFaultController.CoolActive(currentIdentity, deltaSeconds,
            FusionSettings::HeatConfig()->For(currentIdentity.weaponFormID), g_mcmSettings.overheatRecoveryThreshold.load(), now);

        if (before.IsOverheated() && !snapshot.IsOverheated()) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_OverheatRecovered", nullptr, true, true);
        }
        // Keep an empty slot visible while an overheat-capable weapon is equipped.
        // This makes the feature discoverable and confirms that the weapon was classified correctly.
        ConditionUI::UpdateHeat(snapshot.weaponHeat, snapshot.IsOverheated(), true);
    }

    void ProcessWeaponHeat(RE::Actor* a_actor, const RE::BGSInventoryItem::Stack* firedStack)
    {
        if (!a_actor || a_actor != RE::PlayerCharacter::GetSingleton() || !g_mcmSettings.enableWeaponOverheat.load()) return;

        auto equipped = GetEquippedHeatWeapon();
        const bool left = firedStack && equipped.stack != firedStack;
        if (left) equipped = GetEquippedHeatWeapon(1);
        if (!equipped.weapon || !equipped.stack || (firedStack && equipped.stack != firedStack)) return;
        const WeaponProfile profile = GetProfileForWeapon(
            equipped.weapon, equipped.stack->extra ? equipped.stack->extra.get() : nullptr);
        if (GetWeaponMechanism(equipped.weapon, equipped.ammo, &profile) != WeaponMechanism::Overheat) return;
        const auto currentIdentity = BuildWeaponInstanceIdentity(equipped.weapon, equipped.stack);
        UpdateWeaponHeat(true);
        const auto before = g_weaponFaultController.SnapshotFor(currentIdentity);
        const auto params = FusionSettings::HeatConfig()->For(currentIdentity.weaponFormID);
        const auto snapshot = g_weaponFaultController.RecordShot(currentIdentity, left, params,
            g_mcmSettings.overheatRecoveryThreshold.load(), HeatClock::now());
        if (!snapshot.IsCurrentHeatOwner()) return;
        if (g_mcmSettings.enableLogging.load())
            REX::INFO("[CSF][HandHeat] hand={} form={:08X} before={:.4f} after={:.4f} shot={} rate={} delay={}",
                left ? 1 : 0, currentIdentity.weaponFormID, before.weaponHeat, snapshot.weaponHeat,
                params.perShot, params.cooldownRate, params.cooldownDelay);
        if (left)
            ConditionUI::UpdateOffhand(true, snapshot.weaponHeat, snapshot.IsOverheated(), false);
        else
            ConditionUI::UpdateHeat(snapshot.weaponHeat, snapshot.IsOverheated(), true);
        if (!before.IsOverheated() && snapshot.IsOverheated()) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_Overheated", "WPNPistol10mmFireDry", true, true);
        }
    }

    bool SetExistingEngineHealth(RE::ExtraDataList& extra, float health) {
        RE::BSAutoWriteLock lock{ extra.extraRWLock };
        auto* record = static_cast<RE::ExtraHealth*>(extra.extraData.GetByType(RE::ExtraHealth::TYPE));
        if (!record) return false;
        record->health = health;
        return true;
    }

    float NormalizeCondition(RE::TESBoundObject* obj, float engineHealth) {
        if (!obj || !std::isfinite(engineHealth)) return 1.0f;
        const auto flags = GetItemFlags(obj);
        float condition = std::clamp(engineHealth, 0.0f, 2.0f);
        if ((!flags.enableDurabilitySystem || !g_mcmSettings.enableOverCondition.load()) && condition > 1.0f)
            condition = 1.0f;
        return condition;
    }

    std::vector<std::string> ExtractKeywords(RE::TESForm* form) {
        std::vector<std::string> kwds;
        if (!form) return kwds;
        RE::BGSKeywordForm* kf = form->As<RE::BGSKeywordForm>();
        if (!kf) {
            if (form->Is(RE::ENUM_FORM_ID::kWEAP)) kf = static_cast<RE::BGSKeywordForm*>(form->As<RE::TESObjectWEAP>());
            else if (form->Is(RE::ENUM_FORM_ID::kARMO)) kf = static_cast<RE::BGSKeywordForm*>(form->As<RE::TESObjectARMO>());
            else if (form->Is(RE::ENUM_FORM_ID::kAMMO)) kf = static_cast<RE::BGSKeywordForm*>(form->As<RE::TESAmmo>());
        }
        if (kf) {
            for (uint32_t i = 0; i < kf->numKeywords; ++i) {
                if (kf->keywords && kf->keywords[i]) {
                    const char* edid = kf->keywords[i]->GetFormEditorID();
                    if (edid) kwds.push_back(edid);
                }
            }
        }
        return kwds;
    }

    std::uint16_t GetPlayerEquippedWeaponUniqueID() {
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return 0;
        for (auto& item : player->inventoryList->data) {
            if (item.object && item.object->Is(RE::ENUM_FORM_ID::kWEAP)) {
                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    if (stack->IsEquipped()) {
                        return static_cast<std::uint16_t>(item.object->GetFormID() & 0xFFFF);
                    }
                }
            }
        }
        return 0;
    }

    bool IsRealWeaponEquipped() {
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return false;
        for (auto& item : player->inventoryList->data) {
            if (item.object && item.object->Is(RE::ENUM_FORM_ID::kWEAP)) {
                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    if (stack->IsEquipped()) {
                        auto weap = item.object->As<RE::TESObjectWEAP>();
                        if (weap && !GetProfileForWeapon(weap, stack->extra ? stack->extra.get() : nullptr).isExcluded &&
                            GetItemFlags(weap).enableDurabilitySystem) {
                            auto wType = weap->weaponData.type.get();
                            if (wType != RE::WEAPON_TYPE::kHandToHand &&
                                wType != RE::WEAPON_TYPE::kGrenade &&
                                wType != RE::WEAPON_TYPE::kMine) {
                                return true;
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    bool ShouldShowDurability(RE::TESBoundObject* a_obj) {
        if (!a_obj) return false;
        auto flags = GetItemFlags(a_obj);
        return flags.showDurabilityUI;
    }

    bool IsStackInPlayerInventory(RE::BGSInventoryItem::Stack* a_targetStack) {
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList || !a_targetStack) return false;
        for (auto& item : player->inventoryList->data) {
            for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                if (stack == a_targetStack) return true;
            }
        }
        return false;
    }


    float GetExtraDataDurabilityPercent(RE::TESBoundObject* a_obj, const RE::ExtraDataList* a_extra) {
        if (!a_extra) return 1.0f;

        auto healthExtra = a_extra->GetByType<RE::ExtraHealth>();
        if (healthExtra) {
            float result = NormalizeCondition(a_obj, healthExtra->health);
            if (result < 0.0f) result = 0.0f;
            return result;
        }

        auto chargeExtra = a_extra->GetByType<RE::ExtraCharge>();
        if (chargeExtra) {
            float c = chargeExtra->charge;
            if (c > 1.0f) c /= 100.0f;
            return c > 1.0f ? 1.0f : c;
        }
        return 1.0f;
    }

    static float ExtractConditionPercent(RE::TESBoundObject* a_obj, RE::BGSInventoryItem::Stack* a_stack) {
        return a_stack && a_stack->extra ? GetExtraDataDurabilityPercent(a_obj, a_stack->extra.get()) : 1.0f;
    }

    float GetVisualDurabilityPercent(RE::TESBoundObject* a_object, RE::BGSInventoryItem::Stack* a_stack) {
        return ExtractConditionPercent(a_object, a_stack);
    }

    float GetItemDurabilityPercent(RE::BGSInventoryItem* a_item, std::uint32_t a_stackID) {
        if (!a_item || !a_item->object) return 1.0f;

        // Pip-Boy's value query may omit the stack index. Prefer the instance
        // currently selected by the item-card callback before falling back to
        // the first stack, so same-FormID weapons keep their own price.
        std::uint32_t targetStack = a_stackID;
        if (targetStack == 0xFFFFFFFF) {
            const auto hoveredObject = g_hoveredObject.load();
            const auto hoveredStack = g_hoveredStackIndex.load();
            targetStack = (hoveredObject == a_item->object && hoveredStack != 0xFFFFFFFF) ? hoveredStack : 0;
        }

        RE::BGSInventoryItem::Stack* iter = a_item->stackData.get();
        std::uint32_t count = 0;
        while (iter && count < targetStack) {
            iter = iter->nextStack.get();
            count++;
        }

        return ExtractConditionPercent(a_item->object, iter);
    }

    float GetStackDurabilityPercent(RE::TESBoundObject* a_object, RE::BGSInventoryItem::Stack* a_stack) {
        return ExtractConditionPercent(a_object, a_stack);
    }

    float GetEquippedWeaponDurabilityPercent() {
        const auto equipped = GetEquippedHeatWeapon();
        if (!equipped.stack || !equipped.stack->extra) return 1.0f;
        const auto* health = equipped.stack->extra->GetByType<RE::ExtraHealth>();
        return health ? NormalizeCondition(equipped.weapon, health->health) : 1.0f;
    }

    void QueuePlayerArmorRatingRefresh(bool a_force)
    {
        const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const auto lastMs = g_lastArmorRatingRefreshMs.load(std::memory_order_acquire);
        if (!a_force && lastMs != 0 && nowMs - lastMs < 250) return;

        bool expected = false;
        if (!g_armorRatingRefreshQueued.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return;
        g_lastArmorRatingRefreshMs.store(nowMs, std::memory_order_release);

        auto task = F4SE::GetTaskInterface();
        if (!task) {
            g_armorRatingRefreshQueued.store(false, std::memory_order_release);
            return;
        }

        task->AddTask([]() {
            RefreshPlayerArmorRatingImpl();
            g_armorRatingRefreshQueued.store(false, std::memory_order_release);
        });
    }

    float GetEquippedWeaponDurabilityPoints() {
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return 1000.0f;
        for (auto& item : player->inventoryList->data) {
            if (item.object && item.object->Is(RE::ENUM_FORM_ID::kWEAP)) {
                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    if (stack->IsEquipped() && stack->extra) {
                        auto healthExtra = stack->extra->GetByType<RE::ExtraHealth>();
                        if (healthExtra) {
                            float realPct = NormalizeCondition(item.object, healthExtra->health);
                            return std::round(GetEffectiveMaxDurability(item.object, stack->extra.get()) * realPct);
                        }
                    }
                }
            }
        }
        return 1000.0f;
    }

}
