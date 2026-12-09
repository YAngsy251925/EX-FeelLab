# EX / Feel Lab — 角色 3C 与动作战斗架构总览 v1

> 日期：2026-12-10
> 引擎：Unreal Engine 5.8（C++ / Enhanced Input / CommonUI / GAS / GASP Motion Matching）
> 定位：面向动作游戏（ARPG / ACT）角色 3C（**Controls / Character / Camera**）与战斗手感工程的模块化架构总纲。

---

## 1. 设计目标与工程方法论

多数动作原型容易陷入“靠感觉调参数、在 Character / AnimBP / 蓝图之间来回抢控制权、后期上联机被迫推倒重来”的泥潭。本项目采用三条核心原则：

1. **单一权威（Single Source of Truth）**：
   - **输入事实**归 `UEXInputSubsystem`（`FEXInputTrace`）；
   - **朝向与运动执行**归 `UCharacterMovementComponent`（CMC），C++ 战斗层绝不每帧强抢 `ActorRotation`；
   - **招式时序**归 `DT_CombatMoves` + 蒙太奇 `FeelSegment`；
   - **战斗数值**归 `UFeelAttributeSet`（GAS），只能经 GameplayEffect 修改。
2. **职责严格分层（Fact → Arbitration → Execution → Presentation）**：
   - 输入层只产事实，不判断对错；
   - 仲裁层/能力层决定能否起手、取消与消耗；
   - 表现层（Montage / 惯性化 / 武器拖尾 / HUD）只消费状态事件，不反写逻辑。
3. **量化门禁驱动手感（Metrics-Driven Feel）**：
   - 关键 3C 手感指标全链路可采集、可复现、可回归对比（见 §6），用数据替代主观争论。

---

## 2. 系统全景架构（3C × Combat × GAS）

```mermaid
flowchart TD
    subgraph C1["Controls（输入层 · Source/EX/Input）"]
        EI["UE 5.8 Enhanced Input + InputMode 过滤"]
        SUB["UEXInputSubsystem（LocalPlayer 级）\nFEXInputTrace · ModeOwners · BlockAll/BlockMove"]
        AGENT["UEXPawnInputComponent（Pawn 级）\nUEXInputConfig 缓存 · Tag↔IA 双向映射"]
        EI --> SUB --> AGENT
    end

    subgraph C3["Camera（镜头与软锁 · FeelFocusComponent）"]
        FOCUS["UFeelFocusComponent\n软锁追踪 240°/s · 0.05° 玩家抢权 + 0.25s 迟滞\n40° 锥内 10° 重叠取近切目标"]
    end

    subgraph COMBAT["Combat Arbitration（战斗仲裁 · Source/EX/Feel）"]
        ARBITER["UFeelCombatComponent / 目标拆分：UFeelMoveRunner\n只读门禁 → 状态切换 → FeelSegment 窗口求值\n顿帧冻结 · 轻量预输入回查 · 命中判定"]
        DATA["DT_CombatMoves + FeelSegment\n帧率/前摇/判定/后摇/取消/气消耗"]
        DATA --> ARBITER
    end

    subgraph C2["Character（运动、朝向、动画与装备）"]
        CMC["UCharacterMovementComponent（唯一朝向/位移权威）\n地面 RotationRate=500 · IsRotationLocked() 单一守卫"]
        ANIM["GASP Motion Matching + Inertialization 收招\n显式 Montage_StopWithBlendOut 防连段发糊"]
        WEP["UWeaponEquipComponent\n四态机 Sheathed/Drawn/Attacking/Sheathing\nAnimNotify 驱动挂点 · ABP MovementState 判移动"]
    end

    subgraph GAS["GAS Resource & Network（资源与联机演进）"]
        PS["AEXPlayerState（100Hz 同步 · Mixed 模式）\nUAbilitySystemComponent + UFeelAttributeSet(Health/Qi)"]
        QI["UFeelQiComponent\nReserveFloor=20 · UGE_QiChange(SetByCaller)\n薄壳 GA 预测通道 FPredictionKey"]
        PS <--> QI
    end

    AGENT -- "同帧同步 FEXInputEvent (A1=0)" --> ARBITER
    FOCUS -- "GetAimDirection() 起手瞄准" --> ARBITER
    ARBITER -- "CanAfford / SpendWithPrediction" --> QI
    ARBITER -- "IsRotationLocked / ApplyMovementInputLock" --> CMC
    ARBITER -- "Montage_PlayWithBlendSettings" --> ANIM
    ARBITER -- "OnMoveStarting / Started / PolicyRestored" --> WEP
```

---

## 3. 3C 核心机制拆解

### 3.1 Controls（输入控制）

对应文档与源码：[EX_输入架构_v3_统一输入框架_技术方案.md](./EX_输入架构_v3_统一输入框架_技术方案.md)、`Source/EX/Input/`。

- **零轮询生命周期**：监听 `ULocalPlayerSubsystem::PlayerControllerChanged` 与 `APawn::ReceiveControllerChangedDelegate`，彻底取代定时重试，确保开局首帧输入可达；非本地控制器（AI / 模拟代理）零输入开销。
- **UE 5.8 原生 InputMode 过滤**：利用项目默认 InputMode Query（`AnyTagsMatch(EX.InputMode.Gameplay)`），菜单/过场/死亡只需 `PushInputMode` / `PopInputMode`（带句柄防重放），IMC 常驻不反复增删。
- **可审计时间轴与守恒式**：`FEXInputTrace` 为 256 槽环形缓冲（`uint64 Seq` 无回绕），记录墙钟、引擎帧、按住时长与结局，满足守恒式：
  $$\text{AttackPressCount} = \text{Executed} + \text{Rejected} + \text{Expired} + \text{Pending}$$
- **面向动作手感的轻量预输入缓冲（v3.1 优化路线）**：
  - 放弃高维护成本的蒙太奇 `FeelWindow(Buffer)` 轨道；
  - 在 Combo / Cancel 窗口开启首帧，直接利用已有的 `FEXInputTrace::WasPressedWithin` 回查过去 **4–6 逻辑帧（~133–200ms）** 内未消费的合法输入并立即兑现，兼得“零美术配置成本”与“不吃键的连段容错手感”。
- **健壮性硬化（已落地）**：
  - `BlockMove` / `UnblockMove` 采用 0→1 / 1→0 边缘触发，与 `AController::SetIgnoreMoveInput` 严格配对，避免重叠锁死；
  - `RebuildActionSet` 解绑动作时自动清理 `CurrentValues` / `PressSeqs` 并向时间轴补发 `Canceled` 边沿，防止按住方向键切菜单导致状态粘滞；全部内部表改用 `TObjectKey` 防 GC 悬空；
  - `RegisterAgent` / `UnregisterAgent` 按当前 `ActiveAgent` 严格隔离 IMC 归属，防止切换 Pawn 时的延迟 `EndPlay` 误删新 Pawn 的 IMC；
  - `UEXPawnInputComponent` 预缓存配置与双向查找表，消除热路径 `LoadSynchronous()`。

### 3.2 Character（移动、朝向、动画过渡与装备）

对应文档与源码：`Source/EX/Feel/Core/FeelCombatComponent.h/.cpp`、`Source/EX/WeaponEquipComponent.h/.cpp`、`Docs/FEEL_LAB_动画过渡与衔接_v1.md`。

- **朝向控制权回归 CMC（关键工程复盘）**：
  - 早期曾尝试在 C++ 中通过 `TG_PostPhysics` 回写 Yaw + 压制 CMC 标志来接管朝向，结果与蓝图 `SandboxCharacter_CMC:UpdateRotation_PreCMC` 每帧抢写引发跳变。
  - 根因定位后查明：地面瞬切源于蓝图里地面 `RotationRate = -1`（单帧 360°），已修正为 `500°/s`；
  - **解耦动画 RootMotion 副作用**：之前“攻击期不跟相机转”隐式依赖动画资产是否勾选 `bEnableRootMotion`（导致未勾根运动的 `KT_AS_DrawSwordAttack_01` 在第一招跟相机转）。现改为由战斗层暴露显式 `UFUNCTION(BlueprintPure) IsRotationLocked()`（后续对应 GAS `State.Combat.RotationLocked` 标签），由蓝图 `UpdateRotation_PreCMC` 在入口做**单一守卫**，彻底解耦战斗规则与美术资产属性。
- **起手门禁原子性（已修复）**：
  - `ExecuteMove` 严格按 **Phase 1（全量只读门禁：查表 → 武器状态 → 气门禁）→ Phase 2（停旧蒙太奇 + 状态切换 + 播新蒙太奇 + 扣费）** 执行。任何门禁失败绝不触碰当前正在播放的招式状态，也不重复计入 `RejectedIntentCount`。
- **动作衔接与 Motion Matching 融合**：
  - **连段切招**：先显式 `Montage_StopWithBlendOut(CVarChainBlendOut)` 再 `Montage_PlayWithBlendSettings(..., bStopAllMontages=false)`，规避引擎自动停最后一个蒙太奇时重置 AnimInstance 导致同帧拒播的问题；
  - **收招回 Locomotion**：统一 `Montage->BlendModeOut = EMontageBlendMode::Inertialization`，与 GASP PoseSearch / Motion Matching 下游惯性化节点平滑衔接，量化验证收招角速度峰值 < 600 deg/s（S5'）。
- **武器状态机解耦**：
  - `UWeaponEquipComponent` 维护显式四态 `Sheathed / Drawn / Attacking / Sheathing`，挂点切换只响应动画通知帧（`Grip`/`Release`/`SheatheFinished`）；自动收刀倒计时通过查询动画实例的 `MovementState` 而非胶囊速度阈值，避免顶墙或移动平台误判。

### 3.3 Camera（软锁相机与目标切换）

对应源码：`Source/EX/Feel/Combat/FeelFocusComponent.h/.cpp`。

- **软锁控制权移交（防抢镜头）**：
  - 锁定状态下默认以 `CameraFollowDegPerSec = 240°/s`（俯仰钳制 `[-55°, 25°]`）平滑追踪目标；
  - 不依赖容易漏配的输入表，而是每帧比对当前 `ControlRotation` 与组件上次写入值 `LastWrittenRotation`：偏离超过 `0.05°` 即判定玩家主动接管镜头，立刻停止写 `ControlRotation` 并保持 `0.25s` 迟滞窗口（`PlayerControlHoldSeconds`），防止鼠标微停时相机来回拉扯。
- **视角驱动切目标**：
  - 玩家操控视角期间每 `0.15s` 扫描相机前向 `40°` 锥内合法目标，优先取视线夹角最小者；若两目标夹角差 ≤ `10°`（重叠），改取距离更近者。
- **Camera → Character → Combat 瞄准闭环（已修复）**：
  - `ExecuteMove` 起手定朝向时**优先查询 `UFeelFocusComponent::GetAimDirection()`**（锁定中必朝目标出招，避免软锁微偏相机时砍空），未锁定时再回退至相机前向 Yaw。

---

## 4. 单帧 3C 执行时序契约

为保证 **A1 = 0 帧（同帧输入→逻辑生效）** 且各子系统不互抢状态，单帧执行顺序固定如下：

```
1. APlayerController::PlayerTick → ProcessPlayerInput (Enhanced Input 求值)
2. UEXInputSubsystem::HandleEdgeEvent
   ├─ 分配 uint64 Seq，写入 FEXInputTrace
   ├─ 检查 BlockAll 计数（屏蔽则记 Blocked）
   └─ 同步调用 ActiveAgent->ReceiveInputEvent(FEXInputEvent)
3. UFeelCombatComponent::OnInputEvent → OnInputIntent（同调用栈，A1 = 0 帧）
   ├─ 门禁校验（CanStartMove / 武器 / 气）
   ├─ 确定起手朝向（Focus::GetAimDirection > Camera Yaw）
   └─ 切换招式状态 + 播放 Montage + 扣除气（GA PredictionKey 通道）
4. UFeelCombatComponent::TickComponent（已声明 Tick 前置于 CMC）
   ├─ ApplyMovementInputLock / TryMoveCancel / UpdateMovementPolicy
   ├─ 顿帧计时（顿帧期间冻结 CurrentFrame）
   └─ AdvanceMove（推进逻辑帧 → ResolveHit → 窗口开启首帧预输入兑现）
5. SandboxCharacter_CMC::UpdateRotation_PreCMC（蓝图）
   └─ 若 IsRotationLocked() 为真，压制 CMC 跟随转向；否则按地面 500°/s / 空中 200°/s 正常转向
6. UCharacterMovementComponent::TickComponent（执行物理位移、RootMotion 与 PhysicsRotation）
7. UFeelFocusComponent::TickComponent（后置于 Controller，检测玩家视角介入或软锁追踪）
```

---

## 5. GAS 资源层与联机演进路线（薄壳 GA + 帧表内核）

对应文档：[FEEL_LAB_气与资源架构_v1.md](./FEEL_LAB_气与资源架构_v1.md)。

### 5.1 为什么采用“薄壳 GA + 帧表内核”
对 UE 5.8 `AbilitySystemComponent.cpp`（`#L455`、`#L1016`、`#L1066`）的核实表明：
- 非权威客户端无有效 `FPredictionKey` 时，`ApplyGameplayEffectSpecToSelf` 会直接返回空句柄；
- 预测的 Instant GE 在客户端会被 GAS 自动转为带 `PredictionKey` 的临时 Infinite GE，待服务端确认或拒绝后自动清理/回滚，这必须依托 `UGameplayAbility` 的 `FScopedPredictionWindow` + `ServerTryActivateAbility` RPC。

因此，后续阶段 G（GAS 迁移）与阶段 H（联机竖切）不再把格挡/破防/精防继续堆进单体 `UFeelCombatComponent`，而是演进为：
- **薄壳 GA（网络与能力边界）**：`GA_FeelAttack` / `GA_FeelDodge` / `GA_FeelBlock` / `GA_FeelParry` / `GA_GuardBreak` 负责激活权限、`FScopedPredictionWindow`、`CommitAbilityCost`（调 `UFeelQiComponent::SpendConfigured(..., PredictionKey)`）、以及 `State.Attacking` / `State.Blocking` / `State.ParryWindow` / `State.GuardBroken` / `State.Combat.RotationLocked` 标签互斥。
- **帧表执行内核（本地手感边界）**：从现 3070 行 `UFeelCombatComponent` 剥离调试设施（迁入 `UFeelDebugHarnessComponent`），提炼轻量 `UFeelMoveRunner` 负责 `FeelSegment` 帧推进、连段窗口与本地顿帧；**服务器不重放本地动画帧窗口**，只裁决能力激活合法性、资源扣减、命中 TargetData 与受击结算。
- **联机基础设施已前置硬化**：`AEXPlayerState` 提频至 `100Hz`（替代基类默认 `1Hz`）并统一初始化 `Health`/`Qi`；`AEXSandboxCharacter` 改经 `GetPlayerState()` 取 ASC 以支持 SimulatedProxy 客户端。

---

## 6. 量化验证与回归体系

| 编号 | 指标 | 目标阈值 | 验证目标 |
|---|---|---|---|
| **A1** | 输入→逻辑生效延迟 | 0 帧（同帧同步） | Controls 响应性 |
| **A3** | 取消响应延迟 | 输入帧到规则生效帧分布 | 连段/取消跟手度 |
| **G4** | 输入结局守恒式 | `Press = Exec + Rej + Exp + Pend` 恒等 | 零静默吃键/丢键 |
| **S3 / S6** | 收招姿态差 / 连段衔接姿态差 | ≤ 15° / ≤ 35° | 动作衔接自然度 |
| **S5'** | 惯性化收招角速度峰值 | 收招后 6 帧 `foot_r_angvel < 600 deg/s` | Motion Matching 过渡收敛 |
| **S11 / S12** | 门禁可解释率 / 攻击期位移受限 | 100% 带可读原因 / 水平速 ≤ 基础 × 0.4 | 战斗规则严谨性 |
| **S13** | 延迟退化曲线（阶段 H） | 0 / 50 / 100 / 150ms 激活成功率与回滚率 | 联机手感可量化 |

---

## 7. 模块拆解与后续路线

1. **已完成（当前基线）**：统一输入层（P0–P5 + 健壮性修复）、软锁相机与瞄准闭环、CMC 朝向权威与 `IsRotationLocked()` 暴露、GAS `Health/Qi` 属性集 + 原生 `UGE_QiChange` + 联机前置硬化。
2. **近期重构（F 阶段前）**：
   - 将 `DebugCamera` / `A4Script` / `AutoTest` / `CsvRows` 从 `FeelCombatComponent` 剥离至 `UFeelDebugHarnessComponent`；
   - 实现基于 `FEXInputTrace` 的 4–6 帧轻量预输入回查，删除硬编码 `FeelInputActionIdForTag()` 与多余多边沿队列；
   - 补全 `-nullrhi` 边界单元测试（属性钳制/重入、`BlockMove` 并发计数、`PopInputMode` 防重放）与 F 阶段 `metrics.json` 回归基线。
3. **阶段 G / H**：以“薄壳 GA + `UFeelMoveRunner`”承接命中回气、格挡持续耗气、破防硬直、120ms 精防窗口，并完成 1v1 Listen/Dedicated Server 延迟曲线采集（S13）。
