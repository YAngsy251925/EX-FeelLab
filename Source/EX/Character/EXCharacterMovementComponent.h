// EX 3C Character — 策略栈驱动的自定义角色移动组件（单一写入者）
//
// 解决的核心问题：
//   · 杜绝蓝图与 C++ 战斗层双头抢写 bUseControllerDesiredRotation / bOrientRotationToMovement / MaxWalkSpeed
//   · 彻底将"攻击期禁止跟随相机转向"与动画资产是否勾选 bEnableRootMotion 解耦
//   · 多系统并发下发策略（如攻击锁转向 + 破防硬直 + 闪避）按优先级栈裁决，弹出自动还原，绝不互相覆盖
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EXCharacterMovementComponent.generated.h"

/** 转向策略枚举：全工程转向语义的唯一真值 */
UENUM(BlueprintType)
enum class EEXRotationPolicy : uint8
{
	OrientToMovement	UMETA(DisplayName = "朝移动方向平滑转向"),
	ControllerDesired	UMETA(DisplayName = "朝相机/控制器平滑转向"),
	Locked				UMETA(DisplayName = "完全锁定朝向（跳过 PhysicsRotation）"),
};

/** 一条移动与转向策略 */
USTRUCT(BlueprintType)
struct EX_API FEXMovementPolicy
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EX|Movement")
	EEXRotationPolicy RotationPolicy = EEXRotationPolicy::OrientToMovement;

	/** 转向角速度（度/秒）；地面默认 500，空中可降为 200，严禁 -1 瞬切 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EX|Movement", meta = (ClampMin = "0.0"))
	float RotationRateYaw = 500.f;

	/** 最大移速倍率（0 = 锁位移，0.5 = 缓步，1.0 = 正常） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EX|Movement", meta = (ClampMin = "0.0", ClampMax = "3.0"))
	float MaxSpeedScale = 1.f;

	/** false 时丢弃水平移动输入（在 Physics 阶段前生效，不依赖外部每帧 ConsumeMovementInputVector） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EX|Movement")
	bool bAllowMoveInput = true;
};

/** 策略栈条目 */
USTRUCT()
struct FEXMovementPolicyEntry
{
	GENERATED_BODY()

	FName SourceName = NAME_None;
	int32 Priority = 0;
	uint64 OrderSeq = 0;
	FEXMovementPolicy Policy;
};

/**
 * 3C 终极态移动组件：
 * 战斗、闪避、格挡、硬直只调用 PushMovementPolicy / PopMovementPolicy，
 * 由本组件在单一入口 ResolveActivePolicy 中裁决并直接驱动 PhysicsRotation 与 GetMaxSpeed。
 */
UCLASS(ClassGroup = (EX, Character), meta = (BlueprintSpawnableComponent))
class EX_API UEXCharacterMovementComponent : public UCharacterMovementComponent
{
	GENERATED_BODY()

public:
	UEXCharacterMovementComponent(const FObjectInitializer& ObjectInitializer);

	/**
	 * 压入或更新一条来自 SourceName 的移动策略。
	 * 优先级越高越生效（推荐：GuardBroken=100 > HitReact=90 > Dodge=80 > Attack=60 > Block=40 > Base=0）；
	 * 同优先级以后压入者生效。
	 */
	UFUNCTION(BlueprintCallable, Category = "EX|Movement")
	void PushMovementPolicy(FName SourceName, const FEXMovementPolicy& Policy, int32 Priority = 0);

	/** 移除指定来源的策略，并立即恢复次高优先级策略 */
	UFUNCTION(BlueprintCallable, Category = "EX|Movement")
	bool PopMovementPolicy(FName SourceName);

	/** 是否存在指定来源的活跃策略 */
	UFUNCTION(BlueprintPure, Category = "EX|Movement")
	bool HasMovementPolicy(FName SourceName) const;

	/** 当前裁决生效的策略 */
	UFUNCTION(BlueprintPure, Category = "EX|Movement")
	const FEXMovementPolicy& GetActiveMovementPolicy() const { return ActivePolicy; }

	/** 当前策略是否锁定了朝向 */
	UFUNCTION(BlueprintPure, Category = "EX|Movement")
	bool IsRotationLockedByPolicy() const { return ActivePolicy.RotationPolicy == EEXRotationPolicy::Locked; }

	int32 GetActivePolicyCount() const { return PolicyStack.Num(); }

	/** 无任何压入策略时的基础策略 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "EX|Movement")
	FEXMovementPolicy BasePolicy;

	//~ UCharacterMovementComponent
	virtual void PhysicsRotation(float DeltaTime) override;
	virtual float GetMaxSpeed() const override;
	virtual FVector ScaleInputAcceleration(const FVector& InputAcceleration) const override;
	//~ End of UCharacterMovementComponent

private:
	void ResolveActivePolicy();

	TArray<FEXMovementPolicyEntry> PolicyStack;
	FEXMovementPolicy ActivePolicy;
	uint64 NextOrderSeq = 1;
};
