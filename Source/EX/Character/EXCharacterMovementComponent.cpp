// EX 3C Character — 策略栈驱动的自定义角色移动组件实现
#include "Character/EXCharacterMovementComponent.h"

UEXCharacterMovementComponent::UEXCharacterMovementComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	BasePolicy.RotationPolicy = EEXRotationPolicy::OrientToMovement;
	BasePolicy.RotationRateYaw = 500.f;
	BasePolicy.MaxSpeedScale = 1.f;
	BasePolicy.bAllowMoveInput = true;
	ActivePolicy = BasePolicy;

	bOrientRotationToMovement = true;
	bUseControllerDesiredRotation = false;
	RotationRate = FRotator(0.f, BasePolicy.RotationRateYaw, 0.f);
}

void UEXCharacterMovementComponent::PushMovementPolicy(FName SourceName, const FEXMovementPolicy& Policy, int32 Priority)
{
	if (SourceName.IsNone())
	{
		return;
	}

	const uint64 Seq = NextOrderSeq++;
	for (FEXMovementPolicyEntry& Entry : PolicyStack)
	{
		if (Entry.SourceName == SourceName)
		{
			Entry.Policy = Policy;
			Entry.Priority = Priority;
			Entry.OrderSeq = Seq;
			ResolveActivePolicy();
			return;
		}
	}

	FEXMovementPolicyEntry NewEntry;
	NewEntry.SourceName = SourceName;
	NewEntry.Priority = Priority;
	NewEntry.OrderSeq = Seq;
	NewEntry.Policy = Policy;
	PolicyStack.Add(NewEntry);

	ResolveActivePolicy();
}

bool UEXCharacterMovementComponent::PopMovementPolicy(FName SourceName)
{
	const int32 Removed = PolicyStack.RemoveAll([SourceName](const FEXMovementPolicyEntry& Entry)
	{
		return Entry.SourceName == SourceName;
	});

	if (Removed > 0)
	{
		ResolveActivePolicy();
		return true;
	}
	return false;
}

bool UEXCharacterMovementComponent::HasMovementPolicy(FName SourceName) const
{
	for (const FEXMovementPolicyEntry& Entry : PolicyStack)
	{
		if (Entry.SourceName == SourceName)
		{
			return true;
		}
	}
	return false;
}

void UEXCharacterMovementComponent::ResolveActivePolicy()
{
	if (PolicyStack.Num() == 0)
	{
		ActivePolicy = BasePolicy;
	}
	else
	{
		const FEXMovementPolicyEntry* Best = &PolicyStack[0];
		for (int32 Index = 1; Index < PolicyStack.Num(); ++Index)
		{
			const FEXMovementPolicyEntry& Candidate = PolicyStack[Index];
			if (Candidate.Priority > Best->Priority
				|| (Candidate.Priority == Best->Priority && Candidate.OrderSeq > Best->OrderSeq))
			{
				Best = &Candidate;
			}
		}
		ActivePolicy = Best->Policy;
	}

	// 单一写入者：同步更新 CMC 标志与角速度，避免外部再零散覆写
	switch (ActivePolicy.RotationPolicy)
	{
	case EEXRotationPolicy::OrientToMovement:
		bOrientRotationToMovement = true;
		bUseControllerDesiredRotation = false;
		break;
	case EEXRotationPolicy::ControllerDesired:
		bOrientRotationToMovement = false;
		bUseControllerDesiredRotation = true;
		break;
	case EEXRotationPolicy::Locked:
		bOrientRotationToMovement = false;
		bUseControllerDesiredRotation = false;
		break;
	}

	RotationRate.Yaw = FMath::Max(0.f, ActivePolicy.RotationRateYaw);
}

void UEXCharacterMovementComponent::PhysicsRotation(float DeltaTime)
{
	// 显式锁向策略：无论动画是否勾选 RootMotion，直接早退不旋转
	if (ActivePolicy.RotationPolicy == EEXRotationPolicy::Locked)
	{
		return;
	}

	Super::PhysicsRotation(DeltaTime);
}

float UEXCharacterMovementComponent::GetMaxSpeed() const
{
	return Super::GetMaxSpeed() * FMath::Max(0.f, ActivePolicy.MaxSpeedScale);
}

FVector UEXCharacterMovementComponent::ScaleInputAcceleration(const FVector& InputAcceleration) const
{
	if (!ActivePolicy.bAllowMoveInput)
	{
		return FVector::ZeroVector;
	}
	return Super::ScaleInputAcceleration(InputAcceleration);
}
