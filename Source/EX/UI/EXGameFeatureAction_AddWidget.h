// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommonActivatableWidget.h"
#include "GameModes/EXGameFeatureAction_WorldActionBase.h"
#include "UIExtensionSystem.h"

#include "EXGameFeatureAction_AddWidget.generated.h"

struct FWorldContext;
struct FComponentRequestHandle;

/** 一条推入层栈的布局请求(参照 Lyra FLyraHUDLayoutRequest) */
USTRUCT()
struct FEXHUDLayoutRequest
{
	GENERATED_BODY()

	// 要推入的布局 widget 类
	UPROPERTY(EditAnywhere, Category = UI, meta = (AssetBundles = "Client"))
	TSoftClassPtr<UCommonActivatableWidget> LayoutClass;

	// 目标层(EXUITags 的 UI.Layer.*)
	UPROPERTY(EditAnywhere, Category = UI, meta = (Categories = "UI.Layer"))
	FGameplayTag LayerID;
};

/** 一条注册到 UIExtension 槽位的 HUD 元素(参照 Lyra FLyraHUDElementEntry) */
USTRUCT()
struct FEXHUDElementEntry
{
	GENERATED_BODY()

	// 元素 widget 类
	UPROPERTY(EditAnywhere, Category = UI, meta = (AssetBundles = "Client"))
	TSoftClassPtr<UUserWidget> WidgetClass;

	// 布局内扩展点的槽位 tag
	UPROPERTY(EditAnywhere, Category = UI)
	FGameplayTag SlotID;
};

/**
 * Add Widgets 体验动作(参照 Lyra UGameFeatureAction_AddWidgets)。
 *
 * 体验加载 → 动作激活 → 向 GameFrameworkComponentManager 注册以 APlayerController
 * 为接收者的扩展处理器;PlayerController 就绪(ModularPlayerController 发 GameActorReady)
 * 或处理器注册时 PC 已存在(补发 ExtensionAdded)→ AddWidgets:
 *   - Layout:PushContentToLayer_ForPlayer 推入层栈;
 *   - Widgets:注册到 UIExtensionSubsystem 的槽位 tag,由布局内扩展点消费。
 * 体验停用 / PC 销毁 → 对称拆除。
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Add Widgets"))
class UEXGameFeatureAction_AddWidgets final : public UEXGameFeatureAction_WorldActionBase
{
	GENERATED_BODY()

public:
	virtual void OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context) override;
#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif

private:
	UPROPERTY(EditAnywhere, Category = UI, meta = (TitleProperty = "{LayerID} -> {LayoutClass}"))
	TArray<FEXHUDLayoutRequest> Layout;

	UPROPERTY(EditAnywhere, Category = UI, meta = (TitleProperty = "{SlotID} -> {WidgetClass}"))
	TArray<FEXHUDElementEntry> Widgets;

private:
	struct FPerActorData
	{
		TArray<TWeakObjectPtr<UCommonActivatableWidget>> LayoutsAdded;
		TArray<FUIExtensionHandle> ExtensionHandles;
	};

	struct FPerContextData
	{
		TArray<TSharedPtr<FComponentRequestHandle>> ComponentRequests;
		TMap<FObjectKey, FPerActorData> ActorData;
	};

	TMap<FGameFeatureStateChangeContext, FPerContextData> ContextData;

	virtual void AddToWorld(const FWorldContext& WorldContext, const FGameFeatureStateChangeContext& ChangeContext) override;

	void Reset(FPerContextData& ActiveData);
	void HandleActorExtension(AActor* Actor, FName EventName, FGameFeatureStateChangeContext ChangeContext);
	void AddWidgets(AActor* Actor, FPerContextData& ActiveData);
	void RemoveWidgets(AActor* Actor, FPerContextData& ActiveData);
};
