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

### 2. Camera — 软锁相机控制权移交与瞄准闭环
- **源码**：[`FeelFocusComponent.h/.cpp`](Source/EX/Feel/Combat/FeelFocusComponent.h) · [`FeelCombatComponent.cpp`](Source/EX/Feel/Core/FeelCombatComponent.cpp)
- **无抢镜头软锁**：不依赖易漏配的输入映射，直接通过比对 `ControlRotation` 与上次写入值的角度偏移（`> 0.05°`）即时识别玩家介入，立刻交还控制权并维持 `0.25s` 迟滞保护。
- **视角驱动切目标**：玩家转动视角期间每 `0.15s` 在前向 `40°` 锥内筛选目标，最小夹角优先，两目标夹角差 `≤ 10°` 时取距离更近者。
- **Camera → Character → Combat 闭环**：`ExecuteMove` 起手定朝向优先消费 `Focus->GetAimDirection()`，未锁定时回退至相机前向 Yaw，连段中途切目标或转视角下一段即时响应。

### 3. Character — 朝向单一权威、动画惯性化与武器状态机
- **源码**：[`FeelCombatComponent.h/.cpp`](Source/EX/Feel/Core/FeelCombatComponent.h) · [`WeaponEquipComponent.h/.cpp`](Source/EX/WeaponEquipComponent.h) · [`EXSandboxCharacter.h/.cpp`](Source/EX/EXSandboxCharacter.h)
- **朝向权威回归 CMC + 解耦 RootMotion**：排查并撤回了 C++ 每帧 `TG_PostPhysics` 抢写朝向的反模式，定位地面瞬切根因（蓝图 `RotationRate = -1` 改为 `500°/s`），通过暴露 `UFUNCTION(BlueprintPure) IsRotationLocked()` 让角色蓝图 `UpdateRotation_PreCMC` 做单一守卫，彻底把“攻击期锁转向”与动画是否勾选 `bEnableRootMotion` 解耦。
- **原子起手门禁**：`ExecuteMove` 严格遵循“先全量只读门禁（查表/武器/气），全部通过后再停旧蒙太奇、切换状态、播新蒙太奇并扣费”，杜绝连段门禁被拒时腰斩当前招式。
- **Motion Matching 衔接与武器状态机**：连段切招显式 `Montage_StopWithBlendOut` 后播放，收招统一 `EMontageBlendMode::Inertialization` 融入 GASP PoseSearch；`UWeaponEquipComponent` 用显式四态 + AnimNotify 挂点切换 + ABP `MovementState` 判移动（防顶墙误判）。

### 4. Combat & GAS — 唯一真值资源层与薄壳 GA 联机演进
- **源码**：[`FeelAttributeSet.h/.cpp`](Source/EX/Feel/Combat/FeelAttributeSet.h) · [`FeelQiComponent.h/.cpp`](Source/EX/Feel/Combat/FeelQiComponent.h) · [`FeelQiEffects.h/.cpp`](Source/EX/Feel/Combat/FeelQiEffects.h) · [`EXPlayerState.h/.cpp`](Source/EX/EXPlayerState.h)
- **单一真值与原生 GE**：`Qi`/`MaxQi` 存于 `AEXPlayerState` 托管的 `UFeelAttributeSet`，经原生 `UGE_QiChange`（`SetByCaller(Data.Qi)`）修改；双通道钳制（`PreAttributeChange` + `PreAttributeBaseChange`）、降上限同步压值、局部栈反推 `OldValue` 防重入污染。
- **联机前置硬化与薄壳 GA 路线**：`AEXPlayerState` 提频至 `100Hz`（覆盖引擎默认 `1Hz`）并统一初始化 `Health/Qi`；`AEXSandboxCharacter` 经 `GetPlayerState()` 取 ASC 支持 SimulatedProxy；`UFeelQiComponent` 零 Tick 事件驱动刷新并校验 `FPredictionKey`，为阶段 G/H“薄壳 GA 预测 + 帧表执行内核（服务器不重放本地动画帧窗口）”铺平路径。

---

## 量化手感验证体系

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
