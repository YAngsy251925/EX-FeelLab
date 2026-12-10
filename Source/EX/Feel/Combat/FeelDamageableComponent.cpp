// Feel Lab — 可受击组件实现
#include "Feel/Combat/FeelDamageableComponent.h"

#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "Components/SkeletalMeshComponent.h"
#include "TimerManager.h"

#include "Feel/FeelTypes.h"
#include "Feel/Core/FeelRecordSubsystem.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Combat/FeelQiEffects.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "GameplayEffect.h"

void UFeelDamageableComponent::BeginPlay()
{
	Super::BeginPlay();

	ResolveDamageEffectClass();
}

void UFeelDamageableComponent::ResolveDamageEffectClass()
{
	if (DamageEffect != nullptr)
	{
		return;
	}

	// 默认伤害 GE：资产存在就自动启用（加载失败保持 nullptr，ApplyHit 会明确报错而不是静默归零）
	UClass* Loaded = LoadClass<UGameplayEffect>(nullptr, *DefaultDamageEffectPath.ToString());
	if (!Loaded)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelDamage] %s 找不到伤害 GE 资产 %s，命中将只做受击反应、不扣血"),
			*GetNameSafe(GetOwner()), *DefaultDamageEffectPath.ToString());
		return;
	}

	DamageEffect = Loaded;
	UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 启用伤害 GE：%s"), *GetNameSafe(GetOwner()), *Loaded->GetName());
}

UAbilitySystemComponent* UFeelDamageableComponent::GetOwnerAbilitySystem() const
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return nullptr;
	}
	if (IAbilitySystemInterface* Interface = Cast<IAbilitySystemInterface>(Owner))
	{
		return Interface->GetAbilitySystemComponent();
	}
	return nullptr;
}

float UFeelDamageableComponent::GetHealth() const
{
	if (UAbilitySystemComponent* ASC = GetOwnerAbilitySystem())
	{
		if (ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetHealthAttribute()))
		{
			return ASC->GetNumericAttribute(UFeelAttributeSet::GetHealthAttribute());
		}
	}
	return Health;
}

float UFeelDamageableComponent::GetMaxHealth() const
{
	if (UAbilitySystemComponent* ASC = GetOwnerAbilitySystem())
	{
		if (ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetMaxHealthAttribute()))
		{
			return ASC->GetNumericAttribute(UFeelAttributeSet::GetMaxHealthAttribute());
		}
	}
	return MaxHealth;
}

EFeelHitOutcome UFeelDamageableComponent::ApplyHit(float Damage, AActor* Instigator, int32 VictimHitstopFrames, float GuardQiDamage)
{
	if (!IsAlive())
	{
		return EFeelHitOutcome::Ignored;
	}

	EFeelHitOutcome Outcome = EFeelHitOutcome::Hit;
	float EffectiveDamage = Damage;

	// ---- 阶段 G 防御裁决（服务端权威优先：精防 120ms > 格挡扣气与破防 > 伤害）----
	if (UAbilitySystemComponent* VictimASC = GetOwnerAbilitySystem())
	{
		if (VictimASC->IsOwnerActorAuthoritative())
		{
			// 1) 精防（120ms ParryWindow）：自身免伤免扣气、削敌气、派发 Event.Combat.ParrySuccess
			if (VictimASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_PARRY_WINDOW))
			{
				float AppliedShred = 0.f;
				if (ParryShredQi > 0.f && Instigator)
				{
					if (IAbilitySystemInterface* AttackerASI = Cast<IAbilitySystemInterface>(Instigator))
					{
						if (UAbilitySystemComponent* AttackerASC = AttackerASI->GetAbilitySystemComponent())
						{
							if (AttackerASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetQiAttribute()))
							{
								const float BeforeQi = AttackerASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
								FGameplayEffectContextHandle ShredCtx = AttackerASC->MakeEffectContext();
								ShredCtx.AddSourceObject(GetOwner());
								FGameplayEffectSpec ShredSpec(UGE_QiChange::StaticClass()->GetDefaultObject<UGameplayEffect>(), ShredCtx, 1.f);
								ShredSpec.SetSetByCallerMagnitude(UGE_QiChange::QiSetByCallerKey, -FMath::Abs(ParryShredQi));
								AttackerASC->ApplyGameplayEffectSpecToSelf(ShredSpec);
								const float AfterQi = AttackerASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
								AppliedShred = FMath::Max(0.f, BeforeQi - AfterQi);
							}
						}
					}
				}

				FGameplayEventData ParryEvent;
				ParryEvent.EventTag = TAG_FEEL_EVENT_PARRY_SUCCESS;
				ParryEvent.Instigator = Instigator;
				ParryEvent.Target = GetOwner();
				ParryEvent.EventMagnitude = AppliedShred;
				VictimASC->HandleGameplayEvent(TAG_FEEL_EVENT_PARRY_SUCCESS, &ParryEvent);

				UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 精防成功！弹反 %s（自身免伤免扣气，削敌气 %.1f）"),
					*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), AppliedShred);

				if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
				{
					Recorder->LogEvent(TEXT("parry"), FString::Printf(TEXT("%s parried %s shred=%.1f"),
						*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), AppliedShred));
				}

				OnParried.Broadcast(Instigator, AppliedShred);
				return EFeelHitOutcome::Parried;
			}

			// 2) 格挡态（气架构 §7.1 铁律：同帧先结算格挡耗气与破防判定，再结算伤害）
			if (VictimASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_BLOCKING))
			{
				if (GuardQiDamage > 0.f && VictimASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetQiAttribute()))
				{
					FGameplayEffectContextHandle GuardCtx = VictimASC->MakeEffectContext();
					GuardCtx.AddSourceObject(Instigator ? static_cast<UObject*>(Instigator) : static_cast<UObject*>(this));
					FGameplayEffectSpec GuardSpec(UGE_QiChange::StaticClass()->GetDefaultObject<UGameplayEffect>(), GuardCtx, 1.f);
					GuardSpec.SetSetByCallerMagnitude(UGE_QiChange::QiSetByCallerKey, -FMath::Abs(GuardQiDamage));
					VictimASC->ApplyGameplayEffectSpecToSelf(GuardSpec);
				}

				// PostGameplayEffectExecute 已同步判定是否气空破防
				if (VictimASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN))
				{
					Outcome = EFeelHitOutcome::GuardBroken;
					UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 格挡气空破防，继续结算同帧受击伤害 %.1f"),
						*GetNameSafe(GetOwner()), EffectiveDamage);
				}
				else
				{
					Outcome = EFeelHitOutcome::Blocked;
					EffectiveDamage *= FMath::Clamp(BlockDamageMultiplier, 0.f, 1.f);
					if (EffectiveDamage <= KINDA_SMALL_NUMBER)
					{
						UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 格挡成功抵消来自 %s 的攻击（耗气 %.1f，伤害 0）"),
							*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), GuardQiDamage);
						ApplyLocalHitstop(VictimHitstopFrames);
						return EFeelHitOutcome::Blocked;
					}
				}
			}
		}
	}

	// A 路线：血量归 ASC 的 UFeelAttributeSet 所有；没有 ASC 的载体（老木桩/临时 actor）仍走组件内血量。
	float AppliedDamage = EffectiveDamage;
	bool bRoutedThroughGAS = false;
	const TCHAR* AppliedPath = TEXT("组件内血量");
	if (UAbilitySystemComponent* ASC = GetOwnerAbilitySystem())
	{
		if (ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetHealthAttribute()))
		{
			const float Before = ASC->GetNumericAttribute(UFeelAttributeSet::GetHealthAttribute());

			// 伤害一律走 GE 资产（不存在运行时代造）：数值改动只发生在属性集的 PostGameplayEffectExecute 里
			const UGameplayEffect* Effect = DamageEffect
				? DamageEffect->GetDefaultObject<UGameplayEffect>()
				: nullptr;

			bool bAppliedByEffect = false;
			if (Effect)
			{
				FGameplayEffectContextHandle Context = ASC->MakeEffectContext();
				Context.AddSourceObject(Instigator ? static_cast<UObject*>(Instigator) : static_cast<UObject*>(this));
				FGameplayEffectSpec Spec(Effect, Context, 1.f);
				Spec.SetSetByCallerMagnitude(FName(TEXT("Data.Damage")), -FMath::Abs(EffectiveDamage));
				ASC->ApplyGameplayEffectSpecToSelf(Spec);
				bAppliedByEffect = true;
			}

			const float After = ASC->GetNumericAttribute(UFeelAttributeSet::GetHealthAttribute());

			// GE 没生效（资产 Modifier/SetByCaller 配错）时必须说出来，不能让"打了不掉血"静默发生
			if (bAppliedByEffect && FMath::IsNearlyEqual(After, Before) && EffectiveDamage > 0.f)
			{
				UE_LOG(LogFeel, Warning, TEXT("[FeelDamage] %s 命中 %s 扣血为 0：检查 %s 的 Modifier 指向 Health 且幅度为 SetByCaller(Data.Damage)"),
					*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), *GetNameSafe(Effect));
			}
			AppliedDamage = FMath::Max(0.f, Before - After);
			bRoutedThroughGAS = true;
			AppliedPath = TEXT("GAS 属性(GE)");
		}
	}

	if (!bRoutedThroughGAS)
	{
		Health = FMath::Max(0.f, Health - EffectiveDamage);
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 被 %s 命中：%.1f 伤害（剩余 %.1f / %.1f，受击顿帧 %d 帧 @60，%s）"),
		*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), AppliedDamage, GetHealth(), GetMaxHealth(), VictimHitstopFrames,
		AppliedPath);

	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogEvent(TEXT("hit"), FString::Printf(TEXT("%s <- %s dmg=%.1f"),
			*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), EffectiveDamage));
		Recorder->LogMetric(TEXT("VictimHitstopFrames"), static_cast<float>(VictimHitstopFrames));
	}

	OnDamaged.Broadcast(AppliedDamage, Instigator);

	ApplyLocalHitstop(VictimHitstopFrames);
	return Outcome;
}

void UFeelDamageableComponent::ApplyLocalHitstop(int32 Frames)
{
	if (Frames <= 0)
	{
		return;
	}

	// 与攻击方同一条纪律（帧数据文档 §6.2）：帧是唯一真值，秒只在这里派生。
	// 这样"攻防双方同时冻结"才是同一个时长，而不是一个 4 帧、一个 7 帧。
	const float QuantizedSeconds = Feel::Hitstop::FramesToSeconds(Frames);

	// 表现冻结：只停这个 Actor 的骨骼动画
	if (const ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (USkeletalMeshComponent* Mesh = Character->GetMesh())
		{
			Mesh->GlobalAnimRateScale = 0.f;
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelDamage] 受击顿帧：%d 帧 @60（%.1f ms）"),
		Frames, QuantizedSeconds * 1000.f);

	GetWorld()->GetTimerManager().SetTimer(HitstopTimer, this, &UFeelDamageableComponent::EndLocalHitstop,
		QuantizedSeconds, /*bLoop=*/false);
}

void UFeelDamageableComponent::EndLocalHitstop()
{
	if (const ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (USkeletalMeshComponent* Mesh = Character->GetMesh())
		{
			Mesh->GlobalAnimRateScale = 1.f;
		}
	}

	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogEvent(TEXT("hitstop"), TEXT("victim end"));
	}
}
