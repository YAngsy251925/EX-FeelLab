// Feel Lab — 手感探针组件实现
#include "Feel/Core/FeelProbeComponent.h"

#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"

#include "Feel/FeelTypes.h"

UFeelProbeComponent::UFeelProbeComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostPhysics; // 用移动后的最终速度判定
}

void UFeelProbeComponent::BeginPlay()
{
	Super::BeginPlay();
	Trace.Reset();
	Latencies.Reset();
	LastAutoLogTime = FPlatformTime::Seconds();
	UE_LOG(LogFeel, Display, TEXT("[FeelProbe] 已挂载到 %s"), *GetNameSafe(GetOwner()));
}

void UFeelProbeComponent::RecordEvent(EFeelEvent Event)
{
	Trace.Record(Event, static_cast<int32>(GFrameCounter), FPlatformTime::Seconds());
}

void UFeelProbeComponent::CaptureLatency()
{
	float LatencyMs = 0.f;
	if (Trace.ComputeLatencyMs(EFeelEvent::InputPressed, EFeelEvent::LogicStarted, LatencyMs))
	{
		LastLatencyMs = LatencyMs;
		Latencies.Add(LatencyMs);
		while (Latencies.Num() > MaxSamples)
		{
			Latencies.RemoveAt(0, 1, EAllowShrinking::No);
		}
	}
}

void UFeelProbeComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (!Pawn)
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	const int32 Frame = static_cast<int32>(GFrameCounter);

	// ① 输入意图：非零移动输入向量的上升沿
	const float Intent = Pawn->GetLastMovementInputVector().Size();
	if (Intent > IntentThreshold)
	{
		if (!bIntentActive)
		{
			bIntentActive = true;
			Trace.Record(EFeelEvent::InputPressed, Frame, Now);
		}
	}
	else if (Intent <= KINDA_SMALL_NUMBER)
	{
		bIntentActive = false;
	}

	// ② 物理响应：速度越过阈值
	const float Speed = Pawn->GetVelocity().Size2D();
	if (Speed > MoveSpeedThreshold)
	{
		if (!bIsMoving)
		{
			bIsMoving = true;
			Trace.Record(EFeelEvent::LogicStarted, Frame, Now);
			CaptureLatency();
		}
	}
	else if (Speed <= StopSpeedThreshold)
	{
		bIsMoving = false;
	}

	// ③ 周期性汇总，便于不看屏幕也能从日志拿数
	if (Latencies.Num() > 0 && (Now - LastAutoLogTime) >= AutoLogInterval)
	{
		LastAutoLogTime = Now;
		UE_LOG(LogFeel, Display,
			TEXT("[FeelProbe] samples=%d  last=%.2fms  avg=%.2fms  p50=%.2fms  p95=%.2fms"),
			Latencies.Num(), LastLatencyMs,
			[this]() { float S = 0.f; for (float V : Latencies) { S += V; } return Latencies.Num() ? S / Latencies.Num() : 0.f; }(),
			FFeelTrace::Percentile(Latencies, 0.50f),
			FFeelTrace::Percentile(Latencies, 0.95f));
	}
}

void UFeelProbeComponent::DumpSummary() const
{
	if (Latencies.Num() == 0)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelProbe] 还没有采样（需要产生移动输入）"));
		return;
	}

	float Sum = 0.f;
	for (float V : Latencies)
	{
		Sum += V;
	}

	UE_LOG(LogFeel, Display,
		TEXT("[FeelProbe] 共 %d 次采样  avg=%.2fms  p50=%.2fms  p95=%.2fms  max=%.2fms"),
		Latencies.Num(), Sum / Latencies.Num(),
		FFeelTrace::Percentile(Latencies, 0.50f),
		FFeelTrace::Percentile(Latencies, 0.95f),
		FFeelTrace::Percentile(Latencies, 1.0f));
	UE_LOG(LogFeel, Display, TEXT("[FeelProbe] trace: %s"), *Trace.ToDebugString());
}
