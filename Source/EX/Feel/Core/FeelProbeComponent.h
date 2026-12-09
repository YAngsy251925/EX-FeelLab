// Feel Lab — 手感探针组件（A1 延迟层的最小实现）
//
// 设计取舍（TDD §9.1）：
//   1) 时间戳用 FPlatformTime::Seconds()，不用 World Time —— 后者会被 TimeDilation 污染
//   2) 帧号用 GFrameCounter，便于和截图/回放对齐
//   3) 组件不依赖任何 BP 改造：由 UFeelProbeSubsystem 在运行时挂到玩家 Pawn 上
//
// 当前度量的是「移动意图 → 实际位移」：
//   InputPressed = 摇杆/按键产生非零移动输入的那一帧
//   LogicStarted = 角色速度从静止越过阈值的时刻
// 这条链路不碰战斗，先把“能测”跑通；M1 接招式后再换成 攻击输入 → 招式逻辑。
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Feel/Core/FeelMetrics.h"
#include "FeelProbeComponent.generated.h"

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelProbeComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UFeelProbeComponent();

	//~ UActorComponent
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	//~ End of UActorComponent

	/** 外部（战斗层）可主动打点 */
	UFUNCTION(BlueprintCallable, Category = "Feel")
	void RecordEvent(EFeelEvent Event);

	UFUNCTION(BlueprintPure, Category = "Feel")
	float GetLastLatencyMs() const { return LastLatencyMs; }

	UFUNCTION(BlueprintPure, Category = "Feel")
	int32 GetSampleCount() const { return Latencies.Num(); }

	/** 打印统计（控制台命令 Feel.DumpProbe 调用） */
	void DumpSummary() const;

protected:
	/** 输入意图的判定阈值（0..1 的输入向量长度） */
	UPROPERTY(EditDefaultsOnly, Category = "Feel")
	float IntentThreshold = 0.1f;

	/** 判定“真的动起来了”的速度阈值 cm/s */
	UPROPERTY(EditDefaultsOnly, Category = "Feel")
	float MoveSpeedThreshold = 50.f;

	/** 判定“已停下”的速度阈值 cm/s */
	UPROPERTY(EditDefaultsOnly, Category = "Feel")
	float StopSpeedThreshold = 10.f;

	/** 保留最近多少次采样 */
	UPROPERTY(EditDefaultsOnly, Category = "Feel")
	int32 MaxSamples = 240;

	/** 自动汇总日志的间隔（秒） */
	UPROPERTY(EditDefaultsOnly, Category = "Feel")
	float AutoLogInterval = 5.f;

private:
	FFeelTrace Trace;
	TArray<float> Latencies;

	bool bIntentActive = false;
	bool bIsMoving = false;
	float LastLatencyMs = 0.f;
	double LastAutoLogTime = 0.0;

	void CaptureLatency();
};
