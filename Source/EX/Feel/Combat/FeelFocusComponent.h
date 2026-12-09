// Feel Lab — 锁定（Focus）
//
// 职责：锁定状态机 + 目标选择/切换 + 锁定下的相机软锁。不碰出招判定（那是战斗层的事），
// 只对外提供两样东西：GetAimDirection（战斗层瞄准用）、GetFocusTarget/GetFocusPoint（相机与表现用）。
//
// 锁定语义（2026-12-06 与用户确认）：
//   · 软锁相机：玩家不操控视角时，相机以 CameraFollowDegPerSec 转向目标；玩家一推视角就立刻把控制权交回，
//     本组件当帧不再写 ControlRotation。
//   · 视角切目标：玩家操控视角期间，每 SwitchEvalSeconds 重新在「相机前方 SwitchConeDeg 锥内」挑角度最小的目标；
//     两个目标与视线中心的角度差在 SwitchOverlapDeg 以内视为重叠，此时取离玩家更近的那个。
//   · 出招朝目标：战斗层起手解析瞄准时优先问 GetAimDirection。
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "FeelFocusComponent.generated.h"

class AActor;
class APlayerController;
class UEXInputSubsystem;

/** 锁定状态。Unlocked 时本组件不写相机、不改朝向。 */
UENUM(BlueprintType)
enum class EFeelFocusState : uint8
{
	Unlocked	UMETA(DisplayName = "未锁定"),
	Locked		UMETA(DisplayName = "已锁定"),
};

/** 锁定目标变化（切换、锁定、解除都广播）。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnFeelFocusChanged, AActor*, OldTarget, AActor*, NewTarget);

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelFocusComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UFeelFocusComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	// ---- 操作 ----

	/** 锁定 / 解除（绑定到 EX.Input.LockOn）。未锁定时在相机前方锥内自动选一个 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Focus")
	void ToggleLock();

	/** 显式锁指定目标（不检查距离/角度，调试与剧情用） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Focus")
	bool LockOnto(AActor* NewTarget);

	UFUNCTION(BlueprintCallable, Category = "Feel|Focus")
	void ReleaseLock();

	/** 解除锁定并说明原因（日志用，便于 PIE 归因） */
	void ReleaseLockWithReason(const TCHAR* Reason);

	// ---- 查询 ----

	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	bool IsLocked() const { return State == EFeelFocusState::Locked && IsTargetValid(FocusTarget.Get()); }

	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	EFeelFocusState GetFocusState() const { return State; }

	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	AActor* GetFocusTarget() const { return FocusTarget.Get(); }

	/** 目标的瞄准点（包围盒中心；没有包围盒时退回 actor 位置 + FocusHeightAboveFeet） */
	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	FVector GetFocusPoint() const;

	/** 从 Owner 指向目标的世界方向（含 Z，给相机用） */
	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	FVector GetDirectionToFocus() const;

	/** 战斗层瞄准用：锁定中返回朝目标的**水平**单位向量 */
	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	bool GetAimDirection(FVector& OutDir) const;

	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	float GetDistanceToFocus() const;

	/** 玩家此刻是否正在操控视角（相机控制权在玩家手上） */
	UFUNCTION(BlueprintPure, Category = "Feel|Focus")
	bool IsPlayerDrivingCamera() const { return bPlayerDrivingCamera; }

	// ---- 配置 ----

	/** 自动选目标的搜索半径（cm） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Search", meta = (ClampMin = "100.0"))
	float SearchRadius = 1800.f;

	/** 自动选目标时只考虑相机前方多少度的锥（度） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Search", meta = (ClampMin = "5.0", ClampMax = "180.0"))
	float AcquisitionConeDeg = 70.f;

	/** 超过这个距离自动解除锁定（cm） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Search", meta = (ClampMin = "100.0"))
	float BreakDistance = 2600.f;

	/** 目标偏到视线后方多少度自动解除（度，180 = 不解除） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Search", meta = (ClampMin = "30.0", ClampMax = "180.0"))
	float BreakBehindDeg = 150.f;

	/** 视角切目标：候选必须在相机前方这个锥内（度） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Switch", meta = (ClampMin = "5.0", ClampMax = "120.0"))
	float SwitchConeDeg = 40.f;

	/** 两个目标的角度差小于它就算「重叠」，改取更近的那个（度） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Switch", meta = (ClampMin = "0.0", ClampMax = "45.0"))
	float SwitchOverlapDeg = 10.f;

	/** 视角切目标的评估间隔（秒）。太密会每帧重扫 actor；0.15 约等于一次拇指轻推 */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Switch", meta = (ClampMin = "0.0"))
	float SwitchEvalSeconds = 0.15f;

	/** 视角输入模长超过它也算「玩家在操控」（作为朝向差检测的补充；0 = 忽略这一路判断） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Camera", meta = (ClampMin = "0.0"))
	float LookInputThreshold = 0.0f;

	/**
	 * 玩家操控相机的判定：本帧 ControlRotation 与「我上一次写进去的朝向」相差超过这个角度就认为鼠标/摇杆动过（度）。
	 * 不依赖输入标签映射：鼠标走 IA_MouseLook，它并不在 IC_Sandbox 的动作表里，按标签读值会永远读到 0。
	 */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Camera", meta = (ClampMin = "0.0"))
	float PlayerLookDeltaDeg = 0.05f;

	/** 检测到玩家操控后，控制权保持交给玩家多久（秒）。避免鼠标一动一停相机就来回抢 */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Camera", meta = (ClampMin = "0.0"))
	float PlayerControlHoldSeconds = 0.25f;

	/** 软锁相机的跟随角速度（度/秒）。越小越「软」，越大越「贴」 */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Camera", meta = (ClampMin = "10.0"))
	float CameraFollowDegPerSec = 240.f;

	/** 跟随时允许的最低/最高俯仰（度）。防止近距离目标把相机压到地面或掀到头顶 */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Camera")
	float CameraMinPitch = -55.f;

	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Camera")
	float CameraMaxPitch = 25.f;

	/** 锁定中的朝向参考点相对目标脚底的高度（目标没有包围盒时生效） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Camera")
	float FocusHeightAboveFeet = 110.f;

	/** 是否由本组件写 ControlRotation（关掉 = 只选目标，相机交给别的系统） */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Camera")
	bool bSteerCamera = true;

	/** 调试：每次锁定/切换/解除打日志 */
	UPROPERTY(EditAnywhere, Category = "Feel|Focus|Debug")
	bool bLogFocus = true;

	// ---- 事件 ----

	UPROPERTY(BlueprintAssignable, Category = "Feel|Focus")
	FOnFeelFocusChanged OnFocusChanged;

	// ---- 调试 ----

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Feel|Focus|Debug")
	EFeelFocusState State = EFeelFocusState::Unlocked;

private:
	/** 收集候选：带 UFeelDamageableComponent 的其它 actor，且在 SearchRadius 内 */
	void GatherCandidates(TArray<AActor*>& OutCandidates) const;

	/** 在相机前方锥内挑最优：角度最小者胜；两两角度差 <= SwitchOverlapDeg 时取更近 */
	AActor* PickBestCandidate(const TArray<AActor*>& Candidates, AActor* CurrentTarget, float ConeDeg) const;

	bool IsTargetValid(const AActor* Candidate) const;

	/** 目标的视线角度与距离（相对于当前相机） */
	void GetViewMetrics(const AActor* Candidate, float& OutAngleDeg, float& OutDistance) const;

	/** 软锁：把 ControlRotation 转向目标 */
	void SteerCameraToTarget(float DeltaTime);

	/** 玩家操控视角期间，按「最靠近画面中心」重选目标 */
	void ConsiderSwitch();

	const UEXInputSubsystem* ResolveInputSubsystem() const;
	APlayerController* ResolvePlayerController() const;

	/** 读当前帧视角输入模长（没有输入层时返回 0）。仅作补充判据，见 PlayerLookDeltaDeg */
	float ReadLookInputMagnitude() const;

	/** 本帧 ControlRotation 是否被玩家改过（与 LastWrittenRotation 比较） */
	bool HasPlayerMovedCamera() const;

	/** 记录本帧结束时的 ControlRotation（每帧都记，非跟随时也记） */
	void RememberControlRotation();

	void SetTarget(AActor* NewTarget, const TCHAR* Reason);

	TWeakObjectPtr<AActor> FocusTarget;

	/** 是否正在由玩家操控相机（上一帧的判定结果） */
	bool bPlayerDrivingCamera = false;

	float SwitchEvalAccum = 0.f;

	/** 上一次由本组件写进 ControlRotation 的朝向；与当前朝向比较即可知道玩家是否动过视角 */
	FRotator LastWrittenRotation = FRotator::ZeroRotator;
	bool bHasLastWritten = false;

	/** 玩家操控相机的保持期截止时间（FPlatformTime 秒） */
	double PlayerControlUntil = 0.0;

	bool bOrderedAfterController = false;
};
