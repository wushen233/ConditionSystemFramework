# CSF 2.0.0 R101 兼容性与升级

内部候选。等待 Fusion HUD 发布对应修复并确认混修界面适配后，再公布最低兼容版本。

## 安装顺序

1. 备份同名的 `.fos` 和 `.f4se` 文件，并保留当前模组组合。游戏需启用 **远港惊魂**（DLCCoast.esm）和 **核子世界**（DLCNukaWorld.esm）。
2. 安装与游戏运行时匹配的 F4SE、Address Library、RobCo Patcher，以及Fusion Framework、兼容的 Fusion HUD 和它们各自的前置。
3. 停用旧 CSF 主包、历次增量、旧 Fusion 配套覆盖包及重复补丁。使用 MO2 安装 `CSF-R101-Installer.zip`，在左栏放在两个 Fusion 模组之后。保留原版模组提供的其他资源。
4. FusionFramework.dll、FusionHUD.dll、对应翻译和地图图标由上游提供。本包不含 PipboyTabs.swf。混修菜单需要支持相应接口的界面文件。
5. 右栏启用 `Condition System Framework.esp` 和 `CSF_RepairKit.esp`，修理包插件依赖主插件。通过 F4SE 启动游戏，在 Fusion Settings 中配置。

## 选装与冲突

| 项目 | 安装条件或处理方式 |
| --- | --- |
| CC 榴弹发射器 | 已启用 `ccSBJFO4003-Grenade.esl` 时可选，另启用 `CSF_CCSBJFO4003_Grenade.esp` |
| Weapon Requirements Framework 2.0 | 通过 DLL 自动联动。停用旧版 RobCo 补丁和临时 DLL 覆盖包。 |
| 其他耐久或修理系统 | 同时写入装备状况、价格或损耗可能产生重复效果。建议在独立配置中逐一启用 |
| 技能模组 | 混修和过量修理分别选择规则提供方。请检查对应插件、配置及 ProviderSelection.json，多个提供方不会自动叠加 |
| SDK 与测试任务 | 玩家无需 SDK。曾使用 CSFEventTest 的测试者应停用该任务，并回到安装任务前的存档 |

## 存档与限制

识别到有效的 1.x 记录且没有 2.0 迁移标记时，玩家背包和可访问的玩家自有容器内受管装备会重置至 100%。其他已加载物品按战利品规则处理。动力装甲和排除项跳过迁移，未加载区域的物品可能保留原值。重新读取原 1.x 存档会再次执行迁移。升级后请另存，回退时同时恢复旧模组、设置和备份存档。

2.0 设置保存在 `Data/F4SE/Plugins/ConditionSystemFramework.toml`。MO2 可能将新文件放进 Overwrite。旧 MCM INI 不会被读取。

已有实机记录覆盖 OG 1.10.163 的部分流程。R101 安装器已离线检查两种选装组合。AE、手柄和 WRF 实际组合仍欢迎反馈。不同改装的同名物品可能共享基础表单，Papyrus 基础表单查询与菜单按实例判断的结果可能不同。
