// Feel Lab — 训练木桩
//
// 用途：没有敌人时也能验证"命中判定 → 受击 → 双方顿帧"这条链路。
// 运行时用控制台 Feel.SpawnDummy 在玩家面前生成一个。
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AbilitySystemInterface.h"
#include "FeelTrainingDummy.generated.h"

class UCapsuleComponent;
class UStaticMeshComponent;
class UTextRenderComponent;
class UFeelDamageableComponent;
class UAbilitySystemComponent;
class UFeelAttributeSet;

UCLASS()
class EX_API AFeelTrainingDummy : public AActor, public IAbilitySystemInterface
{
	GENERATED_BODY()

public:
	AFeelTrainingDummy();

	// ---- GAS 数值层（A 路线）----
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

	UFUNCTION(BlueprintPure, Category = "Feel|Attributes")
	UFeelAttributeSet* GetFeelAttributeSet() const;

	/** 在玩家前方生成一个木桩 */
	UFUNCTION(BlueprintCallable, Category = "Feel", meta = (WorldContext = "WorldContextObject"))
	static AFeelTrainingDummy* SpawnInFrontOfPlayer(const UObject* WorldContextObject, float Distance = 180.f);

	UFeelDamageableComponent* GetDamageable() const { return Damageable; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	UPROPERTY(VisibleAnywhere, Category = "Feel")
	TObjectPtr<UCapsuleComponent> Capsule;

	UPROPERTY(VisibleAnywhere, Category = "Feel")
	TObjectPtr<UStaticMeshComponent> Mesh;

	/** 头顶 3D 血量/气槽读数（事件驱动刷新，零 Tick） */
	UPROPERTY(VisibleAnywhere, Category = "Feel")
	TObjectPtr<UTextRenderComponent> StatusText;

	UPROPERTY(VisibleAnywhere, Category = "Feel")
	TObjectPtr<UFeelDamageableComponent> Damageable;

	/** 木桩也有 ASC：这样"命中走 GAS 属性"这条路对敌我双方一致 */
	UPROPERTY(VisibleAnywhere, Category = "Feel|Attributes")
	TObjectPtr<UAbilitySystemComponent> AbilitySystem;

	UPROPERTY(VisibleAnywhere, Category = "Feel|Attributes")
	TObjectPtr<UFeelAttributeSet> FeelAttributes;

	/** 受击时短暂染色，给一个看得见的反馈 */
	UFUNCTION()
	void HandleDamaged(float Damage, AActor* DamageInstigator);

	UFUNCTION()
	void HandleVitalChanged(float NewValue, float OldValue, AActor* InstigatorActor);

	void UpdateStatusText();
	void AutoResetDummy();

	FTimerHandle ResetTimerHandle;
};
