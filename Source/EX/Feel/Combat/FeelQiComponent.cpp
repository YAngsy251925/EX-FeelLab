// Feel Lab — 气（资源层）实现
#include "Feel/Combat/FeelQiComponent.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "GameplayEffect.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"

#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/FeelQiEffects.h"

UFeelQiComponent::UFeelQiComponent()
{
	// 资源层完全事件驱动，不开每帧 Tick；调试 HUD 经 OnQiChanged 回调刷新。
	PrimaryComponentTick.bCanEverTick = false;

	// 原生 GE：数值走 GameplayEffect 管线，不在组件里直接改属性
	QiEffectClass = UGE_QiChange::StaticClass();
}

static TAutoConsoleVariable<int32> CVarDebugQi(
	TEXT("Feel.DebugQi"),
	1,
	TEXT("1 = 气变化时在屏幕左上角刷新显示（事件驱动，无 Tick；正式版应删）"),
	ECVF_Cheat);

void UFeelQiComponent::BeginPlay()
{
	Super::BeginPlay();
	BindDebugHudEvents();
	RefreshDebugQiHud();
}

void UFeelQiComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnbindDebugHudEvents();
	CachedOverrideClasses.Reset();
	Super::EndPlay(EndPlayReason);
}

void UFeelQiComponent::BindDebugHudEvents()
{
	UAbilitySystemComponent* ASC = GetOwnerAbilitySystem();
	if (!ASC)
	{
		return;
	}

	const UFeelAttributeSet* ConstSet = ASC->GetSet<UFeelAttributeSet>();
	UFeelAttributeSet* AttrSet = const_cast<UFeelAttributeSet*>(ConstSet);
	if (!AttrSet || BoundDebugAttrSet.Get() == AttrSet)
	{
		return;
	}

	UnbindDebugHudEvents();
	AttrSet->OnQiChanged.AddDynamic(this, &UFeelQiComponent::HandleQiChangedForHud);
	AttrSet->OnMaxQiChanged.AddDynamic(this, &UFeelQiComponent::HandleQiChangedForHud);
	BoundDebugAttrSet = AttrSet;
}

void UFeelQiComponent::UnbindDebugHudEvents()
{
	if (UFeelAttributeSet* AttrSet = BoundDebugAttrSet.Get())
	{
		AttrSet->OnQiChanged.RemoveDynamic(this, &UFeelQiComponent::HandleQiChangedForHud);
		AttrSet->OnMaxQiChanged.RemoveDynamic(this, &UFeelQiComponent::HandleQiChangedForHud);
	}
	BoundDebugAttrSet.Reset();
}

void UFeelQiComponent::HandleQiChangedForHud(float NewValue, float OldValue, AActor* Instigator)
{
	RefreshDebugQiHud();
}

void UFeelQiComponent::RefreshDebugQiHud() const
{
	if (CVarDebugQi.GetValueOnGameThread() == 0 || !GEngine)
	{
		return;
	}

	// 只在本地控制的 Pawn 上画，避免联机时每个角色都刷一行
	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (OwnerPawn && !OwnerPawn->IsLocallyControlled())
	{
		return;
	}

	const FString Message = FString::Printf(TEXT("气 %.0f / %.0f   保留 %.0f（可支付上限 %.0f）"),
		GetQi(), GetMaxQi(), ReserveFloor, FMath::Max(0.f, GetQi() - ReserveFloor));

	// Key 固定：原地覆盖刷新，不堆屏；事件驱动给较长显示时长，不依赖 Tick
	GEngine->AddOnScreenDebugMessage(0x5149, 30.f, FColor::Cyan, Message);
}

UAbilitySystemComponent* UFeelQiComponent::GetOwnerAbilitySystem() const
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

float UFeelQiComponent::GetQi() const
{
	if (const UAbilitySystemComponent* ASC = GetOwnerAbilitySystem())
	{
		if (ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetQiAttribute()))
		{
			return ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
		}
	}
	return 0.f;
}

float UFeelQiComponent::GetMaxQi() const
{
	if (const UAbilitySystemComponent* ASC = GetOwnerAbilitySystem())
	{
		if (ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetMaxQiAttribute()))
		{
			return ASC->GetNumericAttribute(UFeelAttributeSet::GetMaxQiAttribute());
		}
	}
	return 0.f;
}

bool UFeelQiComponent::CanAfford(float Cost) const
{
	if (Cost <= 0.f)
	{
		return true;
	}

	// 保留下限：消耗后至少还剩 ReserveFloor，气永远打不空
	return (GetQi() - Cost) >= ReserveFloor - KINDA_SMALL_NUMBER;
}

bool UFeelQiComponent::Spend(float Cost, AActor* Instigator, FString& OutReason)
{
	return SpendWithPrediction(Cost, Instigator, OutReason, FPredictionKey());
}

bool UFeelQiComponent::SpendWithPrediction(float Cost, AActor* Instigator, FString& OutReason, FPredictionKey PredictionKey)
{
	if (Cost <= 0.f)
	{
		OutReason.Reset();
		return true;    // 免消耗招式：什么都不做
	}

	if (!CanAfford(Cost))
	{
		OutReason = FString::Printf(TEXT("气不足：需要 %.0f（消耗 %.0f + 保留 %.0f），当前 %.0f"),
			Cost + ReserveFloor, Cost, ReserveFloor, GetQi());
		return false;
	}

	// 若 BeginPlay 时 PlayerState 尚未就绪，此处懒补一次 HUD 事件绑定
	if (!BoundDebugAttrSet.IsValid())
	{
		BindDebugHudEvents();
	}

	if (!ApplyQiDelta(-Cost, Instigator, TEXT("招式消耗"), &OutReason, PredictionKey))
	{
		return false;
	}

	OutReason.Reset();
	return true;
}

bool UFeelQiComponent::Gain(float Amount, AActor* Instigator)
{
	if (Amount <= 0.f)
	{
		return false;
	}

	if (!BoundDebugAttrSet.IsValid())
	{
		BindDebugHudEvents();
	}

	FString UnusedReason;
	return ApplyQiDelta(Amount, Instigator, TEXT("回气"), &UnusedReason, FPredictionKey());
}

float UFeelQiComponent::ResolveEffectMagnitude(const TSoftClassPtr<UGameplayEffect>& EffectOverride) const
{
	if (EffectOverride.IsNull())
	{
		return -1.f;
	}

	const FSoftObjectPath Path = EffectOverride.ToSoftObjectPath();
	UClass* Cls = nullptr;
	if (const TWeakObjectPtr<UClass>* Cached = CachedOverrideClasses.Find(Path))
	{
		Cls = Cached->Get();
	}
	if (!Cls)
	{
		Cls = EffectOverride.LoadSynchronous();
		if (Cls)
		{
			CachedOverrideClasses.Add(Path, Cls);
		}
	}
	if (!Cls)
	{
		return -1.f;
	}

	const UGameplayEffect* Effect = Cls->GetDefaultObject<UGameplayEffect>();
	if (!Effect || Effect->Modifiers.Num() == 0)
	{
		return -1.f;
	}

	// 只汇总作用于 Qi 且为负向 Additive 消耗的静态 Modifier，避免把其他属性或回气误判为扣气
	const FGameplayAttribute QiAttr = UFeelAttributeSet::GetQiAttribute();
	float TotalStaticCost = 0.f;
	bool bFoundQiCostModifier = false;
	for (const FGameplayModifierInfo& Mod : Effect->Modifiers)
	{
		if (Mod.Attribute != QiAttr || Mod.ModifierOp != EGameplayModOp::Additive)
		{
			continue;
		}
		float StaticValue = 0.f;
		if (!Mod.ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, StaticValue, nullptr))
		{
			return -1.f;    // 含动态幅度（AttributeBased/SetByCaller）：静态门禁无法预判
		}
		if (StaticValue < 0.f)
		{
			TotalStaticCost += -StaticValue;
			bFoundQiCostModifier = true;
		}
	}

	return bFoundQiCostModifier ? TotalStaticCost : -1.f;
}

float UFeelQiComponent::ResolveConfiguredCost(const TSoftClassPtr<UGameplayEffect>& EffectOverride, float FallbackCost) const
{
	if (!EffectOverride.IsNull())
	{
		const float Magnitude = ResolveEffectMagnitude(EffectOverride);
		if (Magnitude >= 0.f)
		{
			return Magnitude;
		}
	}
	return FMath::Max(0.f, FallbackCost);
}

bool UFeelQiComponent::CanAffordConfigured(const TSoftClassPtr<UGameplayEffect>& EffectOverride, float Cost) const
{
	return CanAfford(ResolveConfiguredCost(EffectOverride, Cost));
}

bool UFeelQiComponent::SpendConfigured(const TSoftClassPtr<UGameplayEffect>& EffectOverride, float Cost,
	AActor* Instigator, FString& OutReason, FPredictionKey PredictionKey)
{
	const float EffectiveCost = ResolveConfiguredCost(EffectOverride, Cost);
	if (!CanAfford(EffectiveCost))
	{
		OutReason = FString::Printf(TEXT("气不足：需要 %.0f（消耗 %.0f + 保留 %.0f），当前 %.0f"),
			EffectiveCost + ReserveFloor, EffectiveCost, ReserveFloor, GetQi());
		return false;
	}

	if (!EffectOverride.IsNull())
	{
		UAbilitySystemComponent* ASC = GetOwnerAbilitySystem();
		if (!ASC || !ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetQiAttribute()))
		{
			OutReason = TEXT("缺少 ASC 或 FeelAttributeSet");
			return false;
		}
		if (!ASC->IsOwnerActorAuthoritative() && !PredictionKey.IsValidForMorePrediction())
		{
			OutReason = TEXT("客户端缺少有效 GAS PredictionKey，禁止直接应用 GE");
			UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s 招式消耗(资产 GE) 被拒：%s"), *GetNameSafe(GetOwner()), *OutReason);
			return false;
		}

		const FSoftObjectPath Path = EffectOverride.ToSoftObjectPath();
		UClass* Cls = nullptr;
		if (const TWeakObjectPtr<UClass>* Cached = CachedOverrideClasses.Find(Path))
		{
			Cls = Cached->Get();
		}
		if (!Cls)
		{
			Cls = EffectOverride.LoadSynchronous();
			if (Cls)
			{
				CachedOverrideClasses.Add(Path, Cls);
			}
		}
		if (!Cls)
		{
			OutReason = FString::Printf(TEXT("找不到 GE 资产 %s"), *EffectOverride.ToString());
			return false;
		}

		if (!BoundDebugAttrSet.IsValid())
		{
			BindDebugHudEvents();
		}

		const float Before = ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
		FGameplayEffectContextHandle Context = ASC->MakeEffectContext();
		Context.AddSourceObject(Instigator ? static_cast<UObject*>(Instigator) : static_cast<UObject*>(this));
		FGameplayEffectSpec Spec(Cls->GetDefaultObject<UGameplayEffect>(), Context, 1.f);
		const FActiveGameplayEffectHandle AppliedHandle = ASC->ApplyGameplayEffectSpecToSelf(Spec, PredictionKey);
		if (!AppliedHandle.WasSuccessfullyApplied())
		{
			OutReason = FString::Printf(TEXT("GE 资产 %s 未成功应用"), *Cls->GetName());
			UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s %s"), *GetNameSafe(GetOwner()), *OutReason);
			return false;
		}

		const float After = ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
		OutReason.Reset();
		RefreshDebugQiHud();
		UE_LOG(LogTemp, Display, TEXT("[FeelQi] %s 招式消耗(资产 GE %s)：%.1f -> %.1f / %.1f"),
			*GetNameSafe(GetOwner()), *Cls->GetName(), Before, After, GetMaxQi());
		return true;
	}

	return SpendWithPrediction(Cost, Instigator, OutReason, PredictionKey);
}

bool UFeelQiComponent::ApplyQiDelta(float Delta, AActor* Instigator, const TCHAR* Reason, FString* OutReason,
	FPredictionKey PredictionKey)
{
	UAbilitySystemComponent* ASC = GetOwnerAbilitySystem();
	if (!ASC || !ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetQiAttribute()))
	{
		const FString Msg = FString::Printf(TEXT("%s 没有 ASC 或缺少 FeelAttributeSet，%s 未生效"),
			*GetNameSafe(GetOwner()), Reason);
		UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s"), *Msg);
		if (OutReason) { *OutReason = Msg; }
		return false;
	}

	// 与 UE 5.8 GAS 权威规则对齐：客户端无有效 PredictionKey 时不得静默假装扣费成功
	if (!ASC->IsOwnerActorAuthoritative() && !PredictionKey.IsValidForMorePrediction())
	{
		const FString Msg = FString::Printf(TEXT("%s 在非权威端缺少有效 PredictionKey，%s 未应用"),
			*GetNameSafe(GetOwner()), Reason);
		UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s"), *Msg);
		if (OutReason) { *OutReason = Msg; }
		return false;
	}

	const bool bCosting = Delta < 0.f;
	TSubclassOf<UGameplayEffect> EffectClass = QiEffectClass;
	if (!EffectClass)
	{
		// 不静默失败：GE 缺失时必须说出来，且**不**退化成直接改属性
		const FString Msg = FString::Printf(TEXT("%s 的 %s 缺少 GE 类（QiEffectClass 未设置），本次不生效"),
			*GetNameSafe(GetOwner()), Reason);
		UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s"), *Msg);
		if (OutReason) { *OutReason = Msg; }
		return false;
	}

	const float Before = ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());

	// 已满时回气是合法的无操作，不算异常（否则会被下面的"未改变"告警误报）
	if (!bCosting && Before >= GetMaxQi() - KINDA_SMALL_NUMBER)
	{
		UE_LOG(LogTemp, Verbose, TEXT("[FeelQi] %s 气已满（%.1f / %.1f），%s 忽略"),
			*GetNameSafe(GetOwner()), Before, GetMaxQi(), Reason);
		return false;
	}

	UGameplayEffect* Effect = EffectClass->GetDefaultObject<UGameplayEffect>();
	FGameplayEffectContextHandle Context = ASC->MakeEffectContext();
	Context.AddSourceObject(Instigator ? static_cast<UObject*>(Instigator) : static_cast<UObject*>(this));
	FGameplayEffectSpec Spec(Effect, Context, 1.f);
	// 幅度走 SetByCaller：符号自带（负=扣，正=回），与 GE_Feel_Damage 的 Data.Damage 同一路径
	Spec.SetSetByCallerMagnitude(UGE_QiChange::QiSetByCallerKey, Delta);
	const FActiveGameplayEffectHandle AppliedHandle = ASC->ApplyGameplayEffectSpecToSelf(Spec, PredictionKey);
	if (!AppliedHandle.WasSuccessfullyApplied())
	{
		const FString Msg = FString::Printf(TEXT("%s 的 %s 应用 GE 失败（Delta=%.1f）"),
			*GetNameSafe(GetOwner()), Reason, Delta);
		UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s"), *Msg);
		if (OutReason) { *OutReason = Msg; }
		return false;
	}

	const float After = ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
	if (FMath::IsNearlyEqual(Before, After))
	{
		const FString Msg = FString::Printf(TEXT("%s 的 %s 未改变气（%.1f -> %.1f，Delta=%.1f），检查 GE 的 Modifier 与 SetByCaller"),
			*GetNameSafe(GetOwner()), Reason, Before, After, Delta);
		UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s"), *Msg);
		if (OutReason) { *OutReason = Msg; }
		return false;
	}

	RefreshDebugQiHud();
	UE_LOG(LogTemp, Display, TEXT("[FeelQi] %s %s：%.1f -> %.1f / %.1f"),
		*GetNameSafe(GetOwner()), Reason, Before, After, GetMaxQi());
	return true;
}
