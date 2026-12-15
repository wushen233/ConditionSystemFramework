#pragma once
#include <fusionhud/Abi.h>
#include <cstdint>
#include <string_view>
#include <span>

namespace RE { class Actor; }

namespace ConditionSystem::VendorRepair {
    int ServiceSkill(RE::Actor* actor);
    void Register(const FUSIONHUD_Api& host);
    void Hint(void*, const void* reference, FUSIONHUD_RolloverHintSink* sink);
    bool Action(std::uint64_t revision, std::string_view action);
    bool UsesJumpKey();
    const char* ServiceLabel(void*, const void* vendor);
    void OpenService(void*, const void* vendor);
    void Pay(void*, std::uint64_t revision, const std::uint32_t* rows, std::uint32_t count);
    void AdvanceSwitch();
    void Reset();
}
