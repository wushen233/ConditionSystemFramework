# ConditionSystemFramework Development Status

Last updated: 2026-12-15

## 当前进度（2026-12-15）

### R78 集成基线（商人维修服务与 Fusion HUD Provider）

- 当前发布序列到 R78，本地基线标签为 `csf-2.0-r78-provider-baseline`。此前的 R61 标签是源码检查点误标，已改正。
- CSF 源码包含 NPC 商人维修资格、技能、服务范围、基础报价和可选声望价格修正。`Repair/VendorServices.json` 与 `Repair/VendorSocial.json` 保存 CSF 专属规则，报价通过 Fusion Framework 服务价格 API 汇总。
- R74–R78 增量包完成商人菜单切换、OG 修复、维修图标颜色和 Provider 接入。R78 包含 `ConditionSystemFramework.dll` 与 `FusionHUD.dll`。CSF DLL SHA-256 为 `186FC793CA02BF976518D2D8F34DD09732E685880834CE7CA62687904B592523`，与当前 `build/windows/x64/releasedbg` 产物一致。
- `build/R78.log` 记录构建通过，但其中的源码提交 `55a0e7b975fa1a9f6639dba690c7f5e3f118bba9` 不在当前 CSF Git 对象库中。包内 DLL 与构建产物的身份已核对，精确源码提交仍需追溯。
- Fusion Framework 与 Fusion HUD 的通用扩展已分别提交上游审阅。PR 状态和精确提交见 [Fusion 上游投稿状态](FUSION-UPSTREAM-PR-STATUS.md)。
- Owner 已确认修理服务、声望报价、菜单切换及维修图标显示符合预期。R78 增量包生成后未重跑完整构建或测试矩阵。
- 后续开发从 R78 集成状态继续；CSF、Fusion Framework 和 Fusion HUD 保持各自仓库边界。

## 历史进度

### R60a 开发基线（NPC 初始耐久分级）

- 本地标签 `csf-2.0-r60a-npc-condition-baseline`，上一基线 R59b `59a0780`。仅初次生成 NPC 装备耐久时按优先级分别匹配武器和护甲范围，未命中沿用全局设置。规则位于 `Loot/InitialCondition/`。
- 已核对原版、机械军团、远港、核子世界和英克雷残部共 35 条阵营记录。游戏日志 `build/logs/R60a-20261214-090348` 显示 5 个文件加载 35 条规则，实际命中英克雷、枪手、锈魔帮各 1 名 NPC。3 件武器、10 件护甲均在配置范围内，均未应用玩家技能加成。
- 其余阵营及自定义关键词、等级、NPC 基础记录组合匹配尚未在游戏内验证。
- releasedbg -NoStage -Jobs 2 构建通过，`build/package/CSF-2.0-R60a-DLC-Enclave-delta.zip` 内 DLL 和 5 份 JSON 已核对。DLL SHA-256 为 `9c749d715e514d75e92e8a0d26f5c3635370470ece7b82172f4fcc9a36af0b32`。

### R59b 开发基线（NPC 装备磨损、故障与战利品来源）

- 本地标签 `csf-2.0-r59b-npc-wear-baseline`，上一基线 R57b `96eba60`。非队友 NPC 装备磨损与射击故障独立开关，默认关闭。修复战利品与通用磨损分类重复。
- 活体 NPC 初始武器耐久 40%～100%，护甲 50%～100%，不受玩家技能影响。地图容器和预置尸体沿用战利品规则。已有耐久优先，死亡记录在读档时清空，缺失耐久的旧尸体可能按普通战利品补初始化。
- 游戏日志 `build/logs/R59b-20261214-082207` 中 NPC 初始化 77 次均排除技能，战利品 30 次中 5 次获得加成，含预置尸体 000D84C8。NPC 武器 111 次、NPC 护甲 24 次和玩家护甲 38 次写入匹配，2 次故障重装请求获接受。战斗死亡后拾取同一实例的耐久连续性留待日常观察。
- releasedbg -NoStage -Jobs 2 构建通过，增量包 `build/package/CSF-2.0-R59b-MenuGroups-delta.zip` 内 DLL 和中英文翻译已核对。DLL SHA-256 为 `869222502ced7dbe381cb2d4185618242cd9cf900103731f5d2288ef5e43f569`。

### R57b 开发基线（实例状态存档与逐帧排障）

- 本地标签 `csf-2.0-r57b-instance-save-baseline`，上一基线 R56c `76c12b2`。F4SE WSTA v1 保存玩家背包内单件装备的热量、故障和剩余时间。按 FormID、原生 UID、装备状态、耐久和改装唯一匹配，歧义跳过，不写入耐久。重测确认同款未装备实例读档后恢复卡壳。过热、能量故障计时和异常记录已做离线回归。
- 完整排障移除自动收拔与任务自循环。按输入更新计时，默认 1.5 秒，可调 0.1～5 秒。保留齿轮、音效、切换中断及故障版本检查。1.10.163.0 实测 7 次完成、2 次切换中断，最大更新间隔 10.72 ms。日志在 `build/logs/R57b-20261214-073940378`。
- releasedbg -NoStage -Jobs 2 及回归通过。`build/package/CSF-2.0-R57b-FrameUnjam-delta.zip` 包含 DLL 与中英文翻译。DLL SHA-256 为 `76eb871e59560bfdc0d50619fc9a4f398d4b7397222c4ed8f07cb4b3b0eb6a18`。
- 跳过 R58，其他装备属性交由武器需求框架负责。R59 已完成 NPC 耐久消耗与故障。

### R56c 开发基线（混修与范围战利品）

- 本地标签 `csf-2.0-r56c-area-loot-baseline`，上一基线 R55 `df5c913`。混修确认时复核预览，写入后按原材料实例重新定位。若原实例丢失，保留已写入的耐久，跳过扣料并记录 `donor_lost`，避免误删其他装备。
- R56 实测维修包数量 2 → 1，同款装备混修数量 3 → 2，目标均修至 100%。18 次护甲磨损回读匹配，3 条低于 50% 的受管护甲抗性记录符合公式。日志见 `build/logs/R56-20261214-064514949`。
- R56b 补齐尸体武器缺失的耐久记录。R56c 接入 Fusion HUD 的 `lootContainer` 回调，处理范围战利品中的附近尸体，保留已有耐久。用户确认首次查看时状况正常，拾取至背包后耐久与尸体中一致。
- `releasedbg -NoStage -Jobs 2` 构建通过。`build/package/CSF-2.0-R56c-AreaLoot-delta.zip` 仅含 DLL，与构建产物一致，SHA-256 为 `eb3458cd0ad3c4f9ea0fe9430b503816ff573ec3793a993fdd6d11eea391c303`。

### R55 开发基线（耐久消耗与属性衰减）

- 本地标签 `csf-2.0-r55-wear-degradation-baseline`，上一个基线为 R53 `8a29cbd`。依据 [R54 审计](R54_DURABILITY_AUDIT.md) 修复护甲初始化后缺少记录时按 10% 扣减的问题。框架回执、原栈或耐久值核对失败时跳过本次磨损。射击与换弹共用实例免疫解析，平衡参数未调整。
- 新增 ArmorInit、ReloadFault、Degradation、ConditionValue 日志，补充 WeaponWear 和 ArmorResistancePost。releasedbg 构建使用 `-NoStage -Jobs 2`。增量包 `build/package/CSF-2.0-R55-Wear-Degradation-delta.zip` 中 DLL 的 SHA-256 为 `9acf0d0ea5901e580e97c3d6172caddcc497f94eea33420697faa24b8e857067`。
- 1.10.163.0 两轮日志归档在 `build/logs/R55-20261214-060121672` 和 `build/logs/R55-20261214-061810515`。武器 35 + 111 次、护甲 20 + 4 次磨损回读一致，394 次价值计算符合公式。补测 27 次 NV 物理伤害倍率，正常 12 次、中档 8 次、低档 4 次、过修 3 次，均符合预期。
- 非免疫换弹判定 3 次，触发 1 次。免疫分支已按约定完成源码复核。受管护甲低于 50% 的抗性衰减、初始化异常保护留待后续观察。本轮未覆盖 76 线性模式和类型伤害倍率。

### R53 开发基线（装备实例状态，已实测）

- 在 R51 基线和 R52 诊断改动上重构。主手武器按 FormID 和 ExtraDataList 区分。保留智能指针，避免已保留的 ExtraData 地址被回收复用。仅重建栈或 InstanceData 时沿用状态。缺少 ExtraData 时只认当前栈，切出即丢弃。ExtraData 本身被替换时按新实例处理，不根据外观或耐久猜测。
- 分开维护各实例热量、过热、卡壳和能量故障。非当前实例按输入更新的游戏时间冷却，热量降至恢复阈值后解除过热。普通卡壳不会因时间自动解除。非当前状态消退或修复后移除，最多保留 64 件非当前装备，超过上限移除最早存入的一件。读档和回退清空；无新增存档记录。
- 调试日志筛选 [CSF][InstanceAudit] R53。park 保存切出状态，restore_from 记录取回前的旧栈，rebind_from 记录直接换栈，background 标记后台恢复或冷却结束。对照随后激活的 extra、stack、heat、fault、rev。drop_no_extra、evict_oldest、skip_stale_wear 分别对应缺少标识、容量淘汰、过期磨损事件。去掉逐次射击的重复热量输出和满热边缘反复触发。
- releasedbg / -NoStage / -Jobs 2 构建、ConditionRegression、故障控制器、过热识别、耐久消耗和布局检查通过。回归覆盖同 FormID 不同实例、后台冷却、容器换栈、地址复用、并存故障、非当前修理、过期解除、容量和重置。增量包 `build/package/CSF-2.0-R53-InstanceState-delta.zip` 仅含 DLL，SHA-256 `EFC821376D640F24316DD37F1263D132818543335C996BD18206C41D690E1C6F`。
- 本地基线标签 `csf-2.0-r53-instance-state-baseline`，父提交 `e2719a5`。本次提交包含 R52 诊断与 R53 重构。以 R51 完整包为底包，使用 R53 增量 DLL。
- 2026-12-14 05:39–05:42 实测，日志 `build/logs/R53-20261214-054226073`。卡壳修订号 2 在容器换栈后保留。过热修订号 3 切出时 80.41%，切回仍过热且余热 33.31%；修订号 4 在后台 14.29% 时解除，继续冷却至零。记录 25 次同款换栈及改装后 ExtraData 不变，611 次磨损回读匹配。
- 待补测多实例并存故障、能量故障后台计时和带故障改装。R53 不序列化实例状态。

### R52 装备实例身份审计（已实测）

- 05:23–05:28 游戏日志保存在 `build/logs/R52-20261214-052847600`。两次切换清零 71.82% 和 80.52% 热量。两件装备存取后栈地址变化而 ExtraData 未变，0001F669 卡壳修订号 5 留在原栈。改装时 InstanceData 改变，ExtraData 未变。全部采样 uid 为 0。磨损读回 536 次均匹配。

- 基于 R51 `e2719a5`。本轮只观察主手武器的热量和故障归属，不更改匹配、冷却、存档或修理规则。ConditionCore.cpp 的 BuildWeaponInstanceIdentity 使用 FormID 和运行时库存栈地址。地址有复用可能，不能跨存档或跨进程识别物品。
- WeaponFaultController 仅保存一个热量归属和一个故障归属。切换当前装备先隐藏非当前实例状态。PrepareHeatOwner 换栈后清零热量并清除过热；普通卡壳可以在切回时重新显示，另一故障可以替换原故障。能量故障计时由 TickEnergyFault 更新。ConditionSerialization.cpp 在回退和加载时重置运行状态。
- 在 Fusion 中开启 CSF 调试日志，筛选 `[CSF][InstanceAudit] R52`。sample 记录每个采样线程首次观察或变化的 FormID@栈地址、ExtraData、InstanceData、已有 ExtraUniqueID、数量、附件摘要、弹药和原始耐久（-1 表示缺少 ExtraHealth）。uid=0 时不据此匹配。transfer 记录玩家武器转移事件。menu 标出容器、交易和检视界面。地址、摘要和事件编号只作对照。
- action 的箭头表示控制器前后两次状态，initial=true 为启动观察。visibleHeat、visibleFault 表示当前可见值。故障编号 0 无、1 卡壳、2 能量故障、3 过热。revision 区分同一实例的多次故障。只记录归属、故障、修订号及热量零值与满值边界变化。
- releasedbg / -NoStage / -Jobs 2 构建和 ConditionRegression 通过。同 FormID 不同栈用例覆盖卡壳隐藏与恢复、热量清零、不同栈无法解除原故障、日志过滤。增量包 `build/package/CSF-2.0-R52-InstanceAudit-delta.zip` 仅含 DLL，SHA-256 `67011C6A782A8680615F401B34D16C5447136699D245F6391BE27B90F5F54A20`。
- 同一会话测试同款不同耐久 A→B→A、容器存取、工作台改装及再次装备。对照实际热量和故障事件，分辨实例重建、可见性变化及状态重置。没有触发故障的场景单独记为待测。

### R51 开发基线（CSF 2.0 Fusion 框架迁移完成）

本地分支 `codex/csf-2.0-fusion`，基线标签 `csf-2.0-fusion-r51-baseline`，父提交 `646a3fb`。沿用 Fusion Framework 2.0 和 Fusion HUD 的耐久、结算与界面接口，保留 CSF 的磨损、过修、混修和动态材料费用规则。此基线用于后续开发，尚未发布。

- 取消 R50 提出的旧 INI 导入验证。1.x 用户在 Fusion 中重新设置。移除 MCM INI 读取和 SimpleIni 依赖，已有 2.0 TOML 继续使用。R47 存档规则不变。
- releasedbg / -NoStage / -Jobs 2 和 ConditionRegression 通过。完整包 `dist/releases/ConditionSystemFramework-v2.0.0-R51-FusionSettings.zip`，SHA-256 `9AC633BBD9163EF7591C6F471C0FCC034E44CAAB53699DC7CE1D619FDA84EE0B`。45 项相对 R49 修复包仅 DLL 变化。
- 2026-12-14，运行时 1.10.163。05:09:46 混修上限由 100% 调至 200%，saved=true。05:14:27 重启首次加载 juryCap=2、workbenchCap=2、logging=true，旧 INI 导入已停用。实际混修仍取配置和技能限制的较小值。
- 停用可选补丁后，CC 注册记录消失，武器列表从 30 降至 29，来源从 23 降至 22。护甲列表 21、概念 14，两类解析失败均为 0。主包无材料及满耐久分支正常，武器混修开窗 1 次，读档未重复初始化。护甲混修沿用 R49 实测。WRF 规则两次均无加载记录。
- 仅本地保存两组日志于 `build/logs/R51-before-20261214-051213489` 和 `build/logs/R51-after-20261214-051355`。包内 DLL SHA-256 `8E3C70B3A4988545E60628EB9EE489A0F102BAB0FF29AA53D2139B0879740C02`。
- 后续回归保留旧档世界散落装备重置、WRF 启用后的独立验证。R52 的实例诊断见上。

### R50 迁移收尾审计（2026-12-14，只读核查代码与资源）

对照 1.x `f6986352885cc022c826c27161c61f3f758f07cc` 与 R49 `646a3fb59c03ac4f4a46bf29b6cefe7c66f5d2da`。核心迁移已完成。以下核查复用 R47–R49 游戏记录，未新增游戏测试。

- 配置。用 Python configparser、tomllib 比对 1.x settings.ini 与 FusionOptions.inl。43 项 Mechanics 和 1 项 Debug 的键及默认值一致。40 项有 Fusion 控件，fPenaltyThreshold、fPenaltyMultMid、fPenaltyMultLow、fLinearMinMult 在两版均由配置读取。General 和 UI 的 23 项属于旧界面，含原小部件开关 bEnable。布局由 Fusion HUD 管理，直接混修需在 Fusion 中重新绑定。
- 导入。FusionSettings.cpp 仅在 TOML 缺失时读取 MCM/Settings/ConditionSystemFramework.ini。两个修理上限限制到 0–2，原 MCM 滑块范围 0.5–2 未变。Import 日志发生在 Fusion ConfigStore.cpp 的首次写盘之前，即使没有可用同名键也可能打印。现有日志缺少首次导入证据。
- 资源。Python zipfile、SHA-256 复核修复主包 45 项、CC 包 2 项、WRF 包 1 项，无重叠、用户 TOML、旧 MCM、SWF、PrismaUI 或 ItemUICards。保留 Fusion Framework 2.0 与 Fusion HUD。MSVC 14.44 dumpbin /dependents 确认唯一直接导入的模组 DLL 为 FusionFramework.dll。工作台仍调用游戏内置 GFx。data 中 DLL 仍为 1.0.8.0，ESP 为旧版，打包应按 README 指定构建 DLL 和独立分类资源，禁止把 data 直接当作安装包。
- Papyrus。与 1.x 比较，ConditionFramework.psc 仅调整耐久范围说明。7 个函数均有原生绑定并在 PEX 中找到名称。未执行逐函数游戏调用。
- 历史待办。旧 INI 导入在 R51 取消。R47 旧档重置未覆盖已加载世界散落装备。R49 实测含 CC 补丁，纯主包和 WRF 可选规则的独立实测尚缺。

### R49 开发基线（完整安装包与装备分类）

- 04:45 原完整包实测混修、材料修理、维修包成功，42 次磨损回读匹配。原主 ESP 仅含 12 个旧 FLST，50 个配置引用全部缺失，护甲概念为 0。原包停用。
- 改用从 ConditionSystemFramework Dev 核验的主 ESP，打包固定资源哈希。用 creation_lib 从 R49-Classification 完整包复核 50 处 FLST、57 处 KYWD，全部匹配。仅主 ESP 与 DLL 变化。releasedbg / -Jobs 2 / -NoStage 和 ConditionRegression 通过。
- 04:55–04:57 修复包实测（含 CC 补丁）。武器解析 30、护甲解析 21，失败均为 0。生成 14 个护甲概念、7 个附着点角色，三次混修达到 100%，存档未重置。
- 完整包 `dist/releases/ConditionSystemFramework-v2.0.0-R49-Classification.zip`，SHA-256 `15F277354390254FB057549391D3081098BE5825448047ED3B8991C09B26993B`，45 个条目与本地输入逐字节一致。

### R49 初版完整包（已替代）

- 本地基线 `ea6800d`，沿用 R48 已测试 DLL。主包 `dist/releases/ConditionSystemFramework-v2.0.0.zip` 共 45 个文件。CCSBJFO4003 补丁与 WRF 的 RobCo Patcher 规则分别打包。未改动 data。
- 三包逐文件 SHA-256 校验通过。离线比对 44 项默认值、96 个 Fusion 设置文本键和 CC 分类引用通过。旧 MCM 的 Mechanics、Debug 同名项只在首次缺少 TOML 时导入，两个修理上限限制在 0–2。
- 待验证完整包独立运行、已有设置保留及首次导入。首次导入成功时日志包含 `Imported legacy MCM settings into Fusion configuration`。未安装旧配置时无需该记录。

### R48 开发基线（独立混修快捷键与统一菜单）

- 基于 R47 `222fd57`。Fusion 按键绑定新增“直接打开混修菜单”，默认未绑定。快捷键选择主手装备，Pip-Boy 选择高亮物品。两个入口共用材料列表、空菜单提示和修理后关闭规则。
- 12 月 14 日 04:32 实测，两入口各开窗一次（4、6 个选项），同一件满耐久装备在两入口均被拦截。Pip-Boy 混修从 95.45% 到 100% 后自动关闭。无材料和满耐久可过修仅通过离线测试。
- releasedbg / -NoStage / -Jobs 2，ConditionRegression 通过。增量包 `build/package/CSF-2.0-R48-UnifiedJuryMenu-delta.zip`，DLL SHA-256 `8B2A59DFE7DB1E12AB70B66E0029301BF7BB967D65A05A8DE0D9E0F9DFC3448A`。

### R47 开发基线（旧档重置与过修范围）

- 基于 R45 `a671e49`。12 月 14 日 04:08 实测，112 个库存所有者，132 次写入，直接匹配 130 次，合并复核 2 次，无未确认及失败记录。保存后重读 CNDF 版本 1，跳过重置。世界散落物 0 件，仍待覆盖。
- releasedbg / -NoStage / -Jobs 2，ConditionRegression 通过。增量包 `build/package/CSF-2.0-R47-ResetVerify-delta.zip`，DLL SHA-256 `8C71DBCC8A4EA95AB0BD868DE21DFCD19566565EE87BA530C5E7BCECB3BE4463`。

- 仅在 1.x 的 BDMG 记录有效且没有 CNDF 标记时执行一次。玩家背包和能确认归玩家所有的可访问库存恢复到 100%。其他可访问库存及已加载的世界装备按初始耐久规则重置已有耐久。跳过动力装甲和排除项。未加载的物品可能保留旧数值。
- 升级前备份游戏存档与 F4SE 配套存档，另存新槽后重读。检查 `[CSF][Migration] R47 reset` 和写入汇总。重读原 1.x 存档会重新初始化。
- 已移除数值转换和 K 键入口。Fusion 耐久范围为 0–200%，关闭过修时最高 100%。

### R45 开发基线

- 基于 `5237d45`，装备初始化按实例分类，精确排除独立判断。兼容旧防化服和动力装甲配置，消耗修正先乘后加。混修页面替换继续暂停。
- releasedbg / -NoStage / -Jobs 2。ConditionRegression、耐久消耗、技能配置和分类检查通过。随包配置的 2,816 组倍率组合离线对照通过。
- 12 月 14 日 03:14–03:29 的 R45 日志记录 46 次装备分类，武器读回 72/72、护甲写入 7/7 匹配。HealthHit 收到 18 次命中，动力装甲覆盖跳过 12 件次。日志汇总无未完成记录。
- 待验证防化服专用匹配、精确排除、同一 FormID 不同改装引起的分类变化、混合伤害和 NG/AE。
- 增量包 `build/package/CSF-2.0-R45-Classification-delta.zip`，DLL SHA-256 `64EA7D3C4095CA01C5CB9BCA6EC3519F4985693CE3560B7869116BE364095A6B`。

### R40–R44 耐久消耗与分部位护甲磨损

- 在本地 `codex/csf-2.0-fusion` 的 R39（`3cbdcc5`）上修正弹药倍率、零磨损和固定消耗的组合。R42 增加武器读回与护甲逐次结算日志，使用 `Scripts/measure-wear-log.ps1` 汇总。
- R43 以 Fusion Framework 的 HealthHit 为玩家护甲受击来源，注册失败时沿用 TESHitEvent。写入前在游戏线程复核装备实例。R44 以分部位修正后的物理、属性伤害吸收量计算磨损，排除后续生命值倍率。缺少可用分部位结果时采用原始吸收量。
- OG 1.10.163 实测，R43 的 14 次命中产生 42 次匹配写入。R44 的两次躯干能量命中和两次爆炸产生 18 次匹配写入，武器读回 4/4。R44 普通物理直击、混合伤害和 NG/AE 尚待实测。
- releasedbg / -NoStage / -Jobs 2。ConditionRegression、耐久消耗、技能配置、分类检查通过。增量包 `build/package/CSF-2.0-R44-RegionalArmorWear-delta.zip`，DLL SHA-256 `B00867B2A4FF0895C57407D095505CDCE5C67A722F1992AA27AD97AA6BA92DB1`。

## 早期进度（2026-12-13）

CSF 2.0 在本地 `codex/csf-2.0-fusion` 继续开发。R22 源码提交为 `8b1b5f7a1d07d75a3f8d1af0245f55056430161c`。工作台修理已通过 OG 实机验收。后文的早期候选、旧依赖和待测清单按日期保留，工作台以本节为准。

### R23 独立 HUD 布局候选

配套 Fusion HUD 本地提交 `abc2ad3e0c70f35d5369503773647ad8710033ea`。CSF 使用旧 SDK 构建时也会查询 `FUSIONHUD_RegisterLayoutV1`，批量注册 `csf_heat` 和 `csf_unjam`，失败时沿用原有布局。两个 releasedbg 构建均通过，未部署。离线验证覆盖注册、撤销重做、布局族和预设读写。增量包 `build/package/CSF-2.0-r23-FusionHUD-Layout-delta.zip` 的 SHA-256 为 `4FF52C01DAE8C59BE7946718CE40D167D58D2FB8DAEB7C969EE9F1A5610E430A`。

待实机确认两个元素的独立预览、移动、缩放、隐藏、吸附、撤销重做、预设和保存后重载。日志应出现 `[CSF-HUD] Independent layout registration=true`。

### 工程整理与本地打包

- 运行时输入保留在 `data/`，Papyrus 源码迁至 `papyrus/Source/User/`，历史根目录副本归入 `archive/`，FallUI 参考源码归入 `references/`。项目入口使用 `mod.json`。
- 2.0 界面由 Fusion HUD 提供。项目布局检查和源码导出无需旧 SWF 或 FLA。打包跳过 SWF、PrismaUI、MCM 和 ItemUICards。
- 在隔离目录用 R22 DLL 验证了 2.0.0 打包、包内 DLL 哈希、源码导出、错误版本拒绝和重复输出保护。当前 `data/` 中的 1.0.8 DLL 保持原样，打包时使用 README 的 `-PluginPath` 参数。本次完整包未部署或实机验证。

- 已接入 Fusion Framework 的耐久读写、磨损、伤害与材料接口，整合 Fusion HUD、Fusion Settings 和中英文资源。旧存档转换范围见 README。打包脚本已调整，完整发行包尚未验收。
- 工作台由 CSF 计算动态费用，由 Framework 执行 QuoteCosts 和 Spend。R21 复核确认面板对应的原装备，R22 在弹窗期间屏蔽后台物品列表输入，关闭后恢复。维修包单独结算。
- 12 月 13 日 03:36，OG 1.10.163、Framework 1.9.0 WIP、HUD 1.8.2。用户确认鼠标悬停、连续修理、取消后恢复输入和维修包均符合预期。CSF 日志记录 11 次屏蔽和 11 次恢复、7 次材料结算成功、2 次维修包修理成功。两件 00004822 分别从 38.47% 和 75.63% 修至 125%。材料不足沿用用户确认的早期版本测试。
- R22 使用工作区 build-cpp.ps1 的 `releasedbg -NoStage -Jobs 2` 构建。Framework SDK 与导入库来自 `.worktrees/FusionFramework/healthhit-context-diagnostic` 及其 `build/windows/x64/releasedbg`，HUD SDK 使用本工作树 `build/hud-sdk-9159986`。增量包 `build/package/CSF-2.0-r22-Workbench-Input-FF190-delta.zip` 仅含 DLL，SHA-256 为 `CA47E1DE1687D389236D23E00A82E83F05CEBE3CF60E39D0CA36E27C33D76AC1`。打包完整版本前需核对 data 中的 DLL，R22 构建未更新该目录。
- 后续保留检视菜单 X 键崩溃排查、护甲混合伤害与其他运行时验证、旧存档转换和完整包检查。混修页面替换继续暂停。

### 分支用途

| 分支 | 用途与状态 |
|---|---|
| 本地 codex/csf-2.0-fusion | 2.0 主开发分支，继承本地 main |
| 本地 main | a96621d，保留两个开发分支的共同基线 |
| 本地 legacy/csf-1.x-workspace-root-resolution | f6986352885cc022c826c27161c61f3f758f07cc，独立保留 1.x 原生接口、旧 UI 和运行时文件 |
| origin/main、远端同名 1.x 和 2.0 分支 | 核对时同指 b81b969，属于独立的公开发布历史。发布时单独审查筛选后的源码，禁止直接推送完整开发树 |
| codex/csf-papyrus-mcm-refresh | ba5c6b0 已由 PR #1 合入 origin/main，保留原工作树供追溯 |

## 历史记录

## 检视菜单 X 键崩溃对照（2026-12-12）

- OG 1.10.163，Fusion HUD 1.8.1。R3、R4、R5 和停用 CSF DLL 均复现 Fallout4.exe+20D1B40 读取 0x50。crash-2026-12-12-21-00-29.log 模块表无 CSF，调用栈含 OnKeyUp、ButtonBarMenu::AdvanceMovie、FusionHUD.dll+002931F。用户反馈鼠标点击检视正常。具体触发组件待隔离。
- R5 仅用于对照。源码恢复 R4 的 inspectFrame 和 inspectHint 注册，测试包 build/package/CSF-2.0-Examine-20261212-r4.zip。检视按钮提交已返回，维修包实际使用待验证。

## Fusion Framework 1.8.1 与 HUD 1.8.2 接口（2026-12-12）

- 本轮替代 5529C5734159。Framework 上游 fbfceb64b9752dde03722e87c485cb859f3aa341，分支 codex/csf-healthhit-181 本地 68c74d26959e67db650841f2ec3e2bd58bf155e1。保留 HealthHit.source 和多运行时支持。CSF 注册前检查 FusionFramework_HealthHitLayout，缺少扩展时跳过分部位抗性回调。
- CSF 使用 FUSIONFRAMEWORK_DIR 指向 FO4/.worktrees/FusionFramework/healthhit-context-diagnostic，FUSIONFRAMEWORK_LIBDIR 指向其 build/windows/x64/releasedbg，FUSIONHUD_DIR 指向 CSF 的 build/hud-sdk-9159986（HUD 91599861a55cd6114d7b749947bf3daae0ec1a63 的 include/fusionhud/Abi.h 与 Provider.h）。
- 两个 DLL 已通过 releasedbg 构建和导入表检查。增量包 CSF-2.0-FusionFramework-1.8.1-HealthHit-20261212.zip 依赖完整 1.8.1 框架资源和单独安装的 HUD。待实测注册、分部位抗性、工作台 J 键与维修包 T 键。HUD 本体和汉化分支未改动。

## 2.0 护甲验证与后续工作（2026-12-12）

- 开发基线为 codex/csf-2.0-fusion 的 2114208a728129daada4e16eb5fdd64cf4d5ec79 加本地修改。以下早期候选仅供追溯。当前依赖带 HealthHit.source 和 EnablePlayerHealthTrace 的本地 Framework（SHA-256 前缀 5529C5734159）。
- OG 1.10.163.0 实机日志中，08:08 的 33 条 HP 追踪与提交值误差均小于 0.00001。08:18 的头部和躯干能量样本保留了 1.25 和 2.25 倍率。08:26:57.385 躯干能量命中按 8.53462 / 24 得到 35.56%，内衬扣 0.19，两件外甲各扣 1.28。该轮 13 条 HP 追踪均与提交值吻合。
- HealthHit 按实际吸收量限制可返还伤害，元素分项另算倍率。磨损按原始分项总和分档。混合伤害、玩家脚部映射、爆炸数值及其他运行时待验证。
- 本轮候选仅在开启详细日志且首次修正玩家伤害时请求 HP 追踪。框架仅提供开启接口。IIF 未加载时跳过旧卡片注册。两项行为待实机核验。
- 工作台仍需核对同基础物品多栈的选中项、材料预览及维修后刷新。旧属性预览仍由 OnIIFMessage_CND 提供，Fusion HUD 的 CND 显示已独立。混修页面替换继续暂停。

这是下一位 AI 或开发者的交接入口。开始工作前同时阅读 `mod.json`、作者指南、
实际发布 JSON 和最新运行日志。

## 2.0 Fusion 检查点（2026-12-06）

- 本地集成分支 `main` 和 1.x 标签 `csf-1.x-legacy-baseline` 锚定 `a96621d2c0c01d4330d84d9e74e582ab196a72a7`。公开仓库以 `b81b96964ba831ab78f2465ec322bc4f12ecdc30` 为当前基线，继续按 README 的筛选发布流程维护。
- 开发分支 `codex/csf-2.0-fusion` 已接入 Fusion HUD 的 weapon、inspectItem 和 itemRow 回调，现阶段使用 CSF 1.x 的耐久编码。
- 锁定工具链的 releasedbg 构建通过，使用 `-NoStage`。工作树内测试 DLL 位于 `build/windows/x64/releasedbg/ConditionSystemFramework.dll`，SHA-256 为 `8441D43CA80EC24C318424D49BC591F160D2650567A06A12ABAFD6B6EC32843D`。
- 用户替换测试 DLL 后确认主手 HUD、检视卡及 Pip-Boy 选中物品卡显示 CND。截图可见不同武器的 CND 填充长度不同，旧 CND widget 与 Fusion HUD 耐久条同时显示。开火后即时更新、双持、快速拾取、交易、护甲及超修未在本轮确认。
- 已验收的 HUD DLL 保留在 `build/accepted/7fe630b/ConditionSystemFramework.dll`。
- 后续候选将装备 HUD 实例解析交给 `condition::SelectEquippedWeapon`，交易价值交给 `items::AddValueModifier`，并移除 CSF 自己的价值 detour。客户端延迟加载 Fusion Framework 1.4.0。依赖头来自本地 Framework `da0d4d109bd65609e686b7fb70a4788ab63bfa04`，构建显式链接配套导入库，不引入其目录中的 CommonLib 静态库。
- 后续候选 releasedbg / NoStage 构建通过，DLL 位于 `build/windows/x64/releasedbg/ConditionSystemFramework.dll`，SHA-256 为 `F41419C0CE99E070248BD0C1E93775C6F0860ED4D23403284618F25E43178A16`。PE 导入表已确认两个 API 均来自延迟加载的 Fusion Framework DLL，用户确认本轮实机表现符合预期。已验收候选对应源码提交 `b43afd3a46410dad7d8f20b097963b6e1f937679`，DLL 已保留在 `build/accepted/b43afd3/ConditionSystemFramework.dll`。本轮未收到双持、单独报价数值或其他场景的分项测试记录。
- 磨损与修理候选通过 releasedbg / NoStage 构建，测试 DLL 为 `build/windows/x64/releasedbg/ConditionSystemFramework.dll`，SHA-256 为 `46B977221CB21BE9C77B46768C8E600E7AB53A55671A92AA0B4034CD23CC9673`。玩家右手武器磨损和 Jury Rigging 菜单维修包使用 Framework 的栈选择和 `WriteCondition`，武器归零后由 Framework 卸装。保持 1.x 耐久编码和原有磨损事件入口，实机待验。
- Fusion Pip-Boy 的混修快捷提示打开 Fusion HUD 维修窗口。窗口复用 CSF 的维修包、供体、上限和受保护供体政策，退出回到原 Pip-Boy。窗口不依赖旧 FallUI 的 SWF 布局切换。候选通过 releasedbg / NoStage 构建，DLL SHA-256 为 `C1867343EEE25B92591DBFB4616AB4379D6E9A3B1CEE4BDC27E5E9017103F20E`。打开、操作和关闭的实机验证待完成。
- 用户实机确认 Fusion Pip-Boy 已绘制混修提示，当前宿主底栏点击未触发。CSF 候选新增菜单输入键 J，并以相同键标更新底栏。新候选通过 releasedbg / NoStage 构建，DLL SHA-256 为 `736A2A1A1A44AE32767FBE0ED96B19A6080B8CEB7260BDC9CA2753465DE1F8B0`，按键与维修窗口仍待实机确认。
- 用户实机确认 J 能打开维修窗口，但要求以混修页替换当前 Pip-Boy 物品页。Fusion HUD 1.4.0 的公开 ABI 只提供 provider 标签内容和独立维修窗口。用 bgs-archive 0.1.0 提取安装包的 PipboyTabs.swf 后以 FFDec 核对，未找到可由 provider 调用的打开及返回导航接口。宿主应提供临时 ITEM 子页的进入与退出、保存原标签及光标、退出时刷新修理目标物品卡。CSF 继续提供当前目标、材料与维修事务。
- 截图中维修行 99% 是修后预览值。CSF 现在统一预览和写入的耐久取整，抵达规则上限时保留精确值，供体修复后发送当前物品变更通知。releasedbg / NoStage 构建通过，候选 DLL SHA-256 为 `EA03EFDBD9CD2E9412B47EE42740D23E51A66FA0D2F783A59FC612900927EE82`。2026-12-07 用户实机确认：修理并退出后，Pip-Boy 物品卡 CND 显示满条。混修页替换仍待 Fusion HUD 宿主接口。
- 后续需迁移原生耐久存储及磨损事件，分开核对战斗伤害阶段和护甲受击上下文。护甲、供体和工作台维修路径及 IIF 战斗接口仍沿用旧实现。

## 2.0 融合耐久存储转换（2026-12-12，已由 R47 重置方案取代）

- 标准存储改为 Fusion Framework 的 `ExtraHealth` 0.0–2.0：1.0 为 100%，2.0 为 200%。CSF 读写 helper、HUD 条件字段和修理写入已按该范围处理。
- 旧存档缺少 `CNDF` 版本标记时，在读档后尝试一次性转换玩家背包及当时由游戏库存接口暴露的库存。旧值低于 0.9 时乘 10；旧版视作未初始化的 0.9 及以上按 1.0 处理；最终限制在 0–2。未打开容器与世界物品可能漏转。
- Fusion HUD Pip-Boy 列表新增 K「转换旧版耐久」操作。选中确认仍为旧编码的物品后，5 秒内再按一次 K；实现通过 Framework `SelectEquipment` / `RefreshSelection` / `WriteCondition` 在游戏线程校验同一栈并写入。新旧值存在重叠，手动操作不可用于自动判断，重复或误用会改变数值。
- `DurabilityAPI.h` 的压缩/解压语义同步为标准值；该头文件仍是 CSF 对外 API，需后续审查是否保留。
- 本次 `releasedbg` / `-NoStage` 编译通过。候选 DLL：`build/windows/x64/releasedbg/ConditionSystemFramework.dll`，SHA-256 `5807BBAAA4D943E047C4FA8F434249C89AAF70600524E6BBB5508BE967DF20CF`。项目 `data/` 中运行时 DLL 未改动。未运行测试或游戏验证。
- 此检查点只完成耐久数值存储和尽力转换，不表示武器/护甲磨损、伤害、库存 UI 与其他所有功能都已迁移完毕；需继续逐条盘点，Jury Rigging 页面替换仍暂停。

## 2.0 功能迁移推进（2026-12-12）

- Fusion HUD 的 condition provider 已负责 weapon HUD、inspect 卡及列表行的 CND 字段；CSF 的 IIF item-card 回调不再添加重复的 CND 进度条。该回调仍保留旧修理/属性预览职责，IIF 整体移除尚未完成。
- 武器磨损成本已整理为 Fusion Framework `condition::Rules::weaponLoss`，由 Framework 选择射击/挥击对应的武器栈、写入条件并处理破损卸装。CSF 继续计算自己的配置、弹药、OMOD、技能和过热磨损系数，并负责卡壳与热量副作用。规则注册失败时旧扣减路径保留为回退。
- 普通护甲磨损仍由 CSF 的 `TESHitEvent` 路径计算，保留命中部位、吸收伤害、伤害类型、爆炸和护甲层级规则；耐久存储改通过 Framework 的 `SelectEquipment` / `RefreshSelection` / `WriteCondition` 读写并通知 condition revision。CSF 当前 Framework `Rules` 设置 `weaponLoss` 和 NPC 武器 `startingCondition`，`armorLoss` 为空，避免普通护甲重复扣耐久。
- NPC 武器初始化使用 Framework 的 `startingCondition` 生命周期、co-save 防重和栈写入；CSF 回调沿用现有武器战利品随机范围与战利品加成。CSF 的 NPC 库存扫描会跳过武器以避免先行初始化。Framework 当前接口不覆盖 NPC 护甲和普通容器库存，相关随机初始化仍由 CSF 处理。
- 上述迁移源码的 `releasedbg` / `-NoStage` 构建通过；候选 DLL SHA-256 为 `9FE47C857E8B8415993D985C0F481F14F5C54DD9EF4D1712BE7CF76FB685389D`，项目 `data/F4SE/Plugins` 中 DLL 未变。未运行测试或游戏验证。
- Framework 的 `ArmorRatingModifier(armor, instance)` 没有耐久值，`combatHealth(health)` 又同时用于武器和护甲；逐件部位抗性改由现有 pre-resistance damage modifiers 处理。

## 2.0 Framework 写入覆盖补充（2026-12-12）

- 普通背包内 condition 写入现在统一经过 Framework `SelectEquipment` / `RefreshSelection` / `WriteCondition`：包括 NPC/玩家库存初始化、战斗磨损、旧存档转换、装备修理、维修包、供体与工作台材料修理。工作台材料修理在扣除材料前捕获 Framework 选择，扣料后刷新同一实例再写入，避免依赖可能因库存变动失效的裸栈指针。
- 仍直接调用引擎 `ExtraHealth` 的路径限于没有可选库存实例的世界物件/脱离库存的遗留路径；这些对象不满足 Framework 当前 `SelectEquipment(owner, object, stackID)` 契约。
- 功能归属复核：Framework 提供的 NPC 初始耐久回调只覆盖 NPC 武器。NPC 护甲、容器/战利品库存和世界战利品目前没有等价回调，继续由 CSF 随机初始化。护甲抗性后续通过 Framework 现有的伤害修正回调实现部位差异，不扩展 armor-rating API。
- 本次工作台栈身份修复的 `releasedbg` / `-NoStage` 构建通过，候选 DLL：`build/windows/x64/releasedbg/ConditionSystemFramework.dll`，SHA-256 `140335ED93760D1C50D639DF971FCE40CF54BE49E2096C4E663A97EF8A89E47F`。`data/F4SE/Plugins/ConditionSystemFramework.dll` 未改动，SHA-256 仍为 `D604DC1DA7F05ED64E62A7B04BD6BA8B4F166366236CFBCCDF035CC064FFCCAE`。未运行测试或游戏验证。

## 2.0 逐件分部位护甲抗性（2026-12-12）

- 按 Owner 确认的目标，命中部位的覆盖护甲逐件提供抗性；其他部位的护甲不参与该次命中的部位抗性，角色的非护甲抗性来源保留。低于 50% 耐久时每件护甲的抗性系数为 `耐久 × 2`；高于 100% 时为 `1 + 0.2 × (耐久 - 1)`。
- 首轮日志显示 `AddHitModifier` / `AddTypedModifier` 执行时 `damageLimb` 为 `kNone`，物理 `physicalDamage` 为 0；该阶段无法按具体命中区域调整护甲。护甲耐久修正现移入配套 Framework `HealthModifier` 阶段，使用 `HealthHit.limb` 与借用的 HitData 分项，在原版抗性结算后按新旧分项伤害模型的比值修正 `healthDamage`。前置回调只保留武器耐久伤害倍率。
- 新实现从 `totalDamage` 与 `damageTypes` 推导物理和 typed 分项，按每件命中区域护甲的耐久曲线重算抗性，并保留非护甲抗性。新日志标签为 `[CSF][ArmorResistancePost]`、`[Channel]` 和 `[Piece]`。该分项换算是候选实现，尚需确认元素伤害日志中的 `totalDamage` / `damageTypes` 关系和实机伤害结果。
- 配套 Framework GitHub 1.7.0 源码 HEAD `3cac9e43b9d6feb82c569bb68ee4baf97ce1c8a3` 构建通过，DLL SHA-256 `5529C5734159D7F07A758651B9146A32C33E013AE10C616822C6DE5D1ADC13A2`。CSF `releasedbg` / `-NoStage` 构建通过，DLL SHA-256 `D456FDC26719F232190E1FC7F080740EA44DD02B73D4BB7C8B8E4DBE37EEC027`；`data/F4SE/Plugins/ConditionSystemFramework.dll` 仍为 `D604DC1DA7F05ED64E62A7B04BD6BA8B4F166366236CFBCCDF035CC064FFCCAE`。需用匹配的本地 Framework 与 CSF 候选进行运行时验证。

## 已完成

- 普通护甲 Schema 3：Material、Region、Grade、Ignore 与 PowerArmor 装备域。
- 护甲 FLST 递归编译、类型验证、循环检测和 BOD2 Region 兜底。
- 护甲实例角色：Size 只决定 Grade；Tier、Lining、Weave、Paint、Legendary、Misc
  作为修改器职责保留，不改变三层分类。
- `Equipment.Domain.PowerArmor` 在普通护甲分类前退出，保留原版动力装甲耐久。
- 可选 ArmorKeywords Bridge，且桥接 Provider 可覆盖原版基线。
- 武器 Classification Schema 3：
  - 可共存 `Weapon.Family`
  - 互斥 `Weapon.Handling`
  - 可选互斥 `Weapon.Configuration`
  - base/instance 上下文
  - 当前安装 OMOD 与 effective-added Keyword
  - Attach Point 角色及分组优先级
- Provider 排序模式：
  - `JsonPriorityFirst`
  - `PluginLoadOrderFirst`
- Jury Rigging Schema 3：
  - `sameBase`
  - `sameGroup`
  - `sameOptionalGroup`
  - `sharesAnyCategory`
  - `groupPair`
  - `always`
  - `optionalGroupMultiplier`
- Standalone Repair、Fallout4、YAE、Classic Skill System 技能 Provider。
- Over Repair Provider 已迁移到 Schema 3 分类：
  - 枪械使用 `Weapon.Handling.Pistol/Rifle/Heavy`
  - 近战使用 `Weapon.Family.Melee`
  - 护甲使用 `Armor.Material.*`
- 通用类别：WEAP 结果包含 `weapon`，ARMO 结果包含 `armor`。
- xEdit 审计脚本已区分导出武器与护甲 TSV。
- RobCo 武器修正规则用于校准明确的原版 Keyword 错误。
- 武器与护甲排除均已迁移到分类 Provider：
  - `Weapon.Flag.Ignore`
  - `Armor.Flag.Ignore`
  - 旧 `Durability/Consumption/Exclusions` 不再是运行时资格来源。
- 护甲 Jury Rigging 已使用可选 Grade 语义：
  - 两边都没有 Grade 时，`sameOptionalGroup` 允许匹配。
  - 只有一边有 Grade，或双方 Grade 不同，仍不匹配。
- 耐久消耗已接入分类结果：
  - 武器基础耐久由 `Weapon.Handling` 选择，Family 与 Configuration 提供叠加修正。
  - 护甲基础耐久由 `Armor.Material` 选择，Grade 与 Region 提供叠加修正。
  - 当前实例 OMOD 的最大耐久和磨损修正继续生效。
  - HUD、维修、战利品初始化、条件查询与实际扣减统一使用实例有效最大耐久。
  - 护甲磨损只响应 `TESHitEvent` 的物理、能量和爆炸命中；辐射及通用魔法效果不再扣耐久。

## 历史实机验证记录

以下内容是之前开发阶段的本地游戏验证记录，不是本次修改的验证结果，也不能由下面的纯逻辑 regression 自动重现。涉及分类、维修、耐久或 UI 生命周期的改动后，应重新运行游戏并检查新日志。

此前日志曾记录：

- `CSF_Weapons.json` 与武器排除 Provider 成功注册，共 22 个武器来源。
- 护甲注册表成功编译 14 个概念和 7 个 Attach Point 角色。
- Jury Rigging 选择 `StandaloneRepair.esp.json`，
  `ProviderPriority=1000`。
- 同基础 WEAP 仍需具有相同 `Weapon.Handling`，命中
  `Exact Base Weapon With Same Handling`，优先级 300；同一模块化基础记录的
  Pistol 与 Rifle 实例不会再因 FormID 相同而互相供体。
- 10mm 手枪和自制手枪都得到
  `Weapon.Family.Ballistic + Weapon.Handling.Pistol`。
- Repair 25 后，不同基础记录但 Family 与 Handling 相同的装备可以混修。
- 双手近战跨基础记录命中
  `Melee: Same Handling (Repair 25)`，优先级 200。
- Ballistic Pistol 与 Ballistic Rifle 因 Handling 不同而被拒绝。
- Ballistic Rifle 与 Energy Rifle 在 Repair 25 因不共享 Family 而被拒绝。
- 普通护甲在 Repair 25 使用 Material + Region + 可选 Grade；无 Grade 的同材质、
  同区域衣物可以正常互修。
- Textile 衣物在 Repair 25 可使用同 Region 的服装规则；其他材质仍遵循护甲规则。
- Repair 50 放宽为同 Material + Region，Repair 75 放宽为同 Region，
  Repair 100 允许普通护甲通用混修。
- `Armor.Flag.Ignore`、`Weapon.Flag.Ignore` 与 `Armor.Flag.NoDonor` 在候选生成前过滤。
- 已验证日志中没有错误、警告或未解决分类冲突。

日志路径：

```text
local game log path
```

## 权威实现与配置

```text
src/ClassificationManager.cpp
src/ArmorConceptRegistry.cpp
src/ProfileManager.cpp

data/F4SE/Plugins/ConditionSystemFramework/Classifications/Defaults/CSF_Weapons.json
data/F4SE/Plugins/ConditionSystemFramework/Classifications/Defaults/CSF_Weapon_Exclusions.json
data/F4SE/Plugins/ConditionSystemFramework/Classifications/Defaults/CSF_Armor_Concepts.json
data/F4SE/Plugins/ConditionSystemFramework/Classifications/Defaults/CSF_Armor_Exclusions.json
data/F4SE/Plugins/ConditionSystemFramework/Classifications/Integrations/CSF_ArmorKeywords_Bridge.json
data/F4SE/Plugins/ConditionSystemFramework/Classifications/Integrations/CSF_ArmorKeywords_Exclusions.json
data/F4SE/Plugins/ConditionSystemFramework/Classifications/ProviderSelection.json

data/F4SE/Plugins/ConditionSystemFramework/Durability/Consumption/Weapons/VanillaWeapons.json
data/F4SE/Plugins/ConditionSystemFramework/Durability/Consumption/Armors/01_Vanilla_Armors.json
data/F4SE/Plugins/ConditionSystemFramework/Durability/Consumption/CategoryModifiers/VanillaCategoryModifiers.json

data/F4SE/Plugins/ConditionSystemFramework/Repair/ProviderSelection.json
data/F4SE/Plugins/ConditionSystemFramework/Repair/JuryRigging/StandaloneRepair.esp.json
data/F4SE/Plugins/ConditionSystemFramework/Repair/OverRepair/You Are Exceptional.esp.json
```

## 构建与测试

从本仓库根目录运行：

```powershell
.\scripts\build.ps1 -Configuration releasedbg -RunTests
```

脚本会按工作区配置选择 CommonLibF4，构建 DLL；指定 `-RunTests` 时还会构建并运行 `ConditionRegression`。该程序测试纯逻辑 helper，不模拟 Fallout 4、F4SE consumer、co-save 迁移或 MO2 runtime。

本次纯逻辑回归结果：

```text
[PASS] armor phases, skill tiers, repair maxima, weapon degradation, INI normalization, unjam lifecycle, provider strength, API routing, and instance cache state
```

旧开发记录中的 `scripts/test-weapon-classification.ps1` 不在公开仓库中，不能作为 clean checkout 的测试命令。MO2 同步脚本属于宿主工作区工具，也不随公开源码仓库发布；部署时使用所在工作区的同步流程，并确认构建产物已经通过验证。

同样，单元回归不代替以下游戏内验证：读档/新游戏时取消排障、F4SE 外部插件消息往返、不同 widget backend 组合，以及 stack split/merge 后武器故障身份是否保持稳定。

## 下一阶段

- 审核 `Durability/Consumption` 的武器、护甲、OMOD、弹药和 Modifier 消耗配置。
- 评估耐久消耗是否应直接复用 Classification Schema 3 的概念，而不是继续维护
  独立的具体 FormID/Keyword 名单。
- 核对开火、近战命中、物理受击和魔法受击事件到最终耐久扣除的完整计算链。
- 核对 DamageFormula、基础最大耐久、平面消耗、倍率修正与当前实例 OMOD 的组合顺序。
- 添加多 Family、Grip 切换 Pistol/Rifle、Receiver 改 Family、
  Shotgun/Sniper 冲突、社区 AP 和 ArmorKeywords 优先级测试。
- 实机验证同 FormID 多 stack 在转移、堆叠拆分/合并、OMOD 修改和重新装备后的故障/热量身份；目前 stack 地址稳定性仍是待验证假设。
- 系统稳定后降低或按开关控制 `JuryDiag` 日志量。
- 继续处理天然攻击、机器人、炮塔和不可持有 WEAP 的资格过滤，不污染分类 FLST。

## 不变量

- 存档不保存分类结果，每次数据加载后重新计算。
- 外部 FLST 不写入 CSF 主插件。
- 不扫描全部可安装 OMOD。
- 不使用 FLST 成员顺序表达优先级。
- 不用遍历顺序解决同强度互斥冲突。
- CSF 主 ESP 不直接依赖 ArmorKeywords。
- JSON 不使用解析后的 `FE...` FormID。
- 分类 ID 大小写必须完全一致。
