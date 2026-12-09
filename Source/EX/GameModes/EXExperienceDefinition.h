// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "GameFeatureAction.h"
#include "EXExperienceDefinition.generated.h"

/**
 * 可复用的动作集(参照 ULyraExperienceActionSet):一批 GameFeatureAction + 插件列表,
 * 供多个体验资产引用,避免重复配置。
 */
UCLASS(BlueprintType)
class EX_API UEXExperienceActionSet : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 该动作集需要激活的 GameFeature 插件名 */
	UPROPERTY(EditDefaultsOnly, Category = "Gameplay")
	TArray<FString> GameFeaturesToEnable;

	/** 动作集包含的 GameFeatureAction(Instanced:实例内联保存在资产里) */
	UPROPERTY(EditDefaultsOnly, Instanced, Category = "Actions")
	TArray<TObjectPtr<UGameFeatureAction>> Actions;
};

/**
 * EX 体验资产(参照 ULyraExperienceDefinition):"一种玩法"的完整数据定义。
 * HUD/角色/输入等全部通过 Actions 里的 GameFeatureAction 配置,地图不硬引用任何玩法内容。
 * 主资产类型 EXExperienceDefinition(见 DefaultGame.ini AssetManagerSettings),
 * 资产放在 /Game/System/Experiences/。
 */
UCLASS(BlueprintType)
class EX_API UEXExperienceDefinition : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 体验需要激活的 GameFeature 插件名(如玩法内容插件) */
	UPROPERTY(EditDefaultsOnly, Category = "Gameplay")
	TArray<FString> GameFeaturesToEnable;

	/** 体验自身的动作(推 HUD、加输入绑定、加组件……) */
	UPROPERTY(EditDefaultsOnly, Instanced, Category = "Actions")
	TArray<TObjectPtr<UGameFeatureAction>> Actions;

	/** 复用的动作集 */
	UPROPERTY(EditDefaultsOnly, Category = "Gameplay")
	TArray<TObjectPtr<UEXExperienceActionSet>> ActionSets;
};
