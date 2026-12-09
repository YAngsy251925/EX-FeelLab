// Feel Lab — 编辑器工具（只在编辑器构建里存在）
//
// 为什么需要：GameplayTag 的 TagName 是只读的，Python 构造不出有效标签，
// 所以 GE 的 GameplayCue 与 GC 资产的 GameplayCueTag 只能在 C++ 里一次性写入。
#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR
class UGameplayEffect;

class EX_API FFeelEditorTools
{
public:
	/** 把 GameplayCue.Feel.Hit 写进 GE 的 GameplayCues，并给 GC 资产设 GameplayCueTag */
	static void ConfigureHitCue(const FString& GEPackageName, const FString& GCPackageName);
};
#endif
