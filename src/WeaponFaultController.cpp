#if !defined(CSF_FAULT_CONTROLLER_REGRESSION)
#include "pch.h"
#include "ConditionCore.h"
#endif
#include "WeaponFaultController.h"

#include <algorithm>

namespace ConditionSystem
{
    WeaponFaultController g_weaponFaultController;

    namespace
    {
        bool HasState(const WeaponFaultSnapshot& state)
        {
            return state.weaponHeat > 0.0f || state.faultType != FaultType::None;
        }

        void Trace(const char* action, const WeaponFaultSnapshot& state)
        {
#if !defined(CSF_FAULT_CONTROLLER_REGRESSION)
            if (!g_mcmSettings.enableLogging.load(std::memory_order_relaxed)) return;
            const auto& id = state.currentWeapon;
            REX::INFO("[CSF][InstanceAudit] R53 action={} form={:08X} extra={:X} stack={:X} heat={:.4f} fault={} rev={} remaining={:.3f}",
                action, id.weaponFormID, id.ExtraKey(), id.stackAddress, state.weaponHeat,
                static_cast<int>(state.faultType), state.faultRevision, state.energyFaultRemaining);
#else
            (void)action;
            (void)state;
#endif
        }

        [[nodiscard]] WeaponFaultSnapshot MakeVisibleSnapshot(const WeaponFaultSnapshot& a_state)
        {
            auto visible = a_state;
            if (!visible.IsCurrentFaultOwner()) {
                visible.faultType = FaultType::None;
                visible.energyFaultRemaining = 0.0f;
            }
            if (!visible.IsCurrentHeatOwner()) {
                visible.weaponHeat = 0.0f;
            }
            return visible;
        }
    }

    WeaponFaultSnapshot WeaponFaultController::Snapshot() const
    {
        std::lock_guard lock(_mutex);
        auto visible = MakeVisibleSnapshot(_state);
        PublishLegacyStateLocked();
        return visible;
    }

    std::uint64_t WeaponFaultController::AllocateFaultRevisionLocked() noexcept
    {
        return ++_nextFaultRevision;
    }

    void WeaponFaultController::PublishLegacyStateLocked() const
    {
#if !defined(CSF_FAULT_CONTROLLER_REGRESSION)
        const auto visible = MakeVisibleSnapshot(_state);
        g_isWeaponJammed.store(visible.IsWeaponJammed(), std::memory_order_release);
        g_faultType.store(visible.faultType, std::memory_order_release);
        g_weaponHeat.store(visible.weaponHeat, std::memory_order_release);
        g_heatWeaponUniqueID.store(_state.heatOwner.stackAddress, std::memory_order_release);
        g_energyFaultRemaining.store(visible.energyFaultRemaining, std::memory_order_release);
        g_jammedWeaponUniqueID.store(_state.faultOwner.stackAddress, std::memory_order_release);
#endif
    }

    void WeaponFaultController::PublishTransitionLocked(const char* action)
    {
        PublishLegacyStateLocked();
#if !defined(CSF_FAULT_CONTROLLER_REGRESSION)
        if (!g_mcmSettings.enableLogging.load(std::memory_order_relaxed)) {
            if (_tracing) _previous = {};
            _tracing = false;
            return;
        }
        if (!_tracing || ShouldTraceWeaponState(_previous, _state)) Trace(action, _state);
        _previous = _state;
        _tracing = true;
#else
        (void)action;
#endif
    }

    WeaponFaultSnapshot WeaponFaultController::SnapshotFor(const WeaponInstanceIdentity& owner) const
    {
        std::lock_guard lock(_mutex);
        if (!owner.IsValid()) return {};
        if (_state.currentWeapon == owner) return MakeVisibleSnapshot(_state);
        for (const auto& state : _inactive)
            if (state.currentWeapon == owner) return MakeVisibleSnapshot(state);
        WeaponFaultSnapshot empty{};
        empty.currentWeapon = owner;
        return empty;
    }

    WeaponFaultSnapshot WeaponFaultController::RecordShot(WeaponInstanceIdentity owner, bool offhand,
        const HeatParameters& params, float threshold, HeatClock::time_point now)
    {
        std::lock_guard lock(_mutex);
        if (!owner.IsValid() || (!offhand && _state.currentWeapon != owner)) return {};
        const auto primary = _state.currentWeapon;
        if (offhand) ActivateLocked(owner);
        const float heat = _state.weaponHeat;
        const float gain = params.perShot * (1.0f - 0.35f * heat);
        SetHeatLocked(_state, heat + gain, threshold);
        if (_state.weaponHeat > 0.0f) _state.lastShot = now;
        const auto result = MakeVisibleSnapshot(_state);
        if (offhand) ActivateLocked(primary);
        PublishTransitionLocked(__func__);
        return result;
    }

    void WeaponFaultController::ActivateLocked(const WeaponInstanceIdentity& owner)
    {
        if (_state.currentWeapon == owner && _state.currentWeapon.stackAddress == owner.stackAddress) return;
        WeaponFaultSnapshot next;
        if (_state.currentWeapon == owner) {
            next = std::move(_state);
            Trace("rebind_from", next);
        } else {
            const auto found = std::find_if(_inactive.begin(), _inactive.end(),
                [&](const auto& entry) { return entry.currentWeapon == owner; });
            if (found != _inactive.end()) {
                next = std::move(*found);
                _inactive.erase(found);
                Trace("restore_from", next);
            }
            if (HasState(_state)) {
                if (_state.currentWeapon.ExtraKey()) {
                    if (_inactive.size() >= kInactiveLimit) {
                        Trace("evict_oldest", _inactive.front());
                        _inactive.erase(_inactive.begin());
                    }
                    Trace("park", _state);
                    _inactive.push_back(std::move(_state));
                } else {
                    Trace("drop_no_extra", _state);
                }
            }
        }
        next.currentWeapon = owner;
        next.heatOwner = owner;
        if (next.faultType != FaultType::None) next.faultOwner = owner;
        _state = std::move(next);
    }

    std::vector<WeaponFaultSnapshot> WeaponFaultController::PersistentStates() const
    {
        std::lock_guard lock(_mutex);
        auto states = _inactive;
        if (HasState(_state)) states.push_back(_state);
        return states;
    }

    void WeaponFaultController::RestoreStates(const WeaponInstanceIdentity& active, const std::vector<WeaponFaultSnapshot>& states)
    {
        std::lock_guard lock(_mutex);
        _inactive.clear();
        _state = {};
        _state.currentWeapon = _state.heatOwner = active;
        for (auto state : states) {
            const auto& owner = state.currentWeapon;
            if (!owner.IsValid() || !HasState(state)) continue;
            state.lastShot = {};
            state.heatOwner = owner;
            state.faultOwner = state.faultType == FaultType::None ? WeaponInstanceIdentity{} : owner;
            state.faultRevision = state.faultType == FaultType::None ? 0 : AllocateFaultRevisionLocked();
            if (owner == active) _state = state;
            else if (_inactive.size() < kInactiveLimit) _inactive.push_back(state);
        }
        PublishTransitionLocked(__func__);
    }

    void WeaponFaultController::Reset()
    {
        std::lock_guard lock(_mutex);
        _inactive.clear();
        _state = {};
        _previous = {};
        _tracing = false;
        PublishTransitionLocked(__func__);
    }

    void WeaponFaultController::SetActiveWeapon(WeaponInstanceIdentity a_weapon)
    {
        std::lock_guard lock(_mutex);
        ActivateLocked(a_weapon);
        PublishTransitionLocked(__func__);
    }

    bool WeaponFaultController::StartBallisticJam(WeaponInstanceIdentity a_owner, bool offhand)
    {
        if (!a_owner.IsValid()) return false;

        std::lock_guard lock(_mutex);
        const auto primary = _state.currentWeapon;
        ActivateLocked(a_owner);
        _state.faultOwner = a_owner;
        _state.faultType = FaultType::BallisticJam;
        _state.faultRevision = AllocateFaultRevisionLocked();
        _state.energyFaultRemaining = 0.0f;
        if (offhand) ActivateLocked(primary);
        PublishTransitionLocked(__func__);
        return true;
    }

    bool WeaponFaultController::StartEnergyFault(WeaponInstanceIdentity a_owner, float a_duration, bool offhand)
    {
        if (!a_owner.IsValid()) return false;

        std::lock_guard lock(_mutex);
        const auto primary = _state.currentWeapon;
        ActivateLocked(a_owner);
        if (_state.faultType == FaultType::BallisticJam && _state.faultOwner == a_owner) {
            if (offhand) ActivateLocked(primary);
            PublishTransitionLocked(__func__);
            return false;
        }

        _state.faultOwner = a_owner;
        _state.faultType = FaultType::EnergySystemFault;
        _state.faultRevision = AllocateFaultRevisionLocked();
        _state.energyFaultRemaining = std::clamp(a_duration, 0.1f, 5.0f);
        if (offhand) ActivateLocked(primary);
        PublishTransitionLocked(__func__);
        return true;
    }

    void WeaponFaultController::RestoreOverheatIfNeededLocked(WeaponFaultSnapshot& state)
    {
        state.energyFaultRemaining = 0.0f;
        if (state.weaponHeat >= 1.0f) {
            state.faultOwner = state.currentWeapon;
            state.faultType = FaultType::Overheat;
            state.faultRevision = AllocateFaultRevisionLocked();
        } else {
            state.faultOwner = {};
            state.faultType = FaultType::None;
            state.faultRevision = 0;
        }
    }

    bool WeaponFaultController::ClearFaultForWeapon(WeaponInstanceIdentity a_owner)
    {
        if (!a_owner.IsValid()) return false;
        std::lock_guard lock(_mutex);
        auto clearable = [&](const WeaponFaultSnapshot& entry) {
            return entry.faultOwner == a_owner &&
                (entry.faultType == FaultType::BallisticJam || entry.faultType == FaultType::EnergySystemFault);
        };
        if (clearable(_state)) {
            RestoreOverheatIfNeededLocked(_state);
            PublishTransitionLocked(__func__);
            return true;
        }
        const auto it = std::find_if(_inactive.begin(), _inactive.end(), clearable);
        if (it == _inactive.end()) return false;
        RestoreOverheatIfNeededLocked(*it);
        Trace("clear_inactive", *it);
        if (!HasState(*it)) _inactive.erase(it);
        return true;
    }

    bool WeaponFaultController::ClearFaultIfMatches(
        WeaponInstanceIdentity a_owner,
        FaultType a_expectedType,
        std::uint64_t a_expectedRevision, bool offhand)
    {
        if (!a_owner.IsValid() || a_expectedRevision == 0 ||
            (a_expectedType != FaultType::BallisticJam && a_expectedType != FaultType::EnergySystemFault)) {
            return false;
        }

        std::lock_guard lock(_mutex);
        if (offhand) {
            const auto it = std::find_if(_inactive.begin(), _inactive.end(), [&](const auto& state) {
                return state.faultOwner == a_owner && state.faultType == a_expectedType &&
                    state.faultRevision == a_expectedRevision;
            });
            if (it == _inactive.end()) return false;
            RestoreOverheatIfNeededLocked(*it);
            if (!HasState(*it)) _inactive.erase(it);
            return true;
        }
        if (_state.faultOwner != a_owner ||
            _state.faultType != a_expectedType ||
            _state.faultRevision != a_expectedRevision) {
            return false;
        }

        RestoreOverheatIfNeededLocked(_state);
        PublishTransitionLocked(__func__);
        return true;
    }

    bool WeaponFaultController::ClearCurrentFault()
    {
        std::lock_guard lock(_mutex);
        if (!_state.currentWeapon.IsValid() || _state.faultOwner != _state.currentWeapon) return false;
        if (_state.faultType == FaultType::None || _state.faultType == FaultType::Overheat) return false;

        RestoreOverheatIfNeededLocked(_state);
        PublishTransitionLocked(__func__);
        return true;
    }

    WeaponFaultSnapshot WeaponFaultController::ResetHeatForWeapon(WeaponInstanceIdentity a_owner)
    {
        std::lock_guard lock(_mutex);
        auto reset = [&](WeaponFaultSnapshot& state) {
            state.weaponHeat = 0.0f;
            state.lastShot = {};
            if (state.faultType == FaultType::Overheat) RestoreOverheatIfNeededLocked(state);
        };
        if (_state.currentWeapon == a_owner) {
            reset(_state);
        } else if (a_owner.IsValid()) {
            const auto it = std::find_if(_inactive.begin(), _inactive.end(),
                [&](const auto& state) { return state.currentWeapon == a_owner; });
            if (it != _inactive.end()) {
                reset(*it);
                if (!HasState(*it)) _inactive.erase(it);
            }
        }
        PublishTransitionLocked(__func__);
        return MakeVisibleSnapshot(_state);
    }

    void WeaponFaultController::SetHeatLocked(WeaponFaultSnapshot& state, float heat, float threshold)
    {
        state.weaponHeat = std::clamp(heat, 0.0f, 1.0f);
        if (state.weaponHeat == 0.0f) state.lastShot = {};
        if (state.faultType == FaultType::Overheat && state.weaponHeat <= std::clamp(threshold, 0.0f, 1.0f)) {
            state.faultOwner = {};
            state.faultType = FaultType::None;
            state.faultRevision = 0;
        } else if (state.faultType == FaultType::None && state.weaponHeat >= 1.0f) {
            RestoreOverheatIfNeededLocked(state);
        }
    }

    WeaponFaultSnapshot WeaponFaultController::ApplyHeat(WeaponInstanceIdentity a_owner, float a_heat, float a_recoveryThreshold)
    {
        std::lock_guard lock(_mutex);
        if (a_owner.IsValid() && _state.currentWeapon == a_owner)
            SetHeatLocked(_state, a_heat, a_recoveryThreshold);
        PublishTransitionLocked(__func__);
        return MakeVisibleSnapshot(_state);
    }

    void WeaponFaultController::CoolLocked(WeaponFaultSnapshot& state, float elapsed, const HeatParameters& params,
        float threshold, HeatClock::time_point now)
    {
        if (state.weaponHeat <= 0.0f) return;
        // A tick can straddle the end of the delay. Only charge the portion after it.
        if (state.lastShot != HeatClock::time_point{}) {
            const float idle = std::chrono::duration<float>(now - state.lastShot).count();
            elapsed = std::min(elapsed, idle - params.cooldownDelay);
        }
        if (elapsed > 0.0f)
            SetHeatLocked(state, state.weaponHeat - elapsed * params.cooldownRate, threshold);
    }

    WeaponFaultSnapshot WeaponFaultController::CoolActive(WeaponInstanceIdentity owner, float elapsed,
        const HeatParameters& params, float threshold, HeatClock::time_point now)
    {
        std::lock_guard lock(_mutex);
        if (owner.IsValid() && _state.currentWeapon == owner)
            CoolLocked(_state, elapsed, params, threshold, now);
        PublishTransitionLocked(__func__);
        return MakeVisibleSnapshot(_state);
    }

    void WeaponFaultController::AdvanceEnergyLocked(WeaponFaultSnapshot& state, float elapsed)
    {
        if (state.faultType != FaultType::EnergySystemFault) return;
        state.energyFaultRemaining = std::max(0.0f, state.energyFaultRemaining - elapsed);
        if (state.energyFaultRemaining <= 0.0f) RestoreOverheatIfNeededLocked(state);
    }

    WeaponFaultSnapshot WeaponFaultController::TickEnergyFault(float a_deltaSeconds,
        const WeaponHeatConfig& config, float recoveryThreshold, HeatClock::time_point now)
    {
        std::lock_guard lock(_mutex);
        const float elapsed = std::max(0.0f, a_deltaSeconds);
        AdvanceEnergyLocked(_state, elapsed);
        for (auto it = _inactive.begin(); it != _inactive.end();) {
            const auto oldFault = it->faultType;
            const bool hadHeat = it->weaponHeat > 0.0f;
            if (hadHeat) CoolLocked(*it, elapsed, config.For(it->currentWeapon.weaponFormID), recoveryThreshold, now);
            AdvanceEnergyLocked(*it, elapsed);
            if (oldFault != it->faultType || (hadHeat && it->weaponHeat == 0.0f))
                Trace("background", *it);
            if (!HasState(*it)) it = _inactive.erase(it);
            else ++it;
        }
        PublishTransitionLocked(__func__);
        return MakeVisibleSnapshot(_state);
    }
}
