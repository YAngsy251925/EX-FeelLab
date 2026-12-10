// Feel Lab — 阶段 G 薄壳攻击能力实现
#include "Feel/Combat/Abilities/GA_FeelAttack.h"

#include "AbilitySystemComponent.h"
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Core/FeelCombatComponent.h"
#include "Feel/FeelTypes.h"

UGA_FeelAttack::UGA_FeelAttack()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;
	bRetriggerInstancedAbility = true;

	SetAssetTags(FGameplayTagContainer(TAG_FEEL_ABILITY_ATTACK));
	ActivationBlockedTags.AddTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN);
}

void UGA_FeelAttack::ActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

	AActor* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
	UFeelCombatComponent* Combat = Avatar ? Avatar->FindComponentByClass<UFeelCombatComponent>() : nullptr;
	if (!Combat)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/true);
		return;
	}

	const FPredictionKey ActivationKey = ActivationInfo.GetActivationPredictionKey();

	FGameplayTag MoveTag;
	FFeelInputIntent Intent;
	FString RejectReason;

	const bool bFromCombatDispatch = Combat->ConsumePendingAbilityAttack(MoveTag, Intent);
	if (!bFromCombatDispatch)
	{
		// 允许直接通过 ASC->TryActivateAbilityByClass 触发默认招式（蓝图 / 自动化测试 / 服务端重放）
		MoveTag = Combat->GetDefaultEntryMoveTag();
		Intent.ActionId = FName(FeelInputAction::Light);
		Intent.Phase = EFeelInputPhase::Pressed;
		Intent.Frame = static_cast<int32>(GFrameCounter);
		Intent.WallSeconds = FPlatformTime::Seconds();
	}

	const bool bExecuted = Combat->ExecuteMoveInternal(MoveTag, Intent, ActivationKey, &RejectReason);
	if (bFromCombatDispatch)
	{
		Combat->ReportPendingAbilityAttackResult(bExecuted, RejectReason);
	}

	if (!bExecuted)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/true);
		return;
	}

	BoundMoveSessionId = Combat->GetMoveSessionId();

	if (!bBoundToCombat)
	{
		Combat->OnMovePolicyRestored.AddDynamic(this, &UGA_FeelAttack::HandleMovePolicyRestored);
		bBoundToCombat = true;
	}
}

void UGA_FeelAttack::HandleMovePolicyRestored()
{
	if (IsActive())
	{
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
	}
}

void UGA_FeelAttack::EndAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	bool bReplicateEndAbility,
	bool bWasCancelled)
{
	AActor* Avatar = ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr;
	UFeelCombatComponent* Combat = Avatar ? Avatar->FindComponentByClass<UFeelCombatComponent>() : nullptr;

	if (Combat && bBoundToCombat)
	{
		Combat->OnMovePolicyRestored.RemoveDynamic(this, &UGA_FeelAttack::HandleMovePolicyRestored);
		bBoundToCombat = false;
	}

	// 仅在外部取消（如破防硬直或服务端拒绝预测回滚）且非连段重入时，对称中止当前招式
	if (bWasCancelled && Combat && BoundMoveSessionId != 0
		&& !Combat->IsRetriggeringAttackAbility()
		&& Combat->GetMoveSessionId() == BoundMoveSessionId)
	{
		Combat->AbortActiveMove(TEXT("GA_FeelAttack 取消/预测回滚"));
	}

	BoundMoveSessionId = 0;

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
