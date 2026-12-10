// EX 3C Camera — 战斗偏置模式（由 ASC State.Combat.Attacking 标签驱动）
#pragma once

#include "CoreMinimal.h"
#include "Camera/EXCameraMode_ThirdPerson.h"
#include "EXCameraMode_CombatBias.generated.h"

/**
 * 战斗偏置相机模式：
 * 当角色 ASC 持有 State.Combat.Attacking 时，由 UEXCameraComponent 自动推入栈顶：
 *   · 略微拉宽视野（默认 84°）并后退臂长以扩大动作空间感与敌我读招视野
 *   · 较快入栈（BlendTime=0.12s），收招后平滑回弹至基准探索/锁定视角
 */
UCLASS(Blueprintable)
class EX_API UEXCameraMode_CombatBias : public UEXCameraMode_ThirdPerson
{
	GENERATED_BODY()

public:
	UEXCameraMode_CombatBias();
};
