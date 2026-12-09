// EX 输入层 — Pawn 级 Agent 实现
#include "Input/EXPawnInputComponent.h"

#include "Input/EXInputConfig.h"
#include "Input/EXInputSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "InputAction.h"

UEXPawnInputComponent::UEXPawnInputComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UEXPawnInputComponent::BeginPlay()
{
	Super::BeginPlay();

	APawn* Pawn = Cast<APawn>(GetOwner());
	if (!Pawn)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] %s 上的 InputAgent 不属于 Pawn，输入不会生效"), *GetNameSafe(GetOwner()));
		return;
	}

	Pawn->ReceiveControllerChangedDelegate.AddDynamic(this, &UEXPawnInputComponent::OnOwnerControllerChanged);
	RefreshConfigCache();

	// 组件在 Possess 之后才添加时，这里已经能拿到控制器
	if (AController* Controller = Pawn->GetController())
	{
		if (Controller->IsLocalPlayerController())
		{
			TryRegisterNow();
		}
	}
}

void UEXPawnInputComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnregisterFromSubsystem();

	if (APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		Pawn->ReceiveControllerChangedDelegate.RemoveDynamic(this, &UEXPawnInputComponent::OnOwnerControllerChanged);
	}

	Listeners.Reset();
	Super::EndPlay(EndPlayReason);
}

void UEXPawnInputComponent::OnOwnerControllerChanged(APawn* Pawn, AController* OldController, AController* NewController)
{
	if (NewController && NewController->IsLocalPlayerController())
	{
		TryRegisterNow();
	}
	else
	{
		// 失去控制器或切为非本地控制器（如 AI 接管）时一律注销
		UnregisterFromSubsystem();
	}
}

void UEXPawnInputComponent::TryRegisterNow()
{
	if (bRegistered)
	{
		return;
	}

	APawn* Pawn = Cast<APawn>(GetOwner());
	APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!PC || !PC->IsLocalPlayerController())
	{
		return;
	}

	UEXInputSubsystem* Subsystem = UEXInputSubsystem::Get(PC);
	if (!Subsystem)
	{
		UE_LOG(LogEXInput, Warning, TEXT("[EXInput] %s 注册失败：找不到本地玩家的输入子系统"), *GetNameSafe(GetOwner()));
		return;
	}

	RegisteredSubsystem = Subsystem;
	Subsystem->RegisterAgent(this);
}

void UEXPawnInputComponent::UnregisterFromSubsystem()
{
	if (UEXInputSubsystem* Subsystem = RegisteredSubsystem.Get())
	{
		Subsystem->UnregisterAgent(this);
	}

	RegisteredSubsystem = nullptr;
	bRegistered = false;
}

void UEXPawnInputComponent::AddListener(FEXInputListener Listener)
{
	if (Listener)
	{
		Listeners.Add(MoveTemp(Listener));
	}
}

void UEXPawnInputComponent::RemoveAllListeners()
{
	Listeners.Reset();
}

void UEXPawnInputComponent::ReceiveInputEvent(const FEXInputEvent& Event)
{
	// 不拷贝数组（TFunction 不可拷贝）；监听者在回调里增删时按当前长度收敛
	for (int32 Index = 0; Index < Listeners.Num(); ++Index)
	{
		if (Listeners[Index])
		{
			Listeners[Index](Event);
		}
	}
}

void UEXPawnInputComponent::RefreshConfigCache()
{
	CachedConfigs.Reset();
	CachedTagToActions.Reset();
	CachedActionToTag.Reset();

	if (const UEXInputConfig* Default = DefaultInputConfig.LoadSynchronous())
	{
		CachedConfigs.AddUnique(Default);
	}

	for (const TObjectPtr<UEXInputConfig>& Config : AdditionalInputConfigs)
	{
		if (Config)
		{
			CachedConfigs.AddUnique(Config.Get());
		}
	}

	for (const TObjectPtr<const UEXInputConfig>& ConfigPtr : CachedConfigs)
	{
		const UEXInputConfig* Config = ConfigPtr.Get();
		if (!Config)
		{
			continue;
		}

		for (const FEXInputActionEntry& Entry : Config->Actions)
		{
			const UInputAction* Action = Entry.InputAction.Get();
			if (!Action || !Entry.InputTag.IsValid())
			{
				continue;
			}

			TArray<TWeakObjectPtr<const UInputAction>>& ActionList = CachedTagToActions.FindOrAdd(Entry.InputTag);
			ActionList.AddUnique(Action);

			const TObjectKey<const UInputAction> ActionKey(Action);
			if (!CachedActionToTag.Contains(ActionKey))
			{
				CachedActionToTag.Add(ActionKey, Entry.InputTag);
			}
		}
	}

	bConfigCacheValid = true;
}

void UEXPawnInputComponent::EnsureConfigCache() const
{
	if (!bConfigCacheValid)
	{
		const_cast<UEXPawnInputComponent*>(this)->RefreshConfigCache();
	}
}

void UEXPawnInputComponent::GetAllConfigs(TArray<const UEXInputConfig*>& OutConfigs) const
{
	EnsureConfigCache();
	OutConfigs.Reset(CachedConfigs.Num());
	for (const TObjectPtr<const UEXInputConfig>& Config : CachedConfigs)
	{
		if (Config)
		{
			OutConfigs.Add(Config.Get());
		}
	}
}

const UInputAction* UEXPawnInputComponent::FindActionForTag(const FGameplayTag& InputTag) const
{
	if (!InputTag.IsValid())
	{
		return nullptr;
	}

	EnsureConfigCache();
	if (const TArray<TWeakObjectPtr<const UInputAction>>* List = CachedTagToActions.Find(InputTag))
	{
		for (const TWeakObjectPtr<const UInputAction>& WeakAction : *List)
		{
			if (const UInputAction* Action = WeakAction.Get())
			{
				return Action;
			}
		}
	}

	return nullptr;
}

void UEXPawnInputComponent::FindAllActionsForTag(const FGameplayTag& InputTag, TArray<const UInputAction*>& OutActions) const
{
	OutActions.Reset();
	if (!InputTag.IsValid())
	{
		return;
	}

	EnsureConfigCache();
	if (const TArray<TWeakObjectPtr<const UInputAction>>* List = CachedTagToActions.Find(InputTag))
	{
		OutActions.Reserve(List->Num());
		for (const TWeakObjectPtr<const UInputAction>& WeakAction : *List)
		{
			if (const UInputAction* Action = WeakAction.Get())
			{
				OutActions.Add(Action);
			}
		}
	}
}

FGameplayTag UEXPawnInputComponent::FindTagForAction(const UInputAction* Action) const
{
	if (!Action)
	{
		return FGameplayTag();
	}

	EnsureConfigCache();
	if (const FGameplayTag* Tag = CachedActionToTag.Find(TObjectKey<const UInputAction>(Action)))
	{
		return *Tag;
	}

	return FGameplayTag();
}
