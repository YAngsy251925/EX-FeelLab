// Feel Lab — 气（资源层）
//
// 职责只有三件：
//   1. 只读查询：现在能否支付本招消耗（CanAfford / CanAffordConfigured）
//   2. 结算：扣费与回复（Spend / SpendConfigured / Gain），支持传入 GAS FPredictionKey
//   3. 把数值变化交给属性层（UFeelAttributeSet::Qi），自己不存气
//
// 铁律（见 Docs/FEEL_LAB_气与资源架构_v1.md）：
//   · 气只有一个真值，在 UFeelAttributeSet::Qi；本组件不持有 float 副本
//   · 不消耗 = 不应用任何效果，不是"消耗 0"
//   · 门禁查询不得顺带扣气；扣气只发生在 Spend / SpendConfigured 里
//   · 所有权威数值变化在服务端产生；客户端需经 GA PredictionKey 预测
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayPrediction.h"
#include "FeelQiComponent.generated.h"

class UAbilitySystemComponent;
class UGameplayEffect;

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelQiComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UFeelQiComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// ---- 配置 ----

	/** 保留下限：消耗后必须至少还剩这么多气（气永远打不空） */
	UPROPERTY(EditAnywhere, Category = "Feel|Qi")
	float ReserveFloor = 20.f;

	/** 气变化 GE（原生 UGE_QiChange：Magnitude 取 SetByCaller(Data.Qi)，符号由 Delta 决定） */
	UPROPERTY(EditAnywhere, Category = "Feel|Qi")
	TSubclassOf<UGameplayEffect> QiEffectClass;

	// ---- 只读查询 ----
	UFUNCTION(BlueprintPure, Category = "Feel|Qi")
	float GetQi() const;

	UFUNCTION(BlueprintPure, Category = "Feel|Qi")
	float GetMaxQi() const;

	/** 这笔消耗现在能不能付（含 ReserveFloor 规则）。Cost <= 0 恒为真 */
	UFUNCTION(BlueprintPure, Category = "Feel|Qi")
	bool CanAfford(float Cost) const;

	// ---- 结算 ----
	/** 扣除 Cost；失败时 OutReason 给出可读原因，且**不改动**任何数值 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Qi")
	bool Spend(float Cost, AActor* Instigator, FString& OutReason);

	/** 带 GAS PredictionKey 版本（供薄壳 GA 在 ScopedPredictionWindow 内调用） */
	bool SpendWithPrediction(float Cost, AActor* Instigator, FString& OutReason, FPredictionKey PredictionKey);

	/**
	 * 按招式配置结算：EffectOverride 非空则用该 GE 资产（幅度取它自己的 Qi 消耗 Modifier），
	 * 否则用内置 UGE_QiChange + Cost。门禁与结算都走同一条判定。
	 */
	bool SpendConfigured(const TSoftClassPtr<UGameplayEffect>& EffectOverride, float Cost,
		AActor* Instigator, FString& OutReason, FPredictionKey PredictionKey = FPredictionKey());

	/** 同上，只做门禁查询 */
	bool CanAffordConfigured(const TSoftClassPtr<UGameplayEffect>& EffectOverride, float Cost) const;

	/** 计算招式配置的最终有效消耗（与门禁/报错文案共用单一真相） */
	float ResolveConfiguredCost(const TSoftClassPtr<UGameplayEffect>& EffectOverride, float FallbackCost) const;

	/** 读取某个 GE 类上所有作用于 Qi 的静态消耗 Modifier 之和（非静态或无 Qi 消耗返回 -1） */
	float ResolveEffectMagnitude(const TSoftClassPtr<UGameplayEffect>& EffectOverride) const;

	/** 回复气（命中、完美闪避等）；返回值表示是否真的写入了属性 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Qi")
	bool Gain(float Amount, AActor* Instigator);

private:
	UAbilitySystemComponent* GetOwnerAbilitySystem() const;

	bool ApplyQiDelta(float Delta, AActor* Instigator, const TCHAR* Reason, FString* OutReason,
		FPredictionKey PredictionKey = FPredictionKey());

	/** 订阅属性变化以事件驱动刷新调试 HUD（替代每帧 Tick） */
	void BindDebugHudEvents();
	void UnbindDebugHudEvents();
	void RefreshDebugQiHud() const;

	UFUNCTION()
	void HandleQiChangedForHud(float NewValue, float OldValue, AActor* Instigator);

	TWeakObjectPtr<class UFeelAttributeSet> BoundDebugAttrSet;

	/** 缓存已解析的 GE 覆盖资产，避免门禁热路径重复 LoadSynchronous */
	mutable TMap<FSoftObjectPath, TWeakObjectPtr<UClass>> CachedOverrideClasses;
};
