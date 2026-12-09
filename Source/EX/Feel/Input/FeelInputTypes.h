// Feel Lab — 输入意图（Intent）与待兑现边沿
//
// 设计原则（对齐单机 3A 的输入层）：
//   1) 输入层不产生"布尔"，产生**带时间戳的意图**：谁的键、哪一帧、墙钟几秒、按下时角色想往哪走。
//      —— 没有时间戳就没法做缓冲、没法算延迟、没法在回放里复现。
//   2) 缓冲是**有寿命**的：超过 N 帧的意图必须过期并计数，否则"按了没反应"永远查不出来。
//   3) 意图的生命周期要可审计：Executed / Buffered / Expired / Rejected，每一种都对应一个玩家体感问题。
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

/** 输入边沿。Pressed 才是"要出招"；Released 留给蓄力/长按（当前战斗层不消费）。 */
enum class EFeelInputPhase : uint8
{
	Pressed,
	Released,
};

/**
 * 一个输入意图。
 * 不继承 UObject，不进 GC；生命周期由战斗层的 PendingEdges 管（方案 §4.6）。
 */
struct FFeelInputIntent
{
	/** 逻辑动作名：Light / Heavy / Dodge / LockOn（不用 GameplayTag，避免标签未注册时整条链路失效） */
	FName ActionId;

	/** 可选的语义标签（若项目已注册 Input.* 标签，可用来做数据驱动映射） */
	FGameplayTag ActionTag;

	/** 输入层分配的序号，用于回写结局、守恒核对（方案 §4.6） */
	uint64 Seq = 0;

	EFeelInputPhase Phase = EFeelInputPhase::Pressed;

	/** 事件发生的逻辑帧（GFrameCounter）——A1/A3 的基准 */
	int32 Frame = 0;

	/** 事件发生的墙钟秒（FPlatformTime::Seconds）——不受 TimeDilation 污染 */
	double WallSeconds = 0.0;

	/** Released 时有效：按下持续了多久（秒） */
	float HeldSeconds = 0.f;

	/** 事件发生瞬间角色的移动意图方向（世界空间，来自 CMC 的 LastInputVector） */
	FVector MoveIntent = FVector::ZeroVector;

	bool IsValid() const { return !ActionId.IsNone(); }

	/** 从事件帧到 NowFrame 的年龄（帧） */
	int32 AgeFrames(int32 NowFrame) const { return NowFrame - Frame; }
};

/** 待兑现的输入边沿：到达时记录逻辑帧，兑现点按优先级选优（方案 §4.6） */
struct FFeelPendingEdge
{
	FFeelInputIntent Intent;

	/** 到达时的招式逻辑帧；年龄按 CurrentFrame - MoveFrame 计，与帧率无关 */
	int32 MoveFrame = 0;
};

/** 动作用的名字（集中在一处，避免字符串散落） */
namespace FeelInputAction
{
	inline const TCHAR* Light = TEXT("Light");
	inline const TCHAR* Heavy = TEXT("Heavy");
	inline const TCHAR* Dodge = TEXT("Dodge");
	inline const TCHAR* LockOn = TEXT("LockOn");
}
