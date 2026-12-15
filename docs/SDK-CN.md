# CSF R98 开发者接入

运行环境使用配套的 DLL 和 ConditionFramework.pex。SDK 供编译和查阅，发布自己的模组时只附带自己的脚本和配置。编译时把 Scripts/Source/User 加入导入路径，并提供游戏与 F4SE 的脚本源文件。依赖 R98 的模组应在安装时声明版本要求，早于 API 2 的版本没有版本查询。

## 查询修理数据

在持有物品基础表单的脚本中调用。技能保留小数，百分比接口返回 125.0 表示 125%。未就绪或无法查询时返回 -1.0 或 False。

```papyrus
Function InspectKit(Form target, Form kit)
    If ConditionFramework.GetAPIVersion() < 3 || !ConditionFramework.IsReady()
        Return
    EndIf
    Debug.Trace("Skill " + ConditionFramework.GetJuryRepairSkill(target))
    Debug.Trace("Jury " + ConditionFramework.GetJuryRepairLimitPct(target))
    Debug.Trace("Workbench " + ConditionFramework.GetWorkbenchRepairLimitPct(target))
    If ConditionFramework.CanRepairWithKit(target, kit)
        Debug.Trace("Kit " + ConditionFramework.GetRepairKitLimitPct(kit))
    EndIf
EndFunction
```

混修技能按目标匹配含 RequiredSkill 的最高优先级规则，同优先级按 RuleName 升序选取。混修与工作台的上限取各自方法上限和玩家过量修理上限的较小值。修理包单独使用自身上限和全局限制。适用性查询检查类型、有效修复量及上限。实际消耗前仍需检查持有量、锁定状态和当前耐久。同一基础表单的不同改装实例可能得到不同的菜单结果。

## 接入第三方技能和修理包

以下路径相对于 Data/F4SE/Plugins/ConditionSystemFramework/Repair/。替换示例插件名和插件内的十六进制本地 FormID。技能示例使用 MySkillMod.esp 的 Actor Value 000FA0，ScaleFactor 为 1.0。

| 模板 | 目标路径 | 行为 |
| --- | --- | --- |
| 0_ExampleJuryRiggingRules.json | JuryRigging/MySkillMod.esp.json | 技能达到 25 时允许相同操作类别的物品配对，排除禁用材料。 |
| 0_ExampleOverRepairRules.json | OverRepair/MySkillMod.esp.json | 指定类别的技能门槛为 0、50、100，对应上限为 100%、150%、200%。 |
| 0_ExampleRepairKits.json | RepairKits/MyKits.json | 800 按比例修复 25%，上限 125%。801 仅适用护甲，修复 50 点，上限 100%。 |

混修和过量修理各自选择一个提供方。检查 ProviderSelection.json 和 ProviderPriority，先从需要保留的完整规则集复制，再加入示例。混修的 SkillThresholds 用于准入，过量修理的 maxValue 控制上限。修理包配置按条目匹配，避免重复匹配同一物品。baseRepairPoints 优先于 baseRepairPercent，每条只填一种。

## 事件与验证

将 Examples/CSFRepairListener.psc 挂到自己的任务，启动时注册五类事件，结束时注销。回调接收的 ID 为带符号整数，基础表单 ID 无法定位同名堆叠。事件异步送达，连续损耗可能合并，避免在回调中直接写回。参数与时序见 Papyrus-API.md。

可选的 R98 EventTest 单独安装到临时测试环境，停用旧测试任务。使用临时存档执行 `cqf CSFEventTest CheckAPI` 和 `cqf CSFEventTest Report`。打开并关闭混修后核对计数。执行 Unsubscribe 后再开关菜单，计数应保持不变。执行 Subscribe 后保存并重新读档，核对订阅恢复和事件计数。移除测试任务后回到安装前的存档。
