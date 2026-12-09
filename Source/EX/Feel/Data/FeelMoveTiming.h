// Feel Lab — 招式时间轴：起手时从蒙太奇通知推导。
#pragma once

#include "CoreMinimal.h"
#include "Feel/FeelTypes.h"

class UAnimMontage;
struct FCombatMoveRow;

/** 一招的运行时时间轴。字段名与表行保持一致，便于替换。 */
struct FFeelMoveTiming
{
	int32 FrameRate = 30;
	int32 StartupFrames = 0;
	int32 ActiveFrames = 0;

	/** 判定结束之后的全部余量（含连击段），与旧的表语义一致：Startup + Active + Recovery = 总帧 */
	int32 RecoveryFrames = 0;

	FCombatWindow ComboWindow;
	TArray<FCombatWindow> CancelWindows;

	int32 IFrameStart = 1;
	int32 IFrameEnd = 0;

	/** 蒙太奇上「可移动」窗口的起点帧；没有则为 INDEX_NONE */
	int32 MoveFreeFrame = INDEX_NONE;

	/** Recovery 段的起始帧；没有该分段则为 INDEX_NONE */
	int32 RecoveryStartFrame = INDEX_NONE;

	/** 是否由通知成功推导出来（false = 退回表里的旧数据） */
	bool bFromMontage = false;

	int32 GetTotalFrames() const { return StartupFrames + ActiveFrames + RecoveryFrames; }
	int32 GetActiveStartFrame() const { return StartupFrames; }
	int32 GetActiveEndFrame() const { return StartupFrames + FMath::Max(1, ActiveFrames) - 1; }

	/** 效果帧：Override >= 0 用它，否则判定结束帧 */
	int32 GetResolvedEffectFrame(int32 Override) const
	{
		const int32 Resolved = (Override >= 0) ? Override : GetActiveEndFrame();
		return FMath::Clamp(Resolved, 0, FMath::Max(0, GetTotalFrames() - 1));
	}

	/**
	 * 移动取消点：Override >= 0 用它；否则以 Recovery 段起点为准（进入后摇第一帧即可打断）；
	 * 没有 Recovery 段时退回「判定结束 + 后摇 × Ratio」。
	 * 返回值语义是"这一帧仍然锁"，所以比可打断帧小 1。
	 */
	int32 GetResolvedMoveCancelFrame(int32 Override, float Ratio) const
	{
		const int32 ActiveEnd = GetActiveEndFrame();
		int32 Resolved = Override;

		if (Resolved < 0)
		{
			if (RecoveryStartFrame != INDEX_NONE)
			{
				Resolved = RecoveryStartFrame - 1;
			}
			else
			{
				const float Clamped = FMath::Clamp(Ratio, 0.f, 1.f);
				Resolved = ActiveEnd + FMath::RoundToInt(FMath::Max(0, RecoveryFrames) * Clamped);
			}
		}

		// Recovery 段被拖进判定段时也不能打断判定
		Resolved = FMath::Max(Resolved, ActiveEnd);
		if (MoveFreeFrame != INDEX_NONE)
		{
			Resolved = FMath::Max(Resolved, MoveFreeFrame);
		}
		return FMath::Clamp(Resolved, 0, FMath::Max(0, GetTotalFrames() - 1));
	}

	/** 顿帧触发帧：Override >= 0 用它，否则前摇起点（与表的旧行为一致） */
	int32 GetResolvedHitstopFrame(int32 Override) const
	{
		const int32 Resolved = (Override >= 0) ? Override : StartupFrames;
		return FMath::Clamp(Resolved, 0, FMath::Max(0, GetTotalFrames() - 1));
	}
};

namespace Feel
{
	/**
	 * 从蒙太奇通知推导时间轴。
	 * 必须有「Active」分段；没有则返回 false（调用方退回表里的旧数据）。
	 * 总帧 = round(蒙太奇时长 × FrameRate)。
	 */
	bool BuildMoveTiming(const UAnimMontage* Montage, int32 FrameRate, FFeelMoveTiming& Out);

	/** 没有通知的老招：直接拷表里的三段与窗口（过渡用） */
	void MakeTimingFromRow(const FCombatMoveRow& Row, FFeelMoveTiming& Out);
}
