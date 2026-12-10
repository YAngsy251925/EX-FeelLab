// Feel Lab — 玩家状态（GAS 数值层的宿主）
//
// 为什么 ASC 放在 PlayerState 而不是 Character：
//   · ASC 的生命周期应当跟"玩家"走，而不是跟某个 Pawn 走。换 Pawn（重生、附身、坐骑）不该丢血量与状态。
//   · 联机时 PlayerState 天然复制给所有客户端，属性变更与 GameplayCue 才能被其他玩家看到。
//   · Character 只作为 Avatar（InitAbilityActorInfo 的第二个参数）。
//
// 当前阶段（单机 + 可复制骨架）：ASC 在这里，ReplicationMode = Mixed（自己全量、别人最小）。
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerState.h"
#include "AbilitySystemInterface.h"
#include "EXPlayerState.generated.h"

class UAbilitySystemComponent;
class UFeelAttributeSet;
class UGameplayAbility;

UCLASS()
class EX_API AEXPlayerState : public APlayerState, public IAbilitySystemInterface
{
	GENERATED_BODY()

public:
	AEXPlayerState();

	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

	UFUNCTION(BlueprintPure, Category = "Feel|Attributes")
	UFeelAttributeSet* GetFeelAttributeSet() const;

	/** 把 ASC 的 ActorInfo 指向指定的 Pawn（Pawn 在 Possess 后调用） */
	void RefreshAbilityActorInfo(APawn* InAvatar);

	/** 阶段 G：在服务端权威授予默认战斗薄壳 GA（幂等，换 Pawn 不重复授予） */
	void GrantDefaultCombatAbilities();

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Attributes")
	TObjectPtr<UAbilitySystemComponent> AbilitySystem;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Attributes")
	TObjectPtr<UFeelAttributeSet> FeelAttributes;

	/** 默认授予的薄壳战斗能力（GA_FeelAttack / GA_FeelBlock / GA_FeelParry / GA_GuardBreak） */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Feel|Abilities")
	TArray<TSubclassOf<UGameplayAbility>> DefaultCombatAbilities;

private:
	bool bDefaultAbilitiesGranted = false;
};
