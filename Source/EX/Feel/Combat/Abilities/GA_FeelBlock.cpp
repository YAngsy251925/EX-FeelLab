// Feel Lab — 阶段 G 格挡持续耗气能力实现
#include "Feel/Combat/Abilities/GA_FeelBlock.h"

#include "AbilitySystemComponent.h"
#include "GameFramework/Character.h"
#include "Character/EXCharacterMovementComponent.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Combat/FeelQiEffects.h"
#include "Feel/FeelTypes.h"

UGA_FeelBlock::UGA_FeelBlock()
{
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::LocalPredicted;

	SetAssetTags(FGameplayTagContainer(TAG_FEEL_ABILITY_BLOCK));
	ActivationBlockedTags.AddTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN);
	ActivationBlockedTags.AddTag(TAG_FEEL_STATE_COMBAT_DODGING);
}

bool UGA_FeelBlock::CanActivateAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayTagContainer* SourceTags,
	const FGameplayTagContainer* TargetTags,
	FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!Super::CanActivateAbility(Handle, ActorInfo, SourceTags, TargetTags, OptionalRelevantTags))
	{
		return false;
	}

	const UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
	if (!ASC)
	{
		return false;
	}

	// 气已归零时禁止起格挡（防 0 气无限举盾）
	if (ASC->HasAttributeSetForAttribute(UFeelAttributeSet::GetQiAttribute()))
	{
		if (ASC->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute()) <= KINDA_SMALL_NUMBER)
		{
			return false;
		}
	}

	return true;
}

void UGA_FeelBlock::ActivateAbility(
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

	UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr;
	if (!ASC)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/true);
		return;
	}

	// 应用 Infinite + Period 格挡耗气 GE，自动授予 State.Combat.Blocking（禁止 Tick 逐帧扣气）
	FGameplayEffectSpecHandle SpecHandle = MakeOutgoingGameplayEffectSpec(UGE_QiDrainBlocking::StaticClass(), GetAbilityLevel());
	if (SpecHandle.IsValid())
	{
		SpecHandle.Data->SetSetByCallerMagnitude(UGE_QiChange::QiSetByCallerKey, -FMath::Abs(DrainPerPeriod));
		ActiveDrainHandle = ApplyGameplayEffectSpecToOwner(Handle, ActorInfo, ActivationInfo, SpecHandle);
	}

	// 压入 3C 策略栈 CMC：格挡态切朝向相机 + 降移速（Priority=40，可被 Attack/Dodge/GuardBreak 自然压过）
	if (ACharacter* Character = Cast<ACharacter>(ActorInfo->AvatarActor.Get()))
	{
		if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Character->GetCharacterMovement()))
		{
			FEXMovementPolicy BlockPolicy;
			BlockPolicy.RotationPolicy = EEXRotationPolicy::ControllerDesired;
			BlockPolicy.RotationRateYaw = 420.f;
			BlockPolicy.MaxSpeedScale = FMath::Clamp(BlockMoveSpeedScale, 0.f, 1.f);
			BlockPolicy.bAllowMoveInput = true;
			ExCMC->PushMovementPolicy(TEXT("FeelBlock"), BlockPolicy, 40);
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelGA] %s 进入格挡（周期耗气 %.1f / %.2fs）"),
		*GetNameSafe(ActorInfo->AvatarActor.Get()), DrainPerPeriod, UGE_QiDrainBlocking::DefaultDrainPeriodSeconds);
}

void UGA_FeelBlock::InputReleased(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo)
{
	Super::InputReleased(Handle, ActorInfo, ActivationInfo);
	if (IsActive())
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, /*bReplicateEndAbility=*/true, /*bWasCancelled=*/false);
	}
}

void UGA_FeelBlock::EndAbility(
	const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo,
	const FGameplayAbilityActivationInfo ActivationInfo,
	bool bReplicateEndAbility,
	bool bWasCancelled)
{
	if (UAbilitySystemComponent* ASC = ActorInfo ? ActorInfo->AbilitySystemComponent.Get() : nullptr)
	{
		if (ActiveDrainHandle.IsValid())
		{
			ASC->RemoveActiveGameplayEffect(ActiveDrainHandle);
			ActiveDrainHandle.Invalidate();
		}
	}

	if (ACharacter* Character = ActorInfo ? Cast<ACharacter>(ActorInfo->AvatarActor.Get()) : nullptr)
	{
		if (UEXCharacterMovementComponent* ExCMC = Cast<UEXCharacterMovementComponent>(Character->GetCharacterMovement()))
		{
			ExCMC->PopMovementPolicy(TEXT("FeelBlock"));
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelGA] %s 退出格挡（取消=%d）"),
		*GetNameSafe(ActorInfo ? ActorInfo->AvatarActor.Get() : nullptr), bWasCancelled ? 1 : 0);

	Super::EndAbility(Handle, ActorInfo, ActivationInfo, bReplicateEndAbility, bWasCancelled);
}
