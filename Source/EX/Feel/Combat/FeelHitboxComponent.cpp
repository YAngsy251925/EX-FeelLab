// Feel Lab — 统一伤害盒组件实现
#include "Feel/Combat/FeelHitboxComponent.h"

#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"

#include "Feel/FeelTypes.h"
#include "Feel/Combat/CombatHitSweepData.h"
#include "Feel/Combat/FeelDamageableComponent.h"
#include "WeaponEquipComponent.h"

namespace
{
	/** PIE 调试线框开关：1 = 判定帧画出真实扫掠胶囊与命中结果色标；0 = 关闭 */
	TAutoConsoleVariable<int32> CVarFeelDebugHitbox(
		TEXT("Feel.DebugHitbox"),
		1,
		TEXT("1 = 绘制伤害盒扫掠胶囊与命中结果（绿=命中 / 蓝=格挡 / 金=精防 / 紫=破防）；0 = 关闭"),
		ECVF_Cheat);

	bool ShouldDrawHitboxDebug(const UWorld* World)
	{
		return World != nullptr && !IsRunningCommandlet() && CVarFeelDebugHitbox.GetValueOnGameThread() != 0;
	}
}

UFeelHitboxComponent::UFeelHitboxComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UFeelHitboxComponent::SetCustomBladeComponent(USceneComponent* InBladeComponent, FVector InBaseLocalOffset, FVector InTipLocalOffset)
{
	CustomBladeComponent = InBladeComponent;
	CustomBladeBaseOffset = InBaseLocalOffset;
	CustomBladeTipOffset = InTipLocalOffset;
}

void UFeelHitboxComponent::BeginHitWindow(const FFeelHitboxSweepSpec& InSpec)
{
	ActiveSpec = InSpec;
	HitRecordsThisWindow.Reset();
	bHasPrevBladeSample = false;
	bHitWindowActive = true;
	++ActiveWindowSeq;
}

void UFeelHitboxComponent::EndHitWindow()
{
	bHitWindowActive = false;
	bHasPrevBladeSample = false;
	HitRecordsThisWindow.Reset();
}

bool UFeelHitboxComponent::ResolveWeaponBladeWorldSegment(FVector& OutBase, FVector& OutTip) const
{
	if (const USceneComponent* CustomBlade = CustomBladeComponent.Get())
	{
		const FTransform BladeTM = CustomBlade->GetComponentTransform();
		OutBase = BladeTM.TransformPosition(CustomBladeBaseOffset);
		OutTip = BladeTM.TransformPosition(CustomBladeTipOffset);
		return FVector::DistSquared(OutBase, OutTip) > 1.f;
	}

	if (const AActor* Owner = GetOwner())
	{
		if (const UWeaponEquipComponent* Weapon = Owner->FindComponentByClass<UWeaponEquipComponent>())
		{
			return Weapon->GetWeaponBladeWorldSegment(OutBase, OutTip);
		}
	}

	return false;
}

bool UFeelHitboxComponent::CanHitTargetNow(AActor* Victim, double WorldNow) const
{
	if (!Victim)
	{
		return false;
	}

	const int32 MaxHits = FMath::Max(1, ActiveSpec.MaxHitsPerTarget);
	const FFeelHitTargetRecord* Existing = HitRecordsThisWindow.Find(Victim);
	if (!Existing)
	{
		// 新目标需受 MaxTargets（最多命中不同目标数）约束
		if (ActiveSpec.MaxTargets > 0 && HitRecordsThisWindow.Num() >= ActiveSpec.MaxTargets)
		{
			return false;
		}
		return true;
	}

	if (Existing->HitCount >= MaxHits)
	{
		return false;
	}

	// 多段斩按 WorldTime 判定最小重击间隔（天然帧率无关）
	return (WorldNow - Existing->LastHitWorldTime) >= static_cast<double>(FMath::Max(0.f, ActiveSpec.MinRehitInterval)) - KINDA_SMALL_NUMBER;
}

int32 UFeelHitboxComponent::SampleHitWindow(int32 MoveFrame)
{
	if (!bHitWindowActive)
	{
		return 0;
	}

	AActor* Owner = GetOwner();
	if (!Owner || !GetWorld())
	{
		return 0;
	}

	const uint64 EntryWindowSeq = ActiveWindowSeq;
	int32 NewHits = 0;

	// ---- Tier 1：离线烘焙胶囊段（UCombatHitSweepData，帧率无关、确定性最高）----
	if (ActiveSpec.BakedSweepData && ActiveSpec.BakedSweepData->Segments.Num() > 0)
	{
		const FTransform OwnerTM = Owner->GetActorTransform();
		bool bMatchedBakedFrame = false;
		for (const FCombatSweepSegment& Seg : ActiveSpec.BakedSweepData->Segments)
		{
			if (!bHitWindowActive || ActiveWindowSeq != EntryWindowSeq)
			{
				break;
			}
			if (Seg.Frame == MoveFrame)
			{
				bMatchedBakedFrame = true;
				const FVector WorldStart = OwnerTM.TransformPosition(Seg.Start);
				const FVector WorldEnd = OwnerTM.TransformPosition(Seg.End);
				NewHits += ExecuteSegmentSweep(WorldStart, WorldEnd, FMath::Max(1.f, Seg.Radius), MoveFrame, FColor(255, 110, 30));
			}
		}
		if (bMatchedBakedFrame)
		{
			return NewHits;
		}
	}

	// ---- Tier 2：实时武器刀刃跨帧连续扫掠（防高速挥刀穿模 + 重入早退守卫）----
	FVector CurrBase = FVector::ZeroVector;
	FVector CurrTip = FVector::ZeroVector;
	if (ResolveWeaponBladeWorldSegment(CurrBase, CurrTip))
	{
		const float Radius = FMath::Max(1.f, ActiveSpec.WeaponSweepRadius);
		if (!bHasPrevBladeSample)
		{
			NewHits += ExecuteSegmentSweep(CurrBase, CurrTip, Radius, MoveFrame, FColor::Red);
		}
		else
		{
			const int32 Steps = FMath::Clamp(ActiveSpec.WeaponSubSteps, 1, 8);
			for (int32 Step = 1; Step <= Steps; ++Step)
			{
				// 关键重入守卫：若前一个子步回调（如被精防弹反）已调用 EndHitWindow()，立即中止剩余子步
				if (!bHitWindowActive || ActiveWindowSeq != EntryWindowSeq)
				{
					break;
				}

				const float Alpha = static_cast<float>(Step) / static_cast<float>(Steps);
				const FVector SubBase = FMath::Lerp(PrevBladeBase, CurrBase, Alpha);
				const FVector SubTip = FMath::Lerp(PrevBladeTip, CurrTip, Alpha);
				const FColor StepColor = (Step == Steps) ? FColor::Red : FColor(255, 165, 0);
				NewHits += ExecuteSegmentSweep(SubBase, SubTip, Radius, MoveFrame, StepColor);
			}
		}

		if (bHitWindowActive && ActiveWindowSeq == EntryWindowSeq)
		{
			PrevBladeBase = CurrBase;
			PrevBladeTip = CurrTip;
			bHasPrevBladeSample = true;
		}
		return NewHits;
	}

	// ---- Tier 3：表驱动前方胶囊兜底（徒手/未挂武器网格时使用）----
	const FTransform OwnerTM = Owner->GetActorTransform();
	const FVector WorldStart = OwnerTM.TransformPosition(ActiveSpec.FallbackLocalOffset);
	const FVector WorldEnd = WorldStart + Owner->GetActorForwardVector() * FMath::Max(5.f, ActiveSpec.FallbackForwardLength);
	NewHits += ExecuteSegmentSweep(WorldStart, WorldEnd, FMath::Max(5.f, ActiveSpec.FallbackRadius), MoveFrame, FColor(255, 60, 60));

	return NewHits;
}

int32 UFeelHitboxComponent::ExecuteSegmentSweep(const FVector& WorldStart, const FVector& WorldEnd, float Radius, int32 MoveFrame, const FColor& DebugColor)
{
	AActor* Owner = GetOwner();
	UWorld* World = GetWorld();
	if (!Owner || !World || !bHitWindowActive)
	{
		return 0;
	}

	const uint64 EntryWindowSeq = ActiveWindowSeq;
	const double WorldNow = World->GetTimeSeconds();

	DrawDebugSweepSegment(WorldStart, WorldEnd, Radius, DebugColor, 0.14f);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(FeelHitboxSweep), /*bTraceComplex=*/false, Owner);
	Params.AddIgnoredActor(Owner);

	TArray<FHitResult> Hits;
	World->SweepMultiByChannel(Hits, WorldStart, WorldEnd, FQuat::Identity, SweepChannel,
		FCollisionShape::MakeSphere(Radius), Params);

	int32 NewHits = 0;
	for (const FHitResult& Hit : Hits)
	{
		// 重入守卫：回调中途若关闭或重启了判定窗，立即终止本次扫掠
		if (!bHitWindowActive || ActiveWindowSeq != EntryWindowSeq)
		{
			break;
		}

		AActor* Victim = Hit.GetActor();
		if (!Victim || Victim == Owner || !CanHitTargetNow(Victim, WorldNow))
		{
			continue;
		}

		UFeelDamageableComponent* Damageable = Victim->FindComponentByClass<UFeelDamageableComponent>();
		if (!Damageable || !Damageable->IsAlive())
		{
			continue;
		}

		// 阵营敌我过滤：同阵营免伤
		if (!Damageable->CanBeHarmedBy(ActiveSpec.AttackerTeam))
		{
			continue;
		}

		const FVector ImpactPoint = Hit.ImpactPoint.IsNearlyZero() ? Victim->GetActorLocation() : FVector(Hit.ImpactPoint);
		const FVector ImpactNormal = Hit.ImpactNormal.IsNearlyZero() ? -Owner->GetActorForwardVector() : FVector(Hit.ImpactNormal);

		FFeelDamageContext DamageCtx;
		DamageCtx.Instigator = Owner;
		DamageCtx.Victim = Victim;
		DamageCtx.MoveTag = ActiveSpec.MoveTag;
		DamageCtx.HitBoneName = Hit.BoneName;
		DamageCtx.HitComponentName = Hit.GetComponent() ? Hit.GetComponent()->GetFName() : NAME_None;
		DamageCtx.ImpactPoint = ImpactPoint;
		DamageCtx.ImpactNormal = ImpactNormal;
		DamageCtx.bHasImpactPoint = true;
		DamageCtx.HitStrength = ActiveSpec.HitStrength;
		DamageCtx.BaseDamage = ActiveSpec.Damage;
		DamageCtx.CalculatedDamage = ActiveSpec.Damage;
		DamageCtx.GuardQiDamage = ActiveSpec.GuardQiDamage;
		DamageCtx.VictimHitstopFrames = ActiveSpec.VictimHitstopFrames;

		// 先预登记（防回调重入重复结算），若最终被无敌/拦截忽略（Ignored）再回退计数
		FFeelHitTargetRecord& Record = HitRecordsThisWindow.FindOrAdd(Victim);
		const int32 PrevCount = Record.HitCount;
		const double PrevTime = Record.LastHitWorldTime;
		Record.HitCount = PrevCount + 1;
		Record.LastHitWorldTime = WorldNow;

		const EFeelHitOutcome Outcome = Damageable->ApplyDamageContext(DamageCtx);

		if (Outcome == EFeelHitOutcome::Ignored)
		{
			if (bHitWindowActive && ActiveWindowSeq == EntryWindowSeq)
			{
				if (PrevCount == 0)
				{
					HitRecordsThisWindow.Remove(Victim);
				}
				else if (FFeelHitTargetRecord* Rec = HitRecordsThisWindow.Find(Victim))
				{
					Rec->HitCount = PrevCount;
					Rec->LastHitWorldTime = PrevTime;
				}
			}
			continue;
		}

		DrawDebugHitMarker(ImpactPoint, ImpactNormal, Outcome);

		FFeelHitReport Report;
		Report.Victim = Victim;
		Report.ImpactPoint = ImpactPoint;
		Report.ImpactNormal = ImpactNormal;
		Report.Outcome = Outcome;
		Report.HitDirection = DamageCtx.HitDirection;
		Report.BodyPartTag = DamageCtx.BodyPartTag;
		Report.Damage = DamageCtx.CalculatedDamage;
		Report.QiGainOnHit = ActiveSpec.QiGainOnHit;
		Report.MoveTag = ActiveSpec.MoveTag;
		Report.MoveFrame = MoveFrame;

		OnHitConfirmed.Broadcast(Report);
		++NewHits;
	}

	return NewHits;
}

void UFeelHitboxComponent::DrawDebugSweepSegment(const FVector& Start, const FVector& End, float Radius, const FColor& Color, float Duration) const
{
	UWorld* World = GetWorld();
	if (!ShouldDrawHitboxDebug(World))
	{
		return;
	}

	const FVector Delta = End - Start;
	const float Length = Delta.Size();
	const FVector Mid = (Start + End) * 0.5f;
	const FQuat Rot = Length > KINDA_SMALL_NUMBER
		? FRotationMatrix::MakeFromZ(Delta / Length).ToQuat()
		: FQuat::Identity;

	DrawDebugCapsule(World, Mid, Length * 0.5f + Radius, Radius, Rot, Color, /*bPersistentLines=*/false, Duration, 0, 1.5f);
}

void UFeelHitboxComponent::DrawDebugHitMarker(const FVector& Point, const FVector& Normal, EFeelHitOutcome Outcome) const
{
	UWorld* World = GetWorld();
	if (!ShouldDrawHitboxDebug(World))
	{
		return;
	}

	FColor MarkerColor = FColor::Green;
	switch (Outcome)
	{
	case EFeelHitOutcome::Hit:         MarkerColor = FColor::Green; break;
	case EFeelHitOutcome::Blocked:     MarkerColor = FColor::Cyan; break;
	case EFeelHitOutcome::Parried:     MarkerColor = FColor::Yellow; break;
	case EFeelHitOutcome::GuardBroken: MarkerColor = FColor::Magenta; break;
	default:                           MarkerColor = FColor::White; break;
	}

	DrawDebugSphere(World, Point, 16.f, 12, MarkerColor, /*bPersistentLines=*/false, 0.35f, 0, 2.f);
	DrawDebugDirectionalArrow(World, Point, Point + Normal * 45.f, 12.f, MarkerColor, /*bPersistentLines=*/false, 0.35f, 0, 2.f);
}
