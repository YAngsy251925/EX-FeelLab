// EX 3C Camera — 相机模式基类与权重混合栈
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Camera/EXCameraTypes.h"
#include "EXCameraMode.generated.h"

class AActor;
class UEXCameraComponent;

/**
 * 相机模式基类：每个子类只负责计算自身的 FEXCameraModeView（自由探索、锁定构图、战斗偏置等）。
 * 混合、裁剪与最终输出统一由 FEXCameraModeStack 与 UEXCameraComponent 负责。
 */
UCLASS(Abstract, Blueprintable)
class EX_API UEXCameraMode : public UObject
{
	GENERATED_BODY()

public:
	UEXCameraMode();

	UEXCameraComponent* GetEXCameraComponent() const;
	AActor* GetTargetActor() const;

	const FEXCameraModeView& GetCameraModeView() const { return View; }

	/** 推进本模式视图与混合权重（由 FEXCameraModeStack 每帧调用） */
	void UpdateCameraMode(float DeltaTime);

	float GetBlendTime() const { return BlendTime; }
	float GetBlendWeight() const { return BlendWeight; }
	void SetBlendWeight(float Weight);

	/** 是否跳过混合、直接以 1.0 生效（瞬切场景用） */
	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|Blending")
	float BlendTime = 0.25f;

	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|Blending")
	EEXCameraModeBlendFunction BlendFunction = EEXCameraModeBlendFunction::EaseInOut;

	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|Blending", meta = (ClampMin = "0.1"))
	float BlendExponent = 2.0f;

	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|View", meta = (ClampMin = "5.0", ClampMax = "170.0"))
	float FieldOfView = 80.f;

	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|View", meta = (ClampMin = "-89.9", ClampMax = "89.9"))
	float ViewPitchMin = -70.f;

	UPROPERTY(EditDefaultsOnly, Category = "EX|Camera|View", meta = (ClampMin = "-89.9", ClampMax = "89.9"))
	float ViewPitchMax = 70.f;

protected:
	/** 子类覆写：计算本帧该模式的期望视图 */
	virtual void UpdateView(float DeltaTime);

	/** 计算角色枢轴位置（默认取目标 Actor 眼睛/胶囊基准点） */
	virtual FVector GetPivotLocation() const;

	/** 计算目标基准旋转（默认取 Pawn 控制器朝向） */
	virtual FRotator GetPivotRotation() const;

	void UpdateBlending(float DeltaTime);

	FEXCameraModeView View;
	float BlendAlpha = 1.f;
	float BlendWeight = 1.f;
};

/**
 * 相机模式混合栈（由 UEXCameraComponent 持有，支持 UPROPERTY GC 追踪）。
 * 栈顶（索引 0）是最新推入的目标模式；当某层权重收敛至 1.0 时自动裁剪其下方已被完全遮蔽的旧模式。
 */
UCLASS()
class EX_API UEXCameraModeStack : public UObject
{
	GENERATED_BODY()

public:
	UEXCameraModeStack();

	void ActivateStack();
	void DeactivateStack();
	bool IsStackActivate() const { return bIsActive; }

	/** 将指定相机模式类推到栈顶（已存在实例则复用并移至栈顶，不重复创建 UObject） */
	void PushCameraMode(TSubclassOf<UEXCameraMode> CameraModeClass);

	/** 推进栈内各模式并按自底向上混合出最终视图 */
	bool EvaluateStack(float DeltaTime, FEXCameraModeView& OutCameraModeView);

	int32 GetStackDepth() const { return CameraModeStack.Num(); }
	const UEXCameraMode* GetTopCameraMode() const { return CameraModeStack.Num() > 0 ? CameraModeStack[0].Get() : nullptr; }

protected:
	UEXCameraMode* GetCameraModeInstance(TSubclassOf<UEXCameraMode> CameraModeClass);
	void UpdateStack(float DeltaTime);
	void BlendStack(FEXCameraModeView& OutCameraModeView) const;

	bool bIsActive = true;

	/** 实例化缓存：每种 CameraMode 类只创建一份对象，避免切换模式时反复 GC */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UEXCameraMode>> CameraModeInstances;

	/** 活跃混合栈：索引 0 = 栈顶（当前目标模式），索引 N-1 = 栈底（正在淡出的旧模式） */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UEXCameraMode>> CameraModeStack;
};
