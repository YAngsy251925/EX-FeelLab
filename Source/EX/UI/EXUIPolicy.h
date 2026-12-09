// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameUIPolicy.h"
#include "EXUIPolicy.generated.h"

/**
 * EX UI Policy 基类(参照 Lyra 的 B_LyraUIPolicy)。
 * BP 子类 B_EXUIPolicy 设置 LayoutClass=W_EXRootLayout 并经 ini 注入
 * (DefaultUIPolicyClass);负责为每个本地玩家创建根布局(四层栈)。
 */
UCLASS(Abstract, Blueprintable)
class EX_API UEXUIPolicy : public UGameUIPolicy
{
	GENERATED_BODY()
};
