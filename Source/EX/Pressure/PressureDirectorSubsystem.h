// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— 运行时中枢。
//
// 职责：
//   1. 追踪一个或多个"被观察的玩家"（RegisterTrackedPawn）；
//   2. 接收事件 / 采样，维护 12 条通道的 EMA；
//   3. 每帧聚合出 D / S / T / C；
//   4. 按带滞回的档位表选档，用曲线产出 FPressureResponse；
//   5. 档位变化时广播 OnPressureBandChanged，供 UI / AI 分支订阅。
//
// 注意：UWorldSubsystem 没有 Tick，这里用 FTSTicker 驱动（见 Initialize）。
// 时钟用的是"子系统自己的累计时钟"，不是 World 时间：暂停时不前进，避免暂停期间
// 的垃圾 delta 把 EMA 冲掉。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Containers/Ticker.h"
#include "GameplayTagContainer.h"
#include "PressureTypes.h"
#include "PressureMath.h"
#include "PressureDirectorSubsystem.generated.h"

class APawn;
class UPressureProfile;

/**
 *  一个被追踪玩家的运行时数据。
 *  这个结构是 UPROPERTY 数组元素：Pawn 用 TObjectPtr 持有，GC 安全。
 */
USTRUCT()
struct FPressureTrackedEntry
{
	GENERATED_BODY()

	/** 被观察的玩家 Pawn */
	UPROPERTY()
	TObjectPtr<APawn> Pawn = nullptr;

	/** 完整压力状态 */
	UPROPERTY()
	FPressureState State;

	/** 当前产出的响应（每帧重算） */
	UPROPERTY()
	FPressureResponse Response;

	/** 上一帧的档位下标，滞回判定用 */
	UPROPERTY()
	int32 PreviousBandIndex = 0;
};

/** 档位变化广播：谁变了、变成哪一档、原来是哪一档 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FPressureBandChangedSignature, APawn*, TrackedPawn, int32, NewBandIndex, int32, PreviousBandIndex);

/**
 *  压力总导演。每张 World 一个实例，仅在有 Game World 时创建。
 */
UCLASS(BlueprintType)
class UPressureDirectorSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:

	UPressureDirectorSubsystem();

	// ~begin USubsystem
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// ~end USubsystem

	/** 便捷取用：任意 WorldContextObject -> 子系统 */
	UFUNCTION(BlueprintPure, Category = "Pressure", meta = (WorldContext = "WorldContextObject"))
	static UPressureDirectorSubsystem* Get(const UObject* WorldContextObject);

	// ------------------------------------------------------------------
	// 追踪注册
	// ------------------------------------------------------------------

	/** 注册一个被观察玩家（重复注册会被忽略） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	void RegisterTrackedPawn(APawn* TrackedPawn);

	/** 注销 */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	void UnregisterTrackedPawn(APawn* TrackedPawn);

	/** 是否已注册 */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	bool IsTracked(const APawn* TrackedPawn) const;

	/** 取第一个被追踪的 Pawn（单机模板里就是玩家），没有则 nullptr */
	APawn* GetPrimaryTrackedPawn() const;

	/** 已追踪数量 */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	int32 GetTrackedCount() const { return Entries.Num(); }

	// ------------------------------------------------------------------
	// 输入
	// ------------------------------------------------------------------

	/** 喂一个离散事件，返回 false 表示该 Pawn 未被追踪 */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	bool PushEvent(APawn* TrackedPawn, const FPressureEvent& Event);

	/** 写一条连续采样通道（血量占比 / 无伤时长这类），不计入置信度 */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	bool PushChannelSample(APawn* TrackedPawn, EPressureChannel Channel, float Value);

	// ------------------------------------------------------------------
	// 查询
	// ------------------------------------------------------------------

	/** 取状态（原生），未追踪返回 nullptr */
	const FPressureState* GetState(const APawn* TrackedPawn) const;

	/** 取响应（原生），未追踪返回 nullptr */
	const FPressureResponse* GetResponse(const APawn* TrackedPawn) const;

	/** 蓝图友好版：取状态 */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	bool TryGetState(APawn* TrackedPawn, FPressureState& OutState) const;

	/** 蓝图友好版：取响应；未追踪时返回单位阵（不干预） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	FPressureResponse GetResponseFor(APawn* TrackedPawn) const;

	// ------------------------------------------------------------------
	// 调试
	// ------------------------------------------------------------------

	/** 强制 Tension（调试用）；bEnable=false 恢复 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Debug")
	void SetTensionOverride(bool bEnable, float Tension = 0.5f);

	/** 强制 Dominance */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Debug")
	void SetDominanceOverride(bool bEnable, float Value = 0.5f);

	/** 强制 Strain */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Debug")
	void SetStrainOverride(bool bEnable, float Value = 0.5f);

	/** 冻结 Tension 在当前值（观察某一个档位的敌人行为时用） */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Debug")
	void SetTensionLocked(bool bLocked);

	/** 是否冻结 */
	UFUNCTION(BlueprintPure, Category = "Pressure|Debug")
	bool IsTensionLocked() const { return bTensionLocked; }

	/** 开关屏幕调试文字 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Debug")
	void SetDebugEnabled(bool bEnabled);

	/** 调试开关状态 */
	UFUNCTION(BlueprintPure, Category = "Pressure|Debug")
	bool IsDebugEnabled() const { return bDebugEnabled; }

	/** 拼一段多行调试文本 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Debug")
	FString BuildDebugString() const;

	/** 把当前所有被追踪玩家的状态打到日志 */
	void DumpToLog() const;

	// ------------------------------------------------------------------
	// 配置
	// ------------------------------------------------------------------

	/** 换 Profile（会重建所有通道配置）；传 nullptr 则用瞬态默认 Profile */
	void SetProfile(UPressureProfile* InProfile);

	/** 当前 Profile（永不为 null：没有资产时用瞬态默认对象） */
	UPressureProfile* GetProfile() const;

	// ------------------------------------------------------------------
	// 事件
	// ------------------------------------------------------------------

	/** 档位变化广播 */
	UPROPERTY(BlueprintAssignable, Category = "Pressure")
	FPressureBandChangedSignature OnPressureBandChanged;

protected:

	/** FTSTicker 回调；返回 false 会自注销 */
	bool TickDirector(float DeltaTime);

	/** 单个玩家的每帧推进 */
	void TickEntry(FPressureTrackedEntry& Entry, float DeltaSeconds);

	/** 按 Profile 重建通道数组（注册时调用一次） */
	void RebuildChannels(FPressureState& State) const;

	/** 把一次事件写入通道 */
	void WriteEventToChannels(FPressureState& State, const FPressureEvent& Event);

	/** 选档 + 算响应 */
	void EvaluateResponse(FPressureTrackedEntry& Entry) const;

	/** 每帧调试绘制 */
	void DrawDebugText() const;

	/** 查找 */
	FPressureTrackedEntry* FindEntry(const APawn* TrackedPawn);
	const FPressureTrackedEntry* FindEntry(const APawn* TrackedPawn) const;

	/** 若没有 Profile，创建瞬态默认对象 */
	void EnsureProfile();

	/** 重建滞回带缓存（Profile 变更时调用，避免每帧分配） */
	void RebuildHysteresisCache();

protected:

	/** 当前配置（瞬态持有，避免引用外部资产的硬指针泄漏） */
	UPROPERTY(Transient)
	TObjectPtr<UPressureProfile> Profile = nullptr;

	/** 所有被追踪玩家 */
	UPROPERTY(Transient)
	TArray<FPressureTrackedEntry> Entries;

	/** FTSTicker 句柄（TWeakPtr，不能 UPROPERTY） */
	FTSTicker::FDelegateHandle TickHandle;

	/** 屏幕调试开关 */
	UPROPERTY(Transient)
	bool bDebugEnabled = false;

	/** 冻结 Tension */
	bool bTensionLocked = false;

	/** Tension 强制 */
	bool bOverrideTension = false;
	float OverrideTension = 0.5f;

	/** Dominance 强制 */
	bool bOverrideDominance = false;
	float OverrideDominance = 0.5f;

	/** Strain 强制 */
	bool bOverrideStrain = false;
	float OverrideStrain = 0.5f;

	/** 档位滞回带缓存（纯数学结构，不反射；Profile 变更时重建） */
	TArray<PressureMath::FHysteresisBand> CachedHysteresis;
};
