// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonPlayerController.h"
#include "EXPlayerController.generated.h"

class UUserWidget;

/**
 *  Basic PlayerController class for a third person game
 *  Manages input mappings
 *
 *  基类 ACommonPlayerController : AModularPlayerController——
 *  ①ReceivedPlayer 里广播 OnPlayerControllerSet(UI Policy 创建根布局的唯一触发,
 *    缺它则 RootViewportLayouts 恒空,"找不到根布局",已踩坑验证);
 *  ②保留 Modular 行为(发 GameActorReady,体验的 AddWidget 动作靠它)。
 *  注意 ACommonPlayerController 是 MinimalAPI:跨模块继承只用于虚函数覆写。
 */
UCLASS(abstract)
class AEXPlayerController : public ACommonPlayerController
{
	GENERATED_BODY()
	
protected:

	/** Mobile controls widget to spawn */
	UPROPERTY(EditAnywhere, Category="Input|Touch Controls")
	TSubclassOf<UUserWidget> MobileControlsWidgetClass;

	/** Pointer to the mobile controls widget */
	UPROPERTY()
	TObjectPtr<UUserWidget> MobileControlsWidget;

	/** Gameplay initialization */
	virtual void BeginPlay() override;

	/** Returns true if the player should use UMG touch controls */
	bool ShouldUseTouchControls() const;

};
