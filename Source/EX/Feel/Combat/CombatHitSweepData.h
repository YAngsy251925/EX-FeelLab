// Feel Lab — 命中扫掠数据（离线烘焙产物）
// 见 TDD §7.4：沿动画逐帧采样武器 socket，烘焙成胶囊段；运行时查表而非逐帧采样，
// 目的是「帧率无关 + 可复现 + 可导出对标」。
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CombatHitSweepData.generated.h"

/** 一帧上的武器胶囊 */
USTRUCT(BlueprintType)
struct FCombatSweepSegment
{
	GENERATED_BODY()

	/** 相对招式起点的帧号 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sweep", meta = (ClampMin = "0"))
	int32 Frame = 0;

	/** 胶囊起点（角色本地空间） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sweep")
	FVector Start = FVector::ZeroVector;

	/** 胶囊终点（角色本地空间） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sweep")
	FVector End = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sweep", meta = (ClampMin = "0.0"))
	float Radius = 20.f;
};

UCLASS(BlueprintType, meta = (DisplayName = "Combat Hit Sweep"))
class EX_API UCombatHitSweepData : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 烘焙时的采样帧率，用于把 Frame 换算成时间 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sweep", meta = (ClampMin = "24", ClampMax = "240"))
	int32 FrameRate = 60;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sweep")
	TArray<FCombatSweepSegment> Segments;

	UFUNCTION(BlueprintPure, Category = "Sweep")
	int32 GetSegmentCount() const { return Segments.Num(); }
};
