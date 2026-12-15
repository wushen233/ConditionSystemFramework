#include "pch.h"
#include "ConditionMath.h"
#include "Repair/VendorRepair.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <Windows.h>

#include <string>
#include <vector>
#include <thread>
#include <chrono>
#include <atomic>
#include <algorithm>

#include "ConditionHooks.h"
#include <RE/B/BGSInventoryItemUtils.h>
#include "ConditionCore.h"
#include "ConditionUI.h"
#include "Repair/RepairSystem.h"
#include "ConditionWorkbench.h"

#include "RE/B/BGSInventoryItem.h"
#include "RE/P/PipboyInventoryData.h"
#include "RE/P/PipboyObject.h"
#include "RE/P/PipboyPrimitiveValue.h"

#include <MinHook.h>
#include <fusionframework/Items.h>
#include <fusionframework/Damage.h>
#include <fusionframework/Condition.h>
#include <limits>

namespace ConditionSystem::Repair {
    void ProcessPendingDeletions();
}

namespace ConditionSystem::Hooks
{
    using namespace RE;

    namespace {
        std::array<std::atomic<std::int64_t>, 6> s_damageCallbackLogTimes{};

        bool ShouldLogDamageCallback(std::size_t a_callback)
        {
            const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            auto previous = s_damageCallbackLogTimes[a_callback].load(std::memory_order_relaxed);
            while (now - previous >= 500) {
                if (s_damageCallbackLogTimes[a_callback].compare_exchange_weak(
                    previous, now, std::memory_order_relaxed)) return true;
            }
            return false;
        }

        bool IsManagedWeaponCached(RE::TESObjectWEAP* a_weapon)
        {
            static std::atomic<RE::TESObjectWEAP*> s_cachedWeapon{ nullptr };
            static std::atomic<bool> s_cachedManaged{ false };

            if (s_cachedWeapon.load(std::memory_order_acquire) == a_weapon) {
                return s_cachedManaged.load(std::memory_order_acquire);
            }

            const bool managed = ConditionSystem::GetItemFlagsRaw(a_weapon).enableDurabilitySystem;
            s_cachedManaged.store(managed, std::memory_order_release);
            s_cachedWeapon.store(a_weapon, std::memory_order_release);
            return managed;
        }
    }

    using EventFunc_t = void(*)(RE::BSInputEventReceiver*, const RE::InputEvent*);
    static EventFunc_t _PerformInputProcessing_Original = nullptr;

    // =========================================================================
    // EquipObject 钩子：拦截非辅助品类型的修理工具
    // 当点击杂项/垃圾等不可装备的物品时，直接触发修理逻辑，
    // 取代原版的 "无法装备" 提示。
    // =========================================================================
    using EquipObjectFunc_t = bool(*)(RE::ActorEquipManager*, RE::Actor*, const RE::BGSObjectInstance&, std::uint32_t, std::uint32_t, const RE::BGSEquipSlot*, bool, bool, bool, bool, bool);
    static EquipObjectFunc_t _EquipObject_Original = nullptr;

    bool EquipObject_Hook(
        RE::ActorEquipManager* a_this,
        RE::Actor* a_actor,
        const RE::BGSObjectInstance& a_object,
        std::uint32_t a_stackID,
        std::uint32_t a_number,
        const RE::BGSEquipSlot* a_slot,
        bool a_queueEquip,
        bool a_forceEquip,
        bool a_playSounds,
        bool a_applyNow,
        bool a_locked)
    {
        // 仅拦截玩家的操作
        if (a_actor && a_object.object) {
            auto player = RE::PlayerCharacter::GetSingleton();
            if (a_actor == player) {
                RE::TESBoundObject* boundObj = a_object.object->As<RE::TESBoundObject>();
                // 跳过辅助品（kALCH），由现有的 ActorEquipManagerEvent 处理
                if (boundObj && !boundObj->Is(RE::ENUM_FORM_ID::kALCH)) {
                    auto profile = ConditionSystem::Repair::GetRepairKitProfile(boundObj);
                    if (profile.isValid) {
                        ConditionSystem::Repair::RepairAmountData amount = ConditionSystem::Repair::CalculateRepairAmount(profile);
                        bool didRepair = false;

                        if (profile.canRepairWeapon)
                            didRepair |= ConditionSystem::Repair::RepairEquippedWeaponLogic(player, amount, profile.maxConditionLimit);
                        if (profile.canRepairArmor)
                            didRepair |= ConditionSystem::Repair::SmartCascadeArmorRepair(player, amount, profile.maxConditionLimit);

                        if (didRepair) {
                            RE::SendHUDMessage::ShowHUDMessage("$CSF_ToolRepairDone", "UIPipBoySDCardEquip", true, true);
                            // 非辅助品不会被引擎自动消耗，手动移除
                            if (auto task = F4SE::GetTaskInterface()) {
                                task->AddTask([player, boundObj]() {
                                    if (player && boundObj) {
                                        RE::TESObjectREFR::RemoveItemData rmData(boundObj, 1);
                                        player->RemoveItem(rmData);
                                    }
                                });
                            }
                        }
                        else {
                            RE::SendHUDMessage::ShowHUDMessage(
                                ConditionSystem::GetGameSettingText("sNoNeedToRepairMessage", "$CSF_ToolRepairNotNeeded"),
                                nullptr,
                                true,
                                true);
                        }

                        return true;  // 跳过原始 EquipObject，阻止 "无法装备" 提示
                    }
                }
            }
        }
        return _EquipObject_Original(a_this, a_actor, a_object, a_stackID, a_number, a_slot, a_queueEquip, a_forceEquip, a_playSounds, a_applyNow, a_locked);
    }

    static RE::BSTSmartPointer<RE::BSInputEnableLayer> g_jamVatsLayer;

    // =========================================================================
    // 现代事件驱动优化：取代老旧高频输入线程里的 ExamineMenu 轮询
    // =========================================================================
    class ExamineMenuSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
    {
    public:
        static ExamineMenuSink* GetSingleton() { static ExamineMenuSink singleton; return &singleton; }

        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
            if (a_event.menuName == "ExamineMenu") {
                ConditionSystem::Workbench::SetExamineMenuOpen(a_event.opening);
                ConditionSystem::Workbench::ClearRuntimeSelection();
                ConditionSystem::Workbench::SetRobotWorkbenchContext(false);
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    // =========================================================================
    // 核心输入顶级拦截（保留卡壳、排障与拔枪状态硬控制）
    // =========================================================================
    static void PerformInputProcessing_Hook(RE::BSInputEventReceiver* a_this, const RE::InputEvent* a_queueHead) {
        ConditionSystem::UpdateEnergyFault();
        ConditionSystem::UpdateWeaponHeat();
        // 1. VATS 限制层动态管理
        if (ConditionSystem::IsCurrentWeaponJammed()) {
            if (!g_jamVatsLayer) {
                auto inputMgr = RE::BSInputEnableManager::GetSingleton();
                if (inputMgr) {
                    inputMgr->AllocateNewLayer(g_jamVatsLayer, "ConditionSystem_JamLayer");
                    if (g_jamVatsLayer) {
                        inputMgr->EnableOtherEvent(g_jamVatsLayer->layerID, RE::OtherInputEvents::OTHER_EVENT_FLAG::kVATS, false, static_cast<RE::UserEvents::SENDER_ID>(1));
                    }
                }
            }
        }
        else if (g_jamVatsLayer) {
            g_jamVatsLayer.reset();
        }

        // 2. Pipboy 渲染消隐计时器评估
        int timer = ConditionSystem::g_pipboyTransitionTimer.load();
        if (timer > 0) {
            ConditionSystem::g_pipboyTransitionTimer.fetch_sub(1);
            if (timer == 15) {
                auto player = RE::PlayerCharacter::GetSingleton();
                if (player && player->currentProcess) {
                    player->currentProcess->SetWeaponBonesCulled(*player, true, RE::WEAPON_CULL_TYPE::kGeneral);
                }
            }
            if (timer == 1) {
                ConditionSystem::g_pipboyTransitionTimer.store(-1);
            }
        }

        // 3. 游戏真实按键控制流
        auto ui = RE::UI::GetSingleton();
        bool inMenu = ui && (ui->GetMenuOpen("Pipboy3DMenu") || ui->GetMenuOpen("PipboyMenu") || ui->GetMenuOpen("PauseMenu"));

        ConditionSystem::UpdateFullUnjam(inMenu || (ui && ui->GameIsPaused()));
        if (!inMenu) {
            if (auto player = RE::PlayerCharacter::GetSingleton()) {
                ConditionSystem::Repair::ProcessPendingDeletions();

                for (auto event = a_queueHead; event; event = event->next) {
                    if (event->eventType == RE::INPUT_EVENT_TYPE::kButton) {
                        auto buttonEvent = const_cast<RE::ButtonEvent*>(static_cast<const RE::ButtonEvent*>(event));
                        if (buttonEvent) {
                            auto userEvent = buttonEvent->strUserEvent;
                            if (userEvent == "Jump" && buttonEvent->device == RE::INPUT_DEVICE::kKeyboard &&
                                buttonEvent->idCode == VK_SPACE && buttonEvent->QJustPressed() &&
                                ConditionSystem::VendorRepair::UsesJumpKey()) {
                                buttonEvent->strUserEvent = RE::BSFixedString{};
                                continue;
                            }

                            // 收枪长按检测
                            if (buttonEvent->value > 0.0f) {
                                if ((userEvent == "ReadyWeapon" || userEvent == "Reload") && buttonEvent->heldDownSecs > 0.4f) {
                                    if (ConditionSystem::g_isWeaponDrawn.load()) {
                                        ConditionSystem::g_isWeaponDrawn.store(false);
                                    }
                                }
                            }

                            // 卡壳阻止 VATS
                            if (userEvent == "VATS" && (ConditionSystem::IsCurrentWeaponJammed() || ConditionSystem::IsCurrentWeaponEnergyFault())) {
                                if (buttonEvent->value > 0.0f && buttonEvent->heldDownSecs == 0.0f) {
                                    RE::SendHUDMessage::ShowHUDMessage(
                                        ConditionSystem::IsCurrentWeaponEnergyFault()
                                            ? "$CSF_EnergyFault"
                                            : "$CSF_VATSJamMessage",
                                        "UIActionDeny", true, true);
                                }
                            }

                            // ✅ 核心修改：排障逻辑 (彻底删除了 weaponIdle，恢复无缝静默拦截)
                            if (userEvent == "PrimaryAttack" && ConditionSystem::IsCurrentWeaponEnergyFault()) {
                                buttonEvent->value = 0.0f;
                                continue;
                            }
                            if (userEvent == "PrimaryAttack" && ConditionSystem::IsCurrentWeaponJammed()) {
                                if (buttonEvent->value > 0.0f && buttonEvent->heldDownSecs == 0.0f && !ConditionSystem::g_isUnjamming.load()) {

                                    if (ConditionSystem::g_mcmSettings.enableLogging.load()) {
                                        REX::INFO("[DEBUG] 触发排障！模式: {}", ConditionSystem::g_mcmSettings.quickUnjam.load() ? "快速" : "完整");
                                    }

                                    if (ConditionSystem::g_mcmSettings.quickUnjam.load()) {
                                        // 快速排障逻辑
                                        const bool energyFault = ConditionSystem::IsCurrentWeaponEnergyFault();
                                        ConditionSystem::ClearCurrentWeaponFault();
                                        ConditionSystem::ConditionUI::ShowUnjammingUI(false);
                                        RE::SendHUDMessage::ShowHUDMessage(
                                            energyFault ? "$CSF_EnergyUnjamSuccess" : "$CSF_QuickUnjamSuccess",
                                            "WPNPistol10mmFireDry", true, true);
                                    }
                                    else {
                                        // 完整排障逻辑 (调用外部统一接口)
                                        if (ConditionSystem::g_mcmSettings.enableLogging.load()) {
                                            REX::INFO("[DEBUG] 执行开火键手动完整排障流程...");
                                        }
                                        ConditionSystem::TriggerFullUnjam(static_cast<RE::Actor*>(player));
                                    }
                                }
                                // 💡 就是这行代码：静默吞掉开火信号！不会有任何动画抽搐，枪就是开不了火！
                                buttonEvent->value = 0.0f;
                            }
                        }
                    }
                }
            }
        }

        if (_PerformInputProcessing_Original) {
            _PerformInputProcessing_Original(a_this, a_queueHead);
        }
    }


    // =========================================================================
    // Adjust Pip-Boy value display and Fallout 76-style over-repair pricing.
    // =========================================================================
    // This utility receives the concrete ExtraDataList, unlike the item wrapper
    // whose callers can omit the stack index in Pip-Boy paths.
    static thread_local const RE::ExtraDataList* quoteExtra{};

    std::int32_t UndamagedValue(RE::TESBoundObject* object, RE::ExtraDataList& extra)
    {
        struct Scope {
            const RE::ExtraDataList* previous;
            ~Scope() { quoteExtra = previous; }
        } scope{ std::exchange(quoteExtra, &extra) };
        return RE::BGSInventoryItemUtils::GetInventoryValue(object, extra);
    }

    static std::int32_t AdjustInventoryValue(RE::TESBoundObject* a_object, const RE::ExtraDataList* a_extra,
        std::int32_t originalValue, fusionframework::items::BaseValue) {
        if (!a_object || !a_extra || a_extra == quoteExtra) return originalValue;

        bool isWeapon = a_object->Is(RE::ENUM_FORM_ID::kWEAP);
        bool isArmor = a_object->Is(RE::ENUM_FORM_ID::kARMO);
        if (!ConditionSystem::GetItemFlags(a_object).enableDurabilitySystem) return originalValue;

        bool valueAffected =
            (isWeapon && ConditionSystem::g_mcmSettings.enableWeaponCondition.load() &&
                ConditionSystem::g_mcmSettings.weaponConditionAffectsValue.load()) ||
            (isArmor && ConditionSystem::g_mcmSettings.enableArmorCondition.load() &&
                ConditionSystem::g_mcmSettings.armorConditionAffectsValue.load());

        if (valueAffected) {
            float durability = ConditionSystem::GetExtraDataDurabilityPercent(a_object, a_extra);

            if (std::isfinite(durability) && durability != 1.0f) {
                const auto result = ConditionSystem::Math::ConditionValue(originalValue, durability);
                if (ConditionSystem::g_mcmSettings.enableLogging.load() && ShouldLogDamageCallback(5))
                    REX::INFO("[CSF][ConditionValue] R55 item={:08X} condition={:.7f} base={} factor={:.7f} result={}",
                        a_object->GetFormID(), durability, originalValue, ConditionSystem::Math::ConditionValueMultiplier(durability), result);
                return result;
            }
        }
        return originalValue;
    }

    static bool UsesWeaponCondition(RE::TESObjectWEAP* weapon)
    {
        if (!weapon || !g_mcmSettings.enableWeaponCondition.load() ||
            !g_mcmSettings.weaponConditionAffectsDamage.load() || !GetItemFlags(weapon).enableDurabilitySystem) return false;
        const auto type = weapon->weaponData.type.get();
        return type != RE::WEAPON_TYPE::kGrenade && type != RE::WEAPON_TYPE::kMine;
    }

    float PreviewConditionFactor(RE::TESBoundObject* object, float condition)
    {
        return object && UsesWeaponCondition(object->As<RE::TESObjectWEAP>()) ?
            GetWeaponDamageMultiplier(condition) : 1.0f;
    }

    extern "C" __declspec(dllexport) float CSF_CardConditionFactorV1(RE::TESBoundObject* object, RE::ExtraDataList* extra) noexcept
    {
        try {
            if (!object || !UsesWeaponCondition(object->As<RE::TESObjectWEAP>())) return 1.f;
            float condition = 1.f;
            if (extra) {
                RE::BSAutoReadLock lock{extra->extraRWLock};
                condition = GetExtraDataDurabilityPercent(object, extra);
            }
            return GetWeaponDamageMultiplier(condition);
        } catch (...) {
            return 1.f;
        }
    }

    float PreviewSkillFactor(RE::TESBoundObject* object, RE::ExtraDataList* extra, bool equipped)
    {
        using Factor = float (*)(RE::TESBoundObject*, RE::ExtraDataList*, std::uint32_t) noexcept;
        static const auto factor = []() -> Factor {
            auto module = GetModuleHandleW(L"WeaponRequirementsFramework.dll");
            return module ? reinterpret_cast<Factor>(GetProcAddress(module, "WRF_CardSkillFactorV1")) : nullptr;
        }();
        return factor ? factor(object, extra, equipped ? 1u : 0u) : 1.f;
    }

    static float FusionWeaponDamageFactor(const RE::HitData& hit, RE::Actor* aggressor, bool typed)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || aggressor != player || !player->currentProcess) return 1.0f;
        auto* weapon = hit.weapon.object ? hit.weapon.object->As<RE::TESObjectWEAP>() : nullptr;
        if (!UsesWeaponCondition(weapon)) return 1.0f;

        const auto selected = fusionframework::condition::SelectEquippedWeapon(
            *player, hit.weapon, hit.equipIndex.index);
        if (!selected) return 1.0f;
        // Read this hand's exact stack using Fusion Framework's normalized condition scale.
        float condition = 1.0f;
        if (selected->stack && selected->stack->extra) {
            auto* extra = selected->stack->extra.get();
            RE::BSAutoReadLock lock{ extra->extraRWLock };
            condition = ConditionSystem::GetExtraDataDurabilityPercent(selected->object, extra);
        }
        const float factor = ConditionSystem::GetWeaponDamageMultiplier(condition);
        const auto& settings = ConditionSystem::g_mcmSettings;
        if (settings.enableLogging.load() && ShouldLogDamageCallback(typed ? 4 : 3))
            REX::INFO("[CSF][Degradation] R55 channel={} weapon={:08X} mode={} condition={:.7f} threshold={:.5f} linearMin={:.5f} overRepair={} factor={:.7f}",
                typed ? "typed" : "physical", weapon->GetFormID(), settings.degradationMode.load() == 1 ? "76" : "NV",
                condition, settings.penaltyThreshold.load(), settings.linearMinMult.load(), condition > 1.0f, factor);
        return std::isfinite(factor) && factor >= 0.0f ? factor : 1.0f;
    }

    static float FusionPhysicalDamage(const RE::HitData& hit)
    {
        auto aggressor = hit.aggressor.get();
        auto target = hit.target.get();
        const float weaponFactor = FusionWeaponDamageFactor(hit, aggressor.get(), false);
        const float result = weaponFactor;
        if (ConditionSystem::g_mcmSettings.enableLogging.load() && ShouldLogDamageCallback(0)) {
            REX::INFO("[CSF][DamageCallbackTest] type=physical target={:08X} targetIsPlayer={} limb={} damage={:.3f} weaponFactor={:.5f} armorAdjustmentStage=HealthHit result={:.5f}",
                target ? target->GetFormID() : 0, target && target.get() == RE::PlayerCharacter::GetSingleton(),
                static_cast<int>(hit.damageLimb.get()), hit.physicalDamage, weaponFactor,
                result);
        }
        return result;
    }

    static float FusionTypedDamage(const RE::HitData& hit, const RE::BGSDamageType& type, std::uint32_t value,
        RE::Actor* aggressor)
    {
        auto target = hit.target.get();
        const float weaponFactor = hit.flags.any(RE::HitData::Flag::kExplosion) ? 1.0f :
            FusionWeaponDamageFactor(hit, aggressor, true);
        const float result = weaponFactor;
        if (ConditionSystem::g_mcmSettings.enableLogging.load() && ShouldLogDamageCallback(1)) {
            REX::INFO("[CSF][DamageCallbackTest] type=typed target={:08X} targetIsPlayer={} limb={} damage={:.3f} weaponFactor={:.5f} resistanceKnown={} armorAdjustmentStage=HealthHit result={:.5f}",
                target ? target->GetFormID() : 0, target && target.get() == RE::PlayerCharacter::GetSingleton(),
                static_cast<int>(hit.damageLimb.get()), static_cast<float>(value), weaponFactor,
                type.data.resistance != nullptr, result);
        }
        return result;
    }

    static std::atomic<bool> healthWearActive{};

    static float FusionHealthDiagnostic(const fusionframework::damage::HealthHit& hit) noexcept
    {
        const float amountAfterArmorCondition = ConditionSystem::ProcessPlayerArmorHit(hit);
        if (!ConditionSystem::g_mcmSettings.enableLogging.load()) return amountAfterArmorCondition;
        if (amountAfterArmorCondition != hit.amount && &hit.target == RE::PlayerCharacter::GetSingleton()) {
            static std::atomic_flag traceStarted{};
            if (!traceStarted.test_and_set(std::memory_order_relaxed)) {
                fusionframework::damage::EnablePlayerHealthTrace();
                REX::INFO("[CSF] Player HP trace enabled in FusionFramework.log (64 modified hits per session).");
            }
        }
        if (ShouldLogDamageCallback(2)) {
            const auto* source = hit.source;
            REX::INFO("[CSF][HealthHitTest] target={:08X} targetIsPlayer={} limb={} flags={:08X} amountBefore={:.5f} amountAfter={:.5f} weapon={:08X} totalDamage={:.5f} hitHealthDamage={:.5f} physicalDamage={:.5f} targetedLimbDamage={:.5f} resistedPhysical={:.5f} resistedTyped={:.5f} typedCount={}",
                hit.target.GetFormID(), &hit.target == RE::PlayerCharacter::GetSingleton(), hit.limb,
                hit.flags, hit.amount, amountAfterArmorCondition, hit.weapon ? hit.weapon->GetFormID() : 0,
                source ? source->totalDamage : 0.0f, source ? source->healthDamage : 0.0f,
                source ? source->physicalDamage : 0.0f, source ? source->targetedLimbDamage : 0.0f,
                source ? source->resistedPhysicalDamage : 0.0f, source ? source->resistedTypedDamage : 0.0f,
                source && source->damageTypes ? source->damageTypes->size() : 0);
            if (source && source->damageTypes) {
                for (const auto& damageType : *source->damageTypes) {
                    if (damageType.first)
                        REX::INFO("[CSF][HealthHitTest][Type] form={:08X} amount={:.5f}",
                            damageType.first->GetFormID(), damageType.second.f);
                }
            }
        }
        return amountAfterArmorCondition;
    }

    void RegisterFusionDamageModifiers()
    {
        static const bool physical = fusionframework::damage::AddHitModifier(100, FusionPhysicalDamage);
        static const bool typed = fusionframework::damage::AddTypedModifier(100, FusionTypedDamage);
        static const bool health = fusionframework::damage::AddHealthModifier(100, FusionHealthDiagnostic);
        healthWearActive.store(health, std::memory_order_release);
        REX::INFO("[CSF][Wear] R48 provider={}", health ? "HealthHit" : "TESHitEvent");
        if (physical && typed && health) {
            REX::INFO("[CSF] Fusion Framework damage modifiers registered (physical=true, typed=true, health=true).");
        } else {
            REX::WARN("[CSF] Fusion Framework damage modifier registration failed (physical={}, typed={}, health={}).", physical, typed, health);
        }
    }

    // =========================================================================
    // 安装与初始化
    // =========================================================================
    bool InstallAll() {
        // 初始化 MinHook，允许 ALREADY_INITIALIZED 状态
        const auto initStatus = MH_Initialize();
        if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
            REX::ERROR("MinHook 初始化失败: {}", static_cast<int>(initStatus));
            return false;
        }

        // 挂钩 EquipObject：让杂项/垃圾类型的修理工具也能被点击使用
        REL::Relocation<std::uintptr_t> equipObjAddr{ RE::ID::ActorEquipManager::EquipObject };
        const auto equipHookStatus = MH_CreateHook((void*)equipObjAddr.address(), (void*)&EquipObject_Hook, (void**)&_EquipObject_Original);
        if (equipHookStatus != MH_OK) {
            REX::ERROR("CSF repair kit equip hook could not be created: {}", static_cast<int>(equipHookStatus));
            return false;
        }

        const auto status = MH_EnableHook((void*)equipObjAddr.address());
        if (status != MH_OK) {
            REX::ERROR("CSF repair kit equip hook could not be enabled: {}", static_cast<int>(status));
            MH_RemoveHook((void*)equipObjAddr.address());
            return false;
        }
        return true;
    }

    void RegisterValueModifier() {
        static const bool registered = fusionframework::items::AddValueModifier(0, AdjustInventoryValue);
        if (!registered) {
            REX::WARN("[CSF] Fusion Framework value modifier unavailable.");
        }
    }

    bool InstallSingletons() {
        bool inputHookInstalled = false;

        // 1. 输入 Hook (索引 0，没问题)
        auto pc = RE::PlayerControls::GetSingleton();
        if (pc) {
            auto receiver = (RE::BSInputEventReceiver*)pc;
            auto vtable = *reinterpret_cast<uintptr_t**>(receiver);
            DWORD oldProtect = 0;
            if (!VirtualProtect(&vtable[0], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
                REX::ERROR("VirtualProtect failed before installing the input hook ({}).", GetLastError());
            } else {
                _PerformInputProcessing_Original = reinterpret_cast<EventFunc_t>(vtable[0]);
                vtable[0] = reinterpret_cast<uintptr_t>(PerformInputProcessing_Hook);
                DWORD ignoredProtect = 0;
                if (!VirtualProtect(&vtable[0], sizeof(void*), oldProtect, &ignoredProtect)) {
                    REX::ERROR("VirtualProtect failed while restoring input-hook protection ({}).", GetLastError());
                    DWORD rollbackProtect = 0;
                    if (VirtualProtect(&vtable[0], sizeof(void*), PAGE_EXECUTE_READWRITE, &rollbackProtect)) {
                        vtable[0] = reinterpret_cast<uintptr_t>(_PerformInputProcessing_Original);
                        DWORD ignoredRollbackProtect = 0;
                        if (!VirtualProtect(&vtable[0], sizeof(void*), oldProtect, &ignoredRollbackProtect)) {
                            REX::CRITICAL("Input hook rollback restored the vtable entry but failed to restore page protection ({}).", GetLastError());
                        }
                    } else {
                        REX::CRITICAL("Input hook rollback could not access the vtable page ({}); hook may remain active.", GetLastError());
                    }
                    _PerformInputProcessing_Original = nullptr;
                }
                else {
                    inputHookInstalled = true;
                }
            }
        } else {
            REX::WARN("PlayerControls was unavailable; CSF input interception is disabled for this session.");
        }

        auto ui = RE::UI::GetSingleton();
        if (ui) {
            ui->GetEventSource<RE::MenuOpenCloseEvent>()->RegisterSink(ExamineMenuSink::GetSingleton());
        }
        return inputHookInstalled;
    }
}

bool ConditionSystem::IsFrameworkArmorWearRegistered()
{
    return Hooks::healthWearActive.load(std::memory_order_acquire);
}
