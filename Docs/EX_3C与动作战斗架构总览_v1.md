# EX / Feel Lab — 角色 3C 与动作战斗架构总览（v2：3C 终极演进设计）

> 日期：2026-12-10（v2 升级：从自下而上的单点修复，升级为以工业级 3C 架构原则为前提的顶层设计，补齐 `CameraModeStack`、自定义 `UEXCharacterMovementComponent` 策略栈、Tag-Driven 状态总线与 M1–M4 演进落地）
> 引擎：Unreal Engine 5.8（C++ / Enhanced Input / CommonUI / GAS / GASP Motion Matching）
> 定位：面向动作游戏（ARPG / ACT）角色 3C（**Controls / Character / Camera**）与战斗手感工程的完整技术方案。

---

## 1. 为什么重新以 3C 为前提规划架构

早期原型采用“踩坑驱动、自下而上”的推进方式，局部细节很扎实，但存在三处典型的 3C 结构性割裂：
1. **Camera 缺少独立架构**：仅有 `UFeelFocusComponent` 直接覆写 `ControlRotation`，缺少自由视角 / 锁定构图 / 战斗 FOV 脉冲 / 防穿墙平滑回弹的统一混合栈；
2. **Character 运动与转向分散在蓝图与战斗组件**：转向由 GASP 蓝图 `UpdateRotation_PreCMC` 写入、位移锁由 `FeelCombatComponent` 消费输入向量、闪避挤在 3070 行的战斗组件中，尚未收敛至自定义 CMC 策略层；
3. **跨 3C 缺少统一状态总线与意图解算**：Controls、Character、Camera、AnimBP 之间仍存在点对点查组件引用，缺乏以 GameplayTag 驱动策略表的统一解耦机制。

因此，v2 版本将整个系统重构为**同一帧内严密咬合的 5 层 3C 闭环反馈系统**，并严格遵守六条工业级 3C 铁律：
1. **单一权威 / 单一写入者（Single Writer）**：每个执行面只能有一个写入者（输入→`UEXInputSubsystem`，运动与朝向→`UEXCharacterMovementComponent`，相机 POV→`UEXCameraComponent / FEXCameraModeStack`，战斗数值→`UFeelAttributeSet`）。
2. **事实、意图、仲裁分离（Fact → Intent → Arbitration）**：输入层只产事实，意图层统一结合相机参考系与锁定目标产出世界空间 `MoveIntent / AimIntent`，仲裁层做原子门禁校验。
3. **状态标签驱动策略栈（Tag-Driven Policy Stack）**：消灭布尔拼图；各子系统只发布带优先级的策略或 GAS GameplayTag，由执行面按优先级裁决。
4. **单帧确定性时序契约（Tick Group Ordering）**：输入与仲裁在 `PrePhysics` 同帧完成（A1=0），CMC 与动画在中间阶段执行，**Camera 在 `PostPhysics` 读取角色本帧最终位置**，零 1 帧拖影。
5. **规则与资产解耦**：攻击期锁转向、无敌帧、取消窗口由显式状态/数据定义，绝不寄生在动画是否勾选 `bEnableRootMotion` 等资产副作用上。
6. **联机优先边界 + 量化门禁**：客户端预测/表现与服务端权威分层清晰，所有 3C 改动由自动化单测与量化指标护航。

---

## 2. 终极 3C × Combat × GAS 五层全景架构

```mermaid
flowchart TD
    subgraph L1["Layer 1 · Controls（输入事实层 · Source/EX/Input）"]
        EI["UE 5.8 Enhanced Input + 原生 InputMode 查询过滤"]
        SUB["UEXInputSubsystem（LocalPlayer 级）\n256 槽 FEXInputTrace · ModeOwners · BlockAll/BlockMove 边缘计数\nTObjectKey GC 安全 · 解绑自动清理按住状态"]
        AGENT["UEXPawnInputComponent（Pawn 级）\n预缓存 UEXInputConfig · Tag↔IA 双向表"]
        EI --> SUB --> AGENT
    end

    subgraph L2["Layer 2 · Intent & Target Awareness（意图与目标感知）"]
        FOCUS["UFeelFocusComponent（纯目标感知）\n40° 锥内 10° 重叠取近切目标 · GetFocusPoint / GetAimDirection"]
        INTENT["统一意图解算（MoveIntent / AimIntent / InputTag）\n锁定优先 > 相机参考系 > 角色前向"]
        FOCUS --> INTENT
        AGENT --> INTENT
    end

    subgraph L3["Layer 3 · State Bus & Arbitration（仲裁与状态总线 · GAS + 帧表）"]
        TAGBUS["ASC GameplayTag 状态总线\nState.Combat.Attacking / Dodging / Blocking / ParryWindow / GuardBroken / RotationLocked"]
        GA["薄壳 GA（阶段 G 预测与权威）\nFScopedPredictionWindow · CommitCost · Tag 互斥"]
        RUNNER["UFeelCombatComponent / 目标拆分：UFeelMoveRunner\n原子只读门禁 → FeelSegment 窗口求值\nFEXInputTrace 轻量预输入回查（0.15s）· 顿帧冻结"]
        PS["AEXPlayerState（100Hz · Mixed 模式）\nUAbilitySystemComponent + UFeelAttributeSet(Health/Qi)"]
        QI["UFeelQiComponent\nReserveFloor=20 · UGE_QiChange(SetByCaller) · 零 Tick"]
        INTENT -- "同帧同步 (A1=0)" --> RUNNER
        GA <--> RUNNER
        GA <--> TAGBUS
        RUNNER -- "CanAfford / SpendWithPrediction" --> QI
        QI <--> PS
    end

    subgraph L4["Layer 4 · Character Execution（唯一运动与动画执行面）"]
        CMC["UEXCharacterMovementComponent（自定义 CMC · 单一写入者）\nFEXMovementPolicy 优先级栈：Locked / ControllerDesired / OrientToMovement\n速度倍率 · 转向角速度 · 根运动权限"]
        ANIM["GASP Motion Matching + Inertialization 收招\n显式 Montage_StopWithBlendOut 防连段发糊"]
        WEP["UWeaponEquipComponent\n四态机 Sheathed/Drawn/Attacking/Sheathing"]
        TAGBUS --> CMC
        RUNNER --> ANIM
        RUNNER --> WEP
    end

    subgraph L5["Layer 5 · Camera Mode Stack（PostPhysics 相机表现面 · Source/EX/Camera）"]
        CAMCOMP["UEXCameraComponent（唯一 POV 写入者）"]
        STACK["FEXCameraModeStack（权重混合堆栈）\nUEXCameraMode_ThirdPerson（自由探索 + 防穿墙平滑回弹）\nUEXCameraMode_LockOn（软锁构图 + 0.05° 玩家抢权 + 0.25s 迟滞）\nUEXCameraMode_CombatBias（攻击/重击 FOV & 偏置脉冲）"]
        TAGBUS --> CAMCOMP
        FOCUS --> STACK
        CMC -- "本帧最终世界位置 (PostPhysics)" --> CAMCOMP
        CAMCOMP --> STACK
    end

    STACK -. "下一帧空间参考系" .-> INTENT
```

---

## 3. 核心模块详细设计

### 3.1 Controls — 统一输入层与时间轴预输入缓冲（`Source/EX/Input`）

详细规范见 [EX_输入架构_v3_统一输入框架_技术方案.md](./EX_输入架构_v3_统一输入框架_技术方案.md)。核心机制：
- **零轮询事件生命周期**：`PlayerControllerChanged` + `ReceiveControllerChangedDelegate`；非本地控制器（AI / SimulatedProxy）零输入绑定。
- **健壮性不变量（已落地）**：
  - `BlockMove` / `UnblockMove` 0→1 / 1→0 边缘触发 `SetIgnoreMoveInput`；
  - `PopInputMode` 句柄防重放；
  - `RebuildActionSet` 解绑动作自动清空 `CurrentValues` / `PressSeqs` 并向时间轴补写 `Canceled` 边沿，内部表全部使用 `TObjectKey`；
  - `RegisterAgent` / `UnregisterAgent` 按当前 `ActiveAgent` 严格隔离 IMC 归属；
  - `UEXPawnInputComponent` 预缓存配置与双向 Tag↔IA 表，消除热路径 `LoadSynchronous`。
- **轻量预输入回查（M2 落地）**：
  - `FFeelTuning::PreInputBufferSeconds`（默认 `0.15s`，约 4.5 逻辑帧 @30Hz，置 `0` 退回严格帧内判定）；
  - 当 `AdvanceMove` 检测到 `bCanCancel` 或 `bComboInputOpen` **由 false 变 true** 且无顿帧待兑现意图时，直接回查 `FEXInputTrace` 过去 `PreInputBufferSeconds` 内晚于本招起手时刻、尚未执行的最近一次合法战斗按下；若 `ResolveCancelTarget` 与原子门禁通过，当帧兑现并把时间轴结局由 `Rejected` 升级为 `Executed`（同步维护 G4 守恒式）。
- **纯 Tag 路由（M2 落地）**：解除 `FeelInputActionIdForTag()` 对未知标签的硬编码拦截，凡在 `HandledInputTags` 内配置的 `FGameplayTag` 均直通仲裁层。

---

### 3.2 Character — 自定义 CMC 策略栈收口（`Source/EX/Character`）

#### 为什么必须从蓝图守卫演进到自定义 CMC 策略栈
- **过渡态（已落地验证）**：在复用 GASP 蓝图 `SandboxCharacter_CMC` 期间，由 C++ 暴露只读语义 `IsRotationLocked()`，由蓝图 `UpdateRotation_PreCMC` 入口做单一守卫显式关闭 `bUseControllerDesiredRotation` 和 `bOrientRotationToMovement`（绝不在 C++ `PostPhysics` 硬抢回写）。
- **终极态（`UEXCharacterMovementComponent`）**：将“谁在写转向与移速”彻底收口回 C++ 单一入口，做到**多系统并发下发策略不互相覆盖、弹出自动恢复、网络预测天然对齐**：

```cpp
UENUM(BlueprintType)
enum class EEXRotationPolicy : uint8
{
    OrientToMovement,   // 自由移动：朝加速度方向平滑旋转
    ControllerDesired,  // 瞄准/锁定/横移：朝控制器方向平滑旋转
    Locked              // 攻击/硬直/处决：完全锁定朝向，PhysicsRotation 直接早退
};

USTRUCT(BlueprintType)
struct FEXMovementPolicy
{
    GENERATED_BODY()
    EEXRotationPolicy RotationPolicy = EEXRotationPolicy::OrientToMovement;
    float RotationRateYaw = 500.f;      // 地面 500°/s，空中可配 200°/s（杜绝 -1 瞬切）
    float MaxSpeedScale = 1.f;          // 移速倍率（0 = 锁位移，0.5 = 缓步，1 = 正常）
    bool bAllowMoveInput = true;        // false 时直接丢弃水平加速度输入
};
```

- **优先级策略栈**：`PushMovementPolicy(FName Source, const FEXMovementPolicy& Policy, int32 Priority)` / `PopMovementPolicy(FName Source)`。
  - 典型优先级约定：`GuardBroken (100) > HitReact (90) > Dodge (80) > Attack (60) > Block (40) > LocomotionBase (0)`。
  - 每次增删策略自动重算 `ActivePolicy`；`UEXCharacterMovementComponent::PhysicsRotation()` 在 `ActivePolicy.RotationPolicy == Locked` 时直接早退（无论动画是否勾选 RootMotion）；`GetMaxSpeed()` 乘以 `ActivePolicy.MaxSpeedScale`。
  - **渐进兼容**：现有 `SandboxCharacter_CMC` 仍由蓝图守卫稳定工作；新角色或切将 `AEXSandboxCharacter` 默认 CMC 类替换为 `UEXCharacterMovementComponent` 后即可零缝隙接管，删除蓝图 `UpdateRotation_PreCMC` 节点。

#### 动画过渡与武器状态机
- **连段衔接**：先显式 `Montage_StopWithBlendOut(CVarChainBlendOut)` 再 `Montage_PlayWithBlendSettings(..., bStopAllMontages=false)`，避免引擎自动停最后一个蒙太奇置 AnimInstance 为 uninitialized 导致同帧拒播。
- **收招回 Motion Matching**：统一 `EMontageBlendMode::Inertialization`，通过 S5'（收招后 6 帧 `foot_r_angvel < 600 deg/s`）量化门禁。
- **武器状态机**：`UWeaponEquipComponent` 维护 `Sheathed / Drawn / Attacking / Sheathing` 四态，AnimNotify 驱动挂点切换，查 ABP `MovementState` 判移动防顶墙误判。

---

### 3.3 Camera — `CameraModeStack` 架构（`Source/EX/Camera`）

参考 Lyra `ULyraCameraComponent / ULyraCameraModeStack` 范式，针对动作游戏 3C 定制精简高性能版本，实现 **Camera 表现与目标感知彻底解耦**：

| 类 | 职责 |
|---|---|
| `FEXCameraModeView` | 单帧相机视图数据包：`Location`、`Rotation`、`ControlRotation`、`FieldOfView`，提供加权混合 `Blend(Other, Weight)` |
| `UEXCameraMode` | 相机模式基类：持有 `BlendTime`、`BlendFunction`（Linear / EaseIn / EaseOut / EaseInOut）、`BlendWeight`；子类只需覆写 `UpdateView(DeltaTime)` |
| `FEXCameraModeStack` | 权重混合栈：`PushCameraMode(TSubclassOf<UEXCameraMode>)` → `EvaluateStack(DeltaTime, OutView)`：自顶向下推进混合权重、栈顶权重到达 `1.0` 时自动裁剪底部已完全遮蔽的旧模式（防止栈无限增长） |
| `UEXCameraMode_ThirdPerson` | 基准自由探索模式：枢轴点 + 过肩偏移 + 球形防穿墙探测（`ECC_Camera` 缩进瞬时响应，脱离遮挡平滑插值回弹，杜绝镜头弹脸） |
| `UEXCameraMode_LockOn` | 锁定相机模式：只读 `UFeelFocusComponent::GetFocusPoint()`，以可配角速度（默认 `240°/s`，俯仰钳制 `[-55°, 25°]`）软锁构图，保留 `0.05°` 玩家视角介入检测与 `0.25s` 迟滞保护 |
| `UEXCameraComponent` | 派生自 `UCameraComponent`，覆写 `GetCameraView()`；通过 `DetermineCameraModeDelegate`（按锁定态/战斗 Tag 决定栈顶模式）每帧求值并输出唯一 POV |

**关键解耦收益**：
- 未来叠加“重击轻微拉远 FOV”“精防成功 120ms 镜头微推”“处决特写机位”只需新增一个 `UEXCameraMode` 子类入栈，模式间自动按曲线权重混合，**绝不会出现切锁定或收招时镜头瞬跳**；
- `UFeelFocusComponent` 回归纯粹的 **Target Awareness（目标筛选、距离/角度失效、视角切换目标、输出 `GetAimDirection`）**，可通过 `bSteerCamera=false` 把相机驱动权完全移交给 `UEXCameraMode_LockOn`。

---

### 3.4 Combat & GAS — 原子门禁、资源层与薄壳 GA 演进

详细规范见 [FEEL_LAB_气与资源架构_v1.md](./FEEL_LAB_气与资源架构_v1.md)。
- **原子起手门禁（已落地）**：`ExecuteMove` 严格按“查表 → 武器 → 气”全量只读校验后再切状态、停旧蒙太奇与扣费，杜绝连段门禁被拒时腰斩轻击和双倍拒绝计数。
- **资源单一真值与联机硬化（已落地）**：`AEXPlayerState`（100Hz + `Qi/Health` 统一初始化）、`AEXSandboxCharacter`（`GetPlayerState()` 兼容 SimulatedProxy）、`UFeelAttributeSet`（`PreAttributeBaseChange` + 降上限压值 + 局部栈防重入）、`UFeelQiComponent`（零 Tick 事件刷新 + `FPredictionKey` 权威检查）。
- **薄壳 GA + 帧表内核（阶段 G/H）**：`GA_FeelAttack` / `GA_FeelDodge` / `GA_FeelBlock` / `GA_FeelParry` / `GA_GuardBreak` 承载 `FScopedPredictionWindow`、`CommitCost` 与 ASC 状态标签互斥；帧表内核 `UFeelMoveRunner` 留在本地推进手感窗口；服务器只裁决激活、资源与命中 TargetData，不重放本地动画帧窗口。
- **战斗组件瘦身计划**：将 `DebugCamera` / `A4Script` / `AutoTest` / `CsvRows` 迁出至开发期独立的 `UFeelDebugHarnessComponent`，将 `UFeelCombatComponent` 从 3070 行压缩回纯战斗仲裁。

---

## 4. 单帧 3C 执行时序契约

```
1. [PrePhysics · 输入]   APlayerController::PlayerTick → ProcessPlayerInput (Enhanced Input)
2. [PrePhysics · 事实]   UEXInputSubsystem::HandleEdgeEvent → 写 FEXInputTrace (Seq) → 同步分发 FEXInputEvent
3. [PrePhysics · 仲裁]   UFeelCombatComponent / 薄壳 GA (同调用栈，A1 = 0 帧)
                         ├─ 原子门禁（CanStartMove / 武器 / 气）
                         ├─ 统一意图解算（Focus::GetAimDirection > Camera Yaw）
                         └─ 切换招式 / 发布 MovementPolicy & State Tag / 扣费 (PredictionKey)
4. [PrePhysics · 策略]   UFeelCombatComponent::TickComponent（前置于 CMC）
                         ├─ 顿帧冻结 / AdvanceMove / ResolveHit
                         └─ 窗口开启首帧回查 FEXInputTrace 预输入（PreInputBufferSeconds）
5. [PrePhysics · 运动]   UEXCharacterMovementComponent（或过渡态蓝图 UpdateRotation_PreCMC 单一守卫）
                         └─ 按最高优先级 FEXMovementPolicy 执行位移、RootMotion 与 PhysicsRotation
6. [DuringPhysics · 动画] GASP Motion Matching + Montage + Inertialization 评估最终骨骼姿势
7. [PostPhysics · 相机]  UEXCameraComponent → FEXCameraModeStack::EvaluateStack
                         └─ 读取角色本帧最终位置，混合 Free / LockOn / CombatBias POV + 防穿墙平滑回弹
```

---

## 5. 量化验证与自动化测试门禁

| 类别 | 编号 / 测试名 | 阈值 / 断言 |
|---|---|---|
| 自动化单元测试（`-nullrhi` / MCP） | `EX.3C.Input.BlockMoveRefCount` | 并发 2 次 `BlockMove`，释放 1 次仍锁、释放 2 次解锁 |
| 自动化单元测试 | `EX.3C.Input.PopInputModeReplay` | 同一句柄重复 `PopInputMode` 不误扣其他持有者 |
| 自动化单元测试 | `EX.3C.Input.TracePreInputQuery` | 环形覆盖、`WasPressedWithin`、结局改写与 `IsHeld` |
| 自动化单元测试 | `EX.3C.Qi.ClampAndFloorBoundary` | `[0, MaxQi]` 双通道钳制、降上限压值、`Qi == Cost + Floor` 边界 |
| 自动化单元测试 | `EX.3C.Camera.ModeStackBlending` | 模式入栈权重平滑混合、栈顶权重=1 自动淘汰下层旧模式 |
| 自动化单元测试 | `EX.3C.Movement.PolicyPriorityStack` | 策略按优先级生效（`Locked` 压过 `Strafe`），弹出自动还原 |
| 运行时手感指标（F 阶段） | **A1 / A3 / G4** | A1 = 0 帧；A3 可回归；`Press = Exec + Rej + Exp + Pend` 恒等 |
| 动画与运动质量 | **S3 / S5' / S6 / S11 / S12** | 姿态差 ≤ 15°/35°；收招角速度 < 600 deg/s；门禁 100% 可解释 |
| 联机质量（H 阶段） | **S13** | 0 / 50 / 100 / 150ms 四档 RTT 激活成功率与回滚率曲线 |

---

## 6. 渐进落地路线（M1–M4）

| 里程碑 | 内容 | 验收方式 |
|---|---|---|
| **M1（已完成）** | 落地 `Source/EX/Camera/`（完整 `CameraModeStack` + `ThirdPerson` + `LockOn` + `CombatBias`）与 `Source/EX/Character/EXCharacterMovementComponent`（优先级策略栈） | 编译通过 + 自动化测试 100% 通过 |
| **M2（已完成）** | 落地 `FEXInputTrace` 轻量预输入回查（`PreInputBufferSeconds = 0.15s`）+ 纯 `FGameplayTag` 输入路由 + 无头自动化测试套件 | UBT 编译通过 + PIE 手感 3 项验收通过 |
| **M3（已完成）** | 剥离 `UFeelDebugHarnessComponent`；`AEXSandboxCharacter` 正式接管 `UEXCharacterMovementComponent`、挂接 `UEXCameraComponent`（`EX.Camera.UseModeStack 0/1` 热切）；建立 `FeelGameplayTags` 状态总线驱动 3C 联动 | UBT 221/221 通过 + `-NullRHI` **8 / 8** 测试全绿（含 `EX.3C.Integration.TagBusDrivesCameraAndCMC`） |
| **M4-G（已完成）** | 阶段 G 薄壳 GAS 能力全闭环（`GA_FeelAttack/Block/Parry/GuardBreak`、`QiGainOnHit`）+ 统一三层伤害盒（`UFeelHitboxComponent` 防穿模刀轨/多段计数去重/重入守卫/阵营）+ 部位受击盒与三段式伤害管道（`Precalculation → Pretake → Taken`）+ 架构化敌兵（`AFeelEnemyCharacter`） | UBT 编译全通过 + `-NullRHI` **14 / 14** 自动化测试全绿 |
| **M4-F/H（下一阶段）** | 补齐 F 阶段 `metrics.json` 双跑回归基线（Δ ≤ 1 帧），并推进 H 阶段 2-Player PIE 四档 RTT（0/50/100/150ms）延迟退化曲线（S13） | F 基线 Δ ≤ 1 帧 + 2-Player PIE 通过 S13 门禁 |
