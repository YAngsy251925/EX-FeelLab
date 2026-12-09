// Feel Lab — 气的 GameplayEffect（原生 C++ 子类）
//
// 为什么不是 GE 蓝图资产：FGameplayAttribute::AttributeName 是只读派生字段，
// 脚本无法把蓝图 GE 的 Modifier 目标属性改到 Qi；原生类可以直接写 Modifiers。
//
// 幅度机制：SetByCaller，键 = Data.Qi（FName，与工程里的 Data.Damage 同一条已验证路径）。
// 符号由调用方传入的 Delta 决定：负数扣气，正数回气。
//
// 注意：不要用 ScalableFloat × Spec.Level 传数值——实测无曲线时 GetValueAtLevel 不乘 Level，
// 表现是"扣气只扣 1 点"（100 → 99）。
#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "FeelQiEffects.generated.h"

/** 气变化：Magnitude 取 Spec 的 SetByCaller(Data.Qi)，符号自带 */
UCLASS()
class EX_API UGE_QiChange : public UGameplayEffect
{
	GENERATED_BODY()

public:
	UGE_QiChange();

	/** SetByCaller 键名（组件与 GE 共用） */
	static const FName QiSetByCallerKey;
};
