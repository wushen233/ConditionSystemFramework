#include "pch.h"
#include "ConditionCore.h"
#include "ConditionUI.h"
#include "UnjamLifecycle.h"

#include <chrono>
#include <mutex>
#include <optional>

namespace ConditionSystem
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        struct FullUnjamOperation
        {
            WeaponInstanceIdentity owner;
            FaultType type;
            std::uint64_t revision;
            UnjamTimer timer;
            Clock::time_point last;
            unsigned ticks{};
            float maxGap{};
            std::uint32_t hand{};
        };

        std::mutex unjamMutex;
        std::optional<FullUnjamOperation> operation;

        void EndLocked(const char* reason, bool cleared)
        {
            if (operation && g_mcmSettings.enableLogging.load()) {
                const auto& op = *operation;
                REX::INFO("[CSF][Unjam] R57b action={} form={:08X} rev={} elapsed={:.3f} duration={:.3f} ticks={} maxGapMs={:.2f}",
                    reason, op.owner.weaponFormID, op.revision, op.timer.elapsed, op.timer.duration, op.ticks, op.maxGap * 1000);
            }
            operation.reset();
            ConditionUI::ShowUnjammingUI(false);
            g_unjamProgress.store(cleared ? 1.0f : 0.0f);
            g_isUnjamming.store(false);
        }
    }

    void CancelFullUnjam()
    {
        std::lock_guard lock(unjamMutex);
        EndLocked("session_reset", false);
    }

    void TriggerFullUnjam(RE::Actor* actor, std::uint32_t hand)
    {
        if (!actor || actor != RE::PlayerCharacter::GetSingleton()) return;
        FaultType type;
        {
            std::lock_guard lock(unjamMutex);
            if (operation || !g_isGameRunning.load()) return;
            const auto fault = g_weaponFaultController.SnapshotFor(GetEquippedWeaponInstanceIdentity(hand));
            if (!fault.IsWeaponJammed() && !fault.IsEnergyFault()) return;
            type = fault.faultType;
            const float duration = UnjamDuration(g_mcmSettings.fullUnjamDuration.load());
            operation.emplace(FullUnjamOperation{fault.faultOwner, type, fault.faultRevision, {duration}, Clock::now()});
            operation->hand = hand;
            g_unjamProgress.store(0.0f);
            g_isUnjamming.store(true);
            ConditionUI::ShowUnjammingUI(true);
            if (g_mcmSettings.enableLogging.load())
                REX::INFO("[CSF][Unjam] R57b action=start form={:08X} rev={} duration={:.3f}",
                    fault.faultOwner.weaponFormID, fault.faultRevision, duration);
        }
        RE::SendHUDMessage::ShowHUDMessage(
            type == FaultType::EnergySystemFault ? "$CSF_EnergyUnjamming" : "$CSF_Unjamming",
            "WPNPistol10mmFireDry", true, true);
    }

    void UpdateFullUnjam(bool paused)
    {
        if (!g_isUnjamming.load()) return;
        std::unique_lock lock(unjamMutex);
        if (!operation) return;
        auto& op = *operation;
        if (!g_isGameRunning.load()) return EndLocked("session_reset", false);
        const auto now = Clock::now();
        const float delta = std::chrono::duration<float>(now - op.last).count();
        op.last = now;
        if (paused) {
            ConditionUI::ShowUnjammingUI(false);
            return;
        }
        if (GetEquippedWeaponInstanceIdentity(op.hand) != op.owner) return EndLocked("switch", false);
        const auto fault = g_weaponFaultController.SnapshotFor(op.owner);
        if (fault.faultOwner != op.owner || fault.faultType != op.type || fault.faultRevision != op.revision)
            return EndLocked("fault_changed", false);

        ++op.ticks;
        op.maxGap = std::max(op.maxGap, delta);
        ConditionUI::ShowUnjammingUI(true);
        const float progress = op.timer.Advance(delta, false);
        g_unjamProgress.store(progress);
        if (progress < 1.0f) return;
        const auto type = op.type;
        const bool cleared = g_weaponFaultController.ClearFaultIfMatches(op.owner, type, op.revision, op.hand == 1);
        EndLocked(cleared ? "complete" : "fault_changed", cleared);
        lock.unlock();
        if (cleared)
            RE::SendHUDMessage::ShowHUDMessage(
                type == FaultType::EnergySystemFault ? "$CSF_EnergyUnjamSuccess" : "$CSF_UnjamSuccess",
                nullptr, true, true);
    }
}
