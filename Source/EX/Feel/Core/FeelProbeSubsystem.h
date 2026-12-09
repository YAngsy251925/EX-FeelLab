// Feel Lab — 探针与战斗组件挂载
// 在 Pawn 生成的那一刻挂上（世界生成回调），不轮询、不依赖蓝图配置。
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "FeelProbeSubsystem.generated.h"

UCLASS()
class EX_API UFeelProbeSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ UWorldSubsystem
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End of UWorldSubsystem

	virtual void Deinitialize() override;

private:
	/** 挂探针与战斗组件（已有则跳过） */
	void AttachToPawn(APawn* Pawn);

	/** Pawn 生成时立刻挂，不再轮询 */
	void OnActorSpawned(AActor* Actor);

	FDelegateHandle SpawnedHandle;
};
