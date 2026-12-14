# R54 耐久消耗与属性衰减审计

2026-12-14，基线 `8a29cbd3685ed45899fc8927026c1acc4e815692`。本轮只读审计，复用 R53 实测和已有回归程序。

## 实测复算

归档 `build/logs/R53-20261214-054226073/ConditionSystemFramework.log`。按 WeaponWear 的 use 编号关联计算和回读。611 个唯一编号全部配对，observed 与 expected 在日志精度内完全一致。两组均为 HeavyWeaponBase，非近战，普通耐久区间，附件、弹药、技能和全局倍率均为 1，固定项为 0。

| FormID | 次数 | 每次消耗 | 有效上限 | 每次下降的百分点 |
| --- | ---: | ---: | ---: | ---: |
| 0001F669 | 24 | 1 | 3200 | 0.03125 |
| 000E27BC | 566 | 1.15 | 2880 | 0.03993 |
| 000E27BC 过热 | 21 | 2.30 | 2880 | 0.07986 |

按 cost / (before − expected) 的中位数反推上限并取整，再逐条核对下降量，最大比例误差约 1.06×10⁻⁷。与 Consumption 下 VanillaWeapons.json 的 3200 及 VanillaCategoryModifiers.json 的 0.90 上限、1.15 消耗组合吻合。日志未列出具体分类修正名。第二组常温单位使用的比例损耗比第一组高约 27.78%，两个倍率共同生效。

## 计算与写入

- ProfileManager.cpp 1225–1249、ConditionDurability.cpp 569–595、680–840、ConditionWear.h。按实例分类上限叠加启用的 OMOD 上限倍率。武器基础速率乘传奇、改装、关键词、弹药及技能倍率，再加改装与技能固定项，乘全局和过热倍率。附件综合倍率为零时跳过固定项。扣除后不足 0.5 点归零，其余保留小数。
- ConditionDurability.cpp 1070–1186。护甲按固定消耗、吸收伤害或冲击公式选取基础值。吸收路径考虑阶段、层次、动力甲及弹药，冲击路径考虑硬度与抗性。叠加改装和技能后，正消耗至少为 0.01 点，再乘全局倍率。耗尽保留 ARMOR_MIN_ENGINE_HEALTH，写入前由 Fusion 复核选中栈。
- ConditionMath.h 37–83、ConditionDurability.cpp 147–152、243–275、446–480、ConditionHooks.cpp 283–371。默认倍率如下。护甲列仅作用于命中部位的受管护甲抗性贡献，最终受伤还取决于其他抗性及伤害通道。价值列为取整前倍率，正原价最低保留 1。

| 耐久 | NV 伤害 | 76 伤害 | 护甲抗性 | 价值 |
| --- | ---: | ---: | ---: | ---: |
| 25% | 0.5 | 0.625 | 0.5 | 0.25 |
| 37.5% | 0.75 | 0.6875 | 0.75 | 0.375 |
| 50% | 0.75 | 0.75 | 1 | 0.5 |
| 75% | 1 | 0.875 | 1 | 0.75 |
| 100% | 1 | 1 | 1 | 1 |
| 125% | 1.05 | 1.05 | 1.05 | 1.05 |
| 200% | 1.2 | 1.2 | 1.2 | 1.2 |

## 后续处理顺序

1. 护甲缺失记录。ConditionDurability.cpp 409–417 调用 ConditionLoot.cpp 97–115 初始化后若仍无 ExtraHealth，按 0.1 起算。ConditionCore.cpp 686–706 的常规读取会尝试 ExtraCharge，缺省为 1。若后续选择和写入成功，就可能从 10% 扣减。建议先核对框架返回值，初始化失败时跳过写入并记录原因，覆盖满耐久省略记录、初始化失败和已有正常记录三种情况。
2. 故障免疫。ConditionDurability.cpp 697–734、799–802 的使用阶段检查 immuneToJam，ConditionEvents.cpp 255–270 的换弹阶段直接调用 RollForJam。ConditionCore.cpp 119–158、474–481 未合并实例免疫。Legendary.json 的 NeverBreak 明确要求免疫。建议两阶段共用实例免疫解析，低耐久下记录是否进入随机判定，并用同类普通实例对照。
3. 补测衰减。R53 日志仅记录 HealthHit 提供方注册，缺少护甲磨损、ArmorResistancePost 和 DamageCallbackTest 样本。下一轮优先记录有效上限、命中分类、衰减模式、输入耐久、最终倍率与写入结果。覆盖 37.5%、50%、75% 两侧及等值，125% 过修，非默认改装与技能，分开核对物理与类型伤害。

离线复核通过 `build/windows/x64/releasedbg/ConditionRegression.exe` 和 `Scripts/test-durability-consumption.ps1`。以上两项风险来自源码检查，本次日志未复现。
