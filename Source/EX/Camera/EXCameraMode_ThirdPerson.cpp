// EX 3C Camera — 第三人称自由探索模式实现
#include "Camera/EXCameraMode_ThirdPerson.h"

#include "Engine/World.h"
#include "CollisionQueryParams.h"
#include "GameFramework/Actor.h"

UEXCameraMode_ThirdPerson::UEXCameraMode_ThirdPerson()
{
	FieldOfView = 80.f;
	BlendTime = 0.25f;
	ViewPitchMin = -65.f;
	ViewPitchMax = 60.f;
}

void UEXCameraMode_ThirdPerson::UpdateView(float DeltaTime)
{
	const FVector PivotLocation = GetPivotLocation();
	FRotator PivotRotation = GetPivotRotation();
	PivotRotation.Pitch = FMath::ClampAngle(PivotRotation.Pitch, ViewPitchMin, ViewPitchMax);

	const FVector DesiredLocation = PivotLocation + PivotRotation.RotateVector(TargetOffset);
	const FVector FinalLocation = bDoCollisionTest
		? ApplyCollisionAvoidance(PivotLocation, DesiredLocation, DeltaTime)
		: DesiredLocation;

	View.Location = FinalLocation;
	View.Rotation = PivotRotation;
	View.ControlRotation = PivotRotation;
	View.FieldOfView = FieldOfView;
}

FVector UEXCameraMode_ThirdPerson::ApplyCollisionAvoidance(const FVector& PivotLocation, const FVector& DesiredLocation, float DeltaTime)
{
	const AActor* TargetActor = GetTargetActor();
	const UWorld* World = TargetActor ? TargetActor->GetWorld() : nullptr;
	if (!World)
	{
		CurrentArmFraction = 1.f;
		return DesiredLocation;
	}

	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(EXCameraProbe), /*bTraceComplex=*/false, TargetActor);
	FHitResult Hit;
	const bool bHit = World->SweepSingleByChannel(
		Hit,
		PivotLocation,
		DesiredLocation,
		FQuat::Identity,
		ECC_Camera,
		FCollisionShape::MakeSphere(ProbeRadius),
		QueryParams);

	const float TargetFraction = bHit ? FMath::Clamp(Hit.Time, 0.05f, 1.f) : 1.f;

	// 被遮挡时瞬时缩进避免穿墙；脱离遮挡后按 PullOutInterpSpeed 平滑恢复
	if (TargetFraction < CurrentArmFraction || PullOutInterpSpeed <= 0.f)
	{
		CurrentArmFraction = TargetFraction;
	}
	else
	{
		CurrentArmFraction = FMath::FInterpTo(CurrentArmFraction, TargetFraction, DeltaTime, PullOutInterpSpeed);
	}

	return FMath::Lerp(PivotLocation, DesiredLocation, CurrentArmFraction);
}
