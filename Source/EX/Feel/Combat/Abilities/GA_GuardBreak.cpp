// Feel Lab — 阶段 G 破防硬直能力实现
#include "Feel/Combat/Abilities/GA_GuardBreak.h"

#include "AbilitySystemComponent.h"
#include "GameFramework/Character.h"
#include "Character/EXCharacterMovementComponent.h"
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Combat/FeelQiEffects.h"
#include "Feel/FeelTypes.h"

UGA_GuardBreak::UGA_GuardBreak()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerInitiated;

	SetAssetTags(FGameplayTagContainer(TAG_FEEL_ABILITY_GUARD_BREAK));

	// 破防触发时立刻打断正在进行的格挡、攻击与精防
	CancelAbilitiesWithTag.AddTag(TAG_FEEL_ABILITY_BLOCK);
	CancelAbilitiesWithTag.AddTag(TAG_FEEL_ABILITY_ATTACK);
	CancelAbilitiesWithTag.AddTag(TAG_FEEL_ABILITY_PARRY);

	// 由服务端属性集气归零事件自动触发
	FAbilityTriggerData TriggerData;
	TriggerData.TriggerTag = TAG_FEEL_EVENT_GUARD_BREAK;
	TriggerData.TriggerSource = EGameplayAbilityTriggerSource::GameplayEvent;
	AbilityTriggers.Add(TriggerData);
}

void UGA_GuardBreak::ActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	Super::ActivateAbility(Handle, ActorInfo, ActivationInfo, TriggerEventData);

	UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
	if (!ASC)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/true);
		return;
	}

	// 施加破防硬直 Duration GE（授予 State.Combat.GuardBroken；严禁写 Health）
	FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(UGE_GuardBreak::StaticClass(), GetAbilityLevel());
	if (SpecHandle.IsValid())
	{
		SpecHandle.Data->SetSetByCallerMagnitude(UGE_GuardBreak::DurationSetByCallerKey, FMath::Max(0.1f, GuardBreakDuration));
		ApplyGameplayEffectSpecToOwner(Handle, ActorInfo, ActivationInfo, SpecHandle);
	}

	// 压入最高优先级 CMC 锁死策略（Priority=100 > HitReact=90 > Dodge=80 > Attack=60 > Block=40）
	if (ACharacter* Character = Cast<ACharacter>(ActorInfo->AvatarActor.Get()))
	{
		if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Character->GetCharacterMovement()))
		{
			FEXMovementPolicy GuardBreakPolicy;
			GuardBreakPolicy.RotationPolicy = EEXRotationPolicy::Locked;
			GuardBreakPolicy.MaxSpeedScale = 0.f;
			GuardBreakPolicy.bAllowMoveInput = false;
			ExCMC->PushMovementPolicy(TEXT("FeelGuardBreak"), GuardBreakPolicy, 100);
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelGA] %s 触发破防硬直（%.2fs，不写血量）"),
		*GetNameSafe(ActorInfo->AvatarActor.Get()), GuardBreakDuration);

	if (!ASC->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
		return;
	}

	// 监听 State.Combat.GuardBroken 消失（自然到期或被驱散）以对称弹出策略并结束能力
	GuardBrokenTagDelegateHandle = ASC->RegisterGameplayTagEvent(
		TAG_FEEL_STATE_COMBAT_GUARD_BROKEN, EGameplayTagEventType::NewOrRemoved)
		.AddUObject(this, &UGA_GuardBreak::OnGuardBrokenTagChanged);
}

void UGA_GuardBreak::OnGuardBrokenTagChanged(const FGameplayTag CallbackTag, int32 NewCount)
{
	if (NewCount <= 0 && IsActive())
	{
		EndAbility(CurrentSpecHandle, CurrentActorInfo, CurrentActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
	}
}

void UGA_GuardBreak::EndAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	bool bReplicateEndAbility,
	bool bWasCancelled)
{
	if (UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr)
	{
		if (GuardBrokenTagDelegateHandle.IsValid())
		{
			ASC->RegisterGameplayTagEvent(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN, EGameplayTagEventType::NewOrRemoved)
				.Remove(GuardBrokenTagDelegateHandle);
			GuardBrokenTagDelegateHandle.Reset();
		}
	}

	if (ACharacter* Character = ActorInfo ? Cast<ACharacter>(ActorInfo->AvatarActor.Get()) : nullptr)
	{
		if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Character->GetCharacterMovement()))
		{
			ExCMC->PopMovementPolicy(TEXT("FeelGuardBreak"));
		}
	}

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
