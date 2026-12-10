# EX / Feel Lab — UE 5.8 动作游戏角色 3C 与战斗手感架构实验室

> **Engine**: Unreal Engine 5.8 (C++ / Enhanced Input / CommonUI / GAS / GASP Motion Matching)
> **Focus**: 角色 3C（**Controls / Character / Camera**）、帧精确战斗仲裁、GAS 资源与联机预测演进、量化驱动的手感验证体系。
> **Note**: 本仓库包含全部 C++ 源码、插件源码、项目配置与架构设计文档；4.1 GB 第三方动画与模型二进制资产已通过 `.gitignore` 排除。

---

## 为什么做这个项目

动作游戏 3C 开发最容易踩入三个陷阱：
1. **控制权打架**：输入、战斗组件、动画蓝图与 `CharacterMovementComponent`（CMC）互相抢写朝向与位移，表现为瞬切、滑步或切招发糊；
2. **手感靠玄学**：无法证明“连段为什么偶发吃键”“收招是否卡顿”“上联机后手感退化了多少”；
3. **单机到联机推倒重来**：数值和状态散落在局部字段里，接 GAS / 多人预测时整套重做。

**EX / Feel Lab** 以 **单一权威（Single Source of Truth）+ 分层解耦 + 量化门禁** 为原则，在 UE 5.8 上构建了一套可审计、可量化、可平滑演进至 GAS 联机的 3C 与动作战斗架构。

---

## 系统全景架构（3C × Combat × GAS）

```mermaid
flowchart TD
    subgraph C1["Controls · 输入层 (Source/EX/Input)"]
        EI["UE 5.8 Enhanced Input + 原生 InputMode 过滤"]
        SUB["UEXInputSubsystem (LocalPlayer 级)\n256 槽 FEXInputTrace · ModeOwners · BlockAll/BlockMove"]
        AGENT["UEXPawnInputComponent (Pawn 级)\n预缓存 UEXInputConfig · Tag↔IA 双向表"]
        EI --> SUB --> AGENT
    end

    subgraph C3["Camera · 软锁镜头 (FeelFocusComponent)"]
        FOCUS["UFeelFocusComponent\n240°/s 软锁追踪 · 0.05° 玩家抢权 + 0.25s 迟滞\n40° 锥内 10° 重叠取近切目标"]
    end

    subgraph COMBAT["Combat Arbitration · 帧精确仲裁 (Source/EX/Feel)"]
        ARBITER["UFeelCombatComponent\n原子只读门禁 → 状态切换 → FeelSegment 窗口求值\n顿帧冻结 · 轻量预输入回查 · 命中判定"]
        DATA["DT_CombatMoves + FeelSegment\n帧率 / 前摇 / 判定 / 后摇 / 取消 / QiCost"]
        DATA --> ARBITER
    end

    subgraph C2["Character · 运动、朝向、动画与武器"]
        CMC["UCharacterMovementComponent (唯一朝向权威)\n地面 RotationRate=500 · IsRotationLocked() 单一守卫"]
        ANIM["GASP Motion Matching + Inertialization 收招\n显式 Montage_StopWithBlendOut 防连段发糊"]
        WEP["UWeaponEquipComponent\n四态机 Sheathed/Drawn/Attacking/Sheathing\nAnimNotify 驱动挂点 · ABP MovementState 判移动"]
    end

    subgraph GAS["GAS Resource & Network · 资源与联机演进"]
        PS["AEXPlayerState (100Hz · Mixed 复制模式)\nUAbilitySystemComponent + UFeelAttributeSet(Health/Qi)"]
        QI["UFeelQiComponent\nReserveFloor=20 · UGE_QiChange(SetByCaller)\n薄壳 GA 预测通道 FPredictionKey"]
        PS <--> QI
    end

    AGENT -- "同帧同步 FEXInputEvent (A1=0)" --> ARBITER
    FOCUS -- "GetAimDirection() 起手瞄准" --> ARBITER
    ARBITER -- "CanAfford / SpendWithPrediction" --> QI
    ARBITER -- "IsRotationLocked / 位移锁" --> CMC
    ARBITER -- "Montage_PlayWithBlendSettings" --> ANIM
    ARBITER -- "OnMoveStarting / Started / PolicyRestored" --> WEP
```

---

## 核心 3C 技术亮点与源码导航

### 1. Controls — 统一输入框架与零丢键审计
- **源码**：[`EXInputSubsystem.h/.cpp`](Source/EX/Input/EXInputSubsystem.h) · [`EXPawnInputComponent.h/.cpp`](Source/EX/Input/EXPawnInputComponent.h) · [`EXInputTrace.h/.cpp`](Source/EX/Input/EXInputTrace.h) · [`EXInputConfig.h/.cpp`](Source/EX/Input/EXInputConfig.h)
- **事件驱动零轮询**：监听 `ULocalPlayerSubsystem::PlayerControllerChanged` 与 `APawn::ReceiveControllerChangedDelegate`，开局首帧输入可达，AI / 模拟代理零输入对象与零绑定开销。
- **UE 5.8 原生 InputMode 隔离**：利用引擎原生 `AddTagToInputMode` / `RemoveTagFromInputMode` + 句柄防重放引用计数，菜单/过场/死亡切换无需反复增删 IMC；动作解绑自动清 `CurrentValues` 并向时间轴补发 `Canceled` 边沿，彻底杜绝切菜单按住粘滞。
- **可审计时间轴与守恒式**：256 槽环形缓冲 `FEXInputTrace`（64 位单调 `Seq`）记录每条按键的墙钟、引擎帧与结局，严格满足守恒式：
  `AttackPressCount = Executed + Rejected + Expired + Pending`，并作为轻量预输入缓冲（窗口开启首帧回查）的底层真相源。

### 2. Camera — `CameraModeStack` 权重混合栈与软锁解耦
- **源码**：[`EXCameraTypes.h`](Source/EX/Camera/EXCameraTypes.h) · [`EXCameraMode.h/.cpp`](Source/EX/Camera/EXCameraMode.h) · [`EXCameraMode_ThirdPerson.h/.cpp`](Source/EX/Camera/EXCameraMode_ThirdPerson.h) · [`EXCameraMode_LockOn.h/.cpp`](Source/EX/Camera/EXCameraMode_LockOn.h) · [`EXCameraComponent.h/.cpp`](Source/EX/Camera/EXCameraComponent.h) · [`FeelFocusComponent.h/.cpp`](Source/EX/Feel/Combat/FeelFocusComponent.h)
- **Lyra 范式相机模式栈**：所有模式只输出纯数据 `FEXCameraModeView`（Location / Rotation / ControlRotation / FOV），由 `UEXCameraModeStack` 自底向上按曲线权重混合并在栈顶完全不透明时自动裁剪旧模式，由 `UEXCameraComponent` 在 `PostPhysics` 唯一写入 POV。
- **防穿墙平滑回弹 & 无抢镜头软锁**：`ThirdPerson` 模式采用球形扫描防穿墙（遮挡瞬时缩进、脱遮挡平滑插值回弹）；`LockOn` 模式只读 `UFeelFocusComponent::GetFocusPoint()`，通过 `ControlRotation` 偏移（`> 0.05°`）即时识别玩家主动接管镜头并维持 `0.25s` 迟滞保护。
- **Camera → Character → Combat 闭环**：`ExecuteMove` 起手定朝向优先消费 `Focus->GetAimDirection()`，未锁定时回退至相机前向 Yaw，连段中途切目标或转视角下一段即时响应。

### 3. Character — 策略栈自定义 CMC、朝向单一权威与武器状态机
- **源码**：[`EXCharacterMovementComponent.h/.cpp`](Source/EX/Character/EXCharacterMovementComponent.h) · [`FeelCombatComponent.h/.cpp`](Source/EX/Feel/Core/FeelCombatComponent.h) · [`WeaponEquipComponent.h/.cpp`](Source/EX/WeaponEquipComponent.h) · [`EXSandboxCharacter.h/.cpp`](Source/EX/EXSandboxCharacter.h)
- **策略栈驱动自定义 CMC（单一写入者）**：`UEXCharacterMovementComponent` 提供带优先级的 `PushMovementPolicy` / `PopMovementPolicy`（`OrientToMovement` / `ControllerDesired` / `Locked` + 转向角速度 + 移速倍率 + 水平输入开关），`PhysicsRotation()` 在 `Locked` 策略下直接早退，从根源上把“攻击期锁转向”与动画是否勾选 `bEnableRootMotion` 彻底解耦；同时在现有 GASP 蓝图 `SandboxCharacter_CMC::UpdateRotation_PreCMC` 入口保留 `IsRotationLocked()` 单一守卫实现平滑过渡。
- **原子起手门禁 & 轻量预输入回查**：`ExecuteMove` 严格按“先全量只读门禁，再切状态与扣费”执行；Combo/取消窗口开启首帧自动回查 `FEXInputTrace` 过去 `PreInputBufferSeconds`（默认 `0.15s`）内未消费的合法按下并升级结局，兼得零美术轨道成本与不吃键连段手感。
- **Motion Matching 衔接与武器状态机**：连段切招显式 `Montage_StopWithBlendOut` 后播放，收招统一 `EMontageBlendMode::Inertialization` 融入 GASP PoseSearch；`UWeaponEquipComponent` 用显式四态 + AnimNotify 挂点切换 + ABP `MovementState` 判移动（防顶墙误判）。

### 4. Combat & GAS — 唯一真值资源层与阶段 G 薄壳 GA 体系
- **源码**：[`FeelAttributeSet.h/.cpp`](Source/EX/Feel/Combat/FeelAttributeSet.h) · [`FeelQiComponent.h/.cpp`](Source/EX/Feel/Combat/FeelQiComponent.h) · [`FeelQiEffects.h/.cpp`](Source/EX/Feel/Combat/FeelQiEffects.h) · [`Abilities/GA_FeelAttack.h/.cpp`](Source/EX/Feel/Combat/Abilities/GA_FeelAttack.h) · [`Abilities/GA_FeelBlock.h/.cpp`](Source/EX/Feel/Combat/Abilities/GA_FeelBlock.h) · [`Abilities/GA_FeelParry.h/.cpp`](Source/EX/Feel/Combat/Abilities/GA_FeelParry.h) · [`Abilities/GA_GuardBreak.h/.cpp`](Source/EX/Feel/Combat/Abilities/GA_GuardBreak.h) · [`EXPlayerState.h/.cpp`](Source/EX/EXPlayerState.h)
- **单一真值与原生 GE**：`Qi`/`MaxQi` 存于 `AEXPlayerState` 托管的 `UFeelAttributeSet`，经原生 `UGE_QiChange`（`SetByCaller(Data.Qi)`）、`UGE_QiDrainBlocking`（Infinite + 0.2s Period）、`UGE_ParryWindow`（120ms Duration）与 `UGE_GuardBreak`（1.5s Duration，不写血量）修改；双通道钳制、降上限同步压值、局部栈防重入。
- **薄壳 GA + 帧表内核（阶段 G 已落地）**：`AEXPlayerState` 在服务端权威幂等授予 4 项薄壳能力：`UGA_FeelAttack`（LocalPredicted 预测键透传至扣气 + 连段重入防误中止 + 外部取消对称回滚）、`UGA_FeelBlock`（周期耗气 + CMC `Priority=40`）、`UGA_FeelParry`（120ms 精防免伤免耗气并经统一 ASC 通道削敌气）、`UGA_GuardBreak`（格挡气空触发 + CMC `Priority=100` 锁死 + 互斥封锁攻击/格挡/精防）；`DT_CombatMoves` 新增 `QiGainOnHit` 由服务端命中确认回气。

---

## 量化手感与自动化验证体系

### 无头 `-NullRHI` 自动化单元测试（14 / 14 全绿通过）
源码：[`EX3CArchitectureTest.cpp`](Source/EX/Feel/Core/Tests/EX3CArchitectureTest.cpp) · [`FeelMetricsTest.cpp`](Source/EX/Feel/Core/Tests/FeelMetricsTest.cpp)

```powershell
UnrealEditor-Cmd.exe EX.uproject -NullRHI -NoSound -Unattended -ExecCmds="Automation RunTests EX.3C+EX.Feel; Quit"
```

| 测试用例 | 验证目标 | 状态 |
|---|---|---|
| `EX.3C.Camera.ModeStackBlending` | `UEXCameraModeStack` 权重混合与栈顶收敛后自动裁剪下层模式 | **PASS** |
| `EX.3C.Combatant.EnemyRealHitboxVsPlayerParryAndBlock` | 敌兵 `AFeelEnemyCharacter` 真实 3D 刀刃扫掠 vs 玩家 120ms 精防弹反（削敌 30 气 + 敌硬直）与残气格挡破防（真扣血） | **PASS** |
| `EX.3C.GAS.BlockDrainAndGuardBreak` | `GA_FeelBlock` 周期耗气 + 同帧格挡受击气空触发 `GA_GuardBreak` + CMC(100) + 互斥封锁 + 破防不写血量 | **PASS** |
| `EX.3C.GAS.ParryShredsAttackerQi` | `GA_FeelParry` 120ms 精防免伤免扣气 + 削木桩气（100→70）+ 窗口自动过期 | **PASS** |
| `EX.3C.GAS.QiReserveFloorAndGainOnHit` | `Qi == Cost + ReserveFloor(20)` 精确边界放行/超界拒绝 + 命中回气 | **PASS** |
| `EX.3C.Hitbox.SweepDedupTeamAndIFrame` | `UFeelHitboxComponent` 多目标横斩、帧率无关多段计数去重（`MaxHitsPerTarget` + `MinRehitInterval`）、阵营过滤与无敌帧拦截 | **PASS** |
| `EX.3C.Hurtbox.BodyPartsAndThreeStagePipeline` | `UFeelDamageableComponent` 部位倍率（`BoneName`/`ComponentName`）、四向受击方向与 `Precalculation → Pretake → Taken` 三段式伤害管道 | **PASS** |
| `EX.3C.Input.BlockMoveRefCount` | `BlockAll` / `BlockMove` 并发引用计数与句柄防重放 | **PASS** |
| `EX.3C.Input.PopInputModeReplay` | `PopInputMode` 重复释放不误扣同标签其他持有者 | **PASS** |
| `EX.3C.Input.TracePreInputQuery` | 256 槽环形覆盖、`WasPressedWithin` 预输入窗、结局升级与 `IsHeld` | **PASS** |
| `EX.3C.Integration.TagBusDrivesCameraAndCMC` | 真实 `AEXSandboxCharacter` + `AEXPlayerState` 端到端：`State.Combat.Attacking` Tag 驱动 `CombatBias` FOV 80°↔84° 平滑混合 + `UEXCharacterMovementComponent` 接管 + `DebugHarness` 独立采集 | **PASS** |
| `EX.3C.Movement.PolicyPriorityStack` | `UEXCharacterMovementComponent` 策略优先级栈、`Locked` 关双开关与弹出还原 | **PASS** |
| `EX.3C.Qi.ClampAndFloorBoundary` | 隔离 `UWorld` + 真实 `AEXPlayerState` + `UGE_QiChange` 扣/回/钳制/降上限/100Hz | **PASS** |
| `EX.Feel.Metrics` | 延迟/帧差/分位数计算基准 | **PASS** |

### 运行时手感量化门禁

| 指标 | 定义 | 目标 / 门禁 |
|---|---|---|
| **A1** | 输入帧 → 逻辑出招生效帧延迟 | **0 帧**（同帧同步） |
| **A3** | 取消窗口内输入 → 规则生效延迟分布 | 可采集 CSV 量化回归 |
| **G4** | 输入结局守恒式 | `AttackPress = Executed + Rejected + Expired + Pending` 恒等 |
| **S3 / S6** | 收招姿态差 / 连段衔接姿态差 | `≤ 15°` / `≤ 35°` |
| **S5'** | 惯性化收招角速度峰值 | 收招后 6 帧 `foot_r_angvel < 600 deg/s` |
| **S11 / S12** | 门禁可解释率 / 攻击期位移受限 | 100% 带可读原因 / 水平速 ≤ 基础 × 0.4 |
| **S13** | 联机延迟退化曲线（阶段 H） | 0 / 50 / 100 / 150ms 激活成功率与回滚率 |

---

## 源码级踩坑复盘（UE 5.8 实测）

1. **`FScalableFloat::GetValueAtLevel` 无曲线时不乘 Level**：实查 `ScalableFloat.cpp` 无曲线分支直接返回 `Value`，导致早期扣气只扣 1 点；改为 `SetByCaller(Data.Qi)` 后彻底解决。
2. **`UEnhancedPlayerInput::GetAppliedInputContextData()` 在 UE 5.8 为 `protected`**：公开替代为 `GetEnhancedActionMappingsView()`，且仅在映射重建后刷新，因此必须同时挂接 `ControlMappingsRebuiltDelegate`。
3. **UE 5.8 GAS 非权威端无 `FPredictionKey` 静默拒绝 GE**：`AbilitySystemComponent.cpp` 中 `HasNetworkAuthorityToApplyGameplayEffect` 要求 `IsOwnerActorAuthoritative() || PredictionKey.IsValidForMorePrediction()`，明确了为何格挡/重击联机预测必须走薄壳 GA 预测窗口。
4. **`APlayerState` 默认 `NetUpdateFrequency = 1Hz` & SimulatedProxy 无 Controller**：托管 GAS 的 `PlayerState` 必须显式提频至 `100Hz`，且 Pawn 取 ASC 必须走 `GetPlayerState()` 而非 `GetController()->GetPlayerState()`。
5. **PoseSearch 数据库反向同步**：`UPoseSearchDatabase::PreSaveRoot` 会按动画上的 `UAnimNotifyState_PoseSearchBranchIn` 重建条目，直接改数据库行保存后会被通知还原。

---

## 架构文档索引

| 文档 | 内容 |
|---|---|
| [`Docs/EX_3C与动作战斗架构总览_v1.md`](Docs/EX_3C与动作战斗架构总览_v1.md) | 角色 3C（Controls / Character / Camera）与战斗架构总白皮书 |
| [`Docs/EX_输入架构_v3_统一输入框架_技术方案.md`](Docs/EX_输入架构_v3_统一输入框架_技术方案.md) | 统一输入层设计、健壮性契约与轻量预输入回查方案 |
| [`Docs/FEEL_LAB_气与资源架构_v1.md`](Docs/FEEL_LAB_气与资源架构_v1.md) | GAS 气资源层、属性钳制规范与薄壳 GA 联机演进路线 |
| [`Docs/FEEL_LAB_计划书_v3.md`](Docs/FEEL_LAB_计划书_v3.md) | 阶段 A–I 研发路线、量化门禁与风险止损阈值 |
| [`Docs/FEEL_LAB_帧数据与窗口模型_v1.md`](Docs/FEEL_LAB_帧数据与窗口模型_v1.md) | 动作帧表、取消窗口与顿帧数学模型 |
| [`Docs/FEEL_LAB_动画过渡与衔接_v1.md`](Docs/FEEL_LAB_动画过渡与衔接_v1.md) | 蒙太奇过渡契约与 Motion Matching 惯性化衔接 |
| [`Docs/FEEL_LAB_决策记录_v1.md`](Docs/FEEL_LAB_决策记录_v1.md) | 关键工程架构决策与反模式记录 |
