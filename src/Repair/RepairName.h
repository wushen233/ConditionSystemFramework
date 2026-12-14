#pragma once
#include <RE/B/BGSInventoryItem.h>
#include <string>

namespace ConditionSystem::Repair
{
    std::string GetSafeName(RE::TESBoundObject* object, RE::BGSInventoryItem::Stack* stack);
}
