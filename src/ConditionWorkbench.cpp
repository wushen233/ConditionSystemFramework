#include "pch.h"
#include "PapyrusEvents.h"
#include "ConditionWorkbench.h"
#include "InspectRepair.h"
#include "ConditionCore.h"
#include "ConditionMarker.h"
#include "Repair/RepairSystem.h"
#include "Repair/RepairName.h"
#include "Repair/RepairSettlement.h"
#include "Translation.h" 
#include "RE/E/ExamineMenu.h"
#include <fusionframework/Condition.h>
#include <fusionframework/Components.h>
#include <mutex>
#include <fusionhud/Provider.h>

namespace ConditionSystem::Workbench
{
    std::atomic<RE::TESBoundObject*> g_hoveredObject{ nullptr };
    std::atomic<void*> g_hoveredStack{ nullptr };
    std::atomic_bool g_isRobotWorkbench{ false };
    static std::atomic_bool g_isExamineMenuOpen{ false };
    static std::atomic_bool repairMode{};
    static std::atomic_uint64_t previewEpoch{};
    bool RepairMode() { return repairMode.load(); }
    void ToggleMode() {
        repairMode.store(!RepairMode());
        ScriptEvents::Menu("workbench", RepairMode());
        ++previewEpoch;
        CS_LOG("[CSF-WB] repair mode={}", RepairMode());
    }
    static std::atomic_uint32_t entryTarget{};
    static std::atomic_uint64_t entryDeadline{};

    void QueueEntry(std::uint32_t id)
    {
        entryDeadline.store(GetTickCount64() + 5000);
        entryTarget.store(id);
    }

    void ConsumeEntry(std::uint32_t id)
    {
        const auto target = entryTarget.exchange(0);
        if (!target || target != id || GetTickCount64() > entryDeadline.load()) return;
        repairMode.store(true);
        ScriptEvents::Menu("workbench", true);
        ++previewEpoch;
        CS_LOG("[CSF-WB] direct repair ref={:08X}", id);
    }

    static std::atomic_uint64_t g_examineMenuGeneration{ 0 };

    struct WorkbenchTarget
    {
        RE::TESBoundObject* object{ nullptr };
        RE::BGSInventoryItem::Stack* stack{ nullptr };
    };
    
    static std::vector<RepairMaterial> g_pendingCosts; 
    static std::optional<fusionframework::condition::EquipmentSelection> g_pendingRepairTarget;
    static std::mutex s_costMutex;

    struct WorkbenchRepairKitOption
    {
        std::uint16_t id{ 0 };
        RE::TESBoundObject* kitForm{ nullptr };
        std::uint32_t count{ 0 };
        float repairPct{ 0.0f };
        float maxLimit{ 1.0f };
        std::string displayName;
    };

    static std::vector<WorkbenchRepairKitOption> g_pendingKits;
    static std::uint16_t g_pendingConfirmKitID = 0;
    static constexpr std::size_t kRepairKitButtonsPerPage = 2;

    struct PendingExamineMenuUpdate
    {
        bool hasButtonState{ false };
        bool buttonEnabled{ false };
        std::uint32_t buttonCount{ 0 };
        bool buttonSupported{ false };

        bool hasRepairCost{ false };
        std::string repairCost;
        std::uint64_t generation{ 0 };
    };

    static PendingExamineMenuUpdate g_pendingExamineMenuUpdate;
    static std::mutex s_examineMenuUpdateMutex;
    static bool g_examineMenuUpdateTaskQueued = false;

    static void ScheduleExamineMenuUpdate();

    void SetExamineMenuOpen(bool a_open)
    {
        CloseFusionWorkbench();
        if (!a_open) entryTarget.store(0);
        repairMode.store(false);
        ScriptEvents::Menu("workbench", false);
        g_examineMenuGeneration.fetch_add(1, std::memory_order_acq_rel);
        g_isExamineMenuOpen.store(a_open, std::memory_order_release);

        // Drop updates belonging to the previous ExamineMenu instance. The
        // task itself may remain queued, but it will see an empty payload or a
        // newer generation and will never invoke the old movie.
        std::lock_guard<std::mutex> lock(s_examineMenuUpdateMutex);
        g_pendingExamineMenuUpdate = {};
    }

    bool IsExamineMenuOpen()
    {
        return g_isExamineMenuOpen.load(std::memory_order_acquire);
    }

    static std::unordered_map<std::uint32_t, RE::BGSConstructibleObject*> g_recipeCache;
    static std::mutex s_cacheMutex;  // 🐛 保护 g_recipeCache 与 g_cacheInitialized
    static bool g_cacheInitialized = false;

    void SetRobotWorkbenchContext(bool a_isRobotWorkbench)
    {
        const bool wasRobotWorkbench = g_isRobotWorkbench.exchange(a_isRobotWorkbench);
        if (a_isRobotWorkbench && !wasRobotWorkbench) {
            ClearRuntimeSelection();
        }
    }

    bool IsRobotWorkbenchContext()
    {
        return g_isRobotWorkbench.load();
    }

    // CommonLibF4's supported runtime profiles place this private event source
    // at 0x60 and assert BGSInventoryInterface is 0xD0 bytes. Keep the one
    // required private-base conversion in a single audited helper.
    static constexpr std::uintptr_t kFavoriteChangedEventSourceOffset = 0x60;
    static_assert(sizeof(RE::BGSInventoryInterface) == 0xD0);

    void NotifyInventoryItemChanged(RE::BGSInventoryItem* a_item)
    {
        if (!a_item) return;

        auto inventory = RE::BGSInventoryInterface::GetSingleton();
        if (!inventory) return;

        RE::InventoryInterface::FavoriteChangedEvent event;
        event.itemAffected = a_item;
        auto* eventSource = reinterpret_cast<RE::BSTEventSource<RE::InventoryInterface::FavoriteChangedEvent>*>(
            reinterpret_cast<std::uintptr_t>(inventory) + kFavoriteChangedEventSourceOffset);
        eventSource->Notify(event);
    }

    static std::uint32_t GetInventoryStackCount(const RE::BGSInventoryItem& item);

    void InitializeRecipeCache() {
        std::lock_guard<std::mutex> lock(s_cacheMutex);
        if (g_cacheInitialized) return;
        auto dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) return;
        auto& cobjs = dataHandler->GetFormArray<RE::BGSConstructibleObject>();
        for (auto* cobj : cobjs) {
            if (cobj && cobj->createdItem) g_recipeCache[cobj->createdItem->GetFormID()] = cobj;
        }
        g_cacheInitialized = true;
    }

    void ResetRecipeCache() {
        std::lock_guard<std::mutex> lock(s_cacheMutex);
        g_recipeCache.clear();
        g_cacheInitialized = false;
    }

    void ClearRuntimeSelection()
    {
        g_hoveredObject.store(nullptr);
        g_hoveredStack.store(nullptr);
        std::lock_guard<std::mutex> lock(s_costMutex);
        g_pendingCosts.clear();
        g_pendingKits.clear();
        g_pendingRepairTarget = {};
    }

    static RE::BGSConstructibleObject* FindRecipeForCreatedItem(std::uint32_t a_formID)
    {
        std::lock_guard<std::mutex> lock(s_cacheMutex);
        auto it = g_recipeCache.find(a_formID);
        return it != g_recipeCache.end() ? it->second : nullptr;
    }

    static bool IsWorkbenchRepairTargetSupported(RE::TESBoundObject* a_targetObj)
    {
        if (IsRobotWorkbenchContext()) return false;
        if (!a_targetObj) return false;
        if (!a_targetObj->Is(RE::ENUM_FORM_ID::kWEAP) && !a_targetObj->Is(RE::ENUM_FORM_ID::kARMO)) return false;

        auto flags = ConditionSystem::GetItemFlags(a_targetObj);
        return flags.enableDurabilitySystem && flags.showDurabilityUI;
    }

    static float GetModScrapScalar(RE::TESBoundObject* a_componentForm)
    {
        auto component = a_componentForm ? a_componentForm->As<RE::BGSComponent>() : nullptr;
        if (component && component->modScrapScalar) {
            return std::max(0.0f, component->modScrapScalar->GetValue());
        }
        return 0.5f;
    }

    static void AddComponentAmount(std::unordered_map<RE::TESBoundObject*, float>& a_materials, RE::TESForm* a_form, float a_count, bool a_applyModScrapScalar)
    {
        if (!a_form || a_count <= 0.0f) return;

        auto bound = a_form->As<RE::TESBoundObject>();
        if (!bound) return;

        float amount = a_count;
        if (a_applyModScrapScalar && bound->Is(RE::ENUM_FORM_ID::kCMPO)) {
            amount *= GetModScrapScalar(bound);
        }

        if (amount > 0.0f) {
            a_materials[bound] += amount;
        }
    }

    static bool AddMiscScrapComponents(std::unordered_map<RE::TESBoundObject*, float>& a_materials, RE::TESObjectMISC* a_misc, float a_count, bool a_applyModScrapScalar)
    {
        if (!a_misc || !a_misc->componentData || a_misc->componentData->empty() || a_count <= 0.0f) return false;

        bool added = false;
        for (auto& comp : *a_misc->componentData) {
            float count = static_cast<float>(comp.second.i) * a_count;
            auto component = comp.first ? comp.first->As<RE::TESBoundObject>() : nullptr;
            if (!component || count <= 0.0f) continue;

            AddComponentAmount(a_materials, component, count, a_applyModScrapScalar);
            added = true;
        }
        return added;
    }

    static bool AddRecipeScrapComponents(std::unordered_map<RE::TESBoundObject*, float>& a_materials, RE::BGSConstructibleObject* a_recipe)
    {
        if (!a_recipe || !a_recipe->requiredItems) return false;

        bool added = false;
        for (auto& req : *a_recipe->requiredItems) {
            auto reqItem = req.first ? req.first->As<RE::TESBoundObject>() : nullptr;
            float count = static_cast<float>(req.second.i);
            if (!reqItem || count <= 0.0f) continue;

            if (reqItem->Is(RE::ENUM_FORM_ID::kMISC)) {
                if (AddMiscScrapComponents(a_materials, reqItem->As<RE::TESObjectMISC>(), count, true)) {
                    added = true;
                    continue;
                }
            }

            AddComponentAmount(a_materials, reqItem, count, true);
            added = true;
        }
        return added;
    }

    static bool AddRecipeCraftingComponents(std::unordered_map<RE::TESBoundObject*, float>& a_materials, RE::BGSConstructibleObject* a_recipe)
    {
        if (!a_recipe || !a_recipe->requiredItems) return false;

        bool added = false;
        for (auto& req : *a_recipe->requiredItems) {
            auto reqItem = req.first ? req.first->As<RE::TESBoundObject>() : nullptr;
            float count = static_cast<float>(req.second.i);
            if (!reqItem || count <= 0.0f) continue;

            if (reqItem->Is(RE::ENUM_FORM_ID::kMISC)) {
                if (AddMiscScrapComponents(a_materials, reqItem->As<RE::TESObjectMISC>(), count, false)) {
                    added = true;
                    continue;
                }
            }

            AddComponentAmount(a_materials, reqItem, count, false);
            added = true;
        }
        return added;
    }

    static bool AddCurrentExamineScrapComponents(std::unordered_map<RE::TESBoundObject*, float>& a_materials, RE::TESBoundObject* a_object)
    {
        auto ui = RE::UI::GetSingleton();
        auto examineMenu = ui ? ui->GetMenu<RE::ExamineMenu>() : nullptr;
        if (!examineMenu || !a_object || examineMenu->GetCurrentObj() != a_object) return false;

        examineMenu->BuildWeaponScrappingArray();

        bool added = false;
        for (auto& scrap : examineMenu->scrappingArray) {
            if (scrap.first && scrap.second > 0) {
                // ExamineMenu may return a loose MISC item (for example Cloth)
                // instead of its CMPO component. Costs and inventory counting must
                // use the component form so junk in the player's inventory is seen.
                if (auto misc = scrap.first->As<RE::TESObjectMISC>();
                    misc && AddMiscScrapComponents(a_materials, misc, static_cast<float>(scrap.second), false)) {
                    added = true;
                    continue;
                }
                a_materials[scrap.first] += static_cast<float>(scrap.second);
                added = true;
            }
        }
        return added;
    }

    static bool AddInstalledModScrapComponents(std::unordered_map<RE::TESBoundObject*, float>& a_materials, RE::BGSInventoryItem::Stack* a_stack)
    {
        if (!a_stack || !a_stack->extra) return false;

        auto instExtra = a_stack->extra->GetByType<RE::BGSObjectInstanceExtra>();
        if (!instExtra || !instExtra->values || instExtra->itemIndex == static_cast<std::uint16_t>(-1)) return false;

        bool added = false;
        auto indexData = instExtra->GetIndexData();
        for (auto& idxData : indexData) {
            if (idxData.objectID == 0) continue;

            auto form = RE::TESForm::GetFormByID(idxData.objectID);
            auto looseMod = form ? form->As<RE::TESObjectMISC>() : nullptr;
            if (looseMod && AddMiscScrapComponents(a_materials, looseMod, 1.0f, false)) {
                added = true;
                continue;
            }

            auto omod = form ? form->As<RE::BGSMod::Attachment::Mod>() : nullptr;
            if (omod) {
                looseMod = omod->GetLooseMod();
                if (looseMod && AddMiscScrapComponents(a_materials, looseMod, 1.0f, false)) {
                    added = true;
                    continue;
                }
            }

            RE::BGSConstructibleObject* recipe = FindRecipeForCreatedItem(idxData.objectID);
            if (!recipe && looseMod) {
                recipe = FindRecipeForCreatedItem(looseMod->GetFormID());
            }

            if (recipe && AddRecipeScrapComponents(a_materials, recipe)) {
                added = true;
            }
        }
        return added;
    }

    static bool AddInstalledModCraftingComponents(std::unordered_map<RE::TESBoundObject*, float>& a_materials, RE::BGSInventoryItem::Stack* a_stack)
    {
        if (!a_stack || !a_stack->extra) return false;

        auto instExtra = a_stack->extra->GetByType<RE::BGSObjectInstanceExtra>();
        if (!instExtra || !instExtra->values || instExtra->itemIndex == static_cast<std::uint16_t>(-1)) return false;

        bool added = false;
        auto indexData = instExtra->GetIndexData();
        for (auto& idxData : indexData) {
            if (idxData.objectID == 0) continue;

            auto form = RE::TESForm::GetFormByID(idxData.objectID);
            auto looseMod = form ? form->As<RE::TESObjectMISC>() : nullptr;
            if (!looseMod) {
                auto omod = form ? form->As<RE::BGSMod::Attachment::Mod>() : nullptr;
                looseMod = omod ? omod->GetLooseMod() : nullptr;
            }

            auto recipe = FindRecipeForCreatedItem(idxData.objectID);
            if (!recipe && looseMod) {
                recipe = FindRecipeForCreatedItem(looseMod->GetFormID());
            }

            if (recipe && AddRecipeCraftingComponents(a_materials, recipe)) {
                added = true;
                continue;
            }

            if (looseMod && AddMiscScrapComponents(a_materials, looseMod, 1.0f, false)) {
                added = true;
            }
        }
        return added;
    }

    std::vector<RepairMaterial> CalculateRepairCost(RE::TESBoundObject* a_weapon, RE::BGSInventoryItem::Stack* a_stack, float a_damagePercent) {
        std::vector<RepairMaterial> finalCost;
        std::unordered_map<RE::TESBoundObject*, float> rawMaterials;
        if (IsRobotWorkbenchContext() || !a_weapon) return finalCost;

        InitializeRecipeCache();
        if (g_mcmSettings.repairMaterialMode.load() == 1) {
            AddInstalledModCraftingComponents(rawMaterials, a_stack);
        } else if (!AddCurrentExamineScrapComponents(rawMaterials, a_weapon)) {
            AddInstalledModScrapComponents(rawMaterials, a_stack);
        }

        if (rawMaterials.empty()) {
            auto GetCMPOFromMisc = [](std::uint32_t miscID) -> RE::TESBoundObject* {
                auto miscForm = RE::TESForm::GetFormByID(miscID);
                if (miscForm) {
                    auto misc = miscForm->As<RE::TESObjectMISC>();
                    if (misc && misc->componentData && !misc->componentData->empty()) {
                        auto compForm = (*misc->componentData)[0].first;
                        if (compForm) return static_cast<RE::TESBoundObject*>(compForm);
                    }
                }
                return nullptr;
            };

            auto c_Steel    = GetCMPOFromMisc(0x000731A4); 
            auto c_Wood     = GetCMPOFromMisc(0x000731A3); 
            auto c_Plastic  = GetCMPOFromMisc(0x0006907F); 
            auto c_Leather  = GetCMPOFromMisc(0x000AEC64); 
            auto c_Cloth    = GetCMPOFromMisc(0x000AEC5F); 
            auto c_Aluminum = GetCMPOFromMisc(0x0006907A); 
            
            float weight = 0.0f;
            if (auto valForm = a_weapon->As<RE::TESWeightForm>()) weight = valForm->weight;

            bool isPowerArmor = false, isCombat = false, isMetal = false, isLeather = false, isSynth = false;
            bool isLaser = false, isPlasma = false, isPipe = false, isMelee = false;

            if (auto kwForm = a_weapon->As<RE::BGSKeywordForm>()) {
                if (kwForm->keywords) {
                    for (std::uint32_t i = 0; i < kwForm->numKeywords; ++i) {
                        if (kwForm->keywords[i]) {
                            std::string_view kwStr(kwForm->keywords[i]->formEditorID.c_str());
                            if (kwStr.find("ArmorTypePower") != std::string_view::npos) isPowerArmor = true;
                            else if (kwStr.find("ArmorTypeCombat") != std::string_view::npos) isCombat = true;
                            else if (kwStr.find("ArmorTypeMetal") != std::string_view::npos) isMetal = true;
                            else if (kwStr.find("ArmorTypeLeather") != std::string_view::npos) isLeather = true;
                            else if (kwStr.find("ArmorTypeSynth") != std::string_view::npos) isSynth = true;
                            else if (kwStr.find("Laser") != std::string_view::npos) isLaser = true;
                            else if (kwStr.find("Plasma") != std::string_view::npos) isPlasma = true;
                            else if (kwStr.find("Pipe") != std::string_view::npos) isPipe = true;
                            else if (kwStr.find("Melee") != std::string_view::npos || kwStr.find("Unarmed") != std::string_view::npos) isMelee = true;
                        }
                    }
                }
            }

            if (a_weapon->Is(RE::ENUM_FORM_ID::kWEAP)) {
                if (isLaser && c_Plastic) rawMaterials[c_Plastic] += std::max(2.0f, weight * 0.5f);
                else if (isPlasma && c_Plastic) { rawMaterials[c_Plastic] += 2.0f; if(c_Steel) rawMaterials[c_Steel] += 1.0f; }
                else if (isPipe && c_Wood && c_Steel) { rawMaterials[c_Wood] += std::max(1.0f, weight * 0.4f); rawMaterials[c_Steel] += std::max(1.0f, weight * 0.4f); }
                else if (isMelee && c_Wood && c_Steel) { rawMaterials[c_Wood] += 1.0f; rawMaterials[c_Steel] += std::max(1.0f, weight * 0.5f); }
                else if (c_Steel) rawMaterials[c_Steel] += std::max(2.0f, weight * 0.6f);
            } 
            else if (a_weapon->Is(RE::ENUM_FORM_ID::kARMO)) {
                if (isPowerArmor) {
                    if (c_Aluminum) rawMaterials[c_Aluminum] += std::max(3.0f, weight * 0.3f);
                    if (c_Steel) rawMaterials[c_Steel] += std::max(3.0f, weight * 0.3f);
                } 
                else if (isCombat) {
                    if (c_Plastic) rawMaterials[c_Plastic] += std::max(2.0f, weight * 0.4f);
                    if (c_Steel) rawMaterials[c_Steel] += std::max(1.0f, weight * 0.2f);
                }
                else if (isMetal) {
                    if (c_Steel) rawMaterials[c_Steel] += std::max(3.0f, weight * 0.5f);
                }
                else if (isLeather) {
                    if (c_Leather) rawMaterials[c_Leather] += std::max(2.0f, weight * 0.5f);
                }
                else if (isSynth) {
                    if (c_Plastic) rawMaterials[c_Plastic] += std::max(2.0f, weight * 0.5f);
                }
                else {
                    if (c_Cloth) rawMaterials[c_Cloth] += std::max(2.0f, weight * 0.8f);
                }
            }
        }

        // 按 baseCost 降序排序，主材（需求量大的）排前面
        std::vector<std::pair<RE::TESBoundObject*, float>> sortedMats(rawMaterials.begin(), rawMaterials.end());
        std::sort(sortedMats.begin(), sortedMats.end(), [](const auto& a, const auto& b) {
            return a.second > b.second;
        });

        // 按损坏档位决定保留几种材料：轻伤只要主材，重伤要全部
        bool dynamicCost = g_mcmSettings.dynamicRepairMaterialCost.load();
        float costDamagePercent = dynamicCost ? a_damagePercent : 1.0f;
        size_t totalTypes = sortedMats.size();
        size_t typesToKeep;
        if (!dynamicCost)                   typesToKeep = totalTypes;
        else if (a_damagePercent <= 0.25f)  typesToKeep = 1;
        else if (a_damagePercent <= 0.50f)  typesToKeep = 2;
        else if (a_damagePercent <= 0.75f)  typesToKeep = 3;
        else                                typesToKeep = totalTypes;
        if (typesToKeep > totalTypes) typesToKeep = totalTypes;

        float repairPenaltyMult = 1.2f;
        float materialCostMultiplier = g_mcmSettings.repairMaterialCostMultiplier.load();
        for (size_t i = 0; i < typesToKeep; ++i) {
            auto componentForm = sortedMats[i].first;
            float baseCost = sortedMats[i].second;
            std::uint32_t finalCount = static_cast<std::uint32_t>(std::ceil(baseCost * costDamagePercent * repairPenaltyMult * materialCostMultiplier));

            if (finalCount > 0 && componentForm) {
                std::string compName = LOC("$CSF_UnknownComponent");
                if (auto nameForm = componentForm->As<RE::TESFullName>()) {
                    if (nameForm->GetFullName()) compName = nameForm->GetFullName();
                }
                finalCost.push_back({componentForm, finalCount, compName});
            }
        }
        return finalCost;
    }

    namespace materials = fusionframework::components;

    static auto MaterialMenu()
    {
        auto* ui = RE::UI::GetSingleton();
        auto menu = ui ? ui->GetMenu<RE::ExamineMenu>() : nullptr;
        if (!menu || menu->inspectMode || !menu->workbenchRef || IsRobotWorkbenchContext() ||
            menu->inventorySource.get().get() != RE::PlayerCharacter::GetSingleton()) return decltype(menu){};
        return menu;
    }

    static std::uint32_t DisplayCount(std::uint64_t count)
    {
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(count, UINT32_MAX));
    }

    static std::uint32_t GetPlayerMaterialCount(RE::TESBoundObject* form)
    {
        auto menu = MaterialMenu();
        auto* component = form ? form->As<RE::BGSComponent>() : nullptr;
        if (!menu || !component) return 0;
        const auto quote = materials::QuoteCosts(*menu, {{component, 1}});
        return quote.lines.empty() ? 0 : DisplayCount(quote.lines.front().have);
    }

    RE::BGSInventoryItem::Stack* GetRealStack(RE::TESBoundObject* a_obj, RE::BGSInventoryItem::Stack* a_ghostStack) {
        if (!a_obj || !a_ghostStack) return nullptr;
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return nullptr;

        RE::BGSInventoryItem::Stack* matched = nullptr;
        bool ambiguous = false;
        for (auto& item : player->inventoryList->data) {
            if (item.object == a_obj) {
                for (auto stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    if (stack == a_ghostStack) return stack;
                    auto ghostInst = a_ghostStack->extra ? a_ghostStack->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
                    auto realInst = stack->extra ? stack->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
                    
                    bool isInstanceMatch = false;
                    if (ghostInst && realInst) {
                        if (ghostInst->data == realInst->data) isInstanceMatch = true;
                    } else if (!ghostInst && !realInst) {
                        isInstanceMatch = true; 
                    }

                    if (isInstanceMatch) {
                        float ghostHealth = ConditionSystem::GetVisualDurabilityPercent(a_obj, a_ghostStack);
                        float realHealth = ConditionSystem::GetVisualDurabilityPercent(a_obj, stack);
                        if (std::abs(ghostHealth - realHealth) < 0.001f) {
                            if (matched) ambiguous = true;
                            matched = stack;
                        }
                    }

                }
            }
        }
        return ambiguous ? nullptr : matched;
    }

    static std::optional<fusionframework::condition::EquipmentSelection> SelectFrameworkStack(
        RE::TESObjectREFR& a_owner, RE::TESBoundObject* a_object, RE::BGSInventoryItem::Stack* a_targetStack)
    {
        if (!a_owner.inventoryList || !a_object || !a_targetStack) return std::nullopt;
        for (auto& item : a_owner.inventoryList->data) {
            if (item.object != a_object) continue;
            std::uint32_t index{};
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
                if (stack == a_targetStack) {
                    return fusionframework::condition::SelectEquipment(a_owner, a_object, index);
                }
            }
            return std::nullopt;
        }
        return std::nullopt;
    }

    static RE::BGSInventoryItem::Stack* GetStackByIndexSafe(const RE::BGSInventoryItem& a_item, std::uint32_t a_stackIndex)
    {
        auto stack = a_item.stackData.get();
        while (stack && a_stackIndex-- > 0) {
            stack = stack->nextStack.get();
        }
        return stack;
    }

    static bool StackBelongsToItem(const RE::BGSInventoryItem& a_item, RE::BGSInventoryItem::Stack* a_stack)
    {
        if (!a_stack) return false;
        for (auto stack = a_item.stackData.get(); stack; stack = stack->nextStack.get()) {
            if (stack == a_stack) return true;
        }
        return false;
    }

    static WorkbenchTarget ResolveHoveredWorkbenchTarget(std::uint32_t a_expectedFormID = 0)
    {
        WorkbenchTarget result;
        if (IsRobotWorkbenchContext()) return result;
        auto obj = g_hoveredObject.load();
        auto ghostStack = static_cast<RE::BGSInventoryItem::Stack*>(g_hoveredStack.load());
        if (!obj || !ghostStack) return result;
        if (a_expectedFormID != 0 && obj->GetFormID() != a_expectedFormID) return result;

        auto realStack = GetRealStack(obj, ghostStack);
        if (!realStack) return result;

        result.object = obj;
        result.stack = realStack;
        return result;
    }

    static WorkbenchTarget ResolveWorkbenchTarget(std::uint32_t a_formID, bool a_isEquipped, std::uint32_t a_exactStackIndex, bool a_storeResolvedHover = true)
    {
        if (IsRobotWorkbenchContext()) return {};
        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return {};

        RE::TESBoundObject* targetObj = nullptr;
        if (a_formID != 0) {
            auto form = RE::TESForm::GetFormByID(a_formID);
            targetObj = form ? form->As<RE::TESBoundObject>() : nullptr;
        }
        if (!targetObj) {
            targetObj = g_hoveredObject.load();
        }
        if (!targetObj) {
            targetObj = ConditionSystem::g_hoveredObject.load();
        }
        if (!targetObj) return {};

        WorkbenchTarget result;
        result.object = targetObj;

        for (auto& item : player->inventoryList->data) {
            if (item.object != targetObj) continue;

            auto hoveredStack = static_cast<RE::BGSInventoryItem::Stack*>(g_hoveredStack.load());
            auto hoveredObj = g_hoveredObject.load();
            auto globalHoveredObj = ConditionSystem::g_hoveredObject.load();
            if (hoveredStack && (hoveredObj == targetObj || globalHoveredObj == targetObj) && StackBelongsToItem(item, hoveredStack)) {
                result.stack = hoveredStack;
            }
            if (!result.stack && a_formID != 0) {
                result.stack = GetStackByIndexSafe(item, a_exactStackIndex);
            }
            if (!result.stack) {
                auto globalStackIndex = ConditionSystem::g_hoveredStackIndex.load();
                if (globalHoveredObj == targetObj) {
                    result.stack = GetStackByIndexSafe(item, globalStackIndex);
                }
            }
            if (!result.stack) {
                for (auto s = item.stackData.get(); s; s = s->nextStack.get()) {
                    if (!s->count || s->IsEquipped() != a_isEquipped) continue;
                    if (result.stack) return {};
                    result.stack = s;
                }
            }
            break;
        }

        if (!result.object || !result.stack) return {};
        if (!ConditionSystem::ShouldShowDurability(result.object)) return {};
        auto flags = ConditionSystem::GetItemFlags(result.object);
        if (!flags.enableDurabilitySystem) return {};

        if (a_storeResolvedHover) {
            g_hoveredObject.store(result.object);
            g_hoveredStack.store(static_cast<void*>(result.stack));
        }
        return result;
    }

    static std::string SanitizeUiToken(std::string a_text)
    {
        for (char& ch : a_text) {
            if (ch == '|' || ch == ',' || ch == ';') {
                ch = ' ';
            }
        }
        return a_text;
    }

    static float GetTargetMaxDurability(RE::TESBoundObject* a_obj, RE::BGSInventoryItem::Stack* a_stack = nullptr)
    {
        return ConditionSystem::GetEffectiveMaxDurability(
            a_obj, a_stack && a_stack->extra ? a_stack->extra.get() : nullptr);
    }

    static std::vector<WorkbenchRepairKitOption> BuildWorkbenchRepairKits(
        RE::TESBoundObject* a_targetObj,
        RE::BGSInventoryItem::Stack* a_targetStack,
        float a_currentPct,
        float a_playerLimit)
    {
        (void)a_playerLimit;
        std::vector<WorkbenchRepairKitOption> result;
        if (!ConditionSystem::g_mcmSettings.enableRepairKits.load()) return result;

        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList || !a_targetObj || !a_targetStack) return result;
        if (!IsWorkbenchRepairTargetSupported(a_targetObj)) return result;

        const bool isWeapon = a_targetObj->Is(RE::ENUM_FORM_ID::kWEAP);
        const bool isArmor = a_targetObj->Is(RE::ENUM_FORM_ID::kARMO);
        if (!isWeapon && !isArmor) return result;

        const float targetMax = GetTargetMaxDurability(a_targetObj, a_targetStack);
        if (targetMax <= 0.0f) return result;

        std::uint16_t nextID = 1;
        for (auto& item : player->inventoryList->data) {
            auto kitObj = item.object;
            if (!kitObj) continue;

            auto kitProfile = ConditionSystem::Repair::GetRepairKitProfile(kitObj);
            if (!kitProfile.isValid) continue;
            if ((isWeapon && !kitProfile.canRepairWeapon) || (isArmor && !kitProfile.canRepairArmor)) continue;

            std::uint32_t count = GetInventoryStackCount(item);
            if (count == 0) continue;

            auto amountData = ConditionSystem::Repair::CalculateRepairAmount(kitProfile);
            float repairPct = amountData.value;
            if (amountData.isFlatPoints) {
                repairPct = amountData.value / targetMax;
            }
            if (repairPct <= 0.0f) continue;

            const float finalLimit = ConditionSystem::GetRepairKitLimit(kitProfile.maxConditionLimit);
            if (a_currentPct >= finalLimit - 0.001f) continue;

            WorkbenchRepairKitOption option;
            option.id = nextID++;
            option.kitForm = kitObj;
            option.count = count;
            option.repairPct = repairPct;
            option.maxLimit = finalLimit;
            option.displayName = SanitizeUiToken(Repair::GetSafeName(kitObj, nullptr));
            result.push_back(option);
        }
        return result;
    }

    static std::uint32_t CountApplicableRepairKits(RE::TESBoundObject* a_targetObj)
    {
        if (!ConditionSystem::g_mcmSettings.enableRepairKits.load()) return 0;

        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList || !a_targetObj) return 0;
        if (!IsWorkbenchRepairTargetSupported(a_targetObj)) return 0;

        const bool isWeapon = a_targetObj->Is(RE::ENUM_FORM_ID::kWEAP);
        const bool isArmor = a_targetObj->Is(RE::ENUM_FORM_ID::kARMO);
        if (!isWeapon && !isArmor) return 0;

        std::uint32_t total = 0;
        for (auto& item : player->inventoryList->data) {
            auto kitObj = item.object;
            if (!kitObj) continue;

            auto kitProfile = ConditionSystem::Repair::GetRepairKitProfile(kitObj);
            if (!kitProfile.isValid) continue;
            if ((isWeapon && !kitProfile.canRepairWeapon) || (isArmor && !kitProfile.canRepairArmor)) continue;

            total += GetInventoryStackCount(item);
        }
        return total;
    }

    static void SendRepairKitButtonStateValues(bool a_enabled, std::uint32_t a_totalCount, bool a_supported = true)
    {
        if (!IsExamineMenuOpen()) return;

        const bool materialSupported = a_supported && ConditionSystem::g_mcmSettings.enableWorkbenchMaterialRepair.load();
        const bool kitSupported = a_supported && ConditionSystem::g_mcmSettings.enableRepairKits.load();

        CS_LOG("[CSF-Workbench] Queueing repair-button state supported={} material={} kits={} enabled={} count={}",
            a_supported ? 1 : 0, materialSupported ? 1 : 0, kitSupported ? 1 : 0,
            (a_enabled && kitSupported) ? 1 : 0, a_totalCount);

        {
            std::lock_guard<std::mutex> lock(s_examineMenuUpdateMutex);
            g_pendingExamineMenuUpdate.hasButtonState = true;
            g_pendingExamineMenuUpdate.buttonEnabled = a_enabled && kitSupported;
            g_pendingExamineMenuUpdate.buttonCount = a_totalCount;
            g_pendingExamineMenuUpdate.buttonSupported = a_supported;
            g_pendingExamineMenuUpdate.generation = g_examineMenuGeneration.load(std::memory_order_acquire);
        }
        ScheduleExamineMenuUpdate();
    }

    static void QueueRepairCostToUI(std::string a_costData)
    {
        if (!IsExamineMenuOpen()) return;

        {
            std::lock_guard<std::mutex> lock(s_examineMenuUpdateMutex);
            g_pendingExamineMenuUpdate.hasRepairCost = true;
            g_pendingExamineMenuUpdate.repairCost = std::move(a_costData);
            g_pendingExamineMenuUpdate.generation = g_examineMenuGeneration.load(std::memory_order_acquire);
        }
        ScheduleExamineMenuUpdate();
    }

    static void ProcessExamineMenuUpdate()
    {
        PendingExamineMenuUpdate update;
        {
            std::lock_guard<std::mutex> lock(s_examineMenuUpdateMutex);
            if (!g_pendingExamineMenuUpdate.hasButtonState && !g_pendingExamineMenuUpdate.hasRepairCost) {
                g_examineMenuUpdateTaskQueued = false;
                return;
            }
            update = std::move(g_pendingExamineMenuUpdate);
            g_pendingExamineMenuUpdate = {};
        }

        const bool currentGeneration = IsExamineMenuOpen() &&
            update.generation == g_examineMenuGeneration.load(std::memory_order_acquire);
        if (currentGeneration) {
            auto ui = RE::UI::GetSingleton();
            auto menu = ui ? ui->GetMenu("ExamineMenu") : nullptr;
            if (menu && menu->uiMovie) {
                if (update.hasButtonState) {
                    const bool materialSupported = update.buttonSupported && ConditionSystem::g_mcmSettings.enableWorkbenchMaterialRepair.load();
                    const bool kitSupported = update.buttonSupported && ConditionSystem::g_mcmSettings.enableRepairKits.load();
                    Scaleform::GFx::Value args[5];
                    args[0] = update.buttonEnabled && kitSupported;
                    args[1] = static_cast<double>(update.buttonCount);
                    args[2] = update.buttonSupported;
                    args[3] = materialSupported;
                    args[4] = kitSupported;
                    menu->uiMovie->Invoke("root.SetRepairKitButtonState_Call", nullptr, args, 5);
                }
                if (update.hasRepairCost) {
                    Scaleform::GFx::Value costArgs[1];
                    costArgs[0] = update.repairCost.c_str();
                    menu->uiMovie->Invoke("root.ShowRepairCost_Call", nullptr, costArgs, 1);
                }
            }
        }

        bool scheduleAgain = false;
        {
            std::lock_guard<std::mutex> lock(s_examineMenuUpdateMutex);
            scheduleAgain = g_pendingExamineMenuUpdate.hasButtonState || g_pendingExamineMenuUpdate.hasRepairCost;
            if (!scheduleAgain) {
                g_examineMenuUpdateTaskQueued = false;
            }
        }
        if (scheduleAgain) {
            {
                std::lock_guard<std::mutex> lock(s_examineMenuUpdateMutex);
                g_examineMenuUpdateTaskQueued = false;
            }
            ScheduleExamineMenuUpdate();
        }
    }

    static void ScheduleExamineMenuUpdate()
    {
        bool shouldQueue = false;
        {
            std::lock_guard<std::mutex> lock(s_examineMenuUpdateMutex);
            if (!g_examineMenuUpdateTaskQueued) {
                g_examineMenuUpdateTaskQueued = true;
                shouldQueue = true;
            }
        }
        if (!shouldQueue) return;

        auto task = F4SE::GetTaskInterface();
        if (!task) {
            std::lock_guard<std::mutex> lock(s_examineMenuUpdateMutex);
            g_examineMenuUpdateTaskQueued = false;
            REX::WARN("[CSF-Workbench] F4SE task interface unavailable; dropped ExamineMenu UI update.");
            return;
        }
        task->AddTask([]() { ProcessExamineMenuUpdate(); });
    }

    static bool RefreshPendingWorkbenchRepairKits(std::uint32_t a_formID = 0, bool a_isEquipped = false, std::uint32_t a_exactStackIndex = 0)
    {
        auto target = ResolveHoveredWorkbenchTarget(a_formID);
        if (!target.object || !target.stack) {
            target = ResolveWorkbenchTarget(a_formID, a_isEquipped, a_exactStackIndex, false);
        }
        RE::TESBoundObject* pObj = target.object;
        RE::BGSInventoryItem::Stack* pRealStack = target.stack;
        if (!pObj || !pRealStack) return false;
        if (!IsWorkbenchRepairTargetSupported(pObj)) {
            std::lock_guard<std::mutex> lock(s_costMutex);
            g_pendingKits.clear();
            return false;
        }

        float currentHealthPct = ConditionSystem::GetVisualDurabilityPercent(pObj, pRealStack);
        auto kits = BuildWorkbenchRepairKits(pObj, pRealStack, currentHealthPct, 0.0f);
        if (kits.empty()) {
            std::lock_guard<std::mutex> lock(s_costMutex);
            g_pendingKits.clear();
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            g_pendingKits = std::move(kits);
        }
        return true;
    }

    void SendRepairKitButtonStateToUI(std::uint32_t a_formID, bool a_isEquipped, std::uint32_t a_exactStackIndex)
    {
        if (IsRobotWorkbenchContext()) return;
        (void)a_isEquipped;
        (void)a_exactStackIndex;

        bool enabled = false;
        std::uint32_t totalCount = 0;

        auto target = ResolveHoveredWorkbenchTarget(a_formID);
        bool usedFallback = false;
        if (!target.object || !target.stack) {
            // IIF can expose the selected workbench item through the shared
            // hover cache before the workbench-specific cache is populated.
            // Use the same inventory fallback as the repair-cost path.
            target = ResolveWorkbenchTarget(a_formID, a_isEquipped, a_exactStackIndex, false);
            usedFallback = true;
        }
        RE::TESBoundObject* pObj = target.object;
        RE::BGSInventoryItem::Stack* pRealStack = target.stack;
        const bool supported = pObj && pRealStack && IsWorkbenchRepairTargetSupported(pObj);
        CS_LOG("[CSF-Workbench] Resolve repair-button target formID={:08X} fallback={} object={:08X} stack={} supported={}",
            a_formID, usedFallback ? 1 : 0, pObj ? pObj->GetFormID() : 0, pRealStack ? 1 : 0, supported ? 1 : 0);
        if (supported) {
            totalCount = CountApplicableRepairKits(pObj);

            if (pRealStack && totalCount > 0) {
                float currentHealthPct = ConditionSystem::GetVisualDurabilityPercent(pObj, pRealStack);
                auto kits = BuildWorkbenchRepairKits(pObj, pRealStack, currentHealthPct, 0.0f);
                enabled = !kits.empty();
            }
        }

        SendRepairKitButtonStateValues(enabled, totalCount, supported);
    }

    void SendRepairCostToUI() {
        if (IsRobotWorkbenchContext()) return;
        auto target = ResolveHoveredWorkbenchTarget();
        RE::TESBoundObject* pObj = target.object;
        RE::BGSInventoryItem::Stack* pRealStack = target.stack;
        auto* owner = RE::PlayerCharacter::GetSingleton();
        const auto snapshot = owner ? SelectFrameworkStack(*owner, pObj, pRealStack) : std::nullopt;
        if (!snapshot || snapshot->stack.get() != pRealStack) {
            {
                std::lock_guard<std::mutex> lock(s_costMutex);
                g_pendingCosts.clear();
                g_pendingKits.clear();
                g_pendingRepairTarget = {};
            }
            SendRepairKitButtonStateValues(false, 0, false);
            QueueRepairCostToUI("1.0;@@@");
            return;
        }
        if (!IsWorkbenchRepairTargetSupported(pObj)) {
            {
                std::lock_guard<std::mutex> lock(s_costMutex);
                g_pendingCosts.clear();
                g_pendingKits.clear();
                g_pendingRepairTarget = {};
            }
            SendRepairKitButtonStateValues(false, 0, false);
            QueueRepairCostToUI("1.0;@@@");
            return;
        }

        float currentHealthPct = ConditionSystem::GetVisualDurabilityPercent(pObj, pRealStack);
        float maxRepairLimit = ConditionSystem::GetWorkbenchRepairLimit(pObj, pRealStack->extra.get());
        if (!std::isfinite(currentHealthPct) || currentHealthPct < 0.0f) {
            REX::WARN("[CSF-WB] Invalid current condition for {:08X}: {}; using 1.0.", pObj->GetFormID(), currentHealthPct);
            currentHealthPct = 1.0f;
        }
        if (!std::isfinite(maxRepairLimit) || maxRepairLimit < 0.0f) {
            REX::WARN("[CSF-WB] Invalid repair limit for {:08X}: {}; using 1.0.", pObj->GetFormID(), maxRepairLimit);
            maxRepairLimit = 1.0f;
        }

        std::string materialData;
        std::string kitData;
        bool repairKitButtonEnabled = false;
        std::uint32_t repairKitButtonCount = CountApplicableRepairKits(pObj);

        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            // Confirm callbacks run after Scaleform has had time to update its
            // hover state. Bind costs, kits, and execution to this exact stack.
            g_pendingRepairTarget = snapshot;
            if (currentHealthPct < maxRepairLimit - 0.001f && ConditionSystem::g_mcmSettings.enableWorkbenchMaterialRepair.load()) {
                float damagePct = maxRepairLimit - currentHealthPct;
                g_pendingCosts = CalculateRepairCost(pObj, pRealStack, damagePct);
            } else {
                g_pendingCosts.clear();
            }
            g_pendingKits = BuildWorkbenchRepairKits(pObj, pRealStack, currentHealthPct, 0.0f);
        }

        std::vector<RepairMaterial> pendingCopy;
        std::vector<WorkbenchRepairKitOption> kitCopy;
        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            pendingCopy = g_pendingCosts;
            kitCopy = g_pendingKits;
        }

        auto favMgr = RE::FavoritesManager::GetSingleton();
        for (size_t i = 0; i < pendingCopy.size(); i++) {
            auto& mat = pendingCopy[i];
            std::uint32_t playerHas = GetPlayerMaterialCount(mat.componentForm);
            std::uint32_t req = mat.requiredCount;

            bool isTagged = false;
            if (favMgr && mat.componentForm) {
                auto it = favMgr->favoritedComponents.find(mat.componentForm);
                isTagged = (it != favMgr->favoritedComponents.end());
            }

            materialData += mat.componentName + "|" + std::to_string(playerHas) + "|" + std::to_string(req) + "|" + (isTagged ? "1" : "0");
            if (i < pendingCopy.size() - 1) materialData += ",";
        }

        repairKitButtonEnabled = !kitCopy.empty();
        for (size_t i = 0; i < kitCopy.size(); i++) {
            const auto& kit = kitCopy[i];
            kitData += std::to_string(kit.id) + "|" + kit.displayName + "|" + std::to_string(kit.count) + "|" +
                std::to_string(kit.repairPct) + "|" + std::to_string(kit.maxLimit);
            if (i < kitCopy.size() - 1) kitData += ",";
        }

        std::string costData = std::to_string(maxRepairLimit) + ";" + materialData + "@@@" + kitData;

        CS_LOG("[CSF-WB] SendRepairCost form={:08X} health={} limit={} bytes={}",
            pObj->GetFormID(), currentHealthPct, maxRepairLimit, costData.size());
        SendRepairKitButtonStateValues(repairKitButtonEnabled, repairKitButtonCount);
        QueueRepairCostToUI(std::move(costData));
    }

    static std::uint32_t GetInventoryStackCount(const RE::BGSInventoryItem& item) {
        std::uint32_t stackCount = 0;
        for (auto s = item.stackData.get(); s; s = s->nextStack.get()) {
            stackCount += s->count;
        }
        return stackCount;
    }

    namespace
    {
        using Selection = fusionframework::condition::EquipmentSelection;
        constexpr auto provider = "ConditionSystemFramework";
        struct Quote
        {
            float before{}, after{};
            std::vector<RepairMaterial> costs;
            std::vector<std::uint32_t> have;
            std::vector<materials::Cost> payment;
            std::vector<WorkbenchRepairKitOption> kits;
            bool affordable{};
            std::vector<RE::TESBoundObject*> missing;
            bool untag{};
        };
        struct Panel
        {
            Selection target;
            RE::BSTSmartPointer<RE::ExtraDataList> extra;
            Quote quote;
            std::uint64_t generation, revision;
            bool kits;
            bool inspect;
        };
        std::optional<Panel> panel;
        struct BenchInput
        {
            RE::ExamineMenu* menu;
            bool children, mouse, events;
        };
        std::optional<BenchInput> blockedInput;

        // Fusion HUD rewrites the root's mouseChildren every frame. Gate the inventory subtree instead.
        bool BlockBenchInput()
        {
            auto menu = MaterialMenu();
            Scaleform::GFx::Value base, children, mouse;
            if (!menu || !menu->menuObj.IsObject() || !menu->menuObj.GetMember("InventoryBase_mc", &base) ||
                !base.IsDisplayObject() || !base.GetMember("mouseChildren", &children) || !children.IsBoolean() ||
                !base.GetMember("mouseEnabled", &mouse) || !mouse.IsBoolean()) return false;
            if (!base.SetMember("mouseChildren", Scaleform::GFx::Value{false})) return false;
            if (!base.SetMember("mouseEnabled", Scaleform::GFx::Value{false})) {
                base.SetMember("mouseChildren", children);
                return false;
            }
            blockedInput = BenchInput{menu.get(), children.GetBoolean(), mouse.GetBoolean(), menu->inputEventHandlingEnabled};
            menu->inputEventHandlingEnabled = false;
            CS_LOG("[CSF-WB] R22 blocked inventory input");
            return true;
        }

        void ResetPanel()
        {
            panel.reset();
            if (!blockedInput) return;
            const auto saved = *blockedInput;
            blockedInput.reset();
            auto* ui = RE::UI::GetSingleton();
            auto menu = ui ? ui->GetMenu<RE::ExamineMenu>() : nullptr;
            if (!menu || menu.get() != saved.menu) return;
            menu->inputEventHandlingEnabled = saved.events;
            Scaleform::GFx::Value base;
            if (menu->menuObj.IsObject() && menu->menuObj.GetMember("InventoryBase_mc", &base) && base.IsDisplayObject()) {
                const bool mouse = base.SetMember("mouseEnabled", Scaleform::GFx::Value{saved.mouse});
                const bool children = base.SetMember("mouseChildren", Scaleform::GFx::Value{saved.children});
                CS_LOG("[CSF-WB] R22 restored inventory input mouse={} children={}", mouse, children);
            }
        }
        std::uint64_t serial = 1ULL << 63;

        std::optional<Selection> SelectedEquipment(RE::PlayerCharacter& player, bool& inspect)
        {
            auto* ui = RE::UI::GetSingleton();
            auto menu = ui ? ui->GetMenu<RE::ExamineMenu>() : nullptr;
            auto* inventory = RE::BGSInventoryInterface::GetSingleton();
            if (!menu || !inventory || menu->textEntry || menu->virtualKeyboardPendingEvt ||
                menu->inventorySource.get().get() != &player || IsRobotWorkbenchContext() ||
                ui->GetMenuOpen("Console") || ui->GetMenuOpen("MessageBoxMenu") || ui->GetMenuOpen("PauseMenu")) return {};
            if (ui->GetMenuOpen("ExamineConfirmMenu")) return {};
            inspect = menu->inspectMode;
            if (inspect) {
                auto* object = menu->GetCurrentObj();
                if (!IsWorkbenchRepairTargetSupported(object)) return {};
                auto target = fusionframework::condition::SelectEquipment(player, object, menu->modStack);
                if (!target || !target->stack || target->stack->extra.get() != menu->GetItemExtraDataList()) return {};
                return target;
            }
            if (!menu->workbenchRef) return {};
            const auto index = menu->GetSelectedIndex();
            if (index >= menu->invInterface.stackedEntries.size()) return {};
            const auto& entry = menu->invInterface.stackedEntries[index];
            const auto* item = inventory->RequestInventoryItem(entry.invHandle.id);
            if (!item || entry.stackIndex.empty() || !IsWorkbenchRepairTargetSupported(item->object)) return {};
            const auto* extra = menu->GetItemExtraDataList();
            if (!extra && entry.stackIndex.size() > 1) return {};
            std::optional<Selection> selected;
            for (const auto id : entry.stackIndex) {
                auto candidate = fusionframework::condition::SelectEquipment(player, item->object, id);
                if (!candidate || !candidate->stack || (extra && candidate->stack->extra.get() != extra)) continue;
                if (selected) return {};
                selected = std::move(candidate);
            }
            return selected;
        }

        // RefreshSelection also compares InstanceData. The bench can rebuild it
        // without replacing the stack. Never follow an index or a sibling stack.
        std::optional<Selection> RefreshWorkbenchStack(const Selection& saved, const RE::ExtraDataList* extra)
        {
            auto current = fusionframework::condition::RefreshSelection(saved);
            if (!current && extra) {
                auto owner = saved.owner.get();
                if (!owner || owner.get() != RE::PlayerCharacter::GetSingleton()) return {};
                current = SelectFrameworkStack(*owner, saved.object, saved.stack.get());
            }
            if (!current || current->stack != saved.stack || current->stack->extra.get() != extra ||
                current->generation != saved.generation || current->attachments != saved.attachments ||
                current->count != saved.count || current->health != saved.health ||
                !fusionframework::condition::SelectionIsCurrent(*current)) return {};
            if (current->instance != saved.instance)
                CS_LOG("[CSF-WB] Reacquired original stack after instance refresh, form={:08X}", saved.object->GetFormID());
            return current;
        }

        std::optional<Selection> ConfirmSelection(RE::PlayerCharacter& player, const Panel& p)
        {
            bool inspect{};
            auto current = SelectedEquipment(player, inspect);
            const auto& saved = p.target;
            if (inspect != p.inspect) {
                REX::WARN("[CSF-WB] Cancel: menu mode changed");
                return {};
            }
            if (!inspect && p.extra && (!current || current->object != saved.object || current->stack != saved.stack)) {
                auto menu = MaterialMenu();
                auto* ui = RE::UI::GetSingleton();
                if (!menu || !ui || menu->textEntry || menu->virtualKeyboardPendingEvt ||
                    ui->GetMenuOpen("Console") || ui->GetMenuOpen("MessageBoxMenu") ||
                    ui->GetMenuOpen("PauseMenu") || ui->GetMenuOpen("ExamineConfirmMenu")) {
                    REX::WARN("[CSF-WB] Cancel: workbench unavailable or input blocked");
                    return {};
                }
                // The modal revision identifies the quote. The background row can move independently.
                const auto background = current ? current->object->GetFormID() : 0u;
                current = RefreshWorkbenchStack(saved, p.extra.get());
                if (!current) {
                    REX::WARN("[CSF-WB] Cancel: quoted stack invalid form={:08X} background={:08X}", saved.object->GetFormID(), background);
                    return {};
                }
                CS_LOG("[CSF-WB] R21 confirmed quoted stack form={:08X} background={:08X} revision={}",
                    saved.object->GetFormID(), background, p.revision);
            }
            if (!current || current->object != saved.object || current->stack != saved.stack) {
                REX::WARN("[CSF-WB] Cancel: selection resolved={} expected={:08X} actual={:08X} sameStack={}",
                    bool(current), saved.object->GetFormID(), current ? current->object->GetFormID() : 0u,
                    current && current->stack == saved.stack);
                return {};
            }
            const bool sameInstance = current->instance == saved.instance;
            const bool sameExtra = p.extra && p.extra.get() == current->stack->extra.get();
            if (current->generation != saved.generation || current->attachments != saved.attachments ||
                current->count != saved.count || current->health != saved.health ||
                (!inspect && current->stack->extra.get() != p.extra.get()) ||
                (!sameInstance && (!sameExtra || inspect)) || !fusionframework::condition::SelectionIsCurrent(*current)) {
                REX::WARN("[CSF-WB] Cancel: generationMatch={} modsMatch={} count={}/{} health={}/{} instanceMatch={} extraMatch={}",
                    current->generation == saved.generation, current->attachments == saved.attachments,
                    saved.count, current->count, saved.health, current->health, sameInstance, sameExtra);
                return {};
            }
            if (!sameInstance) CS_LOG("[CSF-WB] Refreshed instance on unchanged stack and extra data");
            return current;
        }

        void PlanMaterials(Quote& q)
        {
            q.have.resize(q.costs.size());
            auto menu = MaterialMenu();
            if (!menu) return;
            if (q.costs.empty()) {
                q.affordable = g_mcmSettings.repairMaterialCostMultiplier.load() == 0;
                return;
            }
            for (const auto& cost : q.costs) {
                auto* component = cost.componentForm ? cost.componentForm->As<RE::BGSComponent>() : nullptr;
                if (!component) {
                    REX::WARN("[CSF-WB] Non-component cost {:08X}, material repair unavailable",
                        cost.componentForm ? cost.componentForm->GetFormID() : 0u);
                    return;
                }
                q.payment.push_back({component, cost.requiredCount});
            }
            const auto quote = materials::QuoteCosts(*menu, q.payment);
            if (quote.lines.size() != q.payment.size()) return;
            for (std::size_t i = 0; i < quote.lines.size(); ++i) {
                const auto& line = quote.lines[i];
                if (line.component != q.payment[i].component || line.need != q.payment[i].count) return;
                q.have[i] = DisplayCount(line.have);
            }
            q.affordable = quote.affordable;
            if (auto* favorites = RE::FavoritesManager::GetSingleton()) {
                for (std::size_t i = 0; i < q.costs.size(); ++i)
                    if (q.have[i] < q.costs[i].requiredCount) q.missing.push_back(q.costs[i].componentForm);
                q.untag = !q.missing.empty() && std::ranges::all_of(q.missing, [&](auto* component) {
                    return favorites->favoritedComponents.find(component) != favorites->favoritedComponents.end();
                });
            }
        }

        bool SettleMaterials(const Selection& target, const Quote& q, std::uint64_t generation)
        {
            auto menu = MaterialMenu();
            if (!menu || !q.affordable || !(q.after > q.before) || !IsExamineMenuOpen() ||
                generation != g_examineMenuGeneration.load()) return false;
            const auto extra = target.stack->extra;
            const auto write = [&]() noexcept {
                if (!IsExamineMenuOpen() || generation != g_examineMenuGeneration.load() ||
                    MaterialMenu().get() != menu.get() || !g_mcmSettings.enableWorkbenchMaterialRepair.load()) return false;
                // Reserve may invalidate the menu rows. Validate the pinned inventory
                // target directly and return false to let Spend refund on failure.
                const auto current = RefreshWorkbenchStack(target, extra.get());
                if (!current || GetVisualDurabilityPercent(current->object, current->stack.get()) != q.before) {
                    REX::WARN("[CSF-WB] Material write rejected: target changed, form={:08X}", target.object->GetFormID());
                    return false;
                }
                return fusionframework::condition::WriteCondition(*current, q.after).applied;
            };
            if (q.costs.empty()) return g_mcmSettings.repairMaterialCostMultiplier.load() == 0 && write();
            using Result = materials::SpendResult;
            const auto result = materials::Spend(*menu, q.payment, write);
            if (result == Result::Spent) {
                CS_LOG("[CSF-WB] Fusion Spend completed, components={}", q.payment.size());
                return true;
            }
            if (result == Result::Unbalanced) {
                REX::ERROR("[CSF-WB] Fusion Spend balance mismatch after repair, do not retry");
                return true;
            }
            REX::WARN("[CSF-WB] Fusion Spend cancelled, result={}", static_cast<int>(result));
            return false;
        }

        Quote MakeQuote(const Selection& target, bool inspect)
        {
            Quote q;
            auto* obj = target.object;
            auto* stack = target.stack.get();
            q.before = GetVisualDurabilityPercent(obj, stack);
            if (!std::isfinite(q.before) || q.before < 0) { q.after = q.before; return q; }
            q.after = inspect ? q.before : NormalizeCondition(obj, GetWorkbenchRepairLimit(obj, stack->extra.get()));
            if (g_mcmSettings.enableWorkbenchMaterialRepair.load() && q.after > q.before + 0.001f) {
                q.costs = CalculateRepairCost(obj, stack, q.after - q.before);
                PlanMaterials(q);
            } else q.after = q.before;
            q.kits = BuildWorkbenchRepairKits(obj, stack, q.before, 0.0f);
            const float maximum = GetTargetMaxDurability(obj, stack);
            for (auto& kit : q.kits) {
                float after = std::round(std::min(kit.maxLimit, q.before + kit.repairPct) * maximum) / maximum;
                kit.repairPct = NormalizeCondition(obj, std::min(kit.maxLimit, after)) - q.before;
                kit.displayName += " x" + std::to_string(kit.count);
            }
            std::erase_if(q.kits, [](const auto& kit) { return !(kit.repairPct > 0); });
            return q;
        }

        void Present(const FUSIONHUD_Api& host)
        {
            auto& p = *panel;
            auto& q = p.quote;
            std::vector<FUSIONHUD_RepairCost> costs;
            std::vector<FUSIONHUD_RepairRow> rows;
            std::vector<FUSIONHUD_RepairWay> ways;
            auto label = LOC("$Repair");
            auto title = label + " " + Repair::GetSafeName(p.target.object, p.target.stack.get());
            int count = -1;
            if (p.kits) {
                for (const auto& kit : q.kits) {
                    rows.push_back({sizeof(FUSIONHUD_RepairRow), kit.displayName.c_str(), -1.f, 1, nullptr});
                    ways.push_back({sizeof(FUSIONHUD_RepairWay), q.before + kit.repairPct, 0, nullptr});
                }
            } else {
                for (std::size_t i = 0; i < q.costs.size(); ++i) {
                    const auto& c = q.costs[i];
                    costs.push_back({sizeof(FUSIONHUD_RepairCost), c.componentName.c_str(), c.requiredCount, q.have[i]});
                }
                rows.push_back({sizeof(FUSIONHUD_RepairRow), label.c_str(), q.after, q.affordable, nullptr});
                ways.push_back({sizeof(FUSIONHUD_RepairWay), q.after, std::uint32_t(costs.size()), costs.data()});
                if (!q.kits.empty()) {
                    count = 0;
                    for (const auto& kit : q.kits) count += kit.count;
                }
            }
            p.revision = ++serial;
            FUSIONHUD_RepairFrame frame{sizeof(frame), p.revision, title.c_str(), "", "", std::uint32_t(rows.size()),
                rows.data(), 1, q.before, count, ways.data()};
            frame.size = (std::min)(frame.size, host.repairFrameSize);
            std::string alternate;
            if (!p.kits && !q.missing.empty() && FUSIONHUD_HAS(FUSIONHUD_RepairFrame, &frame, alternateLabel)) {
                alternate = q.untag ? LOC("$CSF_UntagMissing") : LOC("$CSF_TagMissing");
                frame.alternateLabel = alternate.c_str();
            }
            SetConditionMarker(frame, p.target.object);
            host.repairShow(provider, &frame);
        }
    }

    void CloseFusionWorkbench()
    {
        if (!panel) return;
        ++previewEpoch;
        ResetPanel();
        if (auto* host = fusionhud::FindHost(); host && host->repairHide) host->repairHide(provider);
    }

    const Preview& RepairPreview(std::uintptr_t object, std::uintptr_t extra, float condition, bool bench)
    {
        static Preview cached;
        static std::chrono::steady_clock::time_point pendingUntil{};
        static std::uint64_t request{};
        static std::uintptr_t lastObject{}, lastExtra{};
        static std::uint64_t lastGeneration{}, lastEpoch{};
        static float lastCondition{};
        static bool lastBench{};
        static std::chrono::steady_clock::time_point next{};
        const auto generation = g_examineMenuGeneration.load();
        const auto epoch = previewEpoch.load();
        const auto now = std::chrono::steady_clock::now();
        if (object != lastObject || extra != lastExtra || generation != lastGeneration ||
            condition != lastCondition || bench != lastBench || epoch != lastEpoch) {
            const bool keepButtons = bench && lastBench && generation == lastGeneration && epoch == lastEpoch;
            lastObject = object;
            lastExtra = extra;
            lastGeneration = generation;
            lastCondition = condition;
            lastBench = bench;
            lastEpoch = epoch;
            // The game thread revalidates the selected stack and quote on every action.
            const auto tools = cached.tools;
            const auto available = cached.available;
            cached = {};
            pendingUntil = {};
            if (keepButtons) {
                cached.tools = tools;
                cached.available = available;
                pendingUntil = now + std::chrono::milliseconds(150);
            }
            next = {};
            ++request;
        }
        auto* tasks = F4SE::GetTaskInterface();
        if (tasks && now >= next) {
            next = now + std::chrono::seconds(1);
            tasks->AddTask([object, extra, generation, epoch, token = ++request, bench, tasks] {
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!player || generation != g_examineMenuGeneration.load() || !IsExamineMenuOpen() || panel) return;
                bool inspect{};
                auto target = SelectedEquipment(*player, inspect);
                if (!target || inspect == bench || reinterpret_cast<std::uintptr_t>(target->object) != object ||
                    reinterpret_cast<std::uintptr_t>(target->stack->extra.get()) != extra) return;
                const auto q = MakeQuote(*target, inspect);
                Preview view;
                view.available = q.after > q.before && q.affordable;
                view.missing = !q.missing.empty();
                view.untag = q.untag;
                for (const auto& kit : q.kits) view.tools += kit.count;
                auto* favorites = RE::FavoritesManager::GetSingleton();
                for (std::size_t i = 0; i < q.costs.size(); ++i) {
                    const auto& cost = q.costs[i];
                    const bool tagged = favorites && favorites->favoritedComponents.find(cost.componentForm) != favorites->favoritedComponents.end();
                    view.lines.push_back({cost.componentName, cost.requiredCount, q.have[i], tagged});
                }
                tasks->AddUITask([generation, epoch, token, view = std::move(view)] {
                    if (generation == g_examineMenuGeneration.load() && epoch == previewEpoch.load() && token == request) {
                        cached = view;
                        pendingUntil = {};
                    }
                });
            });
        }
        if (pendingUntil != std::chrono::steady_clock::time_point{} && now >= pendingUntil) {
            cached = {};
            pendingUntil = {};
        }
        return cached;
    }

    void RequestFusionWorkbench(std::uintptr_t expectedObject, std::uintptr_t expectedExtra, bool tools, bool tag, bool untag)
    {
        const auto generation = g_examineMenuGeneration.load();
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks) return;
        tasks->AddTask([generation, expectedObject, expectedExtra, tools, tag, untag] {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* host = fusionhud::FindHost();
            if (!player || !host || panel || generation != g_examineMenuGeneration.load() || !IsExamineMenuOpen()) return;
            if (!FUSIONHUD_HAS(FUSIONHUD_Api, host, repairFrameSize) || !host->repairShow || !host->repairHide ||
                host->repairFrameSize < offsetof(FUSIONHUD_RepairFrame, ways) + sizeof(FUSIONHUD_RepairFrame::ways)) {
                REX::WARN("[CSF-WB] Fusion HUD confirm panel unavailable");
                return;
            }
            bool inspect{};
            auto target = SelectedEquipment(*player, inspect);
            if (!target) {
                CS_LOG("[CSF-WB] No unambiguous workbench target");
                return;
            }
            if (!expectedObject && !inspect) return;
            if (expectedObject && (inspect || reinterpret_cast<std::uintptr_t>(target->object) != expectedObject ||
                reinterpret_cast<std::uintptr_t>(target->stack->extra.get()) != expectedExtra)) {
                CS_LOG("[CSF-R6] Workbench selection changed");
                return;
            }
            auto q = MakeQuote(*target, inspect);
            if (expectedObject && RepairMode()) {
                if (tag) {
                    if (!q.missing.empty() && q.untag == untag) ToggleRepairComponentsTag(q.missing, untag);
                    ++previewEpoch;
                    return;
                }
                if (!tools && (!(q.after > q.before) || !q.affordable)) return;
            } else if (tag || tools) return;
            const bool kits = tools || !(q.after > q.before);
            if (g_mcmSettings.enableLogging.load()) {
                REX::INFO("[CSF-WB] form={:08X} before={} after={} costs={} affordable={} kits={}",
                    target->object->GetFormID(), q.before, q.after, q.costs.size(), q.affordable, q.kits.size());
                for (std::size_t i = 0; i < q.costs.size(); ++i) {
                    REX::INFO("[CSF-WB] component={:08X} have={} need={}", q.costs[i].componentForm->GetFormID(),
                        q.have[i], q.costs[i].requiredCount);
                }
            }
            if (kits && q.kits.empty()) {
                RE::SendHUDMessage::ShowHUDMessage(inspect ? "$CSF_NoRepairToolsAvailable" : "$CSF_RepairMaxLimit", "UIActionDeny", true, true);
                return;
            }
            panel.emplace(Panel{*target, target->stack->extra, std::move(q), generation, 0, kits, inspect});
            if (!inspect && !BlockBenchInput())
                REX::WARN("[CSF-WB] R22 inventory input block unavailable");
            Present(*host);
        });
    }

    bool FusionWorkbenchAction(std::uint64_t revision, std::string_view action, std::uint32_t row)
    {
        if (!panel) return (revision >> 63) != 0;
        if (action == "closed" && (!revision || revision == panel->revision)) {
            ResetPanel();
            return true;
        }
        if (revision != panel->revision) return true;
        auto* host = fusionhud::FindHost();
        if (action == "alternate") {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!host || !player || !player->inventoryList || panel->kits || panel->inspect ||
                panel->quote.missing.empty() || !IsExamineMenuOpen() || panel->generation != g_examineMenuGeneration.load())
                return true;
            auto target = ConfirmSelection(*player, *panel);
            if (!target || !fusionframework::condition::SelectionIsCurrent(*target)) {
                CloseFusionWorkbench();
                return true;
            }
            auto current = MakeQuote(*target, false);
            if (current.before != panel->quote.before || current.after != panel->quote.after) {
                CloseFusionWorkbench();
                return true;
            }
            if (current.missing == panel->quote.missing && current.untag == panel->quote.untag)
                ToggleRepairComponentsTag(current.missing, current.untag);
            panel->quote = MakeQuote(*target, false);
            Present(*host);
            return true;
        }
        if (action == "kit" && host && !panel->kits && !panel->quote.kits.empty()) {
            panel->kits = true;
            Present(*host);
            return true;
        }
        auto p = std::move(*panel);
        auto* player = RE::PlayerCharacter::GetSingleton();
        std::optional<Selection> target;
        if (action == "repair" && IsExamineMenuOpen() && p.generation == g_examineMenuGeneration.load() &&
            player && player->inventoryList)
            target = ConfirmSelection(*player, p);
        CloseFusionWorkbench();
        if (!target || !IsExamineMenuOpen() || p.generation != g_examineMenuGeneration.load() ||
            !fusionframework::condition::SelectionIsCurrent(*target)) return true;
        auto q = MakeQuote(*target, p.inspect);
        if (q.before != p.quote.before) {
            REX::WARN("[CSF-WB] Cancel: quoted condition changed from {} to {}", p.quote.before, q.before);
            return true;
        }
        if (p.kits) {
            if (row >= p.quote.kits.size() || row >= q.kits.size()) return true;
            const auto& kit = q.kits[row];
            if (kit.kitForm != p.quote.kits[row].kitForm || kit.repairPct != p.quote.kits[row].repairPct) return true;
            q.after = q.before + kit.repairPct;
            const auto units = Repair::MaterialUnits(*player, kit.kitForm);
            if (!units || !(q.after > q.before)) return true;
            const auto written = fusionframework::condition::WriteCondition(*target, q.after);
            if (!written.applied) return true;
            RE::TESObjectREFR::RemoveItemData rm(kit.kitForm, 1);
            player->RemoveItem(rm);
            if (!Repair::VerifyRemoval(*player, kit.kitForm, units, written, q.before, q.after, true)) {
                RE::SendHUDMessage::ShowHUDMessage(GetGameSettingText("sCannotBuildMessage", "$CSF_RepairNoMaterials"), "UIActionDeny", true, true);
                return true;
            }
        } else if (row || !q.affordable || !p.quote.affordable || q.after != p.quote.after ||
            !std::equal(q.costs.begin(), q.costs.end(), p.quote.costs.begin(), p.quote.costs.end(),
                [](const auto& a, const auto& b) {
                    return a.componentForm == b.componentForm && a.requiredCount == b.requiredCount;
                })) {
            REX::WARN("[CSF-WB] Material quote changed, cancelled");
            return true;
        } else if (!SettleMaterials(*target, q, p.generation)) {
            RE::SendHUDMessage::ShowHUDMessage(GetGameSettingText("sCannotBuildMessage", "$CSF_RepairNoMaterials"), "UIActionDeny", true, true);
            return true;
        }
        ScriptEvents::Changed(player, target->object, target->stack.get(), q.before, q.after, p.kits ? "kit" : "workbench", true);
        for (auto& item : player->inventoryList->data) {
            if (item.object != target->object) continue;
            NotifyInventoryItemChanged(&item);
            break;
        }
        CS_LOG("[CSF-WB] repaired form={:08X} kit={} before={} after={}",
            target->object->GetFormID(), p.kits, q.before, q.after);
        RE::SendHUDMessage::ShowHUDMessage(p.kits ? "$CSF_ToolRepairDone" : "$CSF_RepairSuccess", nullptr, true, true);
        return true;
    }

    void ExecuteWorkbenchRepairFromUI() {
        if (IsRobotWorkbenchContext()) return;
        if (!ConditionSystem::g_mcmSettings.enableWorkbenchMaterialRepair.load()) return;

        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList) return;

        std::optional<fusionframework::condition::EquipmentSelection> target;
        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            target = g_pendingRepairTarget;
        }

        if (!target || !fusionframework::condition::SelectionIsCurrent(*target)) return;
        auto* pObj = target->object;
        if (!IsWorkbenchRepairTargetSupported(pObj)) return;
        auto* pRealStack = target->stack.get();


        float currentHealthPct = ConditionSystem::GetVisualDurabilityPercent(pObj, pRealStack);
        float maxRepairLimit = ConditionSystem::GetWorkbenchRepairLimit(pObj, pRealStack->extra.get());

        if (currentHealthPct >= maxRepairLimit - 0.001f) {
            RE::SendHUDMessage::ShowHUDMessage(GetGameSettingText("sNoNeedToRepairMessage", "$CSF_RepairMaxLimit"), "UIActionDeny", true, true);
            return;
        }

        Quote q;
        q.before = currentHealthPct;
        q.after = NormalizeCondition(pObj, maxRepairLimit);
        q.costs = CalculateRepairCost(pObj, pRealStack, maxRepairLimit - currentHealthPct);
        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            if (!std::equal(q.costs.begin(), q.costs.end(), g_pendingCosts.begin(), g_pendingCosts.end(),
                [](const auto& a, const auto& b) {
                    return a.componentForm == b.componentForm && a.requiredCount == b.requiredCount;
                })) return;
        }
        PlanMaterials(q);
        if (!SettleMaterials(*target, q, g_examineMenuGeneration.load())) {
            RE::SendHUDMessage::ShowHUDMessage(GetGameSettingText("sCannotBuildMessage", "$CSF_RepairNoMaterials"), "UIActionDeny", true, true);
            return;
        }
        ScriptEvents::Changed(player, pObj, target->stack.get(), q.before, q.after, "workbench", true);

        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            g_pendingCosts.clear();
            g_pendingKits.clear();
            g_pendingRepairTarget = {};
        }

        for (auto& item : player->inventoryList->data) {
            if (item.object == pObj) {
                NotifyInventoryItemChanged(&item);
                break;
            }
        }
        
        // 发送纯净的文字提示；AS3 会负责播放维修完成 UI 音效。
        RE::SendHUDMessage::ShowHUDMessage("$CSF_RepairSuccess", nullptr, true, true);

        auto ui = RE::UI::GetSingleton();
        auto menu = ui ? ui->GetMenu("ExamineMenu") : nullptr;
        if (menu && menu->uiMovie) {
            // 调用 AS3 的刷新函数，那个函数现在自带发声功能！
            menu->uiMovie->Invoke("root.RefreshAfterRepair", nullptr, nullptr, 0);
        }
    }

    void ExecuteWorkbenchRepairKitFromUI(std::uint16_t a_kitID)
    {
        if (IsRobotWorkbenchContext()) return;
        if (!ConditionSystem::g_mcmSettings.enableRepairKits.load()) return;

        auto player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->inventoryList || a_kitID == 0) return;

        std::optional<fusionframework::condition::EquipmentSelection> target;
        WorkbenchRepairKitOption kitOption;
        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            target = g_pendingRepairTarget;
            auto it = std::find_if(g_pendingKits.begin(), g_pendingKits.end(), [a_kitID](const auto& option) {
                return option.id == a_kitID;
            });
            if (it == g_pendingKits.end()) return;
            kitOption = *it;
        }

        if (!target || !fusionframework::condition::SelectionIsCurrent(*target)) return;
        auto* pObj = target->object;
        if (!IsWorkbenchRepairTargetSupported(pObj)) return;
        auto* pRealStack = target->stack.get();

        if (!kitOption.kitForm) return;

        const auto units = Repair::MaterialUnits(*player, kitOption.kitForm);
        if (!units) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_NoRepairToolsAvailable", "UIActionDeny", true, true);
            return;
        }

        float currentHealthPct = ConditionSystem::GetVisualDurabilityPercent(pObj, pRealStack);
        float finalLimit = ConditionSystem::GetRepairKitLimit(kitOption.maxLimit);
        if (currentHealthPct >= finalLimit - 0.001f) {
            RE::SendHUDMessage::ShowHUDMessage(GetGameSettingText("sNoNeedToRepairMessage", "$CSF_RepairMaxLimit"), "UIActionDeny", true, true);
            return;
        }

        float targetMax = GetTargetMaxDurability(pObj, pRealStack);
        float newTotal = std::min(finalLimit, currentHealthPct + kitOption.repairPct);
        float alignedPercent = newTotal;
        if (targetMax > 0.0f) {
            alignedPercent = std::round(newTotal * targetMax) / targetMax;
            if (alignedPercent > finalLimit) alignedPercent = finalLimit;
        }

        const auto selected = SelectFrameworkStack(*player, pObj, pRealStack);
        const auto applied = ConditionSystem::NormalizeCondition(pObj, alignedPercent);
        if (!selected || selected->stack.get() != pRealStack || selected->health != currentHealthPct ||
            !(applied > currentHealthPct)) return;
        const auto written = fusionframework::condition::WriteCondition(*selected, applied);
        if (!written.applied) return;
        RE::TESObjectREFR::RemoveItemData rmData(kitOption.kitForm, 1);
        player->RemoveItem(rmData);
        const bool settled = Repair::VerifyRemoval(*player, kitOption.kitForm, units, written, currentHealthPct, applied, true);
        if (settled) ScriptEvents::Changed(player, pObj, selected->stack.get(), currentHealthPct, applied, "kit", true);

        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            g_pendingCosts.clear();
            g_pendingKits.clear();
            g_pendingRepairTarget = {};
        }

        for (auto& item : player->inventoryList->data) {
            if (item.object == pObj) {
                NotifyInventoryItemChanged(&item);
                break;
            }
        }

        if (!settled) return;
        RE::SendHUDMessage::ShowHUDMessage("$CSF_ToolRepairDone", nullptr, true, true);

        auto ui = RE::UI::GetSingleton();
        auto menu = ui ? ui->GetMenu("ExamineMenu") : nullptr;
        if (menu && menu->uiMovie) {
            Scaleform::GFx::Value args[1];
            args[0] = static_cast<double>(alignedPercent * 100.0f);
            menu->uiMovie->Invoke("root.RefreshAfterRepairToPercent", nullptr, args, 1);
        }
    }
    
    class RepairConfirmCallback : public RE::IMessageBoxCallback {
    public:
        virtual void operator()(std::uint8_t a_buttonIdx) override {
            if (a_buttonIdx == 0) {
                ConditionSystem::Workbench::ExecuteWorkbenchRepairFromUI();
            }
        }
    };

    void ShowRepairConfirmBox() {
        if (IsRobotWorkbenchContext()) return;
        if (!ConditionSystem::g_mcmSettings.enableWorkbenchMaterialRepair.load()) return;

        std::string bodyText = LOC("$REPAIR WITH") + "\n\n";
        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            if (g_pendingCosts.empty()) return;

            for (const auto& mat : g_pendingCosts) {
                std::uint32_t playerHas = GetPlayerMaterialCount(mat.componentForm);
                bodyText += mat.componentName + " (" + std::to_string(playerHas) + "/" + std::to_string(mat.requiredCount) + ")\n";
            }
        }

        auto msgMgr = RE::MessageMenuManager::GetSingleton();
        if (msgMgr) {
            auto callback = new RepairConfirmCallback();
            auto titleText = LOC("$Repair");
            auto btn1Text = LOC("$Confirm");
            auto btn2Text = LOC("$Cancel");
            msgMgr->Create(titleText.c_str(), bodyText.c_str(), callback, static_cast<RE::WARNING_TYPES>(0), btn1Text.c_str(), btn2Text.c_str());
        }
    }

    class RepairKitConfirmCallback : public RE::IMessageBoxCallback {
    public:
        virtual void operator()(std::uint8_t a_buttonIdx) override {
            if (a_buttonIdx == 0) {
                ConditionSystem::Workbench::ExecuteWorkbenchRepairKitFromUI(g_pendingConfirmKitID);
            }
            g_pendingConfirmKitID = 0;
        }
    };

    void ShowRepairKitConfirmBox(std::uint16_t a_kitID)
    {
        if (IsRobotWorkbenchContext()) return;
        if (!ConditionSystem::g_mcmSettings.enableRepairKits.load()) return;

        WorkbenchRepairKitOption kitOption;
        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            auto it = std::find_if(g_pendingKits.begin(), g_pendingKits.end(), [a_kitID](const auto& option) {
                return option.id == a_kitID;
            });
            if (it == g_pendingKits.end()) return;
            kitOption = *it;
        }

        g_pendingConfirmKitID = a_kitID;

        std::string bodyText = LOC("$REPAIR WITH") + "\n\n";
        bodyText += kitOption.displayName + " x" + std::to_string(kitOption.count);

        auto msgMgr = RE::MessageMenuManager::GetSingleton();
        if (msgMgr) {
            auto callback = new RepairKitConfirmCallback();
            auto titleText = LOC("$Repair");
            auto btn1Text = LOC("$Confirm");
            auto btn2Text = LOC("$Cancel");
            msgMgr->Create(titleText.c_str(), bodyText.c_str(), callback, static_cast<RE::WARNING_TYPES>(0), btn1Text.c_str(), btn2Text.c_str());
        }
    }

    class RepairKitListCallback : public RE::IMessageBoxCallback {
    public:
        explicit RepairKitListCallback(std::uint16_t a_page) :
            page(a_page)
        {}

        virtual void operator()(std::uint8_t a_buttonIdx) override {
            std::vector<WorkbenchRepairKitOption> kits;
            {
                std::lock_guard<std::mutex> lock(s_costMutex);
                kits = g_pendingKits;
            }

            const std::size_t start = static_cast<std::size_t>(page) * kRepairKitButtonsPerPage;
            if (a_buttonIdx < kRepairKitButtonsPerPage) {
                const std::size_t kitIndex = start + a_buttonIdx;
                if (kitIndex < kits.size()) {
                    ConditionSystem::Workbench::ExecuteWorkbenchRepairKitFromUI(kits[kitIndex].id);
                }
                return;
            }

            if (a_buttonIdx == 2 && start + kRepairKitButtonsPerPage < kits.size()) {
                ConditionSystem::Workbench::ShowRepairKitListBox(page + 1);
            }
        }

    private:
        std::uint16_t page{ 0 };
    };

    void ShowRepairKitListBox(std::uint16_t a_page, std::uint32_t a_formID, bool a_isEquipped, std::uint32_t a_exactStackIndex)
    {
        if (IsRobotWorkbenchContext()) return;
        if (!ConditionSystem::g_mcmSettings.enableRepairKits.load()) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_NoRepairToolsAvailable", "UIActionDeny", true, true);
            return;
        }

        if (!RefreshPendingWorkbenchRepairKits(a_formID, a_isEquipped, a_exactStackIndex)) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_NoRepairToolsAvailable", "UIActionDeny", true, true);
            return;
        }

        std::vector<WorkbenchRepairKitOption> kits;
        {
            std::lock_guard<std::mutex> lock(s_costMutex);
            kits = g_pendingKits;
        }

        if (kits.empty()) {
            RE::SendHUDMessage::ShowHUDMessage("$CSF_NoRepairToolsAvailable", "UIActionDeny", true, true);
            return;
        }

        const std::uint16_t maxPage = static_cast<std::uint16_t>((kits.size() - 1) / kRepairKitButtonsPerPage);
        if (a_page > maxPage) a_page = 0;

        const std::size_t start = static_cast<std::size_t>(a_page) * kRepairKitButtonsPerPage;
        const bool hasFirst = start < kits.size();
        const bool hasSecond = start + 1 < kits.size();
        const bool hasNext = start + kRepairKitButtonsPerPage < kits.size();

        std::string bodyText = LOC("$CSF_RepairTools");
        bodyText += "\n";
        bodyText += std::to_string(a_page + 1) + "/" + std::to_string(maxPage + 1);

        std::string btn1 = hasFirst ? kits[start].displayName + " x" + std::to_string(kits[start].count) : LOC("$Cancel");
        std::string btn2 = hasSecond ? kits[start + 1].displayName + " x" + std::to_string(kits[start + 1].count) : LOC("$Cancel");
        std::string btn3 = hasNext ? LOC("$NEXT") : LOC("$Cancel");
        std::string btn4 = LOC("$Cancel");

        auto msgMgr = RE::MessageMenuManager::GetSingleton();
        if (msgMgr) {
            auto callback = new RepairKitListCallback(a_page);
            auto titleText = LOC("$Repair");
            msgMgr->Create(
                titleText.c_str(),
                bodyText.c_str(),
                callback,
                static_cast<RE::WARNING_TYPES>(0),
                btn1.c_str(),
                btn2.c_str(),
                btn3.c_str(),
                btn4.c_str());
        }
    }

    void ToggleRepairComponentsTag(const std::vector<RE::TESBoundObject*>& missing, bool untag)
    {
        auto* favorites = RE::FavoritesManager::GetSingleton();
        if (!favorites || IsRobotWorkbenchContext() || !g_mcmSettings.enableWorkbenchMaterialRepair.load()) return;
        auto& tagged = favorites->favoritedComponents;
        for (auto* component : missing) {
            auto it = tagged.find(component);
            if (untag) {
                if (it != tagged.end()) tagged.erase(it);
            } else if (it == tagged.end()) {
                RE::BSTTuple<const RE::TESBoundObject* const, std::uint32_t> entry{ component, 1u };
                tagged.insert(entry);
            }
        }
        CS_LOG("[CSF-WB] missing={} tagged={}", missing.size(), !untag);
    }
}
