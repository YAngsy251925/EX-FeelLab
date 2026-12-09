// Feel Lab — 表行校验
//
// FTableRowBase::IsDataValid 会被 UDataTable::IsDataValid 逐行调用：
//   - 编辑器 Tools → Validate Data / 右键资产 Validate 可见
//   - CSV 导入后也会跑，错误带行号
// 目的：把「人填错」变成「当场报错」，而不是运行时表现成 T-pose / 招式卡死。
#include "Feel/Data/FeelTableRows.h"

#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "FeelTableRows"

EDataValidationResult FCombatMoveRow::IsDataValid(FDataValidationContext& Context) const
{
	bool bHasError = false;

	// ---- 时序 ----
	if (FrameRate <= 0)
	{
		Context.AddError(FText::FromString(TEXT("FrameRate 必须 > 0")));
		bHasError = true;
	}

	if (StartupFrames <= 0)
	{
		Context.AddError(FText::FromString(TEXT("StartupFrames 必须 > 0（至少 1 帧前摇）")));
		bHasError = true;
	}

	if (ActiveFrames <= 0)
	{
		Context.AddError(FText::FromString(TEXT("ActiveFrames 必须 > 0（判定帧不能为空）")));
		bHasError = true;
	}

	if (RecoveryFrames < 0)
	{
		Context.AddError(FText::FromString(TEXT("RecoveryFrames 不能为负")));
		bHasError = true;
	}

	const int32 TotalFrames = GetTotalFrames();
	if (TotalFrames <= 0)
	{
		Context.AddError(FText::FromString(TEXT("总帧数（三段之和）必须 > 0")));
		return EDataValidationResult::Invalid;
	}

	// ---- 窗口 ----
	auto ValidateWindow = [&](const FCombatWindow& Window, const FString& Label, bool bRequired)
	{
		if (!Window.IsOrdered())
		{
			if (bRequired)
			{
				Context.AddError(FText::FromString(FString::Printf(
					TEXT("%s 无效：Open=%d Close=%d（Close 必须 >= Open）"),
					*Label, Window.OpenFrame, Window.CloseFrame)));
				bHasError = true;
			}
			return;
		}

		if (Window.OpenFrame < 0 || Window.CloseFrame >= TotalFrames)
		{
			Context.AddError(FText::FromString(FString::Printf(
				TEXT("%s 越界：[%d, %d] 超出总帧 %d"),
				*Label, Window.OpenFrame, Window.CloseFrame, TotalFrames)));
			bHasError = true;
		}
	};

	for (int32 Index = 0; Index < CancelWindows.Num(); ++Index)
	{
		ValidateWindow(CancelWindows[Index], FString::Printf(TEXT("CancelWindows[%d]"), Index), /*bRequired=*/false);
	}

	// 取消窗口必须落在后摇里（在前摇/判定里开取消没有意义）
	const int32 ActiveEnd = StartupFrames + ActiveFrames;
	for (int32 Index = 0; Index < CancelWindows.Num(); ++Index)
	{
		const FCombatWindow& Window = CancelWindows[Index];
		if (Window.IsOrdered() && Window.OpenFrame < ActiveEnd)
		{
			Context.AddWarning(FText::FromString(FString::Printf(
				TEXT("CancelWindows[%d] 在判定结束前打开（Open=%d < ActiveEnd=%d）：取消通常只发生在后摇"),
				Index, Window.OpenFrame, ActiveEnd)));
		}
	}

	// ---- 无敌帧 ----
	if (IFrameEnd >= IFrameStart && IFrameStart >= 0)
	{
		if (IFrameEnd >= TotalFrames)
		{
			Context.AddError(FText::FromString(FString::Printf(
				TEXT("无敌帧区间 [%d, %d] 超出总帧 %d"), IFrameStart, IFrameEnd, TotalFrames)));
			bHasError = true;
		}
		// 攻击类招式在第 0 帧带无敌，几乎一定是误配（曾经真实发生过）
		if (IFrameStart == 0 && MoveTag.ToString().Contains(TEXT("Attack")))
		{
			Context.AddWarning(FText::FromString(
				TEXT("攻击类招式在帧 0 就带无敌帧：确认是否为误配（无无敌帧应写 Start=1, End=0）")));
		}
	}

	// ---- 顿帧（真值是整数帧；毫秒只在迁移时兜底）----
	if (HitstopFrames < 0 || HitstopFrames > 30)
	{
		Context.AddError(FText::FromString(FString::Printf(
			TEXT("HitstopFrames=%d 超出合理范围 [0, 30]"), HitstopFrames)));
		bHasError = true;
	}
	if (VictimHitstopFrames < 0 || VictimHitstopFrames > 30)
	{
		Context.AddError(FText::FromString(FString::Printf(
			TEXT("VictimHitstopFrames=%d 超出合理范围 [0, 30]（0 = 与攻击方相同）"), VictimHitstopFrames)));
		bHasError = true;
	}
	if (HitstopFrames <= 0)
	{
		if (HitstopMs < 0.f || HitstopMs > 400.f)
		{
			Context.AddError(FText::FromString(FString::Printf(
				TEXT("HitstopMs=%.1f 超出合理范围 [0, 400]"), HitstopMs)));
			bHasError = true;
		}
		else if (!Feel::Hitstop::IsFrameMultiple(HitstopMs))
		{
			Context.AddWarning(FText::FromString(FString::Printf(
				TEXT("HitstopMs=%.1f 不是 60Hz 整数帧（最近 %d 帧 = %.1f ms）：建议直接填 HitstopFrames"),
				HitstopMs, Feel::Hitstop::MsToFrames(HitstopMs), Feel::Hitstop::FramesToMs(Feel::Hitstop::MsToFrames(HitstopMs)))));
		}
	}

	if (HitstopFrame >= TotalFrames)
	{
		Context.AddError(FText::FromString(FString::Printf(
			TEXT("HitstopFrame=%d 超出总帧 %d"), HitstopFrame, TotalFrames)));
		bHasError = true;
	}

	// ---- 表现 ----
	if (Montage.IsNull())
	{
		Context.AddWarning(FText::FromString(TEXT("未绑定 Montage：这一招不会有动画表现")));
	}
	else
	{
		const FString MontagePath = Montage.ToSoftObjectPath().ToString();
		if (!MontagePath.StartsWith(TEXT("/Game/")))
		{
			Context.AddError(FText::FromString(FString::Printf(
				TEXT("Montage 路径不是 /Game/ 开头：%s"), *MontagePath)));
			bHasError = true;
		}
	}

	// ---- 标识 ----
	if (!MoveTag.IsValid())
	{
		Context.AddWarning(FText::FromString(TEXT("MoveTag 未填：运行时将无法按 Tag 查表")));
	}

	return bHasError ? EDataValidationResult::Invalid : EDataValidationResult::Valid;
}

#undef LOCTEXT_NAMESPACE
