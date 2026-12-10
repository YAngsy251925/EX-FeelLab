# Feel Lab — 气与资源架构 v1.1（定稿修订版）

> 日期：2026-12-10（基于 2026-12-09 v1 修订：统一移除旧档位残留口径，对齐 UE 5.8 GAS 预测与薄壳 GA 演进边界）
> 状态：阶段 1–4 与联机基础设施硬化已落地并编译通过；阶段 5–8 按 §8 演进至“薄壳 GA + 帧表内核”。
> 关联总纲：`EX_3C与动作战斗架构总览_v1.md`
> 边界：气是 **GAS 数值层**（唯一真值在 `UFeelAttributeSet::Qi`）；手感帧推进留在战斗层。两者通过只读门禁与带 `FPredictionKey` 的结算接口通信。

---

## 0. 本期范围与已定口径

| 项 | 定稿口径 |
|---|---|
| 重击蓄力与分档 | **取消**。不再维护档位数组或自动降档逻辑；重击按表内固定 `QiCost` 释放，后续若恢复蓄力再独立建成本表 |
| 保底下限 | 保留 `ReserveFloor = 20`（主动招式消费不可打空；只有格挡持续耗气可跌至 0 触发破防） |
| 格挡 / 精防 / 破防 | 保留设计，**直接纳入阶段 G 薄壳 GA + Duration/Infinite GE 落地**，不在 `FeelCombatComponent` 内重复手写状态机 |
| 联机 | 权威在服务端 + 客户端预测走 GAS `FScopedPredictionWindow` / `FPredictionKey`；基础设施（`AEXPlayerState` 100Hz 同步、SimulatedProxy 取 ASC、`PreAttributeBaseChange`）已前置硬化 |

---

## 1. 五条不变量

1. **气只有一个真值**：`UFeelAttributeSet::Qi`。任何业务代码不得直接写，只能经 GameplayEffect 或属性集自身的钳制入口修改。
2. **不消耗 = 不应用效果**。轻击 / 闪避 / 移动 `QiCost = 0`，不构造也不应用任何 GE。
3. **门禁原子性（门禁在前，状态切换在中，扣费在播起后，表现在应用后）**。所有只读门禁（查表、武器、气）必须在停旧蒙太奇和改写 `ActiveMove` 之前完成；门禁失败不得改动运行中招式状态，也不得重复计入拒绝次数。
4. **权威在服务端，客户端仅经有效 `FPredictionKey` 预测**。依据 UE 5.8 `AbilitySystemComponent.cpp`（`#L455`、`#L1016`），非权威端无有效 `PredictionKey` 调用 `ApplyGameplayEffectSpecToSelf` 会被引擎直接忽略，组件层必须显式校验并返回 `false`，严禁静默假装成功。
5. **气不参与帧窗口仲裁**。窗口、帧推进、取消规则由战斗层负责；它只通过只读门禁查询 `Qi`。

---

## 2. 分层与所有权

| 层 | 类 / 模块 | 负责 | 不负责 |
|---|---|---|---|
| 属性层 | `UFeelAttributeSet` | `Qi` / `MaxQi` 存储、双通道钳制（`PreAttributeChange` + `PreAttributeBaseChange`）、降上限同步钳制、复制、重入安全变化广播 | 何时变化、变化多少 |
| 资源层 | `UFeelQiComponent` | `ReserveFloor` 规则、只读门禁（`CanAffordConfigured`）、带 `FPredictionKey` 的 GE 结算（`SpendConfigured` / `SpendWithPrediction` / `Gain`）、GE 覆盖资产解析与缓存 | 招式窗口、取消规则、每帧 Tick |
| 能力与仲裁层 | 薄壳 GA（阶段 G）+ `UFeelCombatComponent` | 门禁编排、激活与 `FScopedPredictionWindow` 预测键生成、帧窗口推进 | 直接改写 `Qi` |
| 表现层 | UI / 特效 / 调试 HUD | 订阅 `OnQiChanged` / `OnMaxQiChanged` 事件刷新（零 Tick 轮询） | 参与判定 |
| 网络宿主 | `AEXPlayerState`（玩家）/ Actor 自身（AI） | 持有 ASC（`Mixed` 复制模式、`NetUpdateFrequency=100Hz`）、`RefreshAbilityActorInfo` 统一初始化与钳制 | 业务招式逻辑 |

---

## 3. 属性与效果定义

### 3.1 原生瞬时 GE：`UGE_QiChange`

- 位置：`Source/EX/Feel/Combat/FeelQiEffects.h/.cpp`
- 为什么用原生 C++ 子类而非蓝图 GE 资产：`FGameplayAttribute::AttributeName` 是只读派生字段，脚本无法将蓝图 GE 的 Modifier 目标改到 `Qi`；原生类可在构造函数中直接绑定 `UFeelAttributeSet::GetQiAttribute()`。
- 为什么用 `SetByCaller(Data.Qi)` 而非 `ScalableFloat × Spec.Level`：实查 UE 5.8 `ScalableFloat.cpp` 的 `EvaluateCurveAtLevel`，无曲线分支直接返回基础值 `Value` 不乘 `Level`（实测表现为扣气只扣 1 点）。

| 效果类 | 类型 | 配置 | 用途 |
|---|---|---|---|
| `UGE_QiChange` | Instant | Modifier: `Qi`，`Additive`，Magnitude = `SetByCaller(Data.Qi)` | 扣气（负值）与回气（正值）统一通道 |

### 3.2 属性集与复制规范

```cpp
UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_Qi)
FGameplayAttributeData Qi;        // 当前气，默认 100

UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxQi)
FGameplayAttributeData MaxQi;     // 上限，默认 100
```

- **复制策略**：当前使用 `COND_None` 全员复制（支持己方 HUD 与联机双方气槽观测；若后续 PvP 需要隐藏对手气槽，改为 `COND_OwnerOnly`）。派生布尔（够不够放某招、是否濒临破防）不复制，本地计算。
- **双通道钳制**：同时覆写 `PreAttributeChange`（CurrentValue）与 `PreAttributeBaseChange`（BaseValue），统一钳制 `Qi ∈ [0, MaxQi]`、`MaxQi ≥ 0`；当 `MaxQi` 降低时同步将 `Qi` 压回新上限。
- **重入安全广播**：`PostGameplayEffectExecute` 依据 `ClampedNew` 与 `Data.EvaluatedData.Magnitude` 在局部栈计算 `OldValue`，彻底移除易在回调重入（例如气归零当场触发破防或二次改气）时被覆盖的成员变量缓存。

---

## 4. 消耗配置（表驱动口径）

`DT_CombatMoves`（`FCombatMoveRow`）提供两列资源配置：

| 列 | 类型 | 含义 |
|---|---|---|
| `QiCost` | `float` | 本招静态消耗气量；**0 = 不消耗**（轻击、闪避、移动永远为 0） |
| `QiEffectOverride` | `TSoftClassPtr<UGameplayEffect>` | 可选：本招专用 GE 资产（用于需附带 `GrantedTags` / Cue / 特殊结算的瞬时消耗） |

当前表值：`Attack.Light` / `.02` / `.03` = `0`，`Attack.Heavy` = **`60`**。

全局门禁规则（唯一真相在 `UFeelQiComponent::ResolveConfiguredCost` + `CanAfford`）：
- `ReserveFloor = 20`；
- 可支付条件：`Qi - EffectiveCost >= ReserveFloor`（允许边界 `Qi == EffectiveCost + ReserveFloor`）；
- `QiEffectOverride` 解析约束：`ResolveEffectMagnitude` 严格遍历 `Modifiers`，**仅汇总 `Attribute == Qi && ModifierOp == Additive && StaticValue < 0` 的静态项**，并按 `FSoftObjectPath` 缓存加载结果，避免把非 Qi 属性或回气误判为扣气，也避免门禁热路径反复同步加载资产；若 GE 含动态幅度（非静态），则回退采用 `QiCost` 作为门禁基准。
- **持续型效果的归属**：格挡持续耗气（Infinite + Period）、精防窗口（120ms Duration）、破防硬直（Duration）属于**能力/状态生命周期级 GE**，由阶段 G 对应的薄壳 GA（`GA_FeelBlock` / `GA_FeelParry` / `GA_GuardBreak`）直接持有并管理 `FActiveGameplayEffectHandle`，不硬塞进 `QiEffectOverride`。

---

## 5. 六条核心规则的实现映射

| 规则 | 实现路径 | 归属阶段 |
|---|---|---|
| 轻击 / 闪避 / 移动不耗气 | `QiCost = 0`，不构造也不应用任何 GE | 已落地 |
| 重击消耗 | 门禁阶段 `CanAffordConfigured` 只读查询；蒙太奇播起后 `SpendConfigured(..., PredictionKey)` 经 `UGE_QiChange(-60)` 扣费 | 已落地（单机/权威）；阶段 G 接 PredictionKey |
| 命中回气 | `DT_CombatMoves` 新增 `QiGainOnHit` 列；**服务端伤害结算确认后**由攻击方 ASC 调用 `Gain(Amount)`，拒绝客户端自报命中 | 阶段 5（配合服务端命中裁决） |
| 格挡持续耗气 | `GA_FeelBlock` 激活时应用 Infinite + Period GE（`GE_QiDrainBlocking`）并授予 `State.Blocking`，松开或破防时移除 Handle；**禁止 Tick 逐帧扣减** | 阶段 G（薄壳 GA） |
| 气空破防 | 服务端 `UFeelAttributeSet::PostGameplayEffectExecute` 检测到 `Qi` 由 `>0` 跌至 `0` 且持有 `State.Blocking` → 触发 `GA_GuardBreak`（移除格挡 GE、应用 `GE_GuardBreak` 授予 `State.GuardBroken` 硬直，不写 `Health`） | 阶段 G（薄壳 GA） |
| 精防（120ms） | 点按激活 `GA_FeelParry` 应用 120ms Duration GE 授予 `State.ParryWindow`；窗口内受击时服务端判定精防成功：自身免扣气、对攻击方 ASC 应用 `UGE_QiChange(-ShredAmount)` 削敌气、开放反击窗口 | 阶段 G（薄壳 GA） |

---

## 6. 联机与薄壳 GA 演进架构（关键修正）

### 6.1 UE 5.8 GAS 预测事实边界
核对 UE 5.8 源码 `AbilitySystemComponent.cpp`：
1. `#L455-L458`：`HasNetworkAuthorityToApplyGameplayEffect(PredictionKey)` 返回 `IsOwnerActorAuthoritative() || PredictionKey.IsValidForMorePrediction()`。
2. `#L1066`：客户端在有效 `PredictionKey` 下应用 Instant GE 时，GAS 会将其转为临时 Infinite GE（只修改预测 CurrentValue，不触发 `PostGameplayEffectExecute`），待服务端确认或拒绝后自动清理/回滚。

因此，**脱离 GA 预测窗口直接从组件调用 `ApplyGameplayEffectSpecToSelf` 无法获得 GAS 预测回滚**。

### 6.2 联机分工与“薄壳 GA + 帧表内核”
- **宿主与复制**：
  - 玩家 ASC 在 `AEXPlayerState`（`bReplicates = true`，`NetUpdateFrequency = 100Hz`，`MinNetUpdateFrequency = 33Hz`，`Mixed` 模式）。
  - `AEXSandboxCharacter` 经 `Pawn::GetPlayerState<AEXPlayerState>()` 获取 ASC（而不是 `GetController()`），确保 SimulatedProxy 客户端同样完成 `InitAbilityActorInfo`、接收 GameplayCue 与属性显示。
  - 敌人 / 木桩（`AFeelTrainingDummy`）自身持有 ASC + `UFeelAttributeSet`，使精防“削敌气”对敌我双方走同一条 GAS 通道。
- **预测与裁决分工**：
  - **客户端预测**：薄壳 `GA_FeelAttack` 激活时打开 `FScopedPredictionWindow`，把 `CurrentActivationInfo.GetActivationPredictionKey()` 传给 `SpendConfigured`，同时由 `UFeelMoveRunner` 本地同帧起播蒙太奇并推进 `FeelSegment`（保证 0 帧手感）。
  - **服务端权威**：服务器收到 `ServerTryActivateAbility` 后复核 `State.GuardBroken` 等状态标签与真实 `Qi`，通过则执行权威扣气与同步，拒绝则自动回滚客户端预测气值并终止能力；**服务器不重放本地动画帧窗口**。
  - **显式不预测部分**：命中回气、格挡持续流失、破防与精防削敌气由服务端结算驱动，客户端显示层做平滑收敛插值，代价约 1 RTT。

---

## 7. 边界与坑位清单

1. **格挡与受击同帧**：服务端先结算格挡耗气与破防判定，再结算伤害。
2. **精确边界值**：`Qi == EffectiveCost + ReserveFloor` 允许释放（代码使用 `ReserveFloor - KINDA_SMALL_NUMBER` 规避浮点误差），需 `-nullrhi` 自动化单测覆盖。
3. **破防互斥**：持有 `State.GuardBroken` 期间通过 GA `ActivationBlockedTags` 统一禁止格挡与攻击，只允许受击/闪避。
4. **重生 / 换 Pawn 防“满血空气”**：`AEXPlayerState::RefreshAbilityActorInfo` 已统一覆盖 `Health/MaxHealth` 与 `Qi/MaxQi` 初始化与钳制。
5. **零 Tick 纪律**：`UFeelQiComponent` 已关闭每帧 Tick；临时调试 HUD（`Feel.DebugQi`）改为订阅 `OnQiChanged` / `OnMaxQiChanged` 事件驱动刷新。
6. **UI 预测收敛**：联机下预测值与权威值可能短暂差 1 RTT，正式 UI 条需做插值收敛，禁止双条轮显。
7. **破防不写血量**：破防只施加状态标签与硬直能力，不修改 `Health`。

---

## 8. 落地顺序与验收（调整后）

| 步 | 内容 | 验收标准 | 当前状态 |
|---|---|---|---|
| 1 | `Qi` / `MaxQi` 属性 + 双通道钳制 + 重入安全广播 + `PlayerState` 100Hz + 模拟代理 ASC 修复 | 双端读数一致；`-nullrhi` 覆盖 `[0, MaxQi]` / 降上限 / 重入单测 | 代码已落地，单测待补 |
| 2 | `UFeelQiComponent` 门禁/结算（无 Tick、含 `FPredictionKey` 校验与 GE 覆盖解析缓存） | 气不足返回可读原因且不改数值；客户端无键不静默假成功 | **已落地并编译通过** |
| 3 | 原生 `UGE_QiChange`（`SetByCaller(Data.Qi)`）全走 GE 管线 | PIE 实测 `100 -> 40 -> 100 -> 40` 通过 | **已实测通过** |
| 4 | 重击表驱动 `QiCost=60` + `ExecuteMove` 原子门禁（先门禁后停旧招，单次拒绝计数） | 连段气不足按重击不中断轻击，G4 守恒式成立 | **已落地并编译通过，待 PIE 复测** |
| 5 | F 阶段基线（`metrics.json` + `-nullrhi` 边界单测） | 同一场景两次 Δ ≤ 1 帧；所有单测通过 | `-nullrhi` 边界单测已全绿，`metrics.json` 导出待补 |
| 6 | **阶段 G**：薄壳 GA 接入（`GA_FeelAttack` + 命中回气 `QiGainOnHit` + `GA_FeelBlock`/`GA_GuardBreak`/`GA_FeelParry`） | 招式/格挡/精防全走 GA + ASC Tag；不退化手感指标 | **已落地并通过 11/11 无头自动化测试** |
| 7 | **阶段 H**：联机竖切（2-Player PIE + 0/50/100/150ms 延迟模拟） | 产出 S13 延迟退化曲线（激活成功率、预测回滚率、A1 延迟） | 下一阶段待做 |

---

## 9. 量化指标（接进 F 阶段 metrics）

- 气的流入 / 流出比（每场战斗）
- 气不足拒绝率（区分起手拒与连段取消拒，校验 G4 守恒）
- 破防触发率、破防后 2 秒内承伤/死亡率
- 精防成功率（窗口内命中 / 总点按）
- 联机四档 RTT（0/50/100/150ms）的 GA 激活拒绝率与预测回滚率
