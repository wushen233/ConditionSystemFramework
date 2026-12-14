# Condition System Framework Configuration

JSON 文件支持 `//` 和 `/* ... */` 注释。

## 目录职责

- `Classifications/`：装备事实分类。武器和普通护甲均使用 Schema 3。
- `Durability/Consumption/`：武器、护甲、弹药和 OMOD 的耐久消耗 Profile。
- `Durability/DamageFormula/`：伤害到耐久损耗的全局公式。
- `Repair/JuryRigging/`：混修技能与兼容规则 Provider。
- `Repair/OverRepair/`：过量修理上限 Provider。
- `Repair/RepairKits/`：修理包 Profile。
- `Loot/ConditionBonus/`：战利品初始状况技能 Provider。
- `Loot/InitialCondition/`：NPC 装备初始耐久规则。
- `Repair/VendorServices.json`：商人维修资格、技能、服务范围和价格。缺失时关闭维修服务。
- `Repair/VendorSocial.json`：可选的 REPUTATION 声望组与倍率。未安装声望模组时沿用商人基础报价。
- `Repair/VendorPatches/`：独立兼容补丁目录，可自行创建。

## Provider

分类 Provider 是贡献式：所有 `requires` 均满足的文件都会加载并虚拟合并。
排序方式由 `Classifications/ProviderSelection.json` 控制。

Repair 与 Loot 每个子模块只选择一个 Provider。Provider 必须声明
`RequiredPlugin`；插件缺失时跳过。选择方式由模块根目录的
`ProviderSelection.json` 控制：

- `JsonPriorityFirst`
- `PluginLoadOrderFirst`

## 分类到修理

武器分类：

```text
Weapon.Family.*
Weapon.Handling.*
Weapon.Configuration.*
```

护甲分类：

```text
Armor.Material.*
Armor.Region.*
Armor.Grade.*
Armor.Flag.Ignore
Equipment.Domain.PowerArmor
```

运行时还会给 WEAP 添加 `weapon`，给 ARMO 添加 `armor`。Jury Rigging
使用这些分类和 `sameBase`、`sameGroup`、`sharesAnyCategory` 等条件决定供体。

详细作者文档：

```text
projects/ConditionSystemFramework/docs/Classification_Repair_Author_Guide_CN.md
projects/ConditionSystemFramework/docs/Classification_Repair_Author_Guide_EN.md
```

当前开发交接：

```text
projects/ConditionSystemFramework/docs/DEVELOPMENT_STATUS.md
```

## NPC 初始耐久

在 `Loot/InitialCondition/` 新增独立的 JSON 文件，重启游戏后生效。参考同目录的 `Fallout4.esm.json`。启用战利品耐久随机后，仅在生成 NPC 装备初始耐久时匹配。地图容器、预置尸体和已有耐久不变。NPC 磨损开关独立控制后续消耗。

```json
{"schema":1,"rules":[
  {"name":"VeteranRaider","priority":200,"faction":"Fallout4.esm|0x01CBED","minLevel":30,"weapon":[0.5,0.8]}
]}
```

每条规则须有名称、至少一个筛选条件和至少一种装备范围。阵营 `faction`、角色关键词 `keyword`、NPC 基础记录 `npc` 使用 `插件名|十六进制本地ID`。等级上下限 `minLevel` 和 `maxLevel` 含端点。所有已填条件须同时满足。

`weapon` 和 `armor` 各自取首条匹配的范围，数值为 0 到 1，允许上下限相等。优先级 `priority` 默认 0，较大优先，同级按文件名升序和文件内顺序匹配。未命中使用全局 NPC 设置。无效规则跳过并记录日志。

可选扩展可在 JSON 顶层填写 `"requiresPlugin": "DLCCoast.esm"`，对应插件未启用时跳过整个文件。机械军团、远港、核子世界和英克雷残部各自独立配置。扩展阵营的默认优先级高于原版阵营。仅对已纳入耐久系统的装备生效。


## 商人维修

未匹配规则的商人默认不提供维修。新增商人请在独立补丁中写入 `"Enabled": true` 并指定 `Skill`，仅启用时默认技能为 50。使用已有商人阵营的 NPC 继承该阵营规则。要单独排除其中一名 NPC，可在 Actors 或 References 中对其设置 `"Enabled": false`。仅调整已有商人的技能、声望或范围时无需重复声明资格。

在 Fusion 设置中调整声望联动、优惠和加价幅度。100% 保留配置的差价。仇视拒绝维修默认关闭。修改补丁和声望组后重启游戏。


将独立 JSON 放入 `F4SE/Plugins/ConditionSystemFramework/Repair/VendorPatches/`。修改后重启游戏。仅处理原本符合交易条件并有商人货箱的 NPC，补丁不会创建商人或货箱。

### 规则

- 从低到高依次为 Classes（职业）、Factions（商人阵营）、Actors（NPC 本体）、References（具体引用）。每层先应用主配置，再按文件名升序应用同层补丁。后面的同名字段覆盖前面的字段。建议用两位数字作为文件名前缀。
- 键使用插件名和本地十六进制编号，例如 `Fallout4.esm|002CBF`。可加 0x，不含运行时加载序号。未加载的目标跳过。
- Enabled、Weapons、Armor、Apparel 为布尔值。Skill 取 1 至 100，PricePercent 取 1 至 1000。Reputation 使用 VendorSocial.json 中已有的组名，空字符串取消继承的声望。
- Allow 和 Deny 分别整体覆盖同名对象。用 {} 清除继承的限制。每个对象可包含 Forms（基础物品编号）、Keywords（关键词编辑器 ID）、Categories（CSF 分类 ID）。每个列表至少填一项。不同列表和列表中的条目均按任一命中处理。
- 先应用 CSF 耐久资格和大类开关。Deny 命中即排除，非空 Allow 至少命中一项才显示。匹配时读取当前实例。没有安装的物品不会命中 Forms。
- 日志中搜索 VendorPatch 查看文件加载和错误。格式错误会跳过整个文件。修改前建议保留原配置。

### 默娜示例

仅开放护甲类记录（含服装）及指定基础物品，排除 CSF 识别为头部的记录。技能设为 75，继承原价格倍率。

```json
{
  "Actors": {
    "Fallout4.esm|0x002CBF": {
      "Skill": 75,
      "Reputation": "DiamondCity",
      "Allow": {
        "Keywords": ["IS_ARMOR"],
        "Forms": ["Fallout4.esm|0001F669"]
      },
      "Deny": {
        "Categories": ["Armor.Region.Head"]
      }
    }
  }
}

```
