#include "EXPlayerState.h"

#include "AbilitySystemComponent.h"
#include "Feel/Combat/FeelAttributeSet.h"

AEXPlayerState::AEXPlayerState()
{
	// 联机：APlayerState 基类构造里已有 bReplicates = true，这里只需保证 ASC 复制
	AbilitySystem = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystem"));
	AbilitySystem->SetIsReplicated(true);
	// Mixed：自己（Owner）全量复制，其他人只收最小信息（GameplayCue/标签），适合单机 + 少量联机
	AbilitySystem->SetReplicationMode(EGameplayEffectReplicationMode::Mixed);

	FeelAttributes = CreateDefaultSubobject<UFeelAttributeSet>(TEXT("FeelAttributes"));

	UE_LOG(LogTemp, Display, TEXT("[Feel] AEXPlayerState 构造：ASC=%s 属性集=%s"),
		*GetNameSafe(AbilitySystem), *GetNameSafe(FeelAttributes));
}

UAbilitySystemComponent* AEXPlayerState::GetAbilitySystemComponent() const
{
	return AbilitySystem;
}

UFeelAttributeSet* AEXPlayerState::GetFeelAttributeSet() const
{
	return FeelAttributes;
}

void AEXPlayerState::RefreshAbilityActorInfo(APawn* InAvatar)
{
	if (!AbilitySystem)
	{
		return;
	}

	// OwnerActor = PlayerState（ASC 的宿主），AvatarActor = Pawn（动画/蒙太奇/骨骼的来源）
	AbilitySystem->InitAbilityActorInfo(this, InAvatar);

	if (FeelAttributes && AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxHealthAttribute()) <= 0.f)
	{
		AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetMaxHealthAttribute(), 100.f);
		AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetHealthAttribute(), 100.f);
	}

	UE_LOG(LogTemp, Display, TEXT("[Feel] ASC ActorInfo 已刷新：Owner=%s Avatar=%s HP=%.0f/%.0f"),
		*GetNameSafe(this), *GetNameSafe(InAvatar),
		AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetHealthAttribute()),
		AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxHealthAttribute()));
}
