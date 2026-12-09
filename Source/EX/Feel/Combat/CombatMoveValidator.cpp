// Feel Lab — 帧数据校验器实现（DataTable 行版）
//
// 与 FCombatMoveRow::IsDataValid 的分工：
//   IsDataValid  → 编辑器内逐行提示（Tools → Validate Data）
//   本文件       → 批次扫描 + 写 json 报告（给 CI / 提交前检查）
#include "Feel/Combat/CombatMoveValidator.h"

#include "Engine/DataTable.h"
#include "Animation/AnimMontage.h"
#include "Feel/Data/FeelMoveTiming.h"

DEFINE_LOG_CATEGORY(LogFeel);

namespace
{
	void AddIssue(TArray<FCombatValidationIssue>& Out, const FString& RowId, ECombatIssueSeverity Severity, const FString& Message)
	{
		FCombatValidationIssue Issue;
		Issue.AssetPath = RowId;
		Issue.Severity = Severity;
		Issue.Message = Message;
		Out.Add(Issue);
	}

	FString EscapeForJson(const FString& In)
	{
		FString Out = In;
		Out.ReplaceInline(TEXT("\\"), TEXT("/"));
		Out.ReplaceInline(TEXT("\""), TEXT("'"));
		Out.ReplaceInline(TEXT("\n"), TEXT(" "));
		Out.ReplaceInline(TEXT("\r"), TEXT(" "));
		Out.ReplaceInline(TEXT("\t"), TEXT(" "));
		return Out;
	}
}

void FCombatMoveValidator::ValidateRow(const FCombatMoveRow& Row, const FString& RowName, TArray<FCombatValidationIssue>& OutIssues)
{
	// 有通知用推导值校验并比对表；没通知退回表数据。
	FCombatMoveRow Effective = Row;
	FFeelMoveTiming Derived;
	bool bDerived = false;

	if (const UAnimMontage* Montage = Row.Montage.LoadSynchronous())
	{
		bDerived = Feel::BuildMoveTiming(Montage, Row.FrameRate, Derived);
	}

	if (bDerived)
	{
		Effective.StartupFrames = Derived.StartupFrames;
		Effective.ActiveFrames = Derived.ActiveFrames;
		Effective.RecoveryFrames = Derived.RecoveryFrames;
		Effective.CancelWindows = Derived.CancelWindows;
		Effective.IFrameStart = Derived.IFrameStart;
		Effective.IFrameEnd = Derived.IFrameEnd;

		// 注意：这里要比的是**原始 Row**（表里的快照），不是 Effective（已被通知值覆盖）
		if (Derived.StartupFrames != Row.StartupFrames
			|| Derived.ActiveFrames != Row.ActiveFrames
			|| Derived.RecoveryFrames != Row.RecoveryFrames)
		{
			AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
				FString::Printf(
					TEXT("表里三段 %d/%d/%d 与蒙太奇通知 %d/%d/%d 不一致：Gameplay 以通知为准，表这一列只是派生快照"),
					Row.StartupFrames, Row.ActiveFrames, Row.RecoveryFrames,
					Derived.StartupFrames, Derived.ActiveFrames, Derived.RecoveryFrames));
		}
	}
	else if (!Row.Montage.IsNull())
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			TEXT("蒙太奇上没有「Active」分段：Gameplay 会退回表里的帧数据，改动画不会生效"));
	}

	const int32 Total = Effective.GetTotalFrames();

	// E1 三段之和必须为正（总帧由派生得出，不再单独填，故只需检查合法性）
	if (Total <= 0)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Error, TEXT("三段之和 <= 0：招式没有时长"));
		return;
	}
	if (Effective.StartupFrames <= 0)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Error, TEXT("StartupFrames <= 0：没有前摇"));
	}
	if (Effective.ActiveFrames <= 0)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Error, TEXT("ActiveFrames <= 0：没有判定帧"));
	}
	if (Effective.RecoveryFrames < 0)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Error, TEXT("RecoveryFrames < 0"));
	}

	// E2 无敌帧区间
	if (Effective.IFrameEnd >= Effective.IFrameStart && Effective.IFrameEnd >= Total)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Error,
			FString::Printf(TEXT("IFrameEnd(%d) 越界（Total=%d）"), Effective.IFrameEnd, Total));
	}

	// E3 取消窗口：有序、不越界、不重叠
	{
		TArray<FCombatWindow> Sorted = Effective.CancelWindows;
		Sorted.Sort([](const FCombatWindow& A, const FCombatWindow& B) { return A.OpenFrame < B.OpenFrame; });

		int32 PrevClose = INDEX_NONE;
		for (const FCombatWindow& Window : Sorted)
		{
			if (!Window.IsOrdered())
			{
				AddIssue(OutIssues, RowName, ECombatIssueSeverity::Error,
					FString::Printf(TEXT("CancelWindow 顺序错误 [%d, %d]"), Window.OpenFrame, Window.CloseFrame));
				continue;
			}
			if (Window.CloseFrame >= Total)
			{
				AddIssue(OutIssues, RowName, ECombatIssueSeverity::Error,
					FString::Printf(TEXT("CancelWindow [%d, %d] 越界（Total=%d）"), Window.OpenFrame, Window.CloseFrame, Total));
			}
			if (PrevClose != INDEX_NONE && Window.OpenFrame <= PrevClose)
			{
				AddIssue(OutIssues, RowName, ECombatIssueSeverity::Error,
					FString::Printf(TEXT("CancelWindow 重叠：前窗结束 %d，本窗开始 %d"), PrevClose, Window.OpenFrame));
			}
			PrevClose = FMath::Max(PrevClose, Window.CloseFrame);
		}
	}

	// W1 前摇过短
	if (Effective.StartupFrames < 4)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			FString::Printf(TEXT("StartupFrames=%d 过短，玩家可能来不及读招"), Effective.StartupFrames));
	}

	// W2 后摇相对前摇过短
	if (Effective.RecoveryFrames * 2 < Effective.StartupFrames)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			FString::Printf(TEXT("RecoveryFrames=%d < StartupFrames/2(%d)，出手几乎无代价"),
				Effective.RecoveryFrames, Effective.StartupFrames / 2));
	}

	// W3 攻击招式却没有连段段（连段窗口现在只来自蒙太奇上的 Combo 分段）
	if (Row.MoveTag.IsValid() && Row.MoveTag.ToString().StartsWith(TEXT("Attack.")))
	{
		if (Derived.ComboWindow.Length() <= 1)
		{
			AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
				TEXT("带 Attack.* 标签但没有有效的 Combo 分段，连段输入无处可去"));
		}
	}

	// W4 帧率非常见值
	if (Row.FrameRate != 30 && Row.FrameRate != 60 && Row.FrameRate != 120)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			FString::Printf(TEXT("FrameRate=%d 非常见值（30/60/120）"), Row.FrameRate));
	}

	// W5 没有绑定 Montage
	if (Row.Montage.IsNull())
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			TEXT("未绑定 Montage：这一招不会有动画表现"));
	}

	// W6 攻击招式在第 0 帧带无敌帧（历史上真实误配过）
	if (Effective.IFrameEnd >= Effective.IFrameStart && Effective.IFrameStart == 0
		&& Row.MoveTag.ToString().Contains(TEXT("Attack")))
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			TEXT("攻击类招式在帧 0 就带无敌帧：确认是否误配（无无敌帧应写 Start=1, End=0）"));
	}

	// W7 顿帧异常（真值是整数帧）
	if (Row.HitstopFrames < 0 || Row.HitstopFrames > 30 || Row.VictimHitstopFrames < 0 || Row.VictimHitstopFrames > 30)
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			FString::Printf(TEXT("顿帧帧数越界：HitstopFrames=%d, VictimHitstopFrames=%d（范围 [0,30]，0=与攻击方相同）"),
				Row.HitstopFrames, Row.VictimHitstopFrames));
	}
	else if (Row.HitstopFrames <= 0 && !Feel::Hitstop::IsFrameMultiple(Row.HitstopMs))
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			FString::Printf(TEXT("HitstopMs=%.1f 不是 60Hz 整数帧（最近 %d 帧）：建议改填 HitstopFrames"),
				Row.HitstopMs, Feel::Hitstop::MsToFrames(Row.HitstopMs)));
	}

	// W9 有取消窗口却没有连段目标：窗口内按键会被静默丢弃（2026-12-03 AutoTest 实测踩到）
	if (Effective.CancelWindows.Num() > 0 && !Row.NextMoveTag.IsValid() && Row.CancelTargets.IsEmpty())
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			TEXT("有取消窗口，但 NextMoveTag / CancelTargets 都为空：取消窗口里按键会被丢弃，连段不可达"));
	}

	// W8 MoveTag 未填
	if (!Row.MoveTag.IsValid())
	{
		AddIssue(OutIssues, RowName, ECombatIssueSeverity::Warning,
			TEXT("MoveTag 未填：运行时无法按 Tag 查表"));
	}
}

int32 FCombatMoveValidator::ValidateTable(const UDataTable* Table, TArray<FCombatValidationIssue>& OutIssues)
{
	if (!Table)
	{
		return 0;
	}

	const TArray<FName> RowNames = Table->GetRowNames();
	for (const FName& RowName : RowNames)
	{
		if (const FCombatMoveRow* Row = Table->FindRow<FCombatMoveRow>(RowName, TEXT("Validator"), false))
		{
			ValidateRow(*Row, RowName.ToString(), OutIssues);
		}
	}
	return RowNames.Num();
}

bool FCombatMoveValidator::HasErrors(const TArray<FCombatValidationIssue>& Issues)
{
	for (const FCombatValidationIssue& Issue : Issues)
	{
		if (Issue.Severity == ECombatIssueSeverity::Error)
		{
			return true;
		}
	}
	return false;
}

FString FCombatMoveValidator::ToJson(const FString& GeneratedAtIso, const TArray<FCombatValidationIssue>& Issues, int32 ScannedRows)
{
	FString Json = TEXT("{\n");
	Json += FString::Printf(TEXT("  \"generatedAt\": \"%s\",\n"), *EscapeForJson(GeneratedAtIso));
	Json += FString::Printf(TEXT("  \"scannedRows\": %d,\n"), ScannedRows);
	Json += TEXT("  \"issues\": [\n");

	for (int32 Index = 0; Index < Issues.Num(); ++Index)
	{
		const FCombatValidationIssue& Issue = Issues[Index];
		const TCHAR* Severity = (Issue.Severity == ECombatIssueSeverity::Error) ? TEXT("error") : TEXT("warning");
		Json += FString::Printf(TEXT("    {\"row\": \"%s\", \"severity\": \"%s\", \"message\": \"%s\"}%s\n"),
			*EscapeForJson(Issue.AssetPath), Severity, *EscapeForJson(Issue.Message),
			(Index + 1 < Issues.Num()) ? TEXT(",") : TEXT(""));
	}

	Json += TEXT("  ]\n}\n");
	return Json;
}
