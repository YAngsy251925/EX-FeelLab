// EX 3C Camera — 第三人称自由探索模式（含防穿墙平滑回弹）
#pragma once

#include "CoreMinimal.h"
#include "Camera/EXCameraMode.h"
#include "EXCameraMode_ThirdPerson.generated.h"

/**
 * 第三人称基准相机模式：
 *   · 枢轴点 + 局部偏移（支持过肩偏移与臂长配置）
 *   · 球形防穿墙检测：遇到遮挡时瞬时缩进，脱离遮挡后按 PullOutInterpSpeed 平滑回弹，
 *     避免传统弹簧臂脱墙瞬间弹脸的观感。
 */
UCLASS(Blueprintable)
class EX_API UEXCameraMode_ThirdPerson : public UEXCameraMode
{
	GENERATED_BODY()

public:
	UEXCameraMode_ThirdPerson();

	/** 相机空间下的局部偏移（X = 后退距离负值，Y = 右肩偏置，Z = 抬高） */
	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|ThirdPerson")
	FVector TargetOffset = FVector(-340.f, 45.f, 25.f);

	/** 防穿墙球形探测半径（cm） */
	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|Collision", meta = (ClampMin = "1.0"))
	float ProbeRadius = 12.f;

	/** 脱离遮挡后臂长恢复的插值速度（0 = 瞬时恢复） */
	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|Collision", meta = (ClampMin = "0.0"))
	float PullOutInterpSpeed = 10.f;

	/** 是否启用防穿墙检测 */
	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|Collision")
	bool bDoCollisionTest = true;

protected:
	virtual void UpdateView(float DeltaTime) override;

	/** 防穿墙探测：向目标位置扫球，遮挡瞬时拉近、脱遮挡平滑拉远 */
	FVector ApplyCollisionAvoidance(const FVector& PivotLocation, const FVector& DesiredLocation, float DeltaTime);

private:
	float CurrentArmFraction = 1.f;
};
