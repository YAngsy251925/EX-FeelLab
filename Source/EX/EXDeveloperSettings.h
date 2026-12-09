// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "EXDeveloperSettings.generated.h"

class UEXExperienceDefinition;

/**
 * EX 体验框架项目设置(Project Settings → Game → EX 体验框架)。
 * 默认体验用软类引用直接选蓝图资产(自带资产选择器,不依赖 AssetManager 扫描时机);
 * 运行时由 GameMode 经 UAssetManager::GetPrimaryAssetIdForPath 换算成 PrimaryAssetId。
 * 为空 = 体验系统待命(GameMode 走原模板流程,行为与无体验系统一致)。
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "EX 体验框架"))
class EX_API UEXDeveloperSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static UEXDeveloperSettings& Get() { return *GetMutableDefault<UEXDeveloperSettings>(); }

	/** 默认体验资产(GameMode 无 URL 选项 Experience= 时使用;为空则不加载任何体验) */
	UPROPERTY(EditAnywhere, config, Category = "体验")
	TSoftClassPtr<UEXExperienceDefinition> DefaultExperience;
};
