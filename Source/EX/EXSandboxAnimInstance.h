// Feel Lab — 玩家角色的动画蓝图父类
//
// 目的：把 GASP 蓝图里的 movementState 提升为 C++ 变量，供战斗/武器组件直接判断"是否在移动"，
// 不再用速度阈值猜测（速度会被推动、移动平台、顶墙等情况骗到）。
//
// 用法：把 SandboxCharacter_CMC_ABP 的 Class Settings → Parent Class 设为本类，
//       删掉蓝图的 movementState 变量，把原来 Set/Get 它的地方全部改指 MovementState。
#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "WeaponEquipComponent.h"
#include "EXSandboxAnimInstance.generated.h"

/**
 * 移动状态。等价于蓝图 UserDefinedEnum /Game/Blueprints/Data/E_MovementState（Idle=0, Moving=1），
 * 在 C++ 里重建为 UENUM，使它可以作为父类字段被蓝图和 C++ 共同使用。
 */
UENUM(BlueprintType)
enum class EEXMovementState : uint8
{
	Idle	UMETA(DisplayName = "Idle（静止）"),
	Moving	UMETA(DisplayName = "Moving（移动中）"),
};

UCLASS(Blueprintable, BlueprintType)
class EX_API UEXSandboxAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	/**
	 * 唯一位移真值：由动画蓝图写入（原来写 movementState 的地方改为写这里）。
	 * 不额外提供第二个可写布尔，避免两个字段各自被写、漏同步后静默不一致。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EX|Anim")
	EEXMovementState MovementState = EEXMovementState::Idle;

	/** 只读便捷函数：C++ 侧统一用它判断，不要去读 MovementState 的原始值 */
	UFUNCTION(BlueprintPure, Category = "EX|Anim")
	bool CheckIsMoving() const { return MovementState == EEXMovementState::Moving; }

	/**
	 * 武器状态镜像（只读消费）。由 UWeaponEquipComponent 在状态变化时写入。
	 *
	 * 存在的原因：PoseSearch 的 Chooser 表里 State 列绑定的是 WeaponEquipComponent
	 * 这个独立上下文（contextIndex=1），但 ABP 的 Evaluate Chooser 节点只传得进
	 * 一个上下文（ABP 自己，contextIndex=0）。拿不到值时 EnumColumn 走
	 * "passthrough 兜底"——不筛任何行，于是空手/持刀两个 idle 库同时参与搜索，
	 * 由姿势相似度决定谁胜出（表现为 idle 忽对忽错）。
	 *
	 * 把状态镜像到 ABP 自身的属性上，Chooser 就能用永远可用的 context 0 判断。
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EX|Anim")
	EWeaponState WeaponState = EWeaponState::Sheathed;

	/** 由武器组件推送；蓝图只读，不要在其中反写 */
	UFUNCTION(BlueprintCallable, Category = "EX|Anim")
	void SetWeaponStateMirror(EWeaponState NewState) { WeaponState = NewState; }

	/** 只读便捷函数：是否持刀（含出招中） */
	UFUNCTION(BlueprintPure, Category = "EX|Anim")
	bool CheckIsWeaponInHand() const
	{
		return WeaponState == EWeaponState::Drawn || WeaponState == EWeaponState::Attacking;
	}
};
