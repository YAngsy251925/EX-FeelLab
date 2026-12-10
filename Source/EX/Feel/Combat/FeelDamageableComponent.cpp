// Feel Lab — 统一受击盒与三段式伤害裁决实现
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

namespace
{
	bool HasValidHealthModifier(const TSubclassOf<UGameplayEffect>& EffectClass)
	{
		if (!EffectClass)
		{
			return false;
		}
		const UGameplayEffect* CDO = EffectClass->GetDefaultObject<UGameplayEffect>();
		if (!CDO)
		{
			return false;
		}
		const FGameplayAttribute HealthAttr = UFeelAttributeSet::GetHealthAttribute();
		for (const FGameplayModifierInfo& Mod : CDO->Modifiers)
		{
			if (Mod.Attribute.IsValid() && Mod.Attribute == HealthAttr)
			{
				return true;
			}
		}
		return false;
	}
}

UFeelDamageableComponent::UFeelDamageableComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	// 默认原生 UGE_HealthChange：与 UGE_QiChange 保持一致，杜绝蓝图 GE 资产属性序列化损坏导致静默 0 伤
	DamageEffect = UGE_HealthChange::StaticClass();
}

void UFeelDamageableComponent::BeginPlay()
{
	Super::BeginPlay();
	EnsureValidDamageEffect();
}

void UFeelDamageableComponent::EnsureValidDamageEffect()
{
	if (!HasValidHealthModifier(DamageEffect))
	{
		if (DamageEffect)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelDamage] %s 的伤害 GE %s 缺少有效 Health Modifier，已自动回退原生 UGE_HealthChange"),
				*GetNameSafe(GetOwner()), *DamageEffect->GetName());
		}
		DamageEffect = UGE_HealthChange::StaticClass();
	}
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

const FFeelHurtboxPart* UFeelDamageableComponent::ResolveHurtboxPart(FName HitBoneName, FName HitComponentName) const
{
	if (HurtboxParts.Num() == 0)
	{
		return nullptr;
	}

	// 1) 优先按命中骨骼名精确匹配
	if (!HitBoneName.IsNone())
	{
		for (const FFeelHurtboxPart& Part : HurtboxParts)
		{
			if (!Part.BoneName.IsNone() && Part.BoneName == HitBoneName)
			{
				return &Part;
			}
		}
	}

	// 2) 其次按独立受击碰撞组件名匹配
	if (!HitComponentName.IsNone())
	{
		for (const FFeelHurtboxPart& Part : HurtboxParts)
		{
			if (!Part.ComponentName.IsNone() && Part.ComponentName == HitComponentName)
			{
				return &Part;
			}
		}
	}

	return nullptr;
}

EFeelHitDirection UFeelDamageableComponent::ComputeHitDirection(const FVector& ImpactPoint, bool bHasImpactPoint, const AActor* Instigator) const
{
	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		return EFeelHitDirection::Front;
	}

	FVector ToSource = FVector::ZeroVector;
	if (Instigator)
	{
		ToSource = Instigator->GetActorLocation() - Owner->GetActorLocation();
	}
	else if (bHasImpactPoint)
	{
		ToSource = ImpactPoint - Owner->GetActorLocation();
	}

	ToSource.Z = 0.f;
	if (ToSource.IsNearlyZero())
	{
		return EFeelHitDirection::Front;
	}
	ToSource.Normalize();

	FVector Forward = Owner->GetActorForwardVector();
	Forward.Z = 0.f;
	Forward.Normalize();

	FVector Right = Owner->GetActorRightVector();
	Right.Z = 0.f;
	Right.Normalize();

	const float DotF = FVector::DotProduct(Forward, ToSource);
	const float DotR = FVector::DotProduct(Right, ToSource);

	if (FMath::Abs(DotF) >= FMath::Abs(DotR))
	{
		return (DotF >= 0.f) ? EFeelHitDirection::Front : EFeelHitDirection::Back;
	}
	return (DotR >= 0.f) ? EFeelHitDirection::Right : EFeelHitDirection::Left;
}

EFeelHitOutcome UFeelDamageableComponent::ApplyHit(float Damage, AActor* Instigator, int32 VictimHitstopFrames, float GuardQiDamage)
{
	FFeelDamageContext Context;
	Context.Instigator = Instigator;
	Context.Victim = GetOwner();
	Context.BaseDamage = Damage;
	Context.CalculatedDamage = Damage;
	Context.GuardQiDamage = GuardQiDamage;
	Context.VictimHitstopFrames = VictimHitstopFrames;
	return ApplyDamageContext(Context);
}

EFeelHitOutcome UFeelDamageableComponent::ApplyDamageContext(FFeelDamageContext& Context)
{
	if (!IsAlive())
	{
		Context.Outcome = EFeelHitOutcome::Ignored;
		return EFeelHitOutcome::Ignored;
	}

	Context.Victim = GetOwner();
	AActor* Instigator = Context.Instigator.Get();
	Context.CalculatedDamage = FMath::Max(0.f, Context.BaseDamage);
	Context.Outcome = EFeelHitOutcome::Hit;

	// =========================================================================
	// Stage 1: Precalculation（相对受击方向 + 身体部位倍率 + 预算加成钩子）
	// =========================================================================
	Context.HitDirection = ComputeHitDirection(Context.ImpactPoint, Context.bHasImpactPoint, Instigator);

	if (const FFeelHurtboxPart* Part = ResolveHurtboxPart(Context.HitBoneName, Context.HitComponentName))
	{
		Context.BodyPartTag = Part->PartTag;
		Context.CalculatedDamage *= FMath::Max(0.f, Part->DamageMultiplier);
		Context.GuardQiDamage *= FMath::Max(0.f, Part->GuardQiMultiplier);
	}

	OnPreCalculateDamage.Broadcast(Context);
	Context.CalculatedDamage = FMath::Max(0.f, Context.CalculatedDamage);

	// =========================================================================
	// Stage 2: Pretake（无敌帧 > 外部拦截钩子 > 120ms 精防 > 格挡扣气与破防）
	// =========================================================================
	UAbilitySystemComponent* VictimASC = GetOwnerAbilitySystem();
	if (VictimASC && VictimASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_IFRAME))
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 处于无敌帧，规避来自 %s 的攻击"),
			*GetNameSafe(GetOwner()), *GetNameSafe(Instigator));
		Context.bNegated = true;
		Context.Outcome = EFeelHitOutcome::Ignored;
		return EFeelHitOutcome::Ignored;
	}

	OnPreTakeDamage.Broadcast(Context);
	if (Context.bNegated)
	{
		Context.CalculatedDamage = 0.f;
		Context.Outcome = EFeelHitOutcome::Ignored;
		OnDamageTaken.Broadcast(Context);
		return EFeelHitOutcome::Ignored;
	}

	if (VictimASC && VictimASC->IsOwnerActorAuthoritative())
	{
		// 2a) 精防（120ms ParryWindow）：自身免伤免扣气、削敌气、派发 Event.Combat.ParrySuccess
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

			Context.CalculatedDamage = 0.f;
			Context.HitStrength = EFeelHitStrength::Parry;
			Context.Outcome = EFeelHitOutcome::Parried;

			UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 精防成功！弹反 %s（自身免伤免扣气，削敌气 %.1f）"),
				*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), AppliedShred);

			if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
			{
				Recorder->LogEvent(TEXT("parry"), FString::Printf(TEXT("%s parried %s shred=%.1f"),
					*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), AppliedShred));
			}

			OnParried.Broadcast(Instigator, AppliedShred);
			OnHitOutcome.Broadcast(EFeelHitOutcome::Parried, 0.f, Instigator);
			OnDamageTaken.Broadcast(Context);
			return EFeelHitOutcome::Parried;
		}

		// 2b) 格挡态（气架构 §7.1 铁律：同帧先结算格挡耗气与破防判定，再结算伤害）
		if (VictimASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_BLOCKING))
		{
			if (Context.GuardQiDamage > 0.f && VictimASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetQiAttribute()))
			{
				FGameplayEffectContextHandle GuardCtx = VictimASC->MakeEffectContext();
				GuardCtx.AddSourceObject(Instigator ? static_cast<UObject*>(Instigator) : static_cast<UObject*>(this));
				FGameplayEffectSpec GuardSpec(UGE_QiChange::StaticClass()->GetDefaultObject<UGameplayEffect>(), GuardCtx, 1.f);
				GuardSpec.SetSetByCallerMagnitude(UGE_QiChange::QiSetByCallerKey, -FMath::Abs(Context.GuardQiDamage));
				VictimASC->ApplyGameplayEffectSpecToSelf(GuardSpec);
			}

			if (VictimASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN))
			{
				Context.Outcome = EFeelHitOutcome::GuardBroken;
				Context.HitStrength = EFeelHitStrength::GuardBreak;
				UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 格挡气空破防，继续结算同帧受击伤害 %.1f"),
					*GetNameSafe(GetOwner()), Context.CalculatedDamage);
			}
			else
			{
				Context.Outcome = EFeelHitOutcome::Blocked;
				Context.CalculatedDamage *= FMath::Clamp(BlockDamageMultiplier, 0.f, 1.f);
				if (Context.CalculatedDamage <= KINDA_SMALL_NUMBER)
				{
					UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 格挡成功抵消来自 %s 的攻击（耗气 %.1f，伤害 0）"),
						*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), Context.GuardQiDamage);
					OnHitOutcome.Broadcast(EFeelHitOutcome::Blocked, 0.f, Instigator);
					OnDamageTaken.Broadcast(Context);
					ApplyLocalHitstop(Context.VictimHitstopFrames);
					return EFeelHitOutcome::Blocked;
				}
			}
		}
	}

	// =========================================================================
	// Stage 3: Taken（GAS GE 权威扣血 + 受击顿帧 + 完整元数据广播）
	// =========================================================================
	const float PendingDamage = Context.CalculatedDamage;
	float AppliedDamage = PendingDamage;
	bool bRoutedThroughGAS = false;
	const TCHAR* AppliedPath = TEXT("组件内血量");

	if (VictimASC && VictimASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetHealthAttribute()))
	{
		EnsureValidDamageEffect();

		const float Before = VictimASC->GetNumericAttribute(UFeelAttributeSet::GetHealthAttribute());
		const UGameplayEffect* Effect = DamageEffect ? DamageEffect->GetDefaultObject<UGameplayEffect>() : nullptr;

		if (Effect)
		{
			FGameplayEffectContextHandle EffectCtx = VictimASC->MakeEffectContext();
			EffectCtx.AddSourceObject(Instigator ? static_cast<UObject*>(Instigator) : static_cast<UObject*>(this));
			FGameplayEffectSpec Spec(Effect, EffectCtx, 1.f);
			Spec.SetSetByCallerMagnitude(UGE_HealthChange::DamageSetByCallerKey, -FMath::Abs(PendingDamage));
			VictimASC->ApplyGameplayEffectSpecToSelf(Spec);
		}

		const float After = VictimASC->GetNumericAttribute(UFeelAttributeSet::GetHealthAttribute());
		AppliedDamage = FMath::Max(0.f, Before - After);
		bRoutedThroughGAS = true;
		AppliedPath = TEXT("GAS 属性(GE)");
	}

	if (!bRoutedThroughGAS)
	{
		Health = FMath::Max(0.f, Health - PendingDamage);
	}

	Context.CalculatedDamage = AppliedDamage;

	UE_LOG(LogFeel, Display, TEXT("[FeelDamage] %s 被 %s 命中：%.1f 伤害（方向=%s 部位=%s 剩余 %.1f / %.1f，顿帧 %d @60，%s）"),
		*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), AppliedDamage,
		*UEnum::GetValueAsString(Context.HitDirection),
		Context.BodyPartTag.IsValid() ? *Context.BodyPartTag.ToString() : TEXT("Default"),
		GetHealth(), GetMaxHealth(), Context.VictimHitstopFrames, AppliedPath);

	if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(this))
	{
		Recorder->LogEvent(TEXT("hit"), FString::Printf(TEXT("%s <- %s dmg=%.1f dir=%d"),
			*GetNameSafe(GetOwner()), *GetNameSafe(Instigator), AppliedDamage, static_cast<int32>(Context.HitDirection)));
		Recorder->LogMetric(TEXT("VictimHitstopFrames"), static_cast<float>(Context.VictimHitstopFrames));
	}

	OnDamaged.Broadcast(AppliedDamage, Instigator);
	OnHitOutcome.Broadcast(Context.Outcome, AppliedDamage, Instigator);
	OnDamageTaken.Broadcast(Context);

	ApplyLocalHitstop(Context.VictimHitstopFrames);
	return Context.Outcome;
}

void UFeelDamageableComponent::ResetVitalsToMax()
{
	if (UAbilitySystemComponent* ASC = GetOwnerAbilitySystem())
	{
		if (ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetMaxHealthAttribute()))
		{
			const float MaxHp = FMath::Max(1.f, ASC->GetNumericAttribute(UFeelAttributeSet::GetMaxHealthAttribute()));
			ASC->SetNumericAttributeBase(UFeelAttributeSet::GetHealthAttribute(), MaxHp);
		}
		if (ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetMaxQiAttribute()))
		{
			const float MaxQ = FMath::Max(1.f, ASC->GetNumericAttribute(UFeelAttributeSet::GetMaxQiAttribute()));
			ASC->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), MaxQ);
		}
	}
	Health = MaxHealth;
}

void UFeelDamageableComponent::ApplyLocalHitstop(int32 Frames)
{
	if (Frames <= 0)
	{
		return;
	}

	const float QuantizedSeconds = Feel::Hitstop::FramesToSeconds(Frames);

	if (const ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		if (USkeletalMeshComponent* Mesh = Character->GetMesh())
		{
			Mesh->GlobalAnimRateScale = 0.f;
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelDamage] 受击顿帧：%d 帧 @60（%.1f ms）"),
		Frames, QuantizedSeconds * 1000.f);

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(HitstopTimer, this, &UFeelDamageableComponent::EndLocalHitstop,
			QuantizedSeconds, /*bLoop=*/false);
	}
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
