// Feel Lab — 表管理器实现
#include "Feel/Data/FeelTableManager.h"

#include "Engine/DataTable.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

#include "Feel/Data/FeelTableDefine.h"
#include "Feel/FeelTypes.h"

namespace
{
	FString GetIndexTablePathFromIni()
	{
		FString Path;
		GConfig->GetString(TEXT("FeelLab"), TEXT("TableIndex"), Path, GGameIni);
		if (Path.IsEmpty())
		{
			Path = TEXT("/Game/Feel/Data/DT_TableIndex.DT_TableIndex");
		}
		return Path;
	}
}

UFeelTableManager* UFeelTableManager::Get(const UObject* WorldContext)
{
	if (!WorldContext || !GEngine)
	{
		return nullptr;
	}
	if (const UWorld* World = GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull))
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			return GameInstance->GetSubsystem<UFeelTableManager>();
		}
	}
	return nullptr;
}

void UFeelTableManager::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LoadIndexTable();
}

void UFeelTableManager::LoadIndexTable()
{
	const FString IndexPath = GetIndexTablePathFromIni();
	UDataTable* IndexTable = LoadObject<UDataTable>(nullptr, *IndexPath);
	if (!IndexTable)
	{
		UE_LOG(LogFeel, Warning,
			TEXT("[FeelTable] 找不到表索引表：%s（可在 ini [FeelLab] TableIndex 指定）"), *IndexPath);
		return;
	}

	LoadedTables.Add(FeelTable::TableIndex, IndexTable);

	TArray<FName> RowNames = IndexTable->GetRowNames();
	for (const FName& RowName : RowNames)
	{
		const FTableIndexRow* Row = IndexTable->FindRow<FTableIndexRow>(RowName, TEXT("FeelTableManager"), false);
		if (!Row)
		{
			continue;
		}

		IndexedPaths.Add(RowName, Row->Table.ToSoftObjectPath().ToString());

		if (Row->bPreload)
		{
			if (UDataTable* Table = Row->Table.LoadSynchronous())
			{
				LoadedTables.Add(RowName, Table);
				UE_LOG(LogFeel, Display, TEXT("[FeelTable] 预加载 %s（%d 行）"), *RowName.ToString(), Table->GetRowNames().Num());
			}
			else
			{
				UE_LOG(LogFeel, Warning, TEXT("[FeelTable] 预加载失败 %s → %s"),
					*RowName.ToString(), *Row->Table.ToSoftObjectPath().ToString());
			}
		}
	}
}

UDataTable* UFeelTableManager::GetTable(FName TableName)
{
	if (const TObjectPtr<UDataTable>* Found = LoadedTables.Find(TableName))
	{
		return Found->Get();
	}

	// 按索引表登记的路径加载
	if (const FString* Path = IndexedPaths.Find(TableName))
	{
		if (UDataTable* Table = LoadObject<UDataTable>(nullptr, **Path))
		{
			LoadedTables.Add(TableName, Table);
			return Table;
		}
		UE_LOG(LogFeel, Warning, TEXT("[FeelTable] 加载失败 %s → %s"), *TableName.ToString(), **Path);
	}
	else
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelTable] 表未登记在索引表：%s"), *TableName.ToString());
	}
	return nullptr;
}

void UFeelTableManager::ReloadAll()
{
	LoadedTables.Reset();
	IndexedPaths.Reset();
	MoveTagToRow.Reset();
	bMoveIndexBuilt = false;
	LoadIndexTable();
	UE_LOG(LogFeel, Display, TEXT("[FeelTable] 已重载"));
}

void UFeelTableManager::DumpLoadedTables() const
{
	UE_LOG(LogFeel, Display, TEXT("[FeelTable] 已加载 %d 张表："), LoadedTables.Num());
	for (const TPair<FName, TObjectPtr<UDataTable>>& Pair : LoadedTables)
	{
		const int32 RowCount = Pair.Value ? Pair.Value->GetRowNames().Num() : 0;
		UE_LOG(LogFeel, Display, TEXT("[FeelTable]   %-16s %d 行  %s"),
			*Pair.Key.ToString(), RowCount, Pair.Value ? *Pair.Value->GetName() : TEXT("(null)"));
	}
}

const FCombatMoveRow* UFeelTableManager::FindCombatMove(FGameplayTag MoveTag)
{
	if (!MoveTag.IsValid())
	{
		return nullptr;
	}

	UDataTable* Table = GetTable(FeelTable::CombatMoves);
	if (!Table)
	{
		return nullptr;
	}

	// 懒构建 Tag → 行名索引
	if (!bMoveIndexBuilt)
	{
		bMoveIndexBuilt = true;
		MoveTagToRow.Reset();
		for (const FName& RowName : Table->GetRowNames())
		{
			const FCombatMoveRow* Row = Table->FindRow<FCombatMoveRow>(RowName, TEXT("FeelTableManager"), false);
			if (!Row)
			{
				continue;
			}
			// 行名优先，其次用行里的 MoveTag（Excel 里两列都填时以 Tag 为准）
			const FGameplayTag Tag = Row->MoveTag.IsValid() ? Row->MoveTag : FGameplayTag::RequestGameplayTag(RowName, false);
			UE_LOG(LogFeel, Verbose, TEXT("[FeelTable] 索引行 %s：MoveTag=%s（valid=%d）"),
				*RowName.ToString(), *Row->MoveTag.ToString(), Row->MoveTag.IsValid() ? 1 : 0);
			if (Tag.IsValid())
			{
				MoveTagToRow.Add(Tag, RowName);
			}
		}
	}

	const FName* RowName = MoveTagToRow.Find(MoveTag);
	return RowName ? Table->FindRow<FCombatMoveRow>(*RowName, TEXT("FeelTableManager"), false) : nullptr;
}

TArray<FName> UFeelTableManager::GetAllMoveRowNames()
{
	TArray<FName> Out;
	if (UDataTable* Table = GetTable(FeelTable::CombatMoves))
	{
		Out = Table->GetRowNames();
	}
	return Out;
}
