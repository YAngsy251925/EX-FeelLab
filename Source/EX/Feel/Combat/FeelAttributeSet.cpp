// Feel Lab — 属性集实现
#include "Feel/Combat/FeelAttributeSet.h"

#include "GameplayEffectExtension.h"
#include "Net/UnrealNetwork.h"
#include "Feel/Combat/FeelGameplayTags.h"

void UFeelAttributeSet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	// 全员复制（COND_None）：己方 HUD 与联机对手/队友血条、气槽读数均可直接观测；
	// 若后续 PvP 需要隐藏对手气槽，可将 Qi/MaxQi 改为 COND_OwnerOnly。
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

void UFeelAttributeSet::ClampAttribute(const FGameplayAttribute& Attribute, float& NewValue) const
{
	if (Attribute == GetHealthAttribute())
	{
		NewValue = FMath::Clamp(NewValue, 0.f, FMath::Max(0.f, GetMaxHealth()));
	}
	else if (Attribute == GetMaxHealthAttribute())
	{
		NewValue = FMath::Max(0.f, NewValue);
	}
	else if (Attribute == GetQiAttribute())
	{
		NewValue = FMath::Clamp(NewValue, 0.f, FMath::Max(0.f, GetMaxQi()));
	}
	else if (Attribute == GetMaxQiAttribute())
	{
		NewValue = FMath::Max(0.f, NewValue);
	}
}

void UFeelAttributeSet::PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue)
{
	Super::PreAttributeChange(Attribute, NewValue);
	ClampAttribute(Attribute, NewValue);

	// 降低上限时同步压回当前值，防止出现 Current > Max 的非法态
	if (Attribute == GetMaxHealthAttribute() && GetHealth() > NewValue)
	{
		if (GetOwningAbilitySystemComponent())
		{
			SetHealth(NewValue);
		}
		else
		{
			InitHealth(NewValue);
		}
	}
	else if (Attribute == GetMaxQiAttribute() && GetQi() > NewValue)
	{
		if (GetOwningAbilitySystemComponent())
		{
			SetQi(NewValue);
		}
		else
		{
			InitQi(NewValue);
		}
	}
}

void UFeelAttributeSet::PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const
{
	Super::PreAttributeBaseChange(Attribute, NewValue);
	ClampAttribute(Attribute, NewValue);
}

void UFeelAttributeSet::PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data)
{
	Super::PostGameplayEffectExecute(Data);

	AActor* Instigator = Data.EffectSpec.GetContext().GetOriginalInstigator();

	if (Data.EvaluatedData.Attribute == GetHealthAttribute())
	{
		// 基于本次评估后的最终值与实际 Delta 反推改动前值，避免单字段缓存在回调重入时被覆盖
		const float ClampedNew = FMath::Clamp(GetHealth(), 0.f, FMath::Max(0.f, GetMaxHealth()));
		const float OldValue = FMath::Clamp(ClampedNew - Data.EvaluatedData.Magnitude, 0.f, FMath::Max(0.f, GetMaxHealth()));
		SetHealth(ClampedNew);

		UE_LOG(LogTemp, Display, TEXT("[FeelAttribute] GE 管线结算：HP %.1f -> %.1f / %.1f"),
			OldValue, ClampedNew, GetMaxHealth());
		OnHealthChanged.Broadcast(ClampedNew, OldValue, Instigator);
	}
	else if (Data.EvaluatedData.Attribute == GetMaxHealthAttribute())
	{
		const float NewMax = FMath::Max(0.f, GetMaxHealth());
		SetMaxHealth(NewMax);
		if (GetHealth() > NewMax)
		{
			const float OldHp = GetHealth();
			SetHealth(NewMax);
			OnHealthChanged.Broadcast(NewMax, OldHp, Instigator);
		}
		const float OldMax = FMath::Max(0.f, NewMax - Data.EvaluatedData.Magnitude);
		OnMaxHealthChanged.Broadcast(NewMax, OldMax, Instigator);
	}
	else if (Data.EvaluatedData.Attribute == GetQiAttribute())
	{
		const float ClampedNew = FMath::Clamp(GetQi(), 0.f, FMath::Max(0.f, GetMaxQi()));
		const float OldValue = FMath::Clamp(ClampedNew - Data.EvaluatedData.Magnitude, 0.f, FMath::Max(0.f, GetMaxQi()));
		SetQi(ClampedNew);
		OnQiChanged.Broadcast(ClampedNew, OldValue, Instigator);

		// 阶段 G（气架构 §5.5）：服务端检测到格挡态气被扣至 0 → 派发 Event.Combat.GuardBreak 触发破防能力（不写血量）
		if (Data.EvaluatedData.Magnitude < 0.f && ClampedNew <= KINDA_SMALL_NUMBER)
		{
			if (UAbilitySystemComponent* ASC = GetOwningAbilitySystemComponent())
			{
				if (ASC->IsOwnerActorAuthoritative()
					&& ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_BLOCKING)
					&& !ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN))
				{
					FGameplayEventData EventData;
					EventData.EventTag = TAG_FEEL_EVENT_GUARD_BREAK;
					EventData.Instigator = Instigator;
					EventData.Target = ASC->GetAvatarActor();
					EventData.EventMagnitude = OldValue;
					ASC->HandleGameplayEvent(TAG_FEEL_EVENT_GUARD_BREAK, &EventData);
				}
			}
		}
	}
	else if (Data.EvaluatedData.Attribute == GetMaxQiAttribute())
	{
		const float NewMax = FMath::Max(0.f, GetMaxQi());
		SetMaxQi(NewMax);
		if (GetQi() > NewMax)
		{
			const float OldQi = GetQi();
			SetQi(NewMax);
			OnQiChanged.Broadcast(NewMax, OldQi, Instigator);
		}
		const float OldMax = FMath::Max(0.f, NewMax - Data.EvaluatedData.Magnitude);
		OnMaxQiChanged.Broadcast(NewMax, OldMax, Instigator);
	}
}
