// EX 输入层 — 公共类型
//
// 输入层只提供"事实"：谁按了什么、哪一帧、按住多久、最后是什么结局。
// 它不判断"这一下该不该出招"——那是战斗层（UFeelCombatComponent）的事。
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "InputActionValue.h"
#include "InputTriggers.h"
#include "EXInputTypes.generated.h"

/** 输入层日志（方案 §4.9：前缀 [EXInput]） */
DECLARE_LOG_CATEGORY_EXTERN(LogEXInput, Log, All);

class UInputAction;

/** 一次按下的结局。守恒式：按下数 = 已执行 + 被拒绝 + 已过期 + 仍缓冲 */
UENUM(BlueprintType)
enum class EEXInputOutcome : uint8
{
	None      UMETA(DisplayName = "未判定"),
	Executed  UMETA(DisplayName = "已执行"),
	Buffered  UMETA(DisplayName = "已缓冲"),
	Expired   UMETA(DisplayName = "已过期"),
	Rejected  UMETA(DisplayName = "被拒绝"),
	Blocked   UMETA(DisplayName = "被屏蔽"),
};

/** 时间轴里的一条记录。边沿：Started / Canceled / Completed。 */
struct FEXInputRecord
{
	/** 写入时分配，从 1 起；不存在回绕 */
	uint64 Seq = 0;

	/** 未配置映射时为空标签 */
	FGameplayTag InputTag;

	TWeakObjectPtr<const UInputAction> Action;

	ETriggerEvent Phase = ETriggerEvent::None;

	FInputActionValue Value;

	/** Completed、Canceled 时有效（FInputActionInstance::GetElapsedTime） */
	float HeldSeconds = 0.f;

	/** FPlatformTime::Seconds()，不受 TimeDilation 污染 */
	double WallTime = 0.0;

	/** GFrameCounter */
	uint64 Frame = 0;

	/** 本次按下的 Started 记录的 Seq */
	uint64 PressSeq = 0;

	EEXInputOutcome Outcome = EEXInputOutcome::None;

	bool IsValid() const { return Seq != 0; }
};

/** 分发给战斗层的事件（同帧同步） */
struct FEXInputEvent
{
	FGameplayTag InputTag;
	TWeakObjectPtr<const UInputAction> Action;
	ETriggerEvent Phase = ETriggerEvent::None;
	FInputActionValue Value;
	float HeldSeconds = 0.f;

	/** 世界空间，取自 CharacterMovement->GetLastInputVector() */
	FVector MoveIntent = FVector::ZeroVector;

	double WallTime = 0.0;
	int32 Frame = 0;
	uint64 Seq = 0;
};

/** 输入模式句柄（引用计数）。成对使用，不要用 Id 直接比较标签。 */
struct FEXInputModeHandle
{
	uint64 Id = 0;
	FGameplayTag ModeTag;
	bool IsValid() const { return Id != 0; }
};

/** 屏蔽句柄（引用计数）。 */
struct FEXInputBlockHandle
{
	uint64 Id = 0;
	FName Reason;
	bool IsValid() const { return Id != 0; }
};

/** Pawn 级监听者：子系统在自己的调用栈里同步回调 */
using FEXInputListener = TFunction<void(const FEXInputEvent&)>;

namespace EXInput
{
	/** "Started" / "Triggered" / ... */
	EX_API FString DescribePhase(ETriggerEvent Phase);
	/** "已缓冲" / ... */
	EX_API FString DescribeOutcome(EEXInputOutcome Outcome);
	/** 优先打印 IA 资产名，空对象给 <无> */
	EX_API FString DescribeAction(const UInputAction* Action);
}
