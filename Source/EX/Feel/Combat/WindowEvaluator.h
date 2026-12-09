// Feel Lab — 窗口求值（纯函数，无状态）
// 输入 (招式数据, 已过帧数)，输出该帧的窗口位。见 TDD §5.2 第 4 步。
//
// 数据源已从 UCombatMoveDataAsset 迁移到 DataTable 行 FCombatMoveRow，
// 这里保留一个基于字段的通用实现，两种结构都能用。
#pragma once

#include "CoreMinimal.h"
#include "Feel/Data/FeelTableRows.h"
#include "Feel/Data/FeelMoveTiming.h"

namespace Feel
{
namespace WindowEvaluator
{
	/** 通用实现：只看字段，不依赖具体容器类型 */
	inline FCombatWindowState EvaluateFields(
		int32 StartupFrames,
		int32 ActiveFrames,
		int32 RecoveryFrames,
		const FCombatWindow& ComboWindow,
		const TArray<FCombatWindow>& CancelWindows,
		int32 IFrameStart,
		int32 IFrameEnd,
		int32 ElapsedFrames)
	{
		FCombatWindowState State;

		const int32 F = FMath::Max(0, ElapsedFrames);
		const int32 ActiveStart = FMath::Max(0, StartupFrames);
		const int32 ActiveEnd   = ActiveStart + FMath::Max(1, ActiveFrames) - 1;

		State.bStartup  = (F < ActiveStart);
		State.bActive   = (F >= ActiveStart) && (F <= ActiveEnd);
		State.bRecovery = (F > ActiveEnd) && (F <= ActiveEnd + FMath::Max(0, RecoveryFrames));

		State.bIFrame = (IFrameEnd >= IFrameStart) && (F >= IFrameStart) && (F <= IFrameEnd);

		for (int32 WindowIndex = 0; WindowIndex < CancelWindows.Num(); ++WindowIndex)
		{
			const FCombatWindow& Window = CancelWindows[WindowIndex];
			if (Window.IsOrdered() && Window.Contains(F))
			{
				State.bCanCancel = true;
				State.CancelWindowIndex = WindowIndex;
				break;
			}
		}

		State.bComboInputOpen = ComboWindow.IsOrdered()
			&& (ComboWindow.Length() > 1)
			&& ComboWindow.Contains(F);


		return State;
	}

	/** 计算某一帧的窗口状态（运行时时间轴，由蒙太奇通知推导）。 */
	inline FCombatWindowState Evaluate(const FFeelMoveTiming& Timing, int32 ElapsedFrames)
	{
		return EvaluateFields(Timing.StartupFrames, Timing.ActiveFrames, Timing.RecoveryFrames,
			Timing.ComboWindow, Timing.CancelWindows, Timing.IFrameStart, Timing.IFrameEnd, ElapsedFrames);
	}

	/** 计算某一帧的窗口状态（DataTable 行）。仅编辑器工具/校验器用。 */
	inline FCombatWindowState Evaluate(const FCombatMoveRow& Row, int32 ElapsedFrames)
	{
		return EvaluateFields(Row.StartupFrames, Row.ActiveFrames, Row.RecoveryFrames,
			FCombatWindow(), Row.CancelWindows, Row.IFrameStart, Row.IFrameEnd, ElapsedFrames);
	}

	/** 该帧是否处于「可被输入消费」的状态（取消窗口或连段窗口） */
	inline bool IsInputConsumable(const FCombatMoveRow& Row, int32 ElapsedFrames)
	{
		const FCombatWindowState State = Evaluate(Row, ElapsedFrames);
		return State.bCanCancel || State.bComboInputOpen;
	}
}
}
