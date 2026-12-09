// EX 输入层 — Pawn 级 Agent
//
// 承担两件事：声明这个 Pawn 用哪份 UEXInputConfig；向本地玩家的 UEXInputSubsystem 注册。
// 没有 Agent 的 Pawn（AI、场景里摆的角色）不注册，也就没有任何输入绑定。
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Input/EXInputTypes.h"
#include "EXPawnInputComponent.generated.h"

class AController;
class APawn;
class UEXInputConfig;
class UEXInputSubsystem;
class UInputAction;

UCLASS(ClassGroup = (EX, Input), meta = (BlueprintSpawnableComponent))
class EX_API UEXPawnInputComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UEXPawnInputComponent();

	UPROPERTY(EditDefaultsOnly, Category = "EX|Input")
	TSoftObjectPtr<UEXInputConfig> DefaultInputConfig;

	UPROPERTY(EditDefaultsOnly, Category = "EX|Input")
	TArray<TObjectPtr<UEXInputConfig>> AdditionalInputConfigs;

	// ---- 监听（同帧同步分发）----
	void AddListener(FEXInputListener Listener);
	void RemoveAllListeners();

	// ---- 查表 ----
	const UInputAction* FindActionForTag(const FGameplayTag& InputTag) const;
	void FindAllActionsForTag(const FGameplayTag& InputTag, TArray<const UInputAction*>& OutActions) const;
	FGameplayTag FindTagForAction(const UInputAction* Action) const;

	bool IsRegistered() const { return bRegistered; }

	/** 第二锚点：已注册时什么都不做，可重复调用 */
	void TryRegisterNow();

	/** 只由子系统调用 */
	void ReceiveInputEvent(const FEXInputEvent& Event);

	/** 默认配置 + 附加配置，去重 */
	void GetAllConfigs(TArray<const UEXInputConfig*>& OutConfigs) const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION()
	void OnOwnerControllerChanged(APawn* Pawn, AController* OldController, AController* NewController);

private:
	friend class UEXInputSubsystem;

	void SetRegistered(bool bInRegistered) { bRegistered = bInRegistered; }
	void UnregisterFromSubsystem();

	TArray<FEXInputListener> Listeners;
	TWeakObjectPtr<UEXInputSubsystem> RegisteredSubsystem;
	bool bRegistered = false;
};
