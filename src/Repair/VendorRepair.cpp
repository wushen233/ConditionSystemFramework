#include "pch.h"
#include "../PapyrusEvents.h"
#include "VendorRepair.h"
#include "../InspectRepair.h"
#include <RE/T/TESFurniture.h>
#include <RE/M/MenuTopicManager.h>
#include "../ConditionCore.h"
#include "../ConditionHooks.h"
#include "../ProfileManager.h"
#include "../Translation.h"
#include <fusionframework/Condition.h>
#include <fusionframework/VendorRules.h>
#include <fusionframework/ServiceEconomyAPI.h>
#include <fusionframework/Translations.h>
#include <fusionui/Keybindings.h>
#include <algorithm>
#include <array>
#include <RE/P/PipboyInventoryUtils.h>
#include <RE/B/BGSInventoryItemUtils.h>
#include <chrono>
#include <cmath>
#include <charconv>
#include <mutex>
#include <fstream>
#include "VendorPatches.h"
#include "../ClassificationManager.h"
#include "AlignmentRates.h"
#include <RE/T/TESGlobal.h>
#include <unordered_map>
#include "../FusionSettings.h"
#include <RE/A/AIFormulas.h>
#include <RE/A/ActorValue.h>
#include <RE/T/TESClass.h>
#include <RE/T/TESNPC.h>

namespace ConditionSystem::VendorRepair {
    namespace {
        constexpr char provider[] = "ConditionSystemFramework";
        constexpr char binding[] = "VendorRepair";
        constexpr std::uint64_t tag = 1ULL << 62;
        const FUSIONHUD_Api* hud{};
        std::uint64_t serial{}, active{};


        struct Prompt {
            std::uint32_t id{};
            std::chrono::steady_clock::time_point checked{};
            std::string chord;
            bool pending{};
        };
        std::mutex promptMutex;
        Prompt prompt;

        RE::NiPointer<RE::TESObjectREFR> Pick()
        {
            // Same activation target as Fusion HUD's AidUse, including controller targeting.
            static REL::Relocation<void**> caster{ REL::VariantID{ 1261078, 4797738 } };
            static REL::Relocation<RE::ObjectRefHandle* (*)(void*, RE::ObjectRefHandle*)> pick{
                REL::VariantID{ 345895, 2219544 } };
            if (!*caster) return {};
            RE::ObjectRefHandle handle;
            auto* result = pick(*caster, &handle);
            return result ? result->get() : RE::NiPointer<RE::TESObjectREFR>{};
        }

        const VendorPatches& Patches()
        {
            static const auto patches = [] {
                VendorPatches result;
                const std::filesystem::path root("Data/F4SE/Plugins/ConditionSystemFramework/Repair");
                nlohmann::json groups;
                try {
                    std::ifstream social(root / "VendorSocial.json");
                    if (social) groups = nlohmann::json::parse(social, nullptr, true, true).at("Groups");
                } catch (const std::exception& e) {
                    REX::WARN("[CSF][VendorPatch] social groups: {}", e.what());
                }
                try {
                    result.Load(root / "VendorPatches", groups, ParseFormID, [](const auto& file, const char* error) {
                        if (error) REX::WARN("[CSF][VendorPatch] skipped {}: {}", file.filename().string(), error);
                        else CS_LOG("[CSF][VendorPatch] loaded {}", file.filename().string());
                    });
                } catch (const std::exception& e) {
                    REX::WARN("[CSF][VendorPatch] {}", e.what());
                }
                return result;
            }();
            return patches;
        }

        Service Rules(RE::Actor& actor, bool promptOnly)
        {
            constexpr auto path = "Data/F4SE/Plugins/ConditionSystemFramework/Repair/VendorServices.json";
            try {
                static nlohmann::json config;
                static std::filesystem::file_time_type stamp;
                static bool missing{};
                if (!std::filesystem::exists(path)) {
                    if (!missing) REX::WARN("[CSF][VendorService] missing {}, service disabled", path);
                    missing = true;
                    return Service{.enabled = false};
                }
                const auto modified = std::filesystem::last_write_time(path);
                if (missing || !promptOnly || config.is_null() || modified != stamp) {
                    std::ifstream file(path);
                    config = nlohmann::json::parse(file, nullptr, true, true);
                    stamp = modified;
                    missing = false;
                }
                auto* base = actor.GetObjectReference();
                const auto* npc = base ? base->As<RE::TESNPC>() : nullptr;
                const auto profession = npc && npc->cl ? npc->cl->GetFormID() : 0;
                const auto faction = actor.vendorFaction ? actor.vendorFaction->GetFormID() : 0;
                const auto id = base ? base->GetFormID() : 0;
                const auto rule = ResolveService(config, profession, faction, id, actor.GetFormID(), ParseFormID, Patches().rules);
                if (!promptOnly)
                    CS_LOG("[CSF][VendorService] ref={:08X} base={:08X} class={:08X} faction={:08X} enabled={} skill={} pricePercent={} weapons={} armor={} apparel={}",
                        actor.GetFormID(), id, profession, faction, rule.enabled, rule.skill, rule.pricePercent, rule.weapons, rule.armor, rule.apparel);
                return rule;
            } catch (const std::exception& error) {
                REX::WARN("[CSF][VendorService] {}: {}", path, error.what());
                return Service{.enabled = false};
            }
        }

        const fusionframework::economy::API* Economy()
        {
            using namespace fusionframework::economy;
            static const API* api = []() -> const API* {
                const auto module = ::GetModuleHandleW(L"FusionFramework.dll");
                const auto get = module ? reinterpret_cast<GetAPI>(::GetProcAddress(module, kExport)) : nullptr;
                const auto* result = Resolve(get);
                if (!result) {
                    REX::WARN("[CSF][VendorEconomy] API unavailable, using local rules");
                    return nullptr;
                }
                REX::INFO("[CSF][VendorEconomy] API version={}", result->version);
                return result;
            }();
            return api;
        }

        namespace economy = fusionframework::economy;
        struct ReputationPolicy {
            AlignmentRates<16> rates;
            using Mapping = std::unordered_map<std::uint32_t, const RE::TESGlobal*>;
            Mapping classes, factions, actors, references;

            explicit ReputationPolicy(const nlohmann::json& config) : rates(config.at("ReputationPercent"))
            {
                const auto& groups = config.at("Groups");
                if (!groups.is_object()) throw std::invalid_argument("Expected reputation groups");
                std::map<std::string, const RE::TESGlobal*> globals;
                for (const auto& [name, group] : groups.items()) {
                    const auto id = ParseFormID("REPUTATION.esm|" + group.at("Global").get<std::string>());
                    auto* form = id ? RE::TESForm::GetFormByID(id) : nullptr;
                    const auto* global = form ? form->As<RE::TESGlobal>() : nullptr;
                    const auto* editor = global ? global->formEditorID.c_str() : nullptr;
                    if (!editor || "RPTN_AlignmentIndex_" + name != editor) {
                        if (form) REX::WARN("[CSF][VendorSocial] mismatched global {}", name);
                        continue;
                    }
                    globals[name] = global;
                    for (const auto& faction : group.at("VendorFactions").get<std::vector<std::string>>()) {
                        const auto key = ParseFormID(faction);
                        if (key && !factions.emplace(key, global).second)
                            throw std::invalid_argument("Duplicate vendor faction " + faction);
                    }
                }
                for (const auto& [scope, entries] : Patches().affiliations) {
                    auto& map = scope == "Classes" ? classes : scope == "Factions" ? factions :
                        scope == "Actors" ? actors : references;
                    for (const auto& [key, name] : entries) map[key] = globals[name];
                }
            }
        };

        std::optional<ReputationPolicy> reputation;

        float ReputationIndex(const economy::Context& context) noexcept
        {
            if (!reputation) return -1;
            const RE::TESGlobal* value = nullptr;
            const auto match = [&](const ReputationPolicy::Mapping& map, std::uint32_t id) {
                if (const auto it = map.find(id); it != map.end()) value = it->second;
            };
            match(reputation->classes, context.profession);
            match(reputation->factions, context.vendorFaction);
            match(reputation->actors, context.actorBase);
            match(reputation->references, context.vendor);
            return value ? value->GetValue() : -1;
        }

        std::uint32_t ReputationBasis(const economy::Context* context) noexcept
        {
            if (!reputation || !context || context->size < sizeof(economy::Context) || context->service != economy::kRepair)
                return economy::kNeutral;
            const auto alignment = ReputationIndex(*context);
            const int percent = FusionSettings::Reputation().Percent(alignment, reputation->rates.Rate(alignment));
            return percent < 0 ? economy::kNeutral : static_cast<std::uint32_t>(percent * 100);
        }

        void RegisterReputation(const economy::API& api)
        {
            try {
                std::ifstream file("Data/F4SE/Plugins/ConditionSystemFramework/Repair/VendorSocial.json");
                if (!file || !api.add) return;
                const auto config = nlohmann::json::parse(file, nullptr, true, true);
                if (!config.at("Enabled").get<bool>()) return;
                reputation.emplace(config);
                CS_LOG("[CSF][VendorSocial] mapped factions={}", reputation->factions.size());
                if (reputation->factions.empty() && reputation->actors.empty() && reputation->references.empty() && reputation->classes.empty()) return;
                if (!api.add("ConditionSystemFramework.Reputation", 100, ReputationBasis)) {
                    reputation.reset();
                    REX::WARN("[CSF][VendorSocial] registration failed");
                }
            } catch (const std::exception& e) {
                REX::WARN("[CSF][VendorSocial] {}", e.what());
            }
        }

        bool Available(RE::TESObjectREFR* ref, Service* output, int* skill = nullptr)
        {
            auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!actor || !player || actor == player || actor->IsDisabled() || actor->IsDeleted() ||
                player->IsInCombat() || player->actorDoingPlayerCommand.get() ||
                !fusionframework::vendors::quicktrade::CanTrade(actor->lifeState) ||
                (actor->niFlags.flags & (1u << 26)) || actor->GetCurrentScene() ||
                actor->IsInCombat() || actor->GetHostileToActor(player)) return false;
            // Actor::CalculateOffersServices, as used by Fusion Framework QuickTrade.
            static REL::Relocation<bool (*)(RE::Actor*)> offers{ REL::VariantID{ 870693, 2230004 } };
            if (!offers(actor)) return false;
            auto rule = Rules(*actor, !output);
            if (!rule.available()) return false;
            if (const auto* api = Economy()) {
                static std::once_flag registration;
                std::call_once(registration, RegisterReputation, std::cref(*api));
                auto* base = actor->GetObjectReference();
                const auto* npc = base ? base->As<RE::TESNPC>() : nullptr;
                const fusionframework::economy::Context context{
                    .service = fusionframework::economy::kRepair,
                    .player = player->GetFormID(),
                    .vendor = actor->GetFormID(),
                    .actorBase = base ? base->GetFormID() : 0u,
                    .vendorFaction = actor->vendorFaction ? actor->vendorFaction->GetFormID() : 0u,
                    .profession = npc && npc->cl ? npc->cl->GetFormID() : 0u,
                    .skill = static_cast<std::uint32_t>(rule.skill)
                };
                rule.fees.serviceBasis = api->evaluate(&context);
                const float alignment = ReputationIndex(context);
                if (reputation)
                    rule.reputationPercent = FusionSettings::Reputation().Percent(alignment, reputation->rates.Rate(alignment));
                if (output) CS_LOG("[CSF][VendorEconomy] vendor={:08X} basis={} alignment={} reputationBasis={}", context.vendor, rule.fees.serviceBasis, alignment, ReputationBasis(&context));
                if (!rule.fees.serviceBasis) return false;
            }
            if (skill) *skill = static_cast<int>(rule.skill);
            if (output) {
                *output = rule;
                const auto doc = FusionSettings::Snapshot();
                auto& fees = output->fees;
                const auto setting = [&](const char* key, int fallback, int low, int high) {
                    return static_cast<int>(std::clamp<std::int64_t>(doc->GetInt("Mechanics", key, fallback), low, high));
                };
                fees.rate = setting("iVendorValueRate", 200, 1, 500);
                fees.minimum = setting("iVendorMinimum", 1, 1, 100);
                fees.premium = setting("iVendorPremium", 0, 0, 100);
                if (doc->GetBool("Mechanics", "bVendorBarter", false)) {
                    const auto* values = RE::ActorValue::GetSingleton();
                    if (!values || !values->charisma) return false;
                    const float charisma = player->GetActorValue(*values->charisma);
                    const float buy = RE::AIFormulas::GetBarterValue(100.0f, charisma, false, actor);
                    if (!std::isfinite(buy) || buy <= 0 || buy > 10000) {
                        REX::WARN("[CSF][VendorFees] invalid buy price {}", buy);
                        return false;
                    }
                    fees.barterBasis = std::max(1, static_cast<int>(std::lround(buy * 100)));
                    CS_LOG("[CSF][VendorFees] charisma={} buy100={}", charisma, buy);
                }
                CS_LOG("[CSF][VendorFees] rate={} minimum={} premium={} barterBasis={}",
                    fees.rate, fees.minimum, fees.premium, fees.barterBasis);
            }
            return rule.available();
        }

        bool InDialogue()
        {
            auto* ui = RE::UI::GetSingleton();
            auto* topics = RE::MenuTopicManager::GetSingleton();
            return !ui || ui->GetMenuOpen("DialogueMenu") || (topics && topics->menuOpen);
        }

        bool RepairBench(const RE::TESObjectREFR& ref)
        {
            if (!g_mcmSettings.enableWorkbenchMaterialRepair.load() && !g_mcmSettings.enableRepairKits.load()) return false;
            auto* base = ref.GetObjectReference();
            const auto* furniture = base ? base->As<RE::TESFurniture>() : nullptr;
            using Type = RE::WorkbenchData::Type;
            return furniture && (furniture->wbData.type == Type::kWeapons || furniture->wbData.type == Type::kArmor);
        }

        bool CanEnterBench(RE::TESObjectREFR& ref)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            return player && !player->actorDoingPlayerCommand.get() && !player->IsInCombat() &&
                   !ref.IsDisabled() && !ref.IsDeleted() && RepairBench(ref);
        }

        std::string ServiceChord()
        {
            const auto [key, mods] = fusionui::keys::CurrentHotkey(provider, binding);
            if (!key) return {};
            fusionui::keys::Binding b{};
            b.key = fusionui::keys::FromKeyCode(key);
            b.modifiers = mods;
            return fusionui::keys::ChordName(b);
        }

        void CheckPrompt(std::uint32_t id)
        {
            const auto ref = Pick();
            std::string chord;
            if (ref && ref->GetFormID() == id && !InDialogue() && Available(ref.get(), nullptr))
                chord = ServiceChord();
            std::lock_guard lock(promptMutex);
            prompt = { id, std::chrono::steady_clock::now(), std::move(chord), false };
        }

        struct Candidate {
            RE::TESBoundObject* object;
            RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> stack;
            std::uint32_t index;
            std::string name;
            std::array<float, 6> resist{};
            std::int32_t value{};
        };
        struct Quote {
            std::string name, price;
            float threshold;
            std::int64_t cost;
            std::int32_t fullValue;
            RE::TESBoundObject* object;
            RE::BSTSmartPointer<RE::ExtraDataList> extra;
            float condition;
            std::array<float, 6> resist;
            std::uint32_t count;
            bool equipped;
            std::uint32_t index;
            fusionframework::condition::EquipmentSelection selection;
        };

        std::vector<Quote> displayed;
        Service displayedRule;
        RE::ObjectRefHandle merchant;
        std::atomic_bool pollRepair{};
        RE::ObjectRefHandle pendingRepair;
        std::chrono::steady_clock::time_point switchDeadline;
        float switchDistance{};

        float initialDistance{};
        std::uint32_t quotedChest{};

        bool InRange(RE::PlayerCharacter& player, RE::TESObjectREFR& ref)
        {
            if (!ref.Is3DLoaded() || !ref.GetParentCell() || !player.GetParentCell()) return false;
            if (ref.GetParentCell() != player.GetParentCell() &&
                (!ref.GetWorldSpace() || ref.GetWorldSpace() != player.GetWorldSpace())) return false;
            return InServiceRange(initialDistance, player.GetPosition().GetDistance(ref.GetPosition()));
        }

        bool Accepts(const Service& rule, RE::TESBoundObject* object, RE::ExtraDataList* extra)
        {
            if (auto* weapon = object->As<RE::TESObjectWEAP>()) {
                if (!rule.weapons || !g_mcmSettings.enableWeaponCondition.load() || GetProfileForWeapon(weapon, extra).isExcluded) return false;
            } else if (auto* armor = object->As<RE::TESObjectARMO>()) {
                if (!(armor->armorData.rating > 0 ? rule.armor : rule.apparel) ||
                    !g_mcmSettings.enableArmorCondition.load() || GetProfileForArmor(armor, extra).isExcluded) return false;
            } else return false;
            std::optional<std::vector<std::string>> categories;
            return rule.accepts(
                [&](const auto& key) { return ParseFormID(key) == object->GetFormID(); },
                [&](const auto& key) { return HasKeywordString(object, extra, key); },
                [&](const auto& key) {
                    if (!categories) categories = Classification::GetCategories(object, extra);
                    return std::ranges::find(*categories, key) != categories->end();
                });
        }

        std::vector<Quote> Quotes(RE::PlayerCharacter& player, std::uint32_t vendor, const Service& rule)
        {
            std::vector<Candidate> candidates;
            const bool audit = g_mcmSettings.enableLogging.load();
            const auto skip = [audit](RE::TESBoundObject* object, std::uint32_t index, const char* reason, float health = -1.0f) {
                if (audit && object->Is(RE::ENUM_FORM_ID::kWEAP))
                    REX::INFO("[CSF][VendorSkip] form={:08X} index={} reason={} health={:.7f}", object->GetFormID(), index, reason, health);
            };
            {
                RE::BSAutoReadLock lock{ player.inventoryList->rwLock };
                for (auto& item : player.inventoryList->data) {
                    auto* object = item.object;
                    if (!object || !(object->Is(RE::ENUM_FORM_ID::kWEAP) || object->Is(RE::ENUM_FORM_ID::kARMO))) continue;
                    std::uint32_t index = 0;
                    for (auto stack = item.stackData; stack; stack = stack->nextStack, ++index) {
                        if (stack->count <= 0) continue;
                        const auto* name = item.GetDisplayFullName(index);
                        candidates.push_back({ object, stack, index, name ? name : "" });
                        if (!stack->extra) candidates.back().value = item.GetInventoryValue(index, false);
                        {
                            RE::BSScrapArray<RE::BSTTuple<std::uint32_t, float>> parts;
                            if (object->Is(RE::ENUM_FORM_ID::kARMO))
                                RE::PipboyInventoryUtils::FillResistTypeInfo(item, stack.get(), parts, 1.0f);
                            else if (GetItemFlags(object).enableDurabilitySystem)
                                RE::PipboyInventoryUtils::FillDamageTypeInfo(item, stack.get(), parts);
                            auto& resist = candidates.back().resist;
                            for (const auto& part : parts)
                                if (part.first >= 1 && part.first <= resist.size() && std::isfinite(part.second))
                                    resist[part.first - 1] += part.second;
                        }
                    }
                }
            }
            std::vector<Quote> rows;
            for (const auto& entry : candidates) {
                const auto flags = GetItemFlags(entry.object);
                if (!flags.enableDurabilitySystem || !flags.showDurabilityUI) { skip(entry.object, entry.index, "classification"); continue; }
                const auto selected = fusionframework::condition::SelectEquipment(player, entry.object, entry.index);
                if (!selected || selected->stack.get() != entry.stack.get() || !selected->count) { skip(entry.object, entry.index, "selection"); continue; }
                const float health = selected->health;
                if (!std::isfinite(health) || health < 0 || health > 2) { skip(entry.object, entry.index, "outside-repair-range", health); continue; }
                auto* extra = entry.stack->extra.get();
                if (!extra && health < 1) { skip(entry.object, entry.index, "missing-extra", health); continue; }
                if (!Accepts(rule, entry.object, extra)) { skip(entry.object, entry.index, "service-scope", health); continue; }
                const auto value = extra ? Hooks::UndamagedValue(entry.object, *extra) : entry.value;
                const auto price = Price(value, health, selected->count, rule);
                auto name = entry.name.empty() ? LOC("$CSF_UnnamedItem") : entry.name;
                if (name.starts_with('$')) name = LOC(name);
                const auto threshold = ConditionMarkerThreshold(entry.object);
                rows.push_back({ std::move(name), price ? std::to_string(price) : std::string{}, threshold, price, value, entry.object, entry.stack->extra, health, entry.resist, selected->count, entry.stack->IsEquipped(), entry.index, *selected });
                if (g_mcmSettings.enableLogging.load())
                    REX::INFO("[CSF][VendorQuote] vendor={:08X} form={:08X} index={} before={:.7f} base={} price={} count={} equipped={} weapon={}",
                        vendor, entry.object->GetFormID(), entry.index, health, value, price, selected->count, rows.back().equipped, entry.object->Is(RE::ENUM_FORM_ID::kWEAP));
            }
            std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.condition < b.condition; });
            return rows;
        }

        void Checkout(RE::PlayerCharacter& player, RE::Actor& vendor, std::span<const std::uint32_t> ids, const Service& rule)
        {
            using namespace fusionframework::condition;
            auto* currency = RE::TESForm::GetFormByID(0xF);
            if (!currency) return;
            if (rule != displayedRule) {
                REX::WARN("[CSF][VendorPay] service changed, refreshing quote");
                return;
            }
            const float target = RepairTarget(rule.skill);
            auto* faction = vendor.vendorFaction;
            auto* chest = faction ? faction->vendorData.merchantContainer : nullptr;
            if (!chest || chest == &player || chest->IsDeleted() || chest->GetFormID() != quotedChest) {
                REX::WARN("[CSF][VendorPay] missing or changed merchant chest vendor={:08X}", vendor.GetFormID());
                return;
            }
            const auto balance = [&](RE::TESObjectREFR& owner) {
                std::uint32_t caps{};
                owner.GetItemCount(caps, currency, false);
                return static_cast<std::int64_t>(caps);
            };
            const auto transfer = [&](RE::TESObjectREFR& from, RE::TESObjectREFR& to, std::int64_t amount) {
                RE::TESObjectREFR::RemoveItemData payment(currency, static_cast<std::int32_t>(amount));
                payment.reason = RE::ITEM_REMOVE_REASON::kStoreContainer;
                payment.otherContainer = &to;
                from.RemoveItem(payment);
            };
            const auto available = balance(player);
            const auto stock = balance(*chest);
            std::vector<std::size_t> batch;
            std::int64_t due = 0;
            for (const auto index : ids) {
                if (index >= displayed.size() || (!batch.empty() && index <= batch.back())) return;
                const auto& q = displayed[index];
                if (q.cost <= 0 || !q.extra || q.condition >= target || !SelectionIsCurrent(q.selection) ||
                    q.selection.stack->extra.get() != q.extra.get() || !Accepts(rule, q.object, q.extra.get()) ||
                    Hooks::UndamagedValue(q.object, *q.extra) != q.fullValue) {
                    REX::WARN("[CSF][VendorPay] stale row={}", index);
                    return;
                }
                due += q.cost;
                if (due > available || due > INT32_MAX) return;
                batch.push_back(index);
            }
            if (batch.empty() || !InRange(player, vendor)) return;
            if (stock + due > INT32_MAX) return;
            transfer(player, *chest, due);
            const auto paid = available - balance(player);
            const auto received = balance(*chest) - stock;
            std::int64_t spent = 0;
            if (paid == due && received == due && InRange(player, vendor) && !vendor.IsDeleted() &&
                !vendor.IsDisabled() && fusionframework::vendors::quicktrade::CanTrade(vendor.lifeState)) {
                for (auto index : batch) {
                    const auto& q = displayed[index];
                    auto* weapon = q.object->As<RE::TESObjectWEAP>();
                    const auto identity = weapon ? BuildWeaponInstanceIdentity(weapon, q.selection.stack.get()) : WeaponInstanceIdentity{};
                    const auto result = WriteStackCondition(q.selection, target);
                    if (result.applied) {
                        ScriptEvents::Changed(&player, q.object, q.selection.stack.get(), q.selection.health, target, "vendor", true);
                        spent += q.cost;
                        if (weapon) ClearWeaponFault(identity);
                        else if (q.equipped) QueuePlayerArmorRatingRefresh(true);
                    }
                    CS_LOG("[CSF][VendorPay] row={} form={:08X} count={} cost={} applied={}", index, q.object->GetFormID(), q.count, q.cost, result.applied);
                }
            }
            const auto refund = std::min({paid, received, due}) - spent;
            if (refund > 0) transfer(*chest, player, refund);
            const auto shortfall = available - spent - balance(player);
            if (shortfall > 0 && shortfall <= due && balance(*chest) == stock + spent)
                player.AddObjectToContainer(currency->As<RE::TESBoundObject>(), nullptr, static_cast<std::int32_t>(shortfall), nullptr, RE::ITEM_REMOVE_REASON::kNone);
            const auto remaining = balance(player);
            const auto finalStock = balance(*chest);
            REX::INFO("[CSF][VendorPay] revision={} rows={} before={} due={} spent={} after={} vendor={:08X} chest={:08X} stock={} final={} balanced={}",
                active, batch.size(), available, due, spent, remaining, vendor.GetFormID(), chest->GetFormID(), stock, finalStock,
                available - remaining == spent && finalStock - stock == spent);
        }

        void Show(RE::NiPointer<RE::TESObjectREFR> ref, const Service& rule);

        void OpenFor(RE::NiPointer<RE::TESObjectREFR> ref)
        {
            if (!hud || active || g_isRepairMenuOpen.load() || IsMenuTransitionActive()) {
                if (g_mcmSettings.enableLogging.load()) REX::INFO("[CSF][VendorRepair] blocked=menu");
                return;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            Service rule;
            if (!player || !player->inventoryList || !Available(ref.get(), &rule)) {
                if (g_mcmSettings.enableLogging.load())
                    REX::INFO("[CSF][VendorRepair] blocked=unavailable target={:08X}", ref ? ref->GetFormID() : 0);
                return;
            }
            if (g_isRepairMenuOpen.exchange(true)) return;
            initialDistance = player->GetPosition().GetDistance(ref->GetPosition());
            merchant = ref->GetHandle();
            Show(ref, rule);
        }

        void Show(RE::NiPointer<RE::TESObjectREFR> ref, const Service& rule)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            std::uint32_t caps{};
            if (auto* currency = RE::TESForm::GetFormByID(0xF)) player->GetItemCount(caps, currency, false);
            auto* faction = ref->As<RE::Actor>()->vendorFaction;
            auto* chest = faction ? faction->vendorData.merchantContainer : nullptr;
            quotedChest = chest ? chest->GetFormID() : 0;
            displayedRule = rule;
            const float target = RepairTarget(rule.skill);
            CS_LOG("[CSF][VendorSkill] vendor={:08X} skill={} target={}", ref->GetFormID(), rule.skill, target);
            displayed = Quotes(*player, ref->GetFormID(), rule);
            const auto& quotes = displayed;
            const auto* vendor = ref->GetDisplayFullName();
            std::string vendorLabel = vendor ? vendor : "";
            const auto adjustment = rule.reputationPercent >= 0 ? LOC("$CSF_VendorReputation") : std::string{};
            const auto barterLabel = LOC("$CSF_SwitchToTrade");
            const auto title = LOC("$CSF_VendorRepair") + " - " + (vendor ? vendor : "");
            const auto skill = LOC("$CSF_VendorSkill") + " " + std::to_string(rule.skill);
            const auto help = quotes.empty() ? LOC("$CSF_VendorEmpty") : skill;
            const auto notice = LOC("$CSF_VendorCaps") + " " + std::to_string(caps);
            const bool service = FUSIONHUD_HAS(FUSIONHUD_Api, hud, repairFrameSize) &&
                hud->repairFrameSize >= offsetof(FUSIONHUD_RepairFrame, offers) + sizeof(FUSIONHUD_RepairFrame::offers);
            struct Card {
                std::string currentValue, fullValue;
                std::array<std::string, 6> before, after;
                std::vector<FUSIONHUD_RepairStat> fields;
            };
            std::vector<Card> cards(quotes.size());
            const auto costLabel = LOC("$CSF_VendorCost");
            const auto serviceLabel = LOC("$CSF_ServiceLabel");
            const auto amount = std::to_string(caps);

            std::int64_t total = 0;
            std::uint64_t repairCount = 0;
            for (const auto& quote : quotes) {
                if (!quote.cost) continue;
                total += quote.cost;
                repairCount += quote.count;
            }
            const auto onlyDamaged = LOC("$CSF_VendorOnlyDamaged");
            const auto showFull = LOC("$CSF_VendorShowAll");
            const auto allPattern = LOC("$CSF_VendorAll");
            auto repairAll = allPattern;
            const auto replace = [&](std::string_view key, auto value) {
                if (const auto pos = repairAll.find(key); pos != std::string::npos)
                    repairAll.replace(pos, key.size(), std::to_string(value));
            };
            replace("{count}", repairCount);
            replace("{cost}", total);
            const auto valueLabel = LOC("$CSF_VendorValue");
            std::vector<FUSIONHUD_RepairOffer> offers;
            const auto beforeLabel = LOC("$CSF_VendorBefore");
            const auto afterLabel = LOC("$CSF_VendorAfter");
            std::vector<std::string> prices, balances, effects;
            effects.reserve(quotes.size());
            prices.reserve(quotes.size());
            balances.reserve(quotes.size());
            std::vector<FUSIONHUD_RepairRow> rows;
            for (const auto& quote : quotes) {
                const float after = quote.cost ? target : quote.condition;
                const auto balance = static_cast<std::int64_t>(caps) - quote.cost;
                prices.push_back(service ? costLabel + " " + quote.price : quote.price);
                balances.push_back(LOC(balance < 0 ? "$CSF_VendorShort" : "$CSF_VendorLeft") + " " +
                    std::to_string(balance < 0 ? -balance : balance));
                const bool armor = quote.object->Is(RE::ENUM_FORM_ID::kARMO);
                auto& card = cards[offers.size()];
                if (armor) {
                    const float scale = ArmorRepairScale(quote.condition);
                    for (std::uint32_t i = 0; i < quote.resist.size(); ++i) {
                        const auto base = quote.resist[i];
                        if (base <= 0) continue;
                        card.before[i] = std::to_string(std::lround(base * scale));
                        card.after[i] = std::to_string(std::lround(base * ArmorRepairScale(after)));
                        card.fields.push_back({sizeof(FUSIONHUD_RepairStat), "", card.before[i].c_str(), card.after[i].c_str(), i + 1, 0});
                    }
                    if (g_mcmSettings.enableLogging.load())
                        REX::INFO("[CSF][VendorArmor] form={:08X} types={} scale={:.4f} physical={} energy={} radiation={}",
                            quote.object->GetFormID(), card.fields.size(), scale, quote.resist[0], quote.resist[3], quote.resist[5]);
                    effects.emplace_back();
                } else {
                    const auto skill = Hooks::PreviewSkillFactor(quote.object, quote.extra.get(), quote.equipped);
                    const auto factor = Hooks::PreviewConditionFactor(quote.object, quote.condition) * skill;
                    const auto repaired = Hooks::PreviewConditionFactor(quote.object, after) * skill;
                    for (std::uint32_t i = 0; i < quote.resist.size(); ++i) {
                        const auto damage = quote.resist[i];
                        if (damage <= 0) continue;
                        card.before[i] = std::to_string(std::lround(damage * factor));
                        card.after[i] = std::to_string(std::lround(damage * repaired));
                        card.fields.push_back({sizeof(FUSIONHUD_RepairStat), "", card.before[i].c_str(), card.after[i].c_str(), i + 101, 0});
                    }
                    effects.emplace_back();
                }
                card.currentValue = std::to_string(quote.extra ? RE::BGSInventoryItemUtils::GetInventoryValue(quote.object, *quote.extra) : quote.fullValue);
                const bool affectsValue = armor ? g_mcmSettings.armorConditionAffectsValue.load() : g_mcmSettings.weaponConditionAffectsValue.load();
                card.fullValue = !quote.cost ? card.currentValue : std::to_string(affectsValue ?
                    ConditionSystem::Math::ConditionValue(quote.fullValue, after) : quote.fullValue);
                card.fields.push_back({sizeof(FUSIONHUD_RepairStat), valueLabel.c_str(), card.currentValue.c_str(), card.fullValue.c_str(), 0, 1});
                offers.push_back({sizeof(FUSIONHUD_RepairOffer), after, quote.threshold, balances.back().c_str(),
                    quote.object, quote.extra.get(), effects.back().c_str(), balance < 0 ? 1 : 0,
                    static_cast<std::uint32_t>(card.fields.size()), card.fields.data(), quote.price.c_str(), quote.count, quote.equipped ? 1 : 0, quote.index});
                rows.push_back({sizeof(FUSIONHUD_RepairRow), quote.name.c_str(), quote.condition, quote.cost > 0 ? 1 : 0, prices.back().c_str()});
            }
            active = tag | ++serial;
            const FUSIONHUD_RepairFrame frame{sizeof(frame), active, title.c_str(), help.c_str(), notice.c_str(),
                static_cast<std::uint32_t>(rows.size()), rows.data(), 0, 0.0f, -1, nullptr, -1.0f, service && !offers.empty() ? offers.data() : nullptr,
                beforeLabel.c_str(), afterLabel.c_str(), "currency.caps", costLabel.c_str(),
                serviceLabel.c_str(), vendorLabel.c_str(), amount.c_str(), skill.c_str(), repairAll.c_str(),
                onlyDamaged.c_str(), showFull.c_str(), allPattern.c_str(),
                adjustment.c_str(), adjustment.empty() ? 0 : static_cast<int>(rule.reputationPercent) - 100, barterLabel.c_str()};
            CS_LOG("[CSF][VendorRepair] R72 service={} vendor={:08X} rows={} caps={} revision={} language={} title={} before={} after={}",
                service, ref->GetFormID(), rows.size(), caps, active, fusionframework::translations::ActiveLanguage(), serviceLabel, beforeLabel, afterLabel);
            hud->repairShow(provider, &frame);
            ScriptEvents::Menu("vendor", true);
        }
    }

    void AdvanceSwitch()
    {
        // OG drains AddTask in a loop. Retry only after another HUD frame.
        if (!pollRepair.load() || !pollRepair.exchange(false)) return;
        F4SE::GetTaskInterface()->AddTask([] {
            if (!pendingRepair) return;
            auto* ui = RE::UI::GetSingleton();
            if (!ui || active || g_isRepairMenuOpen.load() || ui->GetMenuOpen("LoadingMenu") ||
                ui->GetMenuOpen("MainMenu") || ui->GetMenuOpen("ContainerMenu") ||
                ui->GetMenuOpen("PauseMenu") || ui->GetMenuOpen("PipboyMenu") ||
                std::chrono::steady_clock::now() >= switchDeadline) {
                pendingRepair = {};
                CS_LOG("[CSF][VendorRepair] switch=repair cancelled=menu-or-timeout");
                return;
            }
            if (IsMenuTransitionActive()) {
                pollRepair.store(true);
                return;
            }
            const auto target = pendingRepair.get();
            pendingRepair = {};
            auto* currentPlayer = RE::PlayerCharacter::GetSingleton();
            if (!target || !currentPlayer || !target->Is3DLoaded() ||
                !InServiceRange(switchDistance, currentPlayer->GetPosition().GetDistance(target->GetPosition()))) {
                CS_LOG("[CSF][VendorRepair] switch=repair cancelled=target");
                return;
            }
            OpenFor(target);
            CS_LOG("[CSF][VendorRepair] switch=repair ref={:08X} opened={}", target->GetFormID(), active != 0);
        });
    }

    int ServiceSkill(RE::Actor* actor)
    {
        int skill = -1;
        return hud && Available(actor, nullptr, &skill) ? skill : -1;
    }

    const char* ServiceLabel(void*, const void* vendor)
    {
        auto* ref = static_cast<RE::TESObjectREFR*>(const_cast<void*>(vendor));
        if (!hud || !ref || active || pendingRepair || g_isRepairMenuOpen.load() || !Available(ref, nullptr)) return nullptr;
        static thread_local std::string label;
        label = LOC("$CSF_SwitchToRepair");
        return label.c_str();
    }

    void OpenService(void*, const void* vendor)
    {
        auto* ref = static_cast<RE::TESObjectREFR*>(const_cast<void*>(vendor));
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !hud || !ref || active || pendingRepair || g_isRepairMenuOpen.load()) return;
        switchDistance = player->GetPosition().GetDistance(ref->GetPosition());
        switchDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        pendingRepair = ref->GetHandle();
        pollRepair.store(true);
        CS_LOG("[CSF][VendorRepair] switch=repair queued ref={:08X}", ref->GetFormID());
    }

    void Register(const FUSIONHUD_Api& host)
    {
        const bool registered = fusionui::keys::RegisterHotkey(provider, "$CSF_ModName", {binding, "$CSF_VendorRepair", VK_SPACE, 0}, [] {
            if (!hud || active || g_isRepairMenuOpen.load() || IsMenuTransitionActive() || InDialogue()) return;
            auto ref = Pick();
            if (!ref) return;
            if (ref->Is(RE::ENUM_FORM_ID::kACHR)) return OpenFor(ref);
            if (!CanEnterBench(*ref)) return;
            Workbench::QueueEntry(ref->GetFormID());
            const bool activated = ref->ActivateRef(RE::PlayerCharacter::GetSingleton(), nullptr, 1, false, false, false);
            if (!activated) Workbench::QueueEntry(0);
            CS_LOG("[CSF-WB] activate ref={:08X} accepted={}", ref->GetFormID(), activated);
        });
        if (registered) hud = &host;
        REX::INFO("[CSF][VendorRepair] registered={} service=enabled", registered);
    }

    void Hint(void*, const void* reference, FUSIONHUD_RolloverHintSink* sink)
    {
        auto* ref = static_cast<const RE::TESObjectREFR*>(reference);
        if (!hud || !ref || !sink || !sink->add || g_isRepairMenuOpen.load() || InDialogue()) return;
        const bool bench = RepairBench(*ref);
        if (bench) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || player->actorDoingPlayerCommand.get() || player->IsInCombat()) return;
            const auto chord = ServiceChord();
            if (chord.empty()) return;
            const auto label = LOC("$CSF_BenchEntry");
            const FUSIONHUD_RolloverHint hint{ sizeof(hint), chord.c_str(), label.c_str(), -1.0f };
            sink->add(sink->host, &hint);
            if (g_mcmSettings.enableLogging.load()) {
                static thread_local std::uint32_t lastBench{};
                if (lastBench != ref->GetFormID()) {
                    lastBench = ref->GetFormID();
                    REX::INFO("[CSF-WB] hint ref={:08X} key={} label={}", lastBench, chord, label);
                }
            }
            return;
        }
        if (!ref->Is(RE::ENUM_FORM_ID::kACHR)) return;
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks) return;
        const auto id = ref->GetFormID();
        std::string key;
        bool schedule = false;
        {
            std::lock_guard lock(promptMutex);
            if (id == prompt.id) key = prompt.chord;
            if (!prompt.pending && (id != prompt.id || std::chrono::steady_clock::now() - prompt.checked > std::chrono::milliseconds(500))) {
                prompt.pending = true;
                schedule = true;
            }
        }
        if (schedule) tasks->AddTask([id] { CheckPrompt(id); });
        if (key.empty()) return;
        const auto label = LOC("$CSF_VendorRepair");
        const FUSIONHUD_RolloverHint hint{ sizeof(hint), key.c_str(), label.c_str(), -1.0f };
        sink->add(sink->host, &hint);
    }

    static bool Dispatch(std::uint64_t revision, std::string_view action, std::span<const std::uint32_t> rows)
    {
        if (!active) return (revision & tag) != 0;
        if (revision == active && (action == "refresh" || action == "barter" || !rows.empty())) {
            auto ref = merchant.get();
            auto* player = RE::PlayerCharacter::GetSingleton();
            Service rule;
            if (!player || !player->inventoryList || !ref || !InRange(*player, *ref) || !Available(ref.get(), &rule)) {
                CS_LOG("[CSF][VendorRepair] interrupted revision={} vendor unavailable or out of range", revision);
                Reset();
                g_isRepairMenuOpen.store(false);
                hud->repairHide(provider);
                return true;
            }
            if (action == "barter") {
                const auto target = merchant;
                Reset();
                g_isRepairMenuOpen.store(false);
                hud->repairHide(provider);
                F4SE::GetTaskInterface()->AddTask([target] {
                    const auto vendor = target.get();
                    auto* ui = RE::UI::GetSingleton();
                    if (!ui || ui->GetMenuOpen("BarterMenu") || ui->GetMenuOpen("ContainerMenu") ||
                        active || g_isRepairMenuOpen.load() || !Available(vendor.get(), nullptr)) return;
                    static REL::Relocation<void (*)(RE::Actor*)> openBarter{ REL::VariantID{ 1391806, 2222699 } };
                    CS_LOG("[CSF][VendorRepair] switch=barter ref={:08X}", vendor->GetFormID());
                    openBarter(vendor->As<RE::Actor>());
                });
                return true;
            }
            if (!rows.empty()) Checkout(*player, *ref->As<RE::Actor>(), rows, rule);
            Show(ref, rule);
            return true;
        }
        if ((revision == active && (action == "close" || action == "closed")) || (!revision && action == "closed")) {
            CS_LOG("[CSF][VendorRepair] closed revision={} action={}", active, action);
            Reset();
            g_isRepairMenuOpen.store(false);
            if (action == "close") hud->repairHide(provider);
        }
        return true;
    }

    void Pay(void*, std::uint64_t revision, const std::uint32_t* rows, std::uint32_t count)
    {
        if (rows && count && count <= displayed.size() && revision == active) Dispatch(revision, {}, {rows, count});
    }

    bool Action(std::uint64_t revision, std::string_view action)
    {
        if (!action.starts_with("pay,") || !active || revision != active) return Dispatch(revision, action, {});
        // Older HUD builds send a comma-separated list.
        std::vector<std::uint32_t> rows;
        action.remove_prefix(4);
        for (;;) {
            std::uint32_t index{};
            const auto end = action.data() + action.size();
            const auto [next, error] = std::from_chars(action.data(), end, index);
            if (error != std::errc{} || rows.size() >= displayed.size()) return true;
            rows.push_back(index);
            if (next == end) break;
            if (*next != ',') return true;
            action.remove_prefix(next - action.data() + 1);
        }
        return Dispatch(revision, {}, rows);
    }

    bool UsesJumpKey()
    {
        if (!hud || IsMenuTransitionActive()) return false;
        const auto [key, mods] = fusionui::keys::CurrentHotkey(provider, binding);
        if (key != VK_SPACE) return false;
        const auto held = [](int vk) { return (::GetAsyncKeyState(vk) & 0x8000) != 0; };
        if (mods != (int(held(VK_SHIFT)) | (int(held(VK_CONTROL)) << 1) | (int(held(VK_MENU)) << 2))) return false;
        const auto ref = Pick();
        return ref && !InDialogue() && (CanEnterBench(*ref) || Available(ref.get(), nullptr));
    }

    void Reset()
    {
        Workbench::QueueEntry(0);
        pollRepair.store(false);
        pendingRepair = {};
        ScriptEvents::Menu("vendor", false);
        active = 0;
        displayed.clear();
        merchant = {};
        initialDistance = 0;
        quotedChest = 0;
        std::lock_guard lock(promptMutex);
        prompt = {};
    }
}
