// Copyright Epic Games, Inc. All Rights Reserved.

#include "BTService_PressureSync.h"

#include "PressureDirectorSubsystem.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "GameFramework/Pawn.h"

UBTService_PressureSync::UBTService_PressureSync(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// 服务默认参数：0.2s 一次，加一点抖动避免同帧所有敌人一起写黑板
	Interval = 0.2f;
	RandomDeviation = 0.05f;

	// 覆写了 TickNode 就必须打开通知标志，否则引擎不会调进来
	bNotifyTick = true;
}

void UBTService_PressureSync::TickNode(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds)
{
	// 关键：基类里会 ScheduleNextTick，跳过它服务只会跑一次
	Super::TickNode(OwnerComp, NodeMemory, DeltaSeconds);

	UBlackboardComponent* Blackboard = OwnerComp.GetBlackboardComponent();
	if (Blackboard == nullptr)
	{
		return;
	}

	AAIController* AIOwner = OwnerComp.GetAIOwner();
	APawn* OwnerPawn = AIOwner ? AIOwner->GetPawn() : nullptr;

	// ------------------------------------------------------------------
	// 1) 找响应源
	// ------------------------------------------------------------------
	UPressureResponseComponent* ResponseComponent = nullptr;
	if (bUseResponseComponent)
	{
		if (AIOwner != nullptr)
		{
			ResponseComponent = AIOwner->FindComponentByClass<UPressureResponseComponent>();
		}
		if (ResponseComponent == nullptr && OwnerPawn != nullptr)
		{
			ResponseComponent = OwnerPawn->FindComponentByClass<UPressureResponseComponent>();
		}
	}

	// ------------------------------------------------------------------
	// 2) 找被观察玩家
	// ------------------------------------------------------------------
	APawn* TrackedPawn = nullptr;
	if (!TrackedPawnBlackboardKey.IsNone())
	{
		TrackedPawn = Cast<APawn>(Blackboard->GetValueAsObject(TrackedPawnBlackboardKey));
	}
	if (TrackedPawn == nullptr && ResponseComponent != nullptr)
	{
		TrackedPawn = ResponseComponent->ResolveTrackedPawn();
	}

	UPressureDirectorSubsystem* Director = UPressureDirectorSubsystem::Get(this);

	if (TrackedPawn == nullptr && Director != nullptr && ResponseComponent == nullptr)
	{
		TrackedPawn = Director->GetPrimaryTrackedPawn();
	}

	// ------------------------------------------------------------------
	// 3) 取响应 + 标量
	// ------------------------------------------------------------------
	FPressureResponse Response;
	float Tension = 0.5f;
	float Confidence = 0.0f;
	int32 BandIndex = 0;

	if (ResponseComponent != nullptr)
	{
		ResponseComponent->RefreshResponse();
		Response = ResponseComponent->GetResponse();
		Tension = ResponseComponent->GetCachedTension();
		Confidence = Response.Confidence;
		BandIndex = Response.BandIndex;
	}
	else if (Director != nullptr && TrackedPawn != nullptr)
	{
		Response = Director->GetResponseFor(TrackedPawn);
		Confidence = Response.Confidence;
		BandIndex = Response.BandIndex;

		if (const FPressureState* State = Director->GetState(TrackedPawn))
		{
			Tension = State->Tension;
		}
	}

	// ------------------------------------------------------------------
	// 4) 写黑板（键留空则跳过）
	// ------------------------------------------------------------------
	if (bWriteMultipliers)
	{
		for (int32 ParamIndex = 0; ParamIndex < FPressureResponse::NumParams; ++ParamIndex)
		{
			const FName KeyName = BlackboardKeys.GetParamKey(ParamIndex);
			if (!KeyName.IsNone())
			{
				Blackboard->SetValueAsFloat(KeyName, Response.GetByIndex(ParamIndex));
			}
		}
	}

	if (bWriteScalars)
	{
		if (!BlackboardKeys.Tension.IsNone())
		{
			Blackboard->SetValueAsFloat(BlackboardKeys.Tension, Tension);
		}
		if (!BlackboardKeys.Confidence.IsNone())
		{
			Blackboard->SetValueAsFloat(BlackboardKeys.Confidence, Confidence);
		}
		if (!BlackboardKeys.BandIndex.IsNone())
		{
			Blackboard->SetValueAsFloat(BlackboardKeys.BandIndex, static_cast<float>(BandIndex));
		}
	}
}
