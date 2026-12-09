// Feel Lab — 锁定（Focus）实现
#include "Feel/Combat/FeelFocusComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Input/EXInputSubsystem.h"
#include "Input/EXInputTags.h"
#include "Feel/Combat/FeelDamageableComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogFeelFocus, Log, All);

UFeelFocusComponent::UFeelFocusComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	// 在玩家控制器之后 tick：本组件写 ControlRotation，不能抢在 PlayerController::UpdateRotation（应用鼠标增量）之前
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void UFeelFocusComponent::BeginPlay()
{
	Super::BeginPlay();
	UE_LOG(LogFeelFocus, Display, TEXT("[Focus] %s 就绪（搜索 %.0fcm / 锥 %.0f° / 跟随 %.0f°/s）"),
		*GetNameSafe(GetOwner()), SearchRadius, AcquisitionConeDeg, CameraFollowDegPerSec);
}

void UFeelFocusComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);
}

void UFeelFocusComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// 排到 PlayerController 之后 tick（控制器可能晚于 BeginPlay 才 Possess，所以每帧补一次）
	if (!bOrderedAfterController)
	{
		if (APlayerController* PC = ResolvePlayerController())
		{
			PrimaryComponentTick.AddPrerequisite(PC, PC->PrimaryActorTick);
			bOrderedAfterController = true;
		}
	}

	if (!IsLocked())
	{
		if (State == EFeelFocusState::Locked)
		{
			ReleaseLockWithReason(TEXT("目标失效"));
		}
		return;
	}

	AActor* Target = FocusTarget.Get();

	// 距离/角度越界自动解除
	float AngleDeg = 0.f;
	float Distance = 0.f;
	GetViewMetrics(Target, AngleDeg, Distance);
	if (Distance > BreakDistance)
	{
		ReleaseLockWithReason(TEXT("目标超出脱锁距离"));
		return;
	}
	if (AngleDeg > BreakBehindDeg)
	{
		ReleaseLockWithReason(TEXT("目标跑到视线后方"));
		return;
	}

	// 玩家是否在操控视角：这决定相机归谁。
	// 主判据 = 朝向差（见 PlayerLookDeltaDeg 注释），补充判据 = 视角输入值（映射存在时才生效）。
	// 两者取或：任一成立都算玩家在操控，这段时间本组件不写 ControlRotation。
	const bool bRotationMovedByPlayer = HasPlayerMovedCamera();
	const bool bLookValueActive = LookInputThreshold > 0.f && ReadLookInputMagnitude() > LookInputThreshold;
	if (bRotationMovedByPlayer || bLookValueActive)
	{
		PlayerControlUntil = FPlatformTime::Seconds() + PlayerControlHoldSeconds;
	}
	bPlayerDrivingCamera = FPlatformTime::Seconds() < PlayerControlUntil;

	if (bPlayerDrivingCamera)
	{
		// 玩家操控视角：本帧不写 ControlRotation（控制权交回玩家），并按超时间隔重选目标
		SwitchEvalAccum += DeltaTime;
		if (SwitchEvalAccum >= SwitchEvalSeconds)
		{
			SwitchEvalAccum = 0.f;
			ConsiderSwitch();
		}
	}
	else
	{
		SwitchEvalAccum = 0.f;
		if (bSteerCamera)
		{
			SteerCameraToTarget(DeltaTime);
		}
	}

	// 记下本帧结束时的朝向：下一帧据此判断「玩家有没有在我之外动过相机」
	RememberControlRotation();
}

bool UFeelFocusComponent::HasPlayerMovedCamera() const
{
	const APlayerController* PC = ResolvePlayerController();
	if (!PC || !bHasLastWritten)
	{
		return false;
	}

	const FRotator Now = PC->GetControlRotation();
	const float Dot = FVector::DotProduct(Now.Vector(), LastWrittenRotation.Vector());
	const float DeltaDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Dot, -1.f, 1.f)));
	return DeltaDeg > PlayerLookDeltaDeg;
}

void UFeelFocusComponent::RememberControlRotation()
{
	if (const APlayerController* PC = ResolvePlayerController())
	{
		LastWrittenRotation = PC->GetControlRotation();
		bHasLastWritten = true;
	}
}

// ---------------------------------------------------------------------------
// 操作
// ---------------------------------------------------------------------------

void UFeelFocusComponent::ToggleLock()
{
	if (IsLocked())
	{
		ReleaseLockWithReason(TEXT("玩家解除"));
		return;
	}

	TArray<AActor*> Candidates;
	GatherCandidates(Candidates);
	AActor* Best = PickBestCandidate(Candidates, nullptr, AcquisitionConeDeg);
	if (!Best)
	{
		UE_LOG(LogFeelFocus, Display, TEXT("[Focus] 锁定失败：前方 %.0f° / %.0fcm 内没有可分锁目标（候选 %d 个）"),
			AcquisitionConeDeg, SearchRadius, Candidates.Num());
		return;
	}

	LockOnto(Best);
}

bool UFeelFocusComponent::LockOnto(AActor* NewTarget)
{
	if (!IsTargetValid(NewTarget))
	{
		return false;
	}

	SetTarget(NewTarget, TEXT("锁定"));
	State = EFeelFocusState::Locked;
	SwitchEvalAccum = 0.f;

	// 锁定瞬间若相机不在目标方向上，立刻进入跟随（下一 tick 起按角速度插值）
	bPlayerDrivingCamera = false;
	return true;
}

void UFeelFocusComponent::ReleaseLock()
{
	ReleaseLockWithReason(TEXT("解除"));
}

void UFeelFocusComponent::ReleaseLockWithReason(const TCHAR* Reason)
{
	if (State == EFeelFocusState::Unlocked && !FocusTarget.IsValid())
	{
		return;
	}

	AActor* Old = FocusTarget.Get();
	FocusTarget = nullptr;
	State = EFeelFocusState::Unlocked;
	bPlayerDrivingCamera = false;
	SwitchEvalAccum = 0.f;

	if (bLogFocus)
	{
		UE_LOG(LogFeelFocus, Display, TEXT("[Focus] 解除锁定：%s（原目标 %s）"), Reason, *GetNameSafe(Old));
	}
	OnFocusChanged.Broadcast(Old, nullptr);
}

// ---------------------------------------------------------------------------
// 查询
// ---------------------------------------------------------------------------

FVector UFeelFocusComponent::GetFocusPoint() const
{
	const AActor* Target = FocusTarget.Get();
	if (!Target)
	{
		return GetOwner() ? GetOwner()->GetActorLocation() : FVector::ZeroVector;
	}

	// 包围盒中心比脚底位置更贴「胸口」，近战镜头不容易把目标压在画面下缘
	FBox Bounds = Target->GetComponentsBoundingBox(/*bNonColliding=*/true);
	if (Bounds.IsValid)
	{
		return Bounds.GetCenter();
	}
	return Target->GetActorLocation() + FVector(0.f, 0.f, FocusHeightAboveFeet);
}

FVector UFeelFocusComponent::GetDirectionToFocus() const
{
	if (!GetOwner())
	{
		return FVector::ForwardVector;
	}
	const FVector Dir = GetFocusPoint() - GetOwner()->GetActorLocation();
	return Dir.GetSafeNormal();
}

bool UFeelFocusComponent::GetAimDirection(FVector& OutDir) const
{
	if (!IsLocked())
	{
		return false;
	}
	const FVector Dir = GetDirectionToFocus();
	OutDir = FVector(Dir.X, Dir.Y, 0.f).GetSafeNormal();
	return !OutDir.IsNearlyZero();
}

float UFeelFocusComponent::GetDistanceToFocus() const
{
	const AActor* Target = FocusTarget.Get();
	const AActor* Owner = GetOwner();
	if (!Target || !Owner)
	{
		return -1.f;
	}
	return FVector::Dist(Owner->GetActorLocation(), Target->GetActorLocation());
}

// ---------------------------------------------------------------------------
// 目标选择
// ---------------------------------------------------------------------------

bool UFeelFocusComponent::IsTargetValid(const AActor* Candidate) const
{
	if (!Candidate || Candidate == GetOwner())
	{
		return false;
	}
	if (Candidate->IsActorBeingDestroyed())
	{
		return false;
	}
	return Candidate->FindComponentByClass<UFeelDamageableComponent>() != nullptr;
}

void UFeelFocusComponent::GatherCandidates(TArray<AActor*>& OutCandidates) const
{
	OutCandidates.Reset();

	const UWorld* World = GetWorld();
	const AActor* Owner = GetOwner();
	if (!World || !Owner)
	{
		return;
	}

	// 遍历而不是碰撞查询：假人是 AActor（不一定有 Pawn 碰撞通道），按「有没有伤害组件」筛最稳。
	// 调用频率受限（获取时一次；切换评估每 SwitchEvalSeconds 一次），场景里 actor 数量是人力可控的。
	const FVector Origin = Owner->GetActorLocation();
	const float RadiusSq = FMath::Square(SearchRadius);

	for (TActorIterator<AActor> It(const_cast<UWorld*>(World)); It; ++It)
	{
		AActor* Candidate = *It;
		if (!IsTargetValid(Candidate))
		{
			continue;
		}
		if (FVector::DistSquared(Origin, Candidate->GetActorLocation()) > RadiusSq)
		{
			continue;
		}
		OutCandidates.Add(Candidate);
	}
}

void UFeelFocusComponent::GetViewMetrics(const AActor* Candidate, float& OutAngleDeg, float& OutDistance) const
{
	OutAngleDeg = 180.f;
	OutDistance = TNumericLimits<float>::Max();

	if (!Candidate || !GetOwner())
	{
		return;
	}

	const APlayerController* PC = ResolvePlayerController();
	FVector ViewLoc = GetOwner()->GetActorLocation() + FVector(0.f, 0.f, 80.f);
	FVector ViewDir = GetOwner()->GetActorForwardVector();
	if (PC && PC->PlayerCameraManager)
	{
		ViewLoc = PC->PlayerCameraManager->GetCameraLocation();
		ViewDir = PC->PlayerCameraManager->GetCameraRotation().Vector();
	}

	const FVector ToTarget = GetFocusPoint() - ViewLoc;
	OutDistance = FVector::Dist(GetOwner()->GetActorLocation(), Candidate->GetActorLocation());
	OutAngleDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(ViewDir.GetSafeNormal(), ToTarget.GetSafeNormal()), -1.f, 1.f)));
}

AActor* UFeelFocusComponent::PickBestCandidate(const TArray<AActor*>& Candidates, AActor* CurrentTarget, float ConeDeg) const
{
	AActor* Best = nullptr;
	float BestAngle = TNumericLimits<float>::Max();
	float BestDistance = TNumericLimits<float>::Max();

	TArray<AActor*> Pool = Candidates;
	if (CurrentTarget && !Pool.Contains(CurrentTarget))
	{
		// 当前目标永远参与比较：否则玩家把视角挪开一点就会「自己把自己换掉」
		Pool.Add(CurrentTarget);
	}

	for (AActor* Candidate : Pool)
	{
		if (!IsTargetValid(Candidate))
		{
			continue;
		}

		float Angle = 0.f;
		float Distance = 0.f;
		GetViewMetrics(Candidate, Angle, Distance);
		if (Angle > ConeDeg)
		{
			continue;
		}

		// 角度明显更小 → 换；角度差在重叠容差内 → 取离玩家更近的
		const bool bClearlyCloserToCenter = Angle < BestAngle - SwitchOverlapDeg;
		const bool bOverlapping = FMath::Abs(Angle - BestAngle) <= SwitchOverlapDeg;
		if (Best == nullptr || bClearlyCloserToCenter || (bOverlapping && Distance < BestDistance))
		{
			Best = Candidate;
			BestAngle = Angle;
			BestDistance = Distance;
		}
	}

	return Best;
}

void UFeelFocusComponent::ConsiderSwitch()
{
	AActor* Current = FocusTarget.Get();

	TArray<AActor*> Candidates;
	GatherCandidates(Candidates);
	AActor* Best = PickBestCandidate(Candidates, Current, SwitchConeDeg);
	if (Best && Best != Current)
	{
		float Angle = 0.f;
		float Distance = 0.f;
		GetViewMetrics(Best, Angle, Distance);
		if (bLogFocus)
		{
			UE_LOG(LogFeelFocus, Display, TEXT("[Focus] 切换目标：%s → %s（偏离视线中心 %.0f°，距离 %.0fcm）"),
				*GetNameSafe(Current), *GetNameSafe(Best), Angle, Distance);
		}
		SetTarget(Best, TEXT("视角切换"));
	}
}

void UFeelFocusComponent::SetTarget(AActor* NewTarget, const TCHAR* Reason)
{
	AActor* Old = FocusTarget.Get();
	if (Old == NewTarget)
	{
		return;
	}
	FocusTarget = NewTarget;

	if (bLogFocus)
	{
		float Angle = 0.f;
		float Distance = 0.f;
		GetViewMetrics(NewTarget, Angle, Distance);
		UE_LOG(LogFeelFocus, Display, TEXT("[Focus] %s：%s → %s（偏离视线中心 %.0f°，距离 %.0fcm）"),
			Reason, *GetNameSafe(Old), *GetNameSafe(NewTarget), Angle, Distance);
	}
	OnFocusChanged.Broadcast(Old, NewTarget);
}

// ---------------------------------------------------------------------------
// 相机
// ---------------------------------------------------------------------------

void UFeelFocusComponent::SteerCameraToTarget(float DeltaTime)
{
	APlayerController* PC = ResolvePlayerController();
	if (!PC || !PC->PlayerCameraManager)
	{
		return;
	}

	// 目标点用相机位置算（而不是角色位置）：相机在肩后，用角色位置算会让准星偏一侧
	const FVector CamLoc = PC->PlayerCameraManager->GetCameraLocation();
	const FVector ToTarget = GetFocusPoint() - CamLoc;
	if (ToTarget.SizeSquared() < 1.f)
	{
		return;
	}

	FRotator Desired = ToTarget.Rotation();
	Desired.Roll = 0.f;
	Desired.Pitch = FMath::Clamp(Desired.Pitch, CameraMinPitch, CameraMaxPitch);

	const FRotator Current = PC->GetControlRotation();
	const FRotator Next = FMath::RInterpConstantTo(Current, Desired, DeltaTime, CameraFollowDegPerSec);
	PC->SetControlRotation(Next);
	LastWrittenRotation = Next;
	bHasLastWritten = true;
}

// ---------------------------------------------------------------------------
// 依赖
// ---------------------------------------------------------------------------

APlayerController* UFeelFocusComponent::ResolvePlayerController() const
{
	if (const APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		return Cast<APlayerController>(Pawn->GetController());
	}
	return nullptr;
}

const UEXInputSubsystem* UFeelFocusComponent::ResolveInputSubsystem() const
{
	if (const APlayerController* PC = ResolvePlayerController())
	{
		return UEXInputSubsystem::Get(PC);
	}
	return nullptr;
}

float UFeelFocusComponent::ReadLookInputMagnitude() const
{
	if (const UEXInputSubsystem* Input = ResolveInputSubsystem())
	{
		return Input->GetValue2D(TAG_EX_INPUT_LOOK).Size();
	}
	return 0.f;
}
