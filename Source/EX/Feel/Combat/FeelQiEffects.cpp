// Feel Lab — 气与战斗状态原生 GameplayEffect 实现
#include "Feel/Combat/FeelQiEffects.h"

#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/FeelGameplayTags.h"

const FName UGE_QiChange::QiSetByCallerKey(TEXT("Data.Qi"));
const FName UGE_HealthChange::DamageSetByCallerKey(TEXT("Data.Damage"));
const FName UGE_ParryWindow::DurationSetByCallerKey(TEXT("Data.Duration"));
const FName UGE_GuardBreak::DurationSetByCallerKey(TEXT("Data.Duration"));

namespace
{
	void ApplySingleGrantedTag(UTargetTagsGameplayEffectComponent* Comp, const FGameplayTag& Tag)
	{
		if (!Comp || !Tag.IsValid())
		{
			return;
		}
		FInheritedTagContainer Mods;
		Mods.AddTag(Tag);
		Comp->SetAndApplyTargetTagChanges(Mods);
	}
}

// ============================================================================
// UGE_QiChange
// ============================================================================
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

// ============================================================================
// UGE_HealthChange
// ============================================================================
UGE_HealthChange::UGE_HealthChange()
{
	DurationPolicy = EGameplayEffectDurationType::Instant;

	FGameplayModifierInfo& Modifier = Modifiers.AddDefaulted_GetRef();
	Modifier.Attribute = UFeelAttributeSet::GetHealthAttribute();
	Modifier.ModifierOp = EGameplayModOp::Additive;

	FSetByCallerFloat SetByCaller;
	SetByCaller.DataName = DamageSetByCallerKey;
	Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(SetByCaller);
}

// ============================================================================
// UGE_QiDrainBlocking
// ============================================================================
UGE_QiDrainBlocking::UGE_QiDrainBlocking()
{
	DurationPolicy = EGameplayEffectDurationType::Infinite;
	Period = FScalableFloat(DefaultDrainPeriodSeconds);
	bExecutePeriodicEffectOnApplication = false;

	FGameplayModifierInfo& Modifier = Modifiers.AddDefaulted_GetRef();
	Modifier.Attribute = UFeelAttributeSet::GetQiAttribute();
	Modifier.ModifierOp = EGameplayModOp::Additive;

	FSetByCallerFloat SetByCaller;
	SetByCaller.DataName = UGE_QiChange::QiSetByCallerKey;
	Modifier.ModifierMagnitude = FGameplayEffectModifierMagnitude(SetByCaller);

	TargetTagsComponent = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("BlockingTargetTags"));
	GEComponents.Add(TargetTagsComponent);
}

void UGE_QiDrainBlocking::PostInitProperties()
{
	Super::PostInitProperties();
	ApplySingleGrantedTag(TargetTagsComponent, TAG_FEEL_STATE_COMBAT_BLOCKING);
}

// ============================================================================
// UGE_ParryWindow
// ============================================================================
UGE_ParryWindow::UGE_ParryWindow()
{
	DurationPolicy = EGameplayEffectDurationType::HasDuration;

	FSetByCallerFloat DurationSetByCaller;
	DurationSetByCaller.DataName = DurationSetByCallerKey;
	DurationMagnitude = FGameplayEffectModifierMagnitude(DurationSetByCaller);

	TargetTagsComponent = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("ParryTargetTags"));
	GEComponents.Add(TargetTagsComponent);
}

void UGE_ParryWindow::PostInitProperties()
{
	Super::PostInitProperties();
	ApplySingleGrantedTag(TargetTagsComponent, TAG_FEEL_STATE_COMBAT_PARRY_WINDOW);
}

// ============================================================================
// UGE_GuardBreak
// ============================================================================
UGE_GuardBreak::UGE_GuardBreak()
{
	DurationPolicy = EGameplayEffectDurationType::HasDuration;

	FSetByCallerFloat DurationSetByCaller;
	DurationSetByCaller.DataName = DurationSetByCallerKey;
	DurationMagnitude = FGameplayEffectModifierMagnitude(DurationSetByCaller);

	TargetTagsComponent = CreateDefaultSubobject<UTargetTagsGameplayEffectComponent>(TEXT("GuardBreakTargetTags"));
	GEComponents.Add(TargetTagsComponent);
}

void UGE_GuardBreak::PostInitProperties()
{
	Super::PostInitProperties();
	ApplySingleGrantedTag(TargetTagsComponent, TAG_FEEL_STATE_COMBAT_GUARD_BROKEN);
}
