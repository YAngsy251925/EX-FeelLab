// Feel Lab — 架构化敌方战斗体实现
#include "Feel/Combat/FeelEnemyCharacter.h"

#include "AbilitySystemComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

#include "Character/EXCharacterMovementComponent.h"
#include "Feel/Combat/Abilities/GA_GuardBreak.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/FeelDamageableComponent.h"
#include "Feel/Combat/FeelGameplayTags.h"
#include "Feel/Combat/FeelHitboxComponent.h"
#include "Feel/Combat/FeelQiComponent.h"
#include "Feel/FeelTypes.h"

AFeelEnemyCharacter::AFeelEnemyCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UEXCharacterMovementComponent>(ACharacter::CharacterMovementComponentName))
{
	PrimaryActorTick.bCanEverTick = true;
	bUseControllerRotationYaw = false;
	AutoPossessAI = EAutoPossessAI::Disabled;

	if (UCapsuleComponent* Cap = GetCapsuleComponent())
	{
		Cap->InitCapsuleSize(42.f, 90.f);
		Cap->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Cap->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
	}

	if (UEXCharacterMovementComponent* ExCMC = GetEXCharacterMovement())
	{
		ExCMC->MaxWalkSpeed = 320.f;
	}

	// ---- GAS 数值与能力宿主（AI 直接由自身持有 ASC，Minimal 复制模式）----
	AbilitySystem = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("AbilitySystem"));
	AbilitySystem->SetIsReplicated(true);
	AbilitySystem->SetReplicationMode(EGameplayEffectReplicationMode::Minimal);

	FeelAttributes = CreateDefaultSubobject<UFeelAttributeSet>(TEXT("FeelAttributes"));

	Damageable = CreateDefaultSubobject<UFeelDamageableComponent>(TEXT("Damageable"));
	Damageable->Team = EFeelCombatTeam::Enemy;

	Hitbox = CreateDefaultSubobject<UFeelHitboxComponent>(TEXT("FeelHitbox"));
	QiComponent = CreateDefaultSubobject<UFeelQiComponent>(TEXT("FeelQi"));

	// ---- 占位身体 + 可挥动武器代理（蓝图配真骨骼网格后自动隐藏身体占位）----
	BodyProxyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BodyProxyMesh"));
	BodyProxyMesh->SetupAttachment(RootComponent);
	BodyProxyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderAsset(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (CylinderAsset.Succeeded())
	{
		BodyProxyMesh->SetStaticMesh(CylinderAsset.Object);
		BodyProxyMesh->SetRelativeScale3D(FVector(0.75f, 0.75f, 1.75f));
		BodyProxyMesh->SetRelativeLocation(FVector(0.f, 0.f, -88.f));
	}

	WeaponPivot = CreateDefaultSubobject<USceneComponent>(TEXT("WeaponPivot"));
	WeaponPivot->SetupAttachment(RootComponent);
	WeaponPivot->SetRelativeLocation(FVector(15.f, 22.f, 20.f));

	WeaponBladeMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WeaponBladeMesh"));
	WeaponBladeMesh->SetupAttachment(WeaponPivot);
	WeaponBladeMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WeaponBladeMesh->SetRelativeLocation(FVector(65.f, 0.f, 0.f));
	WeaponBladeMesh->SetRelativeRotation(FRotator(0.f, 0.f, 0.f));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeAsset(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeAsset.Succeeded())
	{
		WeaponBladeMesh->SetStaticMesh(CubeAsset.Object);
		// 沿本地 X 轴延伸 140cm 的可见长刃（宽 10cm，厚 6cm）
		WeaponBladeMesh->SetRelativeScale3D(FVector(1.4f, 0.10f, 0.06f));
	}

	// ---- 头顶 3D 实时状态牌 ----
	StatusText = CreateDefaultSubobject<UTextRenderComponent>(TEXT("StatusText"));
	StatusText->SetupAttachment(RootComponent);
	StatusText->SetRelativeLocation(FVector(0.f, 0.f, 120.f));
	StatusText->SetHorizontalAlignment(EHTA_Center);
	StatusText->SetVerticalAlignment(EVRTA_TextCenter);
	StatusText->SetWorldSize(20.f);
	StatusText->SetTextRenderColor(FColor::White);
}

UAbilitySystemComponent* AFeelEnemyCharacter::GetAbilitySystemComponent() const
{
	return AbilitySystem;
}

UEXCharacterMovementComponent* AFeelEnemyCharacter::GetEXCharacterMovement() const
{
	return Cast<UEXCharacterMovementComponent>(GetCharacterMovement());
}

void AFeelEnemyCharacter::BeginPlay()
{
	Super::BeginPlay();

	// 若蓝图子类已配置真骨骼网格，自动隐藏占位圆柱体
	if (GetMesh() && GetMesh()->GetSkeletalMeshAsset() && BodyProxyMesh)
	{
		BodyProxyMesh->SetVisibility(false, false);
	}

	// 初始化敌方 GAS ASC 与属性集，并授予破防能力
	if (AbilitySystem)
	{
		AbilitySystem->InitAbilityActorInfo(this, this);
		if (FeelAttributes)
		{
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetMaxHealthAttribute(), 100.f);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetHealthAttribute(), 100.f);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetMaxQiAttribute(), 100.f);
			AbilitySystem->SetNumericAttributeBase(UFeelAttributeSet::GetQiAttribute(), 100.f);

			FeelAttributes->OnHealthChanged.AddDynamic(this, &AFeelEnemyCharacter::HandleVitalChanged);
			FeelAttributes->OnQiChanged.AddDynamic(this, &AFeelEnemyCharacter::HandleVitalChanged);
		}
		if (HasAuthority())
		{
			AbilitySystem->GiveAbility(FGameplayAbilitySpec(UGA_GuardBreak::StaticClass(), 1, INDEX_NONE, this));
		}

		GuardBrokenTagHandle = AbilitySystem->RegisterGameplayTagEvent(
			TAG_FEEL_STATE_COMBAT_GUARD_BROKEN, EGameplayTagEventType::NewOrRemoved)
			.AddUObject(this, &AFeelEnemyCharacter::HandleGuardBrokenTagChanged);
	}

	// 注册武器代理刀刃线段给统一伤害盒（X 轴 -60 到 +70 本地偏移，对应 140cm 刀刃）
	if (Hitbox && WeaponBladeMesh)
	{
		Hitbox->SetCustomBladeComponent(WeaponBladeMesh, FVector(-45.f, 0.f, 0.f), FVector(55.f, 0.f, 0.f));
		HitboxConfirmedHandle = Hitbox->OnHitConfirmed.AddUObject(this, &AFeelEnemyCharacter::HandleHitboxConfirmed);
		bHitboxSubscribed = true;
	}

	if (Damageable)
	{
		DamageOutcomeHandle = Damageable->OnHitOutcome.AddUObject(this, &AFeelEnemyCharacter::HandleDamageOutcome);
	}

	if (BodyProxyMesh)
	{
		BodyDynamicMat = BodyProxyMesh->CreateAndSetMaterialInstanceDynamic(0);
	}
	if (WeaponBladeMesh)
	{
		BladeDynamicMat = WeaponBladeMesh->CreateAndSetMaterialInstanceDynamic(0);
	}

	UpdateVisualFeedback(FLinearColor(0.28f, 0.32f, 0.40f, 1.f));
	UpdateWeaponSwingPose(0.f);
	UpdateOverheadStatusText();
}

void AFeelEnemyCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Hitbox)
	{
		Hitbox->EndHitWindow();
		if (bHitboxSubscribed && HitboxConfirmedHandle.IsValid())
		{
			Hitbox->OnHitConfirmed.Remove(HitboxConfirmedHandle);
			HitboxConfirmedHandle.Reset();
			bHitboxSubscribed = false;
		}
	}

	if (Damageable && DamageOutcomeHandle.IsValid())
	{
		Damageable->OnHitOutcome.Remove(DamageOutcomeHandle);
		DamageOutcomeHandle.Reset();
	}

	if (AbilitySystem && GuardBrokenTagHandle.IsValid())
	{
		AbilitySystem->RegisterGameplayTagEvent(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN, EGameplayTagEventType::NewOrRemoved)
			.Remove(GuardBrokenTagHandle);
		GuardBrokenTagHandle.Reset();
	}

	if (FeelAttributes)
	{
		FeelAttributes->OnHealthChanged.RemoveDynamic(this, &AFeelEnemyCharacter::HandleVitalChanged);
		FeelAttributes->OnQiChanged.RemoveDynamic(this, &AFeelEnemyCharacter::HandleVitalChanged);
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AutoResetTimerHandle);
	}

	Super::EndPlay(EndPlayReason);
}

AActor* AFeelEnemyCharacter::ResolveCombatTarget() const
{
	if (ExplicitTarget.IsValid())
	{
		return ExplicitTarget.Get();
	}
	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			return PC->GetPawn();
		}
	}
	return nullptr;
}

FFeelHitboxSweepSpec AFeelEnemyCharacter::BuildEnemyAttackSpec() const
{
	FFeelHitboxSweepSpec Spec;
	Spec.MoveTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Attack.Light.01")), /*ErrorIfNotFound=*/false);
	Spec.Damage = AttackDamage;
	Spec.GuardQiDamage = AttackGuardQiDamage;
	Spec.QiGainOnHit = 5.f;
	Spec.VictimHitstopFrames = AttackHitstopFrames;
	Spec.MaxTargets = 1;
	Spec.AttackerTeam = Damageable ? Damageable->Team : EFeelCombatTeam::Enemy;
	Spec.WeaponSweepRadius = 24.f;
	Spec.WeaponSubSteps = 4;
	Spec.FallbackLocalOffset = FVector(55.f, 0.f, 40.f);
	Spec.FallbackForwardLength = 125.f;
	Spec.FallbackRadius = 42.f;
	return Spec;
}

bool AFeelEnemyCharacter::TriggerAttackCycle()
{
	if (Damageable && !Damageable->IsAlive())
	{
		return false;
	}
	if (CombatState == EFeelEnemyCombatState::Staggered)
	{
		return false;
	}
	if (AbilitySystem && AbilitySystem->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN))
	{
		return false;
	}

	SetCombatState(EFeelEnemyCombatState::Windup, WindupDuration);
	return true;
}

void AFeelEnemyCharacter::EnterStagger(float DurationSeconds, const FString& ReasonText)
{
	if (Hitbox)
	{
		Hitbox->EndHitWindow();
	}
	if (UEXCharacterMovementComponent* ExCMC = GetEXCharacterMovement())
	{
		ExCMC->PopMovementPolicy(TEXT("EnemyAttack"));
		FEXMovementPolicy StaggerPolicy;
		StaggerPolicy.RotationPolicy = EEXRotationPolicy::Locked;
		StaggerPolicy.MaxSpeedScale = 0.f;
		StaggerPolicy.bAllowMoveInput = false;
		ExCMC->PushMovementPolicy(TEXT("EnemyStagger"), StaggerPolicy, 90);
	}
	if (AbilitySystem)
	{
		AbilitySystem->RemoveLooseGameplayTag(TAG_FEEL_STATE_COMBAT_ATTACKING);
	}

	SetCombatState(EFeelEnemyCombatState::Staggered, FMath::Max(0.1f, DurationSeconds));
	UE_LOG(LogFeel, Display, TEXT("[FeelEnemy] %s 进入硬直（%.2fs：%s）"), *GetNameSafe(this), DurationSeconds, *ReasonText);
}

void AFeelEnemyCharacter::ResetCombatant()
{
	if (Hitbox)
	{
		Hitbox->EndHitWindow();
	}
	if (UEXCharacterMovementComponent* ExCMC = GetEXCharacterMovement())
	{
		ExCMC->PopMovementPolicy(TEXT("EnemyAttack"));
		ExCMC->PopMovementPolicy(TEXT("EnemyStagger"));
	}
	if (AbilitySystem)
	{
		AbilitySystem->RemoveLooseGameplayTag(TAG_FEEL_STATE_COMBAT_ATTACKING);
	}
	if (Damageable)
	{
		Damageable->ResetVitalsToMax();
	}

	AttackCooldownRemaining = 0.8f;
	SetCombatState(EFeelEnemyCombatState::Idle, 0.f);
	UpdateOverheadStatusText();
}

void AFeelEnemyCharacter::SetCombatState(EFeelEnemyCombatState NewState, float DurationSeconds)
{
	CombatState = NewState;
	StateElapsed = 0.f;
	StateDuration = DurationSeconds;

	UEXCharacterMovementComponent* ExCMC = GetEXCharacterMovement();

	switch (NewState)
	{
	case EFeelEnemyCombatState::Idle:
	case EFeelEnemyCombatState::Approaching:
		if (Hitbox) { Hitbox->EndHitWindow(); }
		if (ExCMC)
		{
			ExCMC->PopMovementPolicy(TEXT("EnemyAttack"));
			ExCMC->PopMovementPolicy(TEXT("EnemyStagger"));
		}
		if (AbilitySystem)
		{
			AbilitySystem->RemoveLooseGameplayTag(TAG_FEEL_STATE_COMBAT_ATTACKING);
		}
		UpdateVisualFeedback(FLinearColor(0.28f, 0.32f, 0.40f, 1.f));
		break;

	case EFeelEnemyCombatState::Windup:
		if (AbilitySystem)
		{
			AbilitySystem->AddLooseGameplayTag(TAG_FEEL_STATE_COMBAT_ATTACKING);
		}
		// 亮黄色前摇预警：方便玩家目押格挡或 120ms 精防
		UpdateVisualFeedback(FLinearColor(1.0f, 0.82f, 0.10f, 1.f));
		break;

	case EFeelEnemyCombatState::Active:
		ActiveFrameCounter = 0;
		if (ExCMC)
		{
			FEXMovementPolicy AttackPolicy;
			AttackPolicy.RotationPolicy = EEXRotationPolicy::Locked;
			AttackPolicy.MaxSpeedScale = 0.f;
			AttackPolicy.bAllowMoveInput = false;
			ExCMC->PushMovementPolicy(TEXT("EnemyAttack"), AttackPolicy, 60);
		}
		if (Hitbox)
		{
			Hitbox->BeginHitWindow(BuildEnemyAttackSpec());
		}
		// 鲜红色判定窗
		UpdateVisualFeedback(FLinearColor(1.0f, 0.14f, 0.14f, 1.f));
		break;

	case EFeelEnemyCombatState::Recovery:
		if (Hitbox)
		{
			Hitbox->EndHitWindow();
		}
		if (AbilitySystem)
		{
			AbilitySystem->RemoveLooseGameplayTag(TAG_FEEL_STATE_COMBAT_ATTACKING);
		}
		UpdateVisualFeedback(FLinearColor(0.45f, 0.42f, 0.55f, 1.f));
		break;

	case EFeelEnemyCombatState::Staggered:
		// 紫金色硬直反馈
		UpdateVisualFeedback(FLinearColor(0.85f, 0.25f, 1.0f, 1.f));
		break;
	}

	UpdateWeaponSwingPose(0.f);
	UpdateOverheadStatusText();
}

void AFeelEnemyCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// 让头顶 3D 状态牌始终面向玩家镜头，方便 PIE 直接读取
	if (StatusText)
	{
		if (const UWorld* World = GetWorld())
		{
			if (const APlayerController* PC = World->GetFirstPlayerController())
			{
				if (const APlayerCameraManager* CamMgr = PC->PlayerCameraManager)
				{
					const FVector ToCam = CamMgr->GetCameraLocation() - StatusText->GetComponentLocation();
					if (!ToCam.IsNearlyZero())
					{
						StatusText->SetWorldRotation(FRotator(0.f, ToCam.Rotation().Yaw, 0.f));
					}
				}
			}
		}
	}

	if (Damageable && !Damageable->IsAlive())
	{
		return;
	}

	StateElapsed += DeltaSeconds;
	const float Alpha = StateDuration > KINDA_SMALL_NUMBER ? FMath::Clamp(StateElapsed / StateDuration, 0.f, 1.f) : 0.f;

	AActor* Target = ResolveCombatTarget();
	const float DistToTarget = Target ? FVector::Dist2D(GetActorLocation(), Target->GetActorLocation()) : MAX_FLT;

	switch (CombatState)
	{
	case EFeelEnemyCombatState::Idle:
		AttackCooldownRemaining = FMath::Max(0.f, AttackCooldownRemaining - DeltaSeconds);
		if (bAutoAttack && Target)
		{
			if (DistToTarget <= AttackRange && AttackCooldownRemaining <= 0.f)
			{
				TriggerAttackCycle();
			}
			else if (bChaseTarget && DistToTarget > AttackRange * 0.9f && DistToTarget < 1200.f)
			{
				SetCombatState(EFeelEnemyCombatState::Approaching, 0.f);
			}
		}
		break;

	case EFeelEnemyCombatState::Approaching:
		AttackCooldownRemaining = FMath::Max(0.f, AttackCooldownRemaining - DeltaSeconds);
		if (!bAutoAttack || !Target || DistToTarget >= 1200.f)
		{
			SetCombatState(EFeelEnemyCombatState::Idle, 0.f);
		}
		else if (DistToTarget <= AttackRange * 0.88f)
		{
			if (AttackCooldownRemaining <= 0.f)
			{
				TriggerAttackCycle();
			}
			else
			{
				SetCombatState(EFeelEnemyCombatState::Idle, 0.f);
			}
		}
		else
		{
			FVector Dir = Target->GetActorLocation() - GetActorLocation();
			Dir.Z = 0.f;
			if (!Dir.IsNearlyZero())
			{
				Dir.Normalize();
				AddMovementInput(Dir, 1.f);
			}
		}
		break;

	case EFeelEnemyCombatState::Windup:
		// 前 70% 前摇平滑朝向玩家，后 30% 锁定朝向防止临斩瞬间自瞄作弊
		if (Target && Alpha < 0.7f)
		{
			FVector Dir = Target->GetActorLocation() - GetActorLocation();
			Dir.Z = 0.f;
			if (!Dir.IsNearlyZero())
			{
				const FRotator Desired(0.f, Dir.Rotation().Yaw, 0.f);
				SetActorRotation(FMath::RInterpTo(GetActorRotation(), Desired, DeltaSeconds, 8.f));
			}
		}
		UpdateWeaponSwingPose(Alpha);
		if (StateElapsed >= StateDuration)
		{
			SetCombatState(EFeelEnemyCombatState::Active, ActiveDuration);
		}
		break;

	case EFeelEnemyCombatState::Active:
		UpdateWeaponSwingPose(Alpha);
		if (Hitbox)
		{
			Hitbox->SampleHitWindow(ActiveFrameCounter++);
		}
		if (StateElapsed >= StateDuration)
		{
			SetCombatState(EFeelEnemyCombatState::Recovery, RecoveryDuration);
		}
		break;

	case EFeelEnemyCombatState::Recovery:
		UpdateWeaponSwingPose(Alpha);
		if (StateElapsed >= StateDuration)
		{
			AttackCooldownRemaining = AttackInterval;
			SetCombatState(EFeelEnemyCombatState::Idle, 0.f);
		}
		break;

	case EFeelEnemyCombatState::Staggered:
		UpdateWeaponSwingPose(Alpha);
		if (StateElapsed >= StateDuration
			&& (!AbilitySystem || !AbilitySystem->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN)))
		{
			AttackCooldownRemaining = FMath::Max(0.8f, AttackInterval * 0.5f);
			SetCombatState(EFeelEnemyCombatState::Idle, 0.f);
		}
		break;
	}
}

void AFeelEnemyCharacter::UpdateWeaponSwingPose(float StateAlpha)
{
	if (!WeaponPivot)
	{
		return;
	}

	FRotator TargetRot = FRotator(0.f, 25.f, 0.f); // 待机微斜举刀
	switch (CombatState)
	{
	case EFeelEnemyCombatState::Windup:
		// 向右后方蓄力拉刀（-15° -> -95°）
		TargetRot = FRotator(FMath::Lerp(0.f, 25.f, StateAlpha), FMath::Lerp(25.f, -95.f, StateAlpha), 0.f);
		break;
	case EFeelEnemyCombatState::Active:
		// 横斩扫过前方 180°（-95° -> +85°），驱动真实刀刃伤害盒扫掠
		TargetRot = FRotator(0.f, FMath::Lerp(-95.f, 85.f, StateAlpha), 0.f);
		break;
	case EFeelEnemyCombatState::Recovery:
		TargetRot = FRotator(0.f, FMath::Lerp(85.f, 25.f, StateAlpha), 0.f);
		break;
	case EFeelEnemyCombatState::Staggered:
		// 被弹反/破防：兵器下垂后仰
		TargetRot = FRotator(-45.f, -60.f, 0.f);
		break;
	default:
		break;
	}

	WeaponPivot->SetRelativeRotation(TargetRot);
}

void AFeelEnemyCharacter::UpdateVisualFeedback(const FLinearColor& TintColor)
{
	if (BodyDynamicMat)
	{
		BodyDynamicMat->SetVectorParameterValue(TEXT("Color"), TintColor);
		BodyDynamicMat->SetVectorParameterValue(TEXT("BaseColor"), TintColor);
	}
	if (BladeDynamicMat)
	{
		const FLinearColor BladeTint = (CombatState == EFeelEnemyCombatState::Active)
			? FLinearColor(1.0f, 0.08f, 0.08f, 1.f)
			: TintColor;
		BladeDynamicMat->SetVectorParameterValue(TEXT("Color"), BladeTint);
		BladeDynamicMat->SetVectorParameterValue(TEXT("BaseColor"), BladeTint);
	}
}

void AFeelEnemyCharacter::UpdateOverheadStatusText()
{
	if (!StatusText)
	{
		return;
	}

	const float Hp = Damageable ? Damageable->GetHealth() : 0.f;
	const float MaxHp = Damageable ? Damageable->GetMaxHealth() : 100.f;
	const float Qi = QiComponent ? QiComponent->GetQi() : 0.f;
	const float MaxQi = QiComponent ? QiComponent->GetMaxQi() : 100.f;

	const TCHAR* StateLabel = TEXT("IDLE");
	FColor TextColor = FColor::White;
	switch (CombatState)
	{
	case EFeelEnemyCombatState::Approaching: StateLabel = TEXT("CHASE"); TextColor = FColor::Silver; break;
	case EFeelEnemyCombatState::Windup:      StateLabel = TEXT("WINDUP!"); TextColor = FColor::Yellow; break;
	case EFeelEnemyCombatState::Active:      StateLabel = TEXT("ATTACK!"); TextColor = FColor::Red; break;
	case EFeelEnemyCombatState::Recovery:    StateLabel = TEXT("RECOVER"); TextColor = FColor::Cyan; break;
	case EFeelEnemyCombatState::Staggered:   StateLabel = TEXT("STAGGER"); TextColor = FColor::Magenta; break;
	default: break;
	}
	if (AbilitySystem && AbilitySystem->HasMatchingGameplayTag(TAG_FEEL_STATE_COMBAT_GUARD_BROKEN))
	{
		StateLabel = TEXT("GUARD BROKEN");
		TextColor = FColor::Magenta;
	}

	StatusText->SetTextRenderColor(TextColor);
	StatusText->SetText(FText::FromString(FString::Printf(
		TEXT("[%s]\nHP %.0f/%.0f | Qi %.0f/%.0f"), StateLabel, Hp, MaxHp, Qi, MaxQi)));
}

void AFeelEnemyCharacter::HandleVitalChanged(float NewValue, float OldValue, AActor* InstigatorActor)
{
	UpdateOverheadStatusText();
}

void AFeelEnemyCharacter::HandleDamageOutcome(EFeelHitOutcome Outcome, float EffectiveDamage, AActor* InstigatorActor)
{
	UpdateOverheadStatusText();

	if (Damageable && !Damageable->IsAlive() && bAutoResetOnDeath)
	{
		if (Hitbox) { Hitbox->EndHitWindow(); }
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().SetTimer(AutoResetTimerHandle, this, &AFeelEnemyCharacter::ResetCombatant, AutoResetDelay, false);
		}
	}
}

void AFeelEnemyCharacter::HandleHitboxConfirmed(const FFeelHitReport& Report)
{
	// 敌方攻击被玩家 120ms 精防弹反：立即中止伤害盒并进入硬直态
	if (Report.Outcome == EFeelHitOutcome::Parried)
	{
		EnterStagger(ParriedStaggerDuration, TEXT("被玩家精防弹反"));
	}
}

void AFeelEnemyCharacter::HandleGuardBrokenTagChanged(const FGameplayTag CallbackTag, int32 NewCount)
{
	if (NewCount > 0)
	{
		EnterStagger(ParriedStaggerDuration, TEXT("气空破防"));
	}
	else
	{
		UpdateOverheadStatusText();
	}
}

AFeelEnemyCharacter* AFeelEnemyCharacter::SpawnInFrontOfPlayer(const UObject* WorldContextObject, float Distance, bool bInAutoAttack)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!World)
	{
		return nullptr;
	}

	APlayerController* PC = World->GetFirstPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn)
	{
		return nullptr;
	}

	const FVector Forward = Pawn->GetActorForwardVector();
	const FVector Location = Pawn->GetActorLocation() + Forward * FMath::Max(100.f, Distance) + FVector(0.f, 0.f, 10.f);
	const FRotator FacingPlayer = (-Forward).Rotation();

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;

	AFeelEnemyCharacter* Enemy = World->SpawnActor<AFeelEnemyCharacter>(Location, FRotator(0.f, FacingPlayer.Yaw, 0.f), Params);
	if (Enemy)
	{
		Enemy->bAutoAttack = bInAutoAttack;
		Enemy->ExplicitTarget = Pawn;
		UE_LOG(LogFeel, Display, TEXT("[FeelEnemy] 已生成测试敌兵 %s 于 %s（AutoAttack=%d）"),
			*Enemy->GetName(), *Location.ToCompactString(), bInAutoAttack ? 1 : 0);
	}
	return Enemy;
}
