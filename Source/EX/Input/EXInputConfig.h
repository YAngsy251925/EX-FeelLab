// EX 输入层 — 每个角色一份的输入配置
//
// 两张表：InputTag ↔ IA（可以有多个 IA 共用一个标签），IMC + 优先级。
// 这是"键位进资产"的落点：代码里不再运行时构造 IA/IMC。
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "EXInputConfig.generated.h"

class UInputAction;
class UInputMappingContext;

USTRUCT(BlueprintType)
struct FEXInputActionEntry
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	FGameplayTag InputTag;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<const UInputAction> InputAction;
};

USTRUCT(BlueprintType)
struct FEXInputMappingContextEntry
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<const UInputMappingContext> InputMappingContext;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	int32 Priority = 0;

	/** 为 true 时，触摸输入设备上不加这个 IMC（取代控制器里的 MobileExcludedMappingContexts） */
	UPROPERTY(EditDefaultsOnly, Category = "Input")
	bool bExcludeOnTouch = false;
};

UCLASS(BlueprintType, Const)
class EX_API UEXInputConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TArray<FEXInputActionEntry> Actions;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TArray<FEXInputMappingContextEntry> MappingContexts;

	/** 按数组顺序取第一条匹配；数组顺序就是优先级 */
	const UInputAction* FindActionForTag(const FGameplayTag& InputTag) const;

	/** 找不到返回空标签 */
	FGameplayTag FindTagForAction(const UInputAction* Action) const;

	/** 全部匹配，保持数组顺序 */
	void FindAllActionsForTag(const FGameplayTag& InputTag, TArray<const UInputAction*>& OutActions) const;
};
