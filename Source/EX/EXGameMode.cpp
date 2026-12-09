// Copyright Epic Games, Inc. All Rights Reserved.

#include "EXGameMode.h"

#include "EXPlayerState.h"

#include "Engine/AssetManager.h"
#include "Engine/World.h"
#include "EXDeveloperSettings.h"
#include "GameModes/EXExperienceManagerComponent.h"
#include "GameModes/EXGameState.h"
#include "Kismet/GameplayStatics.h"

AEXGameMode::AEXGameMode()
{
	GameStateClass = AEXGameState::StaticClass();
	// GAS：ASC 与属性集挂在 PlayerState 上（换 Pawn 不丢血量，联机可复制）
	PlayerStateClass = AEXPlayerState::StaticClass();
}

void AEXGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);

	// 下一帧再决定体验,给启动设置留初始化时间(参照 Lyra InitGame)
	GetWorld()->GetTimerManager().SetTimerForNextTick(this, &ThisClass::HandleMatchAssignmentIfNotExpectingOne);
}

void AEXGameMode::HandleMatchAssignmentIfNotExpectingOne()
{
	UAssetManager& AssetManager = UAssetManager::Get();

	UClass* ExperienceClass = nullptr;
	FString ExperienceIdSource;

	// 优先级(高→低):URL 选项 Experience(经 AssetManager 扫描表) > 项目设置默认体验(直接加载软类引用,不依赖扫描表)
	if (UGameplayStatics::HasOption(OptionsString, TEXT("Experience")))
	{
		const FString ExperienceFromOptions = UGameplayStatics::ParseOption(OptionsString, TEXT("Experience"));
		const FPrimaryAssetId UrlId(FPrimaryAssetType(UEXExperienceDefinition::StaticClass()->GetFName()), FName(*ExperienceFromOptions));
		const FSoftObjectPath UrlPath = AssetManager.GetPrimaryAssetPath(UrlId);
		ExperienceClass = Cast<UClass>(UrlPath.TryLoad());
		ExperienceIdSource = TEXT("OptionsString");
		if (ExperienceClass == nullptr)
		{
			UE_LOG(LogEXExperience, Error, TEXT("EXPERIENCE: URL 指定的体验 %s 无法解析/加载(检查资产是否在扫描目录内,并重启编辑器重扫)"), *UrlId.ToString());
		}
	}

	if (ExperienceClass == nullptr)
	{
		const TSoftClassPtr<UEXExperienceDefinition>& DefaultExperience = UEXDeveloperSettings::Get().DefaultExperience;
		if (!DefaultExperience.IsNull())
		{
			const FSoftObjectPath ExperiencePath = DefaultExperience.ToSoftObjectPath();
			// 注意:软类引用的 Get() 只解析"已在内存"的对象,不负责加载——运行时必须 LoadSynchronous(返回 UClass*)
			ExperienceClass = DefaultExperience.LoadSynchronous();
			ExperienceIdSource = TEXT("DeveloperSettings");
			if (ExperienceClass && !ExperienceClass->IsChildOf(UEXExperienceDefinition::StaticClass()))
			{
				UE_LOG(LogEXExperience, Error, TEXT("EXPERIENCE: 项目设置的默认体验 %s 不是 EXExperienceDefinition 的子类(检查蓝图 Parent Class),回退为无体验"), *ExperiencePath.ToString());
				ExperienceClass = nullptr;
			}
			if (ExperienceClass == nullptr)
			{
				// 细化诊断:路径上没资产,还是对象类型不对
				if (UObject* Loaded = ExperiencePath.TryLoad())
				{
					UE_LOG(LogEXExperience, Error, TEXT("EXPERIENCE: 项目设置的默认体验加载失败——路径 %s 上的对象是 %s(类:%s)。该蓝图父类不是 EXExperienceDefinition 或蓝图编译失败"),
						*ExperiencePath.ToString(), *GetNameSafe(Loaded), *GetNameSafe(Loaded->GetClass()));
				}
				else
				{
					UE_LOG(LogEXExperience, Error, TEXT("EXPERIENCE: 项目设置的默认体验加载失败——路径 %s 上没有资产(检查文件是否存在、名字是否一致,或蓝图编译失败)"), *ExperiencePath.ToString());
				}
			}
		}
	}

	if (ExperienceClass)
	{
		UE_LOG(LogEXExperience, Log, TEXT("EXPERIENCE: 选定体验 %s(来源:%s)"), *GetNameSafe(ExperienceClass), *ExperienceIdSource);
		OnMatchAssignmentGiven(ExperienceClass, ExperienceIdSource);
	}
	else
	{
		UE_LOG(LogEXExperience, Log, TEXT("EXPERIENCE: 未配置体验,走默认流程(体验系统待命)"));
	}
}

void AEXGameMode::OnMatchAssignmentGiven(UClass* ExperienceClass, const FString& ExperienceIdSource)
{
	if (AEXGameState* EXGameState = GetGameState<AEXGameState>())
	{
		if (UEXExperienceManagerComponent* ExperienceComponent = EXGameState->GetExperienceComponent())
		{
			ExperienceComponent->SetCurrentExperience(ExperienceClass);
		}
	}
}

void AEXGameMode::InitGameState()
{
	Super::InitGameState();

	if (AEXGameState* EXGameState = GetGameState<AEXGameState>())
	{
		if (UEXExperienceManagerComponent* ExperienceComponent = EXGameState->GetExperienceComponent())
		{
			ExperienceComponent->CallOrRegister_OnExperienceLoaded(FOnEXExperienceLoaded::FDelegate::CreateWeakLambda(this, [](const UEXExperienceDefinition* Experience)
			{
				UE_LOG(LogEXExperience, Log, TEXT("EXPERIENCE: 加载完成(%s),可在此接玩家生成门控"), *Experience->GetPrimaryAssetId().ToString());
			}));
		}
	}
}
