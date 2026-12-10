// Feel Lab — 可受击组件
//
// 给"被打的一方"用：接受命中、记录血量、触发受击反应。
// M1 阶段只做最小闭环：命中 → 双方顿帧（本地）→ 日志指标。
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "FeelDamageableComponent.generated.h"

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnFeelDamaged, float /*Damage*/, AActor* /*Instigator*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnFeelParried, AActor* /*Attacker*/, float /*ShreddedQi*/);

/** 阶段 G：受击裁决结果（区分正常命中、格挡、同帧破防与 120ms 精防弹反） */
UENUM(BlueprintType)
enum class EFeelHitOutcome : uint8
{
	Ignored		UMETA(DisplayName = "已忽略（死亡或无效）"),
	Hit			UMETA(DisplayName = "正常命中"),
	Blocked		UMETA(DisplayName = "格挡成功"),
	GuardBroken	UMETA(DisplayName = "格挡气空破防"),
	Parried		UMETA(DisplayName = "精防弹反成功"),
};

class UAbilitySystemComponent;
class UGameplayEffect;

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelDamageableComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/**
	 * 受击。
	 * @param VictimHitstopFrames 受击方顿帧帧数（60Hz 参照的整数帧；0 = 不停）
	 */
	virtual void BeginPlay() override;

	UFUNCTION(BlueprintCallable, Category = "Feel|Damage")
	EFeelHitOutcome ApplyHit(float Damage, AActor* Instigator, int32 VictimHitstopFrames = 0, float GuardQiDamage = 25.f);

	/** 精防 120ms 窗口内成功弹反时削减攻击方的气量 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Damage", meta = (ClampMin = "0.0"))
	float ParryShredQi = 30.f;

	/** 格挡未破防时的伤害穿透倍率（默认 0 = 全额免伤） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Damage", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float BlockDamageMultiplier = 0.f;

	/** 精防成功广播（供反击窗口与表现层订阅） */
	FOnFeelParried OnParried;

	/** 有 ASC + UFeelAttributeSet 时读属性；否则退回组件内血量（非 GAS 载体） */
	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	float GetHealth() const;

	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	float GetMaxHealth() const;

	UFUNCTION(BlueprintPure, Category = "Feel|Damage")
	bool IsAlive() const { return GetHealth() > 0.f; }

	/**
	 * 可选：伤害走 GameplayEffect（SetByCaller 键 "Data.Damage"，取负值）。
	 * 留空时用 ASC->ApplyModToAttribute 直接改 Health——同样是 GAS 属性，只是跳过 GE 管线。
	 */
	UPROPERTY(EditAnywhere, Category = "Feel|Damage")
	TSubclassOf<UGameplayEffect> DamageEffect;

	/** 受击广播（表现层可订阅） */
	FOnFeelDamaged OnDamaged;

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

	/** 资产缺失时的默认伤害 GE 路径（可在蓝图里改 DamageEffect 覆盖） */
	UPROPERTY(EditAnywhere, Category = "Feel|Damage")
	FSoftClassPath DefaultDamageEffectPath = FSoftClassPath(TEXT("/Game/Feel/Combat/GE_Feel_Damage.GE_Feel_Damage_C"));

	/** 懒加载：BeginPlay 或首次命中时解析 DefaultDamageEffectPath */
	void ResolveDamageEffectClass();
};
