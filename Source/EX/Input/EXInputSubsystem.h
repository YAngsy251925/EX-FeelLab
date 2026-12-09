// EX 输入层 — 每个本地玩家一个的输入子系统
//
// 职责只有三件：记录输入事实（时间轴）、管理输入模式、同步分发事件。
// 它不判断"该不该出招"，也不碰动画——仲裁留在战斗层。
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "UObject/ObjectKey.h"
#include "Input/EXInputTypes.h"
#include "Input/EXInputTrace.h"
#include "EXInputSubsystem.generated.h"

class APlayerController;
class UEnhancedInputComponent;
class UEnhancedInputLocalPlayerSubsystem;
class UEnhancedPlayerInput;
class UInputAction;
class UInputMappingContext;
class UEXPawnInputComponent;
struct FInputActionInstance;

UCLASS()
class EX_API UEXInputSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()

public:
	//~ ULocalPlayerSubsystem
	virtual void PlayerControllerChanged(APlayerController* NewPlayerController) override;
	//~ End of ULocalPlayerSubsystem

	virtual void Deinitialize() override;

	/** 取本地玩家上的子系统；没有则返回空 */
	static UEXInputSubsystem* Get(const ULocalPlayer* LocalPlayer);
	/** 非本地玩家控制器返回空（专用服务器上永远为空） */
	static UEXInputSubsystem* Get(const APlayerController* PC);

	// ---- 查询 ----
	const FEXInputTrace& GetTrace() const { return Trace; }

	/** 未经战斗层处理的当前值。P1 没有 Agent，恒返回默认值。 */
	FInputActionValue GetValue(const FGameplayTag& InputTag) const;

	void SetInputOutcome(uint64 Seq, EEXInputOutcome Outcome);

	/** 2D 轴值（Move / MoveWorld / Look）。类型不是 Axis2D 时返回零，不触发断言。 */
	FVector2D GetValue2D(const FGameplayTag& InputTag) const;

	APlayerController* GetBoundController() const { return BoundController.Get(); }

	/** 运行期通过委托观察到的 IMC（5.8 没有公开的"列出已添加 IMC"接口） */
	const TArray<TWeakObjectPtr<const UInputMappingContext>>& GetObservedMappingContexts() const { return KnownContexts; }
	UEnhancedPlayerInput* GetPlayerInput() const { return BoundPlayerInput.Get(); }
	int32 GetBoundActionCount() const { return Bindings.Num(); }
	bool IsBound() const { return BoundInputComponent.IsValid(); }

	// ---- 输入模式与阻塞（都成对使用，句柄用于防止重复释放）----
	FEXInputModeHandle PushInputMode(const FGameplayTag& ModeTag);
	void PopInputMode(FEXInputModeHandle Handle);
	FEXInputBlockHandle BlockAll(FName Reason);
	void UnblockAll(FEXInputBlockHandle Handle);
	FEXInputBlockHandle BlockMove(FName Reason);
	void UnblockMove(FEXInputBlockHandle Handle);

	/** 按句柄 Id 释放模式（控制台 EX.Input.Mode Pop 用） */
	bool PopInputModeById(uint64 Id);

	/** 打印输入模式、持有者、阻塞计数与当前 Agent */
	void DumpModeState(const TCHAR* Prefix) const;

	/** 当前是否被 BlockAll 屏蔽（菜单/过场用 BlockAll，BlockMove 只管移动） */
	bool IsAllBlocked() const { return BlockAllOwners.Num() > 0; }

	// ---- Agent（每个本地玩家同时只有一个）----
	void RegisterAgent(UEXPawnInputComponent* Agent);
	void UnregisterAgent(UEXPawnInputComponent* Agent);
	UEXPawnInputComponent* GetActiveAgent() const { return ActiveAgent.Get(); }

private:
	struct FEXActionBindingSet
	{
		uint32 Started = 0;
		uint32 Triggered = 0;
		uint32 Canceled = 0;
		uint32 Completed = 0;
	};

	void BindToController(APlayerController* NewPlayerController);
	void UnbindFromController();
	void RebuildActionSet();

	UFUNCTION()
	void HandleMappingContextAdded(const UInputMappingContext* MappingContext);

	UFUNCTION()
	void HandleMappingContextRemoved(const UInputMappingContext* MappingContext);

	UFUNCTION()
	void HandleControlMappingsRebuilt();

	void OnActionStarted(const FInputActionInstance& Instance);
	void OnActionTriggered(const FInputActionInstance& Instance);
	void OnActionCanceled(const FInputActionInstance& Instance);
	void OnActionCompleted(const FInputActionInstance& Instance);

	/** Started / Canceled / Completed 落时间轴；Triggered 只更新当前值 */
	void HandleEdgeEvent(const FInputActionInstance& Instance, ETriggerEvent Phase);

	/** P1 没有配置资产：恒返回空。P2 接 UEXPawnInputComponent 后在此查表。 */
	const UInputAction* FindActionForTag(const FGameplayTag& InputTag) const;

	/** 当前动作集合（以 TObjectKey 为键，避免卸载资产后的悬空裸指针），每个动作 4 条绑定 */
	TMap<TObjectKey<const UInputAction>, FEXActionBindingSet> Bindings;

	/** 运行期观察到的 IMC（映射重建只给 IA 列表，IMC 名靠委托记录） */
	TArray<TWeakObjectPtr<const UInputMappingContext>> KnownContexts;

	/** 以 TObjectKey 为键的当前值 */
	TMap<TObjectKey<const UInputAction>, FInputActionValue> CurrentValues;

	/** 按住中的按下记录 Seq */
	TMap<TObjectKey<const UInputAction>, uint64> PressSeqs;

	FEXInputTrace Trace;

	/** 当前生效的 Pawn 级 Agent */
	TWeakObjectPtr<UEXPawnInputComponent> ActiveAgent;

	/** 由当前 ActiveAgent 配置加入的 IMC；仅注销当前 ActiveAgent 时移除 */
	TSet<TObjectKey<const UInputMappingContext>> OwnedMappingContexts;

	// ---- 输入模式 ----
	/** 每个模式标签的持有者计数 */
	TMap<FGameplayTag, int32> ModeOwners;

	/** 句柄 Id → 模式标签（Pop 只给 Id 时用来还原标签） */
	TMap<uint64, FGameplayTag> ModeHandleTags;

	/** 基线句柄：第一次绑定控制器时压入 EX.InputMode.Gameplay */
	FEXInputModeHandle BaselineMode;

	/** BlockAll / BlockMove 的持有者（引用计数，按句柄释放） */
	TArray<FEXInputBlockHandle> BlockAllOwners;
	TArray<FEXInputBlockHandle> BlockMoveOwners;

	/** 句柄 Id 分配器，从 1 起 */
	uint64 NextHandleId = 1;

	/** 存在非 Gameplay 模式时移除 Gameplay 标签，否则加回 */
	void SyncGameplayTag();

	TWeakObjectPtr<APlayerController> BoundController;
	TWeakObjectPtr<UEnhancedInputComponent> BoundInputComponent;
	TWeakObjectPtr<UEnhancedInputLocalPlayerSubsystem> BoundEnhancedInput;
	TWeakObjectPtr<UEnhancedPlayerInput> BoundPlayerInput;
};
