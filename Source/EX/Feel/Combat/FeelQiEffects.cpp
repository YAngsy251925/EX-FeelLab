// Feel Lab — 气的 GameplayEffect 实现
#include "Feel/Combat/FeelQiEffects.h"

#include "Feel/Combat/FeelAttributeSet.h"

const FName UGE_QiChange::QiSetByCallerKey(TEXT("Data.Qi"));

UGE_QiChange::UGE_QiChange()
{
	DurationPolicy = EGameplayEffectDurationType::Instant;

	FGameplayModifierInfo& Modifier = Modifiers.AddDefaulted_GetRef();
	Modifier.Attribute = UFeelAttributeSet::GetQiAttribute();
	Modifier.ModifierOp = EGameplayModOp::Additive;

	FSetByCallerFloat SetByCaller;
	SetByCaller.DataName = QiSetByCallerKey;
	Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(SetByCaller);
}
