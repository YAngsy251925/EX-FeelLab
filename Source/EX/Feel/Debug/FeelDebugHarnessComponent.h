// Feel Lab — 开发期调试与量化采集组件（从 UFeelCombatComponent 剥离）
//
// 职责：承载非玩法核心的开发/验收设施——
//   1. 逐帧手感指标 CSV 采集、A1/A3 统计与落盘导出
//   2. 自动化截图用侧后方调试相机（[FeelLab] DebugCam=1）
//
// 剥离目的：保持 UFeelCombatComponent 专注战斗仲裁，减少上帝类膨胀，
// 并为后续 Shipping 构建按宏裁剪调试开销做好边界。
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "FeelDebugHarnessComponent.generated.h"

class ACameraActor;

/** CSV 逐帧记录（列对应 TDD 附录 B） */
struct EX_API FFeelCsvRow
{
	int32 Frame = 0;
	FString MoveId;
	FString State;
	int32 InputToLogicFrames = INDEX_NONE;
	int32 CancelErrorFrames = INDEX_NONE;
	int32 HitstopFrames = 0;
	float FrameTimeMs = 0.f;
};

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelDebugHarnessComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UFeelDebugHarnessComponent();

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// ---- CSV 量化采集与导出 ----
	FFeelCsvRow& AddCsvRow(int32 Frame, const FString& MoveId, const FString& State, float FrameTimeMs);

	UFUNCTION(BlueprintCallable, Category = "Feel|Debug")
	void ResetCsv();

	UFUNCTION(BlueprintCallable, Category = "Feel|Debug")
	FString DumpCsv(const FString& RunId) const;

	UFUNCTION(BlueprintPure, Category = "Feel|Debug")
	int32 GetCsvRowCount() const { return CsvRows.Num(); }

	// ---- 侧后方调试相机（无头/MCP 自动化截图用）----
	void SpawnDebugCameraIfNeeded();
	void UpdateDebugCamera();
	void DestroyDebugCamera();

private:
	static constexpr int32 MaxCsvRows = 20000;
	TArray<FFeelCsvRow> CsvRows;

	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> DebugCamera = nullptr;
};
