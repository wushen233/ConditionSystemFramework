#pragma once

struct FUSIONHUD_Api;
struct FUSIONHUD_PipboyTabSink;

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <variant>
#include <shared_mutex>
#include <F4SE/Interfaces.h>

namespace RE {
    class Actor;
    class TESBoundObject;
    namespace BSScript { class IVirtualMachine; }
}
namespace Scaleform::GFx { class Movie; }

namespace ConditionSystem { struct RepairKitProfile; }

namespace ConditionSystem::Repair
{
    // =========================================================================
    // 模块 1：修理包数据结构 (从 ProfileManager.h 引用)
    // =========================================================================
    
    struct RepairAmountData {
        float value;
        bool isFlatPoints;
    };


    // =========================================================================
    // 模块 2：修理包配置加载与解析
    // =========================================================================
    
    void LoadRepairKitProfiles();
    ConditionSystem::RepairKitProfile GetRepairKitProfile(RE::TESBoundObject* a_kit);
    RepairAmountData CalculateRepairAmount(const ConditionSystem::RepairKitProfile& a_profile);
    bool ApplyRepairKitProfile(RE::Actor* a_actor, const ConditionSystem::RepairKitProfile& a_profile);


    // =========================================================================
    // 模块 3：核心修理应用逻辑
    // =========================================================================
    
    bool SmartCascadeArmorRepair(RE::Actor* a_actor, RepairAmountData a_amount, float a_materialLimit);
    bool RepairEquippedWeaponLogic(RE::Actor* a_actor, RepairAmountData a_amount, float a_materialLimit);


    // =========================================================================
    // 模块 4：内存锁定与安全销毁 (防止引擎 GC 误删)
    // =========================================================================
    
    void ProcessPendingDeletions();
    void ResetRuntimeState();


    // =========================================================================
    // 模块 5：Pipboy 界面交互与 Jury Rigging (同类互修)
    // =========================================================================
    
    uint32_t GetHudColor();

    void OpenEquippedRepair(const FUSIONHUD_Api& host);
    void OpenFusionJuryRigging(const FUSIONHUD_Api& host, RE::TESBoundObject* object,
        const RE::ExtraDataList* extra, std::uint32_t stackIndex);
    void JuryPage(void*, const char*, std::uint32_t, FUSIONHUD_PipboyTabSink*);
    void JuryInput(void*, const char*, const char*, std::uint32_t);
    void CloseJuryPage();
    void FusionJuryRiggingAction(std::uint64_t revision, std::string_view action, std::uint32_t row);
    

    // =========================================================================
    // 模块 6：事件拦截与 Papyrus 脚本桥接
    // =========================================================================
    
    void RegisterEquipEventSink();
    
    bool Papyrus_IsConditionManaged(std::monostate, RE::TESBoundObject* a_item);
    float Papyrus_GetEquippedWeaponConditionPct(std::monostate, RE::Actor* a_actor);
    bool Papyrus_SetEquippedWeaponConditionPct(std::monostate, RE::Actor* a_actor, float a_percent);
    bool Papyrus_ModEquippedWeaponConditionPct(std::monostate, RE::Actor* a_actor, float a_deltaPercent);
    float Papyrus_GetEquippedArmorConditionPct(std::monostate, RE::Actor* a_actor);
    bool Papyrus_CanJuryRig(std::monostate, RE::TESBoundObject* a_target, RE::TESBoundObject* a_material);
    void MarkProfilesReady();
    bool RegisterPapyrusFunctions(RE::BSScript::IVirtualMachine* a_vm);
}
