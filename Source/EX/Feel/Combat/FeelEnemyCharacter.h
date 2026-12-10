// Feel Lab — 架构化敌方战斗体基类（AFeelEnemyCharacter）
//
// 设计原则（非临时木桩，作为正式敌人/AI 战斗体基类）：
//   · 与玩家角色 AEXSandboxCharacter 共享 100% 同一套 3C + Combat + GAS 基础设施：
//     - UEXCharacterMovementComponent（优先级策略栈，攻势/硬直/破防统一锁向锁移速）
//     - UAbilitySystemComponent + UFeelAttributeSet（Health / Qi 双属性，支持被精防削气与破防）
//     - UFeelDamageableComponent（Team=Enemy，支持受击顿帧、格挡/精防/破防裁决）
//     - UFeelHitboxComponent（与玩家完全一致的三层扫掠、防穿模插值、单招去重与 Debug 线框）
//     - UGA_GuardBreak（气归零自动进入破防硬直）
//   · 蓝图子类配置 SkeletalMesh / AnimMontage 后自动隐藏内置占位身体网格；
//     未配置美术资产时开箱即用：带可见武器挥砍弧线、颜色预警与头顶 3D HP/Qi/状态读数。
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "AbilitySystemInterface.h"
#include "Feel/Combat/FeelHitTypes.h"
#include "FeelEnemyCharacter.generated.h"

class UAbilitySystemComponent;
class UFeelAttributeSet;
class UFeelDamageableComponent;
class UFeelHitboxComponent;
class UFeelQiComponent;
class UEXCharacterMovementComponent;
class UStaticMeshComponent;
class USceneComponent;
class UTextRenderComponent;
class UMaterialInstanceDynamic;

UENUM(BlueprintType)
enum class EFeelEnemyCombatState : uint8
{
	Idle		UMETA(DisplayName = "待机"),
	Approaching	UMETA(DisplayName = "逼近目标"),
	Windup		UMETA(DisplayName = "前摇预警"),
	Active		UMETA(DisplayName = "判定挥击"),
	Recovery	UMETA(DisplayName = "攻击后摇"),
	Staggered	UMETA(DisplayName = "受击/被弹反硬直"),
};

UCLASS()
class EX_API AFeelEnemyCharacter : public ACharacter, public IAbilitySystemInterface
{
	GENERATED_BODY()

public:
	AFeelEnemyCharacter(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	// ---- IAbilitySystemInterface ----
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

	UFUNCTION(BlueprintPure, Category = "Feel|Attributes")
	UFeelAttributeSet* GetFeelAttributeSet() const { return FeelAttributes; }

	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	UFeelDamageableComponent* GetDamageable() const { return Damageable; }

	UFUNCTION(BlueprintPure, Category = "Feel|Hitbox")
	UFeelHitboxComponent* GetHitbox() const { return Hitbox; }

	UFUNCTION(BlueprintPure, Category = "Feel|Qi")
	UFeelQiComponent* GetQi() const { return QiComponent; }

	UFUNCTION(BlueprintPure, Category = "EX|Movement")
	UEXCharacterMovementComponent* GetEXCharacterMovement() const;

	UFUNCTION(BlueprintPure, Category = "Feel|Enemy")
	EFeelEnemyCombatState GetEnemyCombatState() const { return CombatState; }

	/** 在玩家前方生成一名可反击测试敌人（控制台 Feel.SpawnEnemy 入口） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Enemy", meta = (WorldContext = "WorldContextObject"))
	static AFeelEnemyCharacter* SpawnInFrontOfPlayer(const UObject* WorldContextObject, float Distance = 240.f, bool bInAutoAttack = true);

	/** 手动发起一次攻击循环（供自动化测试与蓝图 AI 行为树直接调用） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Enemy")
	bool TriggerAttackCycle();

	/** 立即打断当前攻击并进入硬直态（被玩家精防弹反或破防时触发） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Enemy")
	void EnterStagger(float DurationSeconds, const FString& ReasonText);

	/** 重置血量、气与战斗状态（训练场无限循环测试用） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Enemy")
	void ResetCombatant();

	// ---- 可配置战斗参数（均可在蓝图子类覆写）----

	/** true = 主动进入攻击/追击循环；false = 仅作为被动测试标靶 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|AI")
	bool bAutoAttack = true;

	/** true = 距离大于 AttackRange 时向目标逼近 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|AI")
	bool bChaseTarget = true;

	/** 攻击触发距离（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "80.0"))
	float AttackRange = 210.f;

	/** 两次攻击间的冷却间隔（秒） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "0.2"))
	float AttackInterval = 2.0f;

	/** 前摇预警时长（秒，玩家目押 120ms 精防的可读窗口基准） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "0.1"))
	float WindupDuration = 0.55f;

	/** 判定挥击时长（秒，真实伤害盒在此期间逐帧扫掠） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "0.05"))
	float ActiveDuration = 0.24f;

	/** 攻击后摇时长（秒） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "0.1"))
	float RecoveryDuration = 0.55f;

	/** 被玩家精防弹反后的硬直时长（秒） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "0.2"))
	float ParriedStaggerDuration = 1.4f;

	/** 敌方招式伤害 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "0.0"))
	float AttackDamage = 18.f;

	/** 敌方招式命中玩家格挡时的削气威力 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "0.0"))
	float AttackGuardQiDamage = 30.f;

	/** 敌方招式受击顿帧（60Hz 帧） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Combat", meta = (ClampMin = "0", ClampMax = "30"))
	int32 AttackHitstopFrames = 4;

	/** 空血后是否自动复位回满血满气（便于训练场持续测试） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Training")
	bool bAutoResetOnDeath = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Enemy|Training", meta = (ClampMin = "0.2"))
	float AutoResetDelay = 2.0f;

	/** 可选显式锁定的目标；留空时自动锁定玩家 Pawn */
	UPROPERTY(BlueprintReadWrite, Category = "Feel|Enemy|AI")
	TWeakObjectPtr<AActor> ExplicitTarget;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Attributes")
	TObjectPtr<UAbilitySystemComponent> AbilitySystem;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Attributes")
	TObjectPtr<UFeelAttributeSet> FeelAttributes;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Damage")
	TObjectPtr<UFeelDamageableComponent> Damageable;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Hitbox")
	TObjectPtr<UFeelHitboxComponent> Hitbox;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Qi")
	TObjectPtr<UFeelQiComponent> QiComponent;

	/** 无 SkeletalMesh 时的占位身体网格（蓝图配置真骨骼网格时自动隐藏） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Visual")
	TObjectPtr<UStaticMeshComponent> BodyProxyMesh;

	/** 挥击武器枢轴（随前摇/判定/后摇真实旋转，驱动真实刀刃伤害盒扫掠） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Visual")
	TObjectPtr<USceneComponent> WeaponPivot;

	/** 武器刀刃代理网格 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Visual")
	TObjectPtr<UStaticMeshComponent> WeaponBladeMesh;

	/** 头顶 3D 实时状态牌（显示 HP / Qi / 当前态，免翻日志） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Visual")
	TObjectPtr<UTextRenderComponent> StatusText;

private:
	AActor* ResolveCombatTarget() const;
	void SetCombatState(EFeelEnemyCombatState NewState, float DurationSeconds = 0.f);
	void UpdateVisualFeedback(const FLinearColor& TintColor);
	void UpdateOverheadStatusText();
	void UpdateWeaponSwingPose(float StateAlpha);
	FFeelHitboxSweepSpec BuildEnemyAttackSpec() const;

	UFUNCTION()
	void HandleVitalChanged(float NewValue, float OldValue, AActor* InstigatorActor);

	void HandleDamageOutcome(EFeelHitOutcome Outcome, float EffectiveDamage, AActor* InstigatorActor);
	void HandleHitboxConfirmed(const FFeelHitReport& Report);
	void HandleGuardBrokenTagChanged(const FGameplayTag CallbackTag, int32 NewCount);

	EFeelEnemyCombatState CombatState = EFeelEnemyCombatState::Idle;
	float StateElapsed = 0.f;
	float StateDuration = 0.f;
	float AttackCooldownRemaining = 0.8f;
	int32 ActiveFrameCounter = 0;

	bool bHitboxSubscribed = false;
	FDelegateHandle HitboxConfirmedHandle;
	FDelegateHandle DamageOutcomeHandle;
	FDelegateHandle GuardBrokenTagHandle;
	FTimerHandle AutoResetTimerHandle;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BodyDynamicMat;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BladeDynamicMat;
};
