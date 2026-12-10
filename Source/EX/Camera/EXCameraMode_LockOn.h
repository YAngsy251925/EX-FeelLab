// EX 3C Camera — 锁定构图模式（与 UFeelFocusComponent 目标感知解耦协作）
#pragma once

#include "CoreMinimal.h"
#include "Camera/EXCameraMode_ThirdPerson.h"
#include "EXCameraMode_LockOn.generated.h"

/**
 * 锁定相机模式：
 *   · 只读 UFeelFocusComponent 的目标点（FocusPoint），自己不负责选敌/切敌
 *   · 保留软锁核心体验：玩家未操控视角时按 FollowDegPerSec 平滑对准目标；
 *     检测到玩家主动动视角（> PlayerOverrideDeltaDeg）立刻让权并维持 PlayerControlHoldSeconds 迟滞
 *   · 俯仰角钳制在 [LockPitchMin, LockPitchMax]，防止贴身战斗把镜头压入地面或掀到头顶
 */
UCLASS(Blueprintable)
class EX_API UEXCameraMode_LockOn : public UEXCameraMode_ThirdPerson
{
	GENERATED_BODY()

public:
	UEXCameraMode_LockOn();

	/** 软锁平滑追踪角速度（度/秒） */
	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|LockOn", meta = (ClampMin = "10.0"))
	float FollowDegPerSec = 240.f;

	/** 玩家接管判据：当前 ControlRotation 偏离上次写入值超过该角度即判定玩家主动推视角 */
	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|LockOn", meta = (ClampMin = "0.0"))
	float PlayerOverrideDeltaDeg = 0.05f;

	/** 玩家接管后保持让权时长（秒），防鼠标微停时相机来回拉扯 */
	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|LockOn", meta = (ClampMin = "0.0"))
	float PlayerControlHoldSeconds = 0.25f;

	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|LockOn")
	float LockPitchMin = -55.f;

	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|LockOn")
	float LockPitchMax = 25.f;

protected:
	virtual void UpdateView(float DeltaTime) override;

private:
	FRotator LastWrittenControlRot = FRotator::ZeroRotator;
	bool bHasLastWritten = false;
	double PlayerControlUntil = 0.0;
};
