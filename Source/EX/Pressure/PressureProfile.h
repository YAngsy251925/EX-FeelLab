// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— 配置层。
//
// UPressureProfile 是一个 UDataAsset，美术/策划用一张图表就能改动整套行为：
//   * 通道权重与时间常数（决定 D/S 的"手感"）
//   * N0 / 限速 / 无伤时长满值时间（决定节奏）
//   * 档位数组（enter/exit 滞回阈值 + 各参数曲线）
//
// 没有配 Profile 时系统不会崩：Subsystem 会 new 一个瞬态默认 Profile 跑起来，
// 默认值就是"单位矩阵"（所有乘法器 1.0），敌人行为与模板完全一致。

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "PressureTypes.h"
#include "PressureMath.h"
#include "PressureProfile.generated.h"

class UCurveFloat;

/**
 *  单条通道的配置。
 *  用数组而不是 TMap<EPressureChannel, ...> 是为了编辑器里顺序稳定、方便复制粘贴。
 */
USTRUCT(BlueprintType)
struct FPressureChannelConfig
{
	GENERATED_BODY()

	/** 通道 ID */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Channel")
	EPressureChannel Channel = EPressureChannel::HitAccuracy;

	/** 聚合权重：0 表示这条通道完全不参与 D/S */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Channel", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float Weight = 1.0f;

	/** EMA 时间常数（秒）：越大越"迟钝" */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Channel", meta = (ClampMin = "0.01", ClampMax = "120.0", Units = "s"))
	float Tau = 2.5f;

	/** 无输入时 Raw 的回落时间常数（秒） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Channel", meta = (ClampMin = "0.01", ClampMax = "600.0", Units = "s"))
	float DecayTau = 8.0f;

	/** 事件强度倍率（乘在 FPressureEvent::Magnitude 上） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Channel", meta = (ClampMin = "0.0", ClampMax = "4.0"))
	float Gain = 1.0f;

	/** true = 采样通道（血量占比、无伤时长），只由 PushChannelSample 写入，不计入置信度 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Channel")
	bool bSampled = false;

	FPressureChannelConfig() = default;

	FPressureChannelConfig(EPressureChannel InChannel, float InWeight, float InTau, float InDecayTau, float InGain, bool bInSampled)
		: Channel(InChannel), Weight(InWeight), Tau(InTau), DecayTau(InDecayTau), Gain(InGain), bSampled(bInSampled)
	{
	}
};

/**
 *  9 个响应参数各一条曲线，X = Tension [0,1]，Y = 乘法器。
 *  曲线为空时回落到 Profile 的 DefaultResponse 对应值（因此"只配一条曲线"也能用）。
 */
USTRUCT(BlueprintType)
struct FPressureResponseCurves
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> Aggression = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> TelegraphRate = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> FeintRate = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> ReadRate = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> ComboLength = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> Spacing = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> AttackInterval = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> PunishWindow = nullptr;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Curve") TObjectPtr<UCurveFloat> MaxAttackers = nullptr;

	/** 以 Tension 为 X 求值；缺曲线用 Defaults 对应值补齐 */
	FPressureResponse Evaluate(float Tension, const FPressureResponse& Defaults) const;
};

/**
 *  一个压力档位。
 *
 *  滞回：T 上穿 EnterThreshold 才进入本档，下穿 ExitThreshold 才离开本档。
 *  例：中档 Enter=0.66 / Exit=0.58，则 0.58~0.66 是"谁在谁留"的缓冲区。
 */
USTRUCT(BlueprintType)
struct FPressureBand
{
	GENERATED_BODY()

	/** 档位标签，供 AI / UI 分支使用（例：Pressure.Band.Low / Mid / High） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Band")
	FGameplayTag BandTag;

	/** 进入阈值（T 上穿） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Band", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float EnterThreshold = 0.0f;

	/** 退出阈值（T 下穿）；必须小于 EnterThreshold 才有滞回效果 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Band", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float ExitThreshold = 0.0f;

	/** 本档的响应曲线 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Band")
	FPressureResponseCurves Curves;

	/** 本档整体缩放（乘在曲线结果上），用于快速做"整体更凶一点"这种调整 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Band")
	FPressureResponse BandScale;
};

/**
 *  Pressure Director 的全部可调参数。
 */
UCLASS(BlueprintType)
class UPressureProfile : public UDataAsset
{
	GENERATED_BODY()

public:

	UPressureProfile();

	// ---- 通道配置 ----

	/** 12 条通道的权重与时间常数；缺失的通道使用内置默认值 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pressure|Channels")
	TArray<FPressureChannelConfig> Channels;

	// ---- 档位 ----

	/** 档位数组，运行时会按 EnterThreshold 升序排序 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pressure|Bands")
	TArray<FPressureBand> Bands;

	/** 曲线缺失 / 置信度不足时的兜底响应（默认全 1.0） */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pressure|Bands")
	FPressureResponse DefaultResponse;

	// ---- 评分参数 ----

	/** Confidence = 1 - exp(-N/N0) 的 N0（达到 63% 置信度所需样本数） */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pressure|Scoring", meta = (ClampMin = "1.0", ClampMax = "500.0"))
	float ConfidenceN0 = 12.0f;

	/** Tension 每秒最大变化量；<=0 表示不限速 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pressure|Scoring", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float MaxTensionDeltaPerSecond = 0.35f;

	/** 无伤多久算"满值"（Listener 采样 NoDamageUptime 时用） */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Pressure|Scoring", meta = (ClampMin = "0.5", ClampMax = "120.0", Units = "s"))
	float NoDamageFullSeconds = 8.0f;

	// ---- 查询 ----

	/** 取通道配置；没配时返回内置默认值 */
	const FPressureChannelConfig& GetChannelConfig(EPressureChannel Channel) const;

	/** 内置默认通道配置（12 条，与 EPressureChannel 同序） */
	static const TArray<FPressureChannelConfig>& GetDefaultChannelConfigs();

	/** 取档位；越界返回 nullptr */
	const FPressureBand* GetBand(int32 Index) const;

	/** 档位数量 */
	int32 NumBands() const { return Bands.Num(); }

	/** 按 EnterThreshold 升序排序（SelectBand 的前提） */
	void SortBands();

	/** 把本档位数组导出成纯数学用的滞回带 */
	void BuildHysteresisBands(TArray<PressureMath::FHysteresisBand>& OutBands) const;

	/** 给没配 tag 的档位尝试解析默认标签（Pressure.Band.Low / Mid / High） */
	void EnsureDefaultBandTags();

	/** 载入后整理数据（排序 + 补 tag） */
	virtual void PostLoad() override;
};
