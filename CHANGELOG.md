# CHANGELOG — EX UI 系统(每次改动记录)

> 约定(2026-09-29 定):本工程一切新文件/类/资产命名用 **EX** 前缀,**禁用 My** 前缀。
> 引擎知识(CommonUI/Lyra 锚点、纠错记录)只读参照 `C:/UEProject/LyraStarterGame/HANDOFF-MYUI.md`,不回写。

> **2026-12-05 事故记录**：本文件在当日 22:51 被 agent 的"整文件重写"误截断，原有约 430 行历史中
> (33) 及更早的条目（约 380 行）未能恢复。下面 (36)(35) 为逐字保留，(34) 只保留了标题与部分正文。
> 若本机有卷影副本 / OneDrive 历史版本，请优先从那里恢复完整文件。

## 2026-12-10（M4 · Hitbox / Hurtbox & Combatant）— 统一伤害盒 + 部位受击盒与三段式伤害管道 + 可反击敌兵 + 14/14 自动化测试

- **统一伤害盒与阵营体系（`FeelHitTypes` / `UFeelHitboxComponent`）**：玩家与敌兵共用同一空间扫掠组件，支持三层扫掠优先级（`UCombatHitSweepData` 离线烘焙段 > `WeaponEquipComponent` / 自定义刀刃跨帧子步防穿模扫掠 > 表驱动前方胶囊兜底）、帧率无关每目标计数去重（`MaxHitsPerTarget` + `MinRehitInterval` + `ActiveWindowSeq` 回调重入守卫）、阵营友伤过滤（`EFeelCombatTeam`）与 `Feel.DebugHitbox 0/1` 彩色 Debug 线框可视化；`AdvanceMove` 增加 100ms 单帧 `DeltaTime` 钳制防卡顿跳段。
- **部位受击盒与三段式伤害管道（`UFeelDamageableComponent` / `UGE_HealthChange`）**：新增 `FFeelHurtboxPart`（按 `BoneName`/`ComponentName` 乘算部位伤害与削气倍率，未配回退整身胶囊）、四向相对受击方向 `EFeelHitDirection`、`FFeelDamageContext` 与 `Precalculation → Pretake → Taken` 三段式钩子、`State.Combat.IFrame` 无敌帧统一拦截；默认使用原生 `UGE_HealthChange` 并自动校验蓝图覆盖 GE 避免空属性静默 0 伤；`FCombatMoveRow` 新增表驱动 `Damage` 与 `GuardQiDamage` 列。
- **架构化敌方战斗体（`AFeelEnemyCharacter`）与升级木桩（`AFeelTrainingDummy`）**：敌兵基类完全复用与玩家一致的 `UEXCharacterMovementComponent` 策略栈、`ASC + UFeelAttributeSet(Health/Qi)`、`UFeelDamageableComponent`、`UFeelHitboxComponent` 与 `UGA_GuardBreak`，支持前摇预警（黄）→ 真实 3D 刀刃扫掠（红）→ 被精防弹反硬直（紫）与头顶 3D 实时状态牌；新增 `Feel.SpawnEnemy` / `Feel.EnemyAutoAttack` / `Feel.ResetEnemies` 调试命令。
- **验证**：新增 `EX.3C.Hitbox.SweepDedupTeamAndIFrame`、`EX.3C.Hurtbox.BodyPartsAndThreeStagePipeline` 与 `EX.3C.Combatant.EnemyRealHitboxVsPlayerParryAndBlock`，全套 `-NullRHI` 自动化测试扩展至 **14 / 14** 全绿通过。

## 2026-12-10（M4 · 阶段 G）— 薄壳 GAS 战斗能力全闭环（预测攻击 / 格挡耗气 / 120ms 精防 / 破防硬直 / 命中回气）

- **原生标签与 GE 集合**：`EXInputTags` 增 `EX.Input.Block / Parry`；`FeelGameplayTags` 增 `Ability.Combat.*` 与 `Event.Combat.GuardBreak / ParrySuccess`；`FeelQiEffects` 新增基于 UE 5.8 `UTargetTagsGameplayEffectComponent` 的 `UGE_QiDrainBlocking`（Infinite + 0.2s 周期耗气）、`UGE_ParryWindow`（120ms Duration）与 `UGE_GuardBreak`（1.5s Duration，绝不写血量）。
- **四项薄壳 GA（`Source/EX/Feel/Combat/Abilities/`）**：
  - `UGA_FeelAttack`（LocalPredicted + `bRetriggerInstancedAbility`）：前置只读门禁保原子性，连段重入防误中止，向 `SpendConfigured` 透传真实 `FPredictionKey`，外部取消/破防/服务端预测回滚对称中止招式；
  - `UGA_FeelBlock`（LocalPredicted）：应用周期耗气 GE 并向 `UEXCharacterMovementComponent` 压入 `FeelBlock(Priority=40)`；
  - `UGA_FeelParry`（LocalPredicted）：开启 120ms 精防窗口，阻断重叠点按；
  - `UGA_GuardBreak`（ServerInitiated）：响应 `UFeelAttributeSet::PostGameplayEffectExecute` 气归零派发的 `Event.Combat.GuardBreak`，自动取消格挡/攻击/精防并压入 `FeelGuardBreak(Priority=100)` 锁死策略。
- **命中回气与受击裁决**：`FCombatMoveRow` 新增 `QiGainOnHit`（默认 `10`），`UFeelCombatComponent::ResolveHit` 仅在权威端确认命中后回气（被精防不回气）；`UFeelDamageableComponent::ApplyHit` 返回 `EFeelHitOutcome` 并严格遵守精防 120ms 免伤免耗气削敌气（统一走 `UGE_QiChange`）与“同帧先判格挡耗气/破防再结算伤害”；`AEXSandboxCharacter` 挂载 `UFeelDamageableComponent` 与 `Feel.Block / Feel.Parry / Feel.SimIncomingHit` 调试命令；`AEXPlayerState` 权威幂等授予 4 项默认能力。
- **验证**：新增 3 项阶段 G 无头测试（`BlockDrainAndGuardBreak` / `ParryShredsAttackerQi` / `QiReserveFloorAndGainOnHit`），全套 `EX.3C+EX.Feel` 共 **11 / 11** 自动化测试通过。

## 2026-12-10（M3）— 3C 端到端接线（Tag 状态总线 / CMC 实机接管 / CombatBias 相机 / 剥离 DebugHarness）

- **3C 状态总线（`FeelGameplayTags`）**：新增原生标签 `State.Combat.Attacking / Dodging / Blocking / ParryWindow / GuardBroken / RotationLocked`，由 `UFeelCombatComponent` 维护本地镜像严格对称同步至 ASC。
- **自定义 CMC 实机接管**：`AEXSandboxCharacter` 构造通过 `SetDefaultSubobjectClass<UEXCharacterMovementComponent>` 替换默认 CMC；`UFeelCombatComponent` 攻击与闪避自动压入/弹出 `FeelCombat(60)` 与 `FeelDodge(80)` 策略。
- **CameraModeStack 集成与热切**：新增 `UEXCameraMode_CombatBias`（由 ASC `State.Combat.Attacking` 自动驱动 FOV 80°↔84° 平滑混合）；`AEXSandboxCharacter` 挂载 `UEXCameraComponent` 并提供 `EX.Camera.UseModeStack 0/1` 热切对比 GASP 蓝图相机与自研模式栈。
- **组件瘦身**：新增 `UFeelDebugHarnessComponent` 承接 CSV 采集导出与 DebugCamera，挂载于 `AEXSandboxCharacter`，`FeelCombatComponent` 保留薄转发兼容。
- **验证**：UBT 221/221 编译通过；`UnrealEditor-Cmd -NullRHI` 运行 `EX.3C+EX.Feel` **8 / 8 全部通过（`EXIT CODE: 0`）**，含端到端集成测试 `EX.3C.Integration.TagBusDrivesCameraAndCMC`。

## 2026-12-10（续）— 3C v2 终极架构落地（CameraModeStack / 策略栈 CMC / 预输入回查 / 7/7 自动化测试）

- **架构升级**：升级 `Docs/EX_3C与动作战斗架构总览_v1.md` 至 v2，系统补齐 5 层 3C 闭环、CameraModeStack、自定义 CMC 策略栈、Tag-Driven 状态总线与 M1–M4 路线图。
- **蓝图守卫修复（MCP）**：通过 `unreal-mcp` 将转向锁守卫迁入 `SandboxCharacter_CMC::UpdateRotation_PreCMC` 函数入口，在 `IsRotationLocked()==true` 时显式写入 `bUseControllerDesiredRotation=false` 与 `bOrientRotationToMovement=false`，还原 `EventGraph` 直连并编译保存落盘。
- **CameraModeStack（`Source/EX/Camera/`）**：新增 `EXCameraTypes`、`UEXCameraMode`、`UEXCameraModeStack`、`UEXCameraMode_ThirdPerson`（含防穿墙瞬时缩进+平滑回弹）、`UEXCameraMode_LockOn`（消费 `UFeelFocusComponent` 并保留 `0.05°` 玩家抢权 + `0.25s` 迟滞）、`UEXCameraComponent`。
- **自定义 CMC（`Source/EX/Character/EXCharacterMovementComponent`）**：新增 `EEXRotationPolicy` / `FEXMovementPolicy` 与优先级策略栈（`PushMovementPolicy` / `PopMovementPolicy`），单一入口驱动 `PhysicsRotation`、`GetMaxSpeed` 与 `ScaleInputAcceleration`。
- **轻量预输入缓冲 & 纯 Tag 路由**：`FFeelTuning` 新增 `PreInputBufferSeconds`（默认 `0.15s`），`FeelCombatComponent::RedeemFromTracePreInput` 在取消/Combo 窗口开启首帧回查 `FEXInputTrace` 并升级结局保持 G4 守恒；解除 `FeelInputActionIdForTag()` 硬编码静默丢弃。
- **自动化验证**：新增 `Source/EX/Feel/Core/Tests/EX3CArchitectureTest.cpp` 6 组无假桩测试；UBT 218/218 编译通过，`UnrealEditor-Cmd -NullRHI` 运行 `EX.3C+EX.Feel` **7 / 7 全部通过（`EXIT CODE: 0`）**。

## 2026-12-10 — Git 建仓 + 3C/输入/GAS 架构审查与缺陷修复 + 面试展示方案升级

- **Git 建仓**：初始化 `EX` 仓库并推送至 Public 仓 `https://github.com/YAngsy251925/EX-FeelLab`（排除 4.1GB 第三方二进制资产与本机 MCP/IDE 配置）。
- **战斗仲裁修复（`FeelCombatComponent`）**：`ExecuteMove` 重构为“Phase 1 全量只读门禁 → Phase 2 状态切换与蒙太奇播放”，修复连段气不足时腰斩当前轻击与双倍递增 `RejectedIntentCount` 破坏 G4 守恒式的阻断缺陷；接入 `UFeelFocusComponent::GetAimDirection()` 闭合锁定瞄准 3C 链路；暴露 `BlueprintPure` `IsRotationLocked()` / `IsMoveActive()` 解耦动画 RootMotion；清除 `Feel.DiagRotation` 临时刷屏日志。
- **输入层硬化（`EXInputSubsystem` / `EXPawnInputComponent`）**：修复 `BlockMove`/`UnblockMove` 引用计数错位导致的永久锁移动 bug；`PopInputMode` 增加句柄防重放校验；`RebuildActionSet` 解绑清理 `CurrentValues`/`PressSeqs` 并补发 `Canceled` 边沿，内部表统一改用 `TObjectKey` 防 GC 悬空；`RegisterAgent`/`UnregisterAgent` 隔离 `ActiveAgent` 归属；`EXPawnInputComponent` 增加配置与双向查找缓存并覆盖切换至非本地控制器注销。
- **GAS 与联机前置硬化（`EXPlayerState` / `EXSandboxCharacter` / `FeelAttributeSet` / `FeelQiComponent`）**：`EXSandboxCharacter` 改经 `GetPlayerState()` 取 ASC 支持 SimulatedProxy；`AEXPlayerState` 提频至 `100Hz` 并统一初始化/钳制 `Qi`；`FeelAttributeSet` 补 `PreAttributeBaseChange`、降上限同步钳制与重入安全广播；`FeelQiComponent` 关闭每帧 Tick（事件驱动刷新调试 HUD）、增加 `FPredictionKey` 权威校验并严谨化 `ResolveEffectMagnitude`。
- **其他**：修复 `EXHud.cpp` 在 Unity Build 下的 `TAG_EX_UI_LAYER_MENU` 重复定义；标记 `FeelTableRows.h` 零引用僵尸列 `TurnRateScale`/`TurnDegPerSec` 为 Deprecated。
- **验证**：UBT `EXEditor Win64 Development -NoHotReload -DisableUnity` 212/212 全部通过（`Result: Succeeded`）。
- **文档升级**：新增 `README.md` 与 `Docs/EX_3C与动作战斗架构总览_v1.md`，修订 `FEEL_LAB_气与资源架构_v1.md`（v1.1）与 `EX_输入架构_v3_统一输入框架_技术方案.md`（v3.1）。

## 2026-12-05 — P2 收尾（删路由器 + 静默分支补日志）

- **删除**：`Feel/Input/FeelInputRouter.h/.cpp` 移出源码（`Saved/Backup/InputV3/P2/Removed/`）；`FeelCombatComponent` 清掉 include、前向声明、`InputRouter` 成员、`CVarInputSource`（`Feel.Input.Source`）、`BeginPlay` 旧分支、`EndPlay` 退订、`ResolveWorldMoveDir`/`ResolveRawMoveInput` 旧分支、`DebugInjectAttack` 开关判断。
- **补日志（D-07 静默失败）**：`OnInputIntent` 两处只计数不打日志的拒绝分支现在各打一条 Display——`[FeelCombat] 起手被拒：%s（没有匹配到可起手的招，第 %d 帧）`、`[FeelCombat] 取消被拒：%s 第 %d 帧（窗口内没有匹配该输入的招）`。起因：A2-1 开局连按里 11 次按下列 3 出招 + 7 拒绝 + 1 次无任何结局。
- **审计**：`NewObject<UInputAction>` / `NewObject<UInputMappingContext>` 在 Source 下 0 处；`AddMappingContext(` 只剩子系统 1 处 + 4 个控制器类各 2 处（P5 处理）；Source 下无 `FeelInputRouter` / `Feel.Input.Source` 引用。
- **验证**：`EXIT=0` / `Result: Succeeded`；收尾版 PIE `已注册 Agent（配置 1 份，新增 IMC 2 个）` + `动作集合重建：绑定 21`，`LogEXInput` 的 Warning/Error 均为 0。
- **已知遗留**：`SandboxCharacter_CMC` 的 CDO 仍序列化一个旧的 `InputAgent` 子对象，重启后仍会打 `LogLinker: Warning: Unable to load InputAgent … because its class (EXInputAgentComponent) does not exist`。功能无影响（C++ 构造函数在新实例上重建 `UEXPawnInputComponent`，注册与绑定正常）；`compile_blueprint + save_assets` 清不掉，需要在蓝图 Components 面板删除该条目，或接受这条无害警告。

## 2026-12-05 — P2 归属与分发（代码部分）

- **新增**：`Input/EXInputConfig.h/.cpp`（InputTag↔IA 两张表 + IMC/优先级）、`Input/EXPawnInputComponent.h/.cpp`（Pawn 级声明与注册、同帧监听分发）。
- **子系统**：新增 `RegisterAgent`/`UnregisterAgent`（只移除自己加的 IMC）、`ActiveAgent` 分发、`GetValue2D`；边沿事件现在会带着 `InputTag` 同步交给监听者。
- **战斗层**：`UFeelCombatComponent` 增加 `OnInputEvent` 适配层（`FEXInputEvent` → `FFeelInputIntent`，只消费 Started）；`BeginPlay` 按 `Feel.Input.Source` 选择 Agent 或旧路由器；`ResolveWorldMoveDir`/`ResolveRawMoveInput` 按同一开关读子系统或路由器；`DebugInjectAttack` 改走 `InjectInputForAction`（失败回退直接构造意图）。
- **沙盒角色**：`AEXSandboxCharacter` 构造时创建 `InputAgent`，`DefaultInputConfig` 指向 `/Game/Input/IC_Sandbox`。
- **删除**：`UGameHelperStatics::GetMoveInputScale`（内部转发到组件方法，蓝图无引用）。
- **编译**：`EXIT=0`，`Result: Succeeded`，仅引擎自带 `GetMovementBase` 弃用警告。
- **回滚**：`Feel.Input.Source 0` 回到旧路由器（不用重编译）；备份在 `Saved/Backup/InputV3/P2/`（13 个文件）。
- **待办（同一轮必须一起做）**：建 `/Game/Input/IA_Feel_Light`、`IA_Feel_Heavy`、`IA_Feel_Dodge`、`IMC_Feel`、`IC_Sandbox`；删 `SandboxCharacter_CMC` SetupInput 里的 `AddMappingContext(IMC_Sandbox)` 节点并编译保存蓝图。资产未建之前不要进 PIE（左键/Shift 打不出招）。

## 2026-12-05 — P0 基线 + P1 输入时间轴（EX 输入架构 v3）

- **P0（无改动，只观测）**：5 次 PIE，结果写回 `Docs/交接_输入架构与帧数据_2026-12-05.md` §3。关键实测：玩家挂载各 1 次；`Attack.Light` 39 次全为「总 30 帧」；无通知回退 3 条；顿帧缓冲 4 组成对（意图已缓冲→第 11/13 帧兑现），过期 0；取消窗口外拒绝 86 条；`Feel.CodeMoveLock 0` 位移 339/483 cm、`1` 为 5.11 cm；27 个蓝图图里 4 个 `AddMovementInput` 的 `bForce` 全 false；`t.MaxFPS` 可用。
- **文档纠错**：`SandboxCharacter_CMC` 父类已是 `AEXSandboxCharacter`（交接 §0/§5 待办 1 过时）；站架不是坏的，`DefaultGame.ini:10 CombatStance=0` 主动关闭。
- **P1 新增**（`Source/EX/Input/`，不改任何现有文件）：`EXInputTags`（17 个原生标签）、`EXInputTypes`（记录/事件/结局/句柄/监听者）、`EXInputTrace`（256 槽环形时间轴）、`EXInputSubsystem`（`PlayerControllerChanged` 绑/解绑、动作集合重建、四个边沿处理、`EX.Input.Trace`、`EX.Input.DumpMappings`）。
- **编译修**：5.8 的 `UEnhancedPlayerInput::GetAppliedInputContextData()` 是 protected（`EnhancedPlayerInput.h:148` 之后），改用公开的 `GetEnhancedActionMappingsView()`（`:146`），并把 `RebuildActionSet` 同时挂到 `ControlMappingsRebuiltDelegate`；方案 §4.4.1 第 1 步与附录 A 第 16 行已同步修正。
- **运行验证**：PIE 里绑定日志 `动作=0`（IMC 尚未加入），第 182 帧 `IMC_Sandbox`/`IMC_Feel` 加入 + `控制映射已重建` 后 `动作集合重建：绑定 21，可用 21`——没有任何轮询。
- **A1 验收**：A1-1/2/3/4/6 通过（`#1 IA_Feel_Light Started→#2 Completed`；`#5 IA_Sprint` 与 `#6 IA_Feel_Dodge` 同帧 49575；`#97 IA_Move Started→#102 Completed 按住=0.667`；Seq 连续、帧单调）。A1-5 部分：出招/拒绝/位移形态一致，顿帧缓冲与移动取消无样本。
- **待办**：P0 未证三项（开局 10 连按、`t.MaxFPS` 60/120、多窗口）。

## 2026-10-11(36)— GitHub 发布完成:YAngsy251925/UiFocusDebugger v1.0.0 上线

- **发布**:https://github.com/YAngsy251925/UiFocusDebugger 公开仓库+main 推送(2 提交)+topics(unreal-engine/unreal-engine-5/debugging-tools/umg/commonui/ai-agents/gamepad)+**v1.0.0 Release**(完整英文发布说明)。LICENSE 版权人与 .uplugin CreatedBy/CreatedByURL 均填 GitHub 身份。
- **gh 认证链坑(全程实录)**:①用户给的 token 只有 repo scope,`gh auth login` 拒收(强制要求 read:org)→**GH_TOKEN 环境变量绕过**,api 调用全通;②`gh repo create --push` 的 git push 阶段 "Connection was reset"(直连被重置)→**本地代理 127.0.0.1:7897 单次 `-c http.proxy` 注入**(不动全局配置);③git push 不认 GH_TOKEN→**token 注入 URL 的 insteadOf 单次参数**推送成功,推送后核实 token 未残留任何 config。
- **安全事项**:**用户在对话里贴了明文 token——已提醒发布后撤销**;建议到 github.com/settings/tokens 删掉重建 30 天新 token 供下次推送用(或届时重新走一次授权流)。
- **待办**:①PIE 回归(反射桥信息栏验证)仍未做——首个 issue 前建议完成;②真实 PIE 叠加层截图可补进 README 顶部(现无图)。

## 2026-10-11(35)— 发布渠道决策:放弃 Fab 改 GitHub;插件仓库初始化

- **用户决策**:不在 Fab 上架(免税务/协议流程),改 GitHub 公开仓库发布。Fab 物料(listing 文案/封面占位/源码 zip)保留在 D:/ZcodeUEProject/UiFocusDebuggerPublish/ 备用。
- **仓库**:`SharedPlugins/UiFocusDebugger` git init(main 分支)+ 首个提交 21 文件(.gitignore 生效,Binaries/Intermediate 不入库);README License 节 TBD→MIT。
- **待办**:用户终端跑 `gh auth login`(交互式,agent 环境跑不了)→ agent 取用户名填 LICENSE 版权人/.uplugin VendorName → `gh repo create UiFocusDebugger --public --source . --push` + 设置 description/topics。

## 2026-10-11(34)— RunUAT BuildPlugin 裸环境打包通过(=Fab 审核场景实测),修三个潜伏包含问题（**仅存片段**）

- **里程碑**:`RunUAT.bat BuildPlugin`(powershell 调用)在无工程上下文、**非 unity 编译**、无 CommonUI 的裸环境 BUILD SUCCESSFUL,产物落 `D:/ZcodeUEProject/UiFocusDebuggerPackage/`(Binaries+Intermediate+Source+uplugin)。这同时是"零插件依赖"合规主张的实证。

<!-- 以下为 (34) 之后丢失的历史条目：(33) 市场合规…、(32) 发布审查落地…、(31) 及更早，约 380 行。 -->
