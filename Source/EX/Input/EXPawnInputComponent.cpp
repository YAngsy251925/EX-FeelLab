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
	else if (!NewController)
	{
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

void UEXPawnInputComponent::GetAllConfigs(TArray<const UEXInputConfig*>& OutConfigs) const
{
	OutConfigs.Reset();

	if (const UEXInputConfig* Default = DefaultInputConfig.LoadSynchronous())
	{
		OutConfigs.AddUnique(Default);
	}

	for (const TObjectPtr<UEXInputConfig>& Config : AdditionalInputConfigs)
	{
		if (Config)
		{
			OutConfigs.AddUnique(Config.Get());
		}
	}
}

const UInputAction* UEXPawnInputComponent::FindActionForTag(const FGameplayTag& InputTag) const
{
	TArray<const UEXInputConfig*> Configs;
	GetAllConfigs(Configs);

	for (const UEXInputConfig* Config : Configs)
	{
		if (const UInputAction* Action = Config->FindActionForTag(InputTag))
		{
			return Action;
		}
	}

	return nullptr;
}

void UEXPawnInputComponent::FindAllActionsForTag(const FGameplayTag& InputTag, TArray<const UInputAction*>& OutActions) const
{
	OutActions.Reset();

	TArray<const UEXInputConfig*> Configs;
	GetAllConfigs(Configs);

	for (const UEXInputConfig* Config : Configs)
	{
		TArray<const UInputAction*> Found;
		Config->FindAllActionsForTag(InputTag, Found);
		for (const UInputAction* Action : Found)
		{
			OutActions.AddUnique(Action);
		}
	}
}

FGameplayTag UEXPawnInputComponent::FindTagForAction(const UInputAction* Action) const
{
	if (!Action)
	{
		return FGameplayTag();
	}

	TArray<const UEXInputConfig*> Configs;
	GetAllConfigs(Configs);

	for (const UEXInputConfig* Config : Configs)
	{
		const FGameplayTag Tag = Config->FindTagForAction(Action);
		if (Tag.IsValid())
		{
			return Tag;
		}
	}

	return FGameplayTag();
}
