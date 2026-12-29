#pragma once

namespace ConditionSystem
{
    namespace ConditionUI
    {
        bool RegisterOverlay();
        void HudDrawing(void*, std::int32_t, std::int32_t);
        void UpdateOffhand(bool dual, float heat, bool hot, bool fault);
        void UpdateHeat(float heat, bool overheated, bool visible);
        void ShowUnjammingUI(bool show);
    }

    class SettingsManager : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
    {
    public:
        static SettingsManager* GetSingleton();
        
        // 加载配置（从 ini 文件及 JSON Profile）
        void Load();
        
        // 注册菜单开关事件，实现 MCM 配置的热更新 (关闭暂停菜单时触发)
        void InstallHook(); 

        virtual RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;
    };
}
