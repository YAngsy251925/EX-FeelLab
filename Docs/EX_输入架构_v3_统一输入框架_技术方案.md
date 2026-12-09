# EX 输入架构 v3.1：统一输入框架与 3C 响应方案

| 项 | 内容 |
|---|---|
| 状态 | P0–P5 已实现并完成健壮性硬化（2026-12-10）；§4.6 缓冲策略升级为“基于 `FEXInputTrace` 的轻量预输入回查” |
| 日期 | 2026-12-10（基于 2026-12-05 v3 修订） |
| 范围 | EX 项目的全部玩家角色输入（Controls 层）：Feel Lab 沙盒角色、`AEXCharacter` 及其 3 个 Variant、4 个控制器类 |
| 关联总纲 | `EX_3C与动作战斗架构总览_v1.md`、`FEEL_LAB_气与资源架构_v1.md`、`FEEL_LAB_计划书_v3.md` |
| 依据 | UE 5.8 引擎源码（`D:/Epic/Games/UE_5.8`）、EX 现有代码与编译/PIE 实测 |

---

## 0. 核心结论与 3C 定位

1. **项目级统一输入层 `Source/EX/Input/`**：由 `UEXInputSubsystem`（LocalPlayer 级）、`UEXPawnInputComponent`（Pawn 级）和 `UEXInputConfig`（资产配置）三件构成。
2. **输入只产事实，仲裁留在战斗/能力层**：输入层负责记录时间轴（`FEXInputTrace`）、管理输入模式（UE 5.8 原生 InputMode）和同帧同步分发（保障 **A1 = 0 帧**）；是否出招、消耗与取消由战斗层/薄壳 GA 判断。
3. **无轮询、可审计、GC 安全**：通过 `PlayerControllerChanged` + `ReceiveControllerChangedDelegate` 事件驱动绑定；每次战斗按下满足结局守恒式 `Press = Executed + Rejected + Expired + Pending`；内部索引统一采用 `TObjectKey` 并预缓存配置。
4. **缓冲策略演进（v3.1 关键优化）**：
   - 2026-12-06 拆除重型蒙太奇 `FeelWindow(Buffer)` 轨道后，一度出现“零提前缓冲导致 30Hz 逻辑帧下容错偏硬”且“代码仍背着 `PendingEdges` 多边沿重队列只服务于顿帧”的双重不平衡。
   - **v3.1 升级方案**：直接利用已有的 `FEXInputTrace::WasPressedWithin` 在 Combo/Cancel 窗口开启首帧做 **4–6 逻辑帧（~133–200ms）轻量预输入回查**，兼得“零美术轨道配置成本”与“动作游戏防吃键手感”，并借此把 `PendingEdges` 重队列彻底化简。

---

## 1. 解决的痛点与目标达成状态

| 编号 | 目标 | 状态 | 实证 / 备注 |
|---|---|---|---|
| G1 | 5 套角色与 4 套控制器共用 1 个输入子系统管理 IMC 与配置 | **已达成（含已知边界）** | 全源码仅 `EXInputSubsystem.cpp` 调用 `AddMappingContext`；4 个模板角色保留 `IC->BindAction` 仅走 `PushInputMode` 隔离（不经过战斗层 `BlockAll`），见 §4.5 |
| G2 | 键位全部资产化（零运行时 `NewObject` IA/IMC） | **已达成** | `FeelInputRouter` 已删除，IA/IMC/IC 全资产化 |
| G3 | 零轮询事件绑定，开局首帧输入可达 | **已达成** | P2 实测通过 |
| G4 | 每次战斗按下可审计且满足守恒式 | **已达成并修复双倍计数 bug** | 2026-12-10 修复 `ExecuteMove` 与 `RejectPress` 对气不足重复累加 `RejectedIntentCount` 的缺陷 |
| G5 | 零美术负担的动作预输入缓冲 | **v3.1 修订为时间轴回查** | 用 `FEXInputTrace` 回查替代蒙太奇 `Buffer` 轨道，见 §4.6 |
| G6 | AI / 模拟代理零输入对象与零绑定开销 | **已达成** | 非本地玩家控制器注册即拦截，且切换为非本地控制器时主动注销 |
| G7 | 缓冲寿命与渲染帧率解耦 | **已达成** | 按招式逻辑帧（或墙钟时间窗）计算，与 `t.MaxFPS` 无关 |

---

## 2. 总体架构与单帧数据流

```
按键 / 手柄输入
 │  APlayerController::PlayerTick → ProcessPlayerInput (UE 5.8 Enhanced Input 求值)
 ▼
UEXInputSubsystem（每个本地玩家 1 个，ULocalPlayerSubsystem）
 ├─ FEXInputTrace (256 槽环形缓冲，uint64 Seq，墙钟 + 引擎帧 + 结局回写)
 ├─ CurrentValues / PressSeqs（TObjectKey<const UInputAction> 索引，解绑自动清理）
 ├─ ModeOwners / ModeHandleTags（UE 5.8 原生 InputMode 引用计数 + 句柄防重放）
 ├─ BlockAllOwners / BlockMoveOwners（BlockMove 0→1 / 1→0 边缘触发 SetIgnoreMoveInput）
 └─ ActiveAgent（当前本地控制 Pawn，切换时严格先注销旧 Agent）
      │  同调用栈同步分发 FEXInputEvent (A1 = 0 帧)
      ▼
UEXPawnInputComponent（每个玩家 Pawn 1 个，预缓存 Config 与 Tag↔IA 双向映射）
 └─ Listeners
      ├─ [现阶段] UFeelCombatComponent::OnInputEvent（纯 FGameplayTag 驱动仲裁）
      └─ [阶段 G] GAS Ability 输入桥（InputTag → TryActivateAbility / AbilityLocalInputPressed）
```

---

## 3. 核心零件与健壮性契约（2026-12-10 硬化版）

### 3.1 原生标签 `EXInputTags.h/.cpp`
模块加载期自动注册（`EX.InputMode.Gameplay/Menu/Cinematic/Dead` 与 `EX.Input.*`），彻底规避“INI 未注册导致整条输入链静默失效”。

### 3.2 `UEXInputConfig` & `UEXPawnInputComponent`
- **配置缓存（已落地）**：`UEXPawnInputComponent` 在 `BeginPlay` 和 `RegisterAgent` 时调用 `RefreshConfigCache()`，一次性构建 `CachedConfigs`、`CachedTagToActions`、`CachedActionToTag`，消除此前每次按键边沿与每帧 `GetValue2D` 反复触发 `DefaultInputConfig.LoadSynchronous()` 和临时数组分配的热路径开销。
- **控制器切换全覆盖（已落地）**：`OnOwnerControllerChanged` 在 `!NewController || !NewController->IsLocalPlayerController()` 时一律调用 `UnregisterFromSubsystem()`，覆盖“失去控制”与“被 AI 接管”两种场景。
- **P5 模板角色边界说明**：`AEXCharacter` 及 3 个模板 Variant（Combat / Platforming / SideScrolling）已统一通过 `UEXPawnInputComponent` 声明 `IC_*` 配置与 IMC，其输入消费保留直接 `IC->BindAction`（响应 `PushInputMode` 整类屏蔽，不经过战斗层 `BlockAll`），避免为演示模板过度改造；同时已为 `AEXCharacter` 缺失映射补齐 D-07 Warning 日志。

### 3.3 `UEXInputSubsystem` 关键不变量（已修复并落地）

1. **UE 5.8 映射视图适配**：`UEnhancedPlayerInput::GetAppliedInputContextData()` 在 5.8 为 `protected`，公开入口为 `GetEnhancedActionMappingsView()`（仅在映射重建后刷新），因此 `RebuildActionSet()` 同时挂接在 `OnMappingContextAdded`、`OnMappingContextRemoved` 与 `ControlMappingsRebuiltDelegate` 上。
2. **解绑清理防按住粘滞（已落地）**：输入模式切入 Menu 过滤掉 Gameplay IMC 后，`RebuildActionSet()` 移除对应绑定时，同步清除 `CurrentValues` 与 `PressSeqs`，并对原本处于按住态的动作向 `FEXInputTrace` 补写一条 `Canceled` 边沿，防止切回游戏后 `GetValue` 残留脏值或 `Trace.IsHeld()` 永久卡死为 `true`。
3. **GC 安全键类型（已落地）**：`Bindings`、`CurrentValues`、`PressSeqs`、`OwnedMappingContexts` 全部使用 `TObjectKey<const UInputAction>` / `TObjectKey<const UInputMappingContext>`，避免子关卡卸载或资产重载后的悬空裸指针。
4. **`PopInputMode` 句柄防重放（已落地）**：释放前先 `ModeHandleTags.RemoveAndCopyValue(Handle.Id, RegisteredTag)`，已释放或未知句柄直接告警忽略，绝不误扣同标签的其他持有者计数。
5. **`BlockMove` 边缘触发配对（已落地）**：`BlockMove` 仅在 `BlockMoveOwners` 由 `0 → 1` 时调用一次 `PC->SetIgnoreMoveInput(true)`，`UnblockMove` 仅在由 `1 → 0` 时调用一次 `PC->SetIgnoreMoveInput(false)`；`UnbindFromController` 若仍有持有者也只释放一次，彻底杜绝多持有者并发导致 `IgnoreMoveInput` 计数泄漏锁死移动。
6. **切换 Pawn IMC 归属隔离（已落地）**：`RegisterAgent` 若检测到已有旧 `ActiveAgent` 先执行注销；`UnregisterAgent` 仅当 `Agent == ActiveAgent.Get()` 时才移除 `OwnedMappingContexts`，防止旧 Pawn 延迟 `EndPlay` 误拆新 Pawn 刚加入的 IMC。

---

## 4. 战斗层对接与缓冲策略（v3.1 升级设计）

### 4.1 消除双重白名单：纯 `FGameplayTag` 驱动
当前 `UFeelCombatComponent::OnInputEvent` 同时存在 `HandledInputTags`（组件可配）与硬编码 `FeelInputActionIdForTag()`（仅认 Light/Heavy/Dodge/LockOn）两层过滤，未来新增 `EX.Input.Block` 时极易踩中静默丢弃坑。
- **优化落地**：战斗层直接以 `FGameplayTag`（`Event.InputTag`）作为唯一动作标识，逐步废弃 `FFeelInputIntent::ActionId` 与硬编码映射函数，策划只需在 `HandledInputTags` 与 `DT_CombatMoves::InputTags` 配标签即可接入新输入。

### 4.2 轻量预输入缓冲：用 `FEXInputTrace` 替代蒙太奇 Buffer 轨道与重队列

#### 为什么要升级
- 2026-12-06 拆除 `FeelWindow(Buffer)` 后，招式内只有在 `FeelSegment`（Combo/Cancel）开启帧内按下才接招。在 30Hz 逻辑帧下，玩家提前 1–3 帧（33–100ms）按键会被直接拒绝，极易产生“偶发吃键”的硬涩体感；同时代码里却仍保留着 `PendingEdges` 数组、`Redeem`、`RedeemAtMoveEnd` 等整套复杂队列仅服务于“顿帧缓冲”。

#### v3.1 轻量回查设计（零美术配置 + 极简代码）
1. **全局预输入回查窗**：在 `UFeelTuningSubsystem` 提供单一可调参数 `PreInputBufferSeconds = 0.15f`（默认约 4.5 逻辑帧 @30Hz，可通过控制台实时调优对比手感，置 `0` 即退回严格帧内判定）。
2. **到达时分类（极简 4 步）**：
   - `Dodge` → 走闪避入口（不受攻击缓冲队列干扰）；
   - `IsInHitstop()` → 仅记入单槽 `TOptional<FFeelInputIntent> HitstopPendingIntent`（高优先级覆盖低优先级，覆盖时旧意图记 `Expired`）；
   - 招式中且 `bCanCancel || bComboInputOpen` → 立即走 `ResolveCancelTarget` + 原子 `ExecuteMove`；
   - 空闲 → 走 `CanStartMove` + `ResolveEntryTag` + 原子 `ExecuteMove`；
   - 其余（窗口尚未开启）→ 暂记 `Rejected`（并在日志写明当前帧与窗口位，维持守恒式）。
3. **窗口开启首帧回查（零队列维护）**：
   - 当 `AdvanceMove` 检测到本帧 `bCanCancel` 或 `bComboInputOpen` **由 false 变为 true**（或顿帧结束时）：
     1. 优先兑现 `HitstopPendingIntent`（若有）；
     2. 否则查询 `UEXInputSubsystem::GetTrace()` 中过去 `PreInputBufferSeconds` 内、尚未被 `Executed` 且时间晚于本招起手时刻的最近一条合法战斗按下；若 `ResolveCancelTarget` 匹配成功且原子门禁通过，**当帧立即兑现**并将该记录结局由 `Rejected` 改写为 `Executed`（同步校正 `RejectedIntentCount--` / `ExecutedCount++`，保持守恒式严格成立）！
4. **收益**：
   - 玩家在连段窗口开启前 150ms 内按下的攻击键不会再被“吃掉”，连段跟手度对齐主流动作游戏；
   - 美术无需在每个蒙太奇里手工铺 `FeelWindow(Buffer)` 通知；
   - 彻底删除 `PendingEdges` 多边沿数组、`PurgeExpiredEdges` 与 `RedeemAtMoveEnd` 冗余路径，战斗组件代码大幅减负。

---

## 5. 调试、可观测性与自动化验证

### 5.1 控制台诊断命令
- `EX.Input.Trace [N] [PlayerIdx]`：打印最近 N 条时间轴记录（Seq / Tag / Phase / 引擎帧 / 墙钟 / 按住时长 / 结局）。
- `EX.Input.History [N] [PlayerIdx]`：按战斗动作汇总守恒式计数与结局分布。
- `EX.Input.Mode [Push <Tag> | Pop <Id>]`：打印或动态测试输入模式与持有者计数。
- `EX.Input.DumpMappings [PlayerIdx]`：打印生效映射与一键多动作冲突（如 Shift 同时映射 Sprint 与 Dodge）。

### 5.2 必须补齐的 `-nullrhi` 自动化单元测试（F 阶段门禁）
1. **`BlockMove` 并发引用计数测试**：连续 `BlockMove` 两次 → `UnblockMove` 一次（仍锁定）→ 再 `UnblockMove` 一次（`PC->IsMoveInputIgnored() == false`）。
2. **`PopInputMode` 防重放测试**：`Push(Menu)` 两次得到 H1/H2 → 重复 `Pop(H1)` 两次 → `Menu` 持有计数仍为 1 且 Gameplay 仍屏蔽 → `Pop(H2)` 后恢复 Gameplay。
3. **模式切换清理按住状态测试**：模拟按下 `IA_Move` → `Push(Menu)` 触发重建解绑 → `GetValue2D(Move)` 归零且 `Trace.IsHeld(Move) == false`。
4. **气不足连段守恒测试**：连段窗口内按重击且气不足 → 轻击继续完整播完不被打断，`AttackPressCount == Executed + Rejected + Expired + Pending` 严格成立。

---

## 6. 引擎接口核实摘要（UE 5.8）

- `ULocalPlayerSubsystem::PlayerControllerChanged`、`APawn::ReceiveControllerChangedDelegate`：事件驱动绑定主轴。
- `IEnhancedInputSubsystemInterface::AddTagToInputMode` / `RemoveTagFromInputMode` / `GetInputMode`：`bEnableInputModeFiltering` 默认 `true`，项目默认查询设为 `AnyTagsMatch(EX.InputMode.Gameplay)`。
- `UEnhancedPlayerInput::GetEnhancedActionMappingsView()`：替代 5.8 中为 `protected` 的 `GetAppliedInputContextData()`。
- `AController::SetIgnoreMoveInput`：内部维护引用计数，封装层严格禁止调用 `ResetIgnoreMoveInput()`。
- `UCommonInputSubsystem`：原生提供设备类型与切换事件，无需额外自建 SteamInput 适配层。
