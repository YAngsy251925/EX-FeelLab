// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "GameFeaturePluginOperationResult.h"
#include "EXExperienceManagerComponent.generated.h"

class UEXExperienceDefinition;

DECLARE_LOG_CATEGORY_EXTERN(LogEXExperience, Log, All);

/** 体验加载完成的委托(参照 Lyra 三档优先级) */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnEXExperienceLoaded, const UEXExperienceDefinition* /*Experience*/);

enum class EEXExperienceLoadState : uint8
{
	Unloaded,
	Loading,
	LoadingGameFeatures,
	ExecutingActions,
	Loaded,
	Deactivating
};

/**
 * 体验管理组件(参照 ULyraExperienceManagerComponent),挂在 AEXGameState 上。
 *
 * 流水线:SetCurrentExperience(资产类登记)→ StartExperienceLoad(按 NetMode 流送
 * PrimaryAsset bundle)→ OnExperienceLoadComplete → LoadAndActivateGameFeaturePlugin
 * (体验/动作集声明的插件)→ OnExperienceFullLoadCompleted(依次执行
 * Registering/Loading/Activating 动作)→ 三档广播 OnExperienceLoaded。
 *
 * CurrentExperience 是 replicated 属性:服务器指定体验,客户端 OnRep 触发同样的加载。
 * 服务器/客户端各自独立执行整条流水线(动作按 WorldContext 隔离,PIE 双端不串)。
 */
UCLASS(BlueprintType)
class EX_API UEXExperienceManagerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UEXExperienceManagerComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** 登记要加载的体验(收 UClass*,内部校验是 UEXExperienceDefinition 子类并取其 CDO;只允许设置一次) */
	void SetCurrentExperience(UClass* ExperienceClass);

	/** 已加载则立即执行,否则挂起等待(三档保证广播顺序:高 → 普通 → 低) */
	void CallOrRegister_OnExperienceLoaded_HighPriority(FOnEXExperienceLoaded::FDelegate&& Delegate);
	void CallOrRegister_OnExperienceLoaded(FOnEXExperienceLoaded::FDelegate&& Delegate);
	void CallOrRegister_OnExperienceLoaded_LowPriority(FOnEXExperienceLoaded::FDelegate&& Delegate);

	const UEXExperienceDefinition* GetCurrentExperienceChecked() const;
	bool IsExperienceLoaded() const;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

protected:
	UFUNCTION()
	void OnRep_CurrentExperience();

	void StartExperienceLoad();
	void OnExperienceLoadComplete();
	void OnGameFeaturePluginLoadComplete(const UE::GameFeatures::FResult& Result);
	void OnExperienceFullLoadCompleted();
	void OnActionDeactivationCompleted();
	void OnAllActionsDeactivated();

private:
	UPROPERTY(ReplicatedUsing = OnRep_CurrentExperience)
	TObjectPtr<const UEXExperienceDefinition> CurrentExperience;

	EEXExperienceLoadState LoadState = EEXExperienceLoadState::Unloaded;

	TArray<FString> GameFeaturePluginURLs;
	int32 NumGameFeaturePluginsLoading = 0;
	int32 NumObservedPausers = 0;
	int32 NumExpectedPausers = INDEX_NONE;

	FOnEXExperienceLoaded OnExperienceLoaded_HighPriority;
	FOnEXExperienceLoaded OnExperienceLoaded;
	FOnEXExperienceLoaded OnExperienceLoaded_LowPriority;
};
