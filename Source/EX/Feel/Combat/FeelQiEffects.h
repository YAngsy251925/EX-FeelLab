// Feel Lab — 气与战斗状态的原生 GameplayEffect 集合（阶段 G）
//
// 为什么全部用原生 C++ 子类而非蓝图 GE 资产：
//   · FGameplayAttribute::AttributeName 是只读派生字段，脚本难以直接改写蓝图 GE 的目标属性；
//   · 原生类可直接在代码里精确绑定 UFeelAttributeSet::GetQiAttribute() 与原生 GameplayTags，
//     在无头自动化测试（-NullRHI）下 100% 零资产依赖稳定运行。
//
// 四个原生 GE：
//   1. UGE_QiChange        — Instant，SetByCaller(Data.Qi) 扣气（负）与回气（正）统一通道
//   2. UGE_QiDrainBlocking — Infinite + Period(0.2s)，格挡持续耗气并授予 State.Combat.Blocking（零 Tick 轮询）
//   3. UGE_ParryWindow     — HasDuration，SetByCaller(Data.Duration)（默认 0.12s）授予 State.Combat.ParryWindow
//   4. UGE_GuardBreak      — HasDuration，SetByCaller(Data.Duration)（默认 1.50s）授予 State.Combat.GuardBroken（不写血量）
#pragma once

#include "CoreMinimal.h"
#include "GameplayEffect.h"
#include "FeelQiEffects.generated.h"

class UTargetTagsGameplayEffectComponent;

/** 1) 瞬时气变化：Magnitude 取 Spec 的 SetByCaller(Data.Qi)，符号自带 */
UCLASS()
class EX_API UGE_QiChange : public UGameplayEffect
{
	GENERATED_BODY()

public:
	UGE_QiChange();

	/** SetByCaller 键名（组件与 GE 共用） */
	static const FName QiSetByCallerKey;
};

/** 1b) 瞬时血量变化：Magnitude 取 Spec 的 SetByCaller(Data.Damage)，作用于 Health，保证无资产环境下伤害也走真 GAS GE 管线 */
UCLASS()
class EX_API UGE_HealthChange : public UGameplayEffect
{
	GENERATED_BODY()

public:
	UGE_HealthChange();

	static const FName DamageSetByCallerKey;
};

/** 2) 格挡持续耗气：Infinite + 0.2s 周期扣气，同时授予 State.Combat.Blocking */
UCLASS()
class EX_API UGE_QiDrainBlocking : public UGameplayEffect
{
	GENERATED_BODY()

public:
	UGE_QiDrainBlocking();
	virtual void PostInitProperties() override;

	/** 默认每次周期扣气量（0.2s × 5Hz = 20 Qi/s） */
	static constexpr float DefaultDrainPeriodSeconds = 0.2f;
	static constexpr float DefaultDrainPerPeriod = 4.0f;

private:
	UPROPERTY()
	TObjectPtr<UTargetTagsGameplayEffectComponent> TargetTagsComponent;
};

/** 3) 精防窗口（默认 120ms）：HasDuration，授予 State.Combat.ParryWindow */
UCLASS()
class EX_API UGE_ParryWindow : public UGameplayEffect
{
	GENERATED_BODY()

public:
	UGE_ParryWindow();
	virtual void PostInitProperties() override;

	static const FName DurationSetByCallerKey;
	static constexpr float DefaultParryWindowSeconds = 0.12f;

private:
	UPROPERTY()
	TObjectPtr<UTargetTagsGameplayEffectComponent> TargetTagsComponent;
};

/** 4) 破防硬直（默认 1.5s）：HasDuration，授予 State.Combat.GuardBroken，严禁写血量 */
UCLASS()
class EX_API UGE_GuardBreak : public UGameplayEffect
{
	GENERATED_BODY()

public:
	UGE_GuardBreak();
	virtual void PostInitProperties() override;

	static const FName DurationSetByCallerKey;
	static constexpr float DefaultGuardBreakSeconds = 1.5f;

private:
	UPROPERTY()
	TObjectPtr<UTargetTagsGameplayEffectComponent> TargetTagsComponent;
};
