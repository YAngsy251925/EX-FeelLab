// Feel Lab — 具体 GameMode（保留类名以兼容 GlobalDefaultGameMode 配置）
//
// 实际的 Pawn 覆盖逻辑已经上移到 AEXGameMode 基类（见 FeelPawnOverride.cpp），
// 因为关卡 WorldSettings 的 GameMode Override（BP_ThirdPersonGameMode）优先于全局设置，
// 只有走基类才能同时覆盖两者。这个类现在只是一个可选的具名入口。
#pragma once

#include "CoreMinimal.h"
#include "EXGameMode.h"
#include "FeelGameMode.generated.h"

UCLASS()
class EX_API AEXFeelGameMode : public AEXGameMode
{
	GENERATED_BODY()
};
