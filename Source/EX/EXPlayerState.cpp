#include "EXPlayerState.h"

#include "AbilitySystemComponent.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/Abilities/GA_FeelAttack.h"
#include "Feel/Combat/Abilities/GA_FeelBlock.h"
#include "Feel/Combat/Abilities/GA_FeelParry.h"
#include "Feel/Combat/Abilities/GA_GuardBreak.h"

AEXPlayerState::AEXPlayerState()
{
	// 联机：APlayerState 默认 NetUpdateFrequency=1Hz，托管 GAS ASC 必须提频，
	// 否则属性同步、状态标签与预测回滚会出现高达 1000ms 的延迟。
	SetNetUpdateFrequency(100.f);
	SetMinNetUpdateFrequency(33.f);

	// 联机：APlayerState 基类构造里已有 bReplicates = true，这里只需保证 ASC 复制
	AbilitySystem = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystem"));
	AbilitySystem->SetIsReplicated(true);
	// Mixed：自己（Owner）全量复制，其他人只收最小信息（GameplayCue/标签），适合单机 + 少量联机
	AbilitySystem->SetReplicationMode(EGameplayEffectReplicationMode::Mixed);

	FeelAttributes = CreateDefaultSubobject<UFeelAttributeSet>(TEXT("FeelAttributes"));

	// 阶段 G：默认薄壳战斗能力清单（由服务端在 RefreshAbilityActorInfo 幂等授予）
	DefaultCombatAbilities.Add(UGA_FeelAttack::StaticClass());
	DefaultCombatAbilities.Add(UGA_FeelBlock::StaticClass());
	DefaultCombatAbilities.Add(UGA_FeelParry::StaticClass());
	DefaultCombatAbilities.Add(UGA_GuardBreak::StaticClass());

	UE_LOG(LogTemp, Display, TEXT("[Feel] AEXPlayerState 构造：ASC=%s 属性集=%s NetFreq=%.0fHz"),
		*GetNameSafe(AbilitySystem), *GetNameSafe(FeelAttributes), GetNetUpdateFrequency());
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
	GrantDefaultCombatAbilities();

	if (FeelAttributes)
	{
		if (AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxHealthAttribute()) <= 0.f)
		{
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetMaxHealthAttribute(), 100.f);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetHealthAttribute(), 100.f);
		}
		else
		{
			const float MaxHp = AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxHealthAttribute());
			const float ClampedHp = FMath::Clamp(AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetHealthAttribute()), 0.f, MaxHp);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetHealthAttribute(), ClampedHp);
		}

		// 重生 / 换 Pawn 统一气入口（气架构文档 §7.4）：保证 MaxQi 有效且 Qi 在 [0, MaxQi] 内
		if (AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxQiAttribute()) <= 0.f)
		{
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetMaxQiAttribute(), 100.f);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), 100.f);
		}
		else
		{
			const float MaxQiVal = AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxQiAttribute());
			const float ClampedQi = FMath::Clamp(AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute()), 0.f, MaxQiVal);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), ClampedQi);
		}
	}

	UE_LOG(LogTemp, Display, TEXT("[Feel] ASC ActorInfo 已刷新：Owner=%s Avatar=%s HP=%.0f/%.0f Qi=%.0f/%.0f"),
		*GetNameSafe(this), *GetNameSafe(InAvatar),
		AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetHealthAttribute()),
		AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxHealthAttribute()),
		AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetQiAttribute()),
		AbilitySystem->GetNumericAttribute(UFeelAttributeSet::GetMaxQiAttribute()));
}

void AEXPlayerState::GrantDefaultCombatAbilities()
{
	if (bDefaultAbilitiesGranted || !AbilitySystem || !HasAuthority())
	{
		return;
	}

	int32 GrantedCount = 0;
	for (const TSubclassOf<UGameplayAbility>& AbilityClass : DefaultCombatAbilities)
	{
		if (AbilityClass)
		{
			AbilitySystem->GiveAbility(FGameplayAbilitySpec(AbilityClass, 1, INDEX_NONE, this));
			++GrantedCount;
		}
	}

	bDefaultAbilitiesGranted = true;
	UE_LOG(LogTemp, Display, TEXT("[Feel] AEXPlayerState %s 已授予 %d 项阶段 G 默认战斗能力"),
		*GetNameSafe(this), GrantedCount);
}
