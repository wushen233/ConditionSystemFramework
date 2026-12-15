#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace ConditionSystem::Workbench
{
    struct Preview {
        struct Line { std::string name; std::uint32_t need, have; bool tagged; };
        std::vector<Line> lines;
        int tools{};
        bool available{}, missing{}, untag{};
    };
    const Preview& RepairPreview(std::uintptr_t object, std::uintptr_t extra, float condition, bool bench);
    void QueueEntry(std::uint32_t id);
    void ConsumeEntry(std::uint32_t id);
    bool RepairMode();
    void ToggleMode();
}
