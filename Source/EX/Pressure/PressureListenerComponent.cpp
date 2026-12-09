// Copyright Epic Games, Inc. All Rights Reserved.

#include "PressureListenerComponent.h"

#include "PressureDirectorSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogPressureListener, Log, All);

namespace
{
	/** 血量反射属性名（ACombatCharacter / ACombatEnemy 都有这两个 UPROPERTY） */
	const FName HealthPropertyName(TEXT("CurrentHP"));
	const FName MaxHealthPropertyName(TEXT("MaxHP"));
}

// ---------------------------------------------------------------------------
// 构造 / 生命周期
// ---------------------------------------------------------------------------

UPressureListenerComponent::UPressureListenerComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	// 采集器只在本地玩家上跑，不需要网络复制
	SetIsReplicatedByDefault(false);
}

void UPressureListenerComponent::BeginPlay()
{
	Super::BeginPlay();

	// 先把血量快照读一次，让第一帧的采样有值
	float Current = 0.0f;
	float Max = 0.0f;
	if (ReadOwnerHealth(Current, Max))
	{
		SnapshotCurrent = Current;
		SnapshotMax = Max;
		bEverSawPositiveHealth = Current > 0.0f;
	}

	if (bAutoRegister)
	{
		RegisterWithDirector();
	}
}

void UPressureListenerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnregisterFromDirector();

	Super::EndPlay(EndPlayReason);
}

void UPressureListenerComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	UPressureDirectorSubsystem* Director = GetDirector();
	if (Director == nullptr)
	{
		return;
	}

	// Tick 里兜底注册：BeginPlay 时 World 子系统可能还没就绪（或组件是运行时动态添加的）
	if (bAutoRegister && !bRegistered)
	{
		RegisterWithDirector();
		if (!bRegistered)
		{
			return;
		}
	}

	if (!bRegistered)
	{
		return;
	}

	const float Now = GetNow();

	// 连段自然中断检测（每帧都查，成本可忽略）
	if (bComboActive && (Now - LastHitLandedTime) > ComboBreakGraceSeconds)
	{
		bComboActive = false;
		FeedEvent(EPressureEventType::PlayerComboBroken, 1.0f, GetOwner(), nullptr);
	}

	// 连续通道采样（低血量占比 / 无伤时长 / 倒地）
	if (bAutoSampleHealth)
	{
		SampleAccumulator += DeltaTime;
		if (SampleAccumulator >= SampleInterval)
		{
			SampleAccumulator = 0.0f;
			SampleContinuousChannels(Now);
		}
	}
}

// ---------------------------------------------------------------------------
// 通用入口
// ---------------------------------------------------------------------------

void UPressureListenerComponent::ReportEvent(EPressureEventType EventType, float Magnitude)
{
	FeedEvent(EventType, Magnitude, GetOwner(), nullptr);
}

void UPressureListenerComponent::ReportHitTaken(AActor* Causer)
{
	ReportHitTakenAmount(Causer, 1.0f);
}

void UPressureListenerComponent::ReportHitTakenAmount(AActor* Causer, float Magnitude)
{
	const float Now = GetNow();
	LastHitTakenTime = Now;

	// 挨打先断连段：一条受击事件 + 一条断连事件
	if (bComboActive)
	{
		bComboActive = false;
		FeedEvent(EPressureEventType::PlayerComboBroken, 1.0f, GetOwner(), nullptr);
	}

	FeedEvent(EPressureEventType::PlayerHitTaken, Magnitude, Causer, GetOwner());
}

void UPressureListenerComponent::ReportHitLanded(AActor* Victim)
{
	LastHitLandedTime = GetNow();
	bComboActive = true;

	FeedEvent(EPressureEventType::PlayerHitLanded, 1.0f, GetOwner(), Victim);
}

void UPressureListenerComponent::ReportWhiff()
{
	bComboActive = false;
	FeedEvent(EPressureEventType::PlayerWhiff, 1.0f, GetOwner(), nullptr);
}

void UPressureListenerComponent::ReportParry(AActor* Attacker)
{
	FeedEvent(EPressureEventType::PlayerParry, 1.0f, Attacker, GetOwner());
}

void UPressureListenerComponent::ReportPerfectDodge()
{
	FeedEvent(EPressureEventType::PlayerPerfectDodge, 1.0f, GetOwner(), nullptr);
}

void UPressureListenerComponent::ReportHeal(float Amount)
{
	// 治疗量归一：1.0 视为"一次完整恢复"，外部可以按比例给
	const float Magnitude = FMath::Clamp(Amount, 0.1f, 1.0f);
	FeedEvent(EPressureEventType::PlayerHeal, Magnitude, GetOwner(), nullptr);
}

void UPressureListenerComponent::ReportDowned()
{
	bComboActive = false;
	bReportedDown = true;
	FeedEvent(EPressureEventType::PlayerDowned, 1.0f, nullptr, GetOwner());
}

void UPressureListenerComponent::ReportEnemyKilled(AActor* Enemy)
{
	FeedEvent(EPressureEventType::PlayerKilledEnemy, 1.0f, GetOwner(), Enemy);
}

void UPressureListenerComponent::ReportStaminaDepleted()
{
	FeedEvent(EPressureEventType::PlayerStaminaDepleted, 1.0f, GetOwner(), nullptr);
}

void UPressureListenerComponent::ReportComboBroken()
{
	bComboActive = false;
	FeedEvent(EPressureEventType::PlayerComboBroken, 1.0f, GetOwner(), nullptr);
}

// ---------------------------------------------------------------------------
// 起手 / 闪避
// ---------------------------------------------------------------------------

void UPressureListenerComponent::ReportEnemyTelegraph(AActor* Enemy)
{
	// 只记时间戳，不开窗口就不产生事件；避免"敌人抬手"本身就被算成玩家失误
	LastTelegraphTime = GetNow();
}

void UPressureListenerComponent::ReportDodgeInput()
{
	const float Now = GetNow();
	if ((Now - LastTelegraphTime) > TelegraphMemorySeconds)
	{
		// 不在起手窗口内，纯位移躲开，不算完美闪避
		return;
	}

	// 消费掉这一次起手，避免一次起手被连续闪避重复计分
	LastTelegraphTime = -1000.0f;

	FeedEvent(EPressureEventType::PlayerPerfectDodge, 1.0f, GetOwner(), nullptr);
	FeedEvent(EPressureEventType::EnemyTelegraphDodged, 1.0f, nullptr, nullptr);
}

// ---------------------------------------------------------------------------
// 状态查询 / 注册
// ---------------------------------------------------------------------------

void UPressureListenerComponent::SetHealthSnapshot(float CurrentHealth, float MaxHealth)
{
	SnapshotCurrent = CurrentHealth;
	SnapshotMax = FMath::Max(MaxHealth, 0.0f);
	bEverSawPositiveHealth |= CurrentHealth > 0.0f;
}

FPressureState UPressureListenerComponent::GetPressureState() const
{
	FPressureState State;
	if (const UPressureDirectorSubsystem* Director = GetDirector())
	{
		Director->TryGetState(GetTrackedPawn(), State);
	}
	return State;
}

FPressureResponse UPressureListenerComponent::GetPressureResponse() const
{
	if (const UPressureDirectorSubsystem* Director = GetDirector())
	{
		return Director->GetResponseFor(GetTrackedPawn());
	}
	return FPressureResponse();
}

APawn* UPressureListenerComponent::GetTrackedPawn() const
{
	return Cast<APawn>(GetOwner());
}

void UPressureListenerComponent::RegisterWithDirector()
{
	UPressureDirectorSubsystem* Director = GetDirector();
	APawn* Pawn = GetTrackedPawn();
	if (Director == nullptr || Pawn == nullptr)
	{
		return;
	}

	Director->RegisterTrackedPawn(Pawn);
	bRegistered = Director->IsTracked(Pawn);
}

void UPressureListenerComponent::UnregisterFromDirector()
{
	if (!bRegistered)
	{
		return;
	}

	if (UPressureDirectorSubsystem* Director = GetDirector())
	{
		Director->UnregisterTrackedPawn(GetTrackedPawn());
	}
	bRegistered = false;
}

// ---------------------------------------------------------------------------
// 内部
// ---------------------------------------------------------------------------

void UPressureListenerComponent::FeedEvent(EPressureEventType EventType, float Magnitude, AActor* Source, AActor* Target)
{
	UPressureDirectorSubsystem* Director = GetDirector();
	APawn* Pawn = GetTrackedPawn();
	if (Director == nullptr || Pawn == nullptr)
	{
		return;
	}

	// 事件先于注册到达时，就地补注册（组件可能晚于第一帧才激活）
	if (!bRegistered && bAutoRegister)
	{
		RegisterWithDirector();
	}

	FPressureEvent Event = FPressureEvent::Make(EventType, Magnitude);
	Event.Source = Source;
	Event.Target = Target;
	Event.Timestamp = GetNow();

	Director->PushEvent(Pawn, Event);
}

bool UPressureListenerComponent::ReadOwnerHealth(float& OutCurrent, float& OutMax) const
{
	const AActor* Owner = GetOwner();
	if (Owner != nullptr)
	{
		const UClass* OwnerClass = Owner->GetClass();
		const FFloatProperty* CurrentProperty = FindFProperty<FFloatProperty>(OwnerClass, HealthPropertyName);
		const FFloatProperty* MaxProperty = FindFProperty<FFloatProperty>(OwnerClass, MaxHealthPropertyName);

		if (CurrentProperty != nullptr && MaxProperty != nullptr)
		{
			// 只读反射，不改模板代码：CurrentHP / MaxHP 都是 UPROPERTY float
			OutCurrent = CurrentProperty->GetPropertyValue_InContainer(Owner);
			OutMax = MaxProperty->GetPropertyValue_InContainer(Owner);
			return true;
		}
	}

	// 反射失败：退回外部快照
	if (SnapshotMax > 0.0f)
	{
		OutCurrent = SnapshotCurrent;
		OutMax = SnapshotMax;
		return true;
	}

	return false;
}

void UPressureListenerComponent::SampleContinuousChannels(float Now)
{
	UPressureDirectorSubsystem* Director = GetDirector();
	APawn* Pawn = GetTrackedPawn();
	if (Director == nullptr || Pawn == nullptr)
	{
		return;
	}

	float Current = 0.0f;
	float Max = 0.0f;
	if (ReadOwnerHealth(Current, Max) && Max > 0.0f)
	{
		const float HealthRatio = PressureMath::Clamp01(Current / Max);

		// 低血量占比：二元采样，EMA 平滑后就是"最近有多大比例的时间处于低血"
		const float LowHealthSample = (HealthRatio <= LowHealthRatioThreshold) ? 1.0f : 0.0f;
		Director->PushChannelSample(Pawn, EPressureChannel::LowHealthRatio, LowHealthSample);

		// 无伤时长：受击后线性爬升到 1，交给通道 EMA 平滑
		const float SecondsSinceHit = FMath::Max(Now - LastHitTakenTime, 0.0f);
		const float NoDamageSample = PressureMath::Clamp01(SecondsSinceHit / FMath::Max(NoDamageFullSeconds, 0.1f));
		Director->PushChannelSample(Pawn, EPressureChannel::NoDamageUptime, NoDamageSample);

		if (Current > 0.0f)
		{
			bEverSawPositiveHealth = true;
			bReportedDown = false;
		}
		else if (!bReportedDown && bEverSawPositiveHealth)
		{
			// 只报一次（重生后 CurrentHP 回到正值会复位标记）
			ReportDowned();
		}
	}
}

float UPressureListenerComponent::GetNow() const
{
	if (const UWorld* World = GetWorld())
	{
		return World->GetTimeSeconds();
	}
	return 0.0f;
}

UPressureDirectorSubsystem* UPressureListenerComponent::GetDirector() const
{
	return UPressureDirectorSubsystem::Get(this);
}
