// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/GameStateBase.h"
#include "EXGameState.generated.h"

class UEXExperienceManagerComponent;

/**
 * EX GameState:承载体验管理组件(服务器定体验 → rep 同步 → 客户端 OnRep 加载)。
 */
UCLASS()
class EX_API AEXGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	AEXGameState();

	UEXExperienceManagerComponent* GetExperienceComponent() const { return ExperienceComponent; }

private:
	UPROPERTY(VisibleAnywhere, Category = "EX")
	TObjectPtr<UEXExperienceManagerComponent> ExperienceComponent;
};
