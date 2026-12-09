// Feel Lab — 度量层自动化测试
// 运行：Automation RunTests EX.Feel
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Feel/Core/FeelMetrics.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFeelMetricsTest, "EX.Feel.Metrics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FFeelMetricsTest::RunTest(const FString& Parameters)
{
	// 1) 基本延迟：输入 @0s/帧0 → 逻辑 @0.033s/帧2
	{
		FFeelTrace Trace;
		Trace.Record(EFeelEvent::InputPressed, 0, 0.0);
		Trace.Record(EFeelEvent::LogicStarted, 2, 0.033);

		float LatencyMs = 0.f;
		TestTrue(TEXT("应能算出 input->logic 延迟"), Trace.ComputeLatencyMs(EFeelEvent::InputPressed, EFeelEvent::LogicStarted, LatencyMs));
		TestEqual(TEXT("延迟约 33ms"), FMath::RoundToInt(LatencyMs), 33);

		int32 Frames = 0;
		TestTrue(TEXT("应能算出帧差"), Trace.ComputeLatencyFrames(EFeelEvent::InputPressed, EFeelEvent::LogicStarted, Frames));
		TestEqual(TEXT("帧差应为 2"), Frames, 2);
	}

	// 2) 缺事件 → 返回 false，不产生假数据
	{
		FFeelTrace Trace;
		Trace.Record(EFeelEvent::InputPressed, 0, 0.0);
		float LatencyMs = 0.f;
		TestFalse(TEXT("缺少目标事件时应失败"), Trace.ComputeLatencyMs(EFeelEvent::InputPressed, EFeelEvent::LogicStarted, LatencyMs));
	}

	// 3) 多次 From：取最后一次（最坏情况）
	{
		FFeelTrace Trace;
		Trace.Record(EFeelEvent::InputPressed, 0, 0.0);
		Trace.Record(EFeelEvent::InputPressed, 1, 0.016);
		Trace.Record(EFeelEvent::LogicStarted, 2, 0.033);
		float LatencyMs = 0.f;
		TestTrue(TEXT("多次输入也能算"), Trace.ComputeLatencyMs(EFeelEvent::InputPressed, EFeelEvent::LogicStarted, LatencyMs));
		TestEqual(TEXT("取最后一次输入 → 约 17ms"), FMath::RoundToInt(LatencyMs), 17);
	}

	// 4) 分位数
	{
		TArray<float> Values;
		Values.Add(40.f); Values.Add(10.f); Values.Add(30.f); Values.Add(20.f);
		TestEqual(TEXT("P0"), FFeelTrace::Percentile(Values, 0.f), 10.f);
		TestEqual(TEXT("P50"), FFeelTrace::Percentile(Values, 0.5f), 20.f);
		TestEqual(TEXT("P100"), FFeelTrace::Percentile(Values, 1.f), 40.f);

		TArray<float> Empty;
		TestEqual(TEXT("空数组返回 0"), FFeelTrace::Percentile(Empty, 0.95f), 0.f);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
