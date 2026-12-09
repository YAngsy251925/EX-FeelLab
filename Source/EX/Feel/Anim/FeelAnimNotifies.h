// Feel Lab — 动画通知：招式分段与规则窗口
//
// 分段用四段表示：Startup / Active / Combo / Recovery。
//   Startup  前摇：按下到判定开始
//   Active   判定：攻击判定存在的帧
//   Combo    连击段：这期间按攻击可以直接接下一招
//   Recovery 后摇：连击段之后到招式结束
//
// 用法：Montage 编辑器 → 左侧「通知」轨道右键 → 添加通知状态 →「招式分段」/「规则窗口」
//      → 拖两端改边界。四段默认平均切分由 Combat.SeedFeelSegments 生成（引擎没有
//      "一次添加就铺四段" 的能力，只能由命令代劳）。
//
// 只有 Active 段是必需的（总帧和前后摇都由它推导）；Combo 段可选。
#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "GameplayTagContainer.h"
#include "FeelAnimNotifies.generated.h"

/** 招式分段。四段首尾相接，覆盖整段动画。 */
UENUM(BlueprintType)
enum class EFeelSegmentKind : uint8
{
	Startup  UMETA(DisplayName = "Startup"),
	Active   UMETA(DisplayName = "Active"),
	Combo    UMETA(DisplayName = "Combo"),
	Recovery UMETA(DisplayName = "Recovery"),
};

/** 叠在分段上的规则窗口。可多段、可重叠。 */
UENUM(BlueprintType)
enum class EFeelWindowKind : uint8
{
	Cancel    UMETA(DisplayName = "取消窗口 Cancel"),
	IFrame    UMETA(DisplayName = "无敌帧 IFrame"),
	TurnAim   UMETA(DisplayName = "可瞄方向 TurnAim"),
	MoveFree  UMETA(DisplayName = "可移动 MoveFree"),
};

/**
 * 招式分段：标出这一段动画属于 Startup / Active / Combo / Recovery。
 * 拖到动画上之后，这一段就是「这一阶段」的真相；改动画就改它，不用回去改表里的整数。
 */
UCLASS(meta = (DisplayName = "招式分段"))
class EX_API UAnimNotifyState_FeelSegment : public UAnimNotifyState
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel")
	EFeelSegmentKind Segment = EFeelSegmentKind::Active;

	virtual FString GetNotifyName_Implementation() const override
	{
		switch (Segment)
		{
		case EFeelSegmentKind::Startup:  return TEXT("Startup");
		case EFeelSegmentKind::Active:   return TEXT("Active");
		case EFeelSegmentKind::Combo:    return TEXT("Combo");
		case EFeelSegmentKind::Recovery: return TEXT("Recovery");
		default:                         return TEXT("Segment");
		}
	}

	virtual FLinearColor GetEditorColor() override
	{
		switch (Segment)
		{
		case EFeelSegmentKind::Startup:  return FLinearColor(0.15f, 0.45f, 0.95f, 1.f);
		case EFeelSegmentKind::Active:   return FLinearColor(0.95f, 0.15f, 0.15f, 1.f);
		case EFeelSegmentKind::Combo:    return FLinearColor(0.95f, 0.80f, 0.15f, 1.f);
		case EFeelSegmentKind::Recovery: return FLinearColor(0.55f, 0.25f, 0.85f, 1.f);
		default:                         return FLinearColor::White;
		}
	}
};

/**
 * 规则窗口：取消 / 无敌 / 可瞄 / 可移动。
 * 与分段分开，是因为它们改动的理由不同：分段是动画的事实，窗口是设计者的许可。
 */
UCLASS(meta = (DisplayName = "规则窗口"))
class EX_API UAnimNotifyState_FeelWindow : public UAnimNotifyState
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel")
	EFeelWindowKind Kind = EFeelWindowKind::Cancel;

	/** Cancel 窗口专用：允许接到哪些招（空 = 不限制）。对应表的 CancelTargets。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel")
	FGameplayTagContainer AllowMoveTags;

	virtual FString GetNotifyName_Implementation() const override
	{
		switch (Kind)
		{
		case EFeelWindowKind::Cancel:   return TEXT("Cancel");
		case EFeelWindowKind::IFrame:   return TEXT("IFrame");
		case EFeelWindowKind::TurnAim:  return TEXT("TurnAim");
		case EFeelWindowKind::MoveFree: return TEXT("MoveFree");
		default:                        return TEXT("Window");
		}
	}

	virtual FLinearColor GetEditorColor() override
	{
		switch (Kind)
		{
		case EFeelWindowKind::Cancel:   return FLinearColor(0.15f, 0.85f, 0.35f, 1.f);
		case EFeelWindowKind::IFrame:   return FLinearColor(0.25f, 0.85f, 0.95f, 1.f);
		case EFeelWindowKind::TurnAim:  return FLinearColor(0.95f, 0.55f, 0.15f, 1.f);
		case EFeelWindowKind::MoveFree: return FLinearColor(0.65f, 0.65f, 0.65f, 1.f);
		default:                        return FLinearColor::White;
		}
	}
};
