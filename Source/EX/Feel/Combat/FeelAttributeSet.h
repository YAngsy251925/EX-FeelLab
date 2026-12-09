// Feel Lab — 属性集（GAS 数值层，A 路线）
//
// 只承载"被打的一方有多少血、上限多少"。招式、窗口、顿帧仍在 FeelCombatComponent，
// 这里不参与任何帧判定——这是 A 路线的边界：GAS 只管数值与状态，不管手感仲裁。
#pragma once

#include "CoreMinimal.h"
#include "AttributeSet.h"
#include "AbilitySystemComponent.h"
#include "FeelAttributeSet.generated.h"

struct FGameplayEffectModCallbackData;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnFeelAttributeChanged, float, NewValue, float, OldValue, AActor*, Instigator);


#define FEEL_ATTRIBUTE_ACCESSORS(ClassName, PropertyName) \
	GAMEPLAYATTRIBUTE_PROPERTY_GETTER(ClassName, PropertyName) \
	GAMEPLAYATTRIBUTE_VALUE_GETTER(PropertyName) \
	GAMEPLAYATTRIBUTE_VALUE_SETTER(PropertyName) \
	GAMEPLAYATTRIBUTE_VALUE_INITTER(PropertyName)

UCLASS()
class EX_API UFeelAttributeSet : public UAttributeSet
{
	GENERATED_BODY()

public:
	UFeelAttributeSet();

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_Health, Category = "Feel|Attributes")
	FGameplayAttributeData Health;
	FEEL_ATTRIBUTE_ACCESSORS(UFeelAttributeSet, Health)

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxHealth, Category = "Feel|Attributes")
	FGameplayAttributeData MaxHealth;
	FEEL_ATTRIBUTE_ACCESSORS(UFeelAttributeSet, MaxHealth)

	// ---- 气（资源层，见 Docs/FEEL_LAB_气与资源架构_v1.md）----
	// 与血量同源：只复制这两个值；"够不够放某档"这类派生判断不复制，本地算。
	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_Qi, Category = "Feel|Attributes")
	FGameplayAttributeData Qi;
	FEEL_ATTRIBUTE_ACCESSORS(UFeelAttributeSet, Qi)

	UPROPERTY(BlueprintReadOnly, ReplicatedUsing = OnRep_MaxQi, Category = "Feel|Attributes")
	FGameplayAttributeData MaxQi;
	FEEL_ATTRIBUTE_ACCESSORS(UFeelAttributeSet, MaxQi)

	/**
	 * 手动广播血量变化（ApplyModToAttribute 路径用：它不触发 PostGameplayEffectExecute，
	 * 所以由伤害组件在改完数值后调这里，保证订阅者与钳制行为一致）。
	 */
	void NotifyHealthChanged(float OldValue, AActor* Instigator);

	/** 同上，气版本（GE 管线之外改值后广播，保证订阅者与钳制行为一致） */
	void NotifyQiChanged(float OldValue, AActor* Instigator);

	/** 当前血量变化（表现层/UI 订阅） */
	UPROPERTY(BlueprintAssignable, Category = "Feel|Attributes")
	FOnFeelAttributeChanged OnHealthChanged;

	UPROPERTY(BlueprintAssignable, Category = "Feel|Attributes")
	FOnFeelAttributeChanged OnMaxHealthChanged;

	/** 气变化（表现层/UI 订阅；不要轮询） */
	UPROPERTY(BlueprintAssignable, Category = "Feel|Attributes")
	FOnFeelAttributeChanged OnQiChanged;

	UPROPERTY(BlueprintAssignable, Category = "Feel|Attributes")
	FOnFeelAttributeChanged OnMaxQiChanged;

protected:
	virtual void PreAttributeChange(const FGameplayAttribute& Attribute, float& NewValue) override;
	virtual void PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& NewValue) const override;
	virtual void PostGameplayEffectExecute(const FGameplayEffectModCallbackData& Data) override;

	/** 联机：属性要复制到客户端，否则客户端看到的是初始值（血量永远满） */
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION()
	void OnRep_Health(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_MaxHealth(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_Qi(const FGameplayAttributeData& OldValue);

	UFUNCTION()
	void OnRep_MaxQi(const FGameplayAttributeData& OldValue);

private:
	/** 钳制辅助：PreAttributeChange 与 PreAttributeBaseChange 共用 */
	void ClampAttribute(const FGameplayAttribute& Attribute, float& NewValue) const;
};
