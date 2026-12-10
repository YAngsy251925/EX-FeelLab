#include "WeaponEquipComponent.h"

#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Feel/Core/FeelCombatComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EXSandboxAnimInstance.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogWeaponEquip, Log, All);

UWeaponEquipComponent::UWeaponEquipComponent()
{
	// 必须开 Tick：收刀倒计时与 Attacking 看门狗都在 TickComponent 里推进。
	// 以前这里是 false（当时组件不需要每帧逻辑），现在状态机依赖它。
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;

	// 子对象不能在 ActorComponent 的构造函数里 CreateDefaultSubobject：它们不会进 Owner 的 OwnedComponents，
	// 也不会被注册（武器不显示）。统一在 BeginPlay 里 NewObject + RegisterComponent。

	// 软引用在蓝图默认值里赋对象不会序列化，这里在构造函数给默认值
	WeaponAsset = TSoftObjectPtr<UStaticMesh>(
		FSoftObjectPath(TEXT("/Game/Feel/Weapons/SM_Sword.SM_Sword")));
	WeaponTrailAsset = TSoftObjectPtr<UNiagaraSystem>(
		FSoftObjectPath(TEXT("/Game/Feel/Weapons/NS_SwordTrail.NS_SwordTrail")));
}

void UWeaponEquipComponent::BeginPlay()
{
	Super::BeginPlay();

	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}

	WeaponMesh = NewObject<UStaticMeshComponent>(Owner, TEXT("WeaponMesh"));
	WeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WeaponMesh->SetGenerateOverlapEvents(false);
	WeaponMesh->CastShadow = true;
	WeaponMesh->SetupAttachment(GetOwnerMesh());
	WeaponMesh->RegisterComponent();

	WeaponTrail = NewObject<UNiagaraComponent>(WeaponMesh, TEXT("WeaponTrail"));
	WeaponTrail->SetupAttachment(WeaponMesh);
	WeaponTrail->SetAutoActivate(false);
	WeaponTrail->RegisterComponent();

	ApplyWeaponSetup();
	SetWeaponTrailActive(false);

	// 校验：拔剑/收剑蒙太奇必须走与攻击蒙太奇相同的 Slot，否则 AnimBP 不播
	const TSoftObjectPtr<UAnimMontage>* Montages[] = { &SheatheMontage };
	for (const TSoftObjectPtr<UAnimMontage>* M : Montages)
	{
		if (const UAnimMontage* Mt = M->LoadSynchronous())
		{
			for (const FSlotAnimationTrack& T : Mt->SlotAnimTracks)
			{
				if (T.SlotName != EquipSlotName)
				{
					UE_LOG(LogWeaponEquip, Warning, TEXT("[Weapon] %s 的 Slot=%s 与 EquipSlotName=%s 不一致，AnimBP 可能不播"),
						*Mt->GetName(), *T.SlotName.ToString(), *EquipSlotName.ToString());
				}
			}
		}
	}
	UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 初始状态=%s，背挂点=%s"),
		*GetNameSafe(Owner), *UEnum::GetValueAsString(State), *SheathedAttachSocket.ToString());
}

void UWeaponEquipComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	SheatheIdleSeconds = 0.0;
	Super::EndPlay(EndPlayReason);
}

bool UWeaponEquipComponent::GetWeaponBladeWorldSegment(FVector& OutBase, FVector& OutTip) const
{
	if (!WeaponMesh || !IsWeaponInHand() || !WeaponMesh->GetStaticMesh())
	{
		return false;
	}

	const FTransform BladeTM = WeaponMesh->GetComponentTransform();
	OutBase = WeaponMesh->DoesSocketExist(BladeBaseSocket)
		? WeaponMesh->GetSocketLocation(BladeBaseSocket)
		: BladeTM.TransformPosition(BladeBaseLocalOffset);
	OutTip = WeaponMesh->DoesSocketExist(BladeTipSocket)
		? WeaponMesh->GetSocketLocation(BladeTipSocket)
		: BladeTM.TransformPosition(BladeTipLocalOffset);

	return FVector::DistSquared(OutBase, OutTip) > 1.f;
}

void UWeaponEquipComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// 每帧兜底同步镜像：动画实例可能在 Possess / 网格重建后被换成新对象，
	// 新实例的 WeaponState 是默认值 Sheathed，而 SetWeaponState 不会再触发推送。
	// 这里每帧对齐一次（只在不等时写），保证镜像不会永久停在收剑。
	PushWeaponStateToAnim();

	AdvanceWeaponState(DeltaTime);
}

bool UWeaponEquipComponent::IsOwnerMoving() const
{
	// 查动画蓝图的权威移动状态（GASP 的 E_MovementState），不再用速度阈值。
	// 速度会被"被怪物推动""站在移动平台""顶墙跑"等情况骗到；MovementState 由
	// Motion Matching 状态机维护，是这套工程里唯一可靠的判据。
	const USkeletalMeshComponent* Mesh = GetOwnerMesh();
	const UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	const UEXSandboxAnimInstance* SandboxAnim = Cast<UEXSandboxAnimInstance>(Anim);
	if (!SandboxAnim)
	{
		// 父类未切换或动画实例尚未就绪：保守当作"在移动"，不累计收刀计时而误收。
		return true;
	}
	return SandboxAnim->CheckIsMoving();
}

void UWeaponEquipComponent::SetWeaponState(EWeaponState NewState)
{
	if (State == NewState)
	{
		return;
	}

	const EWeaponState OldState = State;
	State = NewState;
	OnWeaponStateChanged.Broadcast(State);
	UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 状态：%s → %s"),
		*GetNameSafe(GetOwner()),
		*UEnum::GetValueAsString(OldState), *UEnum::GetValueAsString(NewState));

	// 离开 Drawn 立刻清掉收刀倒计时：只有 Drawn 且不在移动时才允许累计
	if (NewState != EWeaponState::Drawn)
	{
		SheatheIdleSeconds = 0.0;
	}

	// 镜像到动画实例：PoseSearch 的 Chooser 表只能拿到 ABP 这一个上下文，
	// 拿不到本组件这个独立上下文（State 列会静默失效，见 EXSandboxAnimInstance.h 的说明）。
	PushWeaponStateToAnim();
}

void UWeaponEquipComponent::PushWeaponStateToAnim() const
{
	const USkeletalMeshComponent* Mesh = GetOwnerMesh();
	const UAnimInstance* Anim = Mesh ? Mesh->GetAnimInstance() : nullptr;
	const UEXSandboxAnimInstance* SandboxAnim = Cast<UEXSandboxAnimInstance>(Anim);
	if (!SandboxAnim)
	{
		// 动画实例未就绪（或父类未切换）：下次 Tick 会重试，不需要报错
		return;
	}

	UEXSandboxAnimInstance* Mutable = const_cast<UEXSandboxAnimInstance*>(SandboxAnim);
	if (Mutable->WeaponState != State)
	{
		Mutable->SetWeaponStateMirror(State);
	}
}

void UWeaponEquipComponent::BeginAttack()
{
	// 守卫保持原样：只从「已经在手上」的状态进入。
	//   从 Sheathed 起手时这一帧会被挡回，状态仍停在 Sheathed——
	//   这是刻意的：剑此刻还在背上，不该算"出招中"。
	//   状态由攻击蒙太奇里的 WeaponEquip 通知（Grip）在该帧推进到 Attacking，
	//   那是剑真正到手的时刻。连段内起手时状态已经是 Attacking，也要认。
	if (State != EWeaponState::Drawn && State != EWeaponState::Attacking)
	{
		return;
	}
	SetWeaponState(EWeaponState::Attacking);
}

void UWeaponEquipComponent::EndAttack()
{
	if (State != EWeaponState::Attacking)
	{
		return;
	}

	// 回到空闲或移动，并按当前是否移动补一次迁移；SetWeaponState 会清零倒计时，
	// 所以这里显式重启，等价于 Idle 分支的行为。
	// 回到 Drawn：收刀计时是否累计由 IsOwnerMoving() 在 Tick 里判，无需拆状态。
	SetWeaponState(EWeaponState::Drawn);
}

void UWeaponEquipComponent::AdvanceWeaponState(float DeltaTime)
{
	const UFeelCombatComponent* Combat = GetOwner()->FindComponentByClass<UFeelCombatComponent>();
	if (!Combat)
	{
		return;
	}

	// ===== ① 看门狗：Attacking 必须有除事件以外的出口 =====
	// OnMovePolicyRestored 在 RestoreMovementPolicy 里、且被 !bMovementPolicyActive 提前 return 挡住，
	// 一旦某条结束路径漏广播，Attacking 会永久残留（剑卡手上、不能出招也不能收刀）。
	// 这里每帧用战斗层权威判据兜底；事件与看门狗任一触发都能回到持刀态。
	if (State == EWeaponState::Attacking)
	{
		if (!Combat->IsMoveActive())
		{
			EndAttack();
		}
		return;
	}

	// ===== ② 无迁移：移动不再是武器状态，改由 ③ 的 IsOwnerMoving() 实时判 =====

	// ===== ③ 累计：只有 Drawn、不移动、非顿帧、非出招才走 =====
	if (State != EWeaponState::Drawn)
	{
		SheatheIdleSeconds = 0.0;
		return;
	}
	if (IsOwnerMoving())
	{
		// 移动中（含离地、被推动）：清零而不是暂停——停下来要重新计满
		SheatheIdleSeconds = 0.0;
		return;
	}
	if (Combat->IsInHitstop())
	{
		return;    // 顿帧是"暂停"不是"清零"：醒来后从原进度继续
	}
	if (Combat->IsMoveActive())
	{
		SheatheIdleSeconds = 0.0;
		return;
	}

	if (AutoSheatheFrames <= 0)
	{
		return;    // 0 帧配置由 RequestSheathe 立即收，不在这里处理
	}

	SheatheIdleSeconds += DeltaTime;
	if (SheatheIdleSeconds < static_cast<double>(AutoSheatheFrames) / 60.0)
	{
		return;
	}

	SheatheIdleSeconds = 0.0;
	BeginSheathe();
}

void UWeaponEquipComponent::ApplyWeaponSetup()
{
	if (!WeaponMesh)
	{
		return;
	}

	WeaponMesh->SetStaticMesh(WeaponAsset.LoadSynchronous());

	if (WeaponTrail)
	{
		UNiagaraSystem* TrailSystem = WeaponTrailAsset.LoadSynchronous();
		if (!TrailSystem)
		{
			TrailSystem = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Feel/Weapons/NS_SwordTrail.NS_SwordTrail"));
		}
		if (!TrailSystem)
		{
			TrailSystem = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Variant_Platforming/VFX/NS_Jump_Trail.NS_Jump_Trail"));
		}
		WeaponTrail->SetAsset(TrailSystem);
		WeaponTrail->SetRelativeLocation(WeaponTrailRelativeLocation);
	}

	UpdateAttachment(IsWeaponInHand());
}

void UWeaponEquipComponent::UpdateAttachment(bool bInHand)
{
	if (!WeaponMesh)
	{
		return;
	}

	const FName Socket = bInHand ? WeaponAttachSocket : SheathedAttachSocket;
	if (USkeletalMeshComponent* Mesh = GetOwnerMesh(); Mesh && !Socket.IsNone())
	{
		WeaponMesh->AttachToComponent(Mesh,
			FAttachmentTransformRules(EAttachmentRule::KeepRelative, EAttachmentRule::KeepRelative, EAttachmentRule::KeepRelative, false),
			Socket);
	}

	if (bInHand)
	{
		WeaponMesh->SetRelativeLocation(WeaponRelativeLocation);
		WeaponMesh->SetRelativeRotation(WeaponRelativeRotation);
		WeaponMesh->SetRelativeScale3D(WeaponRelativeScale);
	}
	else
	{
		WeaponMesh->SetRelativeLocation(SheathedRelativeLocation);
		WeaponMesh->SetRelativeRotation(SheathedRelativeRotation);
		WeaponMesh->SetRelativeScale3D(SheathedRelativeScale);
	}
}

void UWeaponEquipComponent::RequestDraw()
{
	switch (State)
	{
	case EWeaponState::Sheathed:
		// 只拔刀。拔完不自动出招——玩家需重新按键。
		BeginDraw();
		break;

	case EWeaponState::Sheathing:
		// 方案约定：收刀过程中按攻击一律忽略，不做反向打断（否则收刀蒙太奇会被硬停，
		// 挂点与姿势都会跳）。等 SheatheFinished 之后玩家再按即可。
		UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 拔刀被忽略：正在收刀"), *GetNameSafe(GetOwner()));
		break;

	case EWeaponState::Drawn:
	case EWeaponState::Attacking:
		// 已在手上（或正在出招）：不重新拔刀。出招结束由战斗层再决定是否刷新收刀计时。
		break;
	}
}

void UWeaponEquipComponent::RequestSheathe()
{
	// 只有持刀态可以启动收刀计时；出招中、拔刀中、收刀中都不启动。
	// 在不在移动由 Tick 里的 IsOwnerMoving() 判，不再是状态条件。
	if (State != EWeaponState::Drawn)
	{
		return;
	}

	// 招式还在进行就不启动收剑计时：由战斗层在招式链结束后调用 RequestSheathe
	if (const UFeelCombatComponent* Combat = GetOwner()->FindComponentByClass<UFeelCombatComponent>())
	{
		if (Combat->IsMoveActive())
		{
			return;
		}
	}

	// 启动收刀倒计时：0 帧配置视为立即收，否则交给 TickComponent 每帧累加时间。
	if (AutoSheatheFrames <= 0)
	{
		BeginSheathe();
		return;
	}
	// 单轨方案：不需要"启动计时"——处于 Drawn 且不移动时 Tick 已经在累计，
	// 移动中会自动清零、停下后重新计满。这里只负责立即收的分支。
}

void UWeaponEquipComponent::BeginDraw()
{
	// 拔刀是瞬时动作：不播动画，直接换挂点并进入持刀态。
	// 1) 清掉空闲计时（还没持刀，不该累计）
	SheatheIdleSeconds = 0.0;

	// 2) 收剑蒙太奇若还在播，先停掉，避免与随后的收刀/攻击抢槽
	if (UAnimInstance* Anim = GetOwnerAnim())
	{
		if (UAnimMontage* Sheathing = SheatheMontage.LoadSynchronous())
		{
			Anim->Montage_Stop(0.f, Sheathing);
		}
	}

	// 3) 剑直接挂到手，状态直接进持刀
	OnWeaponNotify(EWeaponNotify::Grip);
	UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 拔刀（瞬时切挂点 → %s）"),
		*GetNameSafe(GetOwner()), *WeaponAttachSocket.ToString());
}

void UWeaponEquipComponent::HandleSheatheMontageEnded(UAnimMontage* Montage, bool bInterrupted)
{
	if (State == EWeaponState::Sheathing)
	{
		UE_LOG(LogWeaponEquip, Warning,
			TEXT("[Weapon] %s 收刀蒙太奇结束但没收到 SheatheFinished 通知（%s）——请在本蒙太奇末尾加一条。此处兜底切到归鞘"),
			*GetNameSafe(GetOwner()), bInterrupted ? TEXT("被打断") : TEXT("正常播完"));
		SetWeaponState(EWeaponState::Sheathed);
	}
}

void UWeaponEquipComponent::BeginSheathe()
{
	// 招式进行中不许收刀：收剑蒙太奇与攻击蒙太奇同在一个 Slot，硬播会互相抢时间。
	// 空闲计时满后由 AdvanceWeaponState 每帧重试，这里只拦不重挂。
	if (const UFeelCombatComponent* Combat = GetOwner()->FindComponentByClass<UFeelCombatComponent>())
	{
		if (Combat->IsMoveActive())
		{
			UE_LOG(LogWeaponEquip, Verbose, TEXT("[Weapon] %s 收剑被拒：招式进行中"), *GetNameSafe(GetOwner()));
			return;
		}
	}

	SetWeaponState(EWeaponState::Sheathing);

	UAnimMontage* Montage = SheatheMontage.LoadSynchronous();
	UAnimInstance* Anim = GetOwnerAnim();
	if (Montage && Anim)
	{
		// 状态保持 Sheathing，直到蒙太奇里的 SheatheFinished 通知把它切成 Sheathed。
		// 结束回调只做兜底：漏挂通知时补切一次并报警。
		FOnMontageEnded EndDelegate;
		EndDelegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UWeaponEquipComponent, HandleSheatheMontageEnded));
		Anim->Montage_Play(Montage, 1.f, EMontagePlayReturnType::MontageLength, 0.f, true);
		Anim->Montage_SetEndDelegate(EndDelegate, Montage);
		UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 收剑开始：%s"), *GetNameSafe(GetOwner()), *Montage->GetName());
	}
	else
	{
		UE_LOG(LogWeaponEquip, Warning, TEXT("[Weapon] %s 没有收剑蒙太奇，直接切挂点"), *GetNameSafe(GetOwner()));
		OnWeaponNotify(EWeaponNotify::Release);
		OnWeaponNotify(EWeaponNotify::SheatheFinished);
	}
}

void UWeaponEquipComponent::OnWeaponNotify(EWeaponNotify Notify)
{
	switch (Notify)
	{
	case EWeaponNotify::Grip:
		// 握剑通知：挂点永远要换到手上；状态按"此刻是否在出招"决定。
		//   招式进行中（起手第一招或连段）→ Attacking：通知就是在这一帧到达的，
		//     抢先 SetWeaponState(Drawn) 会把 Attacking 抹掉，整段招式都不再是 Attacking；
		//   招式没在进行（仅拔刀）→ Drawn，并开始累计收刀倒计时。
		UpdateAttachment(true);
		{
			const UFeelCombatComponent* Combat = GetOwner()
				? GetOwner()->FindComponentByClass<UFeelCombatComponent>() : nullptr;
			const bool bAttacking = Combat && Combat->IsMoveActive();

			if (bAttacking)
			{
				SetWeaponState(EWeaponState::Attacking);
				UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 握剑（挂点 %s）→ 出招中"),
					*GetNameSafe(GetOwner()), *WeaponAttachSocket.ToString());
			}
			else
			{
				SetWeaponState(EWeaponState::Drawn);
				UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 握剑（挂点 %s）→ 持刀"),
					*GetNameSafe(GetOwner()), *WeaponAttachSocket.ToString());
				// 持刀后按引擎的"空闲且不移动"规则开始累计收刀计时（与从出招返回时同一入口）
				RequestSheathe();
			}
		}
		break;

	case EWeaponNotify::Release:
		// 只换挂点：剑回鞘，但状态仍是 Sheathing（要等 SheatheFinished 才算归鞘完成）
		UpdateAttachment(false);
		UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 离手（挂点 %s，状态保持 Sheathing，等 SheatheFinished）"),
			*GetNameSafe(GetOwner()), *SheathedAttachSocket.ToString());
		break;

	case EWeaponNotify::SheatheFinished:
		// 收刀动画走到这一帧：从这里开始算真正归鞘
		SetWeaponState(EWeaponState::Sheathed);
		UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s 收刀完成 → 归鞘"), *GetNameSafe(GetOwner()));
		break;
	}
}

void UWeaponEquipComponent::SetWeaponTrailActive(bool bActive)
{
	if (!WeaponTrail || bTrailWanted == bActive)
	{
		return;
	}

	bTrailWanted = bActive;

	if (bActive)
	{
		WeaponTrail->Activate(true);
	}
	else
	{
		WeaponTrail->Deactivate();
	}

	UE_LOG(LogWeaponEquip, Display, TEXT("[Weapon] %s：剑光拖尾 %s（组件 IsActive=%d，资产=%s）"),
		*GetNameSafe(GetOwner()), bActive ? TEXT("开") : TEXT("关"),
		WeaponTrail->IsActive() ? 1 : 0,
		*GetNameSafe(WeaponTrail->GetAsset()));
}

USkeletalMeshComponent* UWeaponEquipComponent::GetOwnerMesh() const
{
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	return Character ? Character->GetMesh() : nullptr;
}

UAnimInstance* UWeaponEquipComponent::GetOwnerAnim() const
{
	USkeletalMeshComponent* Mesh = GetOwnerMesh();
	return Mesh ? Mesh->GetAnimInstance() : nullptr;
}
