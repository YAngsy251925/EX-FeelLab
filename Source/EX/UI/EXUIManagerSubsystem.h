// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameUIManagerSubsystem.h"
#include "EXUIManagerSubsystem.generated.h"

class UCommonLocalPlayer;

/**
 * EX UI 管理子系统(参照 ULyraUIManagerSubsystem):GameInstanceSubsystem 自动注册,
 * 持有并驱动 UI Policy。DefaultUIPolicyClass 经 ini 注入:
 * [/Script/EX.EXUIManagerSubsystem] DefaultUIPolicyClass=/Game/UI/B_EXUIPolicy.B_EXUIPolicy_C
 */
UCLASS()
class EX_API UEXUIManagerSubsystem : public UGameUIManagerSubsystem
{
	GENERATED_BODY()

protected:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	// 诊断探针:确认 UEXGameInstance 的玩家加入通知到达本子系统
	virtual void NotifyPlayerAdded(UCommonLocalPlayer* LocalPlayer) override;
};
