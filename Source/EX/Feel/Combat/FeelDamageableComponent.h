// Feel Lab — 统一受击盒与三段式伤害裁决组件（UFeelDamageableComponent）
//
// 职责：
//   · 身体部位受击盒映射（HurtboxParts：按骨骼名或碰撞组件名乘算部位倍率；未配时退回整身胶囊 1.0x）
//   · 三段式伤害管道：Precalculation（方向+部位倍率+加成钩子）→ Pretake（无敌/拦截/精防/格挡破防）→ Taken（GAS GE 扣血+顿帧+广播）
//   · 默认原生 UGE_HealthChange 走真 GAS GE 管线，校验蓝图覆盖 GE 避免空属性静默 0 伤
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Feel/Combat/FeelHitTypes.h"
#include "FeelDamageableComponent.generated.h"

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnFeelDamaged, float /*Damage*/, AActor* /*Instigator*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnFeelParried, AActor* /*Attacker*/, float /*ShreddedQi*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnFeelHitOutcome, EFeelHitOutcome /*Outcome*/, float /*EffectiveDamage*/, AActor* /*Instigator*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnFeelDamagePipelineStage, FFeelDamageContext& /*Context*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnFeelDamageTaken, const FFeelDamageContext& /*Context*/);

class UAbilitySystemComponent;
class UGameplayEffect;
class UPrimitiveComponent;

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelDamageableComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UFeelDamageableComponent();

	virtual void BeginPlay() override;

	/** 三段式伤害管道主入口（供 UFeelHitboxComponent 与高级受击调用） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Damage")
	EFeelHitOutcome ApplyDamageContext(UPARAM(ref) FFeelDamageContext& Context);

	/** 简洁兼容入口：内部组装 FFeelDamageContext 并走同一条三段式管道 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Damage")
	EFeelHitOutcome ApplyHit(float Damage, AActor* Instigator, int32 VictimHitstopFrames = 0, float GuardQiDamage = 25.f);

	/** 按骨骼名/碰撞组件名解析匹配的部位受击盒配置（未命中返回 nullptr，退回 1.0x 整身胶囊） */
	const FFeelHurtboxPart* ResolveHurtboxPart(FName HitBoneName, FName HitComponentName) const;

	/** 计算本次攻击相对本受击者的水平来向（Front / Back / Left / Right） */
	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	EFeelHitDirection ComputeHitDirection(const FVector& ImpactPoint, bool bHasImpactPoint, const AActor* Instigator) const;

	/** 精防 120ms 窗口内成功弹反时削减攻击方的气量 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Damage", meta = (ClampMin = "0.0"))
	float ParryShredQi = 30.f;

	/** 格挡未破防时的伤害穿透倍率（默认 0 = 全额免伤） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Damage", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BlockDamageMultiplier = 0.f;

	/** 本受击体所属阵营（用于 UFeelHitboxComponent 敌我过滤） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Damage")
	EFeelCombatTeam Team = EFeelCombatTeam::Neutral;

	/**
	 * 身体部位受击盒映射表（可选）：
	 * 留空 = 整身胶囊 1.0x；填入后按 BoneName 或 ComponentName 自动匹配弱点/护甲倍率。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hurtbox")
	TArray<FFeelHurtboxPart> HurtboxParts;

	/** 判断本受击体是否可被 AttackerTeam 命中 */
	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	bool CanBeHarmedBy(EFeelCombatTeam AttackerTeam) const { return FeelCombatTeam::CanHarm(AttackerTeam, Team); }

	/** 重置血量与气至满值（用于训练场/木桩自动复位） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Damage")
	void ResetVitalsToMax();

	/** 有 ASC + UFeelAttributeSet 时读属性；否则退回组件内血量（非 GAS 载体） */
	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	float GetHealth() const;

	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	float GetMaxHealth() const;

	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	bool IsAlive() const { return GetHealth() > 0.f; }

	/**
	 * 伤害 GE（默认原生 UGE_HealthChange，Modifier 指向 UFeelAttributeSet::Health + SetByCaller(Data.Damage)）。
	 * 若在蓝图覆盖，会自动校验 Modifier 指向有效 Health 属性，无效则回退原生 UGE_HealthChange。
	 */
	UPROPERTY(EditAnywhere, Category = "Feel|Damage")
	TSubclassOf<UGameplayEffect> DamageEffect;

	// ---- 三段式管道与表现广播 ----

	/** Stage 1（Precalculation）：部位倍率之后、防御裁决之前，可注入攻防增益/暴击/易伤倍率 */
	FOnFeelDamagePipelineStage OnPreCalculateDamage;

	/** Stage 2（Pretake）：无敌帧之后、格挡/精防/扣血之前，可置 bNegated=true 拦截伤害（护盾/特殊免疫） */
	FOnFeelDamagePipelineStage OnPreTakeDamage;

	/** Stage 3（Taken）：结算完成后广播完整上下文（供 HitReact 方向受击动画、飘字与音效消费） */
	FOnFeelDamageTaken OnDamageTaken;

	/** 受击广播（表现层可订阅） */
	FOnFeelDamaged OnDamaged;

	/** 精防成功广播（供反击窗口与表现层订阅） */
	FOnFeelParried OnParried;

	/** 完整受击裁决结果广播（Hit / Blocked / GuardBroken / Parried） */
	FOnFeelHitOutcome OnHitOutcome;

private:
	UPROPERTY(EditAnywhere, Category = "Feel|Damage")
	float MaxHealth = 100.f;

	UPROPERTY(VisibleAnywhere, Category = "Feel|Damage")
	float Health = 100.f;

	/** 受击时冻结本角色表现（本地顿帧，不碰全局 TimeDilation）。Frames = 60Hz 整数帧 */
	void ApplyLocalHitstop(int32 Frames);
	void EndLocalHitstop();

	FTimerHandle HitstopTimer;

	/** 拥有者身上的 ASC（实现 IAbilitySystemInterface 才拿得到） */
	UAbilitySystemComponent* GetOwnerAbilitySystem() const;

	/** 校验并确保 DamageEffect 指向包含有效 Health Modifier 的 GE（防止损坏蓝图资产静默 0 伤） */
	void EnsureValidDamageEffect();
};
