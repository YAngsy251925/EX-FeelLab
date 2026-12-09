// Copyright Epic Games, Inc. All Rights Reserved.

#include "PressureResponseComponent.h"

#include "PressureDirectorSubsystem.h"

#include "AIController.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"

// ---------------------------------------------------------------------------
// FPressureBlackboardKeys
// ---------------------------------------------------------------------------

FName FPressureBlackboardKeys::GetParamKey(int32 ParamIndex) const
{
	switch (ParamIndex)
	{
	case 0: return Aggression;
	case 1: return TelegraphRate;
	case 2: return FeintRate;
	case 3: return ReadRate;
	case 4: return ComboLength;
	case 5: return Spacing;
	case 6: return AttackInterval;
	case 7: return PunishWindow;
	case 8: return MaxAttackers;
	default: return NAME_None;
	}
}

void FPressureBlackboardKeys::SetParamKey(int32 ParamIndex, FName Key)
{
	switch (ParamIndex)
	{
	case 0: Aggression = Key; break;
	case 1: TelegraphRate = Key; break;
	case 2: FeintRate = Key; break;
	case 3: ReadRate = Key; break;
	case 4: ComboLength = Key; break;
	case 5: Spacing = Key; break;
	case 6: AttackInterval = Key; break;
	case 7: PunishWindow = Key; break;
	case 8: MaxAttackers = Key; break;
	default: break;
	}
}

// ---------------------------------------------------------------------------
// PressureBlackboard
// ---------------------------------------------------------------------------

namespace PressureBlackboard
{
	int32 WriteResponse(
		UBlackboardComponent* BlackboardComponent,
		const FPressureBlackboardKeys& Keys,
		const FPressureResponse& Response,
		float Tension,
		float Confidence,
		int32 BandIndex)
	{
		if (BlackboardComponent == nullptr)
		{
			return 0;
		}

		int32 Written = 0;

		auto WriteFloat = [BlackboardComponent, &Written](FName KeyName, float Value)
		{
			if (KeyName.IsNone())
			{
				// 允许把用不到的键留空
				return;
			}
			BlackboardComponent->SetValueAsFloat(KeyName, Value);
			++Written;
		};

		for (int32 ParamIndex = 0; ParamIndex < FPressureResponse::NumParams; ++ParamIndex)
		{
			WriteFloat(Keys.GetParamKey(ParamIndex), Response.GetByIndex(ParamIndex));
		}

		WriteFloat(Keys.Tension, Tension);
		WriteFloat(Keys.Confidence, Confidence);
		WriteFloat(Keys.BandIndex, static_cast<float>(BandIndex));

		return Written;
	}
}

// ---------------------------------------------------------------------------
// UPressureResponseComponent
// ---------------------------------------------------------------------------

UPressureResponseComponent::UPressureResponseComponent()
{
	// 0.1s 刷新一次足够：Tension 本身已经被限速到 MaxTensionDeltaPerSecond
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	SetIsReplicatedByDefault(false);
}

void UPressureResponseComponent::BeginPlay()
{
	Super::BeginPlay();

	RefreshResponse();
}

void UPressureResponseComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	RefreshAccumulator += DeltaTime;
	if (RefreshAccumulator < SyncInterval)
	{
		return;
	}
	RefreshAccumulator = 0.0f;

	RefreshResponse();

	if (!bAutoSyncToBlackboard)
	{
		return;
	}

	SyncToBlackboard(ResolveBlackboard());
}

void UPressureResponseComponent::RefreshResponse()
{
	UPressureDirectorSubsystem* Director = GetDirector();
	if (Director == nullptr)
	{
		CachedResponse = FPressureResponse();
		CachedTension = 0.5f;
		return;
	}

	APawn* TrackedPawn = ResolveTrackedPawn();
	if (TrackedPawn == nullptr)
	{
		// 没有可观察玩家：保持单位阵，敌人行为与模板完全一致
		CachedResponse = FPressureResponse();
		CachedTension = 0.5f;
		return;
	}

	CachedResponse = Director->GetResponseFor(TrackedPawn);

	if (const FPressureState* State = Director->GetState(TrackedPawn))
	{
		CachedTension = State->Tension;
	}
	else
	{
		CachedTension = 0.5f;
	}
}

void UPressureResponseComponent::SyncToBlackboard(UBlackboardComponent* BlackboardComponent)
{
	if (BlackboardComponent == nullptr)
	{
		return;
	}

	PressureBlackboard::WriteResponse(
		BlackboardComponent,
		BlackboardKeys,
		CachedResponse,
		CachedTension,
		CachedResponse.Confidence,
		CachedResponse.BandIndex);
}

APawn* UPressureResponseComponent::ResolveTrackedPawn() const
{
	if (TrackedPawnOverride != nullptr)
	{
		return TrackedPawnOverride;
	}

	if (!bAutoResolveTrackedPawn)
	{
		return nullptr;
	}

	// 自己就是玩家角色 -> 观察自己；自己是敌人 -> 观察子系统里的主玩家
	if (APawn* OwnerPawn = ResolveOwnerPawn())
	{
		if (const AController* OwnerController = OwnerPawn->GetController())
		{
			if (OwnerController->IsPlayerController())
			{
				return OwnerPawn;
			}
		}
	}

	if (const UPressureDirectorSubsystem* Director = GetDirector())
	{
		return Director->GetPrimaryTrackedPawn();
	}

	return nullptr;
}

APawn* UPressureResponseComponent::ResolveOwnerPawn() const
{
	AActor* Owner = GetOwner();
	if (Owner == nullptr)
	{
		return nullptr;
	}

	if (APawn* AsPawn = Cast<APawn>(Owner))
	{
		return AsPawn;
	}

	if (const AController* AsController = Cast<AController>(Owner))
	{
		return AsController->GetPawn();
	}

	return nullptr;
}

UBlackboardComponent* UPressureResponseComponent::ResolveBlackboard() const
{
	// 组件挂在 Controller 上
	// 注意：UE 5.8 的 AAIController::GetBlackboardComponent() 在 const 对象上返回 const 指针，
	// 这里需要可写黑板，所以局部变量不加 const。
	if (AAIController* OwnerAI = Cast<AAIController>(GetOwner()))
	{
		return const_cast<UBlackboardComponent*>(OwnerAI->GetBlackboardComponent());
	}

	// 组件挂在 Pawn 上：黑板在它的 AIController 上
	if (const APawn* OwnerPawn = ResolveOwnerPawn())
	{
		if (AAIController* PawnAI = Cast<AAIController>(OwnerPawn->GetController()))
		{
			return const_cast<UBlackboardComponent*>(PawnAI->GetBlackboardComponent());
		}
	}

	return nullptr;
}

UPressureDirectorSubsystem* UPressureResponseComponent::GetDirector() const
{
	return UPressureDirectorSubsystem::Get(this);
}
