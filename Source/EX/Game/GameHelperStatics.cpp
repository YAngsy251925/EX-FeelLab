// Feel Lab — 项目级静态工具实现
#include "Game/GameHelperStatics.h"

#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Feel/Core/FeelCombatComponent.h"

#include "Feel/Data/FeelTableDefine.h"
#include "Feel/Data/FeelTableManager.h"
#include "Feel/Core/FeelCombatComponent.h"
#include "Feel/Core/FeelTuningSubsystem.h"
#include "Feel/Core/FeelRecordSubsystem.h"

UFeelTableManager* UGameHelperStatics::GetTableManager(const UObject* WorldContextObject)
{
	return UFeelTableManager::Get(WorldContextObject);
}

UFeelTuningSubsystem* UGameHelperStatics::GetTuning(const UObject* WorldContextObject)
{
	return UFeelTuningSubsystem::Get(WorldContextObject);
}

UFeelRecordSubsystem* UGameHelperStatics::GetRecorder(const UObject* WorldContextObject)
{
	return UFeelRecordSubsystem::Get(WorldContextObject);
}

UDataTable* UGameHelperStatics::GetTable(const UObject* WorldContextObject, FName TableName)
{
	if (UFeelTableManager* Manager = GetTableManager(WorldContextObject))
	{
		return Manager->GetTable(TableName);
	}
	return nullptr;
}

bool UGameHelperStatics::HasRow(const UObject* WorldContextObject, FName TableName, FName RowName)
{
	if (UDataTable* Table = GetTable(WorldContextObject, TableName))
	{
		return Table->GetRowNames().Contains(RowName);
	}
	return false;
}

const FCombatMoveRow* UGameHelperStatics::GetCombatMove(const UObject* WorldContextObject, FGameplayTag MoveTag)
{
	if (UFeelTableManager* Manager = GetTableManager(WorldContextObject))
	{
		return Manager->FindCombatMove(MoveTag);
	}
	return nullptr;
}

bool UGameHelperStatics::GetCombatMoveRow(const UObject* WorldContextObject, FGameplayTag MoveTag, FCombatMoveRow& OutRow)
{
	if (const FCombatMoveRow* Row = GetCombatMove(WorldContextObject, MoveTag))
	{
		OutRow = *Row;
		return true;
	}
	return false;
}

UFeelCombatComponent* UGameHelperStatics::GetCombatComponent(const AActor* Actor)
{
	return Actor ? Actor->FindComponentByClass<UFeelCombatComponent>() : nullptr;
}

UFeelCombatComponent* UGameHelperStatics::GetPlayerCombatComponent(const UObject* WorldContextObject)
{
	if (!WorldContextObject || !GEngine)
	{
		return nullptr;
	}
	if (const UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull))
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			return GetCombatComponent(PC->GetPawn());
		}
	}
	return nullptr;
}
