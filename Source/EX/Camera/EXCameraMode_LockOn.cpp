// EX 3C Camera — 锁定构图模式实现
#include "Camera/EXCameraMode_LockOn.h"

#include "Feel/Combat/FeelFocusComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"

UEXCameraMode_LockOn::UEXCameraMode_LockOn()
{
	TargetOffset = FVector(-360.f, 55.f, 35.f);
	FieldOfView = 78.f;
	BlendTime = 0.20f;
}

void UEXCameraMode_LockOn::UpdateView(float DeltaTime)
{
	AActor* TargetActor = GetTargetActor();
	APawn* OwnerPawn = Cast<APawn>(TargetActor);
	APlayerController* PC = OwnerPawn ? Cast<APlayerController>(OwnerPawn->GetController()) : nullptr;
	const UFeelFocusComponent* Focus = TargetActor ? TargetActor->FindComponentByClass<UFeelFocusComponent>() : nullptr;

	const FVector PivotLocation = GetPivotLocation();
	FRotator CurrentControlRot = PC ? PC->GetControlRotation() : GetPivotRotation();

	// 若处于锁定态且由 CameraMode 接管软锁：检测玩家是否主动动过镜头
	if (Focus && Focus->IsLocked() && PC)
	{
		const double Now = FPlatformTime::Seconds();
		if (bHasLastWritten)
		{
			const FRotator Delta = (CurrentControlRot - LastWrittenControlRot).GetNormalized();
			if (FMath::Abs(Delta.Yaw) > PlayerOverrideDeltaDeg || FMath::Abs(Delta.Pitch) > PlayerOverrideDeltaDeg)
			{
				PlayerControlUntil = Now + PlayerControlHoldSeconds;
			}
		}

		if (Now >= PlayerControlUntil)
		{
			const FVector ToTarget = Focus->GetFocusPoint() - PivotLocation;
			if (!ToTarget.IsNearlyZero())
			{
				FRotator DesiredRot = ToTarget.Rotation();
				DesiredRot.Pitch = FMath::ClampAngle(DesiredRot.Pitch, LockPitchMin, LockPitchMax);
				DesiredRot.Roll = 0.f;

				CurrentControlRot = FMath::RInterpConstantTo(CurrentControlRot, DesiredRot, DeltaTime, FollowDegPerSec);
				CurrentControlRot.Pitch = FMath::ClampAngle(CurrentControlRot.Pitch, LockPitchMin, LockPitchMax);
				CurrentControlRot.Roll = 0.f;
				PC->SetControlRotation(CurrentControlRot);
			}
		}

		LastWrittenControlRot = CurrentControlRot;
		bHasLastWritten = true;
	}
	else
	{
		bHasLastWritten = false;
	}

	CurrentControlRot.Pitch = FMath::ClampAngle(CurrentControlRot.Pitch, ViewPitchMin, ViewPitchMax);
	const FVector DesiredLocation = PivotLocation + CurrentControlRot.RotateVector(TargetOffset);
	const FVector FinalLocation = bDoCollisionTest
		? ApplyCollisionAvoidance(PivotLocation, DesiredLocation, DeltaTime)
		: DesiredLocation;

	View.Location = FinalLocation;
	View.Rotation = CurrentControlRot;
	View.ControlRotation = CurrentControlRot;
	View.FieldOfView = FieldOfView;
}
