// Copyright Epic Games, Inc. All Rights Reserved.

#include "EXGameInstance.h"

#include "GameModes/EXExperienceManagerComponent.h"

#include "AbilitySystemGlobals.h"

void UEXGameInstance::Init()
{
	Super::Init();

	// GAS 全局数据：伤害 GE 的 SetByCaller 与 Tag 表首次使用时需要（A 路线只用到属性层）
	UAbilitySystemGlobals::Get().InitGlobalData();
}

int32 UEXGameInstance::AddLocalPlayer(ULocalPlayer* NewPlayer, FPlatformUserId UserId)
{
	const int32 Result = Super::AddLocalPlayer(NewPlayer, UserId);
	UE_LOG(LogEXExperience, Log, TEXT("[GameInstance] AddLocalPlayer(%s) → index %d"), *GetNameSafe(NewPlayer), Result);
	return Result;
}
