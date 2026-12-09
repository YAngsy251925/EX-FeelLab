# Feel Lab — 气与资源架构 v1

> 日期：2026-12-09
> 状态：设计定稿，按 §8 顺序落地。本文取代 `FEEL_LAB_战斗机制设计_v1.md` §3 中「重击蓄力」的部分。
> 边界：气是**数值层**，属于 GAS；手感仲裁仍在 `UFeelCombatComponent`。两者只通过门禁查询通信。

---

## 0. 本期范围变更

| 项 | 变更 |
|---|---|
| 重击蓄力 | **暂时取消**。重击不再有占位/蓄力段，按下即按当前可支付档位释放 |
| 重击分档 | 保留（20 / 40 / 60，自动降档） |
| 格挡 / 精防 | 保留设计，落地顺序见 §8 |
| 联机 | 保留设计（权威 + 预测 + 回滚），本期只做属性复制与权威路径 |

---

## 1. 五条不变量

1. **气只有一个真值**：`UFeelAttributeSet::Qi`。任何代码不得直接写，只能经 GameplayEffect 或属性集自身的钳制函数修改。
2. **不消耗 = 不应用效果**。轻击 / 闪避 / 移动不产生任何气相关效果，不是"消耗 0"。
3. **门禁在应用前，结算在应用中，表现层在应用后**。门禁查询不得顺带扣气。
4. **所有数值变化在服务端产生**。客户端只预测显示，不改权威值。
5. **气不参与手感仲裁**。窗口、帧、取消由 `FeelCombatComponent` 负责；它只读 `Qi` 做能否释放的判断。

---

## 2. 分层与所有权

| 层 | 负责 | 不负责 |
|---|---|---|
| 属性层 `UFeelAttributeSet` | `Qi` / `MaxQi` 的存储、钳制 `[0, MaxQi]`、复制、变化广播 | 何时变化、变化多少 |
| 数值层 `UFeelQiComponent` | 选择可支付档位、应用 Cost/Gain、对外暴露 `CanAfford` / `Spend` / `Gain` | 招式窗口、取消规则 |
| 仲裁层 `UFeelCombatComponent` | 窗口、能否起手、能否取消 | 改 `Qi` |
| 表现层 UI / 特效 | 订阅 `OnQiChanged` | 参与判定 |
| 网络层 ASC | 复制、预测、回滚 | 业务规则 |

---

## 3. 属性与效果定义

> 实现说明：GameplayEffect 用**原生 C++ 子类**（`UGE_QiCost` / `UGE_QiGain`，见 `Feel/Combat/FeelQiEffects.h`），不是 GE 蓝图资产。
> 原因：`FGameplayAttribute::AttributeName` 是只读派生字段，脚本无法把蓝图 GE 的 Modifier 属性改到 `Qi`；原生类可直接在构造函数里写 `Modifiers`。
> 幅度用 **SetByCaller（键 `Data.Qi`，FName 版）**，符号由传入的 Delta 自带：负=扣气，正=回气。
> 反面教训：`ScalableFloat × Spec.Level` **不可用**。源码 `GameplayAbilities/Private/ScalableFloat.cpp` 的 `EvaluateCurveAtLevel` 在“无曲线”分支直接 `OutValue = Value; return true;`，Level 只在有曲线时参与求值；实测表现就是扣气只扣 1 点（100 → 99）。

| 效果类 | 类型 | 配置 | 用途 |
|---|---|---|---|
| `UGE_QiChange` | Instant | Modifier: `Qi`，`Additive`，Magnitude = `SetByCaller(Data.Qi)` | 扣气与回气共用；符号由 `Spec.SetSetByCallerMagnitude` 传入的 Delta 决定 |

属性部分：

```cpp
UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_Qi)
FGameplayAttributeData Qi;        // 当前气，默认 100

UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxQi)
FGameplayAttributeData MaxQi;     // 上限，默认 100
```

- 只复制这两个。派生值（够不够放某档、是否破防）**不复制**，本地算。
- 钳制写在 `PreAttributeChange`：`Qi = clamp(Qi, 0, MaxQi)`，`MaxQi >= 0`。
- 变化广播走 `OnQiChanged`（含 OldValue 与 Instigator），UI 只订阅、不轮询。

---

## 4. 消耗配置（本期定稿口径）

**消耗配在招式表里，不写代码。** `DT_CombatMoves` 新增一列：

| 列 | 类型 | 含义 |
|---|---|---|
| `QiCost` | float | 本招消耗的气；**0 = 不消耗**（轻击、闪避、移动永远 0） |
| `QiEffectOverride` | `TSoftClassPtr<UGameplayEffect>` | 可选：本招专用的 **GE 资产**。填了就忽略 `QiCost`，改用资产自带的 Modifier 幅度 |

当前表值：`Attack.Light` / `.02` / `.03` = 0，`Attack.Heavy` = **60**。

唯一的全局规则在 `UFeelQiComponent` 上：

- `ReserveFloor = 20`（保底下限，气永远打不空）
- 可支付条件：`Qi - QiCost >= ReserveFloor`
- 不够则**拒绝起手**并给出可读原因（日志 + `RejectedIntentCount`），不静默降级成别的招

> **GE 用类还是用资产**（对应上表两列）：
> · 瞬时扣气/回气：只有"减多少"这一个维度，数值放表里（`QiCost`）+ 一个可复用 GE 类（`UGE_QiChange`）最快；
>   做成资产只会产生一堆只差一个数字的 GE，改数值还得逐个开资产。
> · 持续/带标签/带表现的效果（格挡流失、破防硬直、精防窗口）：**必须是 GE 资产**，因为 Duration / Period / GrantedTags / Stacking / Cue 都是资产级配置。
> · 因此 `QiEffectOverride` 是给后者预留的接口：某招要特殊结算就指向手建的 GE 资产，代码不动；
>   等这类效果多到需要复用（一个破防 GE 被多处引用）时，再引入 `DT_Effects` 做"行名 → 资产"映射才有价值，
>   现在加那一级只是把"改一个数字"变成"改两个表"。
>
> 为什么不再用"档位数组"：蓄力取消后，档位失去了唯一用途（原本用来按蓄力档位选消耗）。
> 改成每招一个绝对消耗值后，改成本只需要改表，不必去角色组件上找档位表对齐，也就没有"表和组件两处打架"的问题。
> 将来若恢复蓄力，再引入"同一招的多个消耗档"，届时应做成独立的成本表，而不是回到组件里塞数组。

---

## 5. 六条规则的实现映射

| 规则 | 实现 |
|---|---|
| 轻击 / 闪避 / 移动不耗气 | 不应用任何效果 |
| 命中回气 | 服务端伤害结算之后调用 `UFeelQiComponent::Gain`（内部应用 `UGE_QiGain`），**不由客户端上报触发** |
| 格挡持续耗气 | 应用 Infinite + Period GE（后续新建 `UGE_QiDrainBlocking`，同一幅度机制），退出或破防时移除；**禁止 Tick 里逐帧减** |
| 气空破防 | `Qi` 由 >0 变 0 且持有 `State.Blocking` → 移除 Drain、应用 `GE_GuardBreak` |
| 重击消耗 | 表里 `QiCost=60`；起手前 `CanAfford(60)` 只读查询，蒙太奇播成功后 `Spend(60)` → `UGE_QiChange`（Delta = -60） |
| 精防 | 点按应用 `GE_ParryWindow`（120ms）；窗口内被击中 → 自身不扣气、削敌气、进反击 |

---

## 6. 联机设计

1. **权威在服务端**：ASC 在 `AEXPlayerState`（现状），`Qi` 用 `ReplicatedUsing`。客户端不得应用改 `Qi` 的效果。
2. **预测**：重击消耗走 GAS 预测（Instant GE + `SetByCaller(Data.Qi)`），服务端拒绝时属性预测自动回滚。
3. **不预测的部分显式承认**：格挡流失、命中回气、破防由服务端事件驱动，客户端只做显示插值，代价约 1 RTT。
4. **不做每帧复制**：连续量用 period GE，UI 插值抹平，逻辑判定用权威值。
5. **延迟补偿**：回气挂在服务端伤害结算之后，不接受客户端"我命中了"的上报。
6. **反作弊**：客户端算出的档位只用于 UI 提示；服务端提交时用真实 `Qi` 复核，不一致即拒绝。

---

## 7. 边界与坑

1. 格挡与受击同帧：先结算格挡耗气与破防判定，再结算伤害。
2. `Qi == Cost + Floor` 属边界值，允许；需单测覆盖。
3. 破防期间禁止格挡与重击，只允许受击/闪避。
4. 重生 / 换 Pawn：`Qi` 初始化必须走同一入口（`PossessedBy` 后一次钳制），否则出现"满血空气"。
5. 禁止在 Tick 里改属性（等于每帧一次复制压力）。
6. UI 的预测值与权威值会短暂不一致，显示层必须收敛插值，不得双条轮显。
7. 破防不是掉血：破防只产生状态标签 + 硬直效果，不写 `Health`。
8. 本期无蓄力，因此不存在"蓄力被打断需退款"这条路径；将来加回时必须先定义退款或降档策略。

---

## 8. 落地顺序与验收

| 步 | 内容 | 验收 |
|---|---|---|
| 1 | `Qi` / `MaxQi` 属性 + 钳制 + 委托 + 复制 | 双端读数一致；边界 `[0, MaxQi]` 有单测 |
| 2 | `UFeelQiComponent`：档位解析、`CanAfford` / `SpendTier` / `Gain`，先走属性通道 | 三档消耗与降档正确；气不足给出可读拒绝原因 |
| 3 | ~~建 GE 资产~~ 已改为原生 `UGE_QiCost` / `UGE_QiGain`；组件只走 GE，无直接改属性通道 | 气的变化必须能在 GE 管线里观察到（`PostGameplayEffectExecute` 有日志） |
| 4 | 重击接入：表里 `QiCost`，起手前查询、蒙太奇播起后扣费 | 表内改成本即刻生效；不足时拒绝且日志可读 |
| 5 | 命中回气（服务端结算后） | 回气量与命中次数成正比；客户端上报无效 |
| 6 | 格挡 Drain GE + `State.Blocking` + 破防 | 按住持续掉气；气空进破防硬直；硬直中不可格挡 |
| 7 | 精防窗口与成功结算 | 120ms 内成功、窗口外必失败，可量化 |
| 8 | 联机预测与回滚 | 0/50/100/150ms 四档的激活成功率与回滚率 |

---

## 9. 新增量化指标（接进 F 的 metrics）

- 气的流入 / 流出比（每场）
- 重击降档率（想放高档但被降档的比例）
- 破防触发率、破防后 2 秒内死亡率
- 精防成功率（窗口内命中 / 总点按）
- 联机：各延迟档的激活拒绝率与预测回滚率

---

## 10. 执行状态（滚动）

| 步 | 状态 | 证据 |
|---|---|---|
| 1 属性 + 钳制 + 复制 | 已实现 | `Qi`/`MaxQi` 入属性集，`PreAttributeChange` 钳制；PIE 中 `get_qi()` 读回 100 / 100 |
| 2 组件（档位/门禁/结算） | 已实现 | `SpendTier(2)` 返回成功；气不足时返回可读原因且不改数值（逻辑见 `SpendTier`） |
| 3 走 GE 管线 | **已实测通过** | PIE：`重击消耗：100.0 -> 40.0`（3 档 60）、`回气：40.0 -> 100.0` 被钳到上限、再次扣费 → 40.0；无“未改变气”告警 |
| 4 表内 `QiCost` | **已实测通过** | `HeavyAttack01.qiCost=60`（其余 0），A4 注入重击：`100.0 -> 40.0`；改表不需要改代码 |
| HUD | 已实测 | `Feel.DebugQi`（默认 1）左上角实时显示；截图见 `Docs/shots/qi_hud_100.png` / `qi_hud_40.png` |
| GE 资产覆盖接口 | 已实现（未用资产验证） | `QiEffectOverride` 列 + `SpendConfigured/CanAffordConfigured`；当前重击仍走 `QiCost=60`（复测 100→40） |
| 1 的“边界单测” | 未写 | 目前只有 PIE 手测；`-nullrhi` 自动化测试待补 |

> 教训记录：路线曾错误地用过 `ScalableFloat × Level`，实物表现为“扣 1 点”，已改为 `SetByCaller(Data.Qi)`。

---

## 11. 关键取舍一句话

**气的"多少"全交给数值层（GE / 属性集），气的"什么时候能花"留在仲裁层。** 这样现在只加属性与一个组件，等 G 阶段迁 GA 时不用动资源层；联机要的预测与回滚是 GAS 自带能力，只要坚持"数值只由 GE 改"就不会退化成手写同步。
