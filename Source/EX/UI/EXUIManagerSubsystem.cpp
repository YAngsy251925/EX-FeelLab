// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/EXUIManagerSubsystem.h"

#include "CommonLocalPlayer.h"
#include "GameModes/EXExperienceManagerComponent.h"
#include "GameUIPolicy.h"

void UEXUIManagerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// 基类 Initialize 里根据 DefaultUIPolicyClass 创建 Policy;这里把结果照亮,链路断了立刻可见
	if (UGameUIPolicy* Policy = GetCurrentUIPolicy())
	{
		UE_LOG(LogEXExperience, Log, TEXT("[UIPolicy] 子系统初始化完成,Policy=%s"), *GetNameSafe(Policy));
	}
	else
	{
		UE_LOG(LogEXExperience, Warning, TEXT("[UIPolicy] 子系统初始化完成但 Policy 为空——检查 [/Script/EX.EXUIManagerSubsystem] 的 DefaultUIPolicyClass 是否已生效(需重启编辑器)或 B_EXUIPolicy 能否加载"));
	}
}

void UEXUIManagerSubsystem::NotifyPlayerAdded(UCommonLocalPlayer* LocalPlayer)
{
	UE_LOG(LogEXExperience, Log, TEXT("[UIPolicy] NotifyPlayerAdded(%s)"), *GetNameSafe(LocalPlayer));
	Super::NotifyPlayerAdded(LocalPlayer);
}
