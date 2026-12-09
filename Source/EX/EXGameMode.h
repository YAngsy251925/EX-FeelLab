// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameModes/EXExperienceDefinition.h"
#include "ModularGameMode.h"
#include "EXGameMode.generated.h"

class AEXGameState;
class UEXExperienceManagerComponent;

/**
 * EX GameMode(参照 ALyraGameMode):不写玩法规则,只做三件事——
 * ①选定体验(URL 选项 Experience= 走 AssetManager 扫描表;项目设置的软类引用直接加载,不依赖扫描);
 * ②把体验类交给 GameState 上的 UEXExperienceManagerComponent;
 * ③订阅加载完成(当前仅日志;玩家生成门控待 PawnData 体系接入后补)。
 * 未配置任何体验时走原模板流程,体验系统待命,不影响既有地图。
 */
UCLASS(abstract)
class AEXGameMode : public AModularGameModeBase
{
	GENERATED_BODY()

public:
	AEXGameMode();

	//~AGameModeBase interface
	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void InitGameState() override;
	/**
	 * Feel Lab：可配置的默认 Pawn 覆盖。
	 * 之所以放在基类：BP_ThirdPersonGameMode 在关卡 WorldSettings 里被指定为 GameMode Override，
	 * 它的 CDO（DefaultPawnClass）无法通过 MCP 写入，只能由 C++ 基类在运行时决定。
	 * 开关读 DefaultEngine.ini 的 [FeelLab] UseWalkerPawn / WalkerPawnClass。
	 */
	virtual UClass* GetDefaultPawnClassForController_Implementation(AController* InController) override;
	/** 同理：PC_Locomotor 承载 Walker 的增强输入映射，不换控制器角色就不会动 */
	virtual APlayerController* SpawnPlayerController(ENetRole InRemoteRole, const FString& Options) override;
	//~End of AGameModeBase interface

protected:
	void HandleMatchAssignmentIfNotExpectingOne();
	void OnMatchAssignmentGiven(UClass* ExperienceClass, const FString& ExperienceIdSource);
};
