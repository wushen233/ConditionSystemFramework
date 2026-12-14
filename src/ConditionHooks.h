#pragma once

#include <F4SE/Interfaces.h>

// 前置声明，防止编译找不到类型
namespace RE { class TESBoundObject; class ExtraDataList; class Actor; class TESObjectWEAP; }

namespace ConditionSystem::Hooks
{
    bool InstallAll();
    void RegisterValueModifier();
    std::int32_t UndamagedValue(RE::TESBoundObject* object, RE::ExtraDataList& extra);
    void RegisterFusionDamageModifiers();
    bool InstallSingletons();
}
