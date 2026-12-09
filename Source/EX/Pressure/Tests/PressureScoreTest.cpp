// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— 纯数学自动化测试。
//
// 只测 PressureMath.h 里的无 UObject 依赖函数 + FPressureResponse 的插值：
//   Pressure.Math.EMA         劣化指数滑动平均 / 回落
//   Pressure.Math.Tension     T 的边界与合成
//   Pressure.Math.Hysteresis  滞回带不抖动
//   Pressure.Math.RateLimit   变化率限速
//   Pressure.Math.Confidence  置信度与向默认值插值
//   Pressure.Math.Channels    事件->通道映射与加权平均
//
// 运行方式（编辑器）：
//   Window > Test Automation > 过滤 "Pressure.Math" > Start Tests
// 或命令行：
//   UnrealEditor-Cmd.exe EX.uproject -ExecCmds="Automation RunTests Pressure.Math" -unattended -nullrhi

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include "PressureMath.h"
#include "PressureTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PressureTest
{
	/** 统一的浮点断言，避免 TestEqual 的重载歧义 */
	static void CheckNear(FAutomationTestBase& Test, const TCHAR* What, float Actual, float Expected, float Tolerance = 1.0e-3f)
	{
		Test.TestTrue(FString::Printf(TEXT("%s (Actual=%.5f Expected=%.5f)"), What, Actual, Expected),
			FMath::IsNearlyEqual(Actual, Expected, Tolerance));
	}

	/** 三档滞回带，与 UPressureProfile 的默认值一致 */
	static const PressureMath::FHysteresisBand TestBands[3] =
	{
		{ 0.0f, 0.0f },
		{ 0.62f, 0.55f },
		{ 0.88f, 0.80f }
	};
}

// ---------------------------------------------------------------------------
// 1) EMA / 回落
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPressureMathEmaTest,
	"Pressure.Math.EMA",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPressureMathEmaTest::RunTest(const FString& Parameters)
{
	using namespace PressureMath;

	// alpha 在 dt == tau 时应为 1 - 1/e ≈ 0.6321
	PressureTest::CheckNear(*this, TEXT("EmaAlpha(tau, tau)"), EmaAlpha(1.0f, 1.0f), 1.0f - FMath::Exp(-1.0f));

	// 单步：从 0 向 1 走一个 tau，应该到 63.21%
	PressureTest::CheckNear(*this, TEXT("EmaStep 单 tau"), EmaStep(0.0f, 1.0f, 1.0f, 1.0f), 0.6321206f);

	// 连续 5 个 tau 后应该到 1 - e^-5 ≈ 99.33%
	{
		float Value = 0.0f;
		for (int32 Step = 0; Step < 5; ++Step)
		{
			Value = EmaStep(Value, 1.0f, 1.0f, 1.0f);
		}
		PressureTest::CheckNear(*this, TEXT("EmaStep 5 个 tau"), Value, 1.0f - FMath::Exp(-5.0f));
	}

	// 帧率无关：60 步 1/60 秒 与 1 步 1 秒 结果一致
	{
		float BySmallSteps = 0.0f;
		for (int32 Step = 0; Step < 60; ++Step)
		{
			BySmallSteps = EmaStep(BySmallSteps, 1.0f, 1.0f / 60.0f, 1.0f);
		}
		const float BySingleStep = EmaStep(0.0f, 1.0f, 1.0f, 1.0f);
		PressureTest::CheckNear(*this, TEXT("EmaStep 帧率无关"), BySmallSteps, BySingleStep);
	}

	// 零输入回落：一个 tau 后剩 e^-1 ≈ 36.79%
	PressureTest::CheckNear(*this, TEXT("DecayStep 单 tau"), DecayStep(1.0f, 1.0f, 1.0f), FMath::Exp(-1.0f));

	// 3 个 tau 后剩约 5%
	{
		float Value = 1.0f;
		for (int32 Step = 0; Step < 3; ++Step)
		{
			Value = DecayStep(Value, 1.0f, 1.0f);
		}
		PressureTest::CheckNear(*this, TEXT("DecayStep 3 个 tau"), Value, FMath::Exp(-3.0f));
	}

	// 边界：dt = 0 不改变，tau <= 0 直接跳到目标 / 归零
	PressureTest::CheckNear(*this, TEXT("EmaStep dt=0"), EmaStep(0.3f, 1.0f, 0.0f, 2.0f), 0.3f);
	PressureTest::CheckNear(*this, TEXT("EmaStep tau=0"), EmaStep(0.3f, 1.0f, 0.1f, 0.0f), 1.0f);
	PressureTest::CheckNear(*this, TEXT("DecayStep tau=0"), DecayStep(0.3f, 0.1f, 0.0f), 0.0f);

	return true;
}

// ---------------------------------------------------------------------------
// 2) Tension 边界
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPressureMathTensionTest,
	"Pressure.Math.Tension",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPressureMathTensionTest::RunTest(const FString& Parameters)
{
	using namespace PressureMath;

	// 全压制 -> 1；全崩 -> 0；均势 -> 0.5
	PressureTest::CheckNear(*this, TEXT("T(D=1,S=0)"), ComputeTension(1.0f, 0.0f), 1.0f);
	PressureTest::CheckNear(*this, TEXT("T(D=0,S=1)"), ComputeTension(0.0f, 1.0f), 0.0f);
	PressureTest::CheckNear(*this, TEXT("T(0.5,0.5)"), ComputeTension(0.5f, 0.5f), 0.5f);

	// 对称性：T(D,S) + T(S,D) == 1
	PressureTest::CheckNear(*this, TEXT("T 对称性"), ComputeTension(0.8f, 0.3f) + ComputeTension(0.3f, 0.8f), 1.0f);

	// 越界输入必须被夹住（不能把 T 推出 [0,1]）
	PressureTest::CheckNear(*this, TEXT("T 上越界"), ComputeTension(5.0f, -3.0f), 1.0f);
	PressureTest::CheckNear(*this, TEXT("T 下越界"), ComputeTension(-3.0f, 5.0f), 0.0f);

	// 中性输入（D=S=0）说明"没有证据"，T 仍然是 0.5，不偏向任何一侧
	PressureTest::CheckNear(*this, TEXT("T 无证据"), ComputeTension(0.0f, 0.0f), 0.5f);

	return true;
}

// ---------------------------------------------------------------------------
// 3) 滞回不抖动
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPressureMathHysteresisTest,
	"Pressure.Math.Hysteresis",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPressureMathHysteresisTest::RunTest(const FString& Parameters)
{
	using namespace PressureMath;

	const FHysteresisBand* Bands = PressureTest::TestBands;
	constexpr int32 NumBands = 3;

	// 上升：0.61 不够，0.62 才进中档
	TestEqual(TEXT("prev=0, T=0.61 -> 0"), SelectBand(0, 0.61f, Bands, NumBands), 0);
	TestEqual(TEXT("prev=0, T=0.62 -> 1"), SelectBand(0, 0.62f, Bands, NumBands), 1);

	// 保持：已在中档时，掉到 0.60 仍在档内（Exit=0.55）；掉到 0.54 才退出
	TestEqual(TEXT("prev=1, T=0.60 -> 1（保持）"), SelectBand(1, 0.60f, Bands, NumBands), 1);
	TestEqual(TEXT("prev=1, T=0.54 -> 0（退出）"), SelectBand(1, 0.54f, Bands, NumBands), 0);

	// 高档：0.85 仍保持，0.79 掉到中档
	TestEqual(TEXT("prev=2, T=0.85 -> 2（保持）"), SelectBand(2, 0.85f, Bands, NumBands), 2);
	TestEqual(TEXT("prev=2, T=0.79 -> 1"), SelectBand(2, 0.79f, Bands, NumBands), 1);

	// 从高档直落均势，应该落到低档（中档的进入阈值不够）
	TestEqual(TEXT("prev=2, T=0.40 -> 0"), SelectBand(2, 0.40f, Bands, NumBands), 0);

	// 抖动对抗：在 0.56 / 0.66 之间来回 200 次，档位最多只能切换 1 次
	{
		int32 CurrentBand = 0;
		int32 PreviousBand = 0;
		int32 SwitchCount = 0;

		for (int32 Step = 0; Step < 200; ++Step)
		{
			const float Tension = ((Step % 2) == 0) ? 0.56f : 0.66f;
			CurrentBand = SelectBand(CurrentBand, Tension, Bands, NumBands);

			if (CurrentBand != PreviousBand)
			{
				++SwitchCount;
				PreviousBand = CurrentBand;
			}
		}

		TestTrue(FString::Printf(TEXT("抖动带内切换次数 <= 1（实际 %d）"), SwitchCount), SwitchCount <= 1);
		TestEqual(TEXT("抖动带内最终停在中档"), CurrentBand, 1);
	}

	// 边界：空档位表回落到 0，不崩
	TestEqual(TEXT("空档位表 -> 0"), SelectBand(1, 0.9f, nullptr, 0), 0);

	return true;
}

// ---------------------------------------------------------------------------
// 4) 限速
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPressureMathRateLimitTest,
	"Pressure.Math.RateLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPressureMathRateLimitTest::RunTest(const FString& Parameters)
{
	using namespace PressureMath;

	// 单步只能走 MaxDeltaPerSecond * dt
	PressureTest::CheckNear(*this, TEXT("RateLimit 正向单步"), RateLimit(0.5f, 1.0f, 0.2f, 0.1f), 0.52f);
	PressureTest::CheckNear(*this, TEXT("RateLimit 反向单步"), RateLimit(0.5f, 0.0f, 0.2f, 0.1f), 0.48f);

	// 每秒 0.2、步长 0.1s：从 0.5 爬到 1.0 需要 25 步
	{
		float Value = 0.5f;
		int32 StepCount = 0;
		while (Value < 1.0f - 1.0e-4f && StepCount < 1000)
		{
			Value = RateLimit(Value, 1.0f, 0.2f, 0.1f);
			++StepCount;
		}
		TestEqual(TEXT("RateLimit 到顶所需步数"), StepCount, 25);
	}

	// 目标就在步长内：直接到位，不会越过
	PressureTest::CheckNear(*this, TEXT("RateLimit 小差值"), RateLimit(0.99f, 1.0f, 0.2f, 0.1f), 1.0f);

	// MaxDeltaPerSecond <= 0 视为不限速
	PressureTest::CheckNear(*this, TEXT("RateLimit 不限速"), RateLimit(0.0f, 1.0f, 0.0f, 0.016f), 1.0f);

	// dt = 0 不前进（暂停帧不应该改变 T）
	PressureTest::CheckNear(*this, TEXT("RateLimit dt=0"), RateLimit(0.3f, 0.9f, 1.0f, 0.0f), 0.3f);

	// 连续 10 帧 60fps 也不会超过 1.0（限速不会越界）
	{
		float Value = 0.95f;
		for (int32 Step = 0; Step < 10; ++Step)
		{
			Value = RateLimit(Value, 1.0f, 0.35f, 1.0f / 60.0f);
		}
		TestTrue(TEXT("RateLimit 不越界"), Value <= 1.0f + 1.0e-4f);
	}

	return true;
}

// ---------------------------------------------------------------------------
// 5) 置信度 + 向默认值插值
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPressureMathConfidenceTest,
	"Pressure.Math.Confidence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPressureMathConfidenceTest::RunTest(const FString& Parameters)
{
	using namespace PressureMath;

	// 基本曲线
	PressureTest::CheckNear(*this, TEXT("C(N=0)"), ComputeConfidence(0, 12.0f), 0.0f);
	PressureTest::CheckNear(*this, TEXT("C(N=N0)"), ComputeConfidence(12, 12.0f), 1.0f - FMath::Exp(-1.0f));
	PressureTest::CheckNear(*this, TEXT("C(N=4*N0)"), ComputeConfidence(48, 12.0f), 1.0f - FMath::Exp(-4.0f));
	TestTrue(TEXT("C 单调递增"), ComputeConfidence(6, 12.0f) < ComputeConfidence(7, 12.0f));

	// N0 <= 0：有样本即满置信，无样本为 0
	PressureTest::CheckNear(*this, TEXT("C(N0=0, N=5)"), ComputeConfidence(5, 0.0f), 1.0f);
	PressureTest::CheckNear(*this, TEXT("C(N0=0, N=0)"), ComputeConfidence(0, 0.0f), 0.0f);

	// 负样本数按 0 处理
	PressureTest::CheckNear(*this, TEXT("C(N=-10)"), ComputeConfidence(-10, 12.0f), 0.0f);

	// 插值：默认全 1.0，档位缩放 Aggression=1.35
	{
		FPressureResponse Defaults;                      // 全 1.0
		FPressureResponse Scaled;
		Scaled.AggressionMul = 1.35f;

		// C = 1：完全采用档位值
		{
			FPressureResponse Final = Scaled;
			Final.LerpTo(Defaults, 1.0f - 1.0f);
			PressureTest::CheckNear(*this, TEXT("C=1 采用档位值"), Final.AggressionMul, 1.35f);
		}

		// C = 0：完全回到默认值（单位阵）
		{
			FPressureResponse Final = Scaled;
			Final.LerpTo(Defaults, 1.0f - 0.0f);
			PressureTest::CheckNear(*this, TEXT("C=0 回到默认值"), Final.AggressionMul, 1.0f);
		}

		// C = 0.632：1 + 0.632 * 0.35
		{
			const float Confidence = ComputeConfidence(12, 12.0f);
			FPressureResponse Final = Scaled;
			Final.LerpTo(Defaults, 1.0f - Confidence);
			PressureTest::CheckNear(*this, TEXT("C=0.632 插值"), Final.AggressionMul, 1.0f + 0.6321206f * 0.35f);
		}

		// 插值只作用于乘法器，不动调试元数据
		{
			FPressureResponse Final = Scaled;
			Final.BandIndex = 2;
			Final.LerpTo(Defaults, 0.5f);
			TestEqual(TEXT("LerpTo 保留 BandIndex"), Final.BandIndex, 2);
		}
	}

	// MultiplyBy 逐参数相乘
	{
		FPressureResponse A;
		A.AggressionMul = 2.0f;
		A.SpacingMul = 0.5f;

		FPressureResponse B;
		B.AggressionMul = 0.5f;
		B.SpacingMul = 2.0f;

		A.MultiplyBy(B);
		PressureTest::CheckNear(*this, TEXT("MultiplyBy Aggression"), A.AggressionMul, 1.0f);
		PressureTest::CheckNear(*this, TEXT("MultiplyBy Spacing"), A.SpacingMul, 1.0f);
		PressureTest::CheckNear(*this, TEXT("MultiplyBy 未触及参数"), A.ReadRateMul, 1.0f);
	}

	return true;
}

// ---------------------------------------------------------------------------
// 6) 事件 -> 通道映射 + 加权平均
// ---------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPressureMathChannelTest,
	"Pressure.Math.Channels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPressureMathChannelTest::RunTest(const FString& Parameters)
{
	using namespace PressureMath;

	// 命中同时抬两条通道
	{
		FChannelWrite Writes[MaxWritesPerEvent];
		const int32 NumWrites = GetEventWrites(EPressureEventType::PlayerHitLanded, Writes, MaxWritesPerEvent);

		TestEqual(TEXT("PlayerHitLanded 写入条数"), NumWrites, 2);
		TestEqual(TEXT("第一条是命中率"), static_cast<int32>(Writes[0].Channel), static_cast<int32>(EPressureChannel::HitAccuracy));
		TestEqual(TEXT("第二条是连段保持"), static_cast<int32>(Writes[1].Channel), static_cast<int32>(EPressureChannel::ComboPersistence));
		PressureTest::CheckNear(*this, TEXT("命中写入目标"), Writes[0].Target, 1.0f);
	}

	// 挥空是"归零"写入
	{
		FChannelWrite Writes[MaxWritesPerEvent];
		const int32 NumWrites = GetEventWrites(EPressureEventType::PlayerWhiff, Writes, MaxWritesPerEvent);

		TestEqual(TEXT("PlayerWhiff 写入条数"), NumWrites, 1);
		PressureTest::CheckNear(*this, TEXT("挥空目标为 0"), Writes[0].Target, 0.0f);
	}

	// 受击：受击频率↑ + 无伤时长清零
	{
		FChannelWrite Writes[MaxWritesPerEvent];
		const int32 NumWrites = GetEventWrites(EPressureEventType::PlayerHitTaken, Writes, MaxWritesPerEvent);

		TestEqual(TEXT("PlayerHitTaken 写入条数"), NumWrites, 2);
		TestEqual(TEXT("受击第一条"), static_cast<int32>(Writes[0].Channel), static_cast<int32>(EPressureChannel::IncomingHitRate));
		TestEqual(TEXT("受击第二条"), static_cast<int32>(Writes[1].Channel), static_cast<int32>(EPressureChannel::NoDamageUptime));
	}

	// 通道归属：前 6 条 Dominance，后 6 条 Strain
	TestEqual(TEXT("HitAccuracy 属于 Dominance"),
		static_cast<int32>(GetChannelSide(EPressureChannel::HitAccuracy)), static_cast<int32>(EPressureSide::Dominance));
	TestEqual(TEXT("KillEfficiency 属于 Dominance"),
		static_cast<int32>(GetChannelSide(EPressureChannel::KillEfficiency)), static_cast<int32>(EPressureSide::Dominance));
	TestEqual(TEXT("IncomingHitRate 属于 Strain"),
		static_cast<int32>(GetChannelSide(EPressureChannel::IncomingHitRate)), static_cast<int32>(EPressureSide::Strain));
	TestEqual(TEXT("StaminaDepletion 属于 Strain"),
		static_cast<int32>(GetChannelSide(EPressureChannel::StaminaDepletion)), static_cast<int32>(EPressureSide::Strain));

	// 加权平均：权重为 0 的通道必须被忽略
	{
		TArray<FPressureChannel> Channels;
		Channels.SetNum(NumChannels);
		for (int32 Index = 0; Index < NumChannels; ++Index)
		{
			Channels[Index].Channel = static_cast<EPressureChannel>(Index);
			Channels[Index].Side = GetChannelSide(static_cast<EPressureChannel>(Index));
			Channels[Index].Value = 0.0f;
			Channels[Index].Weight = 0.0f;
		}

		// 只启用两条 Dominance 通道：值 1.0(权重 1) 与 0.5(权重 3) -> (1 + 1.5) / 4 = 0.625
		Channels[static_cast<int32>(EPressureChannel::HitAccuracy)].Value = 1.0f;
		Channels[static_cast<int32>(EPressureChannel::HitAccuracy)].Weight = 1.0f;
		Channels[static_cast<int32>(EPressureChannel::KillEfficiency)].Value = 0.5f;
		Channels[static_cast<int32>(EPressureChannel::KillEfficiency)].Weight = 3.0f;

		PressureTest::CheckNear(*this, TEXT("Dominance 加权平均"),
			WeightedMean(Channels.GetData(), Channels.Num(), EPressureSide::Dominance), 0.625f);

		// 没有任何 Strain 权重 -> 0（表示"这一侧没有证据"）
		PressureTest::CheckNear(*this, TEXT("Strain 无权重 -> 0"),
			WeightedMean(Channels.GetData(), Channels.Num(), EPressureSide::Strain), 0.0f);
	}

	// 空数组 / 空指针不崩
	PressureTest::CheckNear(*this, TEXT("WeightedMean 空输入"), WeightedMean(nullptr, 0, EPressureSide::Dominance), 0.0f);

	// 事件名解析（控制台 Pressure.Event 用）
	{
		EPressureEventType Parsed = EPressureEventType::PlayerHitLanded;
		TestTrue(TEXT("解析 PlayerHitTaken"), ParseEventType(TEXT("PlayerHitTaken"), Parsed));
		TestEqual(TEXT("解析结果正确"), static_cast<int32>(Parsed), static_cast<int32>(EPressureEventType::PlayerHitTaken));

		TestTrue(TEXT("解析省略前缀 HitTaken"), ParseEventType(TEXT("HitTaken"), Parsed));
		TestEqual(TEXT("省略前缀解析结果"), static_cast<int32>(Parsed), static_cast<int32>(EPressureEventType::PlayerHitTaken));

		TestFalse(TEXT("未知事件名返回 false"), ParseEventType(TEXT("NotAnEvent"), Parsed));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
