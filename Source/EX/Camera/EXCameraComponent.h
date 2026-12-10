// EX 3C Camera — 统一相机组件（唯一 POV 写入者）
#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraComponent.h"
#include "EXCameraComponent.generated.h"

class UEXCameraMode;
class UEXCameraModeStack;

DECLARE_DELEGATE_RetVal(TSubclassOf<UEXCameraMode>, FEXCameraModeDelegate);

/**
 * 3C 统一相机组件：
 *   · 持有 UEXCameraModeStack，并在 GetCameraView（PostPhysics）中汇总输出唯一 POV
 *   · 业务层（战斗/锁定/过场）只需通过 DetermineCameraModeDelegate 或默认/锁定模式配置切换，
 *     不再直接修改弹簧臂长度或抢写旋转
 */
UCLASS(ClassGroup = (EX, Camera), meta = (BlueprintSpawnableComponent))
class EX_API UEXCameraComponent : public UCameraComponent
{
	GENERATED_BODY()

public:
	UEXCameraComponent(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintPure, Category = "EX|Camera")
	static UEXCameraComponent* FindCameraComponent(const AActor* Actor)
	{
		return Actor ? Actor->FindComponentByClass<UEXCameraComponent>() : nullptr;
	}

	virtual AActor* GetTargetActor() const { return GetOwner(); }

	/** 外部动态决定当前帧期望的栈顶模式（优先级高于内置默认/锁定自动切换） */
	FEXCameraModeDelegate DetermineCameraModeDelegate;

	/** 默认自由探索相机模式 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "EX|Camera")
	TSubclassOf<UEXCameraMode> DefaultCameraMode;

	/** 锁定态自动切换的相机模式（检测到 UFeelFocusComponent::IsLocked() 时自动推入） */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "EX|Camera")
	TSubclassOf<UEXCameraMode> LockOnCameraMode;

	/** 攻击态自动切换的战斗偏置模式（检测到 ASC 持有 State.Combat.Attacking 时自动推入） */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "EX|Camera")
	TSubclassOf<UEXCameraMode> CombatBiasCameraMode;

	UEXCameraModeStack* GetCameraModeStack() const { return CameraModeStack; }

	//~ UCameraComponent
	virtual void GetCameraView(float DeltaTime, FMinimalViewInfo& DesiredView) override;
	//~ End of UCameraComponent

protected:
	virtual void OnRegister() override;

	virtual void UpdateCameraModes();

	UPROPERTY(Transient)
	TObjectPtr<UEXCameraModeStack> CameraModeStack;
};
