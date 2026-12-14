#pragma once

#include <cstddef>
#include <cstdint>

namespace ConditionSystem::LegacyCondition
{
    struct Evidence
    {
        bool normalized{};
        bool legacy{};
        bool invalid{};
        bool resetThisLoad{};

        void ObserveCache(std::uint32_t version, std::size_t length, std::size_t count)
        {
            constexpr auto header = sizeof(std::size_t);
            constexpr auto entry = sizeof(std::uint32_t) + sizeof(std::uint16_t);
            if (legacy || version != 1 || length < header || (length - header) % entry ||
                (length - header) / entry != count) invalid = true;
            legacy = true;
        }

        bool ShouldReset() const { return legacy && !invalid && !normalized; }
    };

    struct InventoryCounts
    {
        std::uint64_t total{}, original{}, target{}, stacks{};
        bool sourcePresent{};
        bool complete{};
    };

    inline bool VerifiedMerge(const InventoryCounts& before, const InventoryCounts& after, std::uint32_t count)
    {
        return count && before.complete && after.complete && before.sourcePresent && !after.sourcePresent &&
            before.target && before.total == after.total && before.stacks == after.stacks + 1 &&
            before.original == after.original + count && after.target == before.target + count;
    }

    inline bool Consume(Evidence& evidence)
    {
        if (!evidence.ShouldReset()) return false;
        evidence.normalized = true;
        evidence.resetThisLoad = true;
        return true;
    }
}
