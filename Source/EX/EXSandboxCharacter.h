// Feel Lab — 玩家角色基类
//
// 只负责两件事：让角色在构造时就拥有 FeelCombatComponent、InputAgent 与 WeaponEquipComponent，
// 并把"出招 = 要用武器"这条线接起来。武器挂点/状态机/拖尾全在 UWeaponEquipComponent 里。
// 不要把 AEXCharacter 当父类——它带第三人称模板的 Enhanced Input 绑定（Move/Jump/Look），
// 会和 GASP 蓝图自己的输入重复。
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "AbilitySystemInterface.h"
#include "EXSandboxCharacter.generated.h"

class UFeelCombatComponent;
class UFeelDebugHarnessComponent;
class UEXPawnInputComponent;
class UWeaponEquipComponent;
class UFeelQiComponent;
class UFeelFocusComponent;
class UFeelDamageableComponent;
class UFeelHitboxComponent;
class UEXCameraComponent;
class UEXCharacterMovementComponent;
class UAbilitySystemComponent;
class UFeelAttributeSet;
class AEXPlayerState;

UCLASS()
class EX_API AEXSandboxCharacter : public ACharacter, public IAbilitySystemInterface
{
	GENERATED_BODY()

public:
	AEXSandboxCharacter(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	// ---- GAS 数值层（A 路线）----
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

	UFUNCTION(BlueprintPure, Category = "Feel|Attributes")
	UFeelAttributeSet* GetFeelAttributeSet() const;

	UFUNCTION(BlueprintPure, Category = "Feel")
	UFeelCombatComponent* GetFeelCombat() const { return Combat; }

	UFUNCTION(BlueprintPure, Category = "EX|Input")
	UEXPawnInputComponent* GetInputAgent() const { return InputAgent; }

	UFUNCTION(BlueprintPure, Category = "Feel|Weapon")
	UWeaponEquipComponent* GetWeaponEquip() const { return WeaponEquip; }

	/** 气（资源层）：只读查询 + 扣费/回气，真值在 UFeelAttributeSet::Qi */
	UFUNCTION(BlueprintPure, Category = "Feel|Qi")
	UFeelQiComponent* GetQi() const { return QiComponent; }

	/** 锁定：状态、目标选择/切换、锁定下的相机软锁 */
	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	UFeelFocusComponent* GetFocus() const { return Focus; }

	/** 受击与防御裁决组件（支持格挡、破防与 120ms 精防弹反） */
	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	UFeelDamageableComponent* GetDamageable() const { return Damageable; }

	/** 统一武器/招式伤害盒扫掠组件（防高速穿模 + 多目标去重 + Debug 线框） */
	UFUNCTION(BlueprintPure, Category = "Feel|Hitbox")
	UFeelHitboxComponent* GetHitbox() const { return Hitbox; }

	/** 3C 策略栈自定义移动组件（单一写入者） */
	UFUNCTION(BlueprintPure, Category = "EX|Movement")
	UEXCharacterMovementComponent* GetEXCharacterMovement() const;

	/** 3C CameraModeStack 统一相机组件（默认不抢占 GASP 蓝图相机，可一键热切换） */
	UFUNCTION(BlueprintPure, Category = "EX|Camera")
	UEXCameraComponent* GetEXCamera() const { return EXCamera; }

	/** 开发期调试与量化采集组件（CSV / DebugCamera） */
	UFUNCTION(BlueprintPure, Category = "Feel|Debug")
	UFeelDebugHarnessComponent* GetDebugHarness() const { return DebugHarness; }

	/** 运行时切换是否启用 EX CameraModeStack 接管主视角（true=切入 EXCamera；false=归还蓝图相机） */
	UFUNCTION(BlueprintCallable, Category = "EX|Camera")
	void SetUseEXCameraModeStack(bool bEnable);

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel")
	TObjectPtr<UFeelCombatComponent> Combat;

	/** 开发期调试与量化采集（从 FeelCombatComponent 剥离） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Debug")
	TObjectPtr<UFeelDebugHarnessComponent> DebugHarness;

	/** 输入归属：声明本角色的 UEXInputConfig 并向本地玩家的输入子系统注册 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EX|Input")
	TObjectPtr<UEXPawnInputComponent> InputAgent;

	/** 武器装备：挂点、拔剑/收剑状态机、拖尾 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Weapon")
	TObjectPtr<UWeaponEquipComponent> WeaponEquip;

	/** 气：档位解析与结算（数值本体在属性集里） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Qi")
	TObjectPtr<UFeelQiComponent> QiComponent;

	/** 锁定：状态机 + 目标切换 + 锁定下的相机软锁 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Focus")
	TObjectPtr<UFeelFocusComponent> Focus;

	/** 受击与防御裁决：支持玩家侧格挡耗气、破防与精防弹反 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Damage")
	TObjectPtr<UFeelDamageableComponent> Damageable;

	/** 伤害盒扫掠组件：与敌方战斗体共享同一套扫掠与去重规则 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Feel|Hitbox")
	TObjectPtr<UFeelHitboxComponent> Hitbox;

	/** 3C 统一相机模式栈组件（默认关闭以保持 GASP 蓝图视角，可通过 EX.Camera.UseModeStack 1 热切演示） */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EX|Camera")
	TObjectPtr<UEXCameraComponent> EXCamera;

	/** 把 ASC 的 ActorInfo 指向本 Pawn（Possess 后、以及 PlayerState 就绪后调用） */
	void RefreshAbilityActorInfo();

	/** ASC 来自 PlayerState；没有 PlayerState 时为 null（AI/非玩家 Pawn） */
	UAbilitySystemComponent* FindAbilitySystem() const;

	/** 属性集挂在 PlayerState 的 ASC 上 */
	UFeelAttributeSet* FindFeelAttributeSet() const;

	/** 最近一次绑定 ActorInfo 的 Pawn 与 PlayerState，避免重复初始化 */
	TWeakObjectPtr<APawn> BoundAvatar;
	TWeakObjectPtr<AActor> BoundOwner;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	//~ APawn/APawn interface：PlayerState 就绪的各个时机都补绑一次 ASC
	virtual void PossessedBy(AController* NewController) override;
	virtual void OnRep_PlayerState() override;
	virtual void PawnClientRestart() override;
	virtual void NotifyControllerChanged() override;

	virtual void Tick(float DeltaSeconds) override;

private:
	/** 出招前的否决点：武器没收好就推迟这一招，让装备层先拔剑 */
	UFUNCTION()
	/** 未持剑时按攻击：否决这一招并只发起拔剑（不出招、不进延迟队列） */
	void HandleMoveStarting(FGameplayTag MoveTag, bool& bReady);

	/** 一段招式开始（已通过否决） */
	UFUNCTION()
	void HandleMoveStarted(FGameplayTag MoveTag);

	/** 招式链结束（战斗层归还转向约束）：允许收剑 */
	UFUNCTION()
	void HandleMovePolicyRestored();

};
