#pragma once
#include <RE/Fallout.h>
namespace fusionframework::condition { struct EquipmentSelection; }
namespace ConditionSystem::ScriptEvents
{
    void RegisterProbe(RE::BSScript::IVirtualMachine* vm);
    void Reset();
    void Advance();
    void Changed(RE::Actor* actor, RE::TESBoundObject* item, RE::BGSInventoryItem::Stack* stack,
                 float before, float after, const char* source, bool repair);
    void Observe(const fusionframework::condition::EquipmentSelection& selected, float before, float expected);
    void Menu(const char* source, bool opened);
}
