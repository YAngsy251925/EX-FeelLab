// EX 3C Camera — 统一相机组件实现
#include "Camera/EXCameraComponent.h"

#include "Camera/EXCameraMode.h"
#include "Camera/EXCameraMode_ThirdPerson.h"
#include "Camera/EXCameraMode_LockOn.h"
#include "Feel/Combat/FeelFocusComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

UEXCameraComponent::UEXCameraComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	DefaultCameraMode = UEXCameraMode_ThirdPerson::StaticClass();
	LockOnCameraMode = UEXCameraMode_LockOn::StaticClass();
}

void UEXCameraComponent::OnRegister()
{
	Super::OnRegister();

	if (!CameraModeStack)
	{
		CameraModeStack = NewObject<UEXCameraModeStack>(this);
	}
}

void UEXCameraComponent::UpdateCameraModes()
{
	if (!CameraModeStack || !CameraModeStack->IsStackActivate())
	{
		return;
	}

	TSubclassOf<UEXCameraMode> DesiredMode = nullptr;

	if (DetermineCameraModeDelegate.IsBound())
	{
		DesiredMode = DetermineCameraModeDelegate.Execute();
	}

	if (!DesiredMode)
	{
		// 默认按锁定感知自动切模式（Free <-> LockOn）
		const AActor* Target = GetTargetActor();
		const UFeelFocusComponent* Focus = Target ? Target->FindComponentByClass<UFeelFocusComponent>() : nullptr;
		if (Focus && Focus->IsLocked() && LockOnCameraMode)
		{
			DesiredMode = LockOnCameraMode;
		}
		else
		{
			DesiredMode = DefaultCameraMode;
		}
	}

	if (DesiredMode)
	{
		CameraModeStack->PushCameraMode(DesiredMode);
	}
}

void UEXCameraComponent::GetCameraView(float DeltaTime, FMinimalViewInfo& DesiredView)
{
	if (!CameraModeStack)
	{
		Super::GetCameraView(DeltaTime, DesiredView);
		return;
	}

	UpdateCameraModes();

	FEXCameraModeView CameraModeView;
	if (!CameraModeStack->EvaluateStack(DeltaTime, CameraModeView))
	{
		Super::GetCameraView(DeltaTime, DesiredView);
		return;
	}

	// 将最终 POV 写回组件世界变换与 DesiredView（本组件为唯一写入者）
	SetWorldLocationAndRotation(CameraModeView.Location, CameraModeView.Rotation);
	FieldOfView = CameraModeView.FieldOfView;

	DesiredView.Location = CameraModeView.Location;
	DesiredView.Rotation = CameraModeView.Rotation;
	DesiredView.FOV = CameraModeView.FieldOfView;
	DesiredView.OrthoWidth = OrthoWidth;
	DesiredView.OrthoNearClipPlane = OrthoNearClipPlane;
	DesiredView.OrthoFarClipPlane = OrthoFarClipPlane;
	DesiredView.AspectRatio = AspectRatio;
	DesiredView.bConstrainAspectRatio = bConstrainAspectRatio;
	DesiredView.bUseFieldOfViewForLOD = bUseFieldOfViewForLOD;
	DesiredView.ProjectionMode = ProjectionMode;
	DesiredView.PostProcessBlendWeight = PostProcessBlendWeight;
	if (PostProcessBlendWeight > 0.f)
	{
		DesiredView.PostProcessSettings = PostProcessSettings;
	}
}
