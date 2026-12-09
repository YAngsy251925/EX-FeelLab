// Feel Lab — 项目级静态工具
//
// 定位：跨模块、无状态、只做「取」的门面。
//   ✅ 取表、取行、取子系统、取角色组件
//   ❌ 业务计算、缓存、状态机（这些放各自子系统）
//
// 两条调用形态：
//   C++  ：UGameHelperStatics::GetCombatMove(this, MoveTag) → const FCombatMoveRow*
//   蓝图 ：Get Combat Move Row(WorldContext, MoveTag, OutRow) → bool
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GameplayTagContainer.h"

#include "Feel/Data/FeelTableRows.h"
#include "Feel/Data/FeelTableDefine.h"
#include "Feel/Data/FeelTableManager.h"
#include "GameHelperStatics.generated.h"

class UDataTable;
class UFeelTuningSubsystem;
class UFeelCombatComponent;
class UFeelRecordSubsystem;

UCLASS()
class EX_API UGameHelperStatics : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// ---------------------------------------------------------------- 子系统
	UFUNCTION(BlueprintPure, Category = "Game|Helper", meta = (WorldContext = "WorldContextObject"))
	static UFeelTableManager* GetTableManager(const UObject* WorldContextObject);

	UFUNCTION(BlueprintPure, Category = "Game|Helper", meta = (WorldContext = "WorldContextObject"))
	static UFeelTuningSubsystem* GetTuning(const UObject* WorldContextObject);

	UFUNCTION(BlueprintPure, Category = "Game|Helper", meta = (WorldContext = "WorldContextObject"))
	static UFeelRecordSubsystem* GetRecorder(const UObject* WorldContextObject);

	// ---------------------------------------------------------------- 取表 / 取行
	/** 按表名取 DataTable（表名用 FeelTable:: 里的常量） */
	UFUNCTION(BlueprintPure, Category = "Game|Helper|Table", meta = (WorldContext = "WorldContextObject"))
	static UDataTable* GetTable(const UObject* WorldContextObject, FName TableName);

	/** 判断某表某行是否存在 */
	UFUNCTION(BlueprintPure, Category = "Game|Helper|Table", meta = (WorldContext = "WorldContextObject"))
	static bool HasRow(const UObject* WorldContextObject, FName TableName, FName RowName);

	/**
	 * 类型安全取行（仅 C++ 可用：模板无法反射）。
	 * 找不到返回 nullptr；非 Shipping 下打印表名/行名便于定位。
	 */
	template <typename TRow>
	static const TRow* GetRow(const UObject* WorldContextObject, FName TableName, FName RowName)
	{
		static_assert(FeelTable::TIsRow<TRow>::value, "行结构必须继承 FTableRowBase");
		if (UFeelTableManager* Manager = GetTableManager(WorldContextObject))
		{
			if (const TRow* Row = Manager->FindRow<TRow>(TableName, RowName))
			{
				return Row;
			}
		}
#if !UE_BUILD_SHIPPING
		UE_LOG(LogTemp, Warning, TEXT("[GameHelper] 取行失败：表 %s / 行 %s"),
			*TableName.ToString(), *RowName.ToString());
#endif
		return nullptr;
	}

	// ---------------------------------------------------------------- 招式专用
	/** C++ 常用：Tag 直接取招式行 */
	static const FCombatMoveRow* GetCombatMove(const UObject* WorldContextObject, FGameplayTag MoveTag);

	/** 蓝图可用版本（指针无法过蓝图，改为 OutRow + bool） */
	UFUNCTION(BlueprintPure, Category = "Game|Helper|Table", meta = (WorldContext = "WorldContextObject"))
	static bool GetCombatMoveRow(const UObject* WorldContextObject, FGameplayTag MoveTag, FCombatMoveRow& OutRow);

	// ---------------------------------------------------------------- 角色
	UFUNCTION(BlueprintPure, Category = "Game|Helper|Actor", meta = (WorldContext = "WorldContextObject"))
	static UFeelCombatComponent* GetPlayerCombatComponent(const UObject* WorldContextObject);

	/** 任意 Actor 上的战斗组件（无则 nullptr） */
	UFUNCTION(BlueprintPure, Category = "Game|Helper|Actor")
	static UFeelCombatComponent* GetCombatComponent(const AActor* Actor);
};
