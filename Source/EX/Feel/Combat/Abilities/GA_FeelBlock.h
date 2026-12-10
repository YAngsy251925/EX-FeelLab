// Feel Lab — 阶段 G 格挡持续耗气能力（GA_FeelBlock）
//
// 严格遵守气架构文档 §5 / §7：
//   · 激活时应用 Infinite + Period(0.2s) 原生 GE（UGE_QiDrainBlocking），授予 State.Combat.Blocking；
//   · 零 Tick 逐帧扣减；松开输入、破防取消或结束时移除 Handle 并弹出 CMC 的 FeelBlock(Priority=40) 策略；
//   · 气归零时由 UFeelAttributeSet::PostGameplayEffectExecute 自动派发 Event.Combat.GuardBreak → UGA_GuardBreak。
#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "ActiveGameplayEffectHandle.h"
#include "GA_FeelBlock.generated.h"

UCLASS()
class EX_API UGA_FeelBlock : public UGameplayAbility
{
	GENERATED_BODY()

public:
	UGA_FeelBlock();

	/** 每个周期（0.2s）的格挡持续耗气量（默认 4.0 = 20 Qi/s） */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Feel|Block", meta = (ClampMin = "0.0"))
	float DrainPerPeriod = 4.0f;

	/** 格挡期间移速倍率（压入 UEXCharacterMovementComponent，Priority=40） */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Feel|Block", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BlockMoveSpeedScale = 0.45f;

	virtual bool CanActivateAbility(
		const FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayTagContainer* SourceTags = nullptr,
		const FGameplayTagContainer* TargetTags = nullptr,
		FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;

	virtual void InputReleased(
		const FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo) override;

protected:
	virtual void ActivateAbility(
		const FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo,
		const FGameplayEventData* TriggerEventData) override;

	virtual void EndAbility(
		const FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo,
		bool bReplicateEndAbility,
		bool bWasCancelled) override;

private:
	FActiveGameplayEffectHandle ActiveDrainHandle;
};
