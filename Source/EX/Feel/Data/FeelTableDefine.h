// Feel Lab — 表定义集中地
//
// 规则：新增一张表 = 这里加一个常量 + 在 FeelTableRows.h 加一个 Row 结构 +
//      在 DT_TableIndex 加一行（路径）。运行时代码不再出现表名字符串。
#pragma once

#include "CoreMinimal.h"

namespace FeelTable
{
	/** 表索引表本身（引擎启动时按 ini 里的路径加载） */
	inline const FName TableIndex = TEXT("TableIndex");

	/** 招式帧数据（Excel 维护，一行一招） */
	inline const FName CombatMoves = TEXT("CombatMoves");

	/** 输入动作映射（预留） */
	inline const FName InputMappings = TEXT("InputMappings");

	/** 行结构必须继承 FTableRowBase，这里做编译期约束 */
	template <typename TRow>
	struct TIsRow : std::is_base_of<FTableRowBase, TRow> {};
}
