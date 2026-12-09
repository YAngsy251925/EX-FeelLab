// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— 敌人侧消费端。
//
// 挂在 ACombatEnemy / ACombatAIController 上（两者都行，见 ResolveOwnerPawn），职责：
//   1. 定期向 Subsystem 拉当前档位的 FPressureResponse 并缓存；
//   2. 把 9 个乘法器 + 3 个标量写进 AIPerception/BehaviorTree 用的 Blackboard（可选）；
//   3. 给 StateTree / 蓝图 / C++ 提供 GetResponse() 同步读取接口。
//
// 为什么要缓存：AI 每帧可能被多个 task 查询，直接查 Subsystem 是多次查表 + 多次指针解引用；
// 缓存后所有查询都是读一个结构体。

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PressureTypes.h"
#include "PressureResponseComponent.generated.h"

class APawn;
class UBlackboardComponent;
class UPressureDirectorSubsystem;

/**
 *  响应 -> 黑板键的映射。
 *  PressureResponseComponent 与 BTService_PressureSync 共用这套键名，
 *  默认值与 PressureMath::GetParamBlackboardKey 保持一致（Pressure_Aggression ...）。
 */
USTRUCT(BlueprintType)
struct FPressureBlackboardKeys
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName Aggression = FName(TEXT("Pressure_Aggression"));
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName TelegraphRate = FName(TEXT("Pressure_TelegraphRate"));
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName FeintRate = FName(TEXT("Pressure_FeintRate"));
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName ReadRate = FName(TEXT("Pressure_ReadRate"));
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName ComboLength = FName(TEXT("Pressure_ComboLength"));
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName Spacing = FName(TEXT("Pressure_Spacing"));
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName AttackInterval = FName(TEXT("Pressure_AttackInterval"));
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName PunishWindow = FName(TEXT("Pressure_PunishWindow"));
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName MaxAttackers = FName(TEXT("Pressure_MaxAttackers"));

	/** 当前 Tension（0..1） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName Tension = FName(TEXT("Pressure_Tension"));
	/** 当前置信度（0..1） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName Confidence = FName(TEXT("Pressure_Confidence"));
	/** 当前档位下标（float 写入，BT 条件可做 >= 比较） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Keys") FName BandIndex = FName(TEXT("Pressure_Band"));

	/** 按下标取乘法器键名（0=Aggression ... 8=MaxAttackers） */
	FName GetParamKey(int32 ParamIndex) const;

	/** 按下标设置乘法器键名 */
	void SetParamKey(int32 ParamIndex, FName Key);
};

namespace PressureBlackboard
{
	/**
	 *  把响应写进黑板 float 键；键名为 None 的条目会被跳过。
	 *  @return 实际写入的键数
	 */
	int32 WriteResponse(
		UBlackboardComponent* BlackboardComponent,
		const FPressureBlackboardKeys& Keys,
		const FPressureResponse& Response,
		float Tension,
		float Confidence,
		int32 BandIndex);
}

/**
 *  敌人侧压力响应组件。
 */
UCLASS(ClassGroup = (Pressure), meta = (BlueprintSpawnableComponent, DisplayName = "Pressure Response"))
class UPressureResponseComponent : public UActorComponent
{
	GENERATED_BODY()

public:

	UPressureResponseComponent();

	// ~begin UActorComponent
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	// ~end UActorComponent

	/** 当前缓存的响应（默认单位阵 = 不干预） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	FPressureResponse GetResponse() const { return CachedResponse; }

	/** 立即向 Subsystem 拉一次（不等 Tick） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	void RefreshResponse();

	/** 按下标取乘法器（0=Aggression ... 8=MaxAttackers） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	float GetMultiplier(int32 ParamIndex) const { return CachedResponse.GetByIndex(ParamIndex); }

	/** 把缓存写进黑板；黑板为空或键名为 None 时安全跳过 */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	void SyncToBlackboard(UBlackboardComponent* BlackboardComponent);

	/** 解析"被观察的玩家"（缓存结果不做，谓词很便宜） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	APawn* ResolveTrackedPawn() const;

	/** 手动指定被观察玩家（覆盖自动解析） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	void SetTrackedPawn(APawn* InPawn) { TrackedPawnOverride = InPawn; }

	/** 最近一次刷新时的 Tension */
	UFUNCTION(BlueprintPure, Category = "Pressure")
	float GetCachedTension() const { return CachedTension; }

	/** 最近一次刷新时的置信度 */
	UFUNCTION(BlueprintPure, Category = "Pressure")
	float GetCachedConfidence() const { return CachedResponse.Confidence; }

	/** 最近一次刷新时的档位下标 */
	UFUNCTION(BlueprintPure, Category = "Pressure")
	int32 GetCachedBandIndex() const { return CachedResponse.BandIndex; }

protected:

	/** 取子系统 */
	UPressureDirectorSubsystem* GetDirector() const;

	/** Owner 是 Pawn 就是它；是 Controller 就取它的 Pawn */
	APawn* ResolveOwnerPawn() const;

	/** 找 Owner 对应的黑板（Controller 上的组件直接用自己的，Pawn 上的组件去问它的 AIController） */
	UBlackboardComponent* ResolveBlackboard() const;

protected:

	/** 黑板键名映射 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure")
	FPressureBlackboardKeys BlackboardKeys;

	/** 是否自动把自己同步到 Owner 的 Blackboard（BT 敌人用；ST 敌人关掉） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure")
	bool bAutoSyncToBlackboard = false;

	/** 自动同步 / 刷新周期（秒） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.02", ClampMax = "1.0", Units = "s"))
	float SyncInterval = 0.1f;

	/** 是否自动解析被观察玩家（关掉后必须 SetTrackedPawn） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure")
	bool bAutoResolveTrackedPawn = true;

	/** 手动指定的被观察玩家 */
	UPROPERTY(Transient)
	TObjectPtr<APawn> TrackedPawnOverride = nullptr;

	/** 当前响应缓存 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Pressure")
	FPressureResponse CachedResponse;

	/** 当前 Tension 缓存 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Pressure")
	float CachedTension = 0.5f;

	/** 刷新累加器 */
	UPROPERTY(Transient)
	float RefreshAccumulator = 0.0f;
};
