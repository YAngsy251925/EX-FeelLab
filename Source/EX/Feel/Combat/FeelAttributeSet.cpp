// Feel Lab — 属性集实现
#include "Feel/Combat/FeelAttributeSet.h"

#include "GameplayEffectExtension.h"
#include "Net/UnrealNetwork.h"

void UFeelAttributeSet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	// 只复制给拥有者（自己看自己的血）；GameplayCue 另走 Mixed 模式的最小通道
	DOREPLIFETIME_CONDITION_NOTIFY(UFeelAttributeSet, Health, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UFeelAttributeSet, MaxHealth, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UFeelAttributeSet, Qi, COND_None, REPNOTIFY_Always);
	DOREPLIFETIME_CONDITION_NOTIFY(UFeelAttributeSet, MaxQi, COND_None, REPNOTIFY_Always);
}

void UFeelAttributeSet::OnRep_Health(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UFeelAttributeSet, Health, OldValue);
	OnHealthChanged.Broadcast(GetHealth(), OldValue.GetCurrentValue(), nullptr);
}

void UFeelAttributeSet::OnRep_MaxHealth(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UFeelAttributeSet, MaxHealth, OldValue);
	OnMaxHealthChanged.Broadcast(GetMaxHealth(), OldValue.GetCurrentValue(), nullptr);
}

UFeelAttributeSet::UFeelAttributeSet()
{
	InitHealth(100.f);
	InitMaxHealth(100.f);

	// 气：满值开局，避免"一进游戏就能量空"的观感
	InitQi(100.f);
	InitMaxQi(100.f);
}

void UFeelAttributeSet::NotifyHealthChanged(float OldValue, AActor* Instigator)
{
	SetHealth(FMath::Clamp(GetHealth(), 0.f, GetMaxHealth()));
	OnHealthChanged.Broadcast(GetHealth(), OldValue, Instigator);
}

void UFeelAttributeSet::OnRep_Qi(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UFeelAttributeSet, Qi, OldValue);
	OnQiChanged.Broadcast(GetQi(), OldValue.GetCurrentValue(), nullptr);
}

void UFeelAttributeSet::OnRep_MaxQi(const FGameplayAttributeData& OldValue)
{
	GAMEPLAYATTRIBUTE_REPNOTIFY(UFeelAttributeSet, MaxQi, OldValue);
	OnMaxQiChanged.Broadcast(GetMaxQi(), OldValue.GetCurrentValue(), nullptr);
}

void UFeelAttributeSet::NotifyQiChanged(float OldValue, AActor* Instigator)
{
	SetQi(FMath::Clamp(GetQi(), 0.f, GetMaxQi()));
	OnQiChanged.Broadcast(GetQi(), OldValue, Instigator);
}

void UFeelAttributeSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
	Super::PreAttributeChange(Attribute, NewValue);

	if (Attribute == GetHealthAttribute())
	{
		// 此刻 GetHealth() 还是改动前的值：记下来给 PostGameplayEffectExecute 广播用
		PendingOldHealth = GetHealth();
		NewValue = FMath::Clamp(NewValue, 0.f, GetMaxHealth());
	}
	else if (Attribute == GetMaxHealthAttribute())
	{
		NewValue = FMath::Max(0.f, NewValue);
	}
	else if (Attribute == GetQiAttribute())
	{
		// 记录改动前值给广播用；钳制到 [0, MaxQi]
		PendingOldQi = GetQi();
		const float MaxQiValue = GetMaxQi();
		NewValue = FMath::Clamp(NewValue, 0.f, MaxQiValue > 0.f ? MaxQiValue : FMath::Max(0.f, MaxQiValue));
	}
	else if (Attribute == GetMaxQiAttribute())
	{
		NewValue = FMath::Max(0.f, NewValue);
	}
}

void UFeelAttributeSet::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data)
{
	Super::PostGameplayEffectExecute(Data);

	if (Data.EvaluatedData.Attribute == GetHealthAttribute())
	{
		const float OldValue = PendingOldHealth >= 0.f ? PendingOldHealth : GetHealth();
		SetHealth(FMath::Clamp(GetHealth(), 0.f, GetMaxHealth()));

		AActor* Instigator = Data.EffectSpec.GetContext().GetOriginalInstigator();
		UE_LOG(LogTemp, Display, TEXT("[FeelAttribute] GE 管线结算：HP %.1f -> %.1f / %.1f"),
			OldValue, GetHealth(), GetMaxHealth());
		PendingOldHealth = -1.f;
		OnHealthChanged.Broadcast(GetHealth(), OldValue, Instigator);
	}
	else if (Data.EvaluatedData.Attribute == GetMaxHealthAttribute())
	{
		OnMaxHealthChanged.Broadcast(GetMaxHealth(), 0.f, Data.EffectSpec.GetContext().GetOriginalInstigator());
	}
	else if (Data.EvaluatedData.Attribute == GetQiAttribute())
	{
		const float OldValue = PendingOldQi >= 0.f ? PendingOldQi : GetQi();
		SetQi(FMath::Clamp(GetQi(), 0.f, GetMaxQi()));
		PendingOldQi = -1.f;
		OnQiChanged.Broadcast(GetQi(), OldValue, Data.EffectSpec.GetContext().GetOriginalInstigator());
	}
	else if (Data.EvaluatedData.Attribute == GetMaxQiAttribute())
	{
		OnMaxQiChanged.Broadcast(GetMaxQi(), 0.f, Data.EffectSpec.GetContext().GetOriginalInstigator());
	}
}
