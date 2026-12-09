# EX 输入架构 v3：统一输入框架技术方案

| 项 | 内容 |
|---|---|
| 状态 | 方案。P0–P4 已实现。4 个待决事项见 §8（D4 已作废）。**2026-12-06 拆除 Buffer 窗口**，见 §4.6 开头的变更说明 |
| 日期 | 2026-12-05 |
| 范围 | EX 项目的全部玩家角色输入：Feel Lab 沙盒角色、`AEXCharacter` 和它的 3 个 Variant、4 个控制器类 |
| 承接 | `FEEL_LAB_输入架构_v2_对齐影之刃.md`。本文取代它。差异见 §3.5 |
| 依据 | `影之刃零-输入与相机架构逆向.md`、UE 5.8 引擎源码（`D:/Epic/Games/UE_5.8`）、EX 现有代码 |
| 读者 | 实现者、验收者 |

约定：

1. 本文的引擎接口名都已在本机引擎头文件里核对。清单见附录 A。
2. 代码行号指 2026-12-05 的 EX 源码。
3. 每个阶段结束后的编译和 PIE 验收由你执行。
4. 项目没有 git。改动前的备份方式见 §5.0。

## 0. 阅读说明

### 0.1 结论

1. 新建项目级输入层 `Source/EX/Input/`。它由 3 个零件组成：`UEXInputSubsystem`、`UEXPawnInputComponent`、`UEXInputConfig`。
2. 输入层只做三件事：记录输入事实、切换输入模式、分发事件。是否出招仍由 `UFeelCombatComponent` 判断。这对应影之刃的原则“输入系统只提供事实，不判断对错”。
3. 输入模式用 UE 5.8 原生功能：子系统上的 InputMode 标签集，加 IMC 的标签查询过滤。
4. 缓冲只保留"顿帧缓冲"这一条全局规则。招式内是否可接下一招，严格按蒙太奇上的 `FeelSegment` 分段（取消窗口 / Combo 段）判断，不做提前缓冲。（原设计的"相位门控 Buffer 窗口"已于 2026-12-06 拆除，见 §4.6）
5. 分 6 个必做阶段（P0–P5）和 1 个可选阶段（P6）。P0 先在 PIE 验证现状。

### 0.2 术语

| 术语 | 含义 |
|---|---|
| 输入层 | 本文新增的项目级输入代码，位于 `Source/EX/Input/` |
| 战斗层 | `UFeelCombatComponent` 及其数据，位于 `Source/EX/Feel/` |
| Pawn 输入组件 | `UEXPawnInputComponent` 的简称（早期文档称 Agent） |
| 边沿 | 一次性的触发事件：`Started`、`Canceled`、`Completed` |
| 序号 | `FEXInputRecord.Seq`。时间轴每写入一条记录加 1 |
| 逻辑帧 | 招式内的帧号 `UFeelCombatComponent::CurrentFrame`。帧率取表行 `FrameRate`，默认 30 |
| 引擎帧 | `GFrameCounter`。每个引擎 tick 加 1 |
| 相位 | 招式内的阶段和窗口：Startup、Active、Combo、Recovery、Cancel、IFrame、TurnAim、MoveFree。不含 Buffer（2026-12-06 拆除） |
| 兑现 | 已缓冲的输入真正触发出招 |
| 输入模式 | UE 5.8 Enhanced Input 的 InputMode 标签集。它决定哪些 IMC 参与按键映射 |
| 本地玩家 | `ULocalPlayer` |

### 0.3 关联文档

| 文档 | 关系 |
|---|---|
| `FEEL_LAB_输入架构_v2_对齐影之刃.md` | 本文的前一版。范围只在 Feel Lab。本文对它有 12 处改动，其中 4 处是事实纠错。见 §3.5 |
| `FEEL_LAB_输入架构_v1.md` | 分层和缓冲放战斗层的决策。本文保留这两点 |
| `交接_输入架构与帧数据_2026-12-05.md` | 现状事实来源。它的 §7 是 P0 的验证清单 |
| `影之刃零-输入与相机架构逆向.md` | 外部架构来源。本文只取它的输入部分 |
| `FEEL_LAB_计划书_v3.md` | 阶段 G（GAS）和阶段 H（联网）会用到本文预留的 `InputTag`，见 §1.3 |

## 1. 目标

### 1.1 要解决的问题

| 位置 | 现状 | 后果 |
|---|---|---|
| `FeelInputRouter.cpp:62-118` | 运行时 `NewObject` 生成 `IA_Feel_*` 和 `IMC_Feel` | 键位写在代码里。编辑器里看不到这些 IA 和 IMC，也改不了 |
| `FeelInputRouter.cpp:31-48`、`:129` | 绑定失败后每 0.05 秒重试，最多 60 次 | 绑定时机靠轮询。开局约 50 毫秒内的输入可能丢失 |
| `FeelCombatComponent.cpp:109` | 战斗组件给自己所在的 Pawn 创建路由器。AI Pawn 也有战斗组件 | AI Pawn 也带输入组件和重试定时器 |
| `FeelCombatComponent.cpp:866-916` | `BufferIntent` 只留 1 条。低优先级不覆盖高优先级 | 同时缓冲两条输入时必丢一条 |
| `FeelCombatComponent.cpp:269-273`、`:341-349` | 只有顿帧期间调 `BufferIntent(Intent, "hitstop")`。取消窗口之外的按键一律拒绝 | 缓冲时机只有“顿帧”一种，不能按招式配置 |
| `FeelInputRouter.cpp:368`；`FeelCombatComponent.cpp:926`、`:1060`、`:1553` | 输入时间戳取 `GFrameCounter`，缓冲年龄按它计，上限 `MaxBufferFrames=20` | 寿命随帧率变化：60 帧每秒时 0.33 秒，120 帧每秒时 0.17 秒 |
| `FeelInputRouter.cpp:403-416` | `bInputBlocked` 是单个布尔值 | 两处同时置位会互相覆盖 |
| `AEXCharacter`、3 个 Variant 角色、`SandboxCharacter_CMC` 蓝图 | 5 套各自的 `BindAction` 或 EnhancedInputAction 节点 | 同一个动作在多处定义 |
| `EXPlayerController` 和 3 个 Variant 控制器 | 4 份相同的 `AddMappingContext` 循环（`EXPlayerController.cpp:33` 起，三个 Variant 各 `:21`、`:33`、`:41`） | IMC 由谁加不明确 |
| `GameHelperStatics.h:37` | `GetMoveInputScale` 固定取 `GetFirstPlayerController()`（`GameHelperStatics.cpp:63`） | 多窗口下取错玩家 |

### 1.2 目标

| 编号 | 目标 | 验收方式 |
|---|---|---|
| G1 | 5 套角色共用 1 个输入子系统 | 代码里只有 `UEXInputSubsystem` 调用 `AddMappingContext` |
| G2 | 键位进资产 | 代码里不再运行时生成 IA 或 IMC |
| G3 | 绑定不轮询 | 删除 0.05 秒重试。开局第一帧的按键可达 |
| G4 | 每次按下可审计 | 每次按下有且只有一个结局：Executed、Expired、Rejected，或处于 Buffered 未决 |
| G5 | ~~缓冲跟动画走~~ **已作废** | 2026-12-06 决定拆除 Buffer 窗口，改为严格按分段判断。本目标不再成立，见 §4.6 |
| G6 | AI 无输入 | 非玩家 Pawn 不创建任何输入对象 |
| G7 | 缓冲寿命与帧率无关 | 缓冲年龄改用逻辑帧 |

### 1.3 非目标

1. Steam Input 适配层。EX 没有 Steam Input。
2. 相机系统。
3. 联网时服务器端的输入转发。子系统只在本地玩家上存在。
4. 输入到 GAS 的桥。`FEXInputEvent::InputTag` 已为它预留。阶段 G 接 GAS 时新增一个监听者即可，输入层不改。
5. 按键重绑定界面。放在 P6 可选。

## 2. 影之刃输入架构与 EX 的对应

| 影之刃 | EX 零件 | UE 5.8 原生支点 |
|---|---|---|
| NBInput 框架：`UNBInputComponent::HandlePawnControllerChanged`，随控制器切换重建输入 | `UEXInputSubsystem` + `UEXPawnInputComponent` | `ULocalPlayerSubsystem::PlayerControllerChanged`、`APawn::ReceiveControllerChangedDelegate` |
| InputTrace 记录：`InputRecord`、`WasPressedWithin`、`IsHeld`、`OnMappingsRebuilt` | `FEXInputTrace` | `UEnhancedInputLocalPlayerSubsystem::ControlMappingsRebuiltDelegate` |
| 输入模式：`AddTagToInputMode`、`AppendTagsToInputMode` | 输入模式标签 + 引用计数句柄 | `IEnhancedInputSubsystemInterface` 的同名函数，加 IMC 的 `InputModeQueryOverride` |
| ~~相位门控：`CharacterState.Hitreact.Phase.EnableInputBuffer`~~ **已反转（2026-12-06）** | ~~`UAnimNotifyState_FeelWindow` 的 `Buffer` 种类~~ 已删除 | 无。属于 EX 战斗层 |
| SteamInput 适配、手柄档案 | 不做适配层 | `UCommonInputSubsystem::GetCurrentInputType()`、`GetCurrentGamepadName()`、`OnInputMethodChangedNative` |
| 输入桥接到技能系统 | 预留 `FEXInputEvent::InputTag` | 测试用 `InjectInputForAction` |

三条结论：

1. 影之刃的输入模式与 UE 5.8 的 InputMode 是同一套函数名。这部分只需要配置。
2. 影之刃的时间轴用裸时间戳。EX 不能照抄，原因见 §3.5 第 3 条。
3. ~~影之刃的相位门控可以照搬。载体是已有的 `UAnimNotifyState_FeelWindow`。~~ **已反转（2026-12-06）**：不照搬。Buffer 窗口整套拆除，改为严格按 `FeelSegment` 分段判断，见 §4.6。

## 3. 总体设计

### 3.1 结构

```
按键
 │  UEnhancedPlayerInput 求值，触发 PC->InputComponent 上的委托
 ▼
UEXInputSubsystem（每个本地玩家 1 个）
 ├─ FEXInputTrace        写入边沿
 ├─ CurrentValues        记录各动作当前值
 ├─ ModeOwners           输入模式引用计数
 └─ 找到 ActiveAgent
      │
      ▼
UEXPawnInputComponent（每个玩家 Pawn 1 个）
 └─ Listeners 同帧同步分发 FEXInputEvent
      │
      ▼
UFeelCombatComponent::OnInputEvent
 ├─ 分类：执行 / 缓冲 / 拒绝
 └─ 兑现点：取消窗口开启、Combo 段开启、顿帧结束、招式结束
```

### 3.2 零件清单

| 零件 | 父类 | 数量 | 文件 | 职责 |
|---|---|---|---|---|
| `UEXInputSubsystem` | `ULocalPlayerSubsystem` | 每个本地玩家 1 个 | `Input/EXInputSubsystem.h/.cpp` | IMC 生命周期、输入模式、阻塞句柄、时间轴、事件分发 |
| `UEXPawnInputComponent` | `UActorComponent` | 每个玩家 Pawn 1 个 | `Input/EXPawnInputComponent.h/.cpp` | 声明该 Pawn 的输入配置。向子系统注册。持有 Pawn 级监听者 |
| `UEXInputConfig` | `UDataAsset` | 每种角色 1 个 | `Input/EXInputConfig.h/.cpp` | 两张表：InputTag 对 IA，IMC 加优先级 |
| `FEXInputTrace`、`FEXInputRecord`、`FEXInputEvent` | 普通结构 | 每个子系统 1 份 | `Input/EXInputTrace.h`、`Input/EXInputTypes.h` | 时间轴与事件 |
| 原生标签 | 无 | 1 个文件 | `Input/EXInputTags.h/.cpp` | `EX.InputMode.*`、`EX.Input.*` |

`EX.Build.cs` 已依赖 `EnhancedInput`、`InputCore`、`GameplayTags`、`CommonUI`，不需要改。`CommonUI` 公开依赖 `CommonInput`（`CommonUI.Build.cs:20`），所以可以直接包含 `CommonInputSubsystem.h`。

### 3.3 一次按键的路径

以“空闲时按左键出招”为例。下面 6 步在同一个引擎帧内：

1. `APlayerController::PlayerTick` 调 `ProcessPlayerInput`。Enhanced Input 求值动作，触发 `Started` 委托。
2. `UEXInputSubsystem::OnStarted` 收到 `FInputActionInstance`。它分配 `Seq`，写时间轴，更新当前值。
3. 子系统按 `ActiveAgent` 的配置把 IA 换成 `InputTag`（`EX.Input.Light`），构造 `FEXInputEvent`。
4. 子系统检查全局屏蔽计数。被屏蔽时记结局 `Blocked`，不分发。否则调 `ActiveAgent->ReceiveInputEvent`。
5. `UFeelCombatComponent::OnInputEvent` 在同一个调用栈里分类。空闲且 `CanStartMove` 通过时调 `ExecuteMove`。结局记 `Executed`。
6. 组件 tick 在控制器 tick 之后执行（`FeelCombatComponent.cpp:1639-1649`）：`ApplyMovementInputLock`、`TryMoveCancel`、`UpdateMovementPolicy`、`AdvanceMove`（`:1652-1676`）。

### 3.4 生命周期

| 时刻 | 引擎行为 | 输入层行为 |
|---|---|---|
| 创建本地玩家控制器 | `APlayerController::SetPlayer` 调 `InitInputSystem()`，创建 `PlayerInput` 和 `InputComponent`（`PlayerController.cpp:5346`、`:5376`、`:756-765`） | 无 |
| 控制器接入本地玩家 | `APlayerController::ReceivedPlayer` 调 `ULocalPlayer::ReceivedPlayerController`（`:942`、`:954`；`LocalPlayer.cpp:738`）。后者调各子系统的 `PlayerControllerChanged` | 子系统解绑旧控制器，订阅新控制器的映射变化 |
| 生成玩家 Pawn | 组件 `BeginPlay` | Agent 订阅所属 Pawn 的 `ReceiveControllerChangedDelegate` |
| Possess | `APawn::PossessedBy` 或 `APawn::OnRep_Controller` 调 `NotifyControllerChanged`，广播委托（`Pawn.cpp:709`、`:643`、`:743`） | Agent 回调里调 `RegisterAgent`。子系统加 IMC，补绑委托 |
| UnPossess | `APawn::UnPossessed` 广播委托（`Pawn.cpp:713-735`） | Agent 回调里调 `UnregisterAgent`。子系统移除该 Agent 配置加入的 IMC |
| 关卡结束 | 子系统 `Deinitialize` | 解绑全部委托 |

“`SetPlayer` 和 `ReceivedPlayer` 都早于 Possess”是按引擎流程得出的推断。P2 的验收项 1 专门确认它。

### 3.5 与 v2 的差异

本文以 v2 为基础。下面 12 条是改动，其中第 3、5、6、12 条是对 v2 事实错误的纠正。

1. **范围**。v2 只覆盖 Feel Lab。本文覆盖 5 套角色和 4 个控制器。
2. **Pawn 侧声明**。v2 §4.1 只写了“归属 LocalPlayer”。本文加 `UEXPawnInputComponent` 承担“声明配置、注册”两件事，并给出绑定时机的事件依据（§3.4、§4.5）。
3. **纠错：时钟**。v2 §4.2 要做一个“顿帧时停走”的 `GameplaySeconds` 时钟。本文不做，理由有三条：
   - 子系统每个玩家一份，顿帧每个 Pawn 一份。停走的时钟要求输入层去问战斗层，依赖方向反了。
   - v2 §4.2 写“战斗帧按 60Hz 累加”。代码是 `FrameAccumulator += DeltaTime * ActiveMove->FrameRate`（`FeelCombatComponent.cpp:1431-1432`），表值是 30。
   - 缓冲年龄只需要“同一招内的逻辑帧差”。`CurrentFrame` 在顿帧时不推进，直接满足要求，不需要新时钟。
4. **缓冲机制**。v2 §4.3 是“兑现时回头查时间轴”。本文是“到达时分类，兑现点选优”，见 §4.6。v2 要删掉的优先级比较，本文保留。依据是代码注释（`FeelCombatComponent.cpp:868-869`，它引用 v1 §5）：“重击已在缓冲”时再来一下轻击，不应把重击冲掉。
5. **纠错：输入模式**。v2 §4.5 和 §7 认为 `InputModeQuery` 是影之刃改过引擎，并准备用“子系统按模式增删 IMC”替代。实际上它是 UE 5.8 原生功能（附录 A 第 9–12 行）。本文的做法是 IMC 常驻，只改标签。
6. **纠错：移动门控**。v2 §6 P4.2 和 §8.3 要把 InputModifier 挂到每一条 mapping 上。`UInputAction::Modifiers` 是动作级的，对所有 mapping 生效（`EnhancedPlayerInput.cpp:683`）。本文进一步不用 Modifier：Modifier 的输出会进入时间轴，时间轴就记不到原始值。本文用 `AController::SetIgnoreMoveInput`。
7. **动作元数据**。v2 §4.6 的 `UFeelInputActionData` 有 8 个字段。本文删掉这个类：允许的模式由 IMC 过滤决定，可否缓冲由相位决定，提前量用全局 `MaxBufferFrames`，取消组用表行 `Priority`。配置资产只剩两张表。
8. **命名**。v2 用 `Feel.InputMode.*`、`UFeelInputSubsystem`，放在 `Feel/Input/`。本文是项目级设施，改用 `EX.InputMode.*`、`EX.Input.*`、`UEXInputSubsystem`，放在 `Source/EX/Input/`。`Feel` 前缀只留给战斗层。
9. **阶段划分**。v2 的 P2“归属与模式”在本文拆成 P2（归属）和 P3（模式）。v2 的 P5“可选”在本文之前插入 P5“并入其余角色”。
10. **映射重建不清时间轴**。v2 §8.5 要求 `OnMappingsRebuilt` 时清空时间轴。本文不清：记录是历史事实。按住状态只认引擎发来的 `Canceled` 或 `Completed`。
11. **序号类型**。v2 §8.2 担心 `GFrameCounter` 回绕。本文 `Seq` 用 `uint64`，不存在回绕。
12. **控制器的真实身份**。v2 §1 说“`AEXPlayerController` 可能没被实例化”。原因已查明：`Config/DefaultEngine.ini` 的 `[FeelLab]` 段设了 `OverridePlayerController=True` 和 `WalkerControllerClass=/Game/Blueprints/PC_Sandbox.PC_Sandbox_C`。`PC_Sandbox` 蓝图的父类是引擎 `APlayerController`。

### 3.6 与 2026-12-05 对话版方案的差异

对话里给过一版概要。本文有四处调整：

1. 兑现机制从“进入相位时记序号水位，兑现点查询”改成“到达时分类，兑现点选优”。原因：战斗层同步收到每个边沿，并且要求同帧出招（`FeelCombatComponent.h:13` 的铁律）。它不需要事后查询。
2. `bEnableInputModeFiltering` 的引擎默认值已是 true（`EnhancedInputDeveloperSettings.cpp:20`）。对话版说要设为 true，这一步可以省略。
3. 时间轴只存墙钟和引擎帧。缓冲年龄改用逻辑帧。对话版里的 `WorldTime` 字段取消。
4. 默认输入模式 `EX.InputMode.Gameplay` 由子系统第一次绑定控制器时的基线句柄加入。对话版说改项目设置里的 `DefaultInputMode`。本文不改它，见 §4.4.3。

## 4. 详细设计

### 4.1 原生标签 `EXInputTags.h/.cpp`

写法沿用 `Source/EX/UI/EXUITags.h/.cpp`：头文件用 `EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(名字)`，源文件用 `UE_DEFINE_GAMEPLAY_TAG(名字, "标签")`。

| 常量 | 标签 | 用途 |
|---|---|---|
| `TAG_EX_INPUT_MODE_GAMEPLAY` | `EX.InputMode.Gameplay` | 默认输入模式 |
| `TAG_EX_INPUT_MODE_MENU` | `EX.InputMode.Menu` | 纯菜单 |
| `TAG_EX_INPUT_MODE_CINEMATIC` | `EX.InputMode.Cinematic` | 过场 |
| `TAG_EX_INPUT_MODE_DEAD` | `EX.InputMode.Dead` | 死亡 |
| `TAG_EX_INPUT_LIGHT` | `EX.Input.Light` | 轻攻击 |
| `TAG_EX_INPUT_HEAVY` | `EX.Input.Heavy` | 重攻击 |
| `TAG_EX_INPUT_DODGE` | `EX.Input.Dodge` | 闪避 |
| `TAG_EX_INPUT_LOCKON` | `EX.Input.LockOn` | 锁定。P6 用 |
| `TAG_EX_INPUT_MOVE` | `EX.Input.Move` | 相机相对移动 |
| `TAG_EX_INPUT_MOVE_WORLD` | `EX.Input.MoveWorld` | 世界空间移动 |
| `TAG_EX_INPUT_LOOK` | `EX.Input.Look` | 视角。`IA_Look` 和 `IA_Look_Gamepad` 都映射到它 |
| `TAG_EX_INPUT_JUMP` | `EX.Input.Jump` | 跳跃 |
| `TAG_EX_INPUT_SPRINT` | `EX.Input.Sprint` | 冲刺。与闪避共用 Shift |
| `TAG_EX_INPUT_CROUCH` | `EX.Input.Crouch` | 蹲 |
| `TAG_EX_INPUT_AIM` | `EX.Input.Aim` | 瞄准 |
| `TAG_EX_INPUT_STRAFE` | `EX.Input.Strafe` | 横移 |
| `TAG_EX_INPUT_WALK` | `EX.Input.Walk` | 行走 |

v1 决策 2 不用 GameplayTag，理由是标签未注册时整条链路失效。原生标签在模块加载时注册，这个问题不再存在。

### 4.2 配置资产 `UEXInputConfig`

```cpp
USTRUCT(BlueprintType)
struct FEXInputActionEntry
{
    GENERATED_BODY()
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    FGameplayTag InputTag;
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TObjectPtr<const UInputAction> InputAction;
};

USTRUCT(BlueprintType)
struct FEXInputMappingContextEntry
{
    GENERATED_BODY()
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TObjectPtr<const UInputMappingContext> InputMappingContext;
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    int32 Priority = 0;
    /** 为 true 时，触摸输入设备上不加这个 IMC（取代控制器里的 MobileExcludedMappingContexts） */
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    bool bExcludeOnTouch = false;
};

UCLASS(BlueprintType, Const)
class EX_API UEXInputConfig : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TArray<FEXInputActionEntry> Actions;

    UPROPERTY(EditDefaultsOnly, Category = "Input")
    TArray<FEXInputMappingContextEntry> MappingContexts;

    const UInputAction* FindActionForTag(const FGameplayTag& InputTag) const;  // 取第一条匹配
    FGameplayTag FindTagForAction(const UInputAction* Action) const;          // 找不到返回空标签
    void FindAllActionsForTag(const FGameplayTag& InputTag,                   // 全部匹配，保持数组顺序
                              TArray<const UInputAction*>& OutActions) const;
};
```

规则：

1. 多个 IA 可以映射同一个 InputTag。例如两个视角 IA。
2. `FindActionForTag` 按数组顺序取第一条。数组顺序就是优先级。要绑定同标签的全部 IA 时用 `FindAllActionsForTag`。
3. 不在表里的 IA 照常进入时间轴，`InputTag` 为空。

### 4.3 时间轴 `FEXInputTrace`

```cpp
UENUM(BlueprintType)
enum class EEXInputOutcome : uint8
{
    None      UMETA(DisplayName = "未判定"),
    Executed  UMETA(DisplayName = "已执行"),
    Buffered  UMETA(DisplayName = "已缓冲"),
    Expired   UMETA(DisplayName = "已过期"),
    Rejected  UMETA(DisplayName = "被拒绝"),
    Blocked   UMETA(DisplayName = "被屏蔽"),
};

struct FEXInputRecord
{
    uint64 Seq = 0;                            // 写入时分配，从 1 起
    FGameplayTag InputTag;                     // 未配置时为空
    TWeakObjectPtr<const UInputAction> Action;
    ETriggerEvent Phase = ETriggerEvent::None; // Started / Canceled / Completed
    FInputActionValue Value;
    float HeldSeconds = 0.f;                   // Completed、Canceled 时有效
    double WallTime = 0.0;                     // FPlatformTime::Seconds()
    uint64 Frame = 0;                          // GFrameCounter
    uint64 PressSeq = 0;                       // 本次按下的 Started 记录的 Seq
    EEXInputOutcome Outcome = EEXInputOutcome::None;
};

struct FEXInputEvent
{
    FGameplayTag InputTag;
    TWeakObjectPtr<const UInputAction> Action;
    ETriggerEvent Phase = ETriggerEvent::None;
    FInputActionValue Value;
    float HeldSeconds = 0.f;
    FVector MoveIntent = FVector::ZeroVector;  // 世界空间，取自 CharacterMovement->GetLastInputVector()
    double WallTime = 0.0;
    int32 Frame = 0;                           // GFrameCounter
    uint64 Seq = 0;
};

class FEXInputTrace
{
public:
    static constexpr int32 Capacity = 256;     // 2 的幂
    uint64 Push(const FEXInputRecord& Record);
    const FEXInputRecord* Find(uint64 Seq) const;
    uint64 GetSeqWatermark() const;
    const FEXInputRecord* GetLastEdgeSince(const FGameplayTag& Tag, ETriggerEvent Phase, uint64 SinceSeq) const;
    bool HasEdgeSince(const FGameplayTag& Tag, ETriggerEvent Phase, uint64 SinceSeq) const;
    bool IsHeld(const FGameplayTag& Tag) const;
    bool WasPressedWithin(const FGameplayTag& Tag, double WallNow, double Seconds) const;
    bool SetOutcome(uint64 Seq, EEXInputOutcome Outcome);
    void ForEachRecent(int32 Count, TFunctionRef<void(const FEXInputRecord&)> Fn) const;
    int32 NumAlive() const;
};
```

记录规则：

1. 每个本地玩家一份。定长环形，下标为 `Seq & 255`。第 257 条覆盖第 1 条。
2. `Started`、`Canceled`、`Completed` 写入时间轴。`Triggered` 只更新子系统的当前值，不写入。
3. `HeldSeconds` 取 `FInputActionInstance::GetElapsedTime()`（`InputAction.h:265`）。
4. 记录范围是当前已添加的全部 IMC 里的动作。GASP 蓝图自己绑的动作也会进时间轴。
5. 映射重建时不清空时间轴。按住状态只认引擎发来的 `Canceled` 或 `Completed`。
6. `IsHeld` 的算法：从新到旧找该标签第一条边沿。它是 `Started` 则按住。

`HasEdgeSince`、`GetLastEdgeSince`、`WasPressedWithin` 提供给自动化测试、调试面板和将来的消费方。战斗层的缓冲不走查询，见 §4.6。

### 4.4 子系统 `UEXInputSubsystem`

```cpp
struct FEXInputModeHandle  { uint64 Id = 0; FGameplayTag ModeTag; };
struct FEXInputBlockHandle { uint64 Id = 0; FName Reason; };
using FEXInputListener = TFunction<void(const FEXInputEvent&)>;

UCLASS()
class EX_API UEXInputSubsystem : public ULocalPlayerSubsystem
{
    GENERATED_BODY()
public:
    virtual void PlayerControllerChanged(APlayerController* NewPlayerController) override;
    virtual void Deinitialize() override;

    static UEXInputSubsystem* Get(const ULocalPlayer* LocalPlayer);
    static UEXInputSubsystem* Get(const APlayerController* PC);   // 不是本地玩家控制器时返回空

    // Agent
    void RegisterAgent(UEXPawnInputComponent* Agent);
    void UnregisterAgent(UEXPawnInputComponent* Agent);

    // 查询
    const FEXInputTrace& GetTrace() const;
    FInputActionValue GetValue(const FGameplayTag& InputTag) const;   // 未经战斗层处理的当前值
    void SetInputOutcome(uint64 Seq, EEXInputOutcome Outcome);

    // 输入模式与阻塞。都成对使用
    FEXInputModeHandle  PushInputMode(const FGameplayTag& ModeTag);
    void PopInputMode(FEXInputModeHandle Handle);
    FEXInputBlockHandle BlockAll(FName Reason);
    void UnblockAll(FEXInputBlockHandle Handle);
    FEXInputBlockHandle BlockMove(FName Reason);
    void UnblockMove(FEXInputBlockHandle Handle);
};
```

#### 4.4.1 绑定与重绑

1. 引擎在控制器接入本地玩家时调 `PlayerControllerChanged(NewPC)`（§3.4）。
2. 子系统先 `UnbindFromController()`：对旧控制器逐个 `RemoveBindingByHandle`。用 `RemoveDynamic` 移除三个委托的订阅。
3. `NewPC` 为空或 `NewPC->IsLocalPlayerController()` 为假：返回。
4. 取两样东西：`EnhancedInputSubsystem = NewPC->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>()`，`PlayerInput = Cast<UEnhancedPlayerInput>(NewPC->PlayerInput)`。`PlayerInput` 是 `APlayerController` 的公开成员（`PlayerController.h:370`）。
5. 用 `AddDynamic` 订阅 `EnhancedInputSubsystem` 的 `OnMappingContextAdded`、`OnMappingContextRemoved`、`ControlMappingsRebuiltDelegate`。三个都是动态多播委托（`EnhancedInputSubsystems.h:52-54`），所以处理函数带 `UFUNCTION()`。
6. 调 `RebuildActionSet()`。

`RebuildActionSet()` 的步骤：

1. 动作集合 = `PlayerInput->GetEnhancedActionMappingsView()` 里每条映射的 `Action`，去重。
   - **5.8 实测（2026-12-05 编译验证）**：`UEnhancedPlayerInput::GetAppliedInputContextData()` 是 **protected**（`EnhancedPlayerInput.h:174` 在 `:148` 的 `protected:` 之后），本文原来写的读取方式编译不通过。公开入口是 `GetEnhancedActionMappingsView()`（`:146`，public）。
   - 该视图只在**映射重建后**刷新，所以 `RebuildActionSet` 必须同时挂在 `ControlMappingsRebuiltDelegate` 上，不能只靠 `OnMappingContextAdded`。
   - 由此 P3 不能再假设"被输入模式过滤的 IMC 动作仍然绑着"：过滤生效后视图里没有这些动作，会被解绑；模式恢复时靠重建事件重新绑定。
2. 集合里新增的动作：对 `Started`、`Triggered`、`Canceled`、`Completed` 各调一次 `UEnhancedInputComponent::BindAction`，用 `.GetHandle()` 保存句柄。
3. 集合里消失的动作：`RemoveBindingByHandle`，删句柄。

说明：

- `GetAppliedInputContexts()` 在 5.6 起已弃用，用 `GetAppliedInputContextData()`（`EnhancedPlayerInput.h:173-174`）。
- 被输入模式过滤掉的 IMC 仍在 `AppliedInputContextData` 里。它的动作不会触发，多绑一组委托没有副作用。
- 绑定目标是 `NewPC->InputComponent`。它在 `APlayerController::InitInputSystem()` 里创建（`PlayerController.cpp:756-765`）。

#### 4.4.2 事件分发

```cpp
void UEXInputSubsystem::OnStarted(const FInputActionInstance& Instance)
{
    FEXInputRecord Rec;
    Rec.Action = Instance.GetSourceAction();
    Rec.Phase  = ETriggerEvent::Started;
    Rec.Value  = Instance.GetValue();
    Rec.WallTime = FPlatformTime::Seconds();
    Rec.Frame    = GFrameCounter;
    Rec.InputTag = ActiveAgent ? ActiveAgent->FindTagForAction(Rec.Action.Get()) : FGameplayTag();
    Rec.Seq      = Trace.Push(Rec);

    CurrentValues.Add(Rec.Action.Get(), Rec.Value);     // 以 IA 为键

    FEXInputEvent Ev = MakeEvent(Rec, /*HeldSeconds*/ 0.f);
    if (BlockAllCount > 0) { Trace.SetOutcome(Rec.Seq, EEXInputOutcome::Blocked); return; }
    if (ActiveAgent) { ActiveAgent->ReceiveInputEvent(Ev); }
}
```

1. `OnCanceled`、`OnCompleted` 结构相同，另填 `HeldSeconds` 和 `PressSeq`，并把当前值清零。
2. `OnTriggered` 只更新 `CurrentValues`。
3. 分发是同步调用。监听者在同一个调用栈里执行。
4. `MakeEvent` 取 `MoveIntent`：Owner 是 `ACharacter` 时用 `CharacterMovement->GetLastInputVector()`。这与路由器的 `GetMoveIntent`（`FeelInputRouter.cpp:345-355`）一致。
5. `CurrentValues` 以 IA 为键。`GetValue(InputTag)` 先经 `ActiveAgent->FindActionForTag` 找到 IA，再取值。

#### 4.4.3 输入模式

1. 输入模式过滤走**项目默认查询**：`Project Settings → Enhanced Input → Input Modes → Default Mapping Context Input Mode Query = AnyTagsMatch(EX.InputMode.Gameplay)`。实测（2026-12-06）`IMC_Sandbox`、`IMC_Feel` 都是 `UseProjectDefaultQuery` 且覆盖查询为空，一处设置即可；逐 IMC 设 `UseCustomQuery` 不再需要。将来若有"只在菜单生效"的 IMC，再单独给它设自定义查询。
2. 子系统第一次绑定控制器时，给自己压一个 `EX.InputMode.Gameplay` 的基线句柄。解绑时释放它。
3. `PushInputMode(Tag)`：该标签的持有者从 0 变 1 时，调 `AddTagToInputMode(Tag)`（`EnhancedInputSubsystemInterface.h:309`）。
4. `PopInputMode(Handle)`：该标签的持有者回到 0 时，调 `RemoveTagFromInputMode(Tag)`（`:327`）。
5. 互斥规则：两个函数末尾都调 `SyncGameplayTag()`。存在任一非 Gameplay 的持有者时，从输入模式里移除 `EX.InputMode.Gameplay`。否则把它加回去。
6. `AddTagToInputMode` 和 `RemoveTagFromInputMode` 内部都会调 `RequestRebuildControlMappings`（`:336`），之后广播 `ControlMappingsRebuiltDelegate`。一次 `PushInputMode` 最多产生 2 次重建请求。重建发生在本帧的哪一步没有核实，P3 用日志确认。
7. 不匹配当前输入模式的 IMC 不参与按键映射。它的动作不再触发委托。
8. IMC 常驻，不增删。所以不存在 `AddMappingContext` 与 `RemoveMappingContext` 的配对问题。
9. 不使用项目设置里的 `DefaultInputMode`。输入模式只有子系统一个所有者，`EX.Input.Mode` 能列出全部持有者。

#### 4.4.4 阻塞

| 接口 | 机制 | 用途 | 时间轴 |
|---|---|---|---|
| `PushInputMode`、`PopInputMode` | InputMode 标签，引用计数 | 菜单、过场、死亡：整类输入不参与映射 | 不记录 |
| `BlockAll`、`UnblockAll` | 子系统内引用计数 | 需要知道“玩家按了但被屏蔽”的场合 | 记录。结局 `Blocked`。不分发 |
| `BlockMove`、`UnblockMove` | `AController::SetIgnoreMoveInput` | 招式位移锁、剧情锁移动 | 不涉及。攻击和视角不受影响 |

- `SetIgnoreMoveInput(true)` 使计数加 1，`SetIgnoreMoveInput(false)` 使计数减 1，下限为 0（`Controller.cpp`）。被忽略时 `APawn::Internal_AddMovementInput` 不再把输入加进 `ControlInputVector`（`Pawn.cpp:859-864`）。
- 封装里禁止调 `ResetIgnoreMoveInput()`。它清零全部计数。

### 4.5 Pawn 输入组件 `UEXPawnInputComponent`

```cpp
UCLASS(ClassGroup = (EX, Input), meta = (BlueprintSpawnableComponent))
class EX_API UEXPawnInputComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    UPROPERTY(EditDefaultsOnly, Category = "EX|Input")
    TSoftObjectPtr<UEXInputConfig> DefaultInputConfig;

    UPROPERTY(EditDefaultsOnly, Category = "EX|Input")
    TArray<TObjectPtr<UEXInputConfig>> AdditionalInputConfigs;

    void AddListener(FEXInputListener Listener);
    void RemoveAllListeners();
    const UInputAction* FindActionForTag(const FGameplayTag& InputTag) const;
    void FindAllActionsForTag(const FGameplayTag& InputTag, TArray<const UInputAction*>& OutActions) const;
    FGameplayTag FindTagForAction(const UInputAction* Action) const;
    bool IsRegistered() const;
    void TryRegisterNow();          // 第二锚点，见下
    void ReceiveInputEvent(const FEXInputEvent& Event);   // 只由子系统调用

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UFUNCTION()
    void OnOwnerControllerChanged(APawn* Pawn, AController* OldController, AController* NewController);
};
```

生命周期：

1. `BeginPlay`：用 `AddDynamic` 订阅所属 Pawn 的 `ReceiveControllerChangedDelegate`。它是动态多播委托（`Pawn.h:33`），所以处理函数带 `UFUNCTION()`。
2. `BeginPlay` 里再查一次：所属 Pawn 已有本地玩家控制器时，直接调 `TryRegisterNow()`。这覆盖“组件在 Possess 之后才添加”的情况。
3. `OnOwnerControllerChanged`：`NewController` 是本地玩家控制器时调 `TryRegisterNow()`。`NewController` 为空时调 `UnregisterAgent`。
4. `TryRegisterNow`：已注册则返回。否则取 `UEXInputSubsystem::Get(NewController)`，调 `RegisterAgent(this)`。
5. 角色基类在 `SetupPlayerInputComponent` 里再调一次 `TryRegisterNow()`。这是第二锚点，与第 3 步幂等。
6. `EndPlay`：`UnregisterAgent`，`RemoveDynamic`，清监听者。

`RegisterAgent` 在子系统里做的事：

1. 记 `ActiveAgent = Agent`。
2. 对 Agent 每个配置里的每个 IMC：`HasMappingContext` 为假时调 `AddMappingContext(IMC, Priority, Options)`。`Options.bIgnoreAllPressedKeysUntilRelease = false`。触摸输入设备上跳过 `bExcludeOnTouch` 的条目。
3. 调 `RebuildActionSet()`。

`UnregisterAgent` 在子系统里做的事：

1. `ActiveAgent` 是它时置空。
2. 移除由它的配置加入、并且没有被其他 Agent 的配置引用的 IMC。
3. 调 `RebuildActionSet()`。

没有 Agent 的 Pawn（AI、场景里摆放的角色）不会注册，也不会有任何输入绑定。

### 4.6 缓冲与分段判定（战斗层）

> **变更（2026-12-06）：Buffer 窗口整套拆除。** 原设计给蒙太奇加 `FeelWindow(Buffer)` 通知，在取消/连段段之前铺一段提前量，把段外按下的键缓冲到段开启时兑现。
> 现决定：**不做提前缓冲，严格按 `FeelSegment` 分段判断**——只有取消窗口或 Combo 段开着的那一帧按下才接下一招。
> 理由：`FeelSegment` 分段轨道已足够判断"是否可接下一招 / 是否可打断"；提前几帧的抖动体感上察觉不到。
> 保留项：顿帧缓冲（P0 基线，全局规则）、`FCombatMoveRow::InputTags`、守恒式与结局回写、`RedeemAtMoveEnd()`。

#### 4.6.1 数据改动

| 文件 | 改动 |
|---|---|
| （已回退，2026-12-06） | `EFeelWindowKind::Buffer`、`FFeelMoveTiming::BufferWindows`、`FCombatWindowState::bBufferOpen`、`WindowEvaluator` 的 Buffer 参数与 `UFeelCombatComponent::IsBufferOpenFor` 全部删除 |
| `Feel/Core/FeelCombatComponent.h:312` | `FFeelInputBuffer PendingBuffer` 换成 `TArray<FFeelPendingEdge> PendingEdges` |
| `Feel/Core/FeelCombatComponent.h:309` | `TWeakObjectPtr<UFeelInputRouter> InputRouter` 换成 `TWeakObjectPtr<UEXPawnInputComponent> InputAgent` |
| `Feel/Core/FeelCombatComponent.h` | 新增 `TArray<FGameplayTag> HandledInputTags`（`EditDefaultsOnly`）。默认 Light、Heavy、Dodge |
| `Feel/Input/FeelInputTypes.h` | `FFeelInputIntent` 加字段 `uint64 Seq`。新增 `FFeelPendingEdge`。删除 `FFeelInputBuffer` 和 `EFeelInputResult`。后者全项目无引用 |

```cpp
struct FFeelPendingEdge
{
    FFeelInputIntent Intent;   // 含 ActionTag、引擎帧 Frame、墙钟 WallSeconds、序号 Seq
    int32 MoveFrame = 0;       // 到达时的逻辑帧
};
```

`OnInputEvent` 是常设的适配层。它把 `FEXInputEvent` 转成 `FFeelInputIntent`：`ActionTag` 取事件的 `InputTag`，`ActionId` 取 `FeelInputAction` 里的名字，`Seq` 取事件的序号。分类、兑现、日志、CSV 都继续用 `FFeelInputIntent`。战斗层只在适配层所在的 `.cpp` 里包含 `Input/EXInputTypes.h`。

`WindowEvaluator::Evaluate` 的 8 个调用点都在 `FeelCombatComponent.cpp`（`:302`、`:524`、`:664`、`:1046`、`:1162`、`:1289`、`:1499`、`:1841`），签名不变。`CombatMoveValidator.cpp:46` 走 `BuildMoveTiming`；Buffer 窗口已回退，校验输出不含它。

#### 4.6.2 到达时分类

分类逻辑取代现在 `OnInputIntent` 的函数体（`FeelCombatComponent.cpp:243-350`）。它只处理 `Phase == Pressed`，并且 `ActionTag` 在 `HandledInputTags` 里的意图。其他意图直接返回，不计数。Dodge 以外的按下使 `AttackPressCount` 加 1。按下表的顺序判断，命中一行即返回：

| 顺序 | 条件 | 动作 | 结局 |
|---|---|---|---|
| 1 | `ActionId == FeelInputAction::Dodge` | `TryDodge`，规则不变 | 沿用闪避自己的日志 |
| 2 | `IsInHitstop()`，且 `IsBufferable` | 加入 `PendingEdges`，记 `MoveFrame = CurrentFrame` | Buffered |
| 3 | 招式中，且 `bCanCancel` 或 `bComboInputOpen` | `ResolveCancelTarget` 成功则 `ExecuteMove`，否则拒绝 | Executed 或 Rejected |
| 4 | 不在招式中 | `CanStartMove` 通过且 `ResolveEntryTag` 成功则 `ExecuteMove`，否则拒绝 | Executed 或 Rejected |
| 5 | 其余 | 拒绝，日志写明当前帧和各窗口位 | Rejected |

- `IsBufferable`：用该输入调 `ResolveEntryTag` 能得到一个招（§4.7）。
- 第 2 行是全局规则，与窗口无关。顿帧期间 `CurrentFrame` 冻结，缓冲年龄不增长。
- 第 3 行是**唯一**能让招式内按键出招的入口：只有取消窗口或 Combo 段开着的那一帧按下才接下一招。段外按下直接拒绝，不缓冲。

#### 4.6.3 兑现

| 兑现点 | 位置 | 做法 |
|---|---|---|
| 取消窗口或 Combo 段开启 | `AdvanceMove`，现 `:1546-1579` | 调 `Redeem(State)` |
| 顿帧结束 | `EndHitstop`，现 `:1826` | `FlushBufferedIntent()` 改为调 `Redeem`。窗口未开时不消费 |
| 招式结束 | `AdvanceMove`，现 `:1439-1473` | 先做原有的结束处理（日志、CSV、连段入口复位、状态置 Idle）。然后 `PendingEdges` 非空时调 `RedeemAtMoveEnd()`。**保留**：它是缓冲边沿活过整招（未被中途 `Redeem` 消费）时的兑现出口。⚠️ `Attack.Heavy` **不是**无窗口招式（有 `FeelSegment`：11 Active、23–33 Combo、34 纯 Recovery）；帧 23 的 `Redeem` 会先消费掉段内缓冲的边沿——实测帧 10 顿帧按下得到 `缓冲兑现失败 1 条（第 23 帧）`，只有帧 ≥ 34 按下才走到这里 |

`Redeem(State)` 的步骤：

1. `State.bCanCancel` 和 `State.bComboInputOpen` 都为假：返回，不消费任何边沿。
2. 逐条检查年龄：`CurrentFrame - Edge.MoveFrame > MaxBufferFrames` 的记 Expired 并移除。`MaxBufferFrames <= 0` 表示不限。
3. 选优：对剩余每条边沿调 `ResolveCancelTarget(State, Intent, Tag)`。在成功的里面取目标招 `Priority` 最高的一条。并列取 `Seq` 最大的。
4. 有成功者：其余边沿记 Expired。`ExecuteMove(Tag, Intent)`。`ExecutedCount`、`FulfilledCount`、`CancelCount` 各加 1。时间轴写 Executed。
5. 全部失败：全部记 Rejected。日志逐条写原因（D-07）。

`RedeemAtMoveEnd()` 的步骤：年龄改用 `ActiveTiming.GetTotalFrames() - Edge.MoveFrame`；选优改用 `CanStartMove` 加 `ResolveEntryTag`；成功时跳过 `EnterStance()`，直接 `ExecuteMove`；失败时照常 `EnterStance()` 并把边沿记 Expired。

#### 4.6.4 过期与计数

| 时机 | 位置 | 做法 |
|---|---|---|
| 每帧 | `TickComponent`，现 `:1672` 的 `PurgeExpiredIntents()` | 保持在顿帧判断（`:1661-1669`）之后。年龄改用逻辑帧 |
| 出招时 | `ExecuteMove`，现 `:1164` 的 `PendingBuffer.Reset()` | 先把残留边沿记 Expired，再清空 |
| 移动取消时 | `TryMoveCancel`，现 `:631-636` | 不变 |
| 移动取消的阻挡判据 | `TryMoveCancel`，现 `:590-593` | `PendingBuffer.Num() > 0` 改为 `PendingEdges.Num() > 0` |

计数守恒式（G4 的验收依据）：

```
AttackPressCount = ExecutedCount + RejectedIntentCount + ExpiredIntentCount + PendingEdges.Num()
```

- 新增统计量 `ExecutedCount`。玩家输入触发的每次 `ExecuteMove` 使它加 1。立即执行和缓冲兑现都算。
- `Feel.DumpMove` 的输出末尾加一行，打印守恒式两边的值。

`MaxBufferFrames`（`FeelTuningSubsystem.h:45`，默认 20）的语义从“引擎帧”改为“招式逻辑帧”。面板标签（`SFeelDebugPanel.cpp:681`）改为"缓冲保留上限(逻辑帧)"。默认值不变。Buffer 窗口拆除后，它只约束顿帧期间攒下的边沿。

### 4.7 招式表 `InputTags`

`FCombatMoveRow`（`Feel/Data/FeelTableRows.h`）的“0.标识”分组加一列：

```cpp
/** 触发本招的输入标签，例如 EX.Input.Light。空 = 不按输入匹配（旧行为）。 */
UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "0.标识")
FGameplayTagContainer InputTags;
```

匹配规则，用于取消目标候选和缓冲白名单：

1. 行的 `InputTags` 为空：匹配任何输入。
2. 行的 `InputTags` 非空：包含事件的 `InputTag` 才匹配。

`ResolveEntryTag`（现 `:935-951`）的改法：

1. 输入是 Light：逻辑不变。`ComboEntryTag` 优先，否则 `ActiveMoveTag`。
2. 输入不是 Light：候选集 = `InputTags` 包含该标签的全部行。按顺序取：`ComboEntryTag` 的行，`ActiveMoveTag` 的行，`Priority` 最高的行。并列取行名最小的。
3. 候选集为空：返回 false。
4. `InputTags` 为空的行对非 Light 输入不算候选。所以不填 `InputTags` 的现有表，行为不变。

`ResolveCancelTarget`（现 `:953-1028`）只改一处：`PickFirstExisting` 跳过不匹配该输入的候选。全部不匹配时拒绝，日志写“窗口内没有匹配输入 X 的招”。

现有表行不填 `InputTags`，行为不变。新动作（重击、锁定、格挡）只加行。

### 4.8 移动门控

1. `ApplyMovementInputLock`（`FeelCombatComponent.cpp:408-431`）保持不变。它已由日志验证。
2. 删除 `UGameHelperStatics::GetMoveInputScale`（`GameHelperStatics.h:37`、`.cpp:50-66`）。`Content` 下没有任何 `.uasset` 引用它。
3. `ResolveWorldMoveDir`（`:433-470`）和 `ResolveRawMoveInput`（`:472-490`）改读 `UEXInputSubsystem::GetValue(EX.Input.MoveWorld)` 和 `GetValue(EX.Input.Move)`。子系统不可用时的回退分支不变。
4. 第二步（P6 可选）：`BlockMove`、`UnblockMove` 取代 `ConsumeMovementInputVector()`。前提是 P0 第 4 步确认蓝图 `AddMovementInput` 节点没有勾选 `bForce`。
5. 跳跃门控保持现状：蓝图调 `CanInterrupt(Weak)`。

### 4.9 调试与自动化

| 项 | 内容 |
|---|---|
| `EX.Input.Trace [N]` | 打印最近 N 条记录：Seq、InputTag 或 IA 名、相位、引擎帧、墙钟、结局 |
| `EX.Input.DumpMappings` | 打印每个 InputConfig：InputTag、IA、键位、IMC、优先级。并列出一键多动作，例如 Shift 同时映射 `IA_Sprint` 和闪避 |
| `EX.Input.Mode` | 打印输入模式标签、各模式的持有者数、屏蔽句柄、当前 Agent |
| `EX.Input.History [N]` | P4 新增。打印最近 N 条边沿和结局，默认 16 条 |
| 面板 | `SFeelDebugPanel` 加“输入历史条”：最近 16 条边沿和结局 |
| 自动化 | `DebugInjectAttack`（`FeelCombatComponent.cpp:855-864`）改为 `InjectInputForAction`。注入在下一次输入求值时生效 |

- 三个命令用 `FAutoConsoleCommandWithWorldAndArgs`。项目已有 21 处用它。
- 控制台命令没有玩家上下文。默认作用于玩家 0，可带第二个参数指定玩家索引。
- 日志分类 `LogEXInput`，前缀 `[EXInput]`。

### 4.10 错误处理

沿用决策记录 D-07“不允许静默失败”：

1. 找不到 `UEXInputSubsystem`、配置资产、IA、IMC：每次注册时打一条 `Warning`，写明对象名。
2. 每次被拒绝的按下都打 `Display` 日志，写明当前逻辑帧和各窗口位。现有 `:341-349` 的格式保留。
3. `Unblock` 收到无效句柄：打 `Warning`，不崩溃。

## 5. 分阶段实施

### 5.0 通用约定

1. **顺序**。P0 → P1 → P2 → P3 → P4 → P5。每个阶段验收通过后再做下一个。归属（P2）和缓冲（P4）不在同一个阶段改。这条告诫来自 v2 §8.7，仍然有效。
2. **备份**。项目没有 git。每个阶段动手前，把“修改”表里的每个文件复制到 `EX/Saved/Backup/InputV3/<阶段号>/`，保持相对路径。`.uasset` 同样处理。cmd 示例：

```bat
cd /d D:\ZcodeUEProject\EX
xcopy Source\EX\Feel\Core\FeelCombatComponent.cpp Saved\Backup\InputV3\P4\Source\EX\Feel\Core\ /Y
```

3. **编译**。由你执行。每个阶段的“步骤”末尾都是“编译，开 PIE，跑验收”。
4. **回滚**。把备份复制回去，重新编译。P2 另有一个不用重编译的回退开关，见 §5.3。
5. **记录**。每个阶段完成后在 `EX/CHANGELOG.md` 记一条：阶段号、改动的文件、验收结果。
6. **不允许静默失败**。依据 `FEEL_LAB_决策记录_v1.md` 的 D-07。新增代码的每个失败分支都打日志。
7. **工作量**。下表是单人的估计，含验收，不含返工。

| 阶段 | 内容 | 估计 |
|---|---|---|
| P0 | 验证现状 | 0.5 天 |
| P1 | 时间轴 | 1 天 |
| P2 | 归属与分发 | 2 天 |
| P3 | 输入模式 | 1.5 天 |
| P4 | 缓冲与分段判定（原：相位门控缓冲） | 3 天 |
| P5 | 并入其余角色 | 2 天 |
| 合计 | | 10 天 |

### 5.1 P0 验证现状

**目标**：拿到现有输入链路的 PIE 事实。后面各阶段用这些事实做回归基线。本阶段不改任何代码和资产。

**前置**：无。

**步骤**：

1. 跑交接文档 §7 的 9 行清单（`交接_输入架构与帧数据_2026-12-05.md:150-162`）。逐行记录实际日志。
2. 绑定时机。开局后立刻按左键，连续 10 次，记录出招次数。在日志里找 `[FeelInput] 已绑定 PC_` 这一行，记它出现的时刻。
3. 帧率对缓冲的影响。控制台输入 `t.MaxFPS 60`。打中木桩触发顿帧，在顿帧期间按左键，记录是否兑现。再输入 `t.MaxFPS 120` 重复一次。看日志里是否出现 `缓冲在窗口打开前已过期`。
4. 蓝图 `AddMovementInput` 节点。打开 `SandboxCharacter_CMC` 和它的父蓝图链。找全部 `AddMovementInput` 节点，记录 `bForce` 是否勾选。
5. 多窗口。开 2 个 PIE 窗口。在第 2 个窗口出招并移动，记录移动是否被锁。
6. 取消窗口外的按键。招式前摇按左键，记录 `输入被拒绝` 日志的全文。
7. 位移锁开关。`Feel.CodeMoveLock 0` 和 `1` 各跑一次攻击，对比 `位移汇总` 日志。

**验收**：

1. 7 项都有记录。结果写回交接文档 §3，把对应条目从“未验证”移到“已验证”。
2. 任一项与交接文档 §4 的结论矛盾时停下。先修正本文对应的章节，再进 P1。

**回滚**：无改动。

### 5.2 P1 时间轴

**目标**：建立 `Source/EX/Input/` 和时间轴。子系统在本阶段只观察：记录全部动作，不分发。不改任何现有行为。

**前置**：P0 完成。

**新增**：

| 文件 | 内容 |
|---|---|
| `Input/EXInputTags.h/.cpp` | §4.1 的 17 个原生标签 |
| `Input/EXInputTypes.h` | `EEXInputOutcome`、`FEXInputRecord`、`FEXInputEvent`、两个句柄结构、`FEXInputListener` |
| `Input/EXInputTrace.h/.cpp` | `FEXInputTrace` |
| `Input/EXInputSubsystem.h/.cpp` | `PlayerControllerChanged`、`Deinitialize`、`BindToController`、`UnbindFromController`、`RebuildActionSet`、4 个事件处理函数、`GetTrace`、`GetValue`、`SetInputOutcome` |

**修改**：无。`EX.Build.cs` 和两个 ini 都不动。

**实现细节**：

1. `FEXInputTrace` 用定长数组 `FEXInputRecord Records[256]` 和 `uint64 NextSeq = 1`。`Push` 的下标是 `NextSeq & 255`。
2. `RebuildActionSet()` 对同一个 IA 的 4 种事件各绑一次。4 个回调函数的签名相同，参数是 `const FInputActionInstance&`。
3. 本阶段没有 Agent。`InputTag` 一律为空。控制台打印 IA 的名字。
4. 控制台命令 `EX.Input.Trace [N]`：打印最近 N 条记录，默认 10 条。每条一行的格式：`Seq  InputTag 或 IA 名  相位  引擎帧  墙钟  按住秒数  结局`。
5. 控制台命令 `EX.Input.DumpMappings`：打印 `GetAppliedInputContextData()` 里每个 IMC 的名字，以及它每条映射的 IA 名和按键。
6. 两条命令都用 `FAutoConsoleCommandWithWorldAndArgs`。玩家取 `World->GetFirstPlayerController()->GetLocalPlayer()`。这是控制台命令的默认玩家，不是游戏逻辑。
7. 绑定完成时打一条 `Display`：`[EXInput] 已绑定输入：PC=%s 动作=%d`。

**验收**：

| 编号 | 操作 | 期望 |
|---|---|---|
| A1-1 | 按 1 次左键 | `EX.Input.Trace` 有 1 条 `Started`（`IA_Feel_Light`），随后 1 条 `Completed` |
| A1-2 | 按 W，保持 1 秒，松开 | 1 条 `Started`（`IA_Move`）。按住期间没有新记录。松开后 1 条 `Completed` |
| A1-3 | 按 1 次 Shift | 1 条 `IA_Sprint` 的 `Started`，1 条 `IA_Feel_Dodge` 的 `Started`。两个 IA 来自不同的 IMC |
| A1-4 | 看任意 10 条记录 | `HeldSeconds` 非负。`Frame` 单调不减。`Seq` 从 1 起连续 |
| A1-5 | 出招、闪避、移动 | 日志与 P0 基线逐条一致 |
| A1-6 | 全程 | 日志里没有 `LogEXInput` 的 `Warning` 或 `Error` |

**回滚**：删除 `Source/EX/Input/`，重新编译。

### 5.3 P2 归属与分发

**目标**：把“加 IMC、绑动作”从 `UFeelInputRouter` 移到子系统加 Agent。删除轮询绑定。沙盒角色用第一份 `UEXInputConfig`。达成 G1、G2、G3、G6 中与沙盒角色有关的部分。

**前置**：P1 验收通过。

**新增**：

| 文件或资产 | 内容 |
|---|---|
| `Input/EXInputConfig.h/.cpp` | §4.2 |
| `Input/EXInputAgentComponent.h/.cpp` | §4.5 |
| `/Game/Input/IA_Feel_Light`、`IA_Feel_Heavy`、`IA_Feel_Dodge` | InputAction。Value Type = Boolean（`UInputAction` 的默认值，`InputAction.h:116`）。无触发器，无修饰器 |
| `/Game/Input/IMC_Feel` | 键位见下表 |
| `/Game/Input/IC_Sandbox` | `UEXInputConfig`。内容见下表 |

资产规格：

| 资产 | 内容 |
|---|---|
| `IA_Feel_Dodge` | `bConsumeInput = false`。它与 `IA_Sprint` 共用 Shift。现状见 `FeelInputRouter.cpp:85`、`:108` |
| `IMC_Feel` | `IA_Feel_Light` ← LeftMouseButton、Gamepad_FaceButton_Bottom。`IA_Feel_Heavy` ← RightMouseButton、Gamepad_FaceButton_Right。`IA_Feel_Dodge` ← LeftShift、Gamepad_FaceButton_Left。与 `FeelInputRouter.cpp:103-115` 相同 |
| `IC_Sandbox` 的 Actions | Light → `IA_Feel_Light`。Heavy → `IA_Feel_Heavy`。Dodge → `IA_Feel_Dodge`。Move → `IA_Move`。MoveWorld → `IA_Move_WorldSpace`。Look → `IA_Look`。Look → `IA_Look_Gamepad`。Jump → `IA_Jump`。Sprint → `IA_Sprint`。Crouch → `IA_Crouch`。Aim → `IA_Aim`。Strafe → `IA_Strafe`。Walk → `IA_Walk` |
| `IC_Sandbox` 的 MappingContexts | `IMC_Sandbox`，优先级 0。`IMC_Feel`，优先级 90（同 `FeelInputRouter.cpp:26`） |

说明：Actions 表共 13 行。`IA_NextPawn`、`IA_NextVisualOverride`、`IA_TeleportToTarget` 是 `PC_Sandbox` 的调试动作，不进 Actions 表，但会进时间轴。

**修改**：

| 文件 | 改动 |
|---|---|
| `EXSandboxCharacter.h/.cpp` | 构造函数创建 `UEXInputAgentComponent`（`TEXT("InputAgent")`）。`DefaultInputConfig = /Game/Input/IC_Sandbox.IC_Sandbox` |
| `Feel/Core/FeelCombatComponent.h:309` | `InputRouter` 换成 `InputAgent` |
| `Feel/Core/FeelCombatComponent.cpp:102-130` | `BeginPlay` 改为向 Agent 调 `AddListener`。不再调 `UFeelInputRouter::FindOrCreateForPawn` |
| `Feel/Core/FeelCombatComponent.cpp:243` | 新增 `OnInputEvent(const FEXInputEvent&)`，即 §4.6.1 的适配层。它调现有的 `OnInputIntent`。判定逻辑本阶段不改 |
| `Feel/Core/FeelCombatComponent.cpp:433-490` | `ResolveWorldMoveDir`、`ResolveRawMoveInput` 按 `Feel.Input.Source` 选数据源：1 读 `UEXInputSubsystem::GetValue`，0 读路由器 |
| `Feel/Core/FeelCombatComponent.cpp:855-864` | `DebugInjectAttack` 改用 `InjectInputForAction` |
| `Game/GameHelperStatics.h:37`、`.cpp:50-66` | 删除 `GetMoveInputScale` |
| `/Game/Blueprints/SandboxCharacter_CMC` | 删除事件图表里的 `AddMappingContext(IMC_Sandbox)` 节点。`IC_Sandbox` 已包含这个 IMC，不删会加两次 |

**实现细节**：

1. 子系统补全 `RegisterAgent`、`UnregisterAgent`、两个 `Get`。事件处理函数用 `ActiveAgent->FindTagForAction` 填 `InputTag`。
2. 回退开关。控制台变量 `Feel.Input.Source`：0 = 旧路径（`FindOrCreateForPawn`），1 = 新路径。默认 1。`UFeelCombatComponent::BeginPlay` 按它选订阅对象。
3. `Feel.Input.Source = 0` 时 `InputAgent` 可能为空。所有读 `InputAgent` 的地方先判空。
4. `DebugInjectAttack` 的步骤：
   1. 取 `InputAgent->FindActionForTag(EX.Input.Light)`。
   2. 构造值 `FInputActionValue(true)`。
   3. 修饰器数组和触发器数组传空。
   4. 调 `EnhancedInputSubsystem->InjectInputForAction(Action, Value, Modifiers, Triggers)`。
5. `EX.Input.DumpMappings` 扩展：先打印 `ActiveAgent` 的每个 `UEXInputConfig` 的两张表，再打印 IMC 映射。同一个键映射到两个以上 IA 时单独列出。
6. 删除过渡补挂（交接待办 2，`FeelProbeSubsystem.cpp:75-82`）。它可以与本阶段一起做，也可以单独做。删除前先确认：AI 被击中时的受击逻辑不依赖 AI 身上的 `UFeelCombatComponent`。不确定时不删。新的 `BeginPlay` 不再创建路由器，所以 AI 即使带战斗组件也没有输入对象。
7. 本阶段不删 `FeelInputRouter.h/.cpp`。回退开关需要它。

**步骤**：

1. 备份“修改”表里的 7 个文件和 `SandboxCharacter_CMC.uasset`。
2. 写 `UEXInputConfig`、`UEXInputAgentComponent`。补全子系统。
3. 编译。本步只求通过。
4. 在编辑器里建 3 个 IA、1 个 IMC、1 个 InputConfig。
5. 改 `AEXSandboxCharacter`、`UFeelCombatComponent`、`UGameHelperStatics`。
6. 改 `SandboxCharacter_CMC` 蓝图。保存。
7. 编译。开 PIE。跑验收第 1–7 项。
8. 收尾。删除 `FeelInputRouter.h/.cpp`。删除 `Feel.Input.Source` 和回退分支。编译。重跑验收第 1–4 项和第 8 项。

**验收**：

| 编号 | 操作 | 期望 |
|---|---|---|
| A2-1 | 开局立刻按左键，重复 10 次 | 10 次都出招。`[EXInput] 已绑定输入` 出现在第 1 次出招之前 |
| A2-2 | `EX.Input.DumpMappings` | 列出 `IC_Sandbox` 的 13 行动作表、2 个 IMC、每个 IMC 的键位。Shift 被列为一键多动作 |
| A2-3 | 按 1 次左键，`EX.Input.Trace 20` | `IA_Feel_Light` 记录的 InputTag 是 `EX.Input.Light` |
| A2-4 | 出招、闪避取消、移动取消、Combo 连按 | 日志与 P0 基线逐条一致 |
| A2-5 | `Feel.Input.Source 0`，重启 PIE | 走旧路径。行为与基线一致。只在收尾前做 |
| A2-6 | 2 个 PIE 窗口 | 两个窗口都能出招和移动，互不影响 |
| A2-7 | PIE 里的 AI Pawn | 没有 `UFeelInputRouter`，没有 `UEXInputAgentComponent` |
| A2-8 | 代码检查 | `FeelInputRouter` 这个类已不存在。`Source` 下调用 `AddMappingContext` 的只剩 `EXInputSubsystem.cpp` 和 4 个控制器类。后者在 P5 处理 |
| A2-9 | 资产检查 | `/Game/Input` 下有 3 个 `IA_Feel_*`、1 个 `IMC_Feel`、1 个 `IC_Sandbox` |

**回滚**：收尾前，`Feel.Input.Source 0`。收尾后，从备份恢复。

### 5.4 P3 输入模式

**目标**：接入 UE 5.8 原生输入模式。菜单、过场、死亡可以整类屏蔽输入。阻塞句柄取代 `bInputBlocked` 单布尔值。

**前置**：P2 收尾完成。

**新增**：

| 项 | 内容 |
|---|---|
| `UEXInputSubsystem` 的接口 | `PushInputMode`、`PopInputMode`、`BlockAll`、`UnblockAll`、`BlockMove`、`UnblockMove` |
| `UEXInputSubsystem` 的成员 | `ModeOwners`、`BlockAllOwners`、`NextHandleId`、基线句柄 |
| `UEXInputSubsystem` 的私有函数 | `SyncGameplayTag()` |
| 控制台命令 `EX.Input.Mode` | 不带参数：打印输入模式标签、每个标签的持有者数、全局屏蔽计数、当前 Agent。`Push <标签名>`：压入一个测试模式，打印句柄。`Pop <句柄>`：释放 |

**修改**：

| 对象 | 改动 |
|---|---|
| `/Game/Input/IMC_Sandbox`、`IMC_Feel` | `InputModeFilterOptions = UseCustomQuery`。`InputModeQueryOverride` = 任意标签匹配 `EX.InputMode.Gameplay` |
| `Source/EX/UI/EXActiveWidget.h/.cpp` | 覆写 `NativeOnActivated` 和 `NativeOnDeactivated`（`CommonActivatableWidget.h:169`、`:174`）。控件的输入模式是 `Menu` 时，激活时 `PushInputMode(EX.InputMode.Menu)` 并保存句柄，停用时 `PopInputMode` |

**实现细节**：

1. `ModeOwners` 是 `TMap<FGameplayTag, int32>`。`BlockAllOwners` 是 `TArray<FEXInputBlockHandle>`。句柄 Id 由 `NextHandleId` 分配，从 1 起。
2. `SyncGameplayTag()`：先比较 `EnhancedInputSubsystem->GetInputMode().HasTag(Gameplay)` 和“应该有”。两者不同才调引擎函数。这样不会重复加标签。
3. `UEXActiveWidget` 只处理 `EEXWidgetInputMode::Menu`（`EXActiveWidget.h:17-23`）。`GameAndMenu` 对应 `ECommonInputMode::All`，游戏输入照常，所以不压模式。
4. `BlockMove`、`UnblockMove` 作用于 `PC->SetIgnoreMoveInput`。本阶段只提供接口，没有调用者。P6 再接。
5. `ControlMappingsRebuiltDelegate` 的回调里打一条 `Verbose` 日志，带引擎帧号。用它确认重建发生的时机（§4.4.3 第 6 条）。

**步骤**：

1. 备份 `EXActiveWidget.h/.cpp` 和 2 个 IMC。
2. 写子系统的接口和成员。
3. 改 2 个 IMC 资产。
4. 改 `UEXActiveWidget`。
5. 编译。开 PIE。跑验收。

**验收**：

| 编号 | 操作 | 期望 |
|---|---|---|
| A3-1 | 启动后 `EX.Input.Mode` | 输入模式含 `EX.InputMode.Gameplay`。持有者数是 1 |
| A3-2 | `EX.Input.Mode Push EX.InputMode.Menu` | 左键和 WASD 不再驱动角色。`EX.Input.Trace` 没有新记录。`Pop` 之后恢复 |
| A3-3 | 打开一个输入模式为 `Menu` 的 EX 控件，再关闭 | 打开期间角色不动。关闭后恢复 |
| A3-4 | 打开一个输入模式为 `GameAndMenu` 的 EX 控件 | 角色仍能移动。与现状一致 |
| A3-5 | 连续 `Push` 两次 Menu，`Pop` 一次 | 仍屏蔽。再 `Pop` 一次才恢复 |
| A3-6 | 日志 | 没有 `LogEnhancedInput` 关于输入模式过滤被关闭的警告 |

`BlockAll` 和 `BlockMove` 在本阶段没有调用者。它们的验收放在 P6，或写进自动化测试。

**回滚**：把 2 个 IMC 的 `InputModeFilterOptions` 改回 `UseProjectDefaultQuery`。从备份恢复 `EXActiveWidget.h/.cpp`。

### 5.5 P4 缓冲与分段判定

> **状态（2026-12-06 拆除 Buffer 窗口后）：代码完成并编译通过（Result: Succeeded）；8 组 PIE 复验通过，A4-6（帧率对照）仍未验证。**
> 拆除内容：`EFeelWindowKind::Buffer`、`FFeelMoveTiming::BufferWindows`、`FCombatWindowState::bBufferOpen`、`WindowEvaluator` 的 Buffer 参数、
> `UFeelCombatComponent::IsBufferOpenFor`、编辑器命令 `Combat.SetBufferWindow`，以及 EXEditor 的 `FeelP4AutoSetup` 启动钩子。
> 资产：两个蒙太奇上的 `FeelWindow(Buffer)` 通知已清除（拆除前扫描 4097 个 `.uasset`，含 `FeelWindow` 的 0 个）。
> 保留：顿帧缓冲、`InputTags`、守恒式与结局回写、`RedeemAtMoveEnd()`。
> 复验证据与已知限制见 `Docs/交接_输入架构_P4完成_2026-12-06.md`。

**目标**：缓冲年龄改用逻辑帧。单槽缓冲换成边沿队列。招式表支持 `InputTags`。达成 G4、G7。（G5 已作废，见 §1.2）

**前置**：P3 验收通过。

**新增**：

| 项 | 内容 |
|---|---|
| `FFeelPendingEdge`（放在 `FeelInputTypes.h`） | §4.6.1 |
| `UFeelCombatComponent` 的 `ExecutedCount` 和它的 getter | §4.6.4 |
| 控制台命令 `EX.Input.History [N]` | 打印最近 N 条边沿和结局，默认 16 条。面板的“输入历史条”读同一份数据 |

**修改**：

| 文件 | 改动 |
|---|---|
| `Feel/Data/FeelTableRows.h` | `FCombatMoveRow::InputTags` |
| `Feel/Input/FeelInputTypes.h` | `FFeelInputIntent` 加 `Seq`。新增 `FFeelPendingEdge`。删除 `FFeelInputBuffer`、`EFeelInputResult` |
| `Feel/Core/FeelCombatComponent.h` | `HandledInputTags`、`PendingEdges`、`ExecutedCount`。`OnInputIntent`、`BufferIntent`、`FlushBufferedIntent`、`PurgeExpiredIntents` 四个声明换成 `OnInputEvent`、`BufferEdge`、`Redeem`、`RedeemAtMoveEnd`、`PurgeExpiredEdges`、`IsBufferable` |
| `Feel/Core/FeelCombatComponent.cpp` | 分类（`:243-350`）。兑现（`:1546-1579`、`:1826`、`:1439-1473`）。过期（`:1672`、`:1164`、`:590-593`、`:631-636`）。`ResolveEntryTag`（`:935-951`）。`ResolveCancelTarget`（`:953-1028`） |
| `/Game/Feel/Data/DT_CombatMoves` | 各行填 `InputTags` |
| `Feel/Debug/SFeelDebugPanel.cpp:681` | 标签改为“缓冲保留上限(逻辑帧)”。加输入历史条 |
| `Feel/Core/FeelTuningSubsystem.h:45` 的注释 | 语义改为逻辑帧。默认值 20 不变 |

**步骤**：

1. 备份“修改”表里的代码文件和 `DT_CombatMoves.uasset`、两个蒙太奇。
2. 加 `FCombatMoveRow::InputTags`。本步不填任何行。
3. 改战斗组件：适配层、分类（§4.6.2 的 5 行）、兑现、过期、计数。
4. 编译。开 PIE。跑验收第 1 项和第 8 项。
5. `DT_CombatMoves`：给 `Attack.Light.01`、`Attack.Light.02` 填 `EX.Input.Light`。重攻击的行填 `EX.Input.Heavy`。
6. 跑验收第 2–5 项、第 7 项、第 9–10 项。
7. 改面板标签。加输入历史条。

**验收**：

| 编号 | 操作 | 期望 |
|---|---|---|
| A4-1 | `Attack.Heavy` 第 5 帧（前摇）按左键 | `输入被拒绝`。与 P0 基线一致。⚠️ 本轮未重跑 |
| A4-2 | `Attack.Light` 连段段第一帧（第 11 帧）按左键 | 同帧立即出 `Attack.Light.02`，A1=0 帧 |
| A4-3 | `Attack.Light` 第 8 帧（连段段前一帧）按左键 | `输入被拒绝`。**拆除 Buffer 窗口后的行为变化点**：原设计会缓冲到第 11 帧兑现 |
| A4-4 | 第 10 帧强制顿帧 + 顿帧开始按左键 | `意图已缓冲（顿帧）` → 顿帧结束 → 第 11 帧兑现 |
| A4-5 | `Attack.Light` 第 28 帧（后摇）按左键 | `输入被拒绝`，招式结束，无兑现 |
| A4-6 | `t.MaxFPS 30` 和 `t.MaxFPS 120` 各跑一次 A4-2 | 结果相同 |
| A4-7 | `maxbuffer 2` + `7 ForceHitstop 6` + `hitstop EX.Input.Light` | `缓冲过期（缓冲于第 7 逻辑帧，现在第 11 帧：窗口打开前已超过缓冲上限）`，守恒 `2 = 1+0+1+0`。⚠️ 帧号不能取 6（判定帧起点）：自动顿帧会抢先 `return`，`FireA4ForcedHitstop` 不执行 |
| A4-8 | `maxbuffer 60` + `start EX.Input.Heavy` + `36 ForceHitstop 6` + `hitstop EX.Input.Light` | `招式结束兑现：直接起 Attack.Light（优先级 40，不回站架）`，守恒 `2 = 2+0+0+0`。⚠️ `Attack.Heavy` **有** `FeelSegment`（11 Active、23–33 Combo、34 纯 Recovery）：在帧 10 顿帧按下会在帧 23 被 `Redeem` 拒绝，走不到本兑现点；必须帧 ≥ 34 按下 |
| A4-9 | 真按键注入 `EX.Input.Heavy` | 出招 `Attack.Heavy` |
| A4-10 | 每个场景结束后 `Feel.DumpMove` | 守恒式成立。`EX.Input.History` 里每条按下都有结局 |
| A4-11 | ~~Buffer 窗口延伸到招式末尾~~ | **已作废**：窗口已拆除，无此场景 |

**回滚**：从备份恢复代码和 `DT_CombatMoves.uasset`。拆除前的备份在 `EX/Saved/Backup/InputV3/P4b/`。

### 5.6 P5 并入其余角色与控制器

> **状态（2026-12-06）：代码完成，编译通过（Result: Succeeded）；验收部分通过。**
> 4 个角色类、4 个控制器类已迁到统一输入层（`InputAgent` + `FindActionForTag`）；6 个标签、4 份 `IC_*` 资产、8 个蓝图已落地。
> 运行时已确认 `BP_CombatCharacter` / `BP_PlatformingCharacter` / `BP_SideScrollingCharacter` 的 Agent 注册成功；
> **A5-1 只验到注册**：`[FeelLab] UseWalkerPawn=False` 下 `Pawn 覆盖配置：Enable=0`、`已注册 Agent：BP_ThirdPersonCharacter_C_0（配置 1 份，新增 IMC 2 个）`，无 `缺少 EnhancedInputComponent 或 InputAgent`。
> **WASD/鼠标/空格的行为未验**——`SetupPlayerInputComponent` 里 `FindActionForTag` 失败是静默跳过，注册成功推不出按键可用。
> 注：换 World Settings 的 `BP_ThirdPersonGameMode` **无效**（它本来就填着，且继承 `AEXGameMode`，`FeelPawnOverride` 照样生效）；唯一开关是 `[FeelLab] UseWalkerPawn=False`，验完已改回 `True` 并复验沙盒正常。
> 仍缺：A5-5 的 DumpMappings、A5-6、A5-9 警告核对。
> 遗留：`BP_SandboxCharacter_CMC` 的 `EXInputAgentComponent` 失效子对象需用 `+ActiveClassRedirects` 修（C++ 组件无法在蓝图删除），**尚未实施**。
> 与本文的三处偏离见 `Docs/交接_输入架构_P5_2026-12-06.md` §4：Variant IMC 不需要逐资产改查询（项目级 query 已覆盖）；
> `IC_SideScrolling` 本来就没有 Look；`bForceTouchControls` 已删（触摸控件生成保留）。
> 遗留：`BP_SandboxCharacter_CMC` 里 P2 改名留下的失效组件 `EXInputAgentComponent` 需在蓝图里删除。

**目标**：`AEXCharacter`、3 个 Variant 角色、4 个控制器类改用输入层。删除各自的 IA 属性、绑定里的 IA 取值、IMC 列表。至此 G1 全部达成。

**前置**：P4 验收通过。

**新增**：

| 文件或资产 | 内容 |
|---|---|
| `Input/EXInputTags.h/.cpp` | 追加 6 个标签：`EX.Input.ComboAttack`、`EX.Input.ChargedAttack`、`EX.Input.ToggleCamera`、`EX.Input.Dash`、`EX.Input.Interact`、`EX.Input.Drop` |
| `/Game/Input/IC_Character` | `AEXCharacter` 用。Actions：Move → `/Game/Input/Actions/IA_Move`。Look → `/Game/Input/Actions/IA_Look`。Look → `/Game/Input/Actions/IA_MouseLook`。Jump → `/Game/Input/Actions/IA_Jump` |
| `/Game/Variant_Combat/Input/IC_Combat` | Actions：Move、Look、Jump 取 `BP_CombatCharacter` 现在填的 IA。ComboAttack → `IA_ComboAttack`。ChargedAttack → `IA_ChargedAttack`。ToggleCamera → `IA_ToggleCameraSide` |
| `/Game/Variant_Platforming/Input/IC_Platforming` | Actions：Move、Look、Jump。Dash → `IA_Dash` |
| `/Game/Variant_SideScrolling/Input/IC_SideScrolling` | Actions：Move、Look、Jump。Interact → `IA_Interact`。Drop → `IA_Drop` |

每个 `IC_*` 的 MappingContexts 填对应蓝图控制器里 `DefaultMappingContexts` 现有的 IMC。例：`IC_Combat` 填 `IMC_Combat`。原来在 `MobileExcludedMappingContexts` 里的 IMC，在 `IC_*` 里勾 `bExcludeOnTouch`。

**修改**：

| 类 | 删除 | 改成 |
|---|---|---|
| `AEXCharacter` | 4 个 `UInputAction*` 属性（`EXCharacter.h:38-50`）。`SetupPlayerInputComponent` 里直接读属性的部分（`EXCharacter.cpp:53-67`） | 构造函数创建 `InputAgent`。`SetupPlayerInputComponent` 按下面的写法 |
| `ACombatCharacter` | 7 个 `UInputAction*` 属性（`CombatCharacter.h:50-74`）。`CombatCharacter.cpp:532` 起的 IA 取值 | 同上 |
| `APlatformingCharacter` | 属性（`PlatformingCharacter.h:42-58`）。`PlatformingCharacter.cpp:328` 起的 IA 取值 | 同上 |
| `ASideScrollingCharacter` | 属性（`SideScrollingCharacter.h:29-41`）。`SideScrollingCharacter.cpp:70` 起的 IA 取值 | 同上 |
| `AEXPlayerController` | `DefaultMappingContexts`、`MobileExcludedMappingContexts`、`bForceTouchControls`。`SetupInputComponent` 的两个循环（`EXPlayerController.cpp:33` 起） | 不再覆写 `SetupInputComponent` |
| `ACombatPlayerController`、`APlatformingPlayerController`、`ASideScrollingPlayerController` | `SetupInputComponent`（各 `.cpp:21-45`） | 不再覆写 |
| 8 个蓝图子类 | 对已删属性的引用 | 逐个打开，编译，保存 |

8 个蓝图子类：`BP_ThirdPersonCharacter`、`BP_ThirdPersonPlayerController`、`BP_CombatCharacter`、`BP_CombatPlayerController`、`BP_PlatformingCharacter`、`BP_PlatformingPlayerController`、`BP_SideScrollingCharacter`、`BP_SideScrollingPlayerController`。

`SetupPlayerInputComponent` 的写法，以 `AEXCharacter` 为例：

```cpp
void AEXCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
    UEnhancedInputComponent* IC = Cast<UEnhancedInputComponent>(PlayerInputComponent);
    if (!IC || !InputAgent)
    {
        UE_LOG(LogEXInput, Warning, TEXT("[EXInput] %s 缺少 EnhancedInputComponent 或 InputAgent"), *GetName());
        return;
    }

    InputAgent->TryRegisterNow();   // 第二锚点。已注册时不做任何事

    if (const UInputAction* Jump = InputAgent->FindActionForTag(TAG_EX_INPUT_JUMP))
    {
        IC->BindAction(Jump, ETriggerEvent::Started,   this, &ACharacter::Jump);
        IC->BindAction(Jump, ETriggerEvent::Completed, this, &ACharacter::StopJumping);
    }
    if (const UInputAction* Move = InputAgent->FindActionForTag(TAG_EX_INPUT_MOVE))
    {
        IC->BindAction(Move, ETriggerEvent::Triggered, this, &AEXCharacter::Move);
    }

    // Look 有两个 IA：鼠标和手柄。同标签的 IA 都要绑
    TArray<const UInputAction*> LookActions;
    InputAgent->FindAllActionsForTag(TAG_EX_INPUT_LOOK, LookActions);
    for (const UInputAction* Look : LookActions)
    {
        IC->BindAction(Look, ETriggerEvent::Triggered, this, &AEXCharacter::Look);
    }
}
```

**实现细节**：

1. 4 个角色类保留原有的回调函数，例如 `Move`、`Look`、`DoJumpStart`、`DoJumpEnd`。只改“IA 从哪里来”。
2. `AEXPlayerController::ShouldUseTouchControls()`（`EXPlayerController.cpp:63-66`）的判断移到子系统的 `RegisterAgent`。判断用 `SVirtualJoystick::ShouldDisplayTouchInterface()`，与现在相同。
3. `ACombatCharacter` 的 `NotifyControllerChanged` 覆写不动。
4. 3 个 Variant 的 IMC 资产设输入模式查询，做法同 P3。
5. `SandboxCharacter_Mover` 系列蓝图不在本阶段范围。`Config/DefaultEngine.ini` 的 `[FeelLab]` 指定的玩家 Pawn 是 `SandboxCharacter_CMC`。

**步骤**：

1. 备份 8 个源文件和 8 个蓝图。
2. `EXInputTags` 追加 6 个标签。编译。
3. 打开 4 个角色蓝图和 4 个控制器蓝图。抄下每个蓝图现在填的 IA 和 IMC 清单。
4. 按本节“新增”表建 4 个 InputConfig。
5. 改 `AEXCharacter`。编译。开 PIE，跑 A5-1。
6. 逐个改 3 个 Variant 角色。每改一个，编译，PIE 跑对应的一行验收。
7. 改 4 个控制器类。编译。
8. 打开 8 个蓝图子类。编译，保存。
9. 改 3 个 Variant 的 IMC 资产。
10. 跑全部验收。

**验收**：

| 编号 | 对象 | 操作与期望 |
|---|---|---|
| A5-1 | `AEXCharacter` | WASD、鼠标、空格。行为与改动前一致 |
| A5-2 | Combat | 移动、视角、连招、蓄力攻击（按下和松开）、切换镜头。行为一致 |
| A5-3 | Platforming | 移动、视角、跳跃（按下和松开）、Dash。行为一致 |
| A5-4 | SideScrolling | 跳跃、交互、移动、Drop（按下和松开）。行为一致 |
| A5-5 | 4 个控制器类 | 启动后 `EX.Input.Mode` 显示 `EX.InputMode.Gameplay`。`EX.Input.DumpMappings` 里每个 IMC 只出现 1 次 |
| A5-6 | 触摸输入 | 勾了 `bExcludeOnTouch` 的 IMC 不被加入 |
| A5-7 | 代码检查 | 全项目搜索 `AddMappingContext`：`Source` 下只在 `EXInputSubsystem.cpp` 出现。搜索 `NewObject<UInputAction>` 和 `NewObject<UInputMappingContext>`：0 处 |
| A5-8 | 沙盒角色回归 | 重跑 A2-1 到 A2-4、A4-2、A4-5。结果不变 |
| A5-9 | 日志 | 8 个蓝图子类编译后没有警告。PIE 日志没有 `LogEXInput` 的 `Warning` |

**回滚**：从备份恢复。

### 5.7 P6 可选

| 项 | 内容 | 前置 |
|---|---|---|
| `BlockMove` 接入 | 取代 `ApplyMovementInputLock` 里的 `ConsumeMovementInputVector()`（`FeelCombatComponent.cpp:408-431`） | P0 第 4 步确认没有勾选 `bForce` |
| 按键重绑定 | 用引擎的 `UEnhancedInputUserSettings`。它的接口没有核实，动手前先查 | P5 |
| 设备切换提示 | 订阅 `UCommonInputSubsystem::OnInputMethodChangedNative` | 无 |
| 锁定 | `EX.Input.LockOn` 进 `HandledInputTags`。表行填 `InputTags` | P4 |
| 输入桥到 GAS | 新增一个 Agent 监听者，把 `InputTag` 交给技能系统。输入层不改 | 计划书阶段 G |
| 联网 | 子系统只在本地玩家上存在。专用服务器上 `Get(PC)` 返回空，Agent 不注册 | 计划书阶段 H |

## 6. 风险登记

| 编号 | 风险 | 对策 | 验收 |
|---|---|---|---|
| R1 | 订阅 `OnMappingContextAdded` 之前已经有 IMC 被加入，动作集合漏绑 | `BindToController` 末尾调 `RebuildActionSet()`。它以 `GetAppliedInputContextData()` 的当前内容为准 | A2-2 |
| R2 | 蓝图或其他插件自己调 `AddMappingContext`，不经过子系统 | 子系统对所有已加入的 IMC 一视同仁地观察。P5 清理已知的蓝图节点 | A5-7 |
| R3 | 同一个键映射到两个 IA。Shift 同时是冲刺和闪避 | 闪避 IA 设 `bConsumeInput=false`（现状保留）。`EX.Input.DumpMappings` 列出一键多动作 | A1-3、A2-2 |
| R4 | 新代码用 `GetFirstPlayerController()`，多窗口下取错玩家 | 游戏逻辑不调用它。子系统用 `Cast<ULocalPlayer>(GetOuter())` 取自己的本地玩家。只有控制台命令用 `GetFirstPlayerController()`，并可带玩家索引 | A2-6、A5-1 |
| R5 | `ReceiveControllerChangedDelegate` 在服务器上也广播 | Agent 回调里判 `IsLocalPlayerController()`。`Get(PC)` 对非本地控制器返回空 | 联网阶段 |
| R6 | 招式结束后仍在缓冲的边沿没有 `CurrentFrame` 可用 | `RedeemAtMoveEnd` 用 `ActiveTiming.GetTotalFrames()` 计年龄。之后剩下的边沿全部记 Expired，与现状一致（现 `:1458-1463`） | A4-8（本轮已实测通过） |
| R7 | 删除蓝图 `AddMappingContext` 节点后，IMC 被加两次或零次 | 删节点和建 `IC_Sandbox` 在同一步做。`HasMappingContext` 防止重复加 | A2-2、A5-5 |
| R8 | IMC 的自定义输入模式查询配置错误 | 不靠推断。A3-1、A3-2 直接验证过滤是否生效 | A3-1、A3-2 |
| R9 | 模板蓝图引用了被删的 IA 属性 | 改代码前先全项目搜索属性名。有引用时保留属性并标 `Deprecated` | A5-9 |
| R10 | 改变组件 tick 的前置条件，位移锁失效 | P2 到 P5 不动 tick 前置条件（`FeelCombatComponent.cpp:1639-1649`）。位移锁只在 P6 改 | A2-4、A5-8 |
| R11 | ~~新增的 `Buffer` 通知让 `BuildMoveTiming` 的总帧数变化~~ **已作废** | Buffer 窗口已拆除，无此风险 | — |
| R12 | 输入模式切换那一帧的按键丢失 | 接受。菜单打开的那一帧不要求游戏输入有响应 | A3-3 |

## 7. 不照搬的部分

1. SteamInput 适配层。EX 没有这个需求。
2. 影之刃的 NBInput 独立框架。UE 5.8 的 `ULocalPlayerSubsystem` 加 `ReceiveControllerChangedDelegate` 已经覆盖它的职责。
3. 影之刃用裸时间戳的 `InputRecord`。EX 加序号和结局字段。
4. 影之刃把输入直接桥接到技能系统。EX 的仲裁留在 `UFeelCombatComponent`，直到计划书阶段 G。
5. 映射重建时清空输入状态。EX 不清时间轴。
6. Lyra 的做法只读对照。`UEXInputConfig` 与 `ULyraInputConfig` 同形，都是“标签对 IA”的表。EX 不用 GameFeatures 插件做输入注入，也不经过 `ULyraHeroComponent::InitializePlayerInput` 那样的扩展事件链。
7. v2 的 `GameplaySeconds` 时钟和 `UFeelInputActionData`。理由见 §3.5 第 3、7 条。

## 8. 待决事项

下表 4 项需要你确认。本文已为每项写了默认做法，不确认时按默认做法执行。

| 编号 | 事项 | 选项 | 默认做法 | 确认什么 |
|---|---|---|---|---|
| D1 | 缓冲兑现点 | A：取消窗口或 Combo 段开启、顿帧结束。B：A 再加“招式结束” | B（§4.6.3） | 是否保留“招式结束”这个兑现点。它改变招式末尾按下的结果：从“被拒绝”变成“直接起下一招” |
| D2 | 命名 | `EX` 前缀加 `Source/EX/Input/`。或沿用 v2 的 `Feel` 前缀 | `EX` | 是否同意 |
| D3 | 战斗组件处理的输入集合 | 组件属性 `HandledInputTags`。或从招式表 `InputTags` 自动收集 | 组件属性 | 是否同意 |
| D4 | ~~P4 铺 Buffer 窗口的范围~~ **已作废** | — | — | Buffer 窗口已于 2026-12-06 整套拆除，本项不再需要确认 |

## 附录 A. 引擎接口核实表

路径省略前缀 `D:/Epic/Games/UE_5.8/Engine/`。`EI/` 指 `Plugins/EnhancedInput/Source/EnhancedInput/Public/`。

| 编号 | 接口 | 位置 | 用在 |
|---|---|---|---|
| 1 | `ULocalPlayerSubsystem::PlayerControllerChanged(APlayerController*)` | `Source/Runtime/Engine/Public/Subsystems/LocalPlayerSubsystem.h` | §3.4、§4.4.1 |
| 2 | `ULocalPlayer::ReceivedPlayerController` | `Source/Runtime/Engine/Private/LocalPlayer.cpp:738` | §3.4 |
| 3 | `APlayerController::ReceivedPlayer`、`SetPlayer`、`InitInputSystem`、`SetupInputComponent` | `Source/Runtime/Engine/Private/PlayerController.cpp:942`、`:5346`、`:756-765`、`:2649` | §3.4、§4.4.1 |
| 4 | `APlayerController::PlayerInput`，公开成员 | `Source/Runtime/Engine/Classes/GameFramework/PlayerController.h:370` | §4.4.1 |
| 5 | `APawn::ReceiveControllerChangedDelegate`，动态多播 | `Source/Runtime/Engine/Classes/GameFramework/Pawn/Pawn.h:33`。广播在 `Source/Runtime/Engine/Private/Pawn.cpp:743` | §4.5 |
| 6 | `APawn::PossessedBy`、`UnPossessed`、`OnRep_Controller` | 同上 `Pawn.cpp:671`、`:713`、`:615` | §3.4 |
| 7 | `AController::SetIgnoreMoveInput`、`ResetIgnoreMoveInput`、`IsMoveInputIgnored` | `Source/Runtime/Engine/Private/Controller.cpp:175`、`:180`、`:185` | §4.4.4 |
| 8 | `APawn::Internal_AddMovementInput(FVector, bool bForce)` | `Pawn.cpp:859-864` | §4.4.4 |
| 9 | `UEnhancedInputLocalPlayerSubsystem::AddMappingContext(const UInputMappingContext*, int32, const FModifyContextOptions&)` | `EI/EnhancedInputSubsystems.h:37` | §4.5 |
| 10 | `ControlMappingsRebuiltDelegate`、`OnMappingContextAdded`、`OnMappingContextRemoved`，都是动态多播 | 同上 `:52-54`、`:61`、`:70`、`:79` | §4.4.1 |
| 11 | `AddTagToInputMode`、`RemoveTagFromInputMode`、`GetInputMode`、`RequestRebuildControlMappings` | `EI/EnhancedInputSubsystemInterface.h:309`、`:327`、`:282`、`:336` | §4.4.3 |
| 12 | `EInputMappingRebuildType`：`None`、`Rebuild`、`RebuildWithFlush` | 同上 `:35-43` | §4.4.3 |
| 13 | `InjectInputForAction(const UInputAction*, FInputActionValue, const TArray<UInputModifier*>&, const TArray<UInputTrigger*>&)` | 同上 `:153` | §4.9 |
| 14 | `UInputMappingContext::InputModeFilterOptions`、`InputModeQueryOverride`、`GetMappings()` | `EI/InputMappingContext.h` | §4.4.3 |
| 15 | `bEnableInputModeFiltering`，构造默认 true | `EI/EnhancedInputDeveloperSettings.h:140-163`。`Plugins/EnhancedInput/Source/EnhancedInput/Private/EnhancedInputDeveloperSettings.cpp:20` | §3.6 |
| 16 | `UEnhancedPlayerInput::GetAppliedInputContextData()` 是 **protected**（`:148` 的 `protected:` 之后）。公开替代：`GetEnhancedActionMappingsView()`，`:146`，返回 `TConstArrayView<const FEnhancedActionKeyMapping>`，重建后才刷新 | `EI/EnhancedPlayerInput.h:146`、`:148`、`:174`。`FAppliedInputContextData` 在 `:75` | §4.4.1、P1 实测 |
| 17 | `UEnhancedInputComponent::BindAction(const UInputAction*, ETriggerEvent, UserClass*, Func)`、`RemoveBindingByHandle`、`FInputBindingHandle::GetHandle()` | `EI/EnhancedInputComponent.h` | §4.4.1、§5.6 |
| 18 | `ETriggerEvent` | `EI/InputTriggers.h:34` | §4.3 |
| 19 | `FInputActionInstance::GetElapsedTime()`、`GetSourceAction()` | `EI/InputAction.h:265`、`:277` | §4.3、§4.4.2 |
| 20 | `UInputAction::ValueType` 默认 Boolean。`bConsumeInput` 默认 true | 同上 `:116`、`:96` | §5.3 |
| 21 | `UInputAction::Modifiers` 在动作级求值 | `Plugins/EnhancedInput/Source/EnhancedInput/Private/EnhancedPlayerInput.cpp:683` | §3.5 |
| 22 | `UEnhancedPlayerInput` 用 `DefaultInputMode` 初始化输入模式 | 同上 `:105` | §4.4.3 |
| 23 | `UCommonInputSubsystem::OnInputMethodChangedNative`、`GetCurrentInputType`、`GetCurrentGamepadName` | `Plugins/Runtime/CommonUI/Source/CommonInput/Public/CommonInputSubsystem.h:38`、`:53`、`:63` | §2 |
| 24 | `UCommonActivatableWidget::GetDesiredInputConfig`、`NativeOnActivated`、`NativeOnDeactivated` | `Plugins/Runtime/CommonUI/Source/CommonUI/Public/CommonActivatableWidget.h:108`、`:169`、`:174` | §5.4 |
| 25 | `FGameplayTagQuery::Matches` | `Source/Runtime/GameplayTags/Classes/GameplayTagContainer.h:803` | §6 R8 |
| 26 | `FPlatformTime::Seconds()`、`GFrameCounter` | 项目已在用：`FeelProbeComponent.cpp:21`、`:27`，`FeelInputRouter.cpp:284`、`:368` | §4.3 |
| 27 | `SVirtualJoystick::ShouldDisplayTouchInterface()` | 项目已在用：`EXPlayerController.cpp:66` | §4.2、§5.6 |
| 28 | `FAutoConsoleCommandWithWorldAndArgs` | 项目已在用，21 处 | §4.9 |
| 29 | `FInputActionValue(bool)` | `EI/InputActionValue.h:43` | §5.3 |

没有核实的 5 项，以及处理办法：

| 项 | 状态 | 处理 |
|---|---|---|
| `FGameplayTagQuery` 空查询的语义 | 只核对了声明 | 本方案不依赖它。只用“任意标签匹配”一种查询 |
| 映射重建发生在帧内的哪一步 | 没有读实现 | P3 用日志确认 |
| `SetPlayer`、`ReceivedPlayer` 早于 Possess | 按引擎流程推断 | P2 验收 A2-1 确认 |
| `UEnhancedInputUserSettings` 的接口和重绑定流程 | 只见到类名 | P6 动手前核实 |
| 控制台变量 `t.MaxFPS` | 没有在本机核对 | P0 第 3 步使用前，先在控制台输入 `t.MaxFPS`，看它是否被识别 |

## 附录 B. 验收用例索引

| 阶段 | 验证的目标 | 用例 | 数量 |
|---|---|---|---|
| P0 | 现状基线 | 步骤 1–7 | 7 |
| P1 | 时间轴数据正确。行为不变 | A1-1 到 A1-6 | 6 |
| P2 | G1（沙盒角色）、G2、G3、G6 | A2-1 到 A2-9 | 9 |
| P3 | 输入模式过滤生效 | A3-1 到 A3-6 | 6 |
| P4 | G4、G7（G5 已作废） | A4-1 到 A4-10（A4-11 作废） | 10 |
| P5 | G1（全部角色） | A5-1 到 A5-9 | 9 |

目标与用例的对应：

| 目标 | 用例 |
|---|---|
| G1 | A2-8、A5-5、A5-7 |
| G2 | A2-8、A2-9、A5-7 |
| G3 | A2-1 |
| G4 | A4-3、A4-10 |
| G5 | 已作废（Buffer 窗口拆除，见 §4.6） |
| G6 | A2-7 |
| G7 | A4-6、A4-7 |

## 附录 C. 文件清单

新增代码：

| 文件 | 阶段 |
|---|---|
| `Source/EX/Input/EXInputTags.h/.cpp` | P1。P5 追加 6 个标签 |
| `Source/EX/Input/EXInputTypes.h` | P1 |
| `Source/EX/Input/EXInputTrace.h/.cpp` | P1 |
| `Source/EX/Input/EXInputSubsystem.h/.cpp` | P1。P2、P3 扩展 |
| `Source/EX/Input/EXInputConfig.h/.cpp` | P2 |
| `Source/EX/Input/EXPawnInputComponent.h/.cpp` | P2 |

新增资产：

| 资产 | 阶段 |
|---|---|
| `/Game/Input/IA_Feel_Light`、`IA_Feel_Heavy`、`IA_Feel_Dodge`、`IMC_Feel`、`IC_Sandbox` | P2 |
| `/Game/Input/IC_Character`、`/Game/Variant_Combat/Input/IC_Combat`、`/Game/Variant_Platforming/Input/IC_Platforming`、`/Game/Variant_SideScrolling/Input/IC_SideScrolling` | P5 |

修改的代码：

| 文件 | 阶段 |
|---|---|
| `Source/EX/EXSandboxCharacter.h/.cpp` | P2 |
| `Source/EX/Feel/Core/FeelCombatComponent.h/.cpp` | P2、P4 |
| `Source/EX/Game/GameHelperStatics.h/.cpp` | P2 |
| `Source/EX/UI/EXActiveWidget.h/.cpp` | P3 |
| `Source/EX/Feel/Anim/FeelAnimNotifies.h` | P4 |
| `Source/EX/Feel/Data/FeelMoveTiming.h/.cpp`、`FeelTableRows.h` | P4 |
| `Source/EX/Feel/Combat/WindowEvaluator.h`、`Source/EX/Feel/FeelTypes.h` | P4 |
| `Source/EX/Feel/Input/FeelInputTypes.h` | P4 |
| `Source/EX/Feel/Debug/SFeelDebugPanel.cpp`、`Source/EX/Feel/Core/FeelTuningSubsystem.h` | P4 |
| `Source/EX/EXCharacter.h/.cpp`、`EXPlayerController.h/.cpp` | P5 |
| `Source/EX/Variant_Combat/`、`Variant_Platforming/`、`Variant_SideScrolling/` 下 3 个角色类和 3 个控制器类的 `.h/.cpp` | P5 |
| 8 个蓝图子类、`SandboxCharacter_CMC`、`DT_CombatMoves`、`IMC_Sandbox`、3 个 Variant 的 IMC、`AM_Q_PunchJab`、`AM_Q_PunchCross` | P2–P5 |

删除：

| 项 | 阶段 |
|---|---|
| `Source/EX/Feel/Input/FeelInputRouter.h/.cpp` | P2 收尾 |
| `UGameHelperStatics::GetMoveInputScale` | P2 |
| `FeelProbeSubsystem.cpp:75-82` 的过渡补挂。可选 | P2 |
| `FFeelInputBuffer`、`EFeelInputResult` | P4 |
| 4 个角色类的 IA 属性。4 个控制器类的 IMC 属性和 `SetupInputComponent` 覆写 | P5 |

不动的部分：`PC_Sandbox` 蓝图（它的 3 个调试动作靠 `IMC_Sandbox`）。`Feel.CodeMoveLock`。`ApplyMovementInputLock`。`FeelProbeSubsystem` 除过渡补挂以外的逻辑。`Docs/交接_*.md` 系列交接文档。
