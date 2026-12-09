// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CommonGameInstance.h"
#include "EXGameInstance.generated.h"

/**
 * EX GameInstance:基类必须是 UCommonGameInstance(它是 Abstract,不能直接配置使用)。
 * 关键作用:UCommonGameInstance::AddLocalPlayer 会在本地玩家创建时调用
 * UGameUIManagerSubsystem::NotifyPlayerAdded——这是 UI Policy 创建根布局的唯一触发器;
 * 默认 UGameInstance 没有这个调用,Policy 链全对也不会有根布局(已踩坑验证)。
 * 以后 GameInstance 侧的全局逻辑(如前端流程)挂在这里。
 */
UCLASS()
class EX_API UEXGameInstance : public UCommonGameInstance
{
	GENERATED_BODY()

public:
	// GAS：初始化全局数据（伤害 GE 的 SetByCaller / Tag 表在首次使用时需要它）
	virtual void Init() override;

	// 诊断探针:确认引擎确实走到 CommonGameInstance 的玩家加入链
	virtual int32 AddLocalPlayer(ULocalPlayer* NewPlayer, FPlatformUserId UserId) override;
};
