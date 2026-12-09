// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— BehaviorTree 侧同步服务。
//
// 说明：本工程的 Combat 模板用的是 StateTree（ACombatAIController 里是 UStateTreeAIComponent），
// 所以这个 UBTService 是给"BT 驱动的敌人"准备的参考实现：
//   * 若项目里同时挂了 BehaviorTree（BTForge / 自定义 BT 敌人），把本节点加到 BT 的 Service 槽位
//     即可让黑板自动带上 Pressure_* 键，BT 侧无需任何 C++ 改动；
//   * StateTree 敌人不走黑板，直接在 ST task 里调 UPressureResponseComponent::GetResponse()，
//     配方见 Docs/PRESSURE-DIRECTOR.md 第 6 节。
//
// 每 tick 写 9 个乘法器 + Tension / Confidence / Band，Interval 可配（默认 0.2s）。

#pragma once

#include "CoreMinimal.h"
#include "BehaviorTree/BTService.h"
#include "PressureTypes.h"
#include "PressureResponseComponent.h"
#include "BTService_PressureSync.generated.h"

class UBehaviorTreeComponent;
class UBlackboardComponent;
class APawn;

/**
 *  周期性把 Pressure 响应写到黑板 float 键。
 */
UCLASS(meta = (DisplayName = "Pressure Sync"))
class UBTService_PressureSync : public UBTService
{
	GENERATED_BODY()

public:

	UBTService_PressureSync(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:

	// ~begin UBTNode
	virtual void TickNode(UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds) override;
	// ~end UBTNode

public:

	/** 黑板键名映射（默认 Pressure_Aggression 等） */
	UPROPERTY(EditAnywhere, Category = "Pressure")
	FPressureBlackboardKeys BlackboardKeys;

	/** true：优先从 AI 身上的 UPressureResponseComponent 取；false：直接问 Subsystem */
	UPROPERTY(EditAnywhere, Category = "Pressure")
	bool bUseResponseComponent = true;

	/**
	 *  可选：从黑板的 Object 键取出"被观察玩家"。
	 *  留空则自动解析（ResponseComponent -> Subsystem 的主玩家）。
	 */
	UPROPERTY(EditAnywhere, Category = "Pressure")
	FName TrackedPawnBlackboardKey = NAME_None;

	/** 是否写 9 个乘法器 */
	UPROPERTY(EditAnywhere, Category = "Pressure")
	bool bWriteMultipliers = true;

	/** 是否写 Tension / Confidence / Band 三个标量 */
	UPROPERTY(EditAnywhere, Category = "Pressure")
	bool bWriteScalars = true;
};
