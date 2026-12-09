// EX 输入层 — 时间轴与描述文本
#include "Input/EXInputTrace.h"

#include "InputAction.h"

uint64 FEXInputTrace::Push(const FEXInputRecord& Record)
{
	const uint64 Seq = NextSeq++;
	FEXInputRecord Copy = Record;
	Copy.Seq = Seq;
	Records[static_cast<int32>(Seq & (Capacity - 1))] = Copy;
	return Seq;
}

const FEXInputRecord* FEXInputTrace::GetAt(uint64 Seq) const
{
	if (Seq == 0 || Seq >= NextSeq)
	{
		return nullptr;
	}

	const FEXInputRecord& Rec = Records[static_cast<int32>(Seq & (Capacity - 1))];
	return (Rec.Seq == Seq) ? &Rec : nullptr;
}

FEXInputRecord* FEXInputTrace::GetMutableAt(uint64 Seq)
{
	return const_cast<FEXInputRecord*>(GetAt(Seq));
}

const FEXInputRecord* FEXInputTrace::Find(uint64 Seq) const
{
	return GetAt(Seq);
}

const FEXInputRecord* FEXInputTrace::GetLastEdgeSince(const FGameplayTag& Tag, ETriggerEvent Phase, uint64 SinceSeq) const
{
	const uint64 Watermark = GetSeqWatermark();
	if (Watermark == 0)
	{
		return nullptr;
	}

	// 只有最近 Capacity 条还活着，扫描范围按此夹紧
	const uint64 OldestAlive = (Watermark > static_cast<uint64>(Capacity)) ? (Watermark - Capacity + 1) : 1;
	const uint64 Start = Watermark;
	const uint64 Stop = FMath::Max(SinceSeq + 1, OldestAlive);

	for (uint64 S = Start; S >= Stop; --S)
	{
		if (const FEXInputRecord* Rec = GetAt(S))
		{
			if (Rec->InputTag == Tag && Rec->Phase == Phase)
			{
				return Rec;
			}
		}

		if (S == 0)
		{
			break;
		}
	}

	return nullptr;
}

bool FEXInputTrace::HasEdgeSince(const FGameplayTag& Tag, ETriggerEvent Phase, uint64 SinceSeq) const
{
	return GetLastEdgeSince(Tag, Phase, SinceSeq) != nullptr;
}

bool FEXInputTrace::IsHeld(const FGameplayTag& Tag) const
{
	const uint64 Watermark = GetSeqWatermark();
	const int32 Scan = FMath::Min(NumAlive(), Capacity);
	if (Watermark == 0 || Scan == 0)
	{
		return false;
	}

	uint64 S = Watermark;
	for (int32 i = 0; i < Scan; ++i)
	{
		if (const FEXInputRecord* Rec = GetAt(S))
		{
			if (Rec->InputTag == Tag)
			{
				return Rec->Phase == ETriggerEvent::Started;
			}
		}

		if (S == 0)
		{
			break;
		}
		--S;
	}

	return false;
}

bool FEXInputTrace::WasPressedWithin(const FGameplayTag& Tag, double WallNow, double Seconds) const
{
	const uint64 Watermark = GetSeqWatermark();
	const int32 Scan = FMath::Min(NumAlive(), Capacity);
	if (Watermark == 0 || Scan == 0)
	{
		return false;
	}

	uint64 S = Watermark;
	for (int32 i = 0; i < Scan; ++i)
	{
		if (const FEXInputRecord* Rec = GetAt(S))
		{
			if (Rec->InputTag == Tag && Rec->Phase == ETriggerEvent::Started)
			{
				return (WallNow - Rec->WallTime) <= Seconds;
			}
		}

		if (S == 0)
		{
			break;
		}
		--S;
	}

	return false;
}

bool FEXInputTrace::SetOutcome(uint64 Seq, EEXInputOutcome Outcome)
{
	FEXInputRecord* Rec = GetMutableAt(Seq);
	if (!Rec)
	{
		return false;
	}

	Rec->Outcome = Outcome;
	return true;
}

void FEXInputTrace::ForEachRecent(int32 Count, TFunctionRef<void(const FEXInputRecord&)> Fn) const
{
	const uint64 Watermark = GetSeqWatermark();
	if (Watermark == 0)
	{
		return;
	}

	int32 Printed = 0;
	uint64 S = Watermark;
	while (S >= 1 && Printed < Count)
	{
		if (const FEXInputRecord* Rec = GetAt(S))
		{
			Fn(*Rec);
			++Printed;
		}

		if (S == 0)
		{
			break;
		}
		--S;
	}
}

int32 FEXInputTrace::NumAlive() const
{
	int32 Count = 0;
	for (int32 Index = 0; Index < Capacity; ++Index)
	{
		if (Records[Index].Seq != 0)
		{
			++Count;
		}
	}
	return Count;
}

void FEXInputTrace::Reset()
{
	for (int32 Index = 0; Index < Capacity; ++Index)
	{
		Records[Index] = FEXInputRecord();
	}
	NextSeq = 1;
}

namespace EXInput
{
	FString DescribePhase(ETriggerEvent Phase)
	{
		switch (Phase)
		{
		case ETriggerEvent::Started:   return TEXT("Started");
		case ETriggerEvent::Triggered: return TEXT("Triggered");
		case ETriggerEvent::Canceled:  return TEXT("Canceled");
		case ETriggerEvent::Completed: return TEXT("Completed");
		default:                       return TEXT("None");
		}
	}

	FString DescribeOutcome(EEXInputOutcome Outcome)
	{
		switch (Outcome)
		{
		case EEXInputOutcome::Executed: return TEXT("已执行");
		case EEXInputOutcome::Buffered: return TEXT("已缓冲");
		case EEXInputOutcome::Expired:  return TEXT("已过期");
		case EEXInputOutcome::Rejected: return TEXT("被拒绝");
		case EEXInputOutcome::Blocked:  return TEXT("被屏蔽");
		default:                        return TEXT("未判定");
		}
	}

	FString DescribeAction(const UInputAction* Action)
	{
		return Action ? Action->GetName() : FString(TEXT("<无>"));
	}
}
