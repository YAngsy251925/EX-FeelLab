#include "EXSandboxCharacter.h"

#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Camera/EXCameraComponent.h"
#include "Character/EXCharacterMovementComponent.h"
#include "Feel/Core/FeelCombatComponent.h"
#include "Feel/Debug/FeelDebugHarnessComponent.h"
#include "Input/EXPawnInputComponent.h"
#include "Input/EXInputConfig.h"
#include "WeaponEquipComponent.h"
#include "Feel/Combat/FeelQiComponent.h"
#include "Feel/Combat/FeelFocusComponent.h"
#include "Feel/Combat/FeelAttributeSet.h"
#include "Feel/Combat/FeelDamageableComponent.h"
#include "Feel/Combat/FeelHitboxComponent.h"
#include "Feel/Combat/FeelTrainingDummy.h"
#include "AbilitySystemComponent.h"
#include "EXPlayerState.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"

AEXSandboxCharacter::AEXSandboxCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UEXCharacterMovementComponent>(ACharacter::CharacterMovementComponentName))
{
	PrimaryActorTick.bCanEverTick = true;

	Combat = CreateDefaultSubobject<UFeelCombatComponent>(TEXT("FeelCombat"));
	DebugHarness = CreateDefaultSubobject<UFeelDebugHarnessComponent>(TEXT("FeelDebugHarness"));

	InputAgent = CreateDefaultSubobject<UEXPawnInputComponent>(TEXT("InputAgent"));
	// 键位与动作映射都在资产里；蓝图里可以换成别的配置
	InputAgent->DefaultInputConfig = TSoftObjectPtr<UEXInputConfig>(
		FSoftObjectPath(TEXT("/Game/Input/IC_Sandbox.IC_Sandbox")));

	WeaponEquip = CreateDefaultSubobject<UWeaponEquipComponent>(TEXT("WeaponEquip"));

	QiComponent = CreateDefaultSubobject<UFeelQiComponent>(TEXT("FeelQi"));

	Focus = CreateDefaultSubobject<UFeelFocusComponent>(TEXT("Focus"));

	Damageable = CreateDefaultSubobject<UFeelDamageableComponent>(TEXT("Damageable"));
	Damageable->Team = EFeelCombatTeam::Player;

	Hitbox = CreateDefaultSubobject<UFeelHitboxComponent>(TEXT("FeelHitbox"));

	// 3C CameraModeStack 组件：默认 bAutoActivate=false，保持 GASP 蓝图相机为默认视角；
	// 运行时可通过 EX.Camera.UseModeStack 1 或 SetUseEXCameraModeStack(true) 一键热切换对比。
	EXCamera = CreateDefaultSubobject<UEXCameraComponent>(TEXT("EXCamera"));
	EXCamera->SetupAttachment(RootComponent);
	EXCamera->bAutoActivate = false;

	// GAS 数值层不在角色上：ASC 与属性集由 AEXPlayerState 持有（换 Pawn 不丢血量，联机时可复制）。
	// 这里不创建 ASC。
}

UEXCharacterMovementComponent* AEXSandboxCharacter::GetEXCharacterMovement() const
{
	return Cast<UEXCharacterMovementComponent>(GetCharacterMovement());
}

void AEXSandboxCharacter::SetUseEXCameraModeStack(bool bEnable)
{
	if (!EXCamera)
	{
		return;
	}

	// 将其他 CameraComponent 静音，仅让选中的相机生效，避免 ViewTarget 找不到正确相机
	TInlineComponentArray<UCameraComponent*> Cameras;
	GetComponents<UCameraComponent>(Cameras);
	for (UCameraComponent* Cam : Cameras)
	{
		if (Cam == EXCamera)
		{
			Cam->SetActive(bEnable);
		}
		else
		{
			Cam->SetActive(!bEnable);
		}
	}

	// 启用 CameraModeStack 时，由 UEXCameraMode_LockOn 唯一接管软锁镜头，避免与 Focus 双写 ControlRotation
	if (Focus)
	{
		Focus->bSteerCamera = !bEnable;
	}

	UE_LOG(LogTemp, Display, TEXT("[EXCamera] %s 切换主相机为：%s"),
		*GetNameSafe(this), bEnable ? TEXT("EX CameraModeStack") : TEXT("GASP 默认蓝图相机"));
}

static FAutoConsoleCommandWithWorldAndArgs GEXCameraUseModeStackCmd(
	TEXT("EX.Camera.UseModeStack"),
	TEXT("切换玩家角色是否使用 EX CameraModeStack（0=GASP 蓝图相机，1=EX CameraModeStack）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World)
		{
			return;
		}
		const bool bEnable = (Args.Num() == 0) || (FCString::Atoi(*Args[0]) != 0);
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (AEXSandboxCharacter* Char = Cast<AEXSandboxCharacter>(PC->GetPawn()))
			{
				Char->SetUseEXCameraModeStack(bEnable);
			}
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GFeelBlockCmd(
	TEXT("Feel.Block"),
	TEXT("阶段 G 调试：开启/关闭格挡能力 GA_FeelBlock（1=开始格挡，0=退出格挡）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World) { return; }
		const bool bStart = (Args.Num() == 0) || (FCString::Atoi(*Args[0]) != 0);
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (AEXSandboxCharacter* Char = Cast<AEXSandboxCharacter>(PC->GetPawn()))
			{
				if (UFeelCombatComponent* CombatComp = Char->GetFeelCombat())
				{
					if (bStart) { CombatComp->StartBlock(); }
					else { CombatComp->StopBlock(); }
				}
			}
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GFeelParryCmd(
	TEXT("Feel.Parry"),
	TEXT("阶段 G 调试：触发 120ms 精防窗口 GA_FeelParry"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World) { return; }
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (AEXSandboxCharacter* Char = Cast<AEXSandboxCharacter>(PC->GetPawn()))
			{
				if (UFeelCombatComponent* CombatComp = Char->GetFeelCombat())
				{
					CombatComp->TryParry();
				}
			}
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GFeelSimIncomingHitCmd(
	TEXT("Feel.SimIncomingHit"),
	TEXT("阶段 G 调试：模拟敌人/木桩攻击玩家（参数：[Damage=20] [GuardQiDamage=25]），验证格挡/破防/精防削敌气"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		if (!World) { return; }
		const float Damage = Args.Num() >= 1 ? FCString::Atof(*Args[0]) : 20.f;
		const float GuardQi = Args.Num() >= 2 ? FCString::Atof(*Args[1]) : 25.f;
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			if (AEXSandboxCharacter* Char = Cast<AEXSandboxCharacter>(PC->GetPawn()))
			{
				if (UFeelDamageableComponent* VictimDmg = Char->GetDamageable())
				{
					AActor* Attacker = nullptr;
					for (TActorIterator<AFeelTrainingDummy> It(World); It; ++It)
					{
						Attacker = *It;
						break;
					}
					VictimDmg->ApplyHit(Damage, Attacker, 4, GuardQi);
				}
			}
		}
	}));

void AEXSandboxCharacter::BeginPlay()
{
	Super::BeginPlay();


	// GAS 数值层：ASC 在 PlayerState 上。BeginPlay 时控制器可能还没 Possess，
	// 所以这里先试一次（成功则绑定），PawnClientRestart / PossessedBy 时会再试。
	RefreshAbilityActorInfo();

	if (Combat && WeaponEquip)
	{
		Combat->OnMoveStarting.AddDynamic(this, &AEXSandboxCharacter::HandleMoveStarting);
		Combat->OnMoveStarted.AddDynamic(this, &AEXSandboxCharacter::HandleMoveStarted);
		Combat->OnMovePolicyRestored.AddDynamic(this, &AEXSandboxCharacter::HandleMovePolicyRestored);
	}
}

void AEXSandboxCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{

	if (Combat)
	{
		Combat->OnMoveStarting.RemoveAll(this);
		Combat->OnMoveStarted.RemoveAll(this);
		Combat->OnMovePolicyRestored.RemoveAll(this);
	}
	Super::EndPlay(EndPlayReason);
}

UAbilitySystemComponent* AEXSandboxCharacter::GetAbilitySystemComponent() const
{
	// 直接经 Pawn::GetPlayerState() 获取：联机 SimulatedProxy 上 GetController() 恒为空，
	// 但 PlayerState 会复制到所有客户端，确保他人视角也能拿 ASC / 播 GameplayCue / 读属性。
	if (const AEXPlayerState* State = GetPlayerState<AEXPlayerState>())
	{
		return State->GetAbilitySystemComponent();
	}
	if (const APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		if (const AEXPlayerState* State = PC->GetPlayerState<AEXPlayerState>())
		{
			return State->GetAbilitySystemComponent();
		}
	}
	return nullptr;
}

UAbilitySystemComponent* AEXSandboxCharacter::FindAbilitySystem() const
{
	return GetAbilitySystemComponent();
}

UFeelAttributeSet* AEXSandboxCharacter::FindFeelAttributeSet() const
{
	if (const AEXPlayerState* State = GetPlayerState<AEXPlayerState>())
	{
		return State->GetFeelAttributeSet();
	}
	return nullptr;
}

UFeelAttributeSet* AEXSandboxCharacter::GetFeelAttributeSet() const
{
	return FindFeelAttributeSet();
}

void AEXSandboxCharacter::RefreshAbilityActorInfo()
{
	AEXPlayerState* State = GetPlayerState<AEXPlayerState>();
	if (!State)
	{
		if (APlayerController* PC = Cast<APlayerController>(GetController()))
		{
			State = PC->GetPlayerState<AEXPlayerState>();
		}
	}
	if (!State)
	{
		return;
	}

	// 已经用这个 Pawn + PlayerState 绑过就不用重复
	if (BoundAvatar.Get() == this && BoundOwner.Get() == State)
	{
		return;
	}

	State->RefreshAbilityActorInfo(this);
	BoundAvatar = this;
	BoundOwner = State;
}

void AEXSandboxCharacter::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	// 服务端/单机：PlayerState 已就绪，绑定 ASC
	RefreshAbilityActorInfo();
}

void AEXSandboxCharacter::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	// 客户端：PlayerState 通过复制到达
	RefreshAbilityActorInfo();
}

void AEXSandboxCharacter::PawnClientRestart()
{
	Super::PawnClientRestart();
	RefreshAbilityActorInfo();
}

void AEXSandboxCharacter::NotifyControllerChanged()
{
	Super::NotifyControllerChanged();
	RefreshAbilityActorInfo();
}

void AEXSandboxCharacter::HandleMoveStarting(FGameplayTag MoveTag, bool& bReady)
{
	if (!WeaponEquip)
	{
		return;
	}

	// 已持剑：直接放行。
	if (WeaponEquip->CanAttackNow())
	{
		return;
	}

	// 正在收刀：起手会与收刀蒙太奇抢同一个 Slot（RequestDraw 在 Sheathing 时会忽略，状态不会变），
	// 所以照旧否决。
	if (WeaponEquip->IsSheathing())
	{
		UE_LOG(LogTemp, Display, TEXT("[Weapon] %s 出招被拒：正在收刀"), *GetNameSafe(this));
		bReady = false;
	}

	// 未持剑（Sheathed）：这里不推进状态，也不否决。
	// 状态由攻击蒙太奇里的 WeaponEquip 通知（Action=握住）在该帧推进——
	// 那条通知同时负责把剑挂到手上，是"剑到手"和"进入出招态"的同一个时间点。
	// 若在这里抢先 RequestDraw，通知帧就变成空操作，两个时间点被拆散。
}

void AEXSandboxCharacter::HandleMoveStarted(FGameplayTag MoveTag)
{
	// 出招开始：进入 Attacking，暂停收刀倒计时（权威状态机里这是唯一"正在出招"的状态）
	if (WeaponEquip)
	{
		WeaponEquip->BeginAttack();
	}
}

void AEXSandboxCharacter::HandleMovePolicyRestored()
{
	if (WeaponEquip)
	{
		// 招式链真正结束：先离开 Attacking（回到空闲/移动并重启倒计时），
		// 再调 RequestSheathe 兜一次——两个入口都指向同一个倒计时，不会重复计时。
		WeaponEquip->EndAttack();
		WeaponEquip->RequestSheathe();
	}
}

void AEXSandboxCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// 拖尾按判定帧开关：表现层的胶水
	if (Combat && WeaponEquip)
	{
		const bool bActive = Combat->IsMoveActive()
			&& Combat->GetCombatState() == EFeelCombatState::Active;
		WeaponEquip->SetWeaponTrailActive(bActive);
	}
}
