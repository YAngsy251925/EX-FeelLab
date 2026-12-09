// Feel Lab — 帧数据校验器
// 数据源已迁移到 DataTable（DT_CombatMoves），因此校验对象从 UCombatMoveDataAsset 换成 FCombatMoveRow。
// 规则与 FCombatMoveRow::IsDataValid 同源：这里保留批次报告（写 json，给 CI），
// IsDataValid 负责编辑器内逐行提示。
#pragma once

#include "CoreMinimal.h"
#include "Feel/Data/FeelTableRows.h"

UENUM()
enum class ECombatIssueSeverity : uint8
{
	Error,
	Warning,
};

struct FCombatValidationIssue
{
	/** 行标识（表名/行名） */
	FString AssetPath;
	ECombatIssueSeverity Severity = ECombatIssueSeverity::Warning;
	FString Message;
};

class EX_API FCombatMoveValidator
{
public:
	/** 校验一行招式数据；RowName 仅用于报告 */
	static void ValidateRow(const FCombatMoveRow& Row, const FString& RowName, TArray<FCombatValidationIssue>& OutIssues);

	/** 校验整张表；返回扫描的行数 */
	static int32 ValidateTable(const class UDataTable* Table, TArray<FCombatValidationIssue>& OutIssues);

	static bool HasErrors(const TArray<FCombatValidationIssue>& Issues);

	/** 简易 JSON（不引入 Json 模块依赖）。 */
	static FString ToJson(const FString& GeneratedAtIso, const TArray<FCombatValidationIssue>& Issues, int32 ScannedRows);
};
