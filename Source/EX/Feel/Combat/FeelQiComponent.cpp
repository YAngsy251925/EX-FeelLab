// Feel Lab — 气（资源层）实现
#include "Feel/Combat/FeelQiComponent.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "GameplayEffect.h"
#include "GameFramework/Actor.h"

#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/FeelQiEffects.h"

UFeelQiComponent::UFeelQiComponent()
{
	// 资源层本身不需要 tick（数值只由事件与 GE 触发）。
	// 这里打开 tick 只为临时调试 HUD（Feel.DebugQi）：CVar 关闭时 TickComponent 立刻返回。
	PrimaryComponentTick.bCanEverTick = true;


	// 原生 GE：数值走 GameplayEffect 管线，不在组件里直接改属性
	QiEffectClass = UGE_QiChange::StaticClass();
}

static TAutoConsoleVariable<int32> CVarDebugQi(
	TEXT("Feel.DebugQi"),
	1,
	TEXT("1 = 屏幕左上角实时显示气（临时调试用，正式版应删）"),
	ECVF_Cheat);

void UFeelQiComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (CVarDebugQi.GetValueOnGameThread() == 0)
	{
		return;
	}

	// 只在本地控制的 Pawn 上画，避免联机时每个角色都刷一行
	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	if (OwnerPawn && !OwnerPawn->IsLocallyControlled())
	{
		return;
	}

	if (!GEngine)
	{
		return;
	}

	const FString Message = FString::Printf(TEXT("气 %.0f / %.0f   保留 %.0f（可支付上限 %.0f）"),
		GetQi(), GetMaxQi(), ReserveFloor, FMath::Max(0.f, GetQi() - ReserveFloor));

	// Key 固定：同一行原地刷新，不会堆屏
	GEngine->AddOnScreenDebugMessage(0x5149, 0.f, FColor::Cyan, Message);
}

void UFeelQiComponent::BeginPlay()
{
	Super::BeginPlay();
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
	if (const UAbilitySystemComponent* ASC = const_cast<UFeelQiComponent*>(this)->GetOwnerAbilitySystem())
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
	if (const UAbilitySystemComponent* ASC = const_cast<UFeelQiComponent*>(this)->GetOwnerAbilitySystem())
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

	ApplyQiDelta(-Cost, Instigator, TEXT("招式消耗"));
	OutReason.Reset();
	return true;
}

bool UFeelQiComponent::Gain(float Amount, AActor* Instigator)
{
	if (Amount <= 0.f)
	{
		return false;
	}
	ApplyQiDelta(Amount, Instigator, TEXT("回气"));
	return true;
}

float UFeelQiComponent::ResolveEffectMagnitude(const TSoftClassPtr<UGameplayEffect>& EffectOverride) const
{
	UClass* Cls = EffectOverride.LoadSynchronous();
	if (!Cls)
	{
		return -1.f;
	}
	const UGameplayEffect* Effect = Cls->GetDefaultObject<UGameplayEffect>();
	if (!Effect || Effect->Modifiers.Num() == 0)
	{
		return -1.f;
	}
	float Static = 0.f;
	if (Effect->Modifiers[0].ModifierMagnitude.GetStaticMagnitudeIfPossible(1.f, Static, nullptr))
	{
		return FMath::Abs(Static);
	}
	return -1.f;    // 非常量幅度（AttributeBased/SetByCaller）：门禁无法预判
}

bool UFeelQiComponent::CanAffordConfigured(const TSoftClassPtr<UGameplayEffect>& EffectOverride, float Cost) const
{
	float EffectiveCost = Cost;
	if (!EffectOverride.IsNull())
	{
		const float Magnitude = ResolveEffectMagnitude(EffectOverride);
		if (Magnitude >= 0.f)
		{
			EffectiveCost = Magnitude;
		}
	}
	return CanAfford(EffectiveCost);
}

bool UFeelQiComponent::SpendConfigured(const TSoftClassPtr<UGameplayEffect>& EffectOverride, float Cost,
	AActor* Instigator, FString& OutReason)
{
	if (!CanAffordConfigured(EffectOverride, Cost))
	{
		const float EffectiveCost = EffectOverride.IsNull() ? Cost : FMath::Max(Cost, ResolveEffectMagnitude(EffectOverride));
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
		UClass* Cls = EffectOverride.LoadSynchronous();
		if (!Cls)
		{
			OutReason = FString::Printf(TEXT("找不到 GE 资产 %s"), *EffectOverride.ToString());
			return false;
		}
		const float Before = ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
		FGameplayEffectContextHandle Context = ASC->MakeEffectContext();
		Context.AddSourceObject(Instigator ? static_cast<UObject*>(Instigator) : static_cast<UObject*>(this));
		FGameplayEffectSpec Spec(Cls->GetDefaultObject<UGameplayEffect>(), Context, 1.f);
		ASC->ApplyGameplayEffectSpecToSelf(Spec);
		const float After = ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
		OutReason.Reset();
		UE_LOG(LogTemp, Display, TEXT("[FeelQi] %s 招式消耗(资产 GE %s)：%.1f -> %.1f / %.1f"),
			*GetNameSafe(GetOwner()), *Cls->GetName(), Before, After, GetMaxQi());
		return true;
	}

	return Spend(Cost, Instigator, OutReason);
}

void UFeelQiComponent::ApplyQiDelta(float Delta, AActor* Instigator, const TCHAR* Reason)
{
	UAbilitySystemComponent* ASC = GetOwnerAbilitySystem();
	if (!ASC || !ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetQiAttribute()))
	{
		UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s 没有 ASC 或缺少 FeelAttributeSet，%s 未生效"),
			*GetNameSafe(GetOwner()), Reason);
		return;
	}

	const bool bCosting = Delta < 0.f;
	TSubclassOf<UGameplayEffect> EffectClass = QiEffectClass;
	if (!EffectClass)
	{
		// 不静默失败：GE 缺失时必须说出来，且**不**退化成直接改属性
		UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s 的 %s 缺少 GE 类（QiEffectClass 未设置），本次不生效"),
			*GetNameSafe(GetOwner()), Reason);
		return;
	}

	const float Before = ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());

	// 已满时回气是合法的无操作，不算异常（否则会被下面的"未改变"告警误报）
	if (!bCosting && Before >= GetMaxQi() - KINDA_SMALL_NUMBER)
	{
		UE_LOG(LogTemp, Verbose, TEXT("[FeelQi] %s 气已满（%.1f / %.1f），%s 忽略"),
			*GetNameSafe(GetOwner()), Before, GetMaxQi(), Reason);
		return;
	}

	UGameplayEffect* Effect = EffectClass->GetDefaultObject<UGameplayEffect>();
	FGameplayEffectContextHandle Context = ASC->MakeEffectContext();
	Context.AddSourceObject(Instigator ? static_cast<UObject*>(Instigator) : static_cast<UObject*>(this));
	FGameplayEffectSpec Spec(Effect, Context, 1.f);
	// 幅度 = ±1 × Level，Level 就是本次绝对值
	// 幅度走 SetByCaller：符号自带（负=扣，正=回），与 GE_Feel_Damage 的 Data.Damage 同一路径
	Spec.SetSetByCallerMagnitude(UGE_QiChange::QiSetByCallerKey, Delta);
	ASC->ApplyGameplayEffectSpecToSelf(Spec);

	const float After = ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute());
	if (FMath::IsNearlyEqual(Before, After))
	{
		UE_LOG(LogTemp, Warning, TEXT("[FeelQi] %s 的 %s 未改变气（%.1f -> %.1f，Delta=%.1f），检查 GE 的 Modifier 与 Level"),
			*GetNameSafe(GetOwner()), Reason, Before, After, Delta);
		return;
	}

	UE_LOG(LogTemp, Display, TEXT("[FeelQi] %s %s：%.1f -> %.1f / %.1f"),
		*GetNameSafe(GetOwner()), Reason, Before, After, GetMaxQi());
}
