// EX 3C Camera — 相机模式视图数据结构与混合函数
//
// 参考 Lyra CameraModeStack 范式：所有相机模式只输出纯数据 FEXCameraModeView，
// 由 FEXCameraModeStack 按权重混合后交给 UEXCameraComponent 唯一写入 POV，
// 杜绝多系统互相抢写 ControlRotation 或 SpringArm。
#pragma once

#include "CoreMinimal.h"
#include "EXCameraTypes.generated.h"

/** 相机模式权重混合曲线类型 */
UENUM(BlueprintType)
enum class EEXCameraModeBlendFunction : uint8
{
	Linear		UMETA(DisplayName = "线性"),
	EaseIn		UMETA(DisplayName = "缓入"),
	EaseOut		UMETA(DisplayName = "缓出"),
	EaseInOut	UMETA(DisplayName = "缓入缓出"),
};

/** 单个相机模式在单帧输出的视图快照 */
struct EX_API FEXCameraModeView
{
	FVector Location = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
	FRotator ControlRotation = FRotator::ZeroRotator;
	float FieldOfView = 80.f;

	/**
	 * 将 Other 按权重 OtherWeight ∈ [0, 1] 混合进当前视图。
	 * 旋转走归一化增量插值，避免 ±180° 跨越时出现绕远路跳变。
	 */
	void Blend(const FEXCameraModeView& Other, float OtherWeight)
	{
		if (OtherWeight <= 0.f)
		{
			return;
		}
		if (OtherWeight >= 1.f)
		{
			*this = Other;
			return;
		}

		Location = FMath::Lerp(Location, Other.Location, OtherWeight);

		const FRotator DeltaRotation = (Other.Rotation - Rotation).GetNormalized();
		Rotation = Rotation + (OtherWeight * DeltaRotation);

		const FRotator DeltaControlRotation = (Other.ControlRotation - ControlRotation).GetNormalized();
		ControlRotation = ControlRotation + (OtherWeight * DeltaControlRotation);

		FieldOfView = FMath::Lerp(FieldOfView, Other.FieldOfView, OtherWeight);
	}
};
