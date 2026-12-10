// Feel Lab — 武器装备组件
//
// 职责：管理"武器在哪、什么状态"。
//   · 挂点切换（手上 / 背上）只发生在动画通知帧，其余时间谁都不许改挂点。
//   · 状态机由事件驱动：战斗层 RequestDraw / RequestSheathe，AnimNotify 触发 OnGripNotify / OnReleaseNotify。
//   · 过渡期收到的出招请求进缓冲，拔完立刻兑现（手感上"按了就拔出来砍"）。
//
// 与战斗层的关系：UFeelCombatComponent 只说"我要用武器 / 可以收了"，不关心挂点和动画。
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "WeaponEquipComponent.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class UAnimMontage;
class USkeletalMeshComponent;
class UAnimInstance;

/**
 * 武器权威状态机（唯一真值）。"是否在移动"不再是状态，而是外部判据
 * （查动画蓝图的 MovementState），由需要的地方实时组合判断。
 *
 *   Sheathed   剑在鞘，待机
 *   Drawn      持刀（可出招；空闲且不在移动时才累计收刀倒计时）
 *   Attacking  出招中 —— 收刀不可开始，剑留在手上
 *   Sheathing  收刀动画中（不可出招）
 *
 * 拔刀是瞬时动作（换挂点 + 切状态），没有独立状态与动画。
 */
UENUM(BlueprintType)
enum class EWeaponState : uint8
{
	Sheathed	UMETA(DisplayName = "收剑"),
	Drawn		UMETA(DisplayName = "持剑"),
	Attacking	UMETA(DisplayName = "出招中"),
	Sheathing	UMETA(DisplayName = "收剑中"),
};

/**
 * 动画通知动作。职责分离：
 *   Grip / Release          —— 只换武器挂点（换手 / 换鞘），不改状态
 *   Grip / SheatheFinished —— 只改状态（进入持刀 / 进入收鞘）
 * 这样"剑什么时候到手"和"什么时候能出招"是两个独立的时间点。
 */
UENUM(BlueprintType)
enum class EWeaponNotify : uint8
{
	Grip			UMETA(DisplayName = "握住（鞘→手）"),
	Release			UMETA(DisplayName = "离手（手→鞘）"),
	SheatheFinished	UMETA(DisplayName = "收刀完成（已归鞘）"),
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnWeaponStateChanged, EWeaponState, NewState);

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UWeaponEquipComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UWeaponEquipComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	// ---- 战斗层调用 ----

	/** 我要用武器：收剑状态 → 开始拔剑；收剑中 → 打断回拔剑；其余无操作 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Weapon")
	void RequestDraw();

	/** 可以收了：持剑状态 → 启动自动收剑计时 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Weapon")
	void RequestSheathe();

	/** 一段招式开始：进入 Attacking（暂停收刀倒计时） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Weapon")
	void BeginAttack();

	/** 招式链结束：离开 Attacking，回到空闲/移动并重启收刀倒计时 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Weapon")
	void EndAttack();

	// ---- 动画通知调用 ----

	/** 通知帧：切换挂点并推进状态。Grip = 背→手，Release = 手→背 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Weapon")
	void OnWeaponNotify(EWeaponNotify Notify);

	// ---- 查询 ----

	UFUNCTION(BlueprintPure, Category = "Feel|Weapon")
	EWeaponState GetWeaponState() const { return State; }

	/** 剑在手上（含出招中） */
	UFUNCTION(BlueprintPure, Category = "Feel|Weapon")
	bool IsWeaponInHand() const
	{
		return State == EWeaponState::Drawn || State == EWeaponState::Attacking;
	}

	/** 持刀（不含收刀/出招） */
	UFUNCTION(BlueprintPure, Category = "Feel|Weapon")
	bool IsDrawn() const { return State == EWeaponState::Drawn; }

	/** 正在收刀：此时起手会与收刀蒙太奇抢同一个 Slot，应否决 */
	UFUNCTION(BlueprintPure, Category = "Feel|Weapon")
	bool IsSheathing() const { return State == EWeaponState::Sheathing; }

	/** 当前是否可以出招（持剑，或拔剑已完成） */
	/**
	 * 能否出招：只看状态。拔刀是瞬时的（Grip 时直接进 Drawn），所以持刀即可出招。
	 */
	/**
	 * 能否出招。分两种场合，不能只用一个判据：
	 *   - 从空地起手（Idle→第一段）：剑必须在手上，即 Drawn
	 *   - 连段内起手（Attacking 中途取消到下一段）：剑已经在手上，必须放行
	 * 若只保留前者，连段第 2/3 段会被判"未持剑"直接否决（bAllowWeaponDefer=false 时不进延迟）。
	 */
	UFUNCTION(BlueprintPure, Category = "Feel|Weapon")
	bool CanAttackNow() const
	{
		return State == EWeaponState::Drawn || State == EWeaponState::Attacking;
	}

	// ---- 配置 ----

	/** 武器资产（默认 Quaternius 剑） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	TSoftObjectPtr<UStaticMesh> WeaponAsset;

	/** 手持挂点 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	FName WeaponAttachSocket = TEXT("R_Weapon");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	FVector WeaponRelativeLocation = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	FRotator WeaponRelativeRotation = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	FVector WeaponRelativeScale = FVector(1.f);

	/** 背挂点 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	FName SheathedAttachSocket = TEXT("Back_Weapon");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	FVector SheathedRelativeLocation = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	FRotator SheathedRelativeRotation = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon")
	FVector SheathedRelativeScale = FVector(1.f);

	/** 收剑蒙太奇（需挂 AnimNotify_WeaponEquip，参数 Release） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Anim")
	TSoftObjectPtr<UAnimMontage> SheatheMontage;

	/** 拔剑/收剑蒙太奇播放的 Slot 名（与 AnimBP 的 Slot 节点一致） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Anim")
	FName EquipSlotName = TEXT("DefaultSlot");

	/**
	 * 持剑但不攻击多少"逻辑帧"后自动收剑（60Hz 参照，90 帧 = 1.5 秒）。
	 * 用帧而不是秒：与逻辑帧同基准，不受 World Time / 时间缩放影响，可被 A4 脚本确定性回放。
	 * 0 = 立即收（仍会等待招式结束）。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Anim", meta = (ClampMin = "0"))
	int32 AutoSheatheFrames = 90;

	/** 拖尾特效资产 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Trail")
	TSoftObjectPtr<UNiagaraSystem> WeaponTrailAsset;

	/** 拖尾在剑身网格空间里的位置（网格单位） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Trail")
	FVector WeaponTrailRelativeLocation = FVector(0.f, 0.f, 250.f);

	// ---- 武器刀刃伤害盒采样（供 UFeelHitboxComponent Tier 2 跨帧连续扫掠）----
	/** 刀根 Socket 名（网格存在该 Socket 时优先使用，否则退回 BladeBaseLocalOffset） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Hitbox")
	FName BladeBaseSocket = TEXT("BladeBase");

	/** 刀尖 Socket 名（网格存在该 Socket 时优先使用，否则退回 BladeTipLocalOffset） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Hitbox")
	FName BladeTipSocket = TEXT("BladeTip");

	/** 无 Socket 时的刀根本地坐标 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Hitbox")
	FVector BladeBaseLocalOffset = FVector(0.f, 0.f, 15.f);

	/** 无 Socket 时的刀尖本地坐标（与 WeaponTrailRelativeLocation 同口径） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Weapon|Hitbox")
	FVector BladeTipLocalOffset = FVector(0.f, 0.f, 250.f);

	/**
	 * 获取当前帧武器刀刃的世界空间线段（刀根 → 刀尖）。
	 * 仅在武器持于手中且网格有效时返回 true。
	 */
	UFUNCTION(BlueprintPure, Category = "Feel|Weapon|Hitbox")
	bool GetWeaponBladeWorldSegment(FVector& OutBase, FVector& OutTip) const;

	// ---- 事件 ----

	UPROPERTY(BlueprintAssignable, Category = "Feel|Weapon")
	FOnWeaponStateChanged OnWeaponStateChanged;

	// ---- 调试 ----

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Feel|Weapon|Debug")
	EWeaponState State = EWeaponState::Sheathed;

	/**
	 * 收刀蒙太奇播完的兜底回调：正常情况下状态由 SheatheFinished 通知切换；
	 * 若蒙太奇里忘了挂那条通知，这里补一次并打 Warning，避免状态永久卡在 Sheathing。
	 */
	UFUNCTION()
	void HandleSheatheMontageEnded(UAnimMontage* Montage, bool bInterrupted);

	/** 武器网格组件 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Weapon")
	TObjectPtr<UStaticMeshComponent> WeaponMesh;

	/** 拖尾特效组件（挂在武器网格上） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Weapon")
	TObjectPtr<UNiagaraComponent> WeaponTrail;

	/** 按当前属性重新挂载武器（构造与蓝图改动后都会调用） */
	void ApplyWeaponSetup();

	/** 开关剑光拖尾 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Weapon")
	void SetWeaponTrailActive(bool bActive);

private:
	/** 真正切挂点并应用对应相对变换 */
	void UpdateAttachment(bool bInHand);

	void BeginDraw();
	void BeginSheathe();
	void FinishDraw();
	void FinishSheathe();

	USkeletalMeshComponent* GetOwnerMesh() const;
	UAnimInstance* GetOwnerAnim() const;

	/** 我们期望的拖尾开关状态（只在变化时处理） */
	bool bTrailWanted = false;

	/**
	 * 当前 Drawn（且不移动）已持续的秒数。State 是唯一真值，本字段只是它的派生量：
	 * 处于 Drawn 且不在移动时累计，其余情况清零，因此不需要"是否已启动"这类额外标志。
	 */
	double SheatheIdleSeconds = 0.0;

	/** Tick 每帧推进：看门狗 → 迁移 → 累计，三步顺序固定 */
	void AdvanceWeaponState(float DeltaTime);

	/**
	 * 是否在移动。改为查动画蓝图的权威状态（UEXSandboxAnimInstance::MovementState），
	 * 不再用速度阈值：速度会被被推动、移动平台、顶墙等情况骗到。
	 */
	bool IsOwnerMoving() const;

	/** 唯一的状态迁移入口：所有 State 写操作走这里，保证广播与日志一致 */
	void SetWeaponState(EWeaponState NewState);

	/**
	 * 把 State 镜像到动画实例（UEXSandboxAnimInstance::WeaponState）。
	 * PoseSearch 的 Chooser 表只拿得到 ABP 一个上下文，拿不到本组件，
	 * 所以状态必须落在动画实例上，State 列才真正参与筛选。
	 */
	void PushWeaponStateToAnim() const;
};
