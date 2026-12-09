#include "Feel/Data/FeelMoveTiming.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Feel/Anim/FeelAnimNotifies.h"
#include "Feel/Data/FeelTableRows.h"

namespace
{
	int32 ToFrame(float Seconds, float Rate)
	{
		return FMath::RoundToInt(Seconds * Rate);
	}
}

namespace Feel
{
	bool BuildMoveTiming(const UAnimMontage* Montage, int32 FrameRate, FFeelMoveTiming& Out)
	{
		Out = FFeelMoveTiming();
		Out.FrameRate = FMath::Max(1, FrameRate);
		if (!Montage)
		{
			return false;
		}

		const float Rate = static_cast<float>(Out.FrameRate);

		int32 ActiveStart = INDEX_NONE;
		int32 ActiveEndExclusive = INDEX_NONE;
		int32 ComboStart = INDEX_NONE;
		int32 ComboEndExclusive = INDEX_NONE;
		int32 MoveFreeStart = INDEX_NONE;
		int32 RecoveryStart = INDEX_NONE;
		int32 IFrameOpen = INDEX_NONE;
		int32 IFrameClose = INDEX_NONE;
		TArray<FCombatWindow> CancelWindows;

		for (const FAnimNotifyEvent& Event : Montage->Notifies)
		{
			UAnimNotifyState* State = Event.NotifyStateClass.Get();
			if (!State)
			{
				continue;
			}

			const int32 StartFrame = ToFrame(Event.GetTriggerTime(), Rate);
			int32 EndExclusive = ToFrame(Event.GetEndTriggerTime(), Rate);
			if (EndExclusive <= StartFrame)
			{
				EndExclusive = StartFrame + 1;
			}

			if (const UAnimNotifyState_FeelSegment* Segment = Cast<UAnimNotifyState_FeelSegment>(State))
			{
				switch (Segment->Segment)
				{
				case EFeelSegmentKind::Active:
					ActiveStart = (ActiveStart == INDEX_NONE) ? StartFrame : FMath::Min(ActiveStart, StartFrame);
					ActiveEndExclusive = (ActiveEndExclusive == INDEX_NONE) ? EndExclusive : FMath::Max(ActiveEndExclusive, EndExclusive);
					break;
				case EFeelSegmentKind::Combo:
					ComboStart = (ComboStart == INDEX_NONE) ? StartFrame : FMath::Min(ComboStart, StartFrame);
					ComboEndExclusive = (ComboEndExclusive == INDEX_NONE) ? EndExclusive : FMath::Max(ComboEndExclusive, EndExclusive);
					break;
				case EFeelSegmentKind::Recovery:
					RecoveryStart = (RecoveryStart == INDEX_NONE) ? StartFrame : FMath::Min(RecoveryStart, StartFrame);
					break;
				default:
					break;
				}
			}
			else if (const UAnimNotifyState_FeelWindow* Window = Cast<UAnimNotifyState_FeelWindow>(State))
			{
				switch (Window->Kind)
				{
				case EFeelWindowKind::Cancel:
					{
						FCombatWindow W;
						W.OpenFrame = StartFrame;
						W.CloseFrame = EndExclusive - 1;
						CancelWindows.Add(W);
					}
					break;
				case EFeelWindowKind::IFrame:
					IFrameOpen = (IFrameOpen == INDEX_NONE) ? StartFrame : FMath::Min(IFrameOpen, StartFrame);
					IFrameClose = (IFrameClose == INDEX_NONE) ? EndExclusive - 1 : FMath::Max(IFrameClose, EndExclusive - 1);
					break;
				case EFeelWindowKind::MoveFree:
					MoveFreeStart = (MoveFreeStart == INDEX_NONE) ? StartFrame : FMath::Min(MoveFreeStart, StartFrame);
					break;
				default:
					break;
				}
			}
		}

		if (ActiveStart == INDEX_NONE)
		{
			return false;   // 没有判定段：交给表数据兜底
		}

		const int32 TotalFrames = FMath::Max(1, ToFrame(Montage->GetPlayLength(), Rate));
		const int32 Startup = FMath::Clamp(ActiveStart, 0, TotalFrames - 1);
		const int32 Active = FMath::Clamp(ActiveEndExclusive - Startup, 1, TotalFrames - Startup);

		Out.StartupFrames = Startup;
		Out.ActiveFrames = Active;
		Out.RecoveryFrames = FMath::Max(0, TotalFrames - Startup - Active);

		if (ComboStart != INDEX_NONE)
		{
			Out.ComboWindow.OpenFrame = ComboStart;
			Out.ComboWindow.CloseFrame = ComboEndExclusive - 1;
		}
		if (CancelWindows.Num() > 0)
		{
			CancelWindows.Sort([](const FCombatWindow& A, const FCombatWindow& B) { return A.OpenFrame < B.OpenFrame; });
			Out.CancelWindows = CancelWindows;
		}
		if (IFrameOpen != INDEX_NONE)
		{
			Out.IFrameStart = IFrameOpen;
			Out.IFrameEnd = IFrameClose;
		}
		Out.MoveFreeFrame = MoveFreeStart;
		Out.RecoveryStartFrame = RecoveryStart;
		Out.bFromMontage = true;
		return true;
	}

	void MakeTimingFromRow(const FCombatMoveRow& Row, FFeelMoveTiming& Out)
	{
		Out = FFeelMoveTiming();
		Out.FrameRate = FMath::Max(1, Row.FrameRate);
		Out.StartupFrames = Row.StartupFrames;
		Out.ActiveFrames = Row.ActiveFrames;
		Out.RecoveryFrames = Row.RecoveryFrames;
		Out.CancelWindows = Row.CancelWindows;
		Out.IFrameStart = Row.IFrameStart;
		Out.IFrameEnd = Row.IFrameEnd;
		Out.MoveFreeFrame = INDEX_NONE;
		// 没有通知的老招：后摇起点 = 判定结束的下一帧，等价于旧的 AnyAfterActive
		Out.RecoveryStartFrame = Out.StartupFrames + Out.ActiveFrames;
		Out.bFromMontage = false;
	}
}
