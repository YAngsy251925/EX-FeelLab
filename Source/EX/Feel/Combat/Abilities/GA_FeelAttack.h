// Feel Lab — 阶段 G 薄壳攻击能力（GA_FeelAttack）
//
// 分工边界（Docs/FEEL_LAB_气与资源架构_v1.md §6.2）：
//   · 本类只做 GAS 薄壳：ActivationBlockedTags 互斥（破防硬直禁止出招）、
//     打开 LocalPredicted FPredictionKey 预测窗口、在取消/服务端拒绝回滚时对称中止招式；
//   · 招式帧推进、窗口求值、顿帧与蒙太奇播控留在 UFeelCombatComponent，保证 A1 = 0 帧手感。
#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "GA_FeelAttack.generated.h"

UCLASS()
class EX_API UGA_FeelAttack : public UGameplayAbility
{
	GENERATED_BODY()

public:
	UGA_FeelAttack();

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
	UFUNCTION()
	void HandleMovePolicyRestored();

	/** 本次激活绑定的招式会话 ID，用于区分外部取消/回滚 vs 连段重入 */
	uint64 BoundMoveSessionId = 0;

	/** 防止重复绑定 OnMovePolicyRestored */
	bool bBoundToCombat = false;
};
