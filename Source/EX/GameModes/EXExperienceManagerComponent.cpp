// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameModes/EXExperienceManagerComponent.h"

#include "Engine/AssetManager.h"
#include "Engine/World.h"
#include "AssetRegistry/AssetData.h"
#include "GameFeaturesSubsystemSettings.h"
#include "GameFeaturesSubsystem.h"
#include "GameModes/EXExperienceDefinition.h"
#include "HAL/IConsoleManager.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY(LogEXExperience);

// 控制台自检:EX.DumpPrimaryAssets [资产名]
// 列出 AssetManager 扫描表已收录的 EXExperienceDefinition 资产;带参数则探测单个 ID 是否收录。
// 用于回答"资产有没有被扫描表收录"——收录时能列出 (类型:名 → 路径),未收录则打 Warning。
static void DumpPrimaryAssets(const TArray<FString>& Args, UWorld* /*World*/)
{
	UAssetManager& AssetManager = UAssetManager::Get();
	const FPrimaryAssetType ExperienceType(UEXExperienceDefinition::StaticClass()->GetFName());

	TArray<FPrimaryAssetId> IdList;
	if (AssetManager.GetPrimaryAssetIdList(ExperienceType, IdList) && IdList.Num() > 0)
	{
		UE_LOG(LogEXExperience, Log, TEXT("[DumpPrimaryAssets] 类型 %s 已收录 %d 个资产:"), *ExperienceType.ToString(), IdList.Num());
		for (const FPrimaryAssetId& Id : IdList)
		{
			UE_LOG(LogEXExperience, Log, TEXT("[DumpPrimaryAssets]   %s → %s"), *Id.ToString(), *AssetManager.GetPrimaryAssetPath(Id).ToString());
		}
	}
	else
	{
		UE_LOG(LogEXExperience, Warning, TEXT("[DumpPrimaryAssets] 类型 %s 没有收录任何资产——检查 DefaultGame.ini 的 AssetManagerSettings(目录是否含资产所在路径、AssetBaseClass、bHasBlueprintClasses=True)并重启编辑器重扫"), *ExperienceType.ToString());
	}

	if (Args.Num() > 0)
	{
		const FPrimaryAssetId ProbeId(ExperienceType, FName(*Args[0]));
		const FSoftObjectPath ProbePath = AssetManager.GetPrimaryAssetPath(ProbeId);
		FAssetData ProbeData;
		const bool bHasData = AssetManager.GetPrimaryAssetData(ProbeId, ProbeData);
		UE_LOG(LogEXExperience, Log, TEXT("[DumpPrimaryAssets] 探测 %s:Path=%s,AssetData=%s"),
			*ProbeId.ToString(), *ProbePath.ToString(), bHasData ? *ProbeData.PackageName.ToString() : TEXT("<未收录>"));
	}
}

static FAutoConsoleCommandWithWorldAndArgs GEXDumpPrimaryAssets(
	TEXT("EX.DumpPrimaryAssets"),
	TEXT("列出 AssetManager 已收录的 EXExperienceDefinition 资产;可带资产名探测单个,例:EX.DumpPrimaryAssets B_EXDefaultExperience"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(DumpPrimaryAssets));

namespace
{
	const TCHAR* GetClientServerContextString(const UObject* WorldContextObject)
	{
		if (GIsEditor)
		{
			const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
			return World && World->IsPlayInEditor() ? (World->GetNetMode() == NM_Client ? TEXT("PIEClient") : TEXT("PIEServer")) : TEXT("Editor");
		}
		const ENetMode NetMode = WorldContextObject->GetWorld() ? WorldContextObject->GetWorld()->GetNetMode() : NM_Standalone;
		return (NetMode == NM_Client) ? TEXT("Client") : ((NetMode == NM_DedicatedServer) ? TEXT("DedicatedServer") : TEXT("Standalone"));
	}
}

UEXExperienceManagerComponent::UEXExperienceManagerComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetIsReplicatedByDefault(true);
}

void UEXExperienceManagerComponent::SetCurrentExperience(UClass* ExperienceClass)
{
	checkf(ExperienceClass && ExperienceClass->IsChildOf(UEXExperienceDefinition::StaticClass()),
		TEXT("SetCurrentExperience 收到非法体验类:%s(须为 UEXExperienceDefinition 子类)"), *GetNameSafe(ExperienceClass));
	const UEXExperienceDefinition* Experience = GetDefault<UEXExperienceDefinition>(ExperienceClass);

	checkf(CurrentExperience == nullptr, TEXT("体验只允许设置一次,当前:%s"), *GetNameSafe(CurrentExperience));
	CurrentExperience = Experience;

	UE_LOG(LogEXExperience, Log, TEXT("EXPERIENCE: SetCurrentExperience(%s,%s)"), *GetNameSafe(Experience), GetClientServerContextString(this));
	StartExperienceLoad();
}

void UEXExperienceManagerComponent::CallOrRegister_OnExperienceLoaded_HighPriority(FOnEXExperienceLoaded::FDelegate&& Delegate)
{
	if (IsExperienceLoaded())
	{
		Delegate.Execute(CurrentExperience);
	}
	else
	{
		OnExperienceLoaded_HighPriority.Add(MoveTemp(Delegate));
	}
}

void UEXExperienceManagerComponent::CallOrRegister_OnExperienceLoaded(FOnEXExperienceLoaded::FDelegate&& Delegate)
{
	if (IsExperienceLoaded())
	{
		Delegate.Execute(CurrentExperience);
	}
	else
	{
		OnExperienceLoaded.Add(MoveTemp(Delegate));
	}
}

void UEXExperienceManagerComponent::CallOrRegister_OnExperienceLoaded_LowPriority(FOnEXExperienceLoaded::FDelegate&& Delegate)
{
	if (IsExperienceLoaded())
	{
		Delegate.Execute(CurrentExperience);
	}
	else
	{
		OnExperienceLoaded_LowPriority.Add(MoveTemp(Delegate));
	}
}

const UEXExperienceDefinition* UEXExperienceManagerComponent::GetCurrentExperienceChecked() const
{
	checkf(LoadState == EEXExperienceLoadState::Loaded && CurrentExperience != nullptr, TEXT("体验尚未加载完成"));
	return CurrentExperience;
}

bool UEXExperienceManagerComponent::IsExperienceLoaded() const
{
	return (LoadState == EEXExperienceLoadState::Loaded) && (CurrentExperience != nullptr);
}

void UEXExperienceManagerComponent::OnRep_CurrentExperience()
{
	StartExperienceLoad();
}

void UEXExperienceManagerComponent::StartExperienceLoad()
{
	check(CurrentExperience != nullptr);
	checkf(LoadState == EEXExperienceLoadState::Unloaded, TEXT("StartExperienceLoad 状态非法:%d"), static_cast<int32>(LoadState));

	UE_LOG(LogEXExperience, Log, TEXT("EXPERIENCE: StartExperienceLoad(CurrentExperience = %s, %s)"),
		*CurrentExperience->GetPrimaryAssetId().ToString(), GetClientServerContextString(this));

	LoadState = EEXExperienceLoadState::Loading;

	UAssetManager& AssetManager = UAssetManager::Get();

	// 体验自身 + 各动作集作为 bundle 管理的主资产
	TSet<FPrimaryAssetId> BundleAssetList;
	BundleAssetList.Add(CurrentExperience->GetPrimaryAssetId());
	for (const TObjectPtr<UEXExperienceActionSet>& ActionSet : CurrentExperience->ActionSets)
	{
		if (ActionSet != nullptr)
		{
			BundleAssetList.Add(ActionSet->GetPrimaryAssetId());
		}
	}

	// 按网络角色决定拉哪些 bundle(PIE 双端都拉)
	TArray<FName> BundlesToLoad;
	const ENetMode OwnerNetMode = GetOwner()->GetNetMode();
	const bool bLoadClient = GIsEditor || (OwnerNetMode != NM_DedicatedServer);
	const bool bLoadServer = GIsEditor || (OwnerNetMode != NM_Client);
	if (bLoadClient)
	{
		BundlesToLoad.Add(UGameFeaturesSubsystemSettings::LoadStateClient);
	}
	if (bLoadServer)
	{
		BundlesToLoad.Add(UGameFeaturesSubsystemSettings::LoadStateServer);
	}

	TSharedPtr<FStreamableHandle> BundleLoadHandle;
	if (BundleAssetList.Num() > 0)
	{
		BundleLoadHandle = AssetManager.ChangeBundleStateForPrimaryAssets(BundleAssetList.Array(), BundlesToLoad, {}, false, FStreamableDelegate(), FStreamableManager::AsyncLoadHighPriority);
	}

	FStreamableDelegate OnAssetsLoadedDelegate = FStreamableDelegate::CreateUObject(this, &ThisClass::OnExperienceLoadComplete);
	if (!BundleLoadHandle.IsValid() || BundleLoadHandle->HasLoadCompleted())
	{
		FStreamableHandle::ExecuteDelegate(OnAssetsLoadedDelegate);
	}
	else
	{
		BundleLoadHandle->BindCompleteDelegate(OnAssetsLoadedDelegate);
		BundleLoadHandle->BindCancelDelegate(FStreamableDelegate::CreateLambda([OnAssetsLoadedDelegate]()
		{
			OnAssetsLoadedDelegate.ExecuteIfBound();
		}));
	}
}

void UEXExperienceManagerComponent::OnExperienceLoadComplete()
{
	checkf(LoadState == EEXExperienceLoadState::Loading, TEXT("OnExperienceLoadComplete 状态非法:%d"), static_cast<int32>(LoadState));
	check(CurrentExperience != nullptr);

	UE_LOG(LogEXExperience, Log, TEXT("EXPERIENCE: OnExperienceLoadComplete(CurrentExperience = %s, %s)"),
		*CurrentExperience->GetPrimaryAssetId().ToString(), GetClientServerContextString(this));

	// 汇总体验自身 + 各动作集声明的插件(去重),换成 URL
	GameFeaturePluginURLs.Reset();
	auto CollectGameFeaturePluginURLs = [this](const UPrimaryDataAsset* Context, const TArray<FString>& FeaturePluginList)
	{
		for (const FString& PluginName : FeaturePluginList)
		{
			FString PluginURL;
			if (UGameFeaturesSubsystem::Get().GetPluginURLByName(PluginName, /*out*/ PluginURL))
			{
				GameFeaturePluginURLs.AddUnique(PluginURL);
			}
			else
			{
				ensureMsgf(false, TEXT("找不到插件 %s(体验 %s 的 GameFeaturesToEnable 配置有误),已忽略"), *PluginName, *Context->GetPrimaryAssetId().ToString());
			}
		}
	};

	CollectGameFeaturePluginURLs(CurrentExperience, CurrentExperience->GameFeaturesToEnable);
	for (const TObjectPtr<UEXExperienceActionSet>& ActionSet : CurrentExperience->ActionSets)
	{
		if (ActionSet != nullptr)
		{
			CollectGameFeaturePluginURLs(ActionSet, ActionSet->GameFeaturesToEnable);
		}
	}

	NumGameFeaturePluginsLoading = GameFeaturePluginURLs.Num();
	if (NumGameFeaturePluginsLoading > 0)
	{
		LoadState = EEXExperienceLoadState::LoadingGameFeatures;
		for (const FString& PluginURL : GameFeaturePluginURLs)
		{
			UGameFeaturesSubsystem::Get().LoadAndActivateGameFeaturePlugin(PluginURL, FGameFeaturePluginLoadComplete::CreateUObject(this, &ThisClass::OnGameFeaturePluginLoadComplete));
		}
	}
	else
	{
		OnExperienceFullLoadCompleted();
	}
}

void UEXExperienceManagerComponent::OnGameFeaturePluginLoadComplete(const UE::GameFeatures::FResult& Result)
{
	NumGameFeaturePluginsLoading--;
	if (NumGameFeaturePluginsLoading == 0)
	{
		OnExperienceFullLoadCompleted();
	}
}

void UEXExperienceManagerComponent::OnExperienceFullLoadCompleted()
{
	check(LoadState != EEXExperienceLoadState::Loaded);

	LoadState = EEXExperienceLoadState::ExecutingActions;

	UE_LOG(LogEXExperience, Log, TEXT("EXPERIENCE: 执行动作(Actions=%d,ActionSets=%d,%s)"),
		CurrentExperience->Actions.Num(), CurrentExperience->ActionSets.Num(), GetClientServerContextString(this));

	// 动作只作用于本世界上下文(PIE 双端隔离)
	FGameFeatureActivatingContext Context;
	if (const FWorldContext* ExistingWorldContext = GEngine->GetWorldContextFromWorld(GetWorld()))
	{
		Context.SetRequiredWorldContextHandle(ExistingWorldContext->ContextHandle);
	}

	auto ActivateListOfActions = [&Context](const TArray<UGameFeatureAction*>& ActionList)
	{
		for (UGameFeatureAction* Action : ActionList)
		{
			if (Action != nullptr)
			{
				Action->OnGameFeatureRegistering();
				Action->OnGameFeatureLoading();
				Action->OnGameFeatureActivating(Context);
			}
		}
	};

	ActivateListOfActions(CurrentExperience->Actions);
	for (const TObjectPtr<UEXExperienceActionSet>& ActionSet : CurrentExperience->ActionSets)
	{
		if (ActionSet != nullptr)
		{
			ActivateListOfActions(ActionSet->Actions);
		}
	}

	LoadState = EEXExperienceLoadState::Loaded;

	UE_LOG(LogEXExperience, Log, TEXT("EXPERIENCE: Loaded(%s, %s)"), *CurrentExperience->GetPrimaryAssetId().ToString(), GetClientServerContextString(this));

	OnExperienceLoaded_HighPriority.Broadcast(CurrentExperience);
	OnExperienceLoaded_HighPriority.Clear();

	OnExperienceLoaded.Broadcast(CurrentExperience);
	OnExperienceLoaded.Clear();

	OnExperienceLoaded_LowPriority.Broadcast(CurrentExperience);
	OnExperienceLoaded_LowPriority.Clear();
}

void UEXExperienceManagerComponent::OnActionDeactivationCompleted()
{
	check(IsInGameThread());
	++NumObservedPausers;
	if (NumObservedPausers == NumExpectedPausers)
	{
		OnAllActionsDeactivated();
	}
}

void UEXExperienceManagerComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, CurrentExperience);
}

void UEXExperienceManagerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	// 反激活本体验加载的插件
	for (const FString& PluginURL : GameFeaturePluginURLs)
	{
		UGameFeaturesSubsystem::Get().DeactivateGameFeaturePlugin(PluginURL);
	}

	if (LoadState == EEXExperienceLoadState::Loaded)
	{
		LoadState = EEXExperienceLoadState::Deactivating;

		NumExpectedPausers = INDEX_NONE;
		NumObservedPausers = 0;

		FGameFeatureDeactivatingContext Context(TEXT(""), [this](FStringView) { this->OnActionDeactivationCompleted(); });
		if (const FWorldContext* ExistingWorldContext = GEngine->GetWorldContextFromWorld(GetWorld()))
		{
			Context.SetRequiredWorldContextHandle(ExistingWorldContext->ContextHandle);
		}

		auto DeactivateListOfActions = [&Context](const TArray<UGameFeatureAction*>& ActionList)
		{
			for (UGameFeatureAction* Action : ActionList)
			{
				if (Action)
				{
					Action->OnGameFeatureDeactivating(Context);
					Action->OnGameFeatureUnregistering();
				}
			}
		};

		DeactivateListOfActions(CurrentExperience->Actions);
		for (const TObjectPtr<UEXExperienceActionSet>& ActionSet : CurrentExperience->ActionSets)
		{
			if (ActionSet != nullptr)
			{
				DeactivateListOfActions(ActionSet->Actions);
			}
		}

		NumExpectedPausers = Context.GetNumPausers();
		if (NumExpectedPausers == NumObservedPausers)
		{
			OnAllActionsDeactivated();
		}
	}
}

void UEXExperienceManagerComponent::OnAllActionsDeactivated()
{
	LoadState = EEXExperienceLoadState::Unloaded;
	CurrentExperience = nullptr;
}
