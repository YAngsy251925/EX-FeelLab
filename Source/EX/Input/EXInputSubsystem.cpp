// EX 输入层 — 子系统实现
#include "Input/EXInputSubsystem.h"

#include "Input/EXPawnInputComponent.h"
#include "Input/EXInputConfig.h"
#include "Input/EXInputTags.h"

#include "EnhancedActionKeyMapping.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputMappingContext.h"

#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Widgets/Input/SVirtualJoystick.h"

DEFINE_LOG_CATEGORY(LogEXInput);

UEXInputSubsystem* UEXInputSubsystem::Get(const ULocalPlayer* LocalPlayer)
{
	return LocalPlayer ? LocalPlayer->GetSubsystem<UEXInputSubsystem>() : nullptr;
}

UEXInputSubsystem* UEXInputSubsystem::Get(const APlayerController* PC)
{
	if (!PC || !PC->IsLocalPlayerController())
	{
		return nullptr;
	}

	return Get(PC->GetLocalPlayer());
}

FEXInputModeHandle UEXInputSubsystem::PushInputMode(const FGameplayTag& ModeTag)
{
	FEXInputModeHandle Handle;
	if (!ModeTag.IsValid())
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] PushInputMode 收到空标签"));
		return Handle;
	}

	Handle.Id = NextHandleId++;
	Handle.ModeTag = ModeTag;
	ModeHandleTags.Add(Handle.Id, ModeTag);

	int32& Count = ModeOwners.FindOrAdd(ModeTag);
	++Count;

	// PlayerInput 为空（PIE 拆解阶段）时不要碰引擎的输入模式接口，否则会打 "Null player input" 错误
	if (Count == 1 && BoundEnhancedInput.IsValid() && BoundPlayerInput.IsValid())
	{
		BoundEnhancedInput->AddTagToInputMode(ModeTag);
	}

	SyncGameplayTag();
	UE_LOG(LogEXInput, Display, TEXT("[EXInput] 压入输入模式 %s（句柄 %llu，持有者 %d）"), *ModeTag.ToString(), Handle.Id, Count);
	return Handle;
}

void UEXInputSubsystem::PopInputMode(FEXInputModeHandle Handle)
{
	if (!Handle.IsValid())
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] PopInputMode 收到无效句柄"));
		return;
	}

	// 句柄防重复释放：只有登记表里还活着的句柄才允许扣减计数，防止误伤同标签的其他持有者
	FGameplayTag RegisteredTag;
	if (!ModeHandleTags.RemoveAndCopyValue(Handle.Id, RegisteredTag))
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] PopInputMode 忽略已释放或未知的句柄 %llu（%s）"),
			Handle.Id, *Handle.ModeTag.ToString());
		return;
	}

	const FGameplayTag EffectiveTag = RegisteredTag.IsValid() ? RegisteredTag : Handle.ModeTag;
	int32* Count = ModeOwners.Find(EffectiveTag);
	if (!Count || *Count <= 0)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] PopInputMode 句柄 %llu（%s）没有对应的持有者"), Handle.Id, *EffectiveTag.ToString());
		return;
	}

	--(*Count);

	if (*Count <= 0)
	{
		ModeOwners.Remove(EffectiveTag);
		if (BoundEnhancedInput.IsValid() && BoundPlayerInput.IsValid())
		{
			BoundEnhancedInput->RemoveTagFromInputMode(EffectiveTag);
		}
	}

	SyncGameplayTag();
	UE_LOG(LogEXInput, Display, TEXT("[EXInput] 弹出输入模式 %s（句柄 %llu）"), *EffectiveTag.ToString(), Handle.Id);
}

bool UEXInputSubsystem::PopInputModeById(uint64 Id)
{
	const FGameplayTag* Tag = ModeHandleTags.Find(Id);
	if (!Tag)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] Pop 失败：找不到句柄 %llu"), Id);
		return false;
	}

	FEXInputModeHandle Handle;
	Handle.Id = Id;
	Handle.ModeTag = *Tag;
	PopInputMode(Handle);
	return true;
}

void UEXInputSubsystem::SyncGameplayTag()
{
	UEnhancedInputLocalPlayerSubsystem* EnhancedInput = BoundEnhancedInput.Get();
	if (!EnhancedInput || !BoundPlayerInput.IsValid())
	{
		return;
	}

	bool bOtherModeActive = false;
	for (const TPair<FGameplayTag, int32>& Pair : ModeOwners)
	{
		if (Pair.Value > 0 && Pair.Key != TAG_EX_INPUT_MODE_GAMEPLAY)
		{
			bOtherModeActive = true;
			break;
		}
	}

	const bool bHasGameplay = EnhancedInput->GetInputMode().HasTag(TAG_EX_INPUT_MODE_GAMEPLAY);
	if (bOtherModeActive && bHasGameplay)
	{
		EnhancedInput->RemoveTagFromInputMode(TAG_EX_INPUT_MODE_GAMEPLAY);
	}
	else if (!bOtherModeActive && !bHasGameplay)
	{
		EnhancedInput->AddTagToInputMode(TAG_EX_INPUT_MODE_GAMEPLAY);
	}
}

FEXInputBlockHandle UEXInputSubsystem::BlockAll(FName Reason)
{
	FEXInputBlockHandle Handle;
	Handle.Id = NextHandleId++;
	Handle.Reason = Reason;
	BlockAllOwners.Add(Handle);

	UE_LOG(LogEXInput, Display, TEXT("[EXInput] BlockAll（%s，句柄 %llu，共 %d 个）"), *Reason.ToString(), Handle.Id, BlockAllOwners.Num());
	return Handle;
}

void UEXInputSubsystem::UnblockAll(FEXInputBlockHandle Handle)
{
	const int32 Removed = BlockAllOwners.RemoveAll([Handle](const FEXInputBlockHandle& Item) { return Item.Id == Handle.Id; });
	if (Removed == 0)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] UnblockAll 收到未持有的句柄 %llu（%s）"), Handle.Id, *Handle.Reason.ToString());
		return;
	}

	UE_LOG(LogEXInput, Display, TEXT("[EXInput] UnblockAll（%s，句柄 %llu，剩 %d 个）"), *Handle.Reason.ToString(), Handle.Id, BlockAllOwners.Num());
}

FEXInputBlockHandle UEXInputSubsystem::BlockMove(FName Reason)
{
	FEXInputBlockHandle Handle;
	Handle.Id = NextHandleId++;
	Handle.Reason = Reason;
	const bool bWasEmpty = BlockMoveOwners.Num() == 0;
	BlockMoveOwners.Add(Handle);

	// 边缘触发（0 -> 1）：只向 PlayerController 压入一次 IgnoreMoveInput，与 UnblockMove（1 -> 0）严格配对
	if (bWasEmpty)
	{
		if (APlayerController* PC = BoundController.Get())
		{
			PC->SetIgnoreMoveInput(true);
		}
	}

	UE_LOG(LogEXInput, Display, TEXT("[EXInput] BlockMove（%s，句柄 %llu，共 %d 个）"), *Reason.ToString(), Handle.Id, BlockMoveOwners.Num());
	return Handle;
}

void UEXInputSubsystem::UnblockMove(FEXInputBlockHandle Handle)
{
	const int32 Removed = BlockMoveOwners.RemoveAll([Handle](const FEXInputBlockHandle& Item) { return Item.Id == Handle.Id; });
	if (Removed == 0)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] UnblockMove 收到未持有的句柄 %llu（%s）"), Handle.Id, *Handle.Reason.ToString());
		return;
	}

	if (BlockMoveOwners.Num() == 0)
	{
		if (APlayerController* PC = BoundController.Get())
		{
			PC->SetIgnoreMoveInput(false);
		}
	}

	UE_LOG(LogEXInput, Display, TEXT("[EXInput] UnblockMove（%s，句柄 %llu，剩 %d 个）"), *Handle.Reason.ToString(), Handle.Id, BlockMoveOwners.Num());
}

void UEXInputSubsystem::DumpModeState(const TCHAR* Prefix) const
{
	FString ModeText;
	if (const UEnhancedInputLocalPlayerSubsystem* EnhancedInput = BoundEnhancedInput.Get())
	{
		ModeText = EnhancedInput->GetInputMode().ToStringSimple();
	}

	UE_LOG(LogEXInput, Display, TEXT("[EXInput] %s 输入模式=[%s] 模式持有者=%d BlockAll=%d BlockMove=%d Agent=%s"),
		Prefix, *ModeText, ModeOwners.Num(), BlockAllOwners.Num(), BlockMoveOwners.Num(),
		ActiveAgent.IsValid() ? *GetNameSafe(ActiveAgent->GetOwner()) : TEXT("<空>"));

	for (const TPair<FGameplayTag, int32>& Pair : ModeOwners)
	{
		UE_LOG(LogEXInput, Display, TEXT("[EXInput]    %s × %d"), *Pair.Key.ToString(), Pair.Value);
	}
}

void UEXInputSubsystem::RegisterAgent(UEXPawnInputComponent* Agent)
{
	if (!Agent)
	{
		return;
	}

	UEnhancedInputLocalPlayerSubsystem* EnhancedInput = BoundEnhancedInput.Get();
	if (!EnhancedInput)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] 注册 Agent 失败：尚未绑定控制器"));
		return;
	}

	// 切换 Pawn 时若已有旧的 ActiveAgent，先干净注销，防止旧 IMC 残留或旧 Agent 延迟注销误拆新 IMC
	if (UEXPawnInputComponent* Previous = ActiveAgent.Get())
	{
		if (Previous == Agent)
		{
			Agent->SetRegistered(true);
			return;
		}
		UnregisterAgent(Previous);
	}

	ActiveAgent = Agent;
	Agent->SetRegistered(true);
	Agent->RefreshConfigCache();

	TArray<const UEXInputConfig*> Configs;
	Agent->GetAllConfigs(Configs);
	if (Configs.Num() == 0)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] %s 的 InputAgent 没有配置资产"), *GetNameSafe(Agent->GetOwner()));
	}

	const bool bTouchDevice = SVirtualJoystick::ShouldDisplayTouchInterface();
	int32 Added = 0;

	for (const UEXInputConfig* Config : Configs)
	{
		for (const FEXInputMappingContextEntry& Entry : Config->MappingContexts)
		{
			const UInputMappingContext* Context = Entry.InputMappingContext;
			if (!Context || (bTouchDevice && Entry.bExcludeOnTouch))
			{
				continue;
			}

			if (EnhancedInput->HasMappingContext(Context))
			{
				continue;
			}

			FModifyContextOptions Options;
			Options.bIgnoreAllPressedKeysUntilRelease = false;
			EnhancedInput->AddMappingContext(Context, Entry.Priority, Options);
			OwnedMappingContexts.Add(TObjectKey<const UInputMappingContext>(Context));
			++Added;
		}
	}

	RebuildActionSet();

	UE_LOG(LogEXInput, Display, TEXT("[EXInput] 已注册 Agent：%s（配置 %d 份，新增 IMC %d 个，动作 %d 个）"),
		*GetNameSafe(Agent->GetOwner()), Configs.Num(), Added, Bindings.Num());
}

void UEXInputSubsystem::UnregisterAgent(UEXPawnInputComponent* Agent)
{
	if (!Agent)
	{
		return;
	}

	Agent->SetRegistered(false);

	// 仅注销当前生效的 ActiveAgent 才拆 OwnedMappingContexts；
	// 防止切换 Pawn 后旧 Pawn 延迟 EndPlay 把新 Pawn 刚加入的 IMC 误删。
	if (ActiveAgent.Get() != Agent)
	{
		return;
	}

	ActiveAgent = nullptr;

	UEnhancedInputLocalPlayerSubsystem* EnhancedInput = BoundEnhancedInput.Get();
	if (!EnhancedInput)
	{
		OwnedMappingContexts.Reset();
		return;
	}

	// 只移除"由当前 Agent 加入"的 IMC；蓝图自己加的不动
	int32 Removed = 0;
	for (const TObjectKey<const UInputMappingContext>& ContextKey : OwnedMappingContexts)
	{
		if (const UInputMappingContext* Context = ContextKey.ResolveObjectPtr())
		{
			if (EnhancedInput->HasMappingContext(Context))
			{
				EnhancedInput->RemoveMappingContext(Context);
				++Removed;
			}
		}
	}

	OwnedMappingContexts.Reset();
	RebuildActionSet();

	UE_LOG(LogEXInput, Display, TEXT("[EXInput] 已注销 Agent：%s（移除 IMC %d 个，动作 %d 个）"),
		*GetNameSafe(Agent->GetOwner()), Removed, Bindings.Num());
}

void UEXInputSubsystem::PlayerControllerChanged(APlayerController* NewPlayerController)
{
	Super::PlayerControllerChanged(NewPlayerController);

	UnbindFromController();

	if (NewPlayerController)
	{
		BindToController(NewPlayerController);
	}
}

void UEXInputSubsystem::Deinitialize()
{
	UnbindFromController();
	Super::Deinitialize();
}

void UEXInputSubsystem::BindToController(APlayerController* NewPlayerController)
{
	if (!NewPlayerController || !NewPlayerController->IsLocalPlayerController())
	{
		return;
	}

	ULocalPlayer* LocalPlayer = NewPlayerController->GetLocalPlayer();
	if (!LocalPlayer)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] 绑定失败：%s 没有 ULocalPlayer"), *GetNameSafe(NewPlayerController));
		return;
	}

	UEnhancedInputLocalPlayerSubsystem* EnhancedInput = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	if (!EnhancedInput)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] 绑定失败：本地玩家没有 EnhancedInput 子系统"));
		return;
	}

	UEnhancedInputComponent* InputComp = Cast<UEnhancedInputComponent>(NewPlayerController->InputComponent);
	if (!InputComp)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] 绑定失败：%s 的 InputComponent 不是 UEnhancedInputComponent（实际=%s）"),
			*GetNameSafe(NewPlayerController), *GetNameSafe(NewPlayerController->InputComponent));
		return;
	}

	UEnhancedPlayerInput* PlayerInput = Cast<UEnhancedPlayerInput>(NewPlayerController->PlayerInput);
	if (!PlayerInput)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] 绑定失败：%s 的 PlayerInput 不是 UEnhancedPlayerInput（实际=%s）"),
			*GetNameSafe(NewPlayerController), *GetNameSafe(NewPlayerController->PlayerInput));
		return;
	}

	BoundController = NewPlayerController;
	BoundInputComponent = InputComp;
	BoundEnhancedInput = EnhancedInput;
	BoundPlayerInput = PlayerInput;

	EnhancedInput->OnMappingContextAdded.AddDynamic(this, &UEXInputSubsystem::HandleMappingContextAdded);
	EnhancedInput->OnMappingContextRemoved.AddDynamic(this, &UEXInputSubsystem::HandleMappingContextRemoved);
	EnhancedInput->ControlMappingsRebuiltDelegate.AddDynamic(this, &UEXInputSubsystem::HandleControlMappingsRebuilt);

	// 基线模式：第一次绑定控制器时压入 Gameplay；解绑时释放（方案 §4.4.3）
	if (!BaselineMode.IsValid())
	{
		BaselineMode = PushInputMode(TAG_EX_INPUT_MODE_GAMEPLAY);
	}

	RebuildActionSet();

	UE_LOG(LogEXInput, Display, TEXT("[EXInput] 已绑定输入：PC=%s 动作=%d 引擎帧=%llu"),
		*GetNameSafe(NewPlayerController), Bindings.Num(), static_cast<uint64>(GFrameCounter));
}

void UEXInputSubsystem::UnbindFromController()
{
	// 拆解阶段 PlayerInput 可能已经为空：此时只清计数，不调引擎接口（否则打 Null player input 错误）
	if (BaselineMode.IsValid() && BoundPlayerInput.IsValid())
	{
		PopInputMode(BaselineMode);
	}
	BaselineMode = FEXInputModeHandle();

	// 控制器切换/销毁：模式与阻塞计数必须归零。否则下一次 Push 同标签会从 1 变 2、
	// 跳过 AddTagToInputMode；残留 BlockAll 会让边沿全部记 Blocked；残留 BlockMove 会让新控制器一直忽略移动。
	ModeOwners.Reset();
	ModeHandleTags.Reset();
	BlockAllOwners.Reset();

	if (BlockMoveOwners.Num() > 0)
	{
		if (APlayerController* PC = BoundController.Get())
		{
			PC->SetIgnoreMoveInput(false);
		}
		BlockMoveOwners.Reset();
	}

	if (UEnhancedInputLocalPlayerSubsystem* EnhancedInput = BoundEnhancedInput.Get())
	{
		EnhancedInput->OnMappingContextAdded.RemoveDynamic(this, &UEXInputSubsystem::HandleMappingContextAdded);
		EnhancedInput->OnMappingContextRemoved.RemoveDynamic(this, &UEXInputSubsystem::HandleMappingContextRemoved);
		EnhancedInput->ControlMappingsRebuiltDelegate.RemoveDynamic(this, &UEXInputSubsystem::HandleControlMappingsRebuilt);
	}

	if (UEnhancedInputComponent* InputComp = BoundInputComponent.Get())
	{
		for (const TPair<TObjectKey<const UInputAction>, FEXActionBindingSet>& Pair : Bindings)
		{
			const FEXActionBindingSet& Set = Pair.Value;
			if (Set.Started)   { InputComp->RemoveBindingByHandle(Set.Started); }
			if (Set.Triggered) { InputComp->RemoveBindingByHandle(Set.Triggered); }
			if (Set.Canceled)  { InputComp->RemoveBindingByHandle(Set.Canceled); }
			if (Set.Completed) { InputComp->RemoveBindingByHandle(Set.Completed); }
		}
	}

	Bindings.Reset();
	CurrentValues.Reset();
	PressSeqs.Reset();
	KnownContexts.Reset();
	ActiveAgent = nullptr;
	OwnedMappingContexts.Reset();

	BoundController = nullptr;
	BoundInputComponent = nullptr;
	BoundEnhancedInput = nullptr;
	BoundPlayerInput = nullptr;
}

void UEXInputSubsystem::RebuildActionSet()
{
	UEnhancedInputComponent* InputComp = BoundInputComponent.Get();
	UEnhancedPlayerInput* PlayerInput = BoundPlayerInput.Get();
	if (!InputComp || !PlayerInput)
	{
		return;
	}

	// 以"当前生效的映射"为准：订阅晚于 AddMappingContext 时不漏绑（方案 R1）。
	// 5.8 里 UEnhancedPlayerInput::GetAppliedInputContextData() 是 protected，
	// 只能用公开的 GetEnhancedActionMappingsView()；它在映射重建后才刷新，
	// 所以 RebuildActionSet 还必须挂在 ControlMappingsRebuiltDelegate 上。
	TSet<TObjectKey<const UInputAction>> Wanted;
	for (const FEnhancedActionKeyMapping& Mapping : PlayerInput->GetEnhancedActionMappingsView())
	{
		if (Mapping.Action)
		{
			Wanted.Add(TObjectKey<const UInputAction>(Mapping.Action));
		}
	}

	for (auto It = Bindings.CreateIterator(); It; ++It)
	{
		if (Wanted.Contains(It.Key()))
		{
			continue;
		}

		const FEXActionBindingSet& Set = It.Value();
		if (Set.Started)   { InputComp->RemoveBindingByHandle(Set.Started); }
		if (Set.Triggered) { InputComp->RemoveBindingByHandle(Set.Triggered); }
		if (Set.Canceled)  { InputComp->RemoveBindingByHandle(Set.Canceled); }
		if (Set.Completed) { InputComp->RemoveBindingByHandle(Set.Completed); }

		// 动作因 InputMode 过滤或 IMC 移除被解绑时，清掉残留按住值，避免切回后 IsHeld/GetValue 粘滞
		CurrentValues.Remove(It.Key());
		uint64 HeldPressSeq = 0;
		if (PressSeqs.RemoveAndCopyValue(It.Key(), HeldPressSeq))
		{
			if (const UInputAction* Action = It.Key().ResolveObjectPtr())
			{
				FEXInputRecord CancelRec;
				CancelRec.Action = Action;
				CancelRec.Phase = ETriggerEvent::Canceled;
				CancelRec.WallTime = FPlatformTime::Seconds();
				CancelRec.Frame = GFrameCounter;
				CancelRec.PressSeq = HeldPressSeq;
				CancelRec.InputTag = ActiveAgent.IsValid() ? ActiveAgent->FindTagForAction(Action) : FGameplayTag();
				Trace.Push(CancelRec);
			}
		}

		It.RemoveCurrent();
	}

	for (const TObjectKey<const UInputAction>& ActionKey : Wanted)
	{
		if (Bindings.Contains(ActionKey))
		{
			continue;
		}

		const UInputAction* Action = ActionKey.ResolveObjectPtr();
		if (!Action)
		{
			continue;
		}

		FEXActionBindingSet& Set = Bindings.Add(ActionKey);
		Set.Started   = InputComp->BindAction(Action, ETriggerEvent::Started,   this, &UEXInputSubsystem::OnActionStarted).GetHandle();
		Set.Triggered = InputComp->BindAction(Action, ETriggerEvent::Triggered, this, &UEXInputSubsystem::OnActionTriggered).GetHandle();
		Set.Canceled  = InputComp->BindAction(Action, ETriggerEvent::Canceled,  this, &UEXInputSubsystem::OnActionCanceled).GetHandle();
		Set.Completed = InputComp->BindAction(Action, ETriggerEvent::Completed, this, &UEXInputSubsystem::OnActionCompleted).GetHandle();
	}

	UE_LOG(LogEXInput, Verbose, TEXT("[EXInput] 动作集合重建：绑定 %d，可用 %d"), Bindings.Num(), Wanted.Num());
}

void UEXInputSubsystem::HandleMappingContextAdded(const UInputMappingContext* MappingContext)
{
	UE_LOG(LogEXInput, Verbose, TEXT("[EXInput] IMC 已添加：%s"), *GetNameSafe(MappingContext));
	if (MappingContext && !KnownContexts.Contains(MappingContext))
	{
		KnownContexts.Add(MappingContext);
	}
	RebuildActionSet();
}

void UEXInputSubsystem::HandleMappingContextRemoved(const UInputMappingContext* MappingContext)
{
	UE_LOG(LogEXInput, Verbose, TEXT("[EXInput] IMC 已移除：%s"), *GetNameSafe(MappingContext));
	KnownContexts.RemoveAll([MappingContext](const TWeakObjectPtr<const UInputMappingContext>& Item)
	{
		return !Item.IsValid() || Item.Get() == MappingContext;
	});
	RebuildActionSet();
}

void UEXInputSubsystem::HandleControlMappingsRebuilt()
{
	// 方案 §4.4.3 第 6 条：用这条日志确认重建发生在帧内哪一步
	UE_LOG(LogEXInput, Verbose, TEXT("[EXInput] 控制映射已重建（引擎帧=%llu）"), static_cast<uint64>(GFrameCounter));
	RebuildActionSet();
}

void UEXInputSubsystem::OnActionStarted(const FInputActionInstance& Instance)
{
	HandleEdgeEvent(Instance, ETriggerEvent::Started);
}

void UEXInputSubsystem::OnActionTriggered(const FInputActionInstance& Instance)
{
	const UInputAction* Action = Instance.GetSourceAction();
	if (Action)
	{
		CurrentValues.Add(TObjectKey<const UInputAction>(Action), Instance.GetValue());
	}
}

void UEXInputSubsystem::OnActionCanceled(const FInputActionInstance& Instance)
{
	HandleEdgeEvent(Instance, ETriggerEvent::Canceled);
}

void UEXInputSubsystem::OnActionCompleted(const FInputActionInstance& Instance)
{
	HandleEdgeEvent(Instance, ETriggerEvent::Completed);
}

void UEXInputSubsystem::HandleEdgeEvent(const FInputActionInstance& Instance, ETriggerEvent Phase)
{
	const UInputAction* Action = Instance.GetSourceAction();
	if (!Action)
	{
		return;
	}

	const TObjectKey<const UInputAction> ActionKey(Action);
	FEXInputRecord Record;
	Record.Action = Action;
	Record.Phase = Phase;
	Record.Value = Instance.GetValue();
	Record.HeldSeconds = Instance.GetElapsedTime();
	Record.WallTime = FPlatformTime::Seconds();
	Record.Frame = GFrameCounter;
	Record.PressSeq = (Phase == ETriggerEvent::Started) ? 0 : PressSeqs.FindRef(ActionKey);

	// 经 ActiveAgent 的配置表把 IA 换成标签；没有 Agent 时为空
	Record.InputTag = ActiveAgent.IsValid() ? ActiveAgent->FindTagForAction(Action) : FGameplayTag();

	Record.Seq = Trace.Push(Record);

	// 边沿日志：不依赖控制台命令也能在日志里核对每次按下（P1 验收用）。
	// IA_Look 太频繁，降到 Verbose；其余用 Log，默认就可见。
	if (Action->GetName().StartsWith(TEXT("IA_Look")))
	{
		UE_LOG(LogEXInput, Verbose, TEXT("[EXInput] 边沿 #%llu %s %s 引擎帧=%llu 按住=%.3f"),
			Record.Seq, *Action->GetName(), *EXInput::DescribePhase(Phase), Record.Frame, Record.HeldSeconds);
	}
	else
	{
		UE_LOG(LogEXInput, Log, TEXT("[EXInput] 边沿 #%llu %s %s 引擎帧=%llu 按住=%.3f"),
			Record.Seq, *Action->GetName(), *EXInput::DescribePhase(Phase), Record.Frame, Record.HeldSeconds);
	}

	if (Phase == ETriggerEvent::Started)
	{
		CurrentValues.Add(ActionKey, Record.Value);
		PressSeqs.Add(ActionKey, Record.Seq);
	}
	else
	{
		CurrentValues.Remove(ActionKey);
		PressSeqs.Remove(ActionKey);
	}

	// BlockAll：记录结局为“被屏蔽”，不分发（方案 §4.4.4）
	if (IsAllBlocked())
	{
		Trace.SetOutcome(Record.Seq, EEXInputOutcome::Blocked);
		return;
	}

	// 同帧同步分发：战斗层在同一个调用栈里分类
	if (ActiveAgent.IsValid())
	{
		FVector MoveIntent = FVector::ZeroVector;
		if (APlayerController* PC = BoundController.Get())
		{
			if (const ACharacter* Character = Cast<ACharacter>(PC->GetPawn()))
			{
				if (const UCharacterMovementComponent* Movement = Character->GetCharacterMovement())
				{
					MoveIntent = Movement->GetLastInputVector();
				}
			}
		}

		FEXInputEvent Event;
		Event.InputTag = Record.InputTag;
		Event.Action = Record.Action;
		Event.Phase = Phase;
		Event.Value = Record.Value;
		Event.HeldSeconds = Record.HeldSeconds;
		Event.MoveIntent = MoveIntent;
		Event.WallTime = Record.WallTime;
		Event.Frame = static_cast<int32>(Record.Frame);
		Event.Seq = Record.Seq;
		ActiveAgent->ReceiveInputEvent(Event);
	}
}

FInputActionValue UEXInputSubsystem::GetValue(const FGameplayTag& InputTag) const
{
	const UInputAction* Action = FindActionForTag(InputTag);
	if (!Action)
	{
		return FInputActionValue();
	}

	if (const FInputActionValue* Found = CurrentValues.Find(TObjectKey<const UInputAction>(Action)))
	{
		return *Found;
	}

	return FInputActionValue();
}

FVector2D UEXInputSubsystem::GetValue2D(const FGameplayTag& InputTag) const
{
	const UInputAction* Action = FindActionForTag(InputTag);
	if (!Action)
	{
		return FVector2D::ZeroVector;
	}

	if (const FInputActionValue* Found = CurrentValues.Find(TObjectKey<const UInputAction>(Action)))
	{
		if (Found->GetValueType() == EInputActionValueType::Axis2D)
		{
			return Found->Get<FVector2D>();
		}
	}

	return FVector2D::ZeroVector;
}

void UEXInputSubsystem::SetInputOutcome(uint64 Seq, EEXInputOutcome Outcome)
{
	if (!Trace.SetOutcome(Seq, Outcome))
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] SetInputOutcome 失败：Seq=%llu 不在时间轴里"), Seq);
	}
}

const UInputAction* UEXInputSubsystem::FindActionForTag(const FGameplayTag& InputTag) const
{
	return ActiveAgent.IsValid() ? ActiveAgent->FindActionForTag(InputTag) : nullptr;
}

// ---------------------------------------------------------------------------
// 控制台命令（方案 §4.9 / §5.2）
// ---------------------------------------------------------------------------
namespace
{
	APlayerController* ResolvePlayerController(UWorld* World, int32 PlayerIndex)
	{
		if (!World)
		{
			return nullptr;
		}

		if (PlayerIndex <= 0)
		{
			return World->GetFirstPlayerController();
		}

		int32 Index = 0;
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (Index++ == PlayerIndex)
			{
				return It->Get();
			}
		}

		return nullptr;
	}

	int32 ParseIntArg(const TArray<FString>& Args, int32 Index, int32 Fallback)
	{
		return Args.IsValidIndex(Index) ? FCString::Atoi(*Args[Index]) : Fallback;
	}

	void EXInputTraceCommand(const TArray<FString>& Args, UWorld* World)
	{
		const int32 Count = FMath::Max(1, ParseIntArg(Args, 0, 10));
		const int32 PlayerIndex = FMath::Max(0, ParseIntArg(Args, 1, 0));

		UEXInputSubsystem* Sub = UEXInputSubsystem::Get(ResolvePlayerController(World, PlayerIndex));
		if (!Sub)
		{
			UE_LOG(LogEXInput, Warning, TEXT("[EXInput] EX.Input.Trace：找不到输入子系统（World=%s 玩家=%d）"),
				*GetNameSafe(World), PlayerIndex);
			return;
		}

		const FEXInputTrace& Trace = Sub->GetTrace();
		UE_LOG(LogEXInput, Display, TEXT("[EXInput] 时间轴：存活 %d 条，水位 %llu，打印最近 %d 条"),
			Trace.NumAlive(), Trace.GetSeqWatermark(), Count);

		TArray<FEXInputRecord> Rows;
		Trace.ForEachRecent(Count, [&Rows](const FEXInputRecord& Rec)
		{
			Rows.Add(Rec);
		});

		for (int32 Index = Rows.Num() - 1; Index >= 0; --Index)
		{
			const FEXInputRecord& Rec = Rows[Index];
			const FString SourceText = Rec.InputTag.IsValid() ? Rec.InputTag.ToString() : EXInput::DescribeAction(Rec.Action.Get());
			UE_LOG(LogEXInput, Display, TEXT("[EXInput] #%llu  %s  %s  引擎帧=%llu  墙钟=%.3f  按住=%.3f  %s"),
				Rec.Seq, *SourceText, *EXInput::DescribePhase(Rec.Phase), Rec.Frame, Rec.WallTime, Rec.HeldSeconds,
				*EXInput::DescribeOutcome(Rec.Outcome));
		}
	}

	void EXInputModeCommand(const TArray<FString>& Args, UWorld* World)
	{
		UEXInputSubsystem* Sub = UEXInputSubsystem::Get(ResolvePlayerController(World, 0));
		if (!Sub)
		{
			UE_LOG(LogEXInput, Warning, TEXT("[EXInput] EX.Input.Mode：找不到输入子系统"));
			return;
		}

		if (Args.Num() == 0)
		{
			Sub->DumpModeState(TEXT("EX.Input.Mode"));
			return;
		}

		const FString Verb = Args[0];
		if (Verb.Equals(TEXT("Push"), ESearchCase::IgnoreCase) && Args.Num() >= 2)
		{
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*Args[1]), /*ErrorIfNotFound=*/false);
			if (!Tag.IsValid())
			{
				UE_LOG(LogEXInput, Warning, TEXT("[EXInput] 未知标签：%s"), *Args[1]);
				return;
			}
			const FEXInputModeHandle Handle = Sub->PushInputMode(Tag);
			UE_LOG(LogEXInput, Display, TEXT("[EXInput] Push %s → 句柄 %llu"), *Tag.ToString(), Handle.Id);
			Sub->DumpModeState(TEXT("EX.Input.Mode"));
			return;
		}

		if (Verb.Equals(TEXT("Pop"), ESearchCase::IgnoreCase) && Args.Num() >= 2)
		{
			const uint64 Id = FCString::Strtoui64(*Args[1], nullptr, 10);
			Sub->PopInputModeById(Id);
			Sub->DumpModeState(TEXT("EX.Input.Mode"));
			return;
		}

		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] 用法：EX.Input.Mode [Push <标签> | Pop <句柄>]"));
	}

	void EXInputDumpMappingsCommand(const TArray<FString>& Args, UWorld* World)
	{
		const int32 PlayerIndex = FMath::Max(0, ParseIntArg(Args, 0, 0));

		UEXInputSubsystem* Sub = UEXInputSubsystem::Get(ResolvePlayerController(World, PlayerIndex));
		if (!Sub)
		{
			UE_LOG(LogEXInput, Warning, TEXT("[EXInput] EX.Input.DumpMappings：找不到输入子系统（World=%s 玩家=%d）"),
				*GetNameSafe(World), PlayerIndex);
			return;
		}

		UEnhancedPlayerInput* PlayerInput = Sub->GetPlayerInput();
		if (!PlayerInput)
		{
			UE_LOG(LogEXInput, Warning, TEXT("[EXInput] 尚未绑定控制器，没有可打印的映射"));
			return;
		}

		// 5.8 拿不到"已添加 IMC 列表"（GetAppliedInputContextData 是 protected），
		// 只能打印当前生效映射；IMC 名单来自运行期委托观察。
		const auto Mappings = PlayerInput->GetEnhancedActionMappingsView();
		UE_LOG(LogEXInput, Display, TEXT("[EXInput] 生效映射 %d 条，已绑定动作 %d 个"), Mappings.Num(), Sub->GetBoundActionCount());

		const TArray<TWeakObjectPtr<const UInputMappingContext>>& Contexts = Sub->GetObservedMappingContexts();
		if (Contexts.Num() > 0)
		{
			FString ContextNames;
			for (const TWeakObjectPtr<const UInputMappingContext>& Context : Contexts)
			{
				if (Context.IsValid())
				{
					ContextNames += GetNameSafe(Context.Get());
					ContextNames += TEXT(" ");
				}
			}
			UE_LOG(LogEXInput, Display, TEXT("[EXInput] 运行期观察到的 IMC：%s"), *ContextNames.TrimEnd());
		}

		TMap<FString, TArray<FString>> KeyToActions;

		for (const FEnhancedActionKeyMapping& Mapping : Mappings)
		{
			const FString ActionName = EXInput::DescribeAction(Mapping.Action);
			const FString KeyName = Mapping.Key.ToString();
			UE_LOG(LogEXInput, Display, TEXT("[EXInput]     %s ← %s"), *ActionName, *KeyName);
			KeyToActions.FindOrAdd(KeyName).Add(ActionName);
		}

		TArray<FString> Keys;
		KeyToActions.GetKeys(Keys);
		Keys.Sort();

		for (const FString& Key : Keys)
		{
			const TArray<FString>& Actions = KeyToActions.FindChecked(Key);
			if (Actions.Num() > 1)
			{
				UE_LOG(LogEXInput, Display, TEXT("[EXInput] 一键多动作：%s → %s"), *Key, *FString::Join(Actions, TEXT(" / ")));
			}
		}
	}

	void EXInputHistoryCommand(const TArray<FString>& Args, UWorld* World)
	{
		const int32 Count = FMath::Max(1, ParseIntArg(Args, 0, 16));
		const int32 PlayerIndex = FMath::Max(0, ParseIntArg(Args, 1, 0));

		UEXInputSubsystem* Sub = UEXInputSubsystem::Get(ResolvePlayerController(World, PlayerIndex));
		if (!Sub)
		{
			UE_LOG(LogEXInput, Warning, TEXT("[EXInput] EX.Input.History：找不到输入子系统（World=%s 玩家=%d）"),
				*GetNameSafe(World), PlayerIndex);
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

		UE_LOG(LogEXInput, Display,
			TEXT("[EXInput] 输入历史：战斗按下 %d 条（时间轴内）｜执行 %d / 缓冲 %d / 过期 %d / 拒绝 %d / 未判定 %d"),
			Rows.Num(), Executed, Buffered, Expired, Rejected, Unjudged);

		const int32 First = FMath::Max(0, Rows.Num() - Count);
		for (int32 Index = Rows.Num() - 1; Index >= First; --Index)
		{
			const FEXInputRecord& Rec = Rows[Index];
			UE_LOG(LogEXInput, Display, TEXT("[EXInput]   #%llu %s 引擎帧=%llu 墙钟=%.3f %s"),
				Rec.Seq, *Rec.InputTag.ToString(), Rec.Frame, Rec.WallTime, *EXInput::DescribeOutcome(Rec.Outcome));
		}
	}
}

static FAutoConsoleCommandWithWorldAndArgs GEXInputTrace(
	TEXT("EX.Input.Trace"),
	TEXT("打印最近 N 条输入记录：EX.Input.Trace [N=10] [玩家索引=0]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&EXInputTraceCommand));

static FAutoConsoleCommandWithWorldAndArgs GEXInputHistory(
	TEXT("EX.Input.History"),
	TEXT("打印最近 N 条战斗输入边沿与结局：EX.Input.History [N=16] [玩家索引=0]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&EXInputHistoryCommand));

static FAutoConsoleCommandWithWorldAndArgs GEXInputMode(
	TEXT("EX.Input.Mode"),
	TEXT("打印输入模式；或 EX.Input.Mode Push <标签> / EX.Input.Mode Pop <句柄>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&EXInputModeCommand));

static FAutoConsoleCommandWithWorldAndArgs GEXInputDumpMappings(
	TEXT("EX.Input.DumpMappings"),
	TEXT("打印当前 IMC 与动作映射，并列出同一按键映射到多个动作的情况：EX.Input.DumpMappings [玩家索引=0]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&EXInputDumpMappingsCommand));
