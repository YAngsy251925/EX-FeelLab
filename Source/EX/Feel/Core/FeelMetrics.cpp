// Feel Lab — 度量实现
#include "Feel/Core/FeelMetrics.h"

const FFeelSample& FFeelTrace::Record(EFeelEvent Event, int32 Frame, double Seconds)
{
	return Samples.Emplace_GetRef(Event, Frame, Seconds);
}

bool FFeelTrace::FindFirst(EFeelEvent Event, FFeelSample& Out) const
{
	for (const FFeelSample& Sample : Samples)
	{
		if (Sample.Event == Event)
		{
			Out = Sample;
			return true;
		}
	}
	return false;
}

bool FFeelTrace::FindLast(EFeelEvent Event, FFeelSample& Out) const
{
	for (int32 Index = Samples.Num() - 1; Index >= 0; --Index)
	{
		if (Samples[Index].Event == Event)
		{
			Out = Samples[Index];
			return true;
		}
	}
	return false;
}

bool FFeelTrace::ComputeLatencyMs(EFeelEvent From, EFeelEvent To, float& OutLatencyMs) const
{
	// 配对规则：取「最后一次 From」之后「第一次 To」，避免多次按键时张冠李戴
	int32 FromIndex = INDEX_NONE;
	for (int32 Index = Samples.Num() - 1; Index >= 0; --Index)
	{
		if (Samples[Index].Event == From)
		{
			FromIndex = Index;
			break;
		}
	}
	if (FromIndex == INDEX_NONE)
	{
		return false;
	}

	for (int32 Index = FromIndex + 1; Index < Samples.Num(); ++Index)
	{
		if (Samples[Index].Event == To)
		{
			OutLatencyMs = static_cast<float>((Samples[Index].Seconds - Samples[FromIndex].Seconds) * 1000.0);
			return true;
		}
	}
	return false;
}

bool FFeelTrace::ComputeLatencyFrames(EFeelEvent From, EFeelEvent To, int32& OutFrames) const
{
	int32 FromIndex = INDEX_NONE;
	for (int32 Index = Samples.Num() - 1; Index >= 0; --Index)
	{
		if (Samples[Index].Event == From)
		{
			FromIndex = Index;
			break;
		}
	}
	if (FromIndex == INDEX_NONE)
	{
		return false;
	}

	for (int32 Index = FromIndex + 1; Index < Samples.Num(); ++Index)
	{
		if (Samples[Index].Event == To)
		{
			OutFrames = Samples[Index].Frame - Samples[FromIndex].Frame;
			return true;
		}
	}
	return false;
}

float FFeelTrace::Percentile(TArray<float> Values, float P)
{
	if (Values.Num() == 0)
	{
		return 0.f;
	}
	Values.Sort();
	const float Clamped = FMath::Clamp(P, 0.f, 1.f);
	const int32 Index = FMath::Clamp(FMath::FloorToInt(Clamped * (Values.Num() - 1)), 0, Values.Num() - 1);
	return Values[Index];
}

FString FFeelTrace::ToDebugString() const
{
	float Latency = 0.f;
	const bool bHasLatency = ComputeLatencyMs(EFeelEvent::InputPressed, EFeelEvent::LogicStarted, Latency);
	return FString::Printf(TEXT("FeelTrace{samples=%d, input->logic=%.2fms(%s)}"),
		Samples.Num(), Latency, bHasLatency ? TEXT("ok") : TEXT("n/a"));
}
