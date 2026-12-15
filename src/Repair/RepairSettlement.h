#pragma once
#include <fusionframework/Condition.h>

namespace ConditionSystem::Repair
{
    inline std::uint64_t MaterialUnits(RE::Actor& actor, RE::TESBoundObject* object)
    {
        if (!actor.inventoryList || !object) return 0;
        RE::BSAutoReadLock lock{actor.inventoryList->rwLock};
        std::uint64_t count{};
        for (const auto& item : actor.inventoryList->data) {
            if (item.object != object) continue;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get())
                count += stack->count;
        }
        return count;
    }

    inline bool VerifyRemoval(RE::Actor& actor, RE::TESBoundObject* material, std::uint64_t before,
        const fusionframework::condition::WriteResult& written, float original, float applied, bool attempted)
    {
        const auto after = MaterialUnits(actor, material);
        if (attempted && actor.inventoryList && before && after == before - 1) return true;

        // A merge can destroy the receipt. Never guess which identical item should be reverted.
        const auto& receipt = written.selected;
        bool reverted = false;
        if (before == after && receipt && receipt->count == 1 && receipt->health == applied &&
            fusionframework::condition::SelectionIsCurrent(*receipt)) {
            reverted = fusionframework::condition::WriteCondition(*receipt, original).applied;
        }
        REX::ERROR("[CSF][Settlement] material={:08X} before={} after={} attempted={} reverted={}",
            material->GetFormID(), before, after, attempted, reverted);
        return false;
    }
}
