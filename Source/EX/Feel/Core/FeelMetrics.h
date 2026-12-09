// Feel Lab — 手感度量：事件轨迹与统计
// 见 TDD §9.1（L1 延迟层）。设计约束：
//   1) 时间戳用「墙钟秒」，不用 World Time（会被 TimeDilation 污染）
//   2) 帧号单独记录，用于对齐回放
//   3) 所有计算是纯函数，便于单测与 A/B 对比
#pragma once

#include "CoreMinimal.h"
#include "Feel/FeelTypes.h"

/** 一个带时间与帧号的采样点 */
struct FFeelSample
{
	EFeelEvent Event = EFeelEvent::InputPressed;
	int32 Frame = 0;
	double Seconds = 0.0;

	FFeelSample() = default;
	FFeelSample(EFeelEvent InEvent, int32 InFrame, double InSeconds)
		: Event(InEvent), Frame(InFrame), Seconds(InSeconds) {}
};

/**
 * 一次输入→表现的完整轨迹。
 * 用法：Press 时 Record(InputPressed)，动画真正开始播放时 Record(LogicStarted)…
 */
class EX_API FFeelTrace
{
public:
	void Reset() { Samples.Reset(); }

	/** 记录一个事件（返回引用便于链式读取） */
	const FFeelSample& Record(EFeelEvent Event, int32 Frame, double Seconds);

	int32 Num() const { return Samples.Num(); }
	const TArray<FFeelSample>& GetSamples() const { return Samples; }

	/**
	 * 计算 From → To 的延迟（毫秒）。
	 * 取「第一条 To」减「最后一条 From」，即最坏情况；找不到事件返回 false。
	 */
	bool ComputeLatencyMs(EFeelEvent From, EFeelEvent To, float& OutLatencyMs) const;

	/** 计算 From → To 的帧差（用于 A3 取消窗口误差） */
	bool ComputeLatencyFrames(EFeelEvent From, EFeelEvent To, int32& OutFrames) const;

	/** 分位数（P 取值 0..1），空数组返回 0 */
	static float Percentile(TArray<float> Values, float P);

	/** 一句话摘要，便于日志 */
	FString ToDebugString() const;

private:
	TArray<FFeelSample> Samples;

	bool FindLast(EFeelEvent Event, FFeelSample& Out) const;
	bool FindFirst(EFeelEvent Event, FFeelSample& Out) const;
};
