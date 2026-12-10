// Feel Lab — 阶段 G 破防硬直能力（GA_GuardBreak）
//
// 严格遵守气架构文档 §5 / §7：
//   · 由服务端 UFeelAttributeSet::PostGameplayEffectExecute 在格挡态气归零时派发 Event.Combat.GuardBreak 触发；
//   · 自动取消活跃的 Block / Attack / Parry 能力，施加 Duration GE（UGE_GuardBreak）授予 State.Combat.GuardBroken；
//   · 向 UEXCharacterMovementComponent 压入最高优先级（Priority=100）Locked 锁死策略，硬直结束对称弹出；
//   · 破防铁律：只施加状态与硬直，绝不修改 Health。
#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "GA_GuardBreak.generated.h"

UCLASS()
class EX_API UGA_GuardBreak : public UGameplayAbility
{
	GENERATED_BODY()

public:
	UGA_GuardBreak();

	/** 破防硬直时长（秒），默认 1.5s */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Feel|GuardBreak", meta = (ClampMin = "0.1", ClampMax = "5.0"))
	float GuardBreakDuration = 1.5f;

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
	void OnGuardBrokenTagChanged(const FGameplayTag CallbackTag, int32 NewCount);

	FDelegateHandle GuardBrokenTagDelegateHandle;
};
