// Feel Lab — 战斗输入 + 招式帧驱动（M1 入口）
//
// 两条链路：
//   输入链路：运行时构造 IA/IMC，把左键映射成攻击（不改 GASP 蓝图）
//   招式链路：按下后按 CombatMoveDataAsset 的帧数据推进，每帧用 WindowEvaluator 求窗口位，
//             窗口变化时打日志 + 记事件 —— 这就是 A3（取消窗口误差）的数据源基础
#include "Feel/Core/FeelCombatComponent.h"

#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputCoreTypes.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Kismet/GameplayStatics.h"
#include "UnrealClient.h"
#include "GameFramework/PlayerController.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/Skeleton.h"
#include "Engine/LocalPlayer.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "TimerManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Feel/FeelTypes.h"
#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "Character/EXCharacterMovementComponent.h"

#include "Input/EXPawnInputComponent.h"
#include "Input/EXInputSubsystem.h"
#include "Input/EXInputTags.h"
#include "Input/EXInputTypes.h"
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Combat/FeelQiComponent.h"
#include "Feel/Combat/FeelHitboxComponent.h"
#include "Feel/Combat/CombatHitSweepData.h"

#include "Feel/Combat/WindowEvaluator.h"
#include "Feel/Data/FeelMoveTiming.h"
#include "Feel/Data/FeelTableManager.h"
#include "Feel/Data/FeelTableDefine.h"
#include "Feel/Core/FeelProbeComponent.h"
#include "Feel/Core/FeelTuningSubsystem.h"
#include "Feel/Core/FeelRecordSubsystem.h"
#include "Feel/Debug/FeelTransitionProbe.h"
#include "Game/GameHelperStatics.h"
#include "Feel/Combat/FeelDamageableComponent.h"
#include "Misc/ConfigCacheIni.h"
#include "Feel/Debug/SFeelDebugPanel.h"
#include "Feel/Combat/FeelFocusComponent.h"

namespace
{

	/** 出招蒙太奇的混合入时间（秒）——PIE 里敲 Feel.AttackBlendIn 0.2 立刻生效，调手感用 */
	TAutoConsoleVariable<float> CVarAttackBlendIn(
		TEXT("Feel.AttackBlendIn"),
		0.12f,
		TEXT("出招时蒙太奇的混合入时间（秒）。0 = 硬切。"),
		ECVF_Cheat);

	/**
	 * 出招蒙太奇的混合出时间（秒）。
	 * 资产里是 0.08s（FeelEditorCommands.cpp:92），对「拳架 → 松散 idle」这种大姿势差太短，肉眼就是「啪」一下。
	 * BlendOutTriggerTime = -1 时，淡出在「结束前 BlendOutTime」开始，动画仍然播完整段。
	 */
	TAutoConsoleVariable<float> CVarAttackBlendOut(
		TEXT("Feel.AttackBlendOut"),
		0.22f,
		TEXT("出招蒙太奇的混合出时间（秒）。0 = 硬切。行业常见 150–300ms。"),
		ECVF_Cheat);

	/** 连段时新招的混合入（比起手更短，避免两段之间「糊」） */
	TAutoConsoleVariable<float> CVarChainBlendIn(
		TEXT("Feel.ChainBlendIn"),
		0.06f,
		TEXT("连段时新招的混合入时间（秒）。"),
		ECVF_Cheat);

	/** 连段时旧招的混合出（显式收掉上一段，不让引擎用新招的 BlendIn 去收） */
	TAutoConsoleVariable<float> CVarChainBlendOut(
		TEXT("Feel.ChainBlendOut"),
		0.06f,
		TEXT("连段时旧招的混合出时间（秒）。"),
		ECVF_Cheat);

	FString DescribeState(const FCombatWindowState& State)
	{
		FString Result;
		if (State.bStartup)  { Result += TEXT("Startup "); }
		if (State.bActive)   { Result += TEXT("Active "); }
		if (State.bRecovery) { Result += TEXT("Recovery "); }
		if (State.bIFrame)   { Result += TEXT("IFrame "); }
		if (State.bCanCancel){ Result += FString::Printf(TEXT("CanCancel#%d "), State.CancelWindowIndex); }
		if (State.bComboInputOpen) { Result += TEXT("ComboInput "); }
		return Result.IsEmpty() ? TEXT("None") : Result.TrimEnd();
	}
}

UFeelCombatComponent::UFeelCombatComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void UFeelCombatComponent::BeginPlay()
{
	Super::BeginPlay();

	// 归战斗层管的输入标签：留空时按"适配层认得的标签"处理（默认 Light/Heavy/Dodge/LockOn/Block/Parry）
	if (HandledInputTags.Num() == 0)
	{
		HandledInputTags.Add(TAG_EX_INPUT_LIGHT);
		HandledInputTags.Add(TAG_EX_INPUT_HEAVY);
		HandledInputTags.Add(TAG_EX_INPUT_DODGE);
		HandledInputTags.Add(TAG_EX_INPUT_LOCKON);
		HandledInputTags.Add(TAG_EX_INPUT_BLOCK);
		HandledInputTags.Add(TAG_EX_INPUT_PARRY);
	}

	// ① 输入来源：Pawn 级 InputComponent 声明配置 → 本地玩家的输入子系统负责绑定与分发
	APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (!OwnerPawn)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] Owner 不是 Pawn，输入链路不可用"));
	}
	else
	{
		InputAgent = OwnerPawn->FindComponentByClass<UEXPawnInputComponent>();
		if (UEXPawnInputComponent* Agent = InputAgent.Get())
		{
			TWeakObjectPtr<UFeelCombatComponent> WeakThis(this);
			Agent->AddListener([WeakThis](const FEXInputEvent& Event)
			{
				if (UFeelCombatComponent* Self = WeakThis.Get())
				{
					Self->OnInputEvent(Event);
				}
			});
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 已订阅输入事件（%s）"), *GetNameSafe(Agent));
		}
		else
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] %s 没有 UEXPawnInputComponent，输入链路不可用"), *GetNameSafe(OwnerPawn));
		}
	}
	// ③ 载入战斗站架 montage（招式结束回它，而不是回 GASP 的松散 idle）
	{
		int32 StanceOn = 1;
		GConfig->GetInt(TEXT("FeelLab"), TEXT("CombatStance"), StanceOn, GGameIni);
		bCombatStance = bCombatStance && (StanceOn != 0);
	}

	if (bCombatStance && !StanceMontagePath.IsEmpty())
	{
		StanceMontage = LoadObject<UAnimMontage>(nullptr, *StanceMontagePath);
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 战斗站架 montage：%s（%s）"),
			*StanceMontagePath, StanceMontage ? TEXT("已加载") : TEXT("加载失败"));

		// 一进战斗就是站架（否则第一招仍然从 GASP 的松散 idle 起，D0 会是两倍）。
		// 组件是生成时挂的，此刻 Pawn 往往还没被 Possess，所以轮询等它——最多 5 秒。
		if (StanceMontage && GetWorld())
		{
			GetWorld()->GetTimerManager().SetTimer(
				StanceTimerHandle, this, &UFeelCombatComponent::TryEnterStanceIfPlayer, 0.2f, /*bLoop*/ true);
		}
	}

	// ④ 解析默认招式 Tag（默认 Attack.Light.01，可在 ini [FeelLab] SampleMoveTag 覆盖）
	FString TagText;
	GConfig->GetString(TEXT("FeelLab"), TEXT("SampleMoveTag"), TagText, GGameIni);
	if (TagText.IsEmpty())
	{
		TagText = TEXT("Attack.Light.01");
	}

	const FGameplayTag ResolvedTag = FGameplayTag::RequestGameplayTag(FName(*TagText), /*ErrorIfNotFound=*/false);
	if (ResolvedTag.IsValid())
	{
		ActiveMoveTag = ResolvedTag;
		ActiveMove = UGameHelperStatics::GetCombatMove(this, ActiveMoveTag);
	}

	if (!ActiveMove)
	{
		// 回退：用表里第一行（样例/测试场景下方便，避免因 Tag 写错而完全没招）
		if (UFeelTableManager* Manager = UGameHelperStatics::GetTableManager(this))
		{
			const TArray<FName> RowNames = Manager->GetAllMoveRowNames();
			if (RowNames.Num() > 0)
			{
				if (const FCombatMoveRow* FirstRow = Manager->FindRow<FCombatMoveRow>(FeelTable::CombatMoves, RowNames[0]))
				{
					ActiveMove = FirstRow;
					ActiveMoveTag = FirstRow->MoveTag;
					ActiveRowName = RowNames[0];
					UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] 未找到 %s，已回退到表内第一行 %s（Tag=%s）"),
						*TagText, *RowNames[0].ToString(), *ActiveMoveTag.ToString());
				}
			}
		}
	}

	if (ActiveMove)
	{
		// 连段入口：招式打完回到这里，而不是停在最后一招上
		ComboEntryTag = ComboEntryTagOverride.IsValid() ? ComboEntryTagOverride : ActiveMoveTag;

		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 招式就位：%s（%d 帧 @ %d fps，来自 DT_CombatMoves；连段入口=%s）"),
			*ActiveMoveTag.ToString(), ActiveTiming.GetTotalFrames(), ActiveMove->FrameRate, *ComboEntryTag.ToString());
	}
	else
	{
		UE_LOG(LogFeel, Warning,
			TEXT("[FeelCombat] 表里找不到招式 %s：检查 /Game/Feel/Data/DT_CombatMoves 的 MoveTag 列"), *TagText);
	}

	// Tick 顺序：本组件必须在 CharacterMovement 之前 tick。
	// 否则 CMC 先用旧的上限算出速度并挪走一帧，我们才清零 —— 表现为"变慢但仍在爬行"。
	// 让它排在我们后面：这一帧 CalcVelocity 拿到的就是被压到 0 的 MaxWalkSpeed。
	if (const ACharacter* OwnerCharacter = Cast<ACharacter>(GetOwner()))
	{
		if (UCharacterMovementComponent* MoveComp = OwnerCharacter->GetCharacterMovement())
		{
			MoveComp->AddTickPrerequisiteComponent(this);
		}
	}

	// 自动化/CI：ini 里 AutoTest=1（或命令行 -FeelAutoTest）→ PIE 起来自己跑一遍基线，
	// 不需要人手按键，也不需要人工对时序。见 Docs/FEEL_LAB_计划书_v2.md P4。
	bool bAutoTest = false;
	GConfig->GetBool(TEXT("FeelLab"), TEXT("AutoTest"), bAutoTest, GGameIni);
	if (bAutoTest || FParse::Param(FCommandLine::Get(), TEXT("FeelAutoTest")))
	{
		if (const APawn* Pawn = Cast<APawn>(GetOwner()); Pawn && Pawn->IsPlayerControlled())
		{
			UE_LOG(LogFeel, Display, TEXT("[Feel] AutoTest 已排程（3s 后开始）"));
			ScheduleAutoTest(3.0f);
		}
	}

	// 验收脚本（A4）：Saved/A4Script.txt 存在才生效
	LoadA4Script();

	// 订阅统一伤害盒命中确认事件（日志、命中回气、被精防反馈全走同一回调）
	if (UFeelHitboxComponent* Hitbox = ResolveHitbox())
	{
		HitboxConfirmedHandle = Hitbox->OnHitConfirmed.AddUObject(this, &UFeelCombatComponent::HandleHitboxConfirmed);
	}
}

void UFeelCombatComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	EndActiveHitWindow();
	if (UFeelHitboxComponent* Hitbox = ResolveHitbox())
	{
		if (HitboxConfirmedHandle.IsValid())
		{
			Hitbox->OnHitConfirmed.Remove(HitboxConfirmedHandle);
			HitboxConfirmedHandle.Reset();
		}
	}

	// 输入层生命周期由 Pawn 组件与子系统自己管；这里只丢掉引用，监听者捕获的是弱指针
	InputAgent = nullptr;

	// 组件销毁时归还位移锁、CMC 策略与全部 ASC 3C 状态标签
	RestoreMovementPolicy();
	if (ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Character->GetCharacterMovement()))
		{
			ExCMC->PopMovementPolicy(TEXT("FeelDodge"));
		}
	}
	ClearAllCombatStateTags();

	Super::EndPlay(EndPlayReason);
}

void UFeelCombatComponent::OnInputIntent(const FFeelInputIntent& Intent)
{
	if (!Intent.IsValid() || Intent.Phase != EFeelInputPhase::Pressed)
	{
		return;
	}

	// ===== 第 0 行：锁定 =====
	// 锁定不是招式：不占攻击按键计数、不进缓冲、不影响守恒式，切换后立刻返回
	if (Intent.ActionId == FName(FeelInputAction::LockOn))
	{
		if (UFeelFocusComponent* Focus = GetOwner()->FindComponentByClass<UFeelFocusComponent>())
		{
			Focus->ToggleLock();
		}
		else
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] %s 收到锁定输入但没有 UFeelFocusComponent"), *GetNameSafe(GetOwner()));
		}
		return;
	}

	// ===== 第 1 行：闪避 =====
	// 闪避不走招式帧数据：它有独立的 montage 与状态，也不占攻击按键计数
	if (Intent.ActionId == FName(FeelInputAction::Dodge))
	{
		TryDodge(Intent);
		return;
	}

	++AttackPressCount;

	if (UFeelProbeComponent* Probe = GetOwner()->FindComponentByClass<UFeelProbeComponent>())
	{
		Probe->RecordEvent(EFeelEvent::InputPressed);
	}
	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogEvent(TEXT("input"), FString::Printf(TEXT("press %s@%d"), *Intent.ActionId.ToString(), Intent.Frame));
	}

	// ===== 第 2 行：顿帧中 =====
	// 全局规则，与窗口无关。顿帧期间 CurrentFrame 冻结，所以缓冲年龄不增长（方案 §4.6.2）
	if (IsInHitstop())
	{
		FGameplayTag HitstopEntryTag;
		if (IsBufferable(Intent, HitstopEntryTag))
		{
			BufferEdge(Intent, TEXT("顿帧"));
		}
		else
		{
			RejectPress(Intent, TEXT("顿帧中，且解析不到可缓冲的招"));
		}
		return;
	}

	const bool bInMove = bMoveActive && ActiveMove != nullptr;
	const FCombatWindowState WindowState = bInMove
		? Feel::WindowEvaluator::Evaluate(ActiveTiming, CurrentFrame)
		: FCombatWindowState();

	// ===== 第 3 行：招式中且取消窗口 / Combo 段开启 =====
	if (bInMove && (WindowState.bCanCancel || WindowState.bComboInputOpen))
	{
		FGameplayTag NextTag;
		if (!ResolveCancelTarget(WindowState, Intent, NextTag))
		{
			// 具体原因由 ResolveCancelTarget 打出（含 InputTags 不匹配）
			RejectPress(Intent, TEXT("取消窗口内没有匹配该输入的下一招"));
			return;
		}

		const int32 DeferredBefore = PendingWeaponCount;
		const int32 CancelFrameBefore = CurrentFrame;
		FString RejectReason;
		if (ExecuteMove(NextTag, Intent, &RejectReason))
		{
			++CancelCount;

			// A3 的定义：**输入→规则生效的延迟**（响应性），不是"窗口内第几帧按的"。
			FFeelCsvRow& CancelRow = AddCsvRow(CancelFrameBefore, TEXT("Cancel"), 0.f);
			const int32 InputToEffect = static_cast<int32>(GFrameCounter) - Intent.Frame;
			CancelRow.CancelErrorFrames = InputToEffect;
			if (ActiveTiming.CancelWindows.IsValidIndex(WindowState.CancelWindowIndex))
			{
				const int32 OpenFrame = ActiveTiming.CancelWindows[WindowState.CancelWindowIndex].OpenFrame;
				UE_LOG(LogFeel, Display,
					TEXT("[FeelCombat] 取消：第 %d 帧（窗口#%d 开于 %d，窗口内偏移 +%d）→ %s；输入→生效 %d 帧"),
					CancelFrameBefore, WindowState.CancelWindowIndex, OpenFrame, CancelFrameBefore - OpenFrame,
					*NextTag.ToString(), InputToEffect);
			}

			if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
			{
				Recorder->LogEvent(TEXT("input"),
					FString::Printf(TEXT("cancel@%d -> %s"), CancelFrameBefore, *NextTag.ToString()));
			}

			ReportOutcome(Intent, EEXInputOutcome::Executed);
		}
		else if (PendingWeaponCount > DeferredBefore)
		{
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 取消推迟：等拔剑（%s）"), *NextTag.ToString());
		}
		else
		{
			RejectPress(Intent, RejectReason.IsEmpty()
				? FString::Printf(TEXT("取消目标 %s 未能起手"), *NextTag.ToString())
				: RejectReason);
		}
		return;
	}

	// ===== 第 4 行：不在招式中 =====
	if (!bInMove)
	{
		// 入口判据（阶段 A）：空中 / 闪避中起手一律拒绝，且必须说明原因
		FString RejectReason;
		if (!CanStartMove(Intent, RejectReason))
		{
			RejectPress(Intent, RejectReason);
			return;
		}

		FGameplayTag EntryTag;
		if (!ResolveEntryTag(Intent, EntryTag))
		{
			RejectPress(Intent, FString::Printf(TEXT("没有匹配输入 %s 的可起手招（该行的 InputTags 未填）"),
				*GetIntentInputTag(Intent).ToString()));
			return;
		}

		const int32 DeferredBefore = PendingWeaponCount;
		RejectReason.Reset();
		if (ExecuteMove(EntryTag, Intent, &RejectReason))
		{
			ReportOutcome(Intent, EEXInputOutcome::Executed);
		}
		else if (PendingWeaponCount > DeferredBefore)
		{
			// 等拔剑：输入已被装备层接下，不算拒绝也不算丢弃
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 起手推迟：等拔剑（%s）"), *EntryTag.ToString());
			return;
		}
		else
		{
			RejectPress(Intent, RejectReason.IsEmpty()
				? FString::Printf(TEXT("起手目标 %s 未能起手"), *EntryTag.ToString())
				: RejectReason);
		}
		return;
	}

	// ===== 第 5 行：其余 =====
	RejectPress(Intent, FString::Printf(TEXT("第 %d 帧不在任何可接窗口（取消=%d，连段=%d）"),
		CurrentFrame, WindowState.bCanCancel ? 1 : 0, WindowState.bComboInputOpen ? 1 : 0));
	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogEvent(TEXT("input"), FString::Printf(TEXT("discard@%d"), CurrentFrame));
	}
}

namespace
{
	/** 输入标签 → 战斗层的逻辑动作名；不归战斗层管的输入返回 NAME_None */
	FName FeelInputActionIdForTag(const FGameplayTag& Tag)
	{
		if (Tag == TAG_EX_INPUT_LIGHT)  { return FName(FeelInputAction::Light); }
		if (Tag == TAG_EX_INPUT_HEAVY)  { return FName(FeelInputAction::Heavy); }
		if (Tag == TAG_EX_INPUT_DODGE)  { return FName(FeelInputAction::Dodge); }
		if (Tag == TAG_EX_INPUT_LOCKON) { return FName(FeelInputAction::LockOn); }
		return NAME_None;
	}
}

void UFeelCombatComponent::OnInputEvent(const FEXInputEvent& Event)
{
	// 阶段 G：格挡按住/松开双边沿直接路由到薄壳 GA_FeelBlock（不污染 AttackPressCount 守恒式）
	if (Event.InputTag == TAG_EX_INPUT_BLOCK)
	{
		if (Event.Phase == ETriggerEvent::Started)
		{
			StartBlock();
		}
		else if (Event.Phase == ETriggerEvent::Completed || Event.Phase == ETriggerEvent::Canceled)
		{
			StopBlock();
		}
		return;
	}

	// 阶段 G：精防点按直接激活 120ms 窗口 GA_FeelParry
	if (Event.InputTag == TAG_EX_INPUT_PARRY)
	{
		if (Event.Phase == ETriggerEvent::Started)
		{
			TryParry();
		}
		return;
	}

	if (Event.Phase != ETriggerEvent::Started)
	{
		return;   // 攻击/闪避/锁定仅消费按下边沿
	}

	// 组件属性决定处理集合（D3）：填了 LockOn/格挡等标签后，只需在映射里加 IA
	const bool bHandledByConfig = HandledInputTags.Num() > 0 && HandledInputTags.Contains(Event.InputTag);
	if (HandledInputTags.Num() > 0 && !bHandledByConfig)
	{
		return;
	}

	// 纯 Tag 驱动：已知核心标签映射兼容旧 ActionId，其余已配置在 HandledInputTags 的标签直接用 TagName 透传，不再静默丢弃
	FName ActionId = FeelInputActionIdForTag(Event.InputTag);
	if (ActionId.IsNone())
	{
		if (!bHandledByConfig || !Event.InputTag.IsValid())
		{
			return;   // 移动、视角、调试键不归战斗层管
		}
		ActionId = Event.InputTag.GetTagName();
	}

	FFeelInputIntent Intent;
	Intent.ActionId = ActionId;
	Intent.ActionTag = Event.InputTag;
	Intent.Phase = EFeelInputPhase::Pressed;
	Intent.Frame = Event.Frame;
	Intent.WallSeconds = Event.WallTime;
	Intent.HeldSeconds = Event.HeldSeconds;
	Intent.MoveIntent = Event.MoveIntent;
	Intent.Seq = Event.Seq;

	OnInputIntent(Intent);
}

const UEXInputSubsystem* UFeelCombatComponent::ResolveInputSubsystem() const
{
	if (const APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		if (const APlayerController* PC = Cast<APlayerController>(Pawn->GetController()))
		{
			return UEXInputSubsystem::Get(PC);
		}
	}
	return nullptr;
}

bool UFeelCombatComponent::CanStartMove(const FFeelInputIntent& Intent, FString& OutReason) const
{
	// 阶段 G（气架构 §7.3）：破防硬直期间统一禁止起手攻击
	if (IsGuardBroken())
	{
		OutReason = TEXT("破防硬直中");
		return false;
	}

	// 招式进行中的合法性由窗口决定（OnInputIntent 后半段），这里只管"非招式状态能不能起手"
	if (bDodging)
	{
		OutReason = TEXT("闪避中");
		return false;
	}

	if (IsInHitstop())
	{
		OutReason = TEXT("顿帧中");
		return false;
	}

	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	if (!Character)
	{
		return true; // 非角色载体（调试假人）不拦
	}

	const UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
	if (!Movement)
	{
		return true;
	}

	if (!Movement->IsMovingOnGround())
	{
		const bool bAllowAir = ActiveMove ? ActiveMove->bAllowAirStart : false;
		if (!bAllowAir)
		{
			OutReason = TEXT("空中");
			return false;
		}
	}

	return true;
}

float UFeelCombatComponent::GetMoveInputScale() const
{
	// 只有招式期间按 MovePolicy 锁位移。
	// 朝向不在这里管：角色的转向由 CMC 自己按 RotationRate 完成（蓝图地面分支已改为有限角速度），
	// 招式期间因为位移锁让加速度为 0，CMC 的 orient-to-movement 自然不转。
	if (!bMoveActive || !ActiveMove)
	{
		return 1.f;
	}

	return ActiveMove->MovePolicy == EFeelMovePolicy::Locked ? 0.f : 1.f;
}

static TAutoConsoleVariable<int32> CVarCodeMoveLock(
	TEXT("Feel.CodeMoveLock"),
	1,
	TEXT("1 = 组件自己在 CMC 之前消费移动输入（蓝图不再需要乘法）；0 = 交给蓝图输入层"),
	ECVF_Cheat);

void UFeelCombatComponent::ApplyMovementInputLock()
{
	if (CVarCodeMoveLock.GetValueOnGameThread() == 0)
	{
		return;
	}

	ACharacter* Character = Cast<ACharacter>(GetOwner());
	if (!Character)
	{
		return;
	}

	const float Scale = GetMoveInputScale();
	if (Scale >= 1.f)
	{
		// 后摇放开 / 没出招：释放句柄。引用计数归零时子系统才会真正 SetIgnoreMoveInput(false)。
		ReleaseMoveBlock();
		return;
	}

	// BlockMove 底层是 PC->SetIgnoreMoveInput，按句柄引用计数，与菜单/过场的阻塞互不覆盖。
	// 瞄准方向仍从子系统读原始推杆值，不受它影响（它只拦 AddMovementInput）。
	// 前提已核实：AEXCharacter::DoMove 与 SandboxCharacter_CMC 的 4 个 AddMovementInput 节点 bForce 均为 false。
	if (UEXInputSubsystem* Input = const_cast<UEXInputSubsystem*>(ResolveInputSubsystem()))
	{
		if (!bMoveBlockHeld)
		{
			MoveBlockHandle = Input->BlockMove(TEXT("FeelCombat"));
			bMoveBlockHeld = MoveBlockHandle.IsValid();
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 位移锁：BlockMove 句柄 %llu（第 %d 帧）"), MoveBlockHandle.Id, CurrentFrame);
		}
		return;
	}

	// 子系统不可用（非玩家控制/调试假人）：退回老路，消费输入，只保证不崩
	Character->ConsumeMovementInputVector();
}

void UFeelCombatComponent::ReleaseMoveBlock()
{
	if (!bMoveBlockHeld)
	{
		return;
	}

	bMoveBlockHeld = false;
	// 拆解阶段子系统可能已解绑并清空持有者：那时句柄已失效，静默丢弃
	if (UEXInputSubsystem* Input = const_cast<UEXInputSubsystem*>(ResolveInputSubsystem()))
	{
		if (Input->IsBound())
		{
			Input->UnblockMove(MoveBlockHandle);
		}
	}
	MoveBlockHandle = FEXInputBlockHandle();
}

bool UFeelCombatComponent::ResolveWorldMoveDir(FVector& OutDir) const
{
	// 锁定中：瞄准方向就是目标方向，与推杆/相机都无关（「朝锁定目标出招」的唯一实现点）。
	// 每段起手都会重新解析，所以连段中途换目标，后续几段自动跟着换。
	if (const UFeelFocusComponent* Focus = GetOwner() ? GetOwner()->FindComponentByClass<UFeelFocusComponent>() : nullptr)
	{
		if (Focus->GetAimDirection(OutDir))
		{
			return true;
		}
	}

	const float Threshold = FMath::Max(0.05f, MoveCancelInputThreshold);

	FVector2D World = FVector2D::ZeroVector;
	FVector2D Local = FVector2D::ZeroVector;

	const UEXInputSubsystem* Input = ResolveInputSubsystem();
	if (!Input)
	{
		// 不静默失败（方案 §4.10）
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] %s 取不到输入子系统"), *GetNameSafe(GetOwner()));
		return false;
	}
	World = Input->GetValue2D(TAG_EX_INPUT_MOVE_WORLD);
	Local = Input->GetValue2D(TAG_EX_INPUT_MOVE);

	// 世界空间路径优先：它给出的已经是世界方向，不需要任何相机变换
	if (World.SizeSquared() >= FMath::Square(Threshold))
	{
		OutDir = FVector(World.X, World.Y, 0.f).GetSafeNormal();
		return !OutDir.IsNearlyZero();
	}

	if (Local.SizeSquared() < FMath::Square(Threshold))
	{
		return false;
	}

	// 相机相对路径：轴约定与 AEXCharacter::DoMove 保持一致 —— **X=右/左、Y=前/后**
	// （W 读到的是 (0,1)）。旧写法按 X=前后 解读，把 W 当成"向右"，瞄准目标恒偏相机右侧 90°。
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (!Pawn)
	{
		return false;
	}
	const float BaseYaw = Pawn->GetController()
		? Pawn->GetController()->GetControlRotation().Yaw
		: Pawn->GetActorRotation().Yaw;

	const FRotationMatrix Basis(FRotator(0.f, BaseYaw, 0.f));
	const FVector ForwardDir = Basis.GetUnitAxis(EAxis::X);   // 相机前方
	const FVector RightDir   = Basis.GetUnitAxis(EAxis::Y);   // 相机右方
	OutDir = (ForwardDir * Local.Y + RightDir * Local.X).GetSafeNormal();
	return !OutDir.IsNearlyZero();
}

FVector2D UFeelCombatComponent::ResolveRawMoveInput() const
{
	if (const UEXInputSubsystem* Input = ResolveInputSubsystem())
	{
		const FVector2D Local = Input->GetValue2D(TAG_EX_INPUT_MOVE);
		const FVector2D World = Input->GetValue2D(TAG_EX_INPUT_MOVE_WORLD);
		return World.SizeSquared() > Local.SizeSquared() ? World : Local;
	}

	// 不静默失败：警告后继续走 CMC 回退（方案 §4.8.3）
	UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] %s 取不到输入子系统，移动输入退回 CMC 向量"), *GetNameSafe(GetOwner()));

	// 路由器不可用：退回 CMC 的输入向量。注意它在锁定期已被输入层乘 0，
	// 于是"归零"会被误判成"玩家松手了"，边沿检测退化成电平触发——只保证不崩。
	if (const ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		const FVector Pending = Character->GetPendingMovementInputVector();
		const FVector Fallback = Pending.SizeSquared() > 0.01f
			? Pending
			: Character->GetLastMovementInputVector();
		return FVector2D(Fallback.X, Fallback.Y);
	}
	return FVector2D::ZeroVector;
}

int32 UFeelCombatComponent::GetWeakInterruptFrame() const
{
	if (!ActiveMove)
	{
		return -1;
	}
	if (ActiveMove->MoveCancel == EFeelMoveCancel::None)
	{
		return -1;
	}

	// 两档统一：都会优先采用 Recovery 段起点（或显式 MoveCancelFrame），
	// 没有 Recovery 段时才退回"判定结束 + 后摇比例"。
	return ActiveTiming.GetResolvedMoveCancelFrame(ActiveMove->MoveCancelFrame, ActiveMove->MoveCancelRecoveryRatio);
}

bool UFeelCombatComponent::CanInterrupt(EFeelInterruptKind Kind, FString& OutReason) const
{
	if (!bMoveActive || !ActiveMove)
	{
		return true;   // 空闲：任何打断都允许
	}

	if (Kind == EFeelInterruptKind::Dodge)
	{
		switch (ActiveMove->DodgeCancel)
		{
		case EFeelDodgeCancel::None:
			OutReason = TEXT("该招不可被闪避取消");
			return false;
		case EFeelDodgeCancel::NotDuringActive:
			{
				const FCombatWindowState Now = Feel::WindowEvaluator::Evaluate(ActiveTiming, CurrentFrame);
				if (Now.bActive)
				{
					OutReason = FString::Printf(TEXT("判定帧中不可取消（第 %d 帧）"), CurrentFrame);
					return false;
				}
				return true;
			}
		case EFeelDodgeCancel::AfterActive:
		default:
			{
				const int32 CancelFrom = ActiveTiming.GetResolvedEffectFrame(ActiveMove->EffectFrame);
				if (CurrentFrame <= CancelFrom)
				{
					OutReason = FString::Printf(TEXT("未到取消点（第 %d 帧，取消点 %d）"), CurrentFrame, CancelFrom);
					return false;
				}
				return true;
			}
		}
	}

	// 弱打断：判定帧结束（进入后摇第一帧）才放开
	const int32 WeakFrom = GetWeakInterruptFrame();
	if (WeakFrom < 0)
	{
		OutReason = TEXT("该招不可被移动/跳跃打断");
		return false;
	}
	if (CurrentFrame <= WeakFrom)
	{
		OutReason = FString::Printf(TEXT("未进入后摇（第 %d 帧，放开点 %d）"), CurrentFrame, WeakFrom);
		return false;
	}
	return true;
}

bool UFeelCombatComponent::CanInterrupt(EFeelInterruptKind Kind) const
{
	FString Ignored;
	return CanInterrupt(Kind, Ignored);
}

bool UFeelCombatComponent::TryMoveCancel()
{
	if (!bMoveActive || !ActiveMove)
	{
		return false;
	}

	// 默认路径：这一招不允许被移动打断，连边沿跟踪都不用做
	if (ActiveMove->MoveCancel == EFeelMoveCancel::None)
	{
		return false;
	}

	const int32 CancelFrom = GetWeakInterruptFrame();
	if (CancelFrom < 0 || CurrentFrame <= CancelFrom)
	{
		return false;
	}

	// 不按连段窗口挡：只要进了 Recovery 就可以打断，连段窗口在 Recovery 里也照样让位。
	// 连段靠下面这条待兑现判据保护——已经按了攻击的，移动不抢。
	// （Buffer 窗口拆除后，只有顿帧期间攒下的边沿会进这条队列）

	// 队列里已经有攻击意图：玩家明确表示要接下一招，移动不能抢
	if (PendingEdges.Num() > 0)
	{
		return false;
	}

	// 读**原始**输入：位移锁在蓝图输入层乘 0 / 组件消费之后，CMC 的输入向量整招都是 0。
	const FVector2D RawMove = ResolveRawMoveInput();
	if (RawMove.Size() < MoveCancelInputThreshold)
	{
		return false;
	}

	const FVector MoveInput = FVector(RawMove.X, RawMove.Y, 0.f);

	// 收招：与闪避取消走同一套收尾
	if (const ACharacter* ActiveCharacter = Cast<ACharacter>(GetOwner()))
	{
		USkeletalMeshComponent* Mesh = ActiveCharacter->GetMesh();
		UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
		if (Anim && CurrentMontage.IsValid())
		{
			Anim->Montage_StopWithBlendOut(
				FAlphaBlendArgs(MoveCancelBlendOut), CurrentMontage.Get());
		}
	}

	++CancelCount;
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 移动取消：第 %d 帧（取消点 %d，输入 %.2f）"),
		CurrentFrame, CancelFrom, MoveInput.Size());

	bMoveActive = false;
	CombatState = EFeelCombatState::Idle;
	CurrentMontage = nullptr;
	if (ComboEntryTag.IsValid())
	{
		ActiveMoveTag = ComboEntryTag;
		if (const FCombatMoveRow* EntryRow = UGameHelperStatics::GetCombatMove(this, ActiveMoveTag))
		{
			ActiveMove = EntryRow;
		}
	}
	ExpireAllPendingEdges(TEXT("移动取消"));
	RestoreMovementPolicy();
	return true;
}

void UFeelCombatComponent::UpdateMovementPolicy()
{
	ACharacter* Character = Cast<ACharacter>(GetOwner());
	UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
	if (!Movement)
	{
		return;
	}

	if (!bMoveActive || !ActiveMove)
	{
		RestoreMovementPolicy();
		return;
	}

	const bool bJustActivated = !bMovementPolicyActive;
	bMovementPolicyActive = true;

	// 1) 同步 3C × Combat 统一状态总线标签（驱动 CameraMode_CombatBias 与未来 GA 互斥）
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_ATTACKING, true);
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_ROTATION_LOCKED, true);

	// 2) 若挂载了策略栈自定义 CMC，压入高优先级 Locked 策略（单一写入者，彻底解耦 RootMotion）
	if (bJustActivated)
	{
		if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Movement))
		{
			FEXMovementPolicy CombatPolicy;
			CombatPolicy.RotationPolicy = EEXRotationPolicy::Locked;
			CombatPolicy.MaxSpeedScale = (ActiveMove->MovePolicy == EFeelMovePolicy::Locked) ? 0.f : 0.4f;
			CombatPolicy.bAllowMoveInput = (ActiveMove->MovePolicy != EFeelMovePolicy::Locked);
			ExCMC->PushMovementPolicy(TEXT("FeelCombat"), CombatPolicy, 60);
		}
	}
}

void UFeelCombatComponent::ResumeDeferredMove(const FGameplayTag& MoveTag)
{
	if (!MoveTag.IsValid())
	{
		return;
	}
	// 优先用被推迟那一下的原始意图：它带着输入层的 Seq 和按下帧，于是 A1 量到的是
	// 「按下 → 真正出招」的真实延迟（含拔剑），结局也能回写到时间轴（A4-10：每条按下都有结局）。
	// 没有原始意图（调试注入）时才临时构造，ActionId 从招式行的 InputTags 反推——
	// 之前拿招式标签去查输入标签表查不到，ActionId 为空导致 Intent 无效，A1 被记成 -1。
	FFeelInputIntent Intent;
	if (bHasDeferredWeaponIntent && DeferredWeaponMoveTag == MoveTag)
	{
		Intent = DeferredWeaponIntent;
	}
	else
	{
		Intent.ActionTag = MoveTag;
		Intent.Phase = EFeelInputPhase::Pressed;
		Intent.Frame = static_cast<int32>(GFrameCounter);
		Intent.WallSeconds = FPlatformTime::Seconds();
		if (const FCombatMoveRow* Row = UGameHelperStatics::GetCombatMove(this, MoveTag))
		{
			for (const FGameplayTag& InputTag : Row->InputTags.GetGameplayTagArray())
			{
				Intent.ActionId = FeelInputActionIdForTag(InputTag);
				if (!Intent.ActionId.IsNone())
				{
					break;
				}
			}
		}
	}
	bHasDeferredWeaponIntent = false;
	DeferredWeaponIntent = FFeelInputIntent();

	// 重新取一次移动意图：拔剑期间玩家可能已经换了方向
	if (const UEXInputSubsystem* Input = ResolveInputSubsystem())
	{
		const FVector2D Raw = Input->GetValue2D(TAG_EX_INPUT_MOVE);
		Intent.MoveIntent = FVector(Raw.X, Raw.Y, 0.f);
	}
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 武器就绪，兑现被推迟的招式 %s（A1=%d 帧）"), *MoveTag.ToString(),
		static_cast<int32>(GFrameCounter) - Intent.Frame);
	// ExecutedCount 由 ExecuteMove 内部记，这里不能再加一次（之前重复计数导致守恒式差 -1）
	FString RejectReason;
	if (ExecuteMove(MoveTag, Intent, &RejectReason))
	{
		ReportOutcome(Intent, EEXInputOutcome::Executed);
	}
	else
	{
		RejectPress(Intent, RejectReason.IsEmpty()
			? FString::Printf(TEXT("推迟招式 %s 兑现失败"), *MoveTag.ToString())
			: RejectReason);
	}
}

void UFeelCombatComponent::RestoreMovementPolicy()
{
	// 无论是否曾经标记 bMovementPolicyActive，先确保判定窗、ASC 状态标签与自定义 CMC 策略对称清理
	EndActiveHitWindow();
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_ATTACKING, false);
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_ROTATION_LOCKED, false);
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_IFRAME, false);

	if (ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Character->GetCharacterMovement()))
		{
			ExCMC->PopMovementPolicy(TEXT("FeelCombat"));
		}
	}

	if (!bMovementPolicyActive)
	{
		// 没接管过策略：位移锁也不该由这里管（可能压根没持有）
		ReleaseMoveBlock();
		return;
	}

	bMovementPolicyActive = false;
	bChainAimValid = false;

	// 归还位移锁：招式结束（含取消/闪避/移动打断）必须让玩家能动。
	ReleaseMoveBlock();

	// 装备层仍然要在这一刻拿到「招式链结束」：它管的是剑（Attacking → Drawn + 收刀计时）
	OnMovePolicyRestored.Broadcast();
}

void UFeelCombatComponent::SyncCombatStateTag(const FGameplayTag& StateTag, bool bShouldHave)
{
	if (!StateTag.IsValid())
	{
		return;
	}

	const bool bHasLocal = AppliedStateTags.HasTagExact(StateTag);
	if (bHasLocal == bShouldHave)
	{
		return;
	}

	UAbilitySystemComponent* ASC = nullptr;
	if (IAbilitySystemInterface* ASI = Cast<IAbilitySystemInterface>(GetOwner()))
	{
		ASC = ASI->GetAbilitySystemComponent();
	}

	if (bShouldHave)
	{
		if (ASC)
		{
			ASC->AddLooseGameplayTag(StateTag);
			AppliedStateTags.AddTag(StateTag);
		}
	}
	else
	{
		if (ASC)
		{
			ASC->RemoveLooseGameplayTag(StateTag);
		}
		AppliedStateTags.RemoveTag(StateTag);
	}
}

void UFeelCombatComponent::ClearAllCombatStateTags()
{
	if (AppliedStateTags.IsEmpty())
	{
		return;
	}

	if (IAbilitySystemInterface* ASI = Cast<IAbilitySystemInterface>(GetOwner()))
	{
		if (UAbilitySystemComponent* ASC = ASI->GetAbilitySystemComponent())
		{
			ASC->RemoveLooseGameplayTags(AppliedStateTags);
		}
	}
	AppliedStateTags.Reset();
}

UFeelDebugHarnessComponent* UFeelCombatComponent::ResolveDebugHarness() const
{
	return GetOwner() ? GetOwner()->FindComponentByClass<UFeelDebugHarnessComponent>() : nullptr;
}

void UFeelCombatComponent::ScheduleAutoTest(float DelaySeconds)
{
	if (!GetWorld())
	{
		return;
	}
	GetWorld()->GetTimerManager().SetTimer(
		AutoTestTimer, this, &UFeelCombatComponent::RunAutoTest,
		FMath::Max(0.01f, DelaySeconds), /*bLoop=*/false);
}

void UFeelCombatComponent::RunAutoTest()
{
	UWorld* World = GetWorld();
	UFeelTransitionProbe* Trans = UFeelTransitionProbe::FindOrCreateForPlayer(World);
	if (!World || !Trans)
	{
		UE_LOG(LogFeel, Warning, TEXT("[Feel] AutoTest 跳过：没有 World / 过渡探针"));
		return;
	}
	if (IsInHitstop())
	{
		// 顿帧里开始会污染时序，等一拍再来
		ScheduleAutoTest(0.5f);
		return;
	}

	UE_LOG(LogFeel, Display,
		TEXT("[Feel] AutoTest：0.5s 抓基线并开始采集 → 1.0s 出招 → 2.4s 取消窗口内再按 → 3.8s 第三次 → 6.2s 收尾"));

	// 自诊断：如果取消窗口里的按键一条都没被接受，八成是数据没配连段目标（见验证报告 §8.2）
	const int32 CancelBefore = CancelCount;
	const int32 RejectBefore = RejectedIntentCount;

	TWeakObjectPtr<UFeelCombatComponent> WeakThis(this);
	TWeakObjectPtr<UFeelTransitionProbe> WeakTrans(Trans);
	FTimerManager& Timers = World->GetTimerManager();

	auto Schedule = [&Timers](float DelaySeconds, TFunction<void()> Fn)
	{
		FTimerHandle Handle;
		Timers.SetTimer(Handle, FTimerDelegate::CreateLambda(MoveTemp(Fn)), DelaySeconds, false);
	};

	Schedule(0.5f, [WeakTrans]()
	{
		if (UFeelTransitionProbe* T = WeakTrans.Get())
		{
			T->CaptureBaseline();
			T->StartCapture(TEXT("autotest"));
		}
	});

	// 时间点是按 30fps 录制的这一招算的：取消窗口 #0 = 第 36–48 帧（1.2–1.6s）
	// → 第 2 次在 1.0+1.4=2.4s 按；第 2 招的窗口 = 3.6–4.0s → 第 3 次在 3.8s 按
	for (const float ImpactTime : { 1.0f, 2.4f, 3.8f })
	{
		Schedule(ImpactTime, [WeakThis]()
		{
			if (UFeelCombatComponent* Self = WeakThis.Get())
			{
				Self->DebugInjectAttack();
			}
		});
	}

	Schedule(6.2f, [WeakTrans]()
	{
		UFeelTransitionProbe* T = WeakTrans.Get();
		if (!T)
		{
			return;
		}
		T->StopCapture();
		const FString Path = T->DumpCsv();
		T->DumpSummary();
		UE_LOG(LogFeel, Display, TEXT("[Feel] AutoTest 完成：%s（%d 行，%d 条招式记录）"),
			*Path, T->GetRowCount(), T->GetMoveRecords().Num());

		for (const FFeelMoveRecord& R : T->GetMoveRecords())
		{
			UE_LOG(LogFeel, Display,
				TEXT("[Feel] 招式 %s：in %d / out %d 帧，D0 %.1f°，峰值角速度 %.0f deg/s（%s），脚滑 %.1f/%.1f，A1 %d，顿帧 %d"),
				*R.MoveTag, R.BlendInFrames, R.BlendOutFrames, R.PoseDistAtBlendOut,
				R.PeakAngVel, *R.PeakAngVelBone.ToString(), R.MeanSlide, R.PeakSlide,
				R.InputToLogicFrames, R.HitstopFrames);
		}
	});

	// 收尾判定放在最后一个定时器里（用当时的计数做差）
	{
		TWeakObjectPtr<UFeelCombatComponent> WeakVerdict(this);
		FTimerHandle VerdictHandle;
		Timers.SetTimer(VerdictHandle, FTimerDelegate::CreateLambda([WeakVerdict, CancelBefore, RejectBefore]()
		{
			if (UFeelCombatComponent* Self = WeakVerdict.Get())
			{
				const int32 CancelDelta = Self->GetCancelCount() - CancelBefore;
				const int32 RejectDelta = Self->GetRejectedIntentCount() - RejectBefore;
				UE_LOG(LogFeel, Display, TEXT("[Feel] AutoTest 判定：取消 %d 次 / 拒绝 %d 次"), CancelDelta, RejectDelta);
				if (CancelDelta == 0)
				{
					UE_LOG(LogFeel, Warning,
						TEXT("[Feel] AutoTest：取消窗口内的按键一条都没被接受 —— 检查 DT_CombatMoves 的 NextMoveTag / CancelTargets（见 Docs/FEEL_LAB_验证报告_v1.md §8.2）"));
				}
			}
		}), 6.4f, false);
	}
}

void UFeelCombatComponent::DebugInjectAttack()
{
	// 走引擎注入，与真实按键同一条链路（含缓冲、窗口仲裁）
	{
		UEXPawnInputComponent* Agent = InputAgent.Get();
		const APawn* Pawn = Cast<APawn>(GetOwner());
		const APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
		const ULocalPlayer* LP = PC ? PC->GetLocalPlayer() : nullptr;
		UEnhancedInputLocalPlayerSubsystem* EIS = LP ? LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
		const UInputAction* Action = Agent ? Agent->FindActionForTag(TAG_EX_INPUT_LIGHT) : nullptr;

		if (EIS && Action)
		{
			static const TArray<UInputModifier*> NoModifiers;
			static const TArray<UInputTrigger*> NoTriggers;
			EIS->InjectInputForAction(Action, FInputActionValue(true), NoModifiers, NoTriggers);
			return;
		}
	}

	// 回退（注入不可用）：直接构造意图（含顿帧缓冲、窗口仲裁），时间戳由代码生成
	FFeelInputIntent Intent;
	Intent.ActionId = FName(FeelInputAction::Light);
	Intent.Phase = EFeelInputPhase::Pressed;
	Intent.Frame = static_cast<int32>(GFrameCounter);
	Intent.WallSeconds = FPlatformTime::Seconds();
	OnInputIntent(Intent);
}

FGameplayTag UFeelCombatComponent::GetIntentInputTag(const FFeelInputIntent& Intent) const
{
	if (Intent.ActionTag.IsValid())
	{
		return Intent.ActionTag;
	}

	// 调试注入 / 旧路径没有 ActionTag：按 ActionId 反推，保证与真实按键同一条判定
	if (Intent.ActionId == FName(FeelInputAction::Light))  { return TAG_EX_INPUT_LIGHT; }
	if (Intent.ActionId == FName(FeelInputAction::Heavy))  { return TAG_EX_INPUT_HEAVY; }
	if (Intent.ActionId == FName(FeelInputAction::Dodge))  { return TAG_EX_INPUT_DODGE; }
	if (Intent.ActionId == FName(FeelInputAction::LockOn)) { return TAG_EX_INPUT_LOCKON; }
	return FGameplayTag();
}

void UFeelCombatComponent::ScheduleScriptedPress(const FGameplayTag& Tag, int32 MoveFrame, bool bOnHitstopBegin)
{
	if (!Tag.IsValid())
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] 脚本按下：标签无效"));
		return;
	}

	FFeelScriptedPress Press;
	Press.Tag = Tag;
	Press.bOnHitstopBegin = bOnHitstopBegin;
	Press.AtMoveFrame = bOnHitstopBegin ? INDEX_NONE : MoveFrame;
	ScriptedPresses.Add(Press);

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 脚本按下已排队：%s @ %s（队列 %d 条）"),
		*Tag.ToString(), bOnHitstopBegin ? TEXT("顿帧开始") : *FString::Printf(TEXT("逻辑帧 %d"), MoveFrame),
		ScriptedPresses.Num());
}

void UFeelCombatComponent::ClearScriptedPresses()
{
	ScriptedPresses.Reset();
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 脚本按下已清空"));
}

void UFeelCombatComponent::DumpScriptedPresses() const
{
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 脚本按下 %d 条"), ScriptedPresses.Num());
	for (const FFeelScriptedPress& Press : ScriptedPresses)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat]   %s @ %s"), *Press.Tag.ToString(),
			Press.bOnHitstopBegin ? TEXT("顿帧开始") : *FString::Printf(TEXT("逻辑帧 %d"), Press.AtMoveFrame));
	}
}

void UFeelCombatComponent::FireScriptedPress(const FFeelScriptedPress& Press)
{
	if (Press.bReal)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 脚本真按键：%s @逻辑帧 %d"), *Press.Tag.ToString(), CurrentFrame);
		InjectRealPress(Press.Tag);
		return;
	}

	const FName ActionId = FeelInputActionIdForTag(Press.Tag);
	if (ActionId.IsNone())
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] 脚本按下：%s 不是战斗层管的输入标签"), *Press.Tag.ToString());
		return;
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 脚本按下：%s @逻辑帧 %d（引擎帧 %llu）"),
		*Press.Tag.ToString(), CurrentFrame, GFrameCounter);

	FFeelInputIntent Intent;
	Intent.ActionId = ActionId;
	Intent.ActionTag = Press.Tag;
	Intent.Phase = EFeelInputPhase::Pressed;
	Intent.Frame = static_cast<int32>(GFrameCounter);
	Intent.WallSeconds = FPlatformTime::Seconds();
	Intent.Seq = 0;   // 脚本注入不是真实按键，不写输入时间轴

	OnInputIntent(Intent);
}

void UFeelCombatComponent::FireScriptedPressesForFrame(int32 MoveFrame)
{
	if (ScriptedPresses.Num() == 0 || !bMoveActive)
	{
		return;
	}

	// 先摘出来再注入：注入可能立即出招（重置 CurrentFrame），不能边遍历边改状态
	TArray<FFeelScriptedPress> Fires;
	for (int32 Index = ScriptedPresses.Num() - 1; Index >= 0; --Index)
	{
		const FFeelScriptedPress& Press = ScriptedPresses[Index];
		if (!Press.bOnHitstopBegin && Press.AtMoveFrame == MoveFrame)
		{
			Fires.Add(Press);
			ScriptedPresses.RemoveAt(Index);
		}
	}

	for (int32 Index = Fires.Num() - 1; Index >= 0; --Index)
	{
		FireScriptedPress(Fires[Index]);
	}
}

void UFeelCombatComponent::FireScriptedPressesOnHitstop()
{
	if (ScriptedPresses.Num() == 0)
	{
		return;
	}

	TArray<FFeelScriptedPress> Fires;
	for (int32 Index = ScriptedPresses.Num() - 1; Index >= 0; --Index)
	{
		if (ScriptedPresses[Index].bOnHitstopBegin)
		{
			Fires.Add(ScriptedPresses[Index]);
			ScriptedPresses.RemoveAt(Index);
		}
	}

	for (int32 Index = Fires.Num() - 1; Index >= 0; --Index)
	{
		FireScriptedPress(Fires[Index]);
	}
}

bool UFeelCombatComponent::InjectRealPress(const FGameplayTag& Tag)
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	const ULocalPlayer* LP = PC ? PC->GetLocalPlayer() : nullptr;
	UEnhancedInputLocalPlayerSubsystem* EIS = LP ? LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	UEXPawnInputComponent* Agent = InputAgent.Get();
	const UInputAction* Action = Agent ? Agent->FindActionForTag(Tag) : nullptr;

	if (!EIS || !Action)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] 真按键注入失败：%s（EIS=%d，IA=%d）"),
			*Tag.ToString(), EIS ? 1 : 0, Action ? 1 : 0);
		return false;
	}

	static const TArray<UInputModifier*> NoModifiers;
	static const TArray<UInputTrigger*> NoTriggers;
	EIS->InjectInputForAction(Action, FInputActionValue(true), NoModifiers, NoTriggers);
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 真按键注入：%s"), *Tag.ToString());
	return true;
}

bool UFeelCombatComponent::FireA4ForcedHitstop(int32 MoveFrame)
{
	for (int32 Index = A4ForcedHitstops.Num() - 1; Index >= 0; --Index)
	{
		if (A4ForcedHitstops[Index].AtMoveFrame != MoveFrame)
		{
			continue;
		}

		const int32 Frames = A4ForcedHitstops[Index].Frames;
		A4ForcedHitstops.RemoveAt(Index);
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 验收脚本：第 %d 帧强制顿帧 %d 帧"), MoveFrame, Frames);
		BeginHitstop(Frames);
		return true;
	}
	return false;
}

void UFeelCombatComponent::DumpInputHistory() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	const UEXInputSubsystem* Sub = PC ? UEXInputSubsystem::Get(PC) : nullptr;
	if (!Sub)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 输入历史：输入子系统不可用"));
		return;
	}

	auto IsCombatTag = [](const FGameplayTag& Tag) -> bool
	{
		return Tag == TAG_EX_INPUT_LIGHT || Tag == TAG_EX_INPUT_HEAVY
			|| Tag == TAG_EX_INPUT_DODGE || Tag == TAG_EX_INPUT_LOCKON;
	};

	TArray<FEXInputRecord> Rows;
	Sub->GetTrace().ForEachRecent(128, [&Rows, &IsCombatTag](const FEXInputRecord& Rec)
	{
		if (Rec.Phase == ETriggerEvent::Started && IsCombatTag(Rec.InputTag))
		{
			Rows.Add(Rec);
		}
	});

	int32 Executed = 0, Buffered = 0, Expired = 0, Rejected = 0, Unjudged = 0;
	for (const FEXInputRecord& Rec : Rows)
	{
		switch (Rec.Outcome)
		{
		case EEXInputOutcome::Executed: ++Executed; break;
		case EEXInputOutcome::Buffered: ++Buffered; break;
		case EEXInputOutcome::Expired:  ++Expired;  break;
		case EEXInputOutcome::Rejected: ++Rejected; break;
		default: ++Unjudged; break;
		}
	}

	UE_LOG(LogFeel, Display,
		TEXT("[FeelCombat] 输入历史：战斗按下 %d 条｜执行 %d / 缓冲 %d / 过期 %d / 拒绝 %d / 未判定 %d"),
		Rows.Num(), Executed, Buffered, Expired, Rejected, Unjudged);

	const int32 First = FMath::Max(0, Rows.Num() - 16);
	for (int32 Index = Rows.Num() - 1; Index >= First; --Index)
	{
		const FEXInputRecord& Rec = Rows[Index];
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat]   #%llu %s 引擎帧=%llu %s"),
			Rec.Seq, *Rec.InputTag.ToString(), Rec.Frame, *EXInput::DescribeOutcome(Rec.Outcome));
	}
}

void UFeelCombatComponent::LoadA4Script()
{
	// 验收脚本：一行一条指令，# 起注释
	//   start <标签>              立即按一次（起手；走 OnInputIntent，无 Seq）
	//   <帧> <标签>               本招第 N 逻辑帧按一次
	//   hitstop <标签>            顿帧开始那一刻按一次
	//   <帧> ForceHitstop <帧数>  第 N 逻辑帧强制顿帧（不依赖命中判定）
	//   任何脚本结束时都会在 3s 后打印守恒式 + 输入历史
	const FString Path = FPaths::ProjectSavedDir() / TEXT("A4Script.txt");
	if (!FPaths::FileExists(Path))
	{
		return;
	}

	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		return;
	}

	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines, /*bCullEmpty=*/false);

	FString StartTagName;
	FString InjectStartTagName;
	int32 Queued = 0;

	for (const FString& RawLine : Lines)
	{
		FString Line = RawLine.TrimStartAndEnd();
		const int32 CommentIndex = Line.Find(TEXT("#"));
		if (CommentIndex != INDEX_NONE)
		{
			Line = Line.Left(CommentIndex).TrimStartAndEnd();
		}
		if (Line.IsEmpty())
		{
			continue;
		}

		TArray<FString> Tokens;
		Line.ParseIntoArrayWS(Tokens);
		if (Tokens.Num() == 0)
		{
			continue;
		}

		const FString& Head = Tokens[0];

		if (Head.Equals(TEXT("start"), ESearchCase::IgnoreCase) && Tokens.Num() >= 2)
		{
			StartTagName = Tokens[1];
			continue;
		}

		if (Head.Equals(TEXT("hitstop"), ESearchCase::IgnoreCase) && Tokens.Num() >= 2)
		{
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*Tokens[1]), false);
			if (Tag.IsValid())
			{
				ScheduleScriptedPress(Tag, INDEX_NONE, /*bOnHitstopBegin=*/true);
				++Queued;
			}
			continue;
		}

		// 顿帧上限（A4-7 需要把上限调到小于提前量）：maxbuffer <N>
		if (Head.Equals(TEXT("maxbuffer"), ESearchCase::IgnoreCase) && Tokens.Num() >= 2)
		{
			if (UFeelTuningSubsystem* TuningSystem = UFeelTuningSubsystem::Get(this))
			{
				TuningSystem->SetByName(TEXT("MaxBufferFrames"), Tokens[1]);
				UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 验收脚本：MaxBufferFrames = %s"), *Tokens[1]);
			}
			continue;
		}

		// 帧率对照（A4-6）：maxfps <N>
		if (Head.Equals(TEXT("maxfps"), ESearchCase::IgnoreCase) && Tokens.Num() >= 2)
		{
			if (IConsoleVariable* MaxFPS = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
			{
				MaxFPS->Set(*Tokens[1], ECVF_SetByCode);
				UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 验收脚本：t.MaxFPS = %s"), *Tokens[1]);
			}
			continue;
		}

		// 空闲时真按键注入：inject <标签>
		if (Head.Equals(TEXT("inject"), ESearchCase::IgnoreCase) && Tokens.Num() >= 2)
		{
			InjectStartTagName = Tokens[1];
			continue;
		}

		// 强制顿帧：<帧> ForceHitstop <顿帧数>（也接受 ForceHitstop <帧> <顿帧数>）
		if (Tokens.Num() >= 3 && Tokens[1].Equals(TEXT("ForceHitstop"), ESearchCase::IgnoreCase))
		{
			FFeelA4Hitstop Forced;
			Forced.AtMoveFrame = FCString::Atoi(*Tokens[0]);
			Forced.Frames = FCString::Atoi(*Tokens[2]);
			A4ForcedHitstops.Add(Forced);
			continue;
		}
		if (Head.Equals(TEXT("ForceHitstop"), ESearchCase::IgnoreCase) && Tokens.Num() >= 3)
		{
			FFeelA4Hitstop Forced;
			Forced.AtMoveFrame = FCString::Atoi(*Tokens[1]);
			Forced.Frames = FCString::Atoi(*Tokens[2]);
			A4ForcedHitstops.Add(Forced);
			continue;
		}

		// 第 N 逻辑帧真按键注入：<帧> inject <标签>
		if (Tokens.Num() >= 3 && Tokens[1].Equals(TEXT("inject"), ESearchCase::IgnoreCase))
		{
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*Tokens[2]), false);
			if (Tag.IsValid())
			{
				FFeelScriptedPress Press;
				Press.Tag = Tag;
				Press.AtMoveFrame = FCString::Atoi(*Tokens[0]);
				Press.bReal = true;
				ScriptedPresses.Add(Press);
				++Queued;
			}
			continue;
		}

		if (Tokens.Num() >= 2)
		{
			const int32 Frame = FCString::Atoi(*Tokens[0]);
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*Tokens[1]), false);
			if (Tag.IsValid())
			{
				ScheduleScriptedPress(Tag, Frame, /*bOnHitstopBegin=*/false);
				++Queued;
			}
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 验收脚本已加载：%d 条按帧注入，%d 条强制顿帧，start=%s（%s）"),
		Queued, A4ForcedHitstops.Num(), StartTagName.IsEmpty() ? TEXT("无") : *StartTagName, *Path);

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (!StartTagName.IsEmpty() || !InjectStartTagName.IsEmpty())
	{
		const bool bRealStart = StartTagName.IsEmpty();
		const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(
			FName(*((bRealStart ? InjectStartTagName : StartTagName))), false);

		if (Tag.IsValid())
		{
			TWeakObjectPtr<UFeelCombatComponent> WeakThis(this);
			FTimerHandle StartTimer;
			World->GetTimerManager().SetTimer(StartTimer, FTimerDelegate::CreateWeakLambda(this, [WeakThis, Tag, bRealStart]()
			{
				if (UFeelCombatComponent* Self = WeakThis.Get())
				{
					FFeelScriptedPress Press;
					Press.Tag = Tag;
					Press.bReal = bRealStart;
					Self->FireScriptedPress(Press);
				}
			}), 0.5f, false);
		}
	}

	// 结束时自动打印守恒式与输入历史（无控制台也能从日志验收 A4-10）
	FTimerHandle DumpTimer;
	TWeakObjectPtr<UFeelCombatComponent> WeakSelf(this);
	World->GetTimerManager().SetTimer(DumpTimer, FTimerDelegate::CreateWeakLambda(this, [WeakSelf]()
	{
		if (UFeelCombatComponent* Self = WeakSelf.Get())
		{
			// 实际帧率：A4-6 要证明帧率无关，必须先确认两次运行真的不同
			{
				const double Delta = FApp::GetDeltaTime();
				UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 实际 DeltaTime=%.4fs → %.1f fps"), Delta, Delta > 0.0 ? 1.0 / Delta : 0.0);
			}
			Self->DumpMoveState();
			Self->DumpInputHistory();
		}
	}), 3.0f, false);
}

bool UFeelCombatComponent::IsBufferable(const FFeelInputIntent& Intent, FGameplayTag& OutEntryTag) const
{
	return ResolveEntryTag(Intent, OutEntryTag);
}

void UFeelCombatComponent::ReportOutcome(const FFeelInputIntent& Intent, EEXInputOutcome Outcome)
{
	if (Intent.Seq == 0)
	{
		return;   // 调试注入/旧路径没有序号，不写时间轴
	}
	if (const UEXInputSubsystem* Input = ResolveInputSubsystem())
	{
		const_cast<UEXInputSubsystem*>(Input)->SetInputOutcome(Intent.Seq, Outcome);
	}
}

void UFeelCombatComponent::BufferEdge(const FFeelInputIntent& Intent, const TCHAR* Source)
{
	static constexpr int32 MaxEdges = 8;
	if (PendingEdges.Num() >= MaxEdges)
	{
		// 队列满：丢最旧的一条，但必须记账（D-07：未兑现的输入不能静默消失）
		ExpireEdge(0, TEXT("缓冲队列已满，丢最旧"));
	}

	FFeelPendingEdge Edge;
	Edge.Intent = Intent;
	Edge.MoveFrame = CurrentFrame;
	PendingEdges.Add(Edge);

	++BufferedCount;
	ReportOutcome(Intent, EEXInputOutcome::Buffered);

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 意图已缓冲 %s（%s，第 %d 逻辑帧，队列 %d 条）"),
		*Intent.ActionId.ToString(), Source, CurrentFrame, PendingEdges.Num());
}

void UFeelCombatComponent::ExpireEdge(int32 Index, const TCHAR* Reason)
{
	if (!PendingEdges.IsValidIndex(Index))
	{
		return;
	}

	const FFeelPendingEdge Edge = PendingEdges[Index];
	PendingEdges.RemoveAt(Index);

	++ExpiredIntentCount;
	++DiscardedCount;
	ReportOutcome(Edge.Intent, EEXInputOutcome::Expired);

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 缓冲过期 %s（缓冲于第 %d 逻辑帧，现在第 %d 帧：%s）"),
		*Edge.Intent.ActionId.ToString(), Edge.MoveFrame, CurrentFrame, Reason);
}

void UFeelCombatComponent::ExpireAllPendingEdges(const TCHAR* Reason)
{
	if (PendingEdges.Num() == 0)
	{
		return;
	}

	const int32 Count = PendingEdges.Num();
	while (PendingEdges.Num() > 0)
	{
		ExpireEdge(PendingEdges.Num() - 1, Reason);
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 缓冲作废 %d 条（%s）"), Count, Reason);
}

void UFeelCombatComponent::RejectPress(const FFeelInputIntent& Intent, const FString& Reason)
{
	++DiscardedCount;
	++RejectedIntentCount;
	ReportOutcome(Intent, EEXInputOutcome::Rejected);
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 输入被拒绝：%s（%s）"), *Intent.ActionId.ToString(), *Reason);
}

bool UFeelCombatComponent::RedeemAtMoveEnd()
{
	if (PendingEdges.Num() == 0)
	{
		return false;
	}

	// 招式已经走到末尾：年龄改用「总帧 - 缓冲帧」
	const int32 TotalFrames = ActiveTiming.GetTotalFrames();
	const int32 MaxAge = GetMaxBufferFrames();

	int32 BestIndex = INDEX_NONE;
	FGameplayTag BestTag;
	int32 BestPriority = MIN_int32;
	uint64 BestSeq = 0;

	for (int32 Index = 0; Index < PendingEdges.Num(); ++Index)
	{
		const FFeelPendingEdge& Edge = PendingEdges[Index];
		const int32 Age = TotalFrames - Edge.MoveFrame;
		if (MaxAge > 0 && Age > MaxAge)
		{
			continue;
		}

		FString Reason;
		if (!CanStartMove(Edge.Intent, Reason))
		{
			continue;
		}

		FGameplayTag Tag;
		if (!ResolveEntryTag(Edge.Intent, Tag))
		{
			continue;
		}

		const FCombatMoveRow* Row = UGameHelperStatics::GetCombatMove(this, Tag);
		const int32 Priority = Row ? Row->Priority : 0;
		if (Priority > BestPriority || (Priority == BestPriority && Edge.Intent.Seq > BestSeq))
		{
			BestIndex = Index;
			BestTag = Tag;
			BestPriority = Priority;
			BestSeq = Edge.Intent.Seq;
		}
	}

	if (BestIndex == INDEX_NONE)
	{
		// 失败：照常回站架；边沿记 Expired（方案 §4.6.3）
		ExpireAllPendingEdges(TEXT("招式结束，没有可起手的下一招"));
		return false;
	}

	const FFeelInputIntent Chosen = PendingEdges[BestIndex].Intent;
	PendingEdges.RemoveAt(BestIndex);

	// 其余边沿被选中的下一招取代：逐条记 Expired，不静默丢弃
	ExpireAllPendingEdges(TEXT("招式结束，被选中的下一招取代"));

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 招式结束兑现：直接起 %s（优先级 %d，不回站架）"),
		*BestTag.ToString(), BestPriority);

	const int32 DeferredBefore = PendingWeaponCount;
	FString RejectReason;
	if (!ExecuteMove(BestTag, Chosen, &RejectReason))
	{
		if (PendingWeaponCount > DeferredBefore)
		{
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 招式结束兑现推迟：等拔剑（%s）"), *BestTag.ToString());
			return true;   // 输入已交给装备层，不算失败
		}
		RejectPress(Chosen, RejectReason.IsEmpty()
			? FString::Printf(TEXT("招式结束兑现目标 %s 未能起手"), *BestTag.ToString())
			: RejectReason);
		return false;
	}
	ReportOutcome(Chosen, EEXInputOutcome::Executed);
	return true;
}

void UFeelCombatComponent::PurgeExpiredEdges()
{
	// 缓冲有寿命：年龄按招式逻辑帧计（与帧率无关），顿帧期间 CurrentFrame 冻结，年龄不增长
	const int32 MaxAge = GetMaxBufferFrames();
	if (MaxAge <= 0 || PendingEdges.Num() == 0)
	{
		return;
	}

	for (int32 Index = PendingEdges.Num() - 1; Index >= 0; --Index)
	{
		if (CurrentFrame - PendingEdges[Index].MoveFrame > MaxAge)
		{
			ExpireEdge(Index, TEXT("超过缓冲上限"));
		}
	}
}

namespace
{
	/** 行的实际招式标签：MoveTag 优先，其次行名（与 FeelTableManager 建立索引的规则一致） */
	FGameplayTag ResolveRowTag(const FName& RowName, const FCombatMoveRow& Row)
	{
		return Row.MoveTag.IsValid() ? Row.MoveTag : FGameplayTag::RequestGameplayTag(RowName, false);
	}
}

bool UFeelCombatComponent::ResolveEntryTag(const FFeelInputIntent& Intent, FGameplayTag& OutTag) const
{
	const bool bLightInput = (Intent.ActionId == FName(FeelInputAction::Light));

	// ① 轻攻击：逻辑与旧版一致（连段入口优先，否则当前招）
	if (bLightInput)
	{
		if (ComboEntryTag.IsValid())
		{
			OutTag = ComboEntryTag;
			return true;
		}

		OutTag = ActiveMoveTag;
		return OutTag.IsValid();
	}

	// ② 其余输入：候选 = InputTags 包含该标签的行（方案 §4.7）
	const FGameplayTag InputTag = GetIntentInputTag(Intent);
	if (!InputTag.IsValid())
	{
		return false;
	}

	UFeelTableManager* Manager = UFeelTableManager::Get(this);
	if (!Manager)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] ResolveEntryTag：找不到表管理器，无法按 InputTags 匹配"));
		return false;
	}

	const FCombatMoveRow* ComboRow = ComboEntryTag.IsValid() ? Manager->FindCombatMove(ComboEntryTag) : nullptr;
	const FCombatMoveRow* ActiveRow = ActiveMoveTag.IsValid() ? Manager->FindCombatMove(ActiveMoveTag) : nullptr;

	const FCombatMoveRow* BestRow = nullptr;
	FName BestRowName;
	int32 BestPriority = MIN_int32;

	for (const FName& RowName : Manager->GetAllMoveRowNames())
	{
		const FCombatMoveRow* Row = Manager->FindRow<FCombatMoveRow>(FeelTable::CombatMoves, RowName);
		if (!Row)
		{
			continue;
		}

		// 空 InputTags 的行对非轻输入不算候选（不填表的旧数据行为不变）
		if (Row->InputTags.Num() == 0 || !Row->InputTags.HasTag(InputTag))
		{
			continue;
		}

		const FGameplayTag RowTag = ResolveRowTag(RowName, *Row);
		if (!RowTag.IsValid())
		{
			continue;
		}

		// 顺序：连段入口 > 当前招 > 优先级最高 > 行名最小
		bool bBetter = false;
		if (BestRow == nullptr)
		{
			bBetter = true;
		}
		else
		{
			const bool bNewIsCombo = (ComboRow == Row);
			const bool bBestIsCombo = (ComboRow == BestRow);
			const bool bNewIsActive = (ActiveRow == Row);
			const bool bBestIsActive = (ActiveRow == BestRow);

			if (bNewIsCombo != bBestIsCombo)
			{
				bBetter = bNewIsCombo;
			}
			else if (bNewIsActive != bBestIsActive)
			{
				bBetter = bNewIsActive;
			}
			else if (Row->Priority != BestPriority)
			{
				bBetter = Row->Priority > BestPriority;
			}
			else
			{
				bBetter = RowName.LexicalLess(BestRowName);
			}
		}

		if (bBetter)
		{
			BestRow = Row;
			BestRowName = RowName;
			BestPriority = Row->Priority;
			OutTag = RowTag;
		}
	}

	if (!BestRow)
	{
		UE_LOG(LogFeel, Verbose, TEXT("[FeelCombat] ResolveEntryTag：没有 InputTags 含 %s 的行"), *InputTag.ToString());
		return false;
	}

	return OutTag.IsValid();
}

bool UFeelCombatComponent::ResolveCancelTarget(const FCombatWindowState& WindowState,
	const FFeelInputIntent& Intent, FGameplayTag& OutTag) const
{
	if (!ActiveMove)
	{
		return false;
	}

	// 候选来源（从具体到宽泛）：
	//   ① 窗口白名单 AllowMoveTags（"这个窗口只能接这几招"）
	//   ② 行级 CancelTargets（"这一招能取消到哪些招"）
	//   ③ 行级 NextMoveTag（单目标兜底）
	// InputTags 是过滤条件：行的 InputTags 非空时，只有包含本次输入标签的候选才算数（方案 §4.7）
	const FCombatWindow* Window = ActiveTiming.CancelWindows.IsValidIndex(WindowState.CancelWindowIndex)
		? &ActiveTiming.CancelWindows[WindowState.CancelWindowIndex]
		: nullptr;

	const FGameplayTag InputTag = GetIntentInputTag(Intent);

	auto MatchesInput = [&InputTag](const FCombatMoveRow& Row) -> bool
	{
		return Row.InputTags.Num() == 0 || (InputTag.IsValid() && Row.InputTags.HasTag(InputTag));
	};

	auto PickFirstExisting = [this, &MatchesInput](const FGameplayTagContainer& Source) -> FGameplayTag
	{
		for (const FGameplayTag& Allowed : Source.GetGameplayTagArray())
		{
			if (const FCombatMoveRow* Row = UGameHelperStatics::GetCombatMove(this, Allowed))
			{
				if (MatchesInput(*Row))
				{
					return Allowed;
				}
			}
		}
		return FGameplayTag();
	};

	FGameplayTag Candidate;
	if (Window && Window->AllowMoveTags.Num() > 0)
	{
		Candidate = PickFirstExisting(Window->AllowMoveTags);
	}
	else if (!ActiveMove->CancelTargets.IsEmpty())
	{
		Candidate = PickFirstExisting(ActiveMove->CancelTargets);
	}
	else
	{
		Candidate = ActiveMove->NextMoveTag;
		if (const FCombatMoveRow* NextRow = UGameHelperStatics::GetCombatMove(this, Candidate))
		{
			if (!MatchesInput(*NextRow))
			{
				Candidate = FGameplayTag();
			}
		}
	}

	if (!Candidate.IsValid())
	{
		// 静默丢弃是"按了没反应"的主要来源：把原因写出来
		UE_LOG(LogFeel, Display,
			TEXT("[FeelCombat] 取消被拒绝：%s 第 %d 帧没有可接的下一招（输入=%s，NextMoveTag=%s，CancelTargets=%d，窗口白名单=%d）"),
			*ActiveMoveTag.ToString(), CurrentFrame,
			InputTag.IsValid() ? *InputTag.ToString() : TEXT("无"),
			ActiveMove->NextMoveTag.IsValid() ? *ActiveMove->NextMoveTag.ToString() : TEXT("空"),
			ActiveMove->CancelTargets.Num(), Window ? Window->AllowMoveTags.Num() : 0);
		return false;
	}

	// 2) 行级白名单
	if (!ActiveMove->CancelTargets.IsEmpty() && !ActiveMove->CancelTargets.HasTag(Candidate))
	{
		return false;
	}

	// 3) 优先级：低优先级招不能打断高优先级招（数据缺省都是 40，等价于放行）
	const FCombatMoveRow* CandidateRow = UGameHelperStatics::GetCombatMove(this, Candidate);
	if (!CandidateRow)
	{
		return false;
	}
	if (CandidateRow->Priority < ActiveMove->Priority)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 优先级不足：%s(%d) < %s(%d)"),
			*Candidate.ToString(), CandidateRow->Priority, *ActiveMoveTag.ToString(), ActiveMove->Priority);
		return false;
	}

	OutTag = Candidate;
	return true;
}

int32 UFeelCombatComponent::GetMaxBufferFrames() const
{
	if (const UFeelTuningSubsystem* TuningSystem = UFeelTuningSubsystem::Get(this))
	{
		return TuningSystem->GetTuning().MaxBufferFrames;
	}
	return 20;
}

void UFeelCombatComponent::Redeem(const FCombatWindowState& State)
{
	// 第 1 步：窗口没开就不消费任何边沿（顿帧结束时尤其重要）
	if (!State.bCanCancel && !State.bComboInputOpen)
	{
		return;
	}
	if (PendingEdges.Num() == 0)
	{
		return;
	}

	// 第 2 步：按逻辑帧淘汰过期边沿
	const int32 MaxAge = GetMaxBufferFrames();
	if (MaxAge > 0)
	{
		for (int32 Index = PendingEdges.Num() - 1; Index >= 0; --Index)
		{
			if (CurrentFrame - PendingEdges[Index].MoveFrame > MaxAge)
			{
				ExpireEdge(Index, TEXT("窗口打开前已超过缓冲上限"));
			}
		}
	}

	if (PendingEdges.Num() == 0)
	{
		return;
	}

	// 第 3 步：选优——目标招 Priority 最高，并列取 Seq 最大
	int32 BestIndex = INDEX_NONE;
	FGameplayTag BestTag;
	int32 BestPriority = MIN_int32;
	uint64 BestSeq = 0;

	for (int32 Index = 0; Index < PendingEdges.Num(); ++Index)
	{
		FGameplayTag Tag;
		if (!ResolveCancelTarget(State, PendingEdges[Index].Intent, Tag))
		{
			continue;
		}

		const FCombatMoveRow* Row = UGameHelperStatics::GetCombatMove(this, Tag);
		const int32 Priority = Row ? Row->Priority : 0;
		if (Priority > BestPriority || (Priority == BestPriority && PendingEdges[Index].Intent.Seq > BestSeq))
		{
			BestIndex = Index;
			BestTag = Tag;
			BestPriority = Priority;
			BestSeq = PendingEdges[Index].Intent.Seq;
		}
	}

	// 第 5 步：全部无法兑现 → 逐条记 Rejected（D-07）
	if (BestIndex == INDEX_NONE)
	{
		const int32 Count = PendingEdges.Num();
		TArray<FFeelInputIntent> Failed;
		Failed.Reserve(Count);
		for (const FFeelPendingEdge& Edge : PendingEdges)
		{
			Failed.Add(Edge.Intent);
		}
		PendingEdges.Reset();

		for (const FFeelInputIntent& Intent : Failed)
		{
			RejectPress(Intent, TEXT("缓冲兑现时窗口内没有匹配该输入的招"));
		}
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 缓冲兑现失败 %d 条（第 %d 帧）"), Count, CurrentFrame);
		return;
	}

	// 第 4 步：选中者执行，其余记 Expired（方案 §4.6.3 原文）
	const FFeelInputIntent Chosen = PendingEdges[BestIndex].Intent;
	PendingEdges.RemoveAt(BestIndex);

	ExpireAllPendingEdges(TEXT("被更高优先级/更晚的输入取代"));

	const int32 DeferredBefore = PendingWeaponCount;
	const int32 RedeemFrameBefore = CurrentFrame;
	FString RejectReason;
	if (!ExecuteMove(BestTag, Chosen, &RejectReason))
	{
		if (PendingWeaponCount > DeferredBefore)
		{
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 缓冲兑现推迟：等拔剑（%s）"), *BestTag.ToString());
			return;
		}
		RejectPress(Chosen, RejectReason.IsEmpty()
			? FString::Printf(TEXT("缓冲兑现目标 %s 未能起手"), *BestTag.ToString())
			: RejectReason);
		return;
	}

	++FulfilledCount;
	++CancelCount;
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 缓冲兑现：第 %d 帧 → %s（优先级 %d，窗口#%d）"),
		RedeemFrameBefore, *BestTag.ToString(), BestPriority, State.CancelWindowIndex);
	ReportOutcome(Chosen, EEXInputOutcome::Executed);
}

bool UFeelCombatComponent::RedeemFromTracePreInput(const FCombatWindowState& State)
{
	if (!State.bCanCancel && !State.bComboInputOpen)
	{
		return false;
	}

	float PreInputWindowSeconds = 0.15f;
	if (const UFeelTuningSubsystem* TuningSystem = UFeelTuningSubsystem::Get(this))
	{
		PreInputWindowSeconds = TuningSystem->GetTuning().PreInputBufferSeconds;
	}
	if (PreInputWindowSeconds <= 0.f)
	{
		return false;
	}

	const UEXInputSubsystem* InputSub = ResolveInputSubsystem();
	if (!InputSub)
	{
		return false;
	}

	const double WallNow = FPlatformTime::Seconds();
	bool bFoundCandidate = false;
	FFeelInputIntent BestIntent;
	FGameplayTag BestTag;
	int32 BestPriority = MIN_int32;
	uint64 BestSeq = 0;

	InputSub->GetTrace().ForEachRecent(16, [&](const FEXInputRecord& Rec)
	{
		if (Rec.Phase != ETriggerEvent::Started || Rec.Seq <= MoveStartInputSeq)
		{
			return;
		}
		if (Rec.Outcome != EEXInputOutcome::Rejected)
		{
			return;   // 只回查因窗口未开而被拒绝的按下；已执行/已屏蔽/已缓冲的不碰
		}
		if ((WallNow - Rec.WallTime) > static_cast<double>(PreInputWindowSeconds))
		{
			return;
		}
		if (!Rec.InputTag.IsValid() || Rec.InputTag == TAG_EX_INPUT_DODGE || Rec.InputTag == TAG_EX_INPUT_LOCKON)
		{
			return;
		}
		if (HandledInputTags.Num() > 0 && !HandledInputTags.Contains(Rec.InputTag))
		{
			return;
		}

		FFeelInputIntent Candidate;
		Candidate.ActionTag = Rec.InputTag;
		Candidate.ActionId = FeelInputActionIdForTag(Rec.InputTag);
		if (Candidate.ActionId.IsNone())
		{
			Candidate.ActionId = Rec.InputTag.GetTagName();
		}
		Candidate.Phase = EFeelInputPhase::Pressed;
		Candidate.Frame = static_cast<int32>(Rec.Frame);
		Candidate.WallSeconds = Rec.WallTime;
		Candidate.HeldSeconds = Rec.HeldSeconds;
		Candidate.Seq = Rec.Seq;

		FGameplayTag CandidateTag;
		if (!ResolveCancelTarget(State, Candidate, CandidateTag))
		{
			return;
		}

		const FCombatMoveRow* CandidateRow = UGameHelperStatics::GetCombatMove(this, CandidateTag);
		const int32 Priority = CandidateRow ? CandidateRow->Priority : 0;

		if (!bFoundCandidate || Priority > BestPriority || (Priority == BestPriority && Rec.Seq > BestSeq))
		{
			bFoundCandidate = true;
			BestIntent = Candidate;
			BestTag = CandidateTag;
			BestPriority = Priority;
			BestSeq = Rec.Seq;
		}
	});

	if (!bFoundCandidate)
	{
		return false;
	}

	const int32 RedeemFrameBefore = CurrentFrame;
	FString RejectReason;
	if (!ExecuteMove(BestTag, BestIntent, &RejectReason))
	{
		return false;
	}

	// 该按下到达时曾记过一次 Rejected / Discarded，此处升级为 Executed，保持 G4 守恒式严格成立
	if (RejectedIntentCount > 0) { --RejectedIntentCount; }
	if (DiscardedCount > 0) { --DiscardedCount; }
	++FulfilledCount;
	++CancelCount;
	ReportOutcome(BestIntent, EEXInputOutcome::Executed);

	const double LeadMs = FMath::Max(0.0, (WallNow - BestIntent.WallSeconds) * 1000.0);
	UE_LOG(LogFeel, Display,
		TEXT("[FeelCombat] 时间轴预输入回查兑现：第 %d 帧 → %s（提前 %.0f ms，Seq=#%llu，优先级 %d）"),
		RedeemFrameBefore, *BestTag.ToString(), LeadMs, BestIntent.Seq, BestPriority);
	return true;
}

void UFeelCombatComponent::UpdateStateFromWindows(const FCombatWindowState& WindowState)
{
	if (IsInHitstop())
	{
		CombatState = EFeelCombatState::Hitstop;
		return;
	}
	if (!bMoveActive)
	{
		CombatState = EFeelCombatState::Idle;
		return;
	}

	if (WindowState.bActive)
	{
		CombatState = EFeelCombatState::Active;
	}
	else if (WindowState.bStartup)
	{
		CombatState = EFeelCombatState::Startup;
	}
	else
	{
		CombatState = EFeelCombatState::Recovery;
	}
}

UAbilitySystemComponent* UFeelCombatComponent::ResolveOwnerAbilitySystem() const
{
	if (IAbilitySystemInterface* ASI = Cast<IAbilitySystemInterface>(GetOwner()))
	{
		return ASI->GetAbilitySystemComponent();
	}
	return nullptr;
}

bool UFeelCombatComponent::IsBlocking() const
{
	const UAbilitySystemComponent* ASC = ResolveOwnerAbilitySystem();
	return ASC && ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_BLOCKING);
}

bool UFeelCombatComponent::IsInParryWindow() const
{
	const UAbilitySystemComponent* ASC = ResolveOwnerAbilitySystem();
	return ASC && ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_PARRY_WINDOW);
}

bool UFeelCombatComponent::IsGuardBroken() const
{
	const UAbilitySystemComponent* ASC = ResolveOwnerAbilitySystem();
	return ASC && ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN);
}

bool UFeelCombatComponent::StartBlock()
{
	UAbilitySystemComponent* ASC = ResolveOwnerAbilitySystem();
	if (!ASC)
	{
		return false;
	}
	return ASC->TryActivateAbilitiesByTag(FGameplayTagContainer(TAG_FEEL_ABILITY_BLOCK), /*bAllowRemoteActivation=*/true);
}

void UFeelCombatComponent::StopBlock()
{
	if (UAbilitySystemComponent* ASC = ResolveOwnerAbilitySystem())
	{
		const FGameplayTagContainer BlockTags(TAG_FEEL_ABILITY_BLOCK);
		ASC->CancelAbilities(&BlockTags);
	}
}

bool UFeelCombatComponent::TryParry()
{
	UAbilitySystemComponent* ASC = ResolveOwnerAbilitySystem();
	if (!ASC)
	{
		return false;
	}
	return ASC->TryActivateAbilitiesByTag(FGameplayTagContainer(TAG_FEEL_ABILITY_PARRY), /*bAllowRemoteActivation=*/true);
}

bool UFeelCombatComponent::ConsumePendingAbilityAttack(FGameplayTag& OutMoveTag, FFeelInputIntent& OutIntent)
{
	if (!PendingAbilityAttack.bPending)
	{
		return false;
	}
	OutMoveTag = PendingAbilityAttack.MoveTag;
	OutIntent = PendingAbilityAttack.Intent;
	PendingAbilityAttack.bPending = false;
	return true;
}

void UFeelCombatComponent::ReportPendingAbilityAttackResult(bool bExecuted, const FString& RejectReason)
{
	PendingAbilityAttack.bExecuted = bExecuted;
	PendingAbilityAttack.RejectReason = RejectReason;
}

void UFeelCombatComponent::AbortActiveMove(const TCHAR* Reason)
{
	if (!bMoveActive)
	{
		return;
	}

	if (const ACharacter* ActiveCharacter = Cast<ACharacter>(GetOwner()))
	{
		USkeletalMeshComponent* Mesh = ActiveCharacter->GetMesh();
		UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
		if (Anim && CurrentMontage.IsValid())
		{
			Anim->Montage_StopWithBlendOut(FAlphaBlendArgs(0.08f), CurrentMontage.Get());
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 招式被外部中止：%s（%s）"),
		*ActiveMoveTag.ToString(), Reason ? Reason : TEXT("未注明"));

	bMoveActive = false;
	CombatState = EFeelCombatState::Idle;
	CurrentMontage = nullptr;
	if (ComboEntryTag.IsValid())
	{
		ActiveMoveTag = ComboEntryTag;
		if (const FCombatMoveRow* EntryRow = UGameHelperStatics::GetCombatMove(this, ActiveMoveTag))
		{
			ActiveMove = EntryRow;
		}
	}
	ExpireAllPendingEdges(Reason ? Reason : TEXT("外部中止"));
	RestoreMovementPolicy();
}

bool UFeelCombatComponent::CheckMoveReadOnlyGates(const FGameplayTag& MoveTag, const FCombatMoveRow*& OutRow, FString* OutRejectReason)
{
	OutRow = UGameHelperStatics::GetCombatMove(this, MoveTag);
	if (!OutRow)
	{
		const FString Reason = FString::Printf(TEXT("表里找不到招式 %s"), *MoveTag.ToString());
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] %s"), *Reason);
		if (OutRejectReason) { *OutRejectReason = Reason; }
		return false;
	}

	// 0. 破防硬直状态门禁（与 UGA_FeelAttack::ActivationBlockedTags 保持双保险一致）
	if (IsGuardBroken())
	{
		const FString Reason = FString::Printf(TEXT("%s 被拒：破防硬直中"), *MoveTag.ToString());
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] %s"), *Reason);
		if (OutRejectReason) { *OutRejectReason = Reason; }
		return false;
	}

	// 1. 武器状态门禁：正在收刀时装备层否决本次起手
	if (OnMoveStarting.IsBound())
	{
		bool bReady = true;
		OnMoveStarting.Broadcast(MoveTag, bReady);
		if (!bReady)
		{
			++WeaponDeniedCount;
			const FString Reason = FString::Printf(TEXT("%s 被武器否决：未持剑或正在收刀"), *MoveTag.ToString());
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] %s"), *Reason);
			if (OutRejectReason) { *OutRejectReason = Reason; }
			return false;
		}
	}

	// 2. 资源（气）门禁：只读查询，不扣费；扣费发生在蒙太奇真正播起之后
	if (OutRow->QiCost > 0.f || !OutRow->QiEffectOverride.IsNull())
	{
		UFeelQiComponent* QiComponent = GetOwner() ? GetOwner()->FindComponentByClass<UFeelQiComponent>() : nullptr;
		if (!QiComponent)
		{
			const FString Reason = FString::Printf(TEXT("%s 配了气消耗但角色没有 UFeelQiComponent"), *MoveTag.ToString());
			UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] %s，拒绝起手"), *Reason);
			if (OutRejectReason) { *OutRejectReason = Reason; }
			return false;
		}
		if (!QiComponent->CanAffordConfigured(OutRow->QiEffectOverride, OutRow->QiCost))
		{
			const float EffectiveCost = QiComponent->ResolveConfiguredCost(OutRow->QiEffectOverride, OutRow->QiCost);
			const FString Reason = FString::Printf(TEXT("%s 气不足：需要 %.0f（消耗 %.0f + 保留 %.0f），当前 %.0f"),
				*MoveTag.ToString(), EffectiveCost + QiComponent->ReserveFloor, EffectiveCost, QiComponent->ReserveFloor, QiComponent->GetQi());
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] %s，拒绝起手"), *Reason);
			if (OutRejectReason) { *OutRejectReason = Reason; }
			return false;
		}
	}

	return true;
}

bool UFeelCombatComponent::ExecuteMove(const FGameplayTag& MoveTag, const FFeelInputIntent& Intent, FString* OutRejectReason)
{
	// 原子门禁前置：任何只读门禁失败时绝不触碰运行中的 GA_FeelAttack 或正在播放的招式
	const FCombatMoveRow* Row = nullptr;
	if (!CheckMoveReadOnlyGates(MoveTag, Row, OutRejectReason))
	{
		return false;
	}

	// 阶段 G：若 ASC 已授予 GA_FeelAttack，经薄壳 GA 激活以获取真实 FPredictionKey 并同步至服务端
	if (UAbilitySystemComponent* ASC = ResolveOwnerAbilitySystem())
	{
		TArray<FGameplayAbilitySpec*> MatchingSpecs;
		ASC->GetActivatableGameplayAbilitySpecsByAllMatchingTags(
			FGameplayTagContainer(TAG_FEEL_ABILITY_ATTACK), MatchingSpecs, /*bOnlyAbilitiesThatSatisfyTagRequirements=*/false);

		if (MatchingSpecs.Num() > 0)
		{
			PendingAbilityAttack = FPendingAbilityAttackRequest();
			PendingAbilityAttack.bPending = true;
			PendingAbilityAttack.MoveTag = MoveTag;
			PendingAbilityAttack.Intent = Intent;

			// 标记连段重入，防止 bRetriggerInstancedAbility 结束旧实例时误中止正在过渡的蒙太奇
			const bool bWasActiveMove = bMoveActive;
			bRetriggeringAttackAbility = bWasActiveMove;
			const bool bActivated = ASC->TryActivateAbilitiesByTag(
				FGameplayTagContainer(TAG_FEEL_ABILITY_ATTACK), /*bAllowRemoteActivation=*/true);
			bRetriggeringAttackAbility = false;
			PendingAbilityAttack.bPending = false;

			if (!bActivated || !PendingAbilityAttack.bExecuted)
			{
				if (OutRejectReason)
				{
					*OutRejectReason = !PendingAbilityAttack.RejectReason.IsEmpty()
						? PendingAbilityAttack.RejectReason
						: (IsGuardBroken() ? TEXT("破防硬直中，GAS 拒绝激活攻击") : TEXT("GA_FeelAttack 激活被 GAS 标签拦截"));
				}
				return false;
			}
			return true;
		}
	}

	// 无 ASC / 未授予薄壳 GA 的非 GAS 测试载体：直接走内核
	return ExecuteMoveInternal(MoveTag, Intent, FPredictionKey(), OutRejectReason, /*bSkipReadOnlyGates=*/true);
}

bool UFeelCombatComponent::ExecuteMoveInternal(const FGameplayTag& MoveTag, const FFeelInputIntent& Intent,
	FPredictionKey PredictionKey, FString* OutRejectReason, bool bSkipReadOnlyGates)
{
	const FCombatMoveRow* Row = nullptr;
	if (bSkipReadOnlyGates)
	{
		Row = UGameHelperStatics::GetCombatMove(this, MoveTag);
		if (!Row)
		{
			if (OutRejectReason) { *OutRejectReason = FString::Printf(TEXT("表里找不到招式 %s"), *MoveTag.ToString()); }
			return false;
		}
	}
	else
	{
		if (!CheckMoveReadOnlyGates(MoveTag, Row, OutRejectReason))
		{
			return false;
		}
	}

	// =========================================================================
	// 第二阶段：全部门禁通过，开始安全切换逻辑状态与蒙太奇
	// =========================================================================
	++MoveSessionId;

	UAnimInstance* AnimInstance = nullptr;
	if (const ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (USkeletalMeshComponent* Mesh = Character->GetMesh())
		{
			AnimInstance = Mesh->GetAnimInstance();
		}
	}

	// 连段判定：上一招的蒙太奇还在播 = 接在别人后面，不是从 idle 起手
	const bool bChaining = CurrentMontage.IsValid() && AnimInstance
		&& AnimInstance->Montage_IsPlaying(CurrentMontage.Get());

	if (bChaining && AnimInstance)
	{
		// 显式收掉上一段：否则 Montage_Play 会用新招的 BlendIn 去淡出旧招，两段淡入淡出叠成「糊」
		AnimInstance->Montage_StopWithBlendOut(
			FAlphaBlendArgs(CVarChainBlendOut.GetValueOnGameThread()), CurrentMontage.Get());
	}

	// ---- 逻辑状态切换 ----
	ActiveMove = Row;
	ActiveMoveTag = MoveTag;

	// 时间轴：优先读通知；没有分段的老招退回表数据。
	{
		const UAnimMontage* TimingMontage = Row->Montage.LoadSynchronous();
		if (!TimingMontage || !Feel::BuildMoveTiming(TimingMontage, Row->FrameRate, ActiveTiming))
		{
			Feel::MakeTimingFromRow(*Row, ActiveTiming);
			UE_LOG(LogFeel, Warning,
				TEXT("[FeelCombat] %s 没有 Feel 分段通知，退回表里的帧数据（前摇 %d / 判定 %d / 后摇 %d）"),
				*MoveTag.ToString(), ActiveTiming.StartupFrames, ActiveTiming.ActiveFrames, ActiveTiming.RecoveryFrames);
		}
	}

	bMoveActive = true;
	CurrentFrame = 0;
	FrameAccumulator = 0.0;
	{
		const UEXInputSubsystem* InputSub = ResolveInputSubsystem();
		const uint64 TraceWatermark = InputSub ? InputSub->GetTrace().GetSeqWatermark() : 0;
		MoveStartInputSeq = FMath::Max(Intent.Seq, TraceWatermark);
	}


	// 朝向契约（3C 闭环）：
	//   · 锁定中优先朝向 UFeelFocusComponent::GetAimDirection（避免软锁微偏相机时打偏）；
	//   · 未锁定时以本段进入 Startup 那一刻的相机 yaw 释放，段内由蓝图守卫 IsRotationLocked() 冻结转向；
	//   · 连段第 2 段起同样重取：玩家在连段窗口里切换锁定目标或转动相机，下一段即朝新基准。
	{
		if (APawn* OwnerPawn = Cast<APawn>(GetOwner()))
		{
			float TargetYaw = OwnerPawn->GetController()
				? OwnerPawn->GetController()->GetControlRotation().Yaw
				: OwnerPawn->GetActorRotation().Yaw;
			const TCHAR* AimSource = TEXT("相机");

			if (const UFeelFocusComponent* Focus = OwnerPawn->FindComponentByClass<UFeelFocusComponent>())
			{
				FVector FocusAimDir = FVector::ZeroVector;
				if (Focus->GetAimDirection(FocusAimDir))
				{
					TargetYaw = FocusAimDir.Rotation().Yaw;
					AimSource = TEXT("锁定目标");
				}
			}

			LockedYaw = TargetYaw;
			ChainAimDir = FRotator(0.f, TargetYaw, 0.f).Vector();
			ChainAimDir.Z = 0.f;
			ChainAimDir.Normalize();
			bChainAimValid = true;

			// 同帧把角色朝向摆到基准上，避免第 0 帧还朝旧方向
			OwnerPawn->SetActorRotation(FRotator(0.f, TargetYaw, 0.f));

			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 朝向锁定 %s：%s yaw %.0f°（本段起手同帧定基准，段内冻结）"),
				*MoveTag.ToString(), AimSource, TargetYaw);
		}
	}

	// 每段都已在上面按本段起手的相机 yaw 解析完毕，所以这里恒置 false：
	// 绝不能让下一 tick 的 UpdateMovementPolicy 再用「输入方向」覆盖掉相机基准。
	bSegmentAimPending = false;

	OnMoveStarted.Broadcast(MoveTag);

	bHitstopFired = false;
	EndActiveHitWindow();
	LastWindowState = Feel::WindowEvaluator::Evaluate(ActiveTiming, 0);
	UpdateStateFromWindows(LastWindowState);
	ExpireAllPendingEdges(TEXT("出招"));
	++ExecutedCount;

	if (UFeelProbeComponent* Probe = GetOwner()->FindComponentByClass<UFeelProbeComponent>())
	{
		Probe->RecordEvent(EFeelEvent::LogicStarted);
	}

	// A1：输入帧 → 逻辑生效帧。同帧执行时恒为 0
	const int32 InputToLogicFrames = Intent.IsValid()
		? (static_cast<int32>(GFrameCounter) - Intent.Frame)
		: INDEX_NONE;
	LastInputToLogicFrames = InputToLogicFrames;
	{
		FFeelCsvRow& StartRow = AddCsvRow(0, TEXT("Start"), 0.f);
		StartRow.InputToLogicFrames = InputToLogicFrames;
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 出招 %s：总 %d 帧，第 0 帧 = %s（A1=%d 帧，%s）"),
		*MoveTag.ToString(), ActiveTiming.GetTotalFrames(), *DescribeState(LastWindowState),
		InputToLogicFrames, bChaining ? TEXT("连段") : TEXT("起手"));

	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogEvent(TEXT("move"), FString::Printf(TEXT("start %s"), *MoveTag.ToString()));
	}

	// ---- 表现层：帧数据是唯一真值源，Montage 只负责"看得见" ----
	if (UAnimMontage* Montage = ActiveMove->Montage.LoadSynchronous())
	{

		if (AnimInstance)
		{
			const float BlendInSeconds = bChaining
				? CVarChainBlendIn.GetValueOnGameThread()
				: CVarAttackBlendIn.GetValueOnGameThread();

			// 混合出：资产里写死 0.08s，这里在播放前覆盖成可调值（只改内存对象，不落盘）
			const float BlendOutSeconds = CVarAttackBlendOut.GetValueOnGameThread();
			Montage->BlendOut.SetBlendTime(BlendOutSeconds);
			Montage->BlendOut.SetBlendOption(EAlphaBlendOption::HermiteCubic);

			// 收招统一走惯性化：ABP 的 Slot 下游已接 AnimGraphNode_Inertialization_0，
			// 但 montage 资产的 BlendModeOut 是只读属性（MCP/Python 都写不进去），
			// 所以在播放前按内存改写——与上面 BlendOut 同样的做法，不改资产。
			Montage->BlendModeOut = EMontageBlendMode::Inertialization;

			FMontageBlendSettings BlendSettings;
			BlendSettings.Blend.BlendTime = BlendInSeconds;
			BlendSettings.Blend.BlendOption = EAlphaBlendOption::HermiteCubic;
			BlendSettings.BlendMode = EMontageBlendMode::Standard;

			if (bInStance)
			{
				ExitStance(0.12f, TEXT("出招"));
			}

			// bStopAllMontages=false：我们自己显式收上一段（见上面的 Montage_StopWithBlendOut）。
			// 交给引擎内部停会在"停完最后一个 montage"时把 AnimInstance 置为 uninitialized，
			// 于是同一帧的 Play 直接早退返回 0 —— 表现为"动画蓝图拒播"，实际上是被自己的停打断了。
			const float Played = AnimInstance->Montage_PlayWithBlendSettings(
				Montage, BlendSettings, 1.f, EMontagePlayReturnType::Duration,
				/*InTimeToStartMontageAt=*/0.f, /*bStopAllMontages=*/false);

			if (Played > 0.f)
			{
				CurrentMontage = Montage;

				// 蒙太奇真的播起来了才扣费（携带 GA 的 FPredictionKey，联机自动支持预测与回滚）
				if (Row->QiCost > 0.f || !Row->QiEffectOverride.IsNull())
				{
					if (UFeelQiComponent* QiComponent = GetOwner() ? GetOwner()->FindComponentByClass<UFeelQiComponent>() : nullptr)
					{
						FString SpendReason;
						if (!QiComponent->SpendConfigured(Row->QiEffectOverride, Row->QiCost, GetOwner(), SpendReason, PredictionKey))
						{
							UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] %s 扣气失败：%s"), *MoveTag.ToString(), *SpendReason);
						}
					}
				}
				UE_LOG(LogFeel, Display, TEXT("[FeelTrans] 过渡契约：入 %.3fs（%s）／出 %.3fs"),
					BlendInSeconds, bChaining ? TEXT("连段") : TEXT("起手"), BlendOutSeconds);

				if (UFeelTransitionProbe* TransProbe = GetOwner()->FindComponentByClass<UFeelTransitionProbe>())
				{
					TransProbe->MarkEvent(bChaining ? TEXT("chain_start") : TEXT("attack_start"));
				}
			}
			else
			{
				UE_LOG(LogFeel, Warning,
					TEXT("[FeelCombat] 动画蓝图 %s 拒播 %s（骨架=%s/%s，Montage 长度=%.3fs，槽轨道=%d）：检查 Slot 节点 / 槽位名"),
					*GetNameSafe(AnimInstance), *Montage->GetPathName(),
					Montage->GetSkeleton() ? *Montage->GetSkeleton()->GetName() : TEXT("空"),
					AnimInstance->CurrentSkeleton ? *AnimInstance->CurrentSkeleton->GetName() : TEXT("空"),
					Montage->GetPlayLength(), Montage->SlotAnimTracks.Num());
			}
		}
		else if (APawn* Pawn = Cast<APawn>(GetOwner()))
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] Pawn %s 不是 ACharacter，无法直接播放 Montage"),
				*GetNameSafe(Pawn));
		}
	}

	return true;
}


void UFeelCombatComponent::TryDodge(const FFeelInputIntent& Intent)
{
	// 打断分级：闪避是强打断，除判定帧外都能取消（前摇/连段/后摇），权限按招开关。
	// 想恢复"只有后摇能取消"，把该招的 DodgeCancel 设成 AfterActive。
	if (bMoveActive)
	{
		// 取消权限走统一判据（与蓝图跳跃门控同一个函数，避免两套条件漂移）
		FString RejectWhy;
		const bool bCancelAllowed = CanInterrupt(EFeelInterruptKind::Dodge, RejectWhy);

		if (!bCancelAllowed)
		{
			// 闪避不进 AttackPressCount，所以也不进 RejectedIntentCount（守恒式两边同口径）
			ReportOutcome(Intent, EEXInputOutcome::Rejected);
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 闪避被拒：招式进行中（帧 %d，%s）"),
				CurrentFrame, *RejectWhy);
			return;
		}

		// 取消成功：先把仍在播的攻击收干净，否则闪避位移会和攻击姿势叠在一起
		if (const ACharacter* ActiveCharacter = Cast<ACharacter>(GetOwner()))
		{
			USkeletalMeshComponent* Mesh = ActiveCharacter->GetMesh();
			UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
			if (Anim && CurrentMontage.IsValid())
			{
				Anim->Montage_StopWithBlendOut(
					FAlphaBlendArgs(CVarChainBlendOut.GetValueOnGameThread()), CurrentMontage.Get());
			}
		}

		++CancelCount;
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 闪避取消：第 %d 帧（%s）"),
			CurrentFrame, *DescribeState(Feel::WindowEvaluator::Evaluate(ActiveTiming, CurrentFrame)));

		// 招式收尾：回到连段入口，未兑现的缓冲按过期记账，速度立刻归还
		bMoveActive = false;
		CombatState = EFeelCombatState::Idle;
		CurrentMontage = nullptr;
		if (ComboEntryTag.IsValid())
		{
			ActiveMoveTag = ComboEntryTag;
			if (const FCombatMoveRow* EntryRow = UGameHelperStatics::GetCombatMove(this, ActiveMoveTag))
			{
				ActiveMove = EntryRow;
			}
		}
		ExpireAllPendingEdges(TEXT("闪避取消"));
		RestoreMovementPolicy();
	}
	if (bDodging)
	{
		ReportOutcome(Intent, EEXInputOutcome::Rejected);
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 闪避被拒：上一次闪避还没结束"));
		return;
	}

	ACharacter* Character = Cast<ACharacter>(GetOwner());
	if (!Character)
	{
		return;
	}

	// 方向：优先输入方向，没有输入就走角色正面
	FVector Dir = Intent.MoveIntent;
	Dir.Z = 0.f;
	if (Dir.IsNearlyZero())
	{
		Dir = Character->GetActorForwardVector();
		Dir.Z = 0.f;
	}
	Dir.Normalize();

	// 先给位移：即使没有 montage，闪避也要有可感知的效果
	Character->LaunchCharacter(Dir * DodgeSpeed, /*bXYOverride=*/true, /*bZOverride=*/false);

	bDodging = true;
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_DODGING, true);
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_IFRAME, true);
	if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Character->GetCharacterMovement()))
	{
		FEXMovementPolicy DodgePolicy;
		DodgePolicy.RotationPolicy = EEXRotationPolicy::Locked;
		DodgePolicy.MaxSpeedScale = 1.f;
		DodgePolicy.bAllowMoveInput = false;
		ExCMC->PushMovementPolicy(TEXT("FeelDodge"), DodgePolicy, 80);
	}
	ReportOutcome(Intent, EEXInputOutcome::Executed);
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 闪避开始：方向 %s，%.0f cm/s，%.3fs（montage=%s）"),
		*Dir.ToCompactString(), DodgeSpeed, DodgeDuration,
		DodgeMontagePath.IsEmpty() ? TEXT("无") : *DodgeMontagePath);

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(
			DodgeTimerHandle, this, &UFeelCombatComponent::FinishDodge, DodgeDuration, false);
	}

	// montage 可选：重定向姿势修好之前留空，避免"散成一团"
	if (DodgeMontagePath.IsEmpty())
	{
		return;
	}

	if (!DodgeMontage)
	{
		DodgeMontage = LoadObject<UAnimMontage>(nullptr, *DodgeMontagePath);
	}
	if (!DodgeMontage)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] 闪避 Montage 加载失败：%s"), *DodgeMontagePath);
		return;
	}

	UAnimInstance* AnimInstance = nullptr;
	if (USkeletalMeshComponent* Mesh = Character->GetMesh())
	{
		AnimInstance = Mesh->GetAnimInstance();
	}
	if (!AnimInstance)
	{
		return;
	}

	// 只改内存对象的混合参数，不落盘
	DodgeMontage->BlendOut.SetBlendTime(DodgeBlendOut);
	DodgeMontage->BlendOut.SetBlendOption(EAlphaBlendOption::HermiteCubic);

	FMontageBlendSettings BlendSettings;
	BlendSettings.Blend.BlendTime = DodgeBlendIn;
	BlendSettings.Blend.BlendOption = EAlphaBlendOption::HermiteCubic;
	BlendSettings.BlendMode = EMontageBlendMode::Standard;

	const float Played = AnimInstance->Montage_PlayWithBlendSettings(
		DodgeMontage, BlendSettings, 1.f, EMontagePlayReturnType::Duration,
		/*InTimeToStartMontageAt=*/0.f, /*bStopAllMontages=*/false);

	if (Played <= 0.f)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelCombat] 动画蓝图拒播闪避 %s（骨架=%s/%s，长度=%.3fs，槽轨道=%d）"),
			*DodgeMontage->GetPathName(),
			DodgeMontage->GetSkeleton() ? *DodgeMontage->GetSkeleton()->GetName() : TEXT("空"),
			AnimInstance->CurrentSkeleton ? *AnimInstance->CurrentSkeleton->GetName() : TEXT("空"),
			DodgeMontage->GetPlayLength(), DodgeMontage->SlotAnimTracks.Num());
		return;
	}

	CurrentMontage = DodgeMontage;
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 闪避 montage：%s（%.3fs，入 %.3fs／出 %.3fs）"),
		*DodgeMontage->GetName(), Played, DodgeBlendIn, DodgeBlendOut);
}

void UFeelCombatComponent::FinishDodge()
{
	bDodging = false;
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_DODGING, false);
	SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_IFRAME, false);
	if (ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Character->GetCharacterMovement()))
		{
			ExCMC->PopMovementPolicy(TEXT("FeelDodge"));
		}
	}
}

void UFeelCombatComponent::LogWindowTransition(const FCombatWindowState& NewState, int32 Frame)
{
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 帧 %d → %s"), Frame, *DescribeState(NewState));

	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogFrame(Frame, DescribeState(NewState));
	}

	if (NewState.bActive && !LastWindowState.bActive)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 进入判定帧（帧 %d）"), Frame);
	}
	if (NewState.bRecovery && !LastWindowState.bRecovery)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 进入后摇（帧 %d）"), Frame);
	}
}

void UFeelCombatComponent::AdvanceMove(float DeltaTime)
{
	if (!bMoveActive || !ActiveMove)
	{
		return;
	}

	// 帧率防跳段钳制：单帧 DeltaTime 上限 100ms，避免卡顿/GC 尖峰一帧跨过整个 Active/Cancel 窗口
	const float ClampedDeltaTime = FMath::Clamp(DeltaTime, 0.f, 0.1f);
	const float FrameRate = FMath::Max(1.f, static_cast<float>(ActiveMove->FrameRate));
	FrameAccumulator += ClampedDeltaTime * FrameRate;

	while (FrameAccumulator >= 1.0)
	{
		FrameAccumulator -= 1.0;
		++CurrentFrame;

		if (CurrentFrame >= ActiveTiming.GetTotalFrames())
		{
			EndActiveHitWindow();
			SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_IFRAME, false);
			bMoveActive = false;
			AddCsvRow(CurrentFrame, TEXT("MoveEnd"), DeltaTime * 1000.f);
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 招式结束（%d 帧）"), ActiveTiming.GetTotalFrames());

			// 连段入口复位：站桩再按回到第一段，而不是停在最后一段上
			if (ComboEntryTag.IsValid())
			{
				ActiveMoveTag = ComboEntryTag;
				if (const FCombatMoveRow* EntryRow = UGameHelperStatics::GetCombatMove(this, ActiveMoveTag))
				{
					ActiveMove = EntryRow;
				}
			}
			CombatState = EFeelCombatState::Idle;

			// 招式结束兑现点（D1 取 B）：成功起下一招就不回站架
			const bool bChained = RedeemAtMoveEnd();


			if (!bChained)
			{
				EnterStance();
			}

			if (UFeelProbeComponent* Probe = GetOwner()->FindComponentByClass<UFeelProbeComponent>())
			{
				Probe->RecordEvent(EFeelEvent::MoveEnded);
			}
			if (UFeelTransitionProbe* TransProbe = GetOwner()->FindComponentByClass<UFeelTransitionProbe>())
			{
				TransProbe->MarkEvent(TEXT("move_end"));
			}
			return;
		}

		// 时钟诊断：逻辑帧按 DeltaTime 累加、montage 按播放位置推进，理论上同速（顿帧时两者一起冻结）。
		// 实测偏差 ~9ms（约 0.3 帧，可接受）；一旦超过 1 帧，说明有人改了播放速率/URO/或 montage 被裁短。
		if ((CurrentFrame % 10) == 0 && CurrentMontage.IsValid())
		{
			if (const ACharacter* Character = Cast<ACharacter>(GetOwner()))
			{
				USkeletalMeshComponent* Mesh = Character->GetMesh();
				UAnimInstance* AnimInstance = Mesh ? Mesh->GetAnimInstance() : nullptr;
				if (AnimInstance)
				{
					const float MontagePos = AnimInstance->Montage_GetPosition(CurrentMontage.Get());
					const float LogicPos = CurrentFrame / FrameRate;
					const float DriftMs = (LogicPos - MontagePos) * 1000.f;
					if (FMath::Abs(DriftMs) > 33.f)
					{
						UE_LOG(LogFeel, Warning,
							TEXT("[FeelTrans] 时钟漂移 %.0f ms（逻辑第 %d 帧 = %.3fs，montage = %.3fs）"),
							DriftMs, CurrentFrame, LogicPos, MontagePos);
					}
				}
			}
		}

		const FCombatWindowState State = Feel::WindowEvaluator::Evaluate(ActiveTiming, CurrentFrame);
		UpdateStateFromWindows(State);

		// 逐帧落一行（TDD 附录 B：一行 = 一帧）
		AddCsvRow(CurrentFrame, DescribeState(State), DeltaTime * 1000.f);

		const bool bChanged =
			State.bStartup != LastWindowState.bStartup ||
			State.bActive != LastWindowState.bActive ||
			State.bRecovery != LastWindowState.bRecovery ||
			State.bIFrame != LastWindowState.bIFrame ||
			State.bCanCancel != LastWindowState.bCanCancel ||
			State.CancelWindowIndex != LastWindowState.CancelWindowIndex ||
			State.bComboInputOpen != LastWindowState.bComboInputOpen;

		const bool bWindowWasOpen = LastWindowState.bCanCancel || LastWindowState.bComboInputOpen;
		const bool bWindowNowOpen = State.bCanCancel || State.bComboInputOpen;
		const bool bWindowJustOpened = !bWindowWasOpen && bWindowNowOpen;

		if (bChanged)
		{
			LogWindowTransition(State, CurrentFrame);
			LastWindowState = State;
		}

		// 同步无敌帧状态标签至 ASC（Hurtbox 统一读 State.Combat.IFrame 规避受击）
		SyncCombatStateTag(TAG_FEEL_STATE_COMBAT_IFRAME, State.bIFrame || bDodging);

		// 判定窗生命周期：进入 Active 开启伤害盒，整个 Active 期间每帧扫掠（单招去重、防高速穿模），离开即关闭
		if (State.bActive)
		{
			if (!bHitWindowOpen)
			{
				BeginActiveHitWindow();
			}
			SampleActiveHitWindow();
		}
		else if (bHitWindowOpen)
		{
			EndActiveHitWindow();
		}

		// 顿帧触发：到解析出的触发帧就冻结（默认 = 判定帧起点，可在面板上拖动指针改）
		const int32 HitstopFrame = GetResolvedHitstopFrame();
		if (!bHitstopFired && HitstopFrame >= 0 && CurrentFrame >= HitstopFrame)
		{
			bHitstopFired = true;
			if (UFeelTuningSubsystem* TuningSystem = UFeelTuningSubsystem::Get(this))
			{
				const FFeelTuning& Tuning = TuningSystem->GetTuning();
				if (Tuning.bEnableHitstop && Tuning.bAutoHitstopOnActive)
				{
					BeginHitstop(ResolveHitstopFrames());
					{
						auto& HitstopRow = AddCsvRow(CurrentFrame, TEXT("Hitstop"), DeltaTime * 1000.f);
						HitstopRow.HitstopFrames = HitstopPlannedFrames;
					}
					return;
				}
			}
		}

		// 兑现点：优先兑现顿帧攒下的 PendingEdges；若为空且窗口刚刚开启，回查 FEXInputTrace 轻量预输入
		if (PendingEdges.Num() > 0 && bWindowNowOpen)
		{
			Redeem(State);
		}
		else if (bWindowJustOpened)
		{
			RedeemFromTracePreInput(State);
		}

		// 验收脚本：在指定逻辑帧注入按下（正常游戏不会排队任何脚本）
		FireScriptedPressesForFrame(CurrentFrame);

		// 验收脚本：到帧强制顿帧（不依赖命中判定），与真实顿帧走同一条 BeginHitstop
		if (FireA4ForcedHitstop(CurrentFrame))
		{
			return;
		}
	}
}

void UFeelCombatComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	// 站架只在"没出招 + 没移动"时保持；一旦移动立刻交回 GASP 的 Motion Matching
	if (bInStance && !bMoveActive)
	{
		const float Speed = GetOwner() ? GetOwner()->GetVelocity().Size2D() : 0.f;
		// 跳跃/离地也必须交回 locomotion，否则站架 montage 会把跳跃动画整个盖住（实测"跳跃没了"）
		const ACharacter* Character = Cast<ACharacter>(GetOwner());
		const bool bAirborne = Character && Character->GetCharacterMovement()
			&& !Character->GetCharacterMovement()->IsMovingOnGround();
		if (Speed > 30.f || bAirborne)
		{
			ExitStance(0.25f, bAirborne ? TEXT("离地") : TEXT("移动"));
		}
	}

	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// 位移诊断：每帧量 actor 的实际位移，用来判定"移动"到底来自哪里。
	// 只看 Velocity 会被清零后的采样骗到（之前就吃过这个亏）。
	if (bMoveActive && GetOwner())
	{
		const FVector Now = GetOwner()->GetActorLocation();
		if (bHasLastTickLocation)
		{
			const float MovedCm = FVector::Dist2D(Now, LastTickLocation);
			MoveAccumMoved += MovedCm;
			MoveMaxTickMoved = FMath::Max(MoveMaxTickMoved, MovedCm);
		}
		LastTickLocation = Now;
		bHasLastTickLocation = true;
	}
	else
	{
		bHasLastTickLocation = false;
		if (MoveAccumMoved > 0.f || MoveMaxTickMoved > 0.f)
		{
			UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 位移汇总：本次招式累计 %.2f cm，单帧最大 %.3f cm"),
				MoveAccumMoved, MoveMaxTickMoved);
		}
		MoveAccumMoved = 0.f;
		MoveMaxTickMoved = 0.f;
	}

	// 本组件的 tick 必须晚于 PlayerController：输入是在 PC 的 tick 里处理的，
	// 先消费再处理等于消费了上一帧的输入（会漏一帧）。控制器可能晚于 BeginPlay 才 Possess，故每帧补一次。
	if (!bOrderedAfterController)
	{
		if (const APawn* OwnerPawn = Cast<APawn>(GetOwner()))
		{
			if (APlayerController* PC = Cast<APlayerController>(OwnerPawn->GetController()))
			{
				PrimaryComponentTick.AddPrerequisite(PC, PC->PrimaryActorTick);
				bOrderedAfterController = true;
			}
		}
	}


	// 位移锁：必须在 CMC 消费输入之前清掉（依赖上面的 tick 排序）
	ApplyMovementInputLock();

	// 移动取消：后摇阶段被移动输入打断（按住即取消），必须在刷新移动约束之前
	TryMoveCancel();

	// 移动约束：按当前窗口位刷新（阶段 A）
	UpdateMovementPolicy();

	// 顿帧中：帧不推进、动画冻结，但输入仍然进缓冲（不丢招）
	if (IsInHitstop())
	{
		HitstopTimeRemaining -= DeltaTime;
		if (HitstopTimeRemaining <= 0.f)
		{
			EndHitstop();
		}
		return;
	}

	// 缓冲有寿命：过期要计数（见 ExpireEdge）
	PurgeExpiredEdges();

	if (bMoveActive)
	{
		AdvanceMove(DeltaTime);
	}
	else
	{
		CombatState = EFeelCombatState::Idle;
	}

}

UFeelHitboxComponent* UFeelCombatComponent::ResolveHitbox() const
{
	return GetOwner() ? GetOwner()->FindComponentByClass<UFeelHitboxComponent>() : nullptr;
}

void UFeelCombatComponent::BeginActiveHitWindow()
{
	UFeelHitboxComponent* Hitbox = ResolveHitbox();
	if (!Hitbox || !ActiveMove)
	{
		return;
	}

	FFeelHitboxSweepSpec Spec;
	Spec.MoveTag = ActiveMoveTag;
	Spec.Damage = ActiveMove->Damage;
	Spec.GuardQiDamage = ActiveMove->GuardQiDamage;
	Spec.QiGainOnHit = ActiveMove->QiGainOnHit;
	Spec.VictimHitstopFrames = ActiveMove->GetResolvedVictimHitstopFrames();
	Spec.MaxTargets = 0; // 横斩允许命中多个目标，单招去重由 UFeelHitboxComponent 保证
	Spec.AttackerTeam = EFeelCombatTeam::Player;
	if (!ActiveMove->SweepData.IsNull())
	{
		Spec.BakedSweepData = ActiveMove->SweepData.LoadSynchronous();
	}

	if (const UFeelDamageableComponent* OwnerDmg = GetOwner() ? GetOwner()->FindComponentByClass<UFeelDamageableComponent>() : nullptr)
	{
		Spec.AttackerTeam = OwnerDmg->Team;
	}

	Hitbox->BeginHitWindow(Spec);
	bHitWindowOpen = true;
}

void UFeelCombatComponent::SampleActiveHitWindow()
{
	if (!bHitWindowOpen)
	{
		return;
	}
	if (UFeelHitboxComponent* Hitbox = ResolveHitbox())
	{
		Hitbox->SampleHitWindow(CurrentFrame);
	}
}

void UFeelCombatComponent::EndActiveHitWindow()
{
	if (!bHitWindowOpen)
	{
		return;
	}
	if (UFeelHitboxComponent* Hitbox = ResolveHitbox())
	{
		Hitbox->EndHitWindow();
	}
	bHitWindowOpen = false;
}

void UFeelCombatComponent::HandleHitboxConfirmed(const FFeelHitReport& Report)
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 命中 %s（帧 %d，招式 %s，结果=%s，伤害=%.1f）"),
		*GetNameSafe(Report.Victim.Get()), Report.MoveFrame, *Report.MoveTag.ToString(),
		*UEnum::GetValueAsString(Report.Outcome), Report.Damage);

	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogEvent(TEXT("hitconfirm"), FString::Printf(TEXT("%s @frame %d outcome=%d"),
			*GetNameSafe(Report.Victim.Get()), Report.MoveFrame, static_cast<int32>(Report.Outcome)));
	}

	// 阶段 G（气架构 §5.3）：服务端确认命中后回复攻击方气值（拒绝客户端自报命中；被精防弹反时不回气）
	if (Report.Outcome == EFeelHitOutcome::Hit || Report.Outcome == EFeelHitOutcome::GuardBroken)
	{
		if (Report.QiGainOnHit > 0.f && Owner->HasAuthority())
		{
			if (UFeelQiComponent* QiComp = Owner->FindComponentByClass<UFeelQiComponent>())
			{
				QiComp->Gain(Report.QiGainOnHit, Owner);
			}
		}
	}
	else if (Report.Outcome == EFeelHitOutcome::Parried)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] %s 攻击被 %s 精防弹反（不回气）"),
			*GetNameSafe(Owner), *GetNameSafe(Report.Victim.Get()));
	}
}

int32 UFeelCombatComponent::GetResolvedHitstopFrame() const{
	if (!ActiveMove)
	{
		return -1;
	}

	const int32 MaxFrame = FMath::Max(0, ActiveTiming.GetTotalFrames() - 1);

	if (UFeelTuningSubsystem* TuningSystem = UFeelTuningSubsystem::Get(this))
	{
		const int32 Override = TuningSystem->GetTuning().HitstopFrameOverride;
		if (Override >= 0)
		{
			return FMath::Clamp(Override, 0, MaxFrame);
		}
	}

	return ActiveTiming.GetResolvedHitstopFrame(ActiveMove->HitstopFrame);
}

int32 UFeelCombatComponent::ResolveHitstopFrames() const
{
	// 优先级：运行时覆盖（>=0） > 招式数据（帧） > 迁移兜底（毫秒换算）
	if (const UFeelTuningSubsystem* TuningSystem = UFeelTuningSubsystem::Get(this))
	{
		const int32 Override = TuningSystem->GetTuning().HitstopFramesOverride;
		if (Override >= 0)
		{
			return Override;
		}
	}
	return ActiveMove ? ActiveMove->GetResolvedHitstopFrames() : 0;
}

void UFeelCombatComponent::BeginHitstop(int32 Frames){
	if (Frames <= 0 || IsInHitstop())
	{
		return;
	}

	// 帧是唯一真值：接口收整数帧，秒只在这里派生
	HitstopPlannedFrames = Frames;
	LastHitstopFrames = Frames;
	HitstopPlannedSeconds = Feel::Hitstop::FramesToSeconds(Frames);
	HitstopTimeRemaining = HitstopPlannedSeconds;

	// 表现冻结：只改本角色的动画播放速率
	if (ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (USkeletalMeshComponent* Mesh = Character->GetMesh())
		{
			Mesh->GlobalAnimRateScale = 0.f;
		}
	}

	if (UFeelProbeComponent* Probe = GetOwner()->FindComponentByClass<UFeelProbeComponent>())
	{
		Probe->RecordEvent(EFeelEvent::HitStopBegin);
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 顿帧开始：%d 帧 @60（%.1f ms）"),
		HitstopPlannedFrames, HitstopPlannedSeconds * 1000.f);

	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogEvent(TEXT("hitstop"), FString::Printf(TEXT("begin %d frames"), HitstopPlannedFrames));
		Recorder->LogMetric(TEXT("HitstopFrames"), static_cast<float>(HitstopPlannedFrames));
	}

	// 验收脚本：顿帧期间按下的注入（A4-5 / A4-8）
	FireScriptedPressesOnHitstop();
}

void UFeelCombatComponent::EndHitstop()
{
	const float ActualMs = HitstopPlannedSeconds * 1000.f;

	if (ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (USkeletalMeshComponent* Mesh = Character->GetMesh())
		{
			Mesh->GlobalAnimRateScale = 1.f;
		}
	}

	if (UFeelProbeComponent* Probe = GetOwner()->FindComponentByClass<UFeelProbeComponent>())
	{
		Probe->RecordEvent(EFeelEvent::HitStopEnd);
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 顿帧结束（量化 %d 帧 @60 = %.1f ms）"),
		HitstopPlannedFrames, ActualMs);

	HitstopTimeRemaining = 0.f;
	HitstopPlannedSeconds = 0.f;
	HitstopPlannedFrames = 0;

	// 顿帧期间攒下的边沿，在恢复的第一时间按窗口兑现
	Redeem(Feel::WindowEvaluator::Evaluate(ActiveTiming, CurrentFrame));
}

void UFeelCombatComponent::DumpMoveState() const
{
	// 守恒式（G4 / A4-10）：按下 = 执行 + 拒绝 + 过期 + 待兑现
	const int32 Lhs = AttackPressCount;
	const int32 Rhs = ExecutedCount + RejectedIntentCount + ExpiredIntentCount + PendingEdges.Num();
	UE_LOG(LogFeel, Display,
		TEXT("[FeelCombat] 守恒：攻击按下 %d = 执行 %d + 拒绝 %d + 过期 %d + 待兑现 %d（差 %d）｜缓冲 %d / 兑现 %d / 丢弃 %d / 取消 %d"),
		Lhs, ExecutedCount, RejectedIntentCount, ExpiredIntentCount, PendingEdges.Num(), Lhs - Rhs,
		BufferedCount, FulfilledCount, DiscardedCount, CancelCount);

	for (int32 Index = 0; Index < PendingEdges.Num(); ++Index)
	{
		const FFeelPendingEdge& Edge = PendingEdges[Index];
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 待兑现 #%d：%s（缓冲于第 %d 逻辑帧，年龄 %d）"),
			Index, *Edge.Intent.ActionId.ToString(), Edge.MoveFrame, CurrentFrame - Edge.MoveFrame);
	}

	if (!ActiveMove)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 没有载入招式"));
		return;
	}
	if (!bMoveActive)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 招式未激活（资产 %s）"), *ActiveMoveTag.ToString());
		return;
	}

	const FCombatWindowState State = Feel::WindowEvaluator::Evaluate(ActiveTiming, CurrentFrame);
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 第 %d/%d 帧 = %s"),
		CurrentFrame, ActiveTiming.GetTotalFrames(), *DescribeState(State));
}

// ===== A1/A3 判定数据：委托至 UFeelDebugHarnessComponent（保持接口向后兼容）=====

FFeelCsvRow& UFeelCombatComponent::AddCsvRow(int32 Frame, const FString& State, float FrameTimeMs)
{
	const FString MoveId = ActiveMoveTag.IsValid() ? ActiveMoveTag.ToString() : TEXT("None");
	if (UFeelDebugHarnessComponent* Harness = ResolveDebugHarness())
	{
		return Harness->AddCsvRow(Frame, MoveId, State, FrameTimeMs);
	}

	FallbackCsvRow = FFeelCsvRow();
	FallbackCsvRow.Frame = Frame;
	FallbackCsvRow.MoveId = MoveId;
	FallbackCsvRow.State = State;
	FallbackCsvRow.FrameTimeMs = FrameTimeMs;
	return FallbackCsvRow;
}

void UFeelCombatComponent::ResetCsv()
{
	if (UFeelDebugHarnessComponent* Harness = ResolveDebugHarness())
	{
		Harness->ResetCsv();
	}
}

int32 UFeelCombatComponent::GetCsvRowCount() const
{
	if (const UFeelDebugHarnessComponent* Harness = ResolveDebugHarness())
	{
		return Harness->GetCsvRowCount();
	}
	return 0;
}

FString UFeelCombatComponent::DumpCsv(const FString& RunId) const
{
	if (const UFeelDebugHarnessComponent* Harness = ResolveDebugHarness())
	{
		return Harness->DumpCsv(RunId);
	}
	UE_LOG(LogFeel, Warning, TEXT("[FeelCsv] %s 没有挂载 UFeelDebugHarnessComponent，无法导出 CSV"), *GetNameSafe(GetOwner()));
	return FString();
}


// ---------------------------------------------------------------------------
// 战斗站架（combat stance）
// ---------------------------------------------------------------------------
void UFeelCombatComponent::TryEnterStanceIfPlayer()
{
	if (++StanceRetryCount > 25)   // 25 × 0.2s = 5s
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(StanceTimerHandle);
		}
		return;
	}

	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (!OwnerPawn || !OwnerPawn->IsPlayerControlled())
	{
		return;   // 还没 Possess，或者根本不是玩家的 Pawn（AI 不站长架）
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(StanceTimerHandle);
	}

	if (StanceMontage)
	{
		EnterStance();
	}
}

void UFeelCombatComponent::EnterStance()
{
	if (!bCombatStance || bInStance || !StanceMontage)
	{
		return;
	}
	ACharacter* Character = GetOwner() ? Cast<ACharacter>(GetOwner()) : nullptr;
	UAnimInstance* Anim = Character && Character->GetMesh() ? Character->GetMesh()->GetAnimInstance() : nullptr;
	if (!Anim)
	{
		return;
	}

	Anim->Montage_Play(StanceMontage, 1.f, EMontagePlayReturnType::Duration, 0.f, /*bStopAllMontages=*/false);
	// 单 section 自指 = 原地循环，直到被攻击或移动打断
	Anim->Montage_SetNextSection(FName(TEXT("Default")), FName(TEXT("Default")), StanceMontage);
	bInStance = true;

	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 进入战斗站架（%s，循环，长度 %.3fs）"),
		*StanceMontage->GetName(), StanceMontage->GetPlayLength());

	// 站架是否真的驱动了姿势：0.5s 后打一次上肢世界朝向，用来和源动画对比
	if (UWorld* W = GetWorld())
	{
		FTimerHandle H;
		TWeakObjectPtr<UFeelCombatComponent> WeakThis(this);
		W->GetTimerManager().SetTimer(H, [WeakThis]()
		{
			UFeelCombatComponent* Self = WeakThis.Get();
			if (!Self) return;
			ACharacter* C = Cast<ACharacter>(Self->GetOwner());
			USkeletalMeshComponent* M = C ? C->GetMesh() : nullptr;
			if (!M) return;
			const FVector UpR = M->GetBoneQuaternion(TEXT("upperarm_r")).GetAxisX();
			const FVector UpL = M->GetBoneQuaternion(TEXT("upperarm_l")).GetAxisX();
			const FVector HandR = M->GetBoneLocation(TEXT("hand_r")) - M->GetBoneLocation(TEXT("upperarm_r"));
			UE_LOG(LogFeel, Display,
				TEXT("[StanceCheck] upperarm_r 指向 (%.2f,%.2f,%.2f)｜upperarm_l (%.2f,%.2f,%.2f)｜右上臂→手 长度 %.1fcm"),
				UpR.X, UpR.Y, UpR.Z, UpL.X, UpL.Y, UpL.Z, HandR.Size());
		}, 0.5f, false);
	}
}

void UFeelCombatComponent::ExitStance(float BlendOut, const TCHAR* Reason)
{
	if (!bInStance || !StanceMontage)
	{
		return;
	}
	ACharacter* Character = GetOwner() ? Cast<ACharacter>(GetOwner()) : nullptr;
	UAnimInstance* Anim = Character && Character->GetMesh() ? Character->GetMesh()->GetAnimInstance() : nullptr;
	if (Anim)
	{
		Anim->Montage_Stop(BlendOut, StanceMontage);
	}
	bInStance = false;
	UE_LOG(LogFeel, Display, TEXT("[FeelCombat] 退出战斗站架（%s，淡出 %.2fs）"), Reason, BlendOut);
}


// ---------------------------------------------------------------------------
// 调试相机（委托至 UFeelDebugHarnessComponent）
// ---------------------------------------------------------------------------
void UFeelCombatComponent::SpawnDebugCameraIfNeeded()
{
	if (UFeelDebugHarnessComponent* Harness = ResolveDebugHarness())
	{
		Harness->SpawnDebugCameraIfNeeded();
	}
}

void UFeelCombatComponent::UpdateDebugCamera()
{
	if (UFeelDebugHarnessComponent* Harness = ResolveDebugHarness())
	{
		Harness->UpdateDebugCamera();
	}
}
