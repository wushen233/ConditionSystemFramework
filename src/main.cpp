#include "pch.h"
#include "BarrelHeat.h"
#include "ConditionCore.h"
#include "ConditionUI.h"
#include "FusionSettings.h"
#include "ConditionHooks.h"
#include "FusionHudCondition.h"
#include <fusionframework/Require.h>
#include "Repair/RepairSystem.h"   
#include "ConditionWorkbench.h"
#include "ProfileManager.h" 
#include "Translation.h" 
#include "DurabilityAPI.h" 
#include "AnimationAPI.h"
#include "OARIntegration.h"
#include <fstream>
#include <string_view>
#include <nlohmann/json.hpp>

void OnGameExit() { ConditionSystem::g_isGameRunning.store(false); }

static bool g_hooksInstalled = false;
// GameDataReady is the normal safe point for resolving FormID lists. Some
// startup paths may omit it, so GameLoaded remains a fallback, but never
// reload the same classification graph twice during one game process.
static bool g_profilesLoadedAtGameDataReady = false;


static const char* F4SEMessageName(std::uint32_t a_type)
{
    switch (a_type) {
    case F4SE::MessagingInterface::kPostLoad:
        return "PostLoad";
    case F4SE::MessagingInterface::kPostPostLoad:
        return "PostPostLoad";
    case F4SE::MessagingInterface::kInputLoaded:
        return "InputLoaded";
    case F4SE::MessagingInterface::kNewGame:
        return "NewGame";
    case F4SE::MessagingInterface::kPreLoadGame:
        return "PreLoadGame";
    case F4SE::MessagingInterface::kPostLoadGame:
        return "PostLoadGame";
    case F4SE::MessagingInterface::kPreSaveGame:
        return "PreSaveGame";
    case F4SE::MessagingInterface::kPostSaveGame:
        return "PostSaveGame";
    case F4SE::MessagingInterface::kDeleteGame:
        return "DeleteGame";
    case F4SE::MessagingInterface::kGameLoaded:
        return "GameLoaded";
    case F4SE::MessagingInterface::kGameDataReady:
        return "GameDataReady";
    default:
        return "Unknown";
    }
}

namespace
{
    void OnConditionAPIMessage(F4SE::MessagingInterface::Message* a_msg)
    {
        if (!a_msg) return;
        ConditionSystem::ExternalAPI::ResponseRoute route;
        if (!ConditionSystem::ExternalAPI::ResolveResponseRoute(a_msg->type, a_msg->sender, route)) return;

        auto messaging = F4SE::GetMessagingInterface();
        if (!messaging) return;

        if (route.messageType == ConditionSystem::DurabilityAPI::kMessage_ProvideInterface) {
            static ConditionSystem::DurabilityAPI::Interface durabilityInterface = {
                1,
                [](RE::TESBoundObject* obj, RE::BGSInventoryItem::Stack* stack) -> float {
                    return ConditionSystem::DurabilityAPI::GetStackHealthPercent(obj, stack);
                }
            };
            if (!messaging->Dispatch(
                    route.messageType,
                    &durabilityInterface,
                    sizeof(durabilityInterface),
                    route.receiver)) {
                REX::WARN("[DurabilityAPI] Failed to respond to requester '{}'.", a_msg->sender);
            } else {
                REX::INFO("[DurabilityAPI] Provided interface v{} to '{}'.", durabilityInterface.version, a_msg->sender);
            }
        } else if (route.messageType == ConditionSystem::AnimationAPI::kMessage_ProvideInterface) {
            static ConditionSystem::AnimationAPI::Interface animationInterface = {
                ConditionSystem::AnimationAPI::kVersion,
                []() -> ConditionSystem::AnimationAPI::State {
                    ConditionSystem::AnimationAPI::State state;
                    const auto fault = ConditionSystem::GetWeaponFaultSnapshot();
                    state.weaponJammed = fault.IsWeaponJammed();
                    state.unjamming = ConditionSystem::g_isUnjamming.load();
                    state.weaponDrawn = ConditionSystem::g_isWeaponDrawn.load();
                    state.realWeaponEquipped = ConditionSystem::IsRealWeaponEquipped();
                    state.energyFault = fault.IsEnergyFault();
                    state.overheated = fault.IsOverheated();
                    state.weaponHeat = fault.weaponHeat;
                    state.weaponDurability = ConditionSystem::GetEquippedWeaponDurabilityPercent();
                    state.unjamProgress = ConditionSystem::g_unjamProgress.load();
                    return state;
                }
            };
            if (!messaging->Dispatch(
                    route.messageType,
                    &animationInterface,
                    sizeof(animationInterface),
                    route.receiver)) {
                REX::WARN("[AnimationAPI] Failed to respond to requester '{}'.", a_msg->sender);
            } else {
                REX::INFO("[AnimationAPI] Provided interface v{} to '{}'.", animationInterface.version, a_msg->sender);
            }
        }
    }
}

void OnF4SEMessage(F4SE::MessagingInterface::Message* a_msg) {
    if (!a_msg) return;

    REX::INFO("[CSF-BootDiag] Message begin: {} ({})", F4SEMessageName(a_msg->type), a_msg->type);

    if (a_msg->type == F4SE::MessagingInterface::kPreLoadGame ||
        a_msg->type == F4SE::MessagingInterface::kNewGame ||
        (a_msg->type == F4SE::MessagingInterface::kGameDataReady && !a_msg->data)) {
        ConditionSystem::BarrelHeat::Reset();
    }
    if (a_msg->type == F4SE::MessagingInterface::kPostLoad) {
        ConditionSystem::OARIntegration::TryRegister();
    }
    else if (a_msg->type == F4SE::MessagingInterface::kPostPostLoad) {
        // Retry for load orders where OAR finishes loading after kPostLoad.
        ConditionSystem::OARIntegration::TryRegister();
    }
    else if (a_msg->type == F4SE::MessagingInterface::kGameLoaded) {
        REX::INFO("[CSF-BootDiag] GameLoaded setup begin");
        if (!g_profilesLoadedAtGameDataReady) {
            REX::INFO("[CSF-BootDiag] GameDataReady was not observed; loading profiles at GameLoaded fallback");
            ConditionSystem::LoadAllProfiles();
            ConditionSystem::RegisterFrameworkWeaponWear();
            ConditionSystem::Hooks::RegisterValueModifier();
            ConditionSystem::FusionHudCondition::Register();
            ConditionSystem::FusionSettings::Register();
            ConditionSystem::Hooks::RegisterFusionDamageModifiers();
        } else {
            REX::INFO("[CSF-BootDiag] Profiles already loaded at GameDataReady; skipping duplicate GameLoaded load");
        }
        REX::INFO("[CSF-BootDiag] InstallSingletons begin");
        if (!ConditionSystem::Hooks::InstallSingletons()) {
            REX::WARN("[CSF] Input interception could not be installed for this session.");
        }
        REX::INFO("[CSF-BootDiag] GameLoaded setup end");
    }
    else if (a_msg->type == F4SE::MessagingInterface::kGameDataReady) {
        // F4SE encodes this boolean in the pointer value itself (nullptr=false,
        // non-null=true); it is not a pointer to a bool payload.
        const bool dataReady = static_cast<bool>(a_msg->data);
        if (!dataReady) {
            REX::INFO("[CSF-BootDiag] GameDataReady(false); waiting for loaded plugin/form data.");
        } else if (g_profilesLoadedAtGameDataReady) {
            REX::INFO("[CSF-BootDiag] Duplicate GameDataReady(true); profile load already completed.");
        } else {
        // DataHandler and loaded plugins are available here.  Classification
        // rules resolve their FormID Lists at load time, so do not defer this
        // to kGameLoaded: that notification is not delivered on every startup
        // path.
        REX::INFO("[CSF-BootDiag] Profile load at GameDataReady begin");
        ConditionSystem::LoadAllProfiles();
        g_profilesLoadedAtGameDataReady = true;
        ConditionSystem::RegisterFrameworkWeaponWear();
        ConditionSystem::Hooks::RegisterValueModifier();
        ConditionSystem::FusionHudCondition::Register();
        ConditionSystem::FusionSettings::Register();
        ConditionSystem::Hooks::RegisterFusionDamageModifiers();
        REX::INFO("[CSF-BootDiag] Profile load at GameDataReady end");
        }
    }
    else if (a_msg->type == F4SE::MessagingInterface::kPostLoadGame || a_msg->type == F4SE::MessagingInterface::kNewGame) {
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) {
            ConditionSystem::CancelFullUnjam();
        } else {
            ConditionSystem::ResetLegacyConditionStorage();
        }
        REX::INFO("[CSF-BootDiag] Save/NewGame setup begin hooksInstalled={}", g_hooksInstalled ? 1 : 0);
        if (!g_hooksInstalled) {
            REX::INFO("[CSF-BootDiag] RegisterEvents begin");
            ConditionSystem::RegisterEvents();
            REX::INFO("[CSF-BootDiag] Workbench cache begin");
            ConditionSystem::Workbench::InitializeRecipeCache();
            REX::INFO("[CSF-BootDiag] MenuOpenClose sink begin");
            ConditionSystem::SettingsManager::GetSingleton()->InstallHook();
            REX::INFO("[CSF-BootDiag] Settings load begin");
            ConditionSystem::SettingsManager::GetSingleton()->Load();
            REX::INFO("[CSF-BootDiag] Repair equip sink begin");
            ConditionSystem::Repair::RegisterEquipEventSink();
            g_hooksInstalled = true;
        }

        if (auto task = F4SE::GetTaskInterface()) {
            task->AddTask([]() {
                REX::INFO("[CSF-BootDiag] SyncAfterGameLoad task begin");
                ConditionSystem::SyncAfterGameLoad();
                ConditionSystem::QueuePlayerArmorRatingRefresh(true);
                REX::INFO("[CSF-BootDiag] SyncAfterGameLoad task end");
            });
        }
        REX::INFO("[CSF-BootDiag] Save/NewGame setup end");
    }

    REX::INFO("[CSF-BootDiag] Message end: {} ({})", F4SEMessageName(a_msg->type), a_msg->type);
}

namespace OGSupport {
    static F4SE::Impl::F4SEInterface RestoreLoadInterface;
    [[nodiscard]] inline static const char* F4SEAPI F4SEGetSaveFolderName() noexcept { return "Fallout4"; }
    void Init(const F4SE::LoadInterface* a_f4se) {
        if (a_f4se->RuntimeVersion() <= F4SE::RUNTIME_1_10_163) {
            memcpy(&RestoreLoadInterface, a_f4se, 48);
            (((F4SE::Impl::F4SEInterface*)(&RestoreLoadInterface))->GetSaveFolderName) = F4SEGetSaveFolderName;
            a_f4se = reinterpret_cast<const F4SE::LoadInterface*>(&RestoreLoadInterface);
        }
        F4SE::Init(a_f4se, F4SE::InitInfo{ .logRotate = 10 });
    }
}

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Query(const F4SE::QueryInterface* a_f4se, F4SE::PluginInfo* a_info) {
    if (!a_f4se || !a_info) return false;
    a_info->infoVersion = F4SE::PluginInfo::kVersion;
    a_info->name = PLUGIN_NAME;
    a_info->version = PLUGIN_VERSION_MAJOR;
    if (a_f4se->IsEditor()) return false;
    return true;
}

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Load(const F4SE::LoadInterface* a_f4se) {
    static std::once_flag once;
    static bool loadSucceeded = false;
    std::call_once(once, [&]() {
        OGSupport::Init(a_f4se);
        if (!fusionframework::require::Check(PLUGIN_NAME, { fusionframework::require::kFramework }).empty()) {
            loadSucceeded = true;  // Keep the F4SE listener that reports the missing dependency.
            return;
        }
        static_assert(FUSIONFRAMEWORK_VERSION_MAJOR == 4, "Use the Fusion Framework 4.x SDK");
        REX::INFO("[CSF] Fusion Framework 4.x version and imported functions verified.");
        REL::GetTrampoline().create(1024);
        if (!ConditionSystem::Hooks::InstallAll()) {
            REX::ERROR("[CSF] Required runtime hooks failed; rejecting plugin load.");
            return;
        }

        std::atexit(OnGameExit);

        auto papyrus = F4SE::GetPapyrusInterface();
        if (papyrus) papyrus->Register(ConditionSystem::Repair::RegisterPapyrusFunctions);

        auto serialization = F4SE::GetSerializationInterface();
        if (serialization) {
            ConditionSystem::RegisterSerialization(serialization);
        }

        if (auto msg = F4SE::GetMessagingInterface()) {
            if (!msg->RegisterListener(OnF4SEMessage)) {
                REX::ERROR("[CSF] Failed to register F4SE lifecycle message listener.");
            }
            if (!msg->RegisterListener(OnConditionAPIMessage, std::string_view{})) {
                REX::ERROR("[CSF] Failed to register external API message listener.");
            }
        }
        loadSucceeded = true;
    });
    return loadSucceeded;
}
