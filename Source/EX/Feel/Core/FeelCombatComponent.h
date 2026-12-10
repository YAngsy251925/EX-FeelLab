// Feel Lab — 战斗仲裁层（输入意图 → 招式执行 → 表现）
//
// 分层（与 Docs/FEEL_LAB_输入架构_v1.md 对应）：
//   UEXPawnInputComponent（Pawn 级声明）/ UEXInputSubsystem（收集层：设备、时间戳、门控、广播）
//        │ 同帧同步回调
//        ▼
//   UFeelCombatComponent（仲裁层：状态机、窗口、优先级、缓冲寿命）
//        │ 只发两种请求
//        ▼
//   动画层（Montage + 过渡契约）
//
// 铁律：
//   · 输入在这一帧到达，就在这一帧出招（不再 bPendingLogic 排到下一 Tick）
//   · 缓冲有寿命（MaxBufferFrames），过期要计数；未兑现的输入不能静默消失
//   · 状态是显式枚举，不用 bool 拼
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "GameplayPrediction.h"
#include "Feel/FeelTypes.h"
#include "Feel/Data/FeelTableRows.h"
#include "Feel/Data/FeelMoveTiming.h"
#include "Feel/Debug/FeelDebugHarnessComponent.h"
#include "Feel/Input/FeelInputTypes.h"
#include "Input/EXInputTypes.h"
#include "FeelCombatComponent.generated.h"

class UAnimMontage;
class UEXPawnInputComponent;
class UEXInputSubsystem;
class UFeelHitboxComponent;
struct FFeelHitReport;
struct FEXInputEvent;
enum class EEXInputOutcome : uint8;

/** 一段新招式开始（连段中每段各触发一次）。装备层用它驱动拔剑，不轮询。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnFeelMoveStarted, FGameplayTag, MoveTag);

/** 招式即将开始，监听者可否决（bReady=false 表示等拔剑）。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnFeelMoveStarting, FGameplayTag, MoveTag, bool&, bReady);

/** 招式链结束、转向约束归还（取消/播完/组件销毁）。装备层用它启动收剑计时。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnFeelMovePolicyRestored);

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelCombatComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UFeelCombatComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** 输入层入口：路由器在按键那一刻同步调用。空闲时**同帧**出招；窗口中按规则取消/缓冲/拒绝。 */
	void OnInputIntent(const FFeelInputIntent& Intent);

	/** 输入层适配层：把 FEXInputEvent 转成 FFeelInputIntent，再交给 OnInputIntent（P2 起使用） */
	void OnInputEvent(const FEXInputEvent& Event);

	/** 调试/自动化：注入一次"轻攻击"意图（等价于按一下左键），供 PIE 基线与回归脚本使用 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Debug")
	void DebugInjectAttack();

	// ---- 验收脚本（A4）：帧精确注入 ----
	// 手按无法复现"第 N 逻辑帧按下"，A4-1/2/3/5/7/9 需要确定性时序，所以给一条调试通道。
	// OnHitstopBegin=true 时忽略 MoveFrame，在顿帧刚开始那一刻注入（A4-5/A4-8）。

	/** 排一次脚本按下：下一招的第 MoveFrame 逻辑帧（或顿帧开始）注入 */
	void ScheduleScriptedPress(const FGameplayTag& Tag, int32 MoveFrame, bool bOnHitstopBegin);

	void ClearScriptedPresses();
	void DumpScriptedPresses() const;

	/**
	 * 验收脚本：EX/Saved/A4Script.txt 存在时，BeginPlay 后按脚本注入。指令见 .cpp 注释。
	 * 只在调试里用；文件不存在则完全不做事。
	 */
	void LoadA4Script();

	/** 打印最近 16 条战斗输入边沿与结局（与 EX.Input.History 同源，便于无控制台时看日志） */
	void DumpInputHistory() const;

	/**
	 * 一键基线（自动化/CI）：抓基线 → 采集 → 出招×3（第 2、3 次落在取消窗口）→ 停采并写 CSV。
	 * 手按的时序不可复现，P2/P4 的回归必须能用同一条命令跑两遍再对比。
	 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Debug")
	void ScheduleAutoTest(float DelaySeconds = 0.1f);

	// ---- 战斗待机（combat stance）----
	// 招式结束回"战斗站架"而不是 GASP 的松散 idle：这是把收招姿势距离 D0 压下来的唯一办法
	// （只调 blend 时长治不了"回错 idle"）。业界范式①：攻击只回 combat idle，移动才回 locomotion。
	UPROPERTY(EditAnywhere, Category = "Feel|Stance")
	bool bCombatStance = true;

	UPROPERTY(EditAnywhere, Category = "Feel|Stance")
	FString StanceMontagePath = TEXT("/Game/Feel/Montage/AM_Q_SwordIdle.AM_Q_SwordIdle");

	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> StanceMontage = nullptr;

	UFUNCTION(BlueprintPure, Category = "Feel|Stance")
	bool IsInStance() const { return bInStance; }

	void EnterStance();
	void ExitStance(float BlendOut, const TCHAR* Reason);

	/** 等玩家 Possess 后再进站架；最多重试 5 秒 */
	void TryEnterStanceIfPlayer();
	FTimerHandle StanceTimerHandle;
	int32 StanceRetryCount = 0;

	// ---- 闪避（Shift 短按）----
	// 闪避与冲刺共用 Shift：输入层按按住时长分流，短按只闪避、长按闪避后接冲刺。
	// 留空 = 不播 montage（当前默认）：重定向姿势修好前，闪避只做位移。
	// 填上资产路径就会播，混合参数用下面两个。
	UPROPERTY(EditAnywhere, Category = "Feel|Dodge")
	FString DodgeMontagePath;

	UPROPERTY(Transient)
	TObjectPtr<UAnimMontage> DodgeMontage = nullptr;

	UPROPERTY(EditAnywhere, Category = "Feel|Dodge")
	float DodgeBlendIn = 0.06f;

	UPROPERTY(EditAnywhere, Category = "Feel|Dodge")
	float DodgeBlendOut = 0.15f;

	/** 闪避位移速度（cm/s）。没有 montage 时，这是唯一能看见的效果。 */
	UPROPERTY(EditAnywhere, Category = "Feel|Dodge")
	float DodgeSpeed = 700.f;

	/** 闪避状态持续时长（秒） */
	UPROPERTY(EditAnywhere, Category = "Feel|Dodge")
	float DodgeDuration = 0.28f;

	UFUNCTION(BlueprintPure, Category = "Feel|Dodge")
	bool IsDodging() const { return bDodging; }

	/** 闪避：播 AM_Q_Dodge（带根运动的翻滚）。招式进行中不打断。 */
	void TryDodge(const FFeelInputIntent& Intent);
	void FinishDodge();

	UPROPERTY(Transient)
	bool bDodging = false;

	FTimerHandle DodgeTimerHandle;

	// ---- 调试相机（已剥离至 UFeelDebugHarnessComponent，此处保留薄转发兼容）----
	void SpawnDebugCameraIfNeeded();
	void UpdateDebugCamera();


	// ---- 对外查询（调试面板 / 控制台 / 探针）----
	UFUNCTION(BlueprintPure, Category = "Feel")
	bool HasReceivedAttackInput() const { return AttackPressCount > 0; }

	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetAttackPressCount() const { return AttackPressCount; }

	/** 当前招式进行到第几帧；未出招时为 -1 */
	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetCurrentMoveFrame() const { return bMoveActive ? CurrentFrame : -1; }

	/** 本段招式起手时锁定的朝向（yaw）。供角色层/诊断使用 */
	UFUNCTION(BlueprintPure, Category = "Feel")
	float GetLockedYaw() const { return LockedYaw; }

	/** 当前是否处于招式执行中 */
	UFUNCTION(BlueprintPure, Category = "Feel")
	bool IsMoveActive() const { return bMoveActive; }

	// ---- 阶段 G：薄壳 GAS 能力接口（供 GA_FeelAttack / 格挡 / 精防 / 控制台使用）----

	/** 激活薄壳格挡能力（GA_FeelBlock：无限周期耗气 + State.Combat.Blocking） */
	UFUNCTION(BlueprintCallable, Category = "Feel|GAS")
	bool StartBlock();

	/** 退出格挡（结束 GA_FeelBlock，移除周期耗气 GE 与 CMC 策略） */
	UFUNCTION(BlueprintCallable, Category = "Feel|GAS")
	void StopBlock();

	/** 触发 120ms 精防窗口（GA_FeelParry：Duration GE 授予 State.Combat.ParryWindow） */
	UFUNCTION(BlueprintCallable, Category = "Feel|GAS")
	bool TryParry();

	UFUNCTION(BlueprintPure, Category = "Feel|GAS")
	bool IsBlocking() const;

	UFUNCTION(BlueprintPure, Category = "Feel|GAS")
	bool IsInParryWindow() const;

	UFUNCTION(BlueprintPure, Category = "Feel|GAS")
	bool IsGuardBroken() const;

	/** 供 UGA_FeelAttack::ActivateAbility 在预测窗口内执行真正出招与带 PredictionKey 的扣气 */
	bool ExecuteMoveInternal(const FGameplayTag& MoveTag, const FFeelInputIntent& Intent,
		FPredictionKey PredictionKey, FString* OutRejectReason = nullptr, bool bSkipReadOnlyGates = false);

	/** 外部取消/破防/服务端预测回滚时对称中止当前招式 */
	void AbortActiveMove(const TCHAR* Reason);

	/** 供 UGA_FeelAttack 取出由 ExecuteMove 同步派发的待执行招式请求 */
	bool ConsumePendingAbilityAttack(FGameplayTag& OutMoveTag, FFeelInputIntent& OutIntent);
	void ReportPendingAbilityAttackResult(bool bExecuted, const FString& RejectReason);
	bool IsRetriggeringAttackAbility() const { return bRetriggeringAttackAbility; }
	uint64 GetMoveSessionId() const { return MoveSessionId; }
	FGameplayTag GetDefaultEntryMoveTag() const { return ComboEntryTag.IsValid() ? ComboEntryTag : ActiveMoveTag; }

	/**
	 * 朝向是否应被战斗层锁定（供角色蓝图 UpdateRotation_PreCMC 做单一守卫，
	 * 将"攻击期禁止跟随相机转向"与动画资产是否勾选 RootMotion 彻底解耦）。
	 */
	UFUNCTION(BlueprintPure, Category = "Feel")
	bool IsRotationLocked() const { return bMoveActive; }

	/** 任意一段招式开始时广播（ExecuteMove 里触发，同帧、出招后） */
	UPROPERTY(BlueprintAssignable, Category = "Feel")
	FOnFeelMoveStarted OnMoveStarted;

	/** 出招前的否决点：拔剑未完成时装备层把 bReady 置 false，自己接下请求 */
	UPROPERTY(BlueprintAssignable, Category = "Feel")
	FOnFeelMoveStarting OnMoveStarting;

	/** 招式链结束：装备层监听它启动收剑计时 */
	UPROPERTY(BlueprintAssignable, Category = "Feel")
	FOnFeelMovePolicyRestored OnMovePolicyRestored;

	/** 装备层拔剑完成后调用：按被推迟的那一招重新出招（不走输入层，直接 ExecuteMove） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Weapon")
	void ResumeDeferredMove(const FGameplayTag& MoveTag);

	/**
	 * 是否允许「未持剑时按攻击 → 记为待兑现，拔完自动出招」。
	 * 默认关闭：收刀状态按攻击只拔刀，不出招、不进延迟队列。
	 * 关闭时 ExecuteMove 在 OnMoveStarting 被判否后直接失败返回，不记 PendingWeaponCount。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	bool bAllowWeaponDefer = false;

	/** 因等拔剑而被推迟的出招次数（调试用） */
	UPROPERTY(VisibleInstanceOnly, Category = "Feel|Debug")
	int32 PendingWeaponCount = 0;

	/** 因武器未就绪（未持剑 / 拔刀中）被否决的出招次数（调试用，与"表里没有"区分） */
	UPROPERTY(VisibleInstanceOnly, Category = "Feel|Debug")
	int32 WeaponDeniedCount = 0;

	/** 被等拔剑推迟的那一下的原始意图（含输入层 Seq 与按下帧）：兑现时用它回写结局与 A1 */
	FFeelInputIntent DeferredWeaponIntent;
	FGameplayTag DeferredWeaponMoveTag;
	bool bHasDeferredWeaponIntent = false;

	/** 显式状态（Idle / Startup / Active / Recovery / Hitstop） */
	UFUNCTION(BlueprintPure, Category = "Feel")
	EFeelCombatState GetCombatState() const { return CombatState; }

	/** 是否处于顿帧（探针/面板用它排除伪影帧） */
	UFUNCTION(BlueprintPure, Category = "Feel")
	bool IsInHitstop() const { return HitstopTimeRemaining > 0.f; }

	/** 最近一次出招的 A1：输入帧 → 逻辑帧（0 = 同帧） */
	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetLastInputToLogicFrames() const { return LastInputToLogicFrames; }

	/** 最近一次顿帧实际停了几帧（60Hz） */
	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetLastHitstopFrames() const { return LastHitstopFrames; }

	/**
	 * 现在能不能被指定强度的打断（空闲 → 永远 true）。
	 * 这是"打断分级"的唯一判据：位移取消、闪避取消、以及蓝图里的跳跃门控都读它。
	 * 蓝图用法：IA_Jump → CanInterrupt(Weak) 为真才 Jump。
	 */
	UFUNCTION(BlueprintPure, Category = "Feel|Interrupt")
	bool CanInterrupt(EFeelInterruptKind Kind) const;

	/** 同上，但给出可读原因（日志/调试面板用） */
	bool CanInterrupt(EFeelInterruptKind Kind, FString& OutReason) const;

	/** 弱打断的放开帧：招式数据里 MoveCancel 对应的取消点 */
	int32 GetWeakInterruptFrame() const;

	/** 当前招式行（来自 DataTable；调试面板要用窗口范围） */
	const FCombatMoveRow* GetActiveMove() const { return ActiveMove; }

	/** 本招的运行时时间轴（起手时由蒙太奇通知推导；调试面板读它而不是表） */
	const FFeelMoveTiming& GetActiveTiming() const { return ActiveTiming; }

	/** 解析后的顿帧触发帧（运行时覆盖 > 资产值 > 判定帧起点）；无招式时为 -1 */
	int32 GetResolvedHitstopFrame() const;

	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetBufferedCount() const { return BufferedCount; }

	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetFulfilledCount() const { return FulfilledCount; }

	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetDiscardedCount() const { return DiscardedCount; }

	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetCancelCount() const { return CancelCount; }

	/** 缓冲过期（按了、留了、但窗口始终没开） */
	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetExpiredIntentCount() const { return ExpiredIntentCount; }

	/** 被优先级/白名单拒绝（按了，但规则不允许） */
	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetRejectedIntentCount() const { return RejectedIntentCount; }

	/** 玩家输入触发的出招次数：立即执行 + 缓冲兑现都算（守恒式第一项） */
	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetExecutedCount() const { return ExecutedCount; }

	/** 当前待兑现的边沿数（守恒式最后一项） */
	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetPendingEdgeCount() const { return PendingEdges.Num(); }

	/** 打印当前招式状态（控制台 Feel.DumpMove） */
	void DumpMoveState() const;

	/** 把本次会话采集的逐帧数据写成 CSV（TDD 附录 B 子集），返回文件路径。A1/A3 的判定依据 */
	UFUNCTION(BlueprintCallable, Category = "Feel")
	FString DumpCsv(const FString& RunId) const;

	UFUNCTION(BlueprintCallable, Category = "Feel")
	void ResetCsv();

	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetCsvRowCount() const;

protected:
	/** 默认招式（GameplayTag，对应 DT_CombatMoves 里的 MoveTag 列） */
	UPROPERTY(EditDefaultsOnly, Category = "Feel")
	FGameplayTag DefaultMoveTag;

	/** 连段打完回到哪一招（空 = DefaultMoveTag）——防止"站桩再按接的是上一段的尾巴" */
	UPROPERTY(EditDefaultsOnly, Category = "Feel")
	FGameplayTag ComboEntryTagOverride;

private:
	// ---- 仲裁：顿帧缓冲 + 招式分段判定（Buffer 窗口已拆除：严格按 FeelSegment 分段）----
	/** 真正出招入口：存在已授予的 GA_FeelAttack 时经 GAS 激活（带 FPredictionKey），否则直跑内核；门禁失败不改动现态 */
	bool ExecuteMove(const FGameplayTag& MoveTag, const FFeelInputIntent& Intent, FString* OutRejectReason = nullptr);
	bool CheckMoveReadOnlyGates(const FGameplayTag& MoveTag, const FCombatMoveRow*& OutRow, FString* OutRejectReason);
	class UAbilitySystemComponent* ResolveOwnerAbilitySystem() const;
	void BufferEdge(const FFeelInputIntent& Intent, const TCHAR* Source);
	void Redeem(const FCombatWindowState& State);
	/** 窗口开启首帧回查 FEXInputTrace 过去 PreInputBufferSeconds 内未消费的合法按下（v3.1 轻量预输入缓冲） */
	bool RedeemFromTracePreInput(const FCombatWindowState& State);
	bool RedeemAtMoveEnd();
	void PurgeExpiredEdges();
	bool IsBufferable(const FFeelInputIntent& Intent, FGameplayTag& OutEntryTag) const;

	/** 单条边沿记过期：结局回写 + 计数 + 日志，然后从队列移除（D-07：不允许静默消失） */
	void ExpireEdge(int32 Index, const TCHAR* Reason);

	/** 整队记过期并清空（出招 / 移动取消 / 被更高优先级取代） */
	void ExpireAllPendingEdges(const TCHAR* Reason);

	/** 按下被立即拒绝：计数 + 结局回写 + 日志 */
	void RejectPress(const FFeelInputIntent& Intent, const FString& Reason);

	void ReportOutcome(const FFeelInputIntent& Intent, EEXInputOutcome Outcome);

	/** 意图对应的输入标签（调试注入等没有 ActionTag 的老路径按 ActionId 反推） */
	FGameplayTag GetIntentInputTag(const FFeelInputIntent& Intent) const;

	/** 空闲时按哪个招（Light → 连段入口） */
	bool ResolveEntryTag(const FFeelInputIntent& Intent, FGameplayTag& OutTag) const;

	/** 取消窗口能否接：窗口白名单 > 行级 CancelTargets > 优先级 */
	bool ResolveCancelTarget(const FCombatWindowState& WindowState, const FFeelInputIntent& Intent, FGameplayTag& OutTag) const;

	int32 GetMaxBufferFrames() const;

	// ---- 入口判据与移动策略（阶段 A）----
	/** 非招式状态下这次意图能不能起手；不能则给出可读原因（日志/面板用） */
	bool CanStartMove(const FFeelInputIntent& Intent, FString& OutReason) const;

	/** 每帧按窗口位刷新移动约束：Startup/Active 限制，Recovery 放开 */
	void UpdateMovementPolicy();

	/**
	 * 位移锁（阶段 A）：组件自己在 CMC 之前消费掉移动输入。
	 *
	 * 为什么放在 C++：GASP 每帧在 CMC 之前重写 MaxWalkSpeed，压参数无效；
	 * 唯一有效的插件点是输入向量本身。蓝图里乘 GetMoveInputScale 是一条路，
	 * 但它两次随编辑器重启丢失，所以这里再给一条代码侧的路。
	 *
	 * ⚠️ 未经实测（交接文档记录过同一手段"编译过、从未实测"）。
	 * 开关：控制台 Feel.CodeMoveLock 0 关闭（回到蓝图方案）。
	 * 验收只看「位移汇总：本次招式累计 0.00 cm」。
	 */
	void ApplyMovementInputLock();

	/** 起手瞄向：把原始推杆解成世界方向（世界空间路径优先，相机相对路径按控制朝向旋转） */
	bool ResolveWorldMoveDir(FVector& OutDir) const;

	/** 后摇被移动输入打断（按住即取消）；发生取消时返回 true */
	bool TryMoveCancel();

public:
	/**
	 * 移动输入缩放：0 = 完全锁死，1 = 正常。
	 * 蓝图里把 IA_Move 的输出乘以它，就是"输入层拦截"——不需要任何每帧压制。
	 */
	UFUNCTION(BlueprintPure, Category = "Feel|MoveCancel")
	float GetMoveInputScale() const;

	/** 移动取消的输入阈值（0–1 的输入模长）与停招混合时长 */
	UPROPERTY(EditAnywhere, Category = "Feel|MoveCancel")
	float MoveCancelInputThreshold = 0.3f;

	UPROPERTY(EditAnywhere, Category = "Feel|MoveCancel")
	float MoveCancelBlendOut = 0.12f;

private:

	/** 归还基础移动策略、CMC 优先级策略与 ASC 3C 状态标签 */
	void RestoreMovementPolicy();

	/** 向 Owner 的 ASC 对称同步 3C 状态总线标签（内部镜像去重，防多加多删） */
	void SyncCombatStateTag(const FGameplayTag& StateTag, bool bShouldHave);
	void ClearAllCombatStateTags();
	UFeelDebugHarnessComponent* ResolveDebugHarness() const;

	// ---- 帧推进 ----
	void AdvanceMove(float DeltaTime);
	void UpdateStateFromWindows(const FCombatWindowState& WindowState);
	void LogWindowTransition(const FCombatWindowState& NewState, int32 Frame);

	/** 判定窗委托至 UFeelHitboxComponent（三层扫掠 + 多目标去重 + Debug 线框） */
	void BeginActiveHitWindow();
	void SampleActiveHitWindow();
	void EndActiveHitWindow();
	void HandleHitboxConfirmed(const FFeelHitReport& Report);
	UFeelHitboxComponent* ResolveHitbox() const;
	FDelegateHandle HitboxConfirmedHandle;

	// ---- 本地顿帧（只冻结本角色，不碰全局 TimeDilation）----
	/** Frames 是 60Hz 参照的整数帧（真值）；换算见 Feel::Hitstop */
	void BeginHitstop(int32 Frames);
	void EndHitstop();

	/** 本次命中该停几帧：运行时覆盖（>=0） > 招式数据 */
	int32 ResolveHitstopFrames() const;

	int32 LastInputToLogicFrames = INDEX_NONE;
	int32 LastHitstopFrames = 0;

	/** AutoTest 的调度 */
	void RunAutoTest();
	FTimerHandle AutoTestTimer;

	float HitstopTimeRemaining = 0.f;
	float HitstopPlannedSeconds = 0.f;
	int32 HitstopPlannedFrames = 0;

	// ---- 输入 ----

	/** 输入来源：本 Pawn 的 UEXPawnInputComponent（声明配置并登记到本地玩家的输入子系统） */
	TWeakObjectPtr<UEXPawnInputComponent> InputAgent;

	/** 当前本地玩家的输入子系统（新路径读原始推杆用）；没有时返回空 */
	const UEXInputSubsystem* ResolveInputSubsystem() const;

	/** 待兑现的输入边沿队列（现在只由顿帧缓冲写入）；年龄按招式逻辑帧计，先进先出 */
	TArray<FFeelPendingEdge> PendingEdges;

	/** 本组件处理的输入标签；其余输入（移动/视角/跳跃）不参与仲裁 */
	UPROPERTY(EditDefaultsOnly, Category = "Feel|Input")
	TArray<FGameplayTag> HandledInputTags;

	/** 玩家输入触发的出招次数（守恒式用） */
	int32 ExecutedCount = 0;

	/** 本段招式起手时的输入时间轴水位（防止预输入回查重复消费触发本招的那一次按下） */
	uint64 MoveStartInputSeq = 0;

	/** 验收脚本排队的一次按下 */
	struct FFeelScriptedPress
	{
		FGameplayTag Tag;
		int32 AtMoveFrame = INDEX_NONE;
		bool bOnHitstopBegin = false;

		/** true = 走 EnhancedInput 真注入（有 Seq，会写输入时间轴）；false = 直接构造意图 */
		bool bReal = false;
	};

	TArray<FFeelScriptedPress> ScriptedPresses;

	/** 帧到达时兑现脚本按下（只在本招激活时生效） */
	void FireScriptedPressesForFrame(int32 MoveFrame);

	/** 顿帧开始时兑现脚本按下 */
	void FireScriptedPressesOnHitstop();

	void FireScriptedPress(const FFeelScriptedPress& Press);

	/** 真按键通路注入（带 Seq，会写输入时间轴）：A4-10 的"每条按下都有结局"用它 */
	bool InjectRealPress(const FGameplayTag& Tag);

	/** 验收脚本里的强制顿帧（不依赖命中判定） */
	struct FFeelA4Hitstop
	{
		int32 AtMoveFrame = INDEX_NONE;
		int32 Frames = 0;
	};

	TArray<FFeelA4Hitstop> A4ForcedHitstops;

	/** 到帧就强制顿帧；返回是否真的开始了顿帧（调用方应立即 return） */
	bool FireA4ForcedHitstop(int32 MoveFrame);

	// ---- 当前招式 ----
	/** 当前招式行（指向 DataTable 内部，表已缓存故生命周期稳定） */
	const FCombatMoveRow* ActiveMove = nullptr;

	/** 本招的运行时时间轴：起手时从蒙太奇通知推导，没有通知则退回表数据 */
	FFeelMoveTiming ActiveTiming;

	/** 当前招式 Tag / 行名（日志与查表用） */
	FGameplayTag ActiveMoveTag;
	FName ActiveRowName;

	/** 连段入口（招式结束回到这里） */
	FGameplayTag ComboEntryTag;

	/** 本招正在播的蒙太奇（连段时用来显式收掉上一段，而不是让引擎按新招的 BlendIn 收） */
	TWeakObjectPtr<UAnimMontage> CurrentMontage;

	int32 AttackPressCount = 0;

	/** 本次招式是否已经触发过顿帧 */
	bool bHitstopFired = false;

	/** 本次招式的判定窗是否正在由 UFeelHitboxComponent 持续扫掠 */
	bool bHitWindowOpen = false;

	// ---- 统计（供 Slate 面板显示）----
	int32 BufferedCount = 0;
	int32 FulfilledCount = 0;
	int32 DiscardedCount = 0;
	int32 CancelCount = 0;
	int32 ExpiredIntentCount = 0;
	int32 RejectedIntentCount = 0;

	// ---- 招式帧推进 ----
	bool bMoveActive = false;

	/** 位移策略是否生效（只用来保证位移锁被成对释放） */
	bool bMovementPolicyActive = false;

	/** 位移锁句柄（子系统按句柄引用计数）：招式锁位移期间持有，归还/放开时释放 */
	FEXInputBlockHandle MoveBlockHandle;
	bool bMoveBlockHeld = false;

	/** 释放位移锁句柄（幂等；子系统已解绑时静默丢弃，不打"未持有句柄"警告） */
	void ReleaseMoveBlock();


	/** 本段起手瞬间锁定的朝向（判定帧起硬锁到它） */
	float LockedYaw = 0.f;

	/** 本段起手时解析并冻结的瞄准方向（世界水平向量）：段内不逐帧跟随相机，每段起手重新解析 */
	FVector ChainAimDir = FVector::ForwardVector;

	/** ChainAimDir 是否有效（本段起手时解析到了输入方向） */
	bool bChainAimValid = false;

	/** 新一段招式已起手、瞄准基准尚未重新解析（ExecuteMove 置位，UpdateMovementPolicy 消费） */
	bool bSegmentAimPending = false;

	/** 未经输入层缩放的原始移动输入（路由器不可用时退回 CMC 向量） */
	FVector2D ResolveRawMoveInput() const;

	/** 是否已把本组件排到 PlayerController 之后 tick（保证消费时输入已处理） */
	bool bOrderedAfterController = false;


	/** 上一 tick 的 actor 位置：用来量"这一帧到底有没有真的位移" */
	FVector LastTickLocation = FVector::ZeroVector;
	bool bHasLastTickLocation = false;

	/** 本次招式的累计位移与单帧最大位移（诊断用） */
	float MoveAccumMoved = 0.f;
	float MoveMaxTickMoved = 0.f;


	bool bInStance = false;
	double FrameAccumulator = 0.0;
	int32 CurrentFrame = 0;
	EFeelCombatState CombatState = EFeelCombatState::Idle;
	FCombatWindowState LastWindowState;

private:
	/** 本地镜像：记录由本组件写入 ASC 的松散状态标签，保证 EndPlay / 退出状态时严格对称归还 */
	FGameplayTagContainer AppliedStateTags;

	/** 阶段 G：同步经由 UGA_FeelAttack 激活的待执行请求与会话追踪 */
	struct FPendingAbilityAttackRequest
	{
		bool bPending = false;
		FGameplayTag MoveTag;
		FFeelInputIntent Intent;
		bool bExecuted = false;
		FString RejectReason;
	};
	FPendingAbilityAttackRequest PendingAbilityAttack;
	bool bRetriggeringAttackAbility = false;
	uint64 MoveSessionId = 0;

	/** 无 UFeelDebugHarnessComponent 时的兜底行引用（防止老测试 Actor 空引用崩溃） */
	FFeelCsvRow FallbackCsvRow;

	FFeelCsvRow& AddCsvRow(int32 Frame, const FString& State, float FrameTimeMs);
};
