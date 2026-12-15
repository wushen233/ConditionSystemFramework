#pragma once

#include <cstdint>
#include <mutex>
#include <vector>
#if !defined(CSF_FAULT_CONTROLLER_REGRESSION)
#include <RE/E/ExtraDataList.h>
#endif

namespace ConditionSystem
{
    enum class FaultType : std::uint8_t
    {
        None = 0,
        BallisticJam = 1,
        EnergySystemFault = 2,
        Overheat = 3
    };

    // Container transfers can rebuild the stack. Retain the extra list while
    // state is live so its address cannot be recycled for another item.
    struct WeaponInstanceIdentity
    {
        std::uint32_t weaponFormID{ 0 };
        std::uintptr_t stackAddress{ 0 };

#if defined(CSF_FAULT_CONTROLLER_REGRESSION)
        std::uintptr_t extra{};
        [[nodiscard]] std::uintptr_t ExtraKey() const noexcept { return extra; }
#else
        RE::BSTSmartPointer<RE::ExtraDataList> extra;
        [[nodiscard]] std::uintptr_t ExtraKey() const noexcept { return reinterpret_cast<std::uintptr_t>(extra.get()); }
#endif

        [[nodiscard]] bool IsValid() const noexcept
        {
            return weaponFormID != 0 && stackAddress != 0;
        }

        friend bool operator==(const WeaponInstanceIdentity& a_lhs, const WeaponInstanceIdentity& a_rhs) noexcept
        {
            if (a_lhs.weaponFormID != a_rhs.weaponFormID) return false;
            if (a_lhs.ExtraKey() || a_rhs.ExtraKey()) return a_lhs.ExtraKey() == a_rhs.ExtraKey();
            return a_lhs.stackAddress == a_rhs.stackAddress;
        }

        friend bool operator!=(const WeaponInstanceIdentity& a_lhs, const WeaponInstanceIdentity& a_rhs) noexcept
        {
            return !(a_lhs == a_rhs);
        }
    };

    struct WeaponFaultSnapshot
    {
        WeaponInstanceIdentity currentWeapon{};
        WeaponInstanceIdentity faultOwner{};
        WeaponInstanceIdentity heatOwner{};
        FaultType faultType{ FaultType::None };
        std::uint64_t faultRevision{ 0 };
        float energyFaultRemaining{ 0.0f };
        float weaponHeat{ 0.0f };

        [[nodiscard]] bool IsCurrentFaultOwner() const noexcept
        {
            return currentWeapon.IsValid() && currentWeapon == faultOwner;
        }

        [[nodiscard]] bool IsCurrentHeatOwner() const noexcept
        {
            return currentWeapon.IsValid() && currentWeapon == heatOwner;
        }

        [[nodiscard]] bool IsWeaponJammed() const noexcept
        {
            return IsCurrentFaultOwner() && faultType == FaultType::BallisticJam;
        }

        [[nodiscard]] bool IsEnergyFault() const noexcept
        {
            return IsCurrentFaultOwner() && faultType == FaultType::EnergySystemFault;
        }

        [[nodiscard]] bool IsOverheated() const noexcept
        {
            return IsCurrentFaultOwner() && faultType == FaultType::Overheat;
        }

        [[nodiscard]] bool IsOperationallyBlocked() const noexcept
        {
            return IsWeaponJammed() || IsEnergyFault() || IsOverheated();
        }
    };

    [[nodiscard]] inline bool ShouldTraceWeaponState(const WeaponFaultSnapshot& before, const WeaponFaultSnapshot& after)
    {
        return before.currentWeapon != after.currentWeapon ||
            before.currentWeapon.stackAddress != after.currentWeapon.stackAddress ||
            before.faultType != after.faultType || before.faultRevision != after.faultRevision ||
            (before.weaponHeat > 0) != (after.weaponHeat > 0);
    }

    // Deep Module for weapon fault ownership and state transitions. Legacy
    // atomic globals are mirrored by the implementation for existing UI/API
    // callers, while all new state changes pass through this Interface.
    class WeaponFaultController
    {
    public:
        [[nodiscard]] WeaponFaultSnapshot Snapshot() const;

        static constexpr std::size_t kSaveLimit = 65;
        [[nodiscard]] std::vector<WeaponFaultSnapshot> PersistentStates() const;
        bool RebindTransferred(const WeaponInstanceIdentity& from, const WeaponInstanceIdentity& to);
        void RestoreStates(const WeaponInstanceIdentity& active, const std::vector<WeaponFaultSnapshot>& states);
        void Reset();
        void SetActiveWeapon(WeaponInstanceIdentity a_weapon);

        [[nodiscard]] bool StartBallisticJam(WeaponInstanceIdentity a_owner);
        [[nodiscard]] bool StartEnergyFault(WeaponInstanceIdentity a_owner, float a_duration);
        [[nodiscard]] bool ClearFaultForWeapon(WeaponInstanceIdentity a_owner);
        [[nodiscard]] bool ClearFaultIfMatches(
            WeaponInstanceIdentity a_owner,
            FaultType a_expectedType,
            std::uint64_t a_expectedRevision);
        [[nodiscard]] bool ClearCurrentFault();

        // Heat is a continuous state owned by a weapon instance. It has its
        // own lifecycle, but can promote/demote the visible Overheat fault.
        WeaponFaultSnapshot ResetHeatForWeapon(WeaponInstanceIdentity a_owner);
        WeaponFaultSnapshot ApplyHeat(WeaponInstanceIdentity a_owner, float a_heat, float a_recoveryThreshold);
        WeaponFaultSnapshot TickEnergyFault(float a_deltaSeconds, float cooldownRate, float recoveryThreshold);

    private:
        [[nodiscard]] std::uint64_t AllocateFaultRevisionLocked() noexcept;
        void PublishLegacyStateLocked() const;
        void PublishTransitionLocked(const char* action);
        WeaponFaultSnapshot _previous{};
        bool _tracing{ false };
        void ActivateLocked(const WeaponInstanceIdentity& owner);
        void RestoreOverheatIfNeededLocked(WeaponFaultSnapshot& state);
        void AdvanceEnergyLocked(WeaponFaultSnapshot& state, float elapsed);
        void SetHeatLocked(WeaponFaultSnapshot& state, float heat, float threshold);
        static constexpr std::size_t kInactiveLimit = kSaveLimit - 1;
        std::vector<WeaponFaultSnapshot> _inactive;

        mutable std::mutex _mutex;
        WeaponFaultSnapshot _state{};
        std::uint64_t _nextFaultRevision{ 0 };
    };

    extern WeaponFaultController g_weaponFaultController;
}
