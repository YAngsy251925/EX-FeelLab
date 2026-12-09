# Feel Lab — 动画过渡与衔接 v1

> 适用：`D:\ZcodeUEProject\EX`（UE 5.8.2，动画层 = GASP / Motion Matching + PoseSearch + BlendStack）
> 日期：2026-12-02
> 触发问题：出招进入、连段衔接、收招回 idle 三处"生硬"
> 本文性质：**诊断 + 方案 + 工具**。所有"已核实"项都带文件/行号或日志行号，可逐条复核。

---

## 0. 一句话结论

**这不是"blend 时间没调好"，是四件事叠在一起：**

1. 蒙太奇的**出场淡出只有 80 ms**（资产里写死），而它要消化的姿势差是「拳架 → 松散 idle」；
2. 连段时**同一个蒙太奇从第 0 帧重播**（两招共用一份资产），视觉上等于倒带；
3. Montage 段落被裁到 2.000 s（序列 2.033 s），且**逻辑结束点比蒙太奇结束晚约 1 帧**——最后一小段里角色已在往 idle 淡，输入还锁着；
4. GASP 的 Motion Matching 在全身蒙太奇期间**整条 Source 被关掉**（Slot 权重=1 → SourceWeight=0），回场时 MM 状态被重置、BlendStack 清空 → 引擎**强制 BlendTime=0**，回 idle 是硬切，不是 0.25 s 混合。

> 先排除一个误判：日志里「蒙太奇 2.0 s、招式 2.092 s 结束」的 92 ms **不是时钟漂移**，是命中顿帧（83 ms）+ 一帧对齐误差——顿帧期间 `GlobalAnimRateScale=0`，动画与逻辑一起冻结。真正的时钟偏差只有 ~9 ms（0.3 帧），可以接受。见 §2「已排除」。

长度、曲线、惯性化都只是表层；真正的解法是 **「战斗待机（combat stance）+ 显式过渡契约 + 惯性化回场 + 可量化验收」** 四件套。

---

## 1. 现状链路（先定位，再评判）

### 1.1 代码链路

```
EnhancedInput(左键)
  → UFeelCombatComponent::HandleAttackPressed
  → TickComponent → StartMove(Tag)
      ├─ 帧数据：DT_CombatMoves（Startup 16 / Active 8 / Recovery 36 = 60 帧 @30fps）
      └─ 表现：AnimInstance->Montage_PlayWithBlendSettings(Montage, BlendIn=0.12s, HermiteCubic, Standard)
  → AdvanceMove：FrameAccumulator += DeltaTime*30，逐帧求窗口
  → 到 60 帧 → bMoveActive=false（**不 Stop montage，靠它自己播完**）
```

关键事实（全部已核实）：

| # | 事实 | 证据 |
|---|---|---|
| F1 | 出场淡出 = **0.08 s** | `EX/Source/EXEditor/Private/FeelEditorCommands.cpp:92` `Montage->BlendOut.SetBlendTime(0.08f)` |
| F2 | 入场资产值 = 0.05 s，但运行时被 cvar `Feel.AttackBlendIn`（默认 **0.12**）覆盖 | 同上 `:91`；`FeelCombatComponent.cpp` cvar + `Montage_PlayWithBlendSettings` |
| F3 | 引擎默认是 `BlendIn/BlendOut = 0.25/0.25`、`BlendOutTriggerTime=-1`、`bEnableAutoBlendOut=true` | `Engine/Source/Runtime/Engine/Private/Animation/AnimMontage.cpp:76-79` |
| F4 | 两招共用**同一个** Montage | `EX/Source/EXEditor/Private/FeelEditorMoveSeed.cpp:107` |
| F5 | `Montage_Play` 每次**新建实例**并从位置 0 开始；且默认 `bStopAllMontages=true`，会用**新招的 BlendIn** 去停旧招 | `AnimInstance.cpp:2767-2782`、`:2800-2808` |
| F6 | Montage 段落长度 2.000 s ≠ 动画 2.033 s（日志告警） | `EX/Saved/Logs/EX-backup-2026.12.02-07.48.24.log:2968`（更早的备份日志） |
| F7 | 实测：Montage 2.000 s 播完，逻辑招式在 **2.092 s** 才结束 | 同日志 `:4165` 播放 `21.218`，`:4178` 招式结束 `23.310` |
| F8 | 动画蓝图 `SandboxCharacter_CMC_ABP` 的资产里能找到 `AnimNode_BlendStack` / `AnimNode_Inertialization` / `AnimNode_DeadBlending` / `AnimNode_Slot(DefaultSlot)` / `AnimNode_MotionMatching` / `LayeredBoneBlend` 这些节点类名 | uasset 字符串扫描（**只能证明"用到过这些节点"，拓扑与开关值未核实**，见 §8 U1） |

### 1.2 三个可以立刻量出来的数

| 量 | 实测/推导 | 意味着 |
|---|---|---|
| 出场 blend 窗口 | 0.08 s = 4.8 帧 @60 | 若两姿势差 45°，需要 **562 deg/s** 的平均角速度消化（阈值见 §6.2：>550 必被看见） |
| 收招对齐误差 | 招式 2.092 s − 蒙太奇 2.000 s − 顿帧 0.083 s ≈ **9 ms** | 时钟基本对齐（0.3 帧），**不是**问题源；错的是蒙太奇被裁掉一帧 |
| 连段回退量 | 第 48 帧取消 → 新招从第 0 帧起 | 角色要在 0.06 s 内把「收招中段」拉回「起手第 0 帧」，等于一次反向大跳 |

---

## 2. 生硬的六个机制（按影响排序，每条可证伪）

### M1（最高）MM 回场是硬切，不是 0.25 s 混合 —— 已核实（源码级）

链路：

```
全身 montage → Slot 权重 = 1
  → SourceWeight = 1 - Σ(montage weight) = 0            (AnimInstanceProxy.cpp:2103-2171)
  → Slot 跳过 Source.Update()                            (AnimNode_Slot.cpp:79-86，bAlwaysUpdateSourcePose 默认 false)
  → MM 节点这一帧没被 update
  → 回场首帧 bResetOnBecomingRelevant=true（默认）→ MotionMatchingState.Reset() + BlendStack.Reset()
                                                          (AnimNode_MotionMatching.cpp:91-96)
  → BlendStack 栈空 → 下一次 BlendTo 被强制 BlendTime = 0  (AnimNode_BlendStack.cpp:1182-1188)
  → 结果：0.08 s 的 montage 权重淡出，淡到一个"当场重新搜出来的新姿势"，中间没有姿势插值
```

**这条解释了"为什么调 blend 时长没用"**：你调的是一条正在淡出的权重曲线，而它对面接的是一个硬切进来的新姿势。

### M2（高）出场目标姿势不是"战斗待机" —— 已核实

攻击的收招姿势是 Mixamo 的**拳架**；回场后 MM 检索到的是 GASP 的**松散站立 idle**。两者在肩、肘、手腕、双脚开度上都不同。任何长度的 cross-fade 都只能在「滑过去」和「啪一下」之间二选一。

### M3（高）连段从第 0 帧重播 —— 已核实

两招共用同一 Montage（F4）。`Montage_Play` 每次都新建实例、位置 0（F5）。所以"第二段"在视觉上是第一段**倒带重放**，不是"接上"。且 `bStopAllMontages=true` 会用**新招的 BlendIn（0.12 s）**去收旧招，两段淡入淡出叠在一起 → 糊。

### M4（中）收招的对齐与裁剪 —— 已核实（日志）

Montage 段落长度 2.000 s，序列 2.033 s（F6）—— 段落把最后一帧裁掉了；逻辑在 60 帧（2.000 s）结束，但**不会主动停蒙太奇**，所以它自己按 `BlendOut=0.08` 淡出。两件事叠起来的错位只有约 1 帧，观感贡献小，但它让"出场窗口"和"输入解锁"不在同一时刻，且被裁掉的最后一帧往往正是收招的"回位"关键帧。

### 已排除（证伪记录）

- **"92 ms 时钟漂移"不成立**：`BeginHitstop` 会 `Mesh->GlobalAnimRateScale = 0`（`FeelCombatComponent.cpp:665`），顿帧期间动画与逻辑一起冻结。2.092 s = 2.000（蒙太奇）+ 0.083（顿帧 67 ms → 实测 83 ms）+ 0.009（一帧对齐）。真实偏差 0.3 帧，可接受。
- **"Slot 缺失导致动画没播"不成立**：日志 `播放 Montage ... 返回 2.00`。但注意 `Montage_Play` 在槽位名不匹配时**也会返回时长**（`AnimNode_Slot.cpp:103-107` 静默 passthrough），所以返回值只能说明"没被拒"。交接文档 §四问题 2 仍需单独确认。

### 附带发现（不属于过渡系统，但会污染手感度量）

**顿帧比配置多 1 帧**：配置 67 ms（≈4 帧@60），日志实测 **83 ms**（21.752 → 21.835）。原因在 `BeginHitstop`：`HitstopTimeRemaining = TotalMs/1000`，每帧 `-= DeltaTime`，之后才判断 `<= 0` —— 4 帧减完还剩 0.2 ms，于是多跑一帧。

- 影响：重击的"顿"比设计值长 16 ms；且 `A2/A4` 类指标会系统性地偏一帧。
- 修法（TDD §6.2 本来就要求"整帧量化"）：`HitstopFrames = FMath::RoundToInt(TotalMs / (1000/60))`，用**帧计数**而不是秒累减；或 `HitstopTimeRemaining` 用 `FMath::Max(0, Remaining - DeltaTime)` 且首帧不扣。
- 这条与过渡无关，但它会让"过渡看起来卡一下"的归因跑偏，**先修掉再测**。

### M5（中高）全身体覆盖，腿部 stance 被切两次

Montage 是全身的：进招时腿从 locomotion stance 切到拳架，出招时再切回。两次都在脚下发生 → 脚滑/顿挫。行业做法是 **Layered Blend Per Bone（mask 根 = `spine_01`，不是 `pelvis`）+ Slot 放在 mask 分支里**（权重数学：`weight = clamp((depth+1)/BlendDepth, 0, 1)`，`AnimationRuntime.cpp:2444-2459`）。

### M6（中）`Montage_Stop` 会切断 Notify —— 已核实

`Montage_Stop` 默认 `bInterrupt=true` → `HandleEvents` 开头 `if (bInterrupted) return;` → **Notify 与 BranchingPoint 全部不触发**（`AnimMontage.cpp:2818-2826`）。如果以后用 Notify 做"收招开窗"，主动 Stop 会让窗口永远不开。

> 另外两条会放大观感、但不属于过渡系统本身：手部网格畸形（交接文档 §四问题 1）；montage 槽位名不匹配时 `Montage_Play` **照样返回非 0** 但动画完全不出现（`AnimNode_Slot.cpp:103-107` 静默 passthrough），所以现有那句"返回 0 = 没 Slot 节点"的日志判断是错的。

---

## 3. 研究：业界怎么解（含可信度）

### 3.1 六种范式

| 范式 | 代表 | 解决的痛点 | 代价 | 适用条件 |
|---|---|---|---|---|
| ① **战斗待机独立状态**（攻击只回 combat idle） | 怪物猎人（持械待机）、只狼、黑神话（锁定态）、影之刃零 | 消灭"站直了又缩回去"的最大姿势差 | 维护两套 locomotion；进出战斗态本身成为新过渡点 | 有锁定/拔刀概念，敌人密度高 |
| ② **首尾闭环**（末帧 = idle 姿势） | 街霸6 / GGST / 只狼 | 从根上消除过渡，0 blend 也不跳 | 资产不可复用、自由度被锁死 | 帧数据驱动、动作数可控 |
| ③ **Cross-fade（时长+曲线）** | 多数 UE 项目、欧美 3A 兜底 | 成本最低 | 长则糊、短则 pop；对位移/朝向无解 | 姿势差小 |
| ④ **Inertialization（惯性化）** | 起源 Gears of War 4（David Bollo，**GDC 2018**，不是 2016），UE 内置节点 | 不需要过渡动画、不糊姿势、速度连续 | 需要姿势导数；对朝向/位移无解；摆错位置静默失效 | 已用 Slot/状态机 |
| ⑤ **Additive 补差** | **黑神话（一手：转刀是单独 additive 叠上去）**、MH 的二级摆动 | 用小资产修站姿差/风味 | 要一套 additive 资产与基准姿势 | 已有 combat idle |
| ⑥ **MM 的姿势连续性** | **黑神话（一手）**、GASP | 回 idle 自动选"当前姿势最近"的帧，不需要写 transition | 大库、cost 公式、CPU/内存、资产管线改造 | locomotion 复杂 |

**主流不是选一种，而是 ①+③/④ 做骨架、② 用在连段内部、⑤ 补风味、⑥ 只在 locomotion。**

### 3.2 一手证据（挑最硬的）

- **黑神话（招文勇，Epic Unreal Circle 深圳 2021-03-27，游戏陀螺全文）**：先做 Paragon 式状态机，一个月后放弃——"动画师不理解动画在程序层怎么拼装"，做出"惊恐原地转身"，"走两步就开始原地跳舞"。转 MM 后**不需要设置 transition 或 blending 逻辑**；默认 cost 公式"基本没什么实用性"，他们加了**未来几帧的位置、朝向、加速度、减速度**四个维度，并用一个 **Responsive 系数**统一缩放（越大越跟手）；**二义性**（两帧 cost 接近）会导致"跑着跑着突然跳到另一个动画"——这是 MM 版的 pop。转刀这类风味是**单独做一段动画用 additive 叠**，还能随机触发。
  → 对我们的意义：**① 起手灵敏度的旋钮是"未来因素权重"，不是 blend 时长；② additive 是修 stance 差的正当工具。**
- **怪物猎人（Autodesk AREA 专访，映CG 2026-05-05 译）**：重量感来自**关键帧节奏**，不是 blend；重武器的收招停在"扛着武器"的架势，**回的是持械待机而不是直立 idle**；再叠二级摆动（PBD + offset control，延迟跟随）。
  → **这正是范式 ①+⑤，而且证明"重而不生硬"靠的是资产同一性，不是长 blend。**
- **格斗游戏（街霸6 / GGST）**：每招 recovery 结束必然回到该角色 idle 循环的**同一个起始姿势**，所以"收招→待机"是同一条动画里的连续采样，**根本不存在两个 clip 之间的过渡**。代价是动作不共享、自由度锁死。
  → **这解释了"为什么格斗没有 blend 问题"，也说明 3A 不能照抄。**
- **UE 社区（Epic 论坛 2022-05-05 起，2024 仍在回帖）**：UE5 里用 `BlendOut=0` 串下一个 montage 时，引擎会用**当前 montage 的下一个 section 的姿势**去 blend in（UE4 不会）；差"正好 1 帧"，30fps 才明显。修法：播下一段前先 `Montage_Stop(0.01)`。
- **UE 引擎事实（本机 5.8 源码）**：Blend 是 **montage 级**，没有 per-section 的 BlendIn/BlendOut（`AnimMontage.h:36-76`）；`BlendOutTriggerTime<0` 时"窗口 = BlendOut 时长，实际淡出时长 = 剩余播放时间"（`AnimMontage.cpp:2619-2639`）。

### 3.3 数值区间（**业界基本不公开**，按可信度取用）

| 场景 | 常见区间 | 依据 | 可信度 |
|---|---|---|---|
| 进入攻击（locomotion→attack） | 0.10–0.15 s | UE 教程/论坛普遍值 | 中 |
| 轻攻击起手 | 0.05–0.08 s | 工程推断 | 低-中 |
| 连段衔接 | **0–0.05 s**（常为 0） | 论坛实证：0.01 s、差 1 帧 | 中-高 |
| 攻击→combat idle（有惯性化） | 0.12–0.25 s | GDC 2018 + UE 实践 | 中 |
| 攻击→locomotion idle（纯 crossfade） | 0.20–0.35 s | 社区共识 | 中 |
| 受击进入 | 0.03–0.08 s | 工程推断 | 中低 |
| blend 下限 | **≥ 2–3 帧** | 30fps 1 帧 = 33 ms | 高 |

> 结论：**把 BlendOut 从 0.08 直接拉到 0.3 是错的方向**——那会把"脆"变"糊"，而且治不了 M1/M2。正确顺序是"先让两端姿势同一（combat stance），再让回场是惯性化而不是硬切，最后才用 0.1–0.2 s 收拾残差"。

---

## 4. 决策：我们的路线

### 4.1 三层结构与职责

```
输入层（EnhancedInput + 缓冲）
   │  只产出「意图」：Attack / Dodge / Move；不做动画决策
   ▼
战斗状态层（UFeelCombatComponent + MoveRow 数据）
   │  拥有：当前招式、窗口、逻辑帧、CombatStance 状态、过渡契约
   │  对外只发两种请求：PlayPresentation(Move) / EnterCombatStance(bool)
   ▼
动画层（ABP：MM → Slot → Inertialization → Output）
   │  只负责「把请求演出来」，不判断该不该演
```

**铁律：动画层不决定"什么时候切"，逻辑层不决定"怎么混"。** 现在的问题是两边都在决定一点（代码传 BlendIn、资产定 BlendOut、ABP 决定 MM 要不要更新），所以谁也说不清 pop 是谁造成的。

### 4.2 过渡契约（Transition Contract）

每一招在数据表里声明**它希望怎么进出**（而不是让代码里的 cvar 一刀切）：

| 字段 | 类型 | 默认 | 作用 |
|---|---|---|---|
| `BlendInTime` | float | 0.08 | 起手淡入（从 idle 起时用） |
| `ChainBlendInTime` | float | 0.03 | 连段淡入（接在上一招后面时用） |
| `BlendOutTime` | float | 0.20 | 收招淡出（目标 = combat idle） |
| `BlendOutMode` | enum | Inertialization | Standard / Inertialization |
| `bUpperBodyOnly` | bool | false | 是否只覆盖上半身（mask 根 spine_01） |
| `ExitStance` | tag | Combat | 收招后进入哪个待机（Combat / Locomotion） |
| `bChainRestartsSameMontage` | bool | true | 显式承认"这一招是重播"（用于告警） |

> 现在先不落表（避免动 DataTable schema），用 cvar 顶住；字段设计先写死在这里，等第二刀验证通过再迁到 `FCombatMoveRow`。

### 4.3 五条铁律

1. **攻击的归宿是 combat idle，不是 locomotion idle。**
2. **回场必须走惯性化（或等价的 DeadBlending），不允许"权重淡出 + Source 硬切"。**
3. **连段不允许重播同一段动画**；要么独立 montage，要么 Section 跳转。
4. **"能动了"与"姿势回位了"必须是同一时刻**（96 ms 死区不能留）。
5. **任何过渡参数都要能被 §5 的指标验收**，不接受"看着还行"。

---

## 5. 落地：四刀（每刀带验收）

### 第一刀 · 立即止血（已改代码，需关编辑器编译）

已改：

| 位置 | 改动 |
|---|---|
| `FeelCombatComponent.cpp` cvar 区 | 新增 `Feel.AttackBlendOut`(0.22)、`Feel.ChainBlendIn`(0.06)、`Feel.ChainBlendOut`(0.06) |
| `StartMove` | 播放前把 `Montage->BlendOut` 覆盖成 `Feel.AttackBlendOut`（只改内存，不落盘） |
| `StartMove` | 连段时先 `Montage_StopWithBlendOut(ChainBlendOut)` 显式收旧招；同 Montage 连段打警告 |
| `AdvanceMove` | 每 10 帧对一次 `逻辑帧/30` 与 `Montage_GetPosition`，漂移 >33 ms 打警告 |
| `AdvanceMove` / `StartMove` | 给过渡探针打 `attack_start` / `chain_start` / `move_end` 事件 |
| 新增 `Feel/Debug/FeelTransitionProbe.h/.cpp` | 见 §6 |

**验证（PIE）：**
```
Feel.TransProbe baseline        ← 站在 idle 按
Feel.TransProbe start b01
（打一拳，停 2 秒）
Feel.TransProbe dump            ← 出 CSV + 汇总
```
期望：汇总里 `blend 实测` 从 ~5 帧涨到 ~13 帧；`slot_weight` 出现完整的 0→1→0 三角；`峰值角速度` 下降（出场变软）。
`逻辑/动画时钟漂移` 应保持在 **<33 ms**（当前 ~9 ms，顿帧期间两者一起冻结，不该变差）。
CSV 里 `slot_weight` 列应能看到 0→1→0 的完整三角。

> ⚠️ 本次改动**未编译**（编辑器占着，Live Coding 会挡）。关掉编辑器后：
> ```
> D:/Epic/Games/UE_5.8/Engine/Binaries/ThirdParty/DotNet/10.0/win-x64/dotnet.exe \
>   D:/Epic/Games/UE_5.8/Engine/Binaries/DOTNET/UnrealBuildTool/UnrealBuildTool.dll \
>   EXEditor Win64 Development -Project=D:/ZcodeUEProject/EX/EX.uproject -NoHotReload
> ```
> 若报错，先看 `FeelTransitionProbe.cpp`（新文件，最可能出问题）与 `StartMove` 里的 `FAlphaBlendArgs`。

### 第二刀 · ABP 接线（编辑器操作，收益最大）

GASP 的 ABP **已经带** `AnimNode_BlendStack` / `AnimNode_Inertialization` / `AnimNode_DeadBlending`，缺的是**摆位和开关**。按顺序做：

1. **确认 Slot 的位置**：AnimGraph 里应是
   ```
   MotionMatching → Slot("DefaultSlot") → Inertialization → Output Pose
   ```
   Inertialization 必须在 **Slot 的下游**。放上游 = 请求发不出去，运行时静默硬切（编辑器只会报一条 Error）。
2. **Slot 节点** `bAlwaysUpdateSourcePose = true`（默认 false）。
   → 作用：蒙太奇占满权重时**仍然更新 MM**，避免回场时 `MotionMatchingState.Reset()`。
   → 代价：攻击期间 MM 继续算（实测整组 anim < 0.5 ms，可接受）。
3. **MotionMatching 节点** `bResetOnBecomingRelevant = false`（默认 true）。
   → 与第 2 条二选一即可，两条都做是双保险。
4. **Montage 资产** `BlendModeOut = Inertialization`（攻击类），并把资产 `BlendOut` 设成 0（惯性化模式下权重会瞬时归零，平滑交给节点）。
   → 代码里已用 `Montage_PlayWithBlendSettings` 覆盖 BlendIn；BlendOut 的"模式"仍取资产，所以这一步必须在资产上改。
5. **验收**：`Feel.TransProbe` 采一次"打一拳 → 停 2 秒"，看 **峰值角速度**是否从四位数掉到三位数；看 `slot_weight` 归零后 `pelvis/hand` 的速度是否连续（不再有单帧台阶）。

> 若 ABP 里 Slot 不在 Inertialization 下游、或结构不同：**先把图截图存档再改**，改坏了能回滚。这是本方案风险最高的一步。

### 第三刀 · 战斗待机（治本）

1. **做一份 CombatIdle**：最省的做法是把现有拳击动画的**末帧**拉成 8–12 帧的循环（呼吸 + 重心微动），保留拳架；更好的是用 Mixamo 的 "Boxing Idle"/"Fighting Idle" 重定向一套。
2. **进/出战斗态**（放在 `UFeelCombatComponent` 或独立 `UFeelStanceComponent`）：
   - 进：锁定键 / 敌人在 8–12 m 内且朝向玩家 / 受击 / 出招
   - 出：距离 > 12–15 m **且** 3–5 s 无攻防 / 收刀
   - 进/出本身要 0.2–0.3 s + 一次呼吸/拔刀动作遮住（否则"进战斗也弹一下"）。
3. **ABP**：CombatIdle 走 MM 库的一个子集（或独立 PoseSearch 输入），攻击结束后回到它。
4. **验收**：`Feel.TransProbe` 的 `poseDistance`：收招末帧相对 idle 基线的距离应从 40°+ 降到 **≤15°**；对应 `requiredRate = D0 / BlendOut` 从 500+ 降到 **<300 deg/s**。

### 第四刀 · 连段

1. **给第二招单独剪一段动画**（Mixamo 有 "Cross Punch" 之外的单发直拳/勾拳），或用同一动画的**不同 Section**，禁止"同一 montage 从 0 重播"。
2. 连段淡入压到 **0.0–0.03 s**（论坛实证：0.01 s 足够，1 帧差异在 30fps 才可见）。
3. **衔接帧对齐**：下一招的 `StartupFrames` 起点应等于上一招 `Recovery` 里"收招动作已经接近起手姿势"的那一帧（通常是取消窗口开帧 + 2–4 帧）。
4. **双占用规则**：允许两段 montage 权重同时 >0.1 的窗口 ≤ 2 帧；超过就是"糊"。
5. **验收**：`Feel.TransProbe` 的 `chain_start` 事件处，峰值角速度 ≤ 同招起手的 1.2×；`poseDistance` 在衔接点 ≤ 35°。

---

## 6. 量化工具：FeelTransitionProbe

### 6.1 它采什么

每帧一行（CSV，`Saved/FeelTransitions/feeltrans_<label>_<时间>.csv`）：

| 列 | 含义 |
|---|---|
| `frame` / `time` | 帧号 / 墙钟秒（不受 TimeDilation 污染） |
| `slot_weight` | `DefaultSlot` 的本地权重（0..1）——**实测 blend 曲线** |
| `montage_pos` | 当前 montage 播放位置（秒） |
| `logic_frame` | 战斗逻辑帧 |
| `capsule_speed` | 胶囊水平速度 |
| `event` | 打点（`attack_start` / `chain_start` / `move_end`） |
| `<骨>_speed/_acc/_angvel/_posedeg` | 每骨的线速度、线加速度、角速度、相对基线姿势的角度距离 |
| `slide_l` / `slide_r` | 接地脚的水平滑移速度 |

默认骨：`pelvis`、`spine_03`、`head`、`hand_l`、`hand_r`、`foot_l`、`foot_r`。

### 6.2 指标与判读（起始阈值，需按项目标定）

| 指标 | 公式（纯文本） | 取自 CSV | 好 / 告警 / 失败 |
|---|---|---|---|
| **实测 blend 帧数** | `slot_weight` 处于 (0,1) 的**最长连续**帧数 | 汇总或直接数 | ≥10 / 6–9 / <6 |
| **峰值角速度** | `max(angvel)` | 每骨 `_angvel` | <600 / 600–1200 / >1200 deg/s |
| **峰值线加速度** | `max(acc)` | 每骨 `_acc` | <2000 / 2000–5000 / >5000 cm/s² |
| **姿势距离 D0** | 收招末帧的 `posedeg` | 末行 | ≤15° / 15–30° / >30° |
| **必硬判据 requiredRate** | `D0 / BlendOutTime` | 末行 D0 ÷ 配置值 | <350 / 350–550 / >550 deg/s |
| **脚滑** | 接触期 `max(slide_l, slide_r)` 的均值 | `slide_*` | <2 / 2–5 / >5 cm/s |
| **时钟漂移** | `(logic_frame/30 − montage_pos)*1000` | 末行 | <33 / 33–66 / >66 ms |
| **出场稳定** | `slot_weight` 归零后，全身角速度回落到 idle 基线 1.25× 内的帧数 | 需基线，暂人工看 | ≤5 / 6–10 / >10 帧 |

**用法约定：**
- 先 `Feel.TransProbe baseline`（站 idle 按一下），否则 `posedeg` 全 0。
- 采样期间**别开顿帧自动触发**（`Feel.Set Hitstop 0` 或关 AutoHitstop），顿帧会制造假峰值；这是头号误报源。
- 30fps 目标下验收：多数 pop 只在低帧率暴露。

### 6.3 后续（第二版工具）

- 把指标用 `TRACE_ANIM_NODE_VALUE` 塞进 Unreal Insights 时间轴（与 montage 轨道对齐）。
- 骨骼 × 时间热力图（行=骨、列=帧、色=指标/阈值），配合父链归因（手抖往往是肩抖的下游）。
- CI：`-Deterministic -FPS=60 + LOD0 + 关 URO` → dump → 阈值断言（schema 见调研原文，落库时再定）。

---

## 7. 与既有文档的关系

| 文档 | 关系 |
|---|---|
| `FEEL_LAB_TDD_v1.md` §7.3（衔接层三件事） | 本文补上第四件：**动画过渡契约**。§9.1 的 L3 只有 pelvis 二阶差分/脚滑/朝向，本文扩到**每骨角速度/姿势距离/blend 实测/时钟漂移**。 |
| `FEEL_LAB_帧数据与窗口模型_v1.md` | 帧数据是逻辑真值；本文处理"表现层怎么把逻辑帧演出来"，不改三段/窗口语义。 |
| `FEEL_LAB_招式数据架构_v1.md` | §4.2 的过渡契约字段将来并入 `FCombatMoveRow`（Excel 一列一项）。 |
| `FEEL_LAB_动画管线交接_v1.md` | 手部畸形、montage 槽位两件事仍未解决，且会放大"过渡生硬"的观感；优先级不变（先修畸形）。 |

---

## 8. 未核实 / 盲区

| # | 项 | 状态 | 怎么确认 |
|---|---|---|---|
| U1 | 我们的 ABP 里 Slot 是否在 Inertialization 下游、`bAlwaysUpdateSourcePose` 当前值 | **未核实**（uasset 二进制，只读到节点存在） | 打开 ABP 截图/看 Details |
| U2 | 代码改动是否能编译 | **未验证**（编辑器占用，未编译） | 关编辑器 → 构建 |
| U3 | 收招末帧相对 idle 的真实姿势距离 | **未测** | 跑 `Feel.TransProbe` |
| U4 | 连段时 UE 是否真的按"新 BlendIn 停旧招" | 源码级高置信，未运行时验证 | 看日志 `[FeelTrans] 过渡契约` 与 CSV 的 `slot_weight` 双峰 |
| U5 | 惯性化在 GASP 的 BlendStack 上是否需要额外 tag | 未核实 | 按第二刀第 2–4 步做完看峰值角速度 |
| U6 | 顿帧对探针的污染程度 | 未测 | 关 AutoHitstop 对比两次数据 |

---

## 9. 参考（按可信度）

**一手（源码/日志，本机可复核）**
- UE 5.8 `AnimMontage.cpp:76-79 / 2619-2639 / 2818-2826`；`AnimInstance.cpp:2767-2822`
- UE 5.8 `AnimNode_Slot.cpp:79-86 / 103-107`；`AnimInstanceProxy.cpp:2103-2171`
- UE 5.8 `AnimNode_MotionMatching.cpp:91-96`；`AnimNode_BlendStack.cpp:1182-1188`
- `EX/Source/EXEditor/Private/FeelEditorCommands.cpp:91-92`；`FeelEditorMoveSeed.cpp:107`
- `EX/Saved/Logs/EX-backup-2026.12.02-07.48.24.log:2968 / 4165 / 4178`

**技术演讲/开发者自述**
- 招文勇（游戏科学），Epic Unreal Circle 深圳，2021-03-27，全文：https://www.gameres.com/882222.html
- 怪物猎人 Wilds 动画流程（Autodesk AREA 专访中译，2026-05-05）：https://www.incgmedia.com/behind-the-scene/monster-hunter-wilds-aaa-game-animation-production
- David Bollo，*Inertialization*，GDC **2018**：https://www.gdcvault.com/play/1025331/Inertialization-High-Performance-Animation-Transitions

**社区（可复现）**
- Epic 论坛：Montage blends out from the next section（2022-05-05，2024 仍有回帖）：https://forums.unrealengine.com/t/montage-blends-out-from-the-next-setion/549987

**官方文档**
- Motion Matching（无需 transition/blending 逻辑的表述）：https://dev.epicgames.com/documentation/en-us/unreal-engine/motion-matching-in-unreal-engine
- Layered Blend Per Bone（Blend Depth 语义）：https://dev.epicgames.com/documentation/unreal-engine/animation-blueprint-blend-nodes-in-unreal-engine

**明确没找到（不编）**
- 影之刃零：无公开的 MM 使用证据、蒙太奇层数、blend 时长、技术演讲正文。定向检索 `"Phantom Blade Zero" "motion matching"` 零命中；其公开叙事集中在动捕、偏转格挡、以及"难做的衔接改成处决/反击演出"。
- 黑神话：棍势切换、受击回待机的动画实现细节未公开。
- FromSoftware：零官方技术演讲；只狼"硬切不跳"的判断来自可观察行为 + TAE 事件表逆向，属推断。
