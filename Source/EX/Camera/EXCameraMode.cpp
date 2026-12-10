// EX 3C Camera — 相机模式基类与权重混合栈实现
#include "Camera/EXCameraMode.h"

#include "Camera/EXCameraComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "Components/CapsuleComponent.h"

UEXCameraMode::UEXCameraMode()
{
}

UEXCameraComponent* UEXCameraMode::GetEXCameraComponent() const
{
	return Cast<UEXCameraComponent>(GetOuter());
}

AActor* UEXCameraMode::GetTargetActor() const
{
	if (const UEXCameraComponent* CameraComp = GetEXCameraComponent())
	{
		return CameraComp->GetTargetActor();
	}
	return nullptr;
}

void UEXCameraMode::UpdateCameraMode(float DeltaTime)
{
	UpdateView(DeltaTime);
	UpdateBlending(DeltaTime);
}

void UEXCameraMode::SetBlendWeight(float Weight)
{
	BlendWeight = FMath::Clamp(Weight, 0.f, 1.f);

	const float InvExponent = (BlendExponent > 0.f) ? (1.f / BlendExponent) : 1.f;
	switch (BlendFunction)
	{
	case EEXCameraModeBlendFunction::Linear:
		BlendAlpha = BlendWeight;
		break;
	case EEXCameraModeBlendFunction::EaseIn:
		BlendAlpha = FMath::InterpEaseIn(0.f, 1.f, BlendWeight, InvExponent);
		break;
	case EEXCameraModeBlendFunction::EaseOut:
		BlendAlpha = FMath::InterpEaseOut(0.f, 1.f, BlendWeight, InvExponent);
		break;
	case EEXCameraModeBlendFunction::EaseInOut:
		BlendAlpha = FMath::InterpEaseInOut(0.f, 1.f, BlendWeight, InvExponent);
		break;
	default:
		BlendAlpha = BlendWeight;
		break;
	}
}

FVector UEXCameraMode::GetPivotLocation() const
{
	const AActor* TargetActor = GetTargetActor();
	if (!TargetActor)
	{
		return FVector::ZeroVector;
	}

	if (const ACharacter* TargetChar = Cast<ACharacter>(TargetActor))
	{
		if (const UCapsuleComponent* Capsule = TargetChar->GetCapsuleComponent())
		{
			return TargetChar->GetActorLocation() + FVector(0.f, 0.f, Capsule->GetScaledCapsuleHalfHeight() * 0.65f);
		}
	}

	if (const APawn* TargetPawn = Cast<APawn>(TargetActor))
	{
		return TargetPawn->GetPawnViewLocation();
	}

	return TargetActor->GetActorLocation();
}

FRotator UEXCameraMode::GetPivotRotation() const
{
	const AActor* TargetActor = GetTargetActor();
	if (!TargetActor)
	{
		return FRotator::ZeroRotator;
	}

	if (const APawn* TargetPawn = Cast<APawn>(TargetActor))
	{
		return TargetPawn->GetViewRotation();
	}

	return TargetActor->GetActorRotation();
}

void UEXCameraMode::UpdateView(float DeltaTime)
{
	const FVector PivotLocation = GetPivotLocation();
	FRotator PivotRotation = GetPivotRotation();
	PivotRotation.Pitch = FMath::ClampAngle(PivotRotation.Pitch, ViewPitchMin, ViewPitchMax);

	View.Location = PivotLocation;
	View.Rotation = PivotRotation;
	View.ControlRotation = View.Rotation;
	View.FieldOfView = FieldOfView;
}

void UEXCameraMode::UpdateBlending(float DeltaTime)
{
	if (BlendTime > 0.f)
	{
		BlendAlpha += (DeltaTime / BlendTime);
		BlendAlpha = FMath::Min(BlendAlpha, 1.f);
	}
	else
	{
		BlendAlpha = 1.f;
	}

	const float Exponent = (BlendExponent > 0.f) ? BlendExponent : 1.f;
	switch (BlendFunction)
	{
	case EEXCameraModeBlendFunction::Linear:
		BlendWeight = BlendAlpha;
		break;
	case EEXCameraModeBlendFunction::EaseIn:
		BlendWeight = FMath::InterpEaseIn(0.f, 1.f, BlendAlpha, Exponent);
		break;
	case EEXCameraModeBlendFunction::EaseOut:
		BlendWeight = FMath::InterpEaseOut(0.f, 1.f, BlendAlpha, Exponent);
		break;
	case EEXCameraModeBlendFunction::EaseInOut:
		BlendWeight = FMath::InterpEaseInOut(0.f, 1.f, BlendAlpha, Exponent);
		break;
	default:
		BlendWeight = BlendAlpha;
		break;
	}
}

// ============================================================================
// UEXCameraModeStack
// ============================================================================

UEXCameraModeStack::UEXCameraModeStack()
{
	bIsActive = true;
}

void UEXCameraModeStack::ActivateStack()
{
	bIsActive = true;
}

void UEXCameraModeStack::DeactivateStack()
{
	bIsActive = false;
}

UEXCameraMode* UEXCameraModeStack::GetCameraModeInstance(TSubclassOf<UEXCameraMode> CameraModeClass)
{
	if (!CameraModeClass)
	{
		return nullptr;
	}

	for (UEXCameraMode* Existing : CameraModeInstances)
	{
		if (Existing && Existing->GetClass() == CameraModeClass)
		{
			return Existing;
		}
	}

	// Outer 设为 UEXCameraComponent（若 Stack 的 Outer 是 CameraComponent），方便模式反查组件与 TargetActor
	UObject* ModeOuter = GetOuter() ? GetOuter() : static_cast<UObject*>(this);
	UEXCameraMode* NewMode = NewObject<UEXCameraMode>(ModeOuter, CameraModeClass, NAME_None, RF_Transient);
	CameraModeInstances.Add(NewMode);
	return NewMode;
}

void UEXCameraModeStack::PushCameraMode(TSubclassOf<UEXCameraMode> CameraModeClass)
{
	if (!CameraModeClass)
	{
		return;
	}

	UEXCameraMode* CameraMode = GetCameraModeInstance(CameraModeClass);
	if (!CameraMode)
	{
		return;
	}

	const int32 StackSize = CameraModeStack.Num();
	if (StackSize > 0 && CameraModeStack[0] == CameraMode)
	{
		// 已在栈顶，无需重推
		return;
	}

	// 如果该模式已在栈中（例如快速切回上一模式），按剩余层贡献反算它的起始权重，保证无缝接续不跳变
	int32 ExistingStackIndex = INDEX_NONE;
	float ExistingStackContribution = 1.f;
	for (int32 Index = 0; Index < StackSize; ++Index)
	{
		if (CameraModeStack[Index] == CameraMode)
		{
			ExistingStackIndex = Index;
			ExistingStackContribution *= CameraMode->GetBlendWeight();
			break;
		}
		else
		{
			ExistingStackContribution *= (1.f - CameraModeStack[Index]->GetBlendWeight());
		}
	}

	if (ExistingStackIndex != INDEX_NONE)
	{
		CameraModeStack.RemoveAt(ExistingStackIndex);
	}
	else
	{
		ExistingStackContribution = 0.f;
	}

	const bool bShouldBlend = (CameraMode->GetBlendTime() > 0.f) && (CameraModeStack.Num() > 0);
	const float BlendWeight = bShouldBlend ? ExistingStackContribution : 1.f;
	CameraMode->SetBlendWeight(BlendWeight);

	CameraModeStack.Insert(CameraMode, 0);
	// 栈底模式恒为权重 1.0，作为混合的基准底层
	CameraModeStack.Last()->SetBlendWeight(1.f);
}

bool UEXCameraModeStack::EvaluateStack(float DeltaTime, FEXCameraModeView& OutCameraModeView)
{
	if (!bIsActive || CameraModeStack.Num() == 0)
	{
		return false;
	}

	UpdateStack(DeltaTime);
	BlendStack(OutCameraModeView);
	return true;
}

void UEXCameraModeStack::UpdateStack(float DeltaTime)
{
	const int32 StackSize = CameraModeStack.Num();
	if (StackSize <= 0)
	{
		return;
	}

	int32 RemoveCount = 0;
	int32 RemoveIndex = INDEX_NONE;

	for (int32 StackIndex = 0; StackIndex < StackSize; ++StackIndex)
	{
		UEXCameraMode* CameraMode = CameraModeStack[StackIndex];
		if (!CameraMode)
		{
			continue;
		}

		CameraMode->UpdateCameraMode(DeltaTime);

		// 某层完全不透明（权重 >= 1.0）后，其下方所有旧模式不再影响最终结果，直接裁剪
		if (CameraMode->GetBlendWeight() >= 1.f)
		{
			RemoveIndex = StackIndex + 1;
			RemoveCount = StackSize - RemoveIndex;
			break;
		}
	}

	if (RemoveCount > 0 && CameraModeStack.IsValidIndex(RemoveIndex))
	{
		CameraModeStack.RemoveAt(RemoveIndex, RemoveCount);
	}
}

void UEXCameraModeStack::BlendStack(FEXCameraModeView& OutCameraModeView) const
{
	const int32 StackSize = CameraModeStack.Num();
	if (StackSize <= 0)
	{
		return;
	}

	// 自底向上逐层混合，栈底作为基准，逐层叠加上层模式
	const UEXCameraMode* BottomMode = CameraModeStack[StackSize - 1];
	OutCameraModeView = BottomMode->GetCameraModeView();

	for (int32 StackIndex = StackSize - 2; StackIndex >= 0; --StackIndex)
	{
		const UEXCameraMode* CameraMode = CameraModeStack[StackIndex];
		if (CameraMode)
		{
			OutCameraModeView.Blend(CameraMode->GetCameraModeView(), CameraMode->GetBlendWeight());
		}
	}
}
