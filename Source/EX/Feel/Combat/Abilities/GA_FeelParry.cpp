// Feel Lab — 阶段 G 精防窗口能力实现
#include "Feel/Combat/Abilities/GA_FeelParry.h"

#include "AbilitySystemComponent.h"
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Combat/FeelQiEffects.h"
#include "Feel/FeelTypes.h"

UGA_FeelParry::UGA_FeelParry()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;

	SetAssetTags(FGameplayTagContainer(TAG_FEEL_ABILITY_PARRY));
	ActivationBlockedTags.AddTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN);
	ActivationBlockedTags.AddTag(TAG_FEEL_STATE_COMBAT_PARRY_WINDOW);
}

void UGA_FeelParry::ActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/true);
		return;
	}

	FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(UGE_ParryWindow::StaticClass(), GetAbilityLevel());
	if (SpecHandle.IsValid())
	{
		SpecHandle.Data->SetSetByCallerMagnitude(UGE_ParryWindow::DurationSetByCallerKey, FMath::Max(0.02f, ParryWindowSeconds));
		ApplyGameplayEffectSpecToOwner(Handle, ActorInfo, ActivationInfo, SpecHandle);
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelGA] %s 开启精防窗口（%.0f ms）"),
		*GetNameSafe(ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr), ParryWindowSeconds * 1000.f);

	// 窗口生命周期完全由 Duration GE 管理（双端自动超时卸载 State.Combat.ParryWindow），能力立即收尾
	EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
}
