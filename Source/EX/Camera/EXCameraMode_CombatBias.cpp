// EX 3C Camera — 战斗偏置模式实现
#include "Camera/EXCameraMode_CombatBias.h"

UEXCameraMode_CombatBias::UEXCameraMode_CombatBias()
{
	TargetOffset = FVector(-375.f, 50.f, 30.f);
	FieldOfView = 84.f;
	BlendTime = 0.12f;
	BlendFunction = EEXCameraModeBlendFunction::EaseOut;
}
