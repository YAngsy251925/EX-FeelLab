// Feel Lab — 运行时调参层
//
// 三层优先级：运行时覆盖（本子系统） > 资产默认（UCombatMoveDataAsset） > ini 初始值
// 目的：PIE 里改参数立刻生效，不需要重启、也不需要改资产；满意后再写回资产。
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "FeelTuningSubsystem.generated.h"

/** 可在运行时热调的手感参数。全部有合理默认值，缺省时行为与之前一致。 */
USTRUCT(BlueprintType)
struct FFeelTuning
{
	GENERATED_BODY()

	/**
	 * 命中顿帧时长（毫秒）。参照系固定为 60Hz，与招式帧率无关 ——
	 * 这是日式动作/格斗游戏的通行做法：源码用毫秒，设计师交流用「帧@60」。
	 * 67ms ≈ 4 帧@60。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitstop", meta = (ClampMin = "0.0", ClampMax = "400.0"))
	float HitstopMs = 67.0f;

	/**
	 * 顿帧帧数覆盖（-1 = 用招式数据里的 HitstopFrames）。
	 * 调试用：改毫秒时会同步换算到这里，保证"帧是唯一真值"在调试路径上也成立。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitstop", meta = (ClampMin = "-1", ClampMax = "30"))
	int32 HitstopFramesOverride = -1;

	/** 是否启用顿帧 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitstop")
	bool bEnableHitstop = true;

	/**
	 * 顿帧触发帧的运行时覆盖（-1 = 用资产里的 HitstopFrame，资产再为 -1 则用判定帧起点）。
	 * 面板上拖动时间轴的橙色指针就是在改这个值。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitstop", meta = (ClampMin = "-1", ClampMax = "600"))
	int32 HitstopFrameOverride = -1;

	/**
	 * 输入缓冲的最大保留**招式逻辑帧**（与帧率无关；顿帧期间逻辑帧冻结，年龄不增长）。
	 * <= 0 表示不按年龄过期，只等窗口/招式结束兑现。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Input", meta = (ClampMin = "0", ClampMax = "60"))
	int32 MaxBufferFrames = 20;

	/**
	 * 轻量预输入回查窗（秒）：Combo / 取消窗口开启首帧回查 FEXInputTrace 最近按下。
	 * 默认 0.15s（约 4.5 逻辑帧 @30Hz），0 = 严格帧内判定（可用于手感 A/B 对比）。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Input", meta = (ClampMin = "0.0", ClampMax = "0.5"))
	float PreInputBufferSeconds = 0.15f;

	/** 调试面板是否显示 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Debug")
	bool bShowDebugPanel = false;

	/** 每次进入 Active 自动触发一次顿帧（无敌人时用来验证顿帧手感） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Debug")
	bool bAutoHitstopOnActive = true;
};

DECLARE_MULTICAST_DELEGATE(FOnFeelTuningChanged);

UCLASS()
class EX_API UFeelTuningSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UFeelTuningSubsystem* Get(const UObject* WorldContext);

	//~ USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	//~ End of USubsystem

	const FFeelTuning& GetTuning() const { return Tuning; }

	/** 按名字改一个字段，返回是否识别；供控制台 Feel.Set 与调试面板共用 */
	bool SetByName(const FString& Key, const FString& Value);

	/** 按名字读一个字段，未识别返回空 */
	FString GetByName(const FString& Key) const;

	/** 列出所有可调参数（名字 + 当前值），供 Feel.DumpTuning 与面板使用 */
	TArray<TPair<FString, FString>> ListParameters() const;

	/** 参数变化广播（Slate 面板订阅） */
	FOnFeelTuningChanged OnTuningChanged;

private:
	FFeelTuning Tuning;

	void LoadFromIni();
	void BroadcastChanged();
};
