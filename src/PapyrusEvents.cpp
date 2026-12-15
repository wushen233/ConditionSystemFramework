#include "pch.h"
#include "PapyrusEvents.h"
#include "ConditionCore.h"
#include "ProfileManager.h"
#include <filesystem>
#include <fusionframework/Condition.h>
#include <mutex>
#include <vector>

namespace ConditionSystem::ScriptEvents
{
    namespace
    {
        struct Change {
            std::uint32_t actor, item;
            float before, after;
            const char* source;
            RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> stack;
        };

        std::mutex wearMutex;
        std::vector<Change> pending;
        std::atomic_uint64_t epoch{};
        std::atomic_uint menus{};
        std::atomic_uint64_t deadline{};
        std::atomic_uint64_t lastTick{};

        struct Observation {
            fusionframework::condition::EquipmentSelection selected;
            float before, expected;
        };
        std::vector<Observation> observations;

        struct Message {
            const char* name;
            const char* source;
            std::uint32_t actor{}, item{};
            float before{}, after{};
        };

        void Send(Message msg)
        {
            auto* api = F4SE::GetPapyrusInterface();
            if (!api || !g_isGameRunning.load()) return;
            api->GetExternalEventRegistrations(msg.name, &msg,
                [](std::uint64_t handle, const char* script, const char* callback, void* raw) {
                    auto* game = RE::GameVM::GetSingleton();
                    auto* vm = game ? game->GetVM().get() : nullptr;
                    if (!vm || !script || !callback) return;
                    const auto m = *static_cast<Message*>(raw);
                    const auto arguments = [m](RE::BSScrapArray<RE::BSScript::Variable>& out) {
                        out.resize(m.item ? 5 : 1);
                        out[0] = RE::BSFixedString(m.source);
                        if (m.item) {
                            out[1] = static_cast<std::int32_t>(m.actor);
                            out[2] = static_cast<std::int32_t>(m.item);
                            out[3] = m.before * 100.0f;
                            out[4] = m.after * 100.0f;
                        }
                        return true;
                    };
                    const bool sent = vm->DispatchMethodCall(handle, script, callback, arguments, {});
                    if (!sent) REX::WARN("[CSF][Events] rejected {} {}.{}", m.name, script, callback);
                    else if (g_mcmSettings.enableLogging.load())
                        REX::INFO("[CSF][Events] {} {} actor={:08X} item={:08X} before={} after={} receiver={}",
                            m.name, m.source, m.actor, m.item, m.before, m.after, script);
                });
        }

        void Queue(Message msg, std::uint64_t generation)
        {
            if (auto* tasks = F4SE::GetTaskInterface())
                tasks->AddTask([msg, generation] { if (generation == epoch.load()) Send(msg); });
        }

        void Emit(const Change& c, std::uint64_t generation)
        {
            if (c.before == c.after) return;
            Message m{"CSF_OnConditionChanged", c.source, c.actor, c.item, c.before, c.after};
            Queue(m, generation);
            if (c.before > 0 && c.after <= 0) {
                m.name = "CSF_OnItemBroken";
                Queue(m, generation);
            }
        }
    }

    namespace
    {
        bool IsProbe(RE::TESQuest* quest)
        {
            return quest && quest->GetFormID() == ParseFormID("CSFEventTest.esp|800");
        }

        void ProbeRecord(std::monostate, RE::TESQuest* quest, RE::BSFixedString message)
        {
            if (!IsProbe(quest)) return;
            std::string line{message.c_str(), std::min<std::size_t>(message.size(), 384)};
            for (auto& ch : line) if (static_cast<unsigned char>(ch) < 32) ch = ' ';
            REX::INFO("[CSF][Probe] {}", line);
        }

        int ProbeCount(const char* event)
        {
            int count = 0;
            if (auto* api = F4SE::GetPapyrusInterface())
                api->GetExternalEventRegistrations(event, &count,
                    [](std::uint64_t, const char* script, const char*, void* data) {
                        if (script && _stricmp(script, "CSFEventProbe") == 0) ++*static_cast<int*>(data);
                    });
            return count;
        }

        bool ProbeAudit(std::monostate, RE::TESQuest* quest, bool listening)
        {
            if (!IsProbe(quest)) return false;
            const auto changed = ProbeCount("CSF_OnConditionChanged");
            const auto broken = ProbeCount("CSF_OnItemBroken");
            const auto repaired = ProbeCount("CSF_OnRepairCompleted");
            const auto opened = ProbeCount("CSF_OnRepairMenuOpened");
            const auto closed = ProbeCount("CSF_OnRepairMenuClosed");
            const int expected = listening ? 1 : 0;
            const bool ok = changed == expected && broken == expected && repaired == expected &&
                opened == expected && closed == expected;
            REX::INFO("[CSF][Probe] subscriptions expected={} changed={} broken={} repaired={} opened={} closed={} valid={}",
                expected, changed, broken, repaired, opened, closed, ok);
            return ok;
        }

        void ProbeEcho(std::monostate, RE::TESQuest* quest)
        {
            if (!IsProbe(quest) || ProbeCount("CSF_ProbeEcho") != 1) return;
            Queue({"CSF_ProbeEcho", "probe", 20, quest->GetFormID(), 0.25f, 0.75f}, epoch.load());
        }
    }

    void RegisterProbe(RE::BSScript::IVirtualMachine* vm)
    {
        std::error_code error;
        if (!std::filesystem::exists("Data/Scripts/CSFProbeBridge.pex", error)) return;
        vm->BindNativeMethod("CSFProbeBridge", "Record", ProbeRecord);
        vm->BindNativeMethod("CSFProbeBridge", "Audit", ProbeAudit);
        vm->BindNativeMethod("CSFProbeBridge", "Echo", ProbeEcho);
        REX::INFO("[CSF][Probe] Optional test bridge registered");
    }

    void Reset()
    {
        std::lock_guard lock(wearMutex);
        ++epoch;
        menus.store(0);
        pending.clear();
        observations.clear();
        lastTick.store(0);
        deadline = 0;
    }

    void Advance()
    {
        const auto now = GetTickCount64();
        lastTick.store(now);
        const auto due = deadline.load();
        if (!due || now < due) return;
        std::vector<Change> batch;
        const auto generation = epoch.load();
        {
            std::lock_guard lock(wearMutex);
            if (pending.empty() || GetTickCount64() < deadline) return;
            if (generation != epoch.load()) return;
            batch.swap(pending);
            deadline.store(0);
        }
        for (const auto& item : batch) Emit(item, generation);
    }

    void Changed(RE::Actor* actor, RE::TESBoundObject* item, RE::BGSInventoryItem::Stack* stack,
                 float before, float after, const char* source, bool repair)
    {
        if (!actor || !item || !std::isfinite(before) || !std::isfinite(after) || before == after) return;
        Change c{actor->GetFormID(), item->GetFormID(), before, after, source, nullptr};
        const auto generation = epoch.load();
        {
            std::lock_guard lock(wearMutex);
            if (generation != epoch.load()) return;
            const auto previous = std::find_if(pending.begin(), pending.end(), [&](const Change& old) {
                return old.actor == c.actor && old.item == c.item && old.stack.get() == stack;
            });
            const bool wear = std::string_view(source) == "wear" && stack;
            if (previous != pending.end()) {
                if (wear && previous->after == before) c.before = previous->before;
                else Emit(*previous, generation);
                pending.erase(previous);
            }
            const auto tick = lastTick.load();
            if (wear && after > 0 && tick && GetTickCount64() - tick < 500 && pending.size() < 128) {
                if (!deadline.load()) deadline = GetTickCount64() + 200;
                c.stack.reset(stack);
                pending.push_back(std::move(c));
                return;
            }
            if (pending.empty()) deadline.store(0);
        }
        Emit(c, generation);
        if (repair && after > before)
            Queue({"CSF_OnRepairCompleted", source, c.actor, c.item, before, after}, generation);
    }

    void Observe(const fusionframework::condition::EquipmentSelection& selected, float before, float expected)
    {
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks) return;
        const auto generation = epoch.load();
        {
            std::lock_guard lock(wearMutex);
            if (generation != epoch.load()) return;
            for (auto& entry : observations) {
                if (entry.selected.stack != selected.stack) continue;
                if (entry.expected != before) entry.before = before;
                entry.expected = expected;
                entry.selected = selected;
                return;
            }
            observations.push_back({selected, before, expected});
            if (observations.size() > 1) return;
        }
        tasks->AddTask([generation] {
            std::vector<Observation> batch;
            {
                std::lock_guard lock(wearMutex);
                if (generation != epoch.load()) return;
                batch.swap(observations);
            }
            for (const auto& entry : batch) {
                const auto fresh = fusionframework::condition::RefreshSelection(entry.selected);
                if (!fresh || std::abs(fresh->health - entry.expected) > 0.00001f) continue;
                Changed(RE::PlayerCharacter::GetSingleton(), fresh->object, fresh->stack.get(),
                    entry.before, fresh->health, "wear", false);
            }
        });
    }

    void Menu(const char* source, bool opened)
    {
        const auto mask = std::string_view(source) == "vendor" ? 1u : std::string_view(source) == "workbench" ? 2u : 4u;
        const auto old = opened ? menus.fetch_or(mask) : menus.fetch_and(~mask);
        if (((old & mask) != 0) == opened) return;
        Queue({opened ? "CSF_OnRepairMenuOpened" : "CSF_OnRepairMenuClosed", source}, epoch.load());
    }
}
