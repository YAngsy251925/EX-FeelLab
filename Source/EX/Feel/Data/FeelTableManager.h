// Feel Lab — 表管理器
//
// 职责：按「表索引表」解析路径 → 加载 → 缓存 → 提供类型安全读取。
// 不做业务计算，不做校验（校验挂在行结构的 IsDataValid 上）。
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"

#include "Feel/Data/FeelTableRows.h"
#include "Feel/Data/FeelTableDefine.h"
#include "FeelTableManager.generated.h"

UCLASS()
class EX_API UFeelTableManager : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UFeelTableManager* Get(const UObject* WorldContext);

	//~ USubsystem
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	//~ End of USubsystem

	/** 按表名取 DataTable（未加载则从索引表解析路径并加载，结果缓存） */
	UDataTable* GetTable(FName TableName);

	/** 类型安全取行；表或行不存在返回 nullptr */
	template <typename TRow>
	const TRow* FindRow(FName TableName, FName RowName)
	{
		static_assert(FeelTable::TIsRow<TRow>::value, "行结构必须继承 FTableRowBase");
		if (UDataTable* Table = GetTable(TableName))
		{
			return Table->FindRow<TRow>(RowName, TEXT("FeelTableManager"), /*bWarnIfRowMissing=*/false);
		}
		return nullptr;
	}

	/** 招式专用：Tag → 行（首次访问建立索引，避免每次线性扫表） */
	const FCombatMoveRow* FindCombatMove(FGameplayTag MoveTag);

	/** 所有招式行名（供调试/导出使用） */
	TArray<FName> GetAllMoveRowNames();

	/** 丢弃缓存重新加载（策划改表后不必重启） */
	void ReloadAll();

	/** 打印已加载的表与行数 */
	void DumpLoadedTables() const;

private:
	/** 表名 → 实际资产 */
	UPROPERTY()
	TMap<FName, TObjectPtr<UDataTable>> LoadedTables;

	/** 表名 → 索引表里登记的软路径（加载失败时用于报错） */
	TMap<FName, FString> IndexedPaths;

	/** 招式 Tag → 行名（懒构建） */
	TMap<FGameplayTag, FName> MoveTagToRow;
	bool bMoveIndexBuilt = false;

	void LoadIndexTable();
};
