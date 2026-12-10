// Feel Lab — 阶段 G 精防窗口能力（GA_FeelParry）
//
// 严格遵守气架构文档 §5：
//   · 点按激活后应用 120ms Duration 原生 GE（UGE_ParryWindow），授予 State.Combat.ParryWindow；
//   · 窗口内受击时由服务端伤害结算（UFeelDamageableComponent）判定精防成功：
//     自身免伤免扣气、对攻击方 ASC 应用 UGE_QiChange(-ShredAmount) 削敌气、派发 Event.Combat.ParrySuccess。
#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "GA_FeelParry.generated.h"

UCLASS()
class EX_API UGA_FeelParry : public UGameplayAbility
{
	GENERATED_BODY()

public:
	UGA_FeelParry();

	/** 精防有效窗口时长（秒），默认 120ms */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Feel|Parry", meta = (ClampMin = "0.02", ClampMax = "0.5"))
	float ParryWindowSeconds = 0.12f;

protected:
	virtual void ActivateAbility(
		const FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo,
		const FGameplayEventData* TriggerEventData) override;
};
