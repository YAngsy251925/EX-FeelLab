// Feel Lab — 表行结构
//
// 命名与 Excel 列一一对应（列名 = 字段名），策划改表不需要看代码。
// 派生量（总帧数）不填，避免"三段之和 ≠ 总帧"这类错误。
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"

#include "Feel/FeelTypes.h"
#include "FeelTableRows.generated.h"

class UAnimMontage;
class UCurveFloat;
class UCombatHitSweepData;
class UGameplayEffect;

// ---------------------------------------------------------------------------
// 表索引：行名 = 表名，值 = 具体 DataTable 资产
// ---------------------------------------------------------------------------
USTRUCT(BlueprintType)
struct EX_API FTableIndexRow : public FTableRowBase
{
	GENERATED_BODY()

	/** 实际 DataTable 资产（软引用，路径写错时在加载期暴露） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Table")
	TSoftObjectPtr<UDataTable> Table;

	/** 启动时是否预加载 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Table")
	bool bPreload = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Table")
	FString Comment;
};

// ---------------------------------------------------------------------------
// 招式帧数据：一行一招
// ---------------------------------------------------------------------------
USTRUCT(BlueprintType)
struct EX_API FCombatMoveRow : public FTableRowBase
{
	GENERATED_BODY()

	// --- 标识 ---
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "0.标识")
	FGameplayTag MoveTag;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "0.标识")
	FText DisplayName;

	/**
	 * 触发本招的输入标签，例如 EX.Input.Light。
	 * 空 = 不按输入匹配（旧行为，任何输入都能接）。
	 * 非空 = 只有包含该输入标签的按下才能起手/成为取消候选（方案 §4.7）。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "0.标识")
	FGameplayTagContainer InputTags;

	// --- 时序（总帧数由三段相加派生，不单独填）---
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "1.时序")
	int32 FrameRate = 30;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "1.时序")
	int32 StartupFrames = 8;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "1.时序")
	int32 ActiveFrames = 4;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "1.时序")
	int32 RecoveryFrames = 18;

	// --- 窗口 ---
	/** 取消窗口：这期间按键立即执行 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "2.窗口")
	TArray<FCombatWindow> CancelWindows;

	/** 无敌帧；End < Start 表示没有 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "2.窗口")
	int32 IFrameStart = 1;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "2.窗口")
	int32 IFrameEnd = 0;

	// --- 命中手感 ---
	/**
	 * 顿帧帧数（60Hz 参照，整数帧）——**唯一真值**。
	 * 业界（格斗帧表 / 日式动作）都以帧为单位；毫秒只是显示单位。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "3.手感", meta = (ClampMin = "0", ClampMax = "30"))
	int32 HitstopFrames = 4;

	/**
	 * 受击方顿帧帧数。**0 = 与攻击方相同（对称，业界默认）**。
	 * 只有刻意让受击更"重"（处决 / 破防 / Boss 硬直）时才显式填不同值。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "3.手感", meta = (ClampMin = "0", ClampMax = "30"))
	int32 VictimHitstopFrames = 0;

	/** [弃用] 毫秒写法：仅当 HitstopFrames <= 0 时兜底换算（迁移用）。新数据请填帧。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "3.手感")
	float HitstopMs = 67.f;

	/** 顿帧触发帧；-1 = 判定帧起点 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "3.手感")
	int32 HitstopFrame = -1;

	// --- 表现 ---
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "4.表现")
	TSoftObjectPtr<UAnimMontage> Montage;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "4.表现")
	TSoftObjectPtr<UCurveFloat> WarpCurve;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "4.表现")
	TSoftObjectPtr<UCombatHitSweepData> SweepData;

	// --- 连段关系 ---
	/** 取消窗口内默认接的下一招 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "5.连段")
	FGameplayTag NextMoveTag;

	/** 允许取消到哪些招式（空 = 不限制） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "5.连段")
	FGameplayTagContainer CancelTargets;

	/**
	 * 打断优先级：低优先级招不能打断高优先级招。
	 * 默认 40；建议 轻攻击 40 / 重攻击 60 / 闪避 80 / 受击 100。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "5.连段")
	int32 Priority = 40;

	// --- 移动策略（阶段 A）---
	/**
	 * 招式期间的移动约束。只作用于 Startup / Active；Recovery 自动放开。
	 *
	 * 默认 Locked：攻击期间不接受输入位移（黑神话/魂系）。
	 * 位移要靠动作自带（root motion）；资产还没有时就是原地挥，这是已知中间态。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动")
	EFeelMovePolicy MovePolicy = EFeelMovePolicy::Locked;

	/** 是否允许空中起手。默认否：空中起手会让落脚时机与位移都对不上。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动")
	bool bAllowAirStart = false;

	// --- 资源（气）---
	/**
	 * 本招消耗的气（绝对值）。0 = 不消耗（轻击、闪避这类基础动作永远不耗气）。
	 * 数值直接配在表里：改招式成本不用改代码，也不用去角色组件上找档位表。
	 * 上限规则（保底 ReserveFloor）由 FeelQiComponent 统一把关，不在这里重复。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "7.资源", meta = (ClampMin = "0"))
	float QiCost = 0.f;

	/**
	 * 服务端确认命中目标后的回气量（阶段 G：命中回气，拒绝客户端自报命中）。
	 * 默认 10：轻/重击命中木桩或敌人后自动为攻击方回复气值；设为 0 表示该招不回气。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "7.资源", meta = (ClampMin = "0"))
	float QiGainOnHit = 10.f;

	/** 本招基础伤害（由 UFeelHitboxComponent 消费，取代硬编码常量） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "7.资源", meta = (ClampMin = "0"))
	float Damage = 10.f;

	/** 本招命中格挡目标时扣除的格挡气量（压破防御的威力） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "7.资源", meta = (ClampMin = "0"))
	float GuardQiDamage = 25.f;

	/**
	 * 可选：本招专用的气 GE 资产（手建的 UGameplayEffect 蓝图）。
	 * 填了就**忽略 QiCost**，改用该资产自带的 Modifier 幅度；留空走内置 UGE_QiChange + QiCost。
	 * 用途：这一招要额外的 GrantedTags / Cue / 特殊结算时，把逻辑放进资产而不是代码。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "7.资源")
	TSoftClassPtr<UGameplayEffect> QiEffectOverride;

	/**
	 * [已废弃] 早期 C++ 朝向接管方案残留字段，代码已无引用。
	 * 当前朝向由 CMC 唯一负责，攻击期锁向由蓝图守卫读 IsRotationLocked() 控制。
	 * 保留列以兼容现有 DT_CombatMoves 资产反序列化，后续清表后移除。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动|Deprecated", meta = (ClampMin = "0", ClampMax = "1"))
	float TurnRateScale = 0.4f;

	/**
	 * [已废弃] 同上，代码已无引用。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动|Deprecated", meta = (ClampMin = "1"))
	float TurnDegPerSec = 180.f;

	/**
	 * 闪避取消权限（设计文档 §2）。默认 NotDuringActive：除判定帧外都能取消
	 * （前摇 / 连段 / 后摇都可用闪避打断）。必杀/处决设 None。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动")
	EFeelDodgeCancel DodgeCancel = EFeelDodgeCancel::NotDuringActive;

	/**
	 * 移动取消权限：后摇阶段能否被移动输入直接打断（不必等招式播完）。
	 *
	 * 默认 AnyAfterActive——判定帧一结束就进入"可被移动打断"的候选区。
	 *
	 * 但实际放开点还要过两道门（见 TryMoveCancel）：
	 *   ① 不在连段/取消窗口内（还能接招时移动不许抢）
	 *   ② 缓冲里没有待兑现的攻击意图
	 * 所以有效放开点 = max(本列算出的帧, 最后一个窗口的关闭帧)。想更早跑开，先缩短窗口。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动")
	EFeelMoveCancel MoveCancel = EFeelMoveCancel::AnyAfterActive;

	/** 效果帧（逻辑帧，从 0 起）。-1 = 取 Active 结束帧 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动")
	int32 EffectFrame = -1;

	/**
	 * 移动取消点（逻辑帧，从 0 起）：**这一帧之前**位移与朝向都锁死，之后才允许被移动输入打断。
	 *
	 * -1 = 自动：跟后摇同步——后摇走到 MoveCancelRecoveryRatio 的位置（见 GetResolvedMoveCancelFrame）。
	 * >= 0 = 精确指定帧号，覆盖自动推导。
	 *
	 * 只在 MoveCancel != None 时有意义（默认 None，这一列不参与任何计算）。
	 * 跟后摇同步的好处：改动画 / 改后摇长度时它自动跟着走。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动")
	int32 MoveCancelFrame = -1;

	/**
	 * 自动推导移动取消点时，后摇要走到多少比例。
	 * 0 = 后摇第一帧就能跑（等同判定结束）；0.5 = 后摇过半（默认）；1 = 整段后摇锁死。
	 * 只在 MoveCancelFrame < 0 时生效。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "6.移动", meta = (ClampMin = "0", ClampMax = "1"))
	float MoveCancelRecoveryRatio = 0.5f;


	// --- 派生（USTRUCT 内不能有 UFUNCTION，这些仅供 C++ 使用）---
	int32 GetTotalFrames() const { return StartupFrames + ActiveFrames + RecoveryFrames; }

	/** 攻击方顿帧帧数：帧是唯一真值；只有迁移数据才回退到毫秒 */
	int32 GetResolvedHitstopFrames() const
	{
		return HitstopFrames > 0 ? HitstopFrames : Feel::Hitstop::MsToFrames(HitstopMs);
	}

	/** 受击方顿帧帧数：0 = 与攻击方相同（业界默认对称） */
	int32 GetResolvedVictimHitstopFrames() const
	{
		return VictimHitstopFrames > 0 ? VictimHitstopFrames : GetResolvedHitstopFrames();
	}

	float GetPlayLength() const { return FrameRate > 0 ? static_cast<float>(GetTotalFrames()) / static_cast<float>(FrameRate) : 0.f; }

	int32 GetActiveStartFrame() const { return StartupFrames; }

	/** 效果帧：EffectFrame >= 0 用它，否则用 Active 结束帧（黑神话的「效果帧」语义） */
	int32 GetResolvedEffectFrame() const
	{
		const int32 ActiveEnd = StartupFrames + FMath::Max(1, ActiveFrames) - 1;
		const int32 Resolved = (EffectFrame >= 0) ? EffectFrame : ActiveEnd;
		return FMath::Clamp(Resolved, 0, FMath::Max(0, GetTotalFrames() - 1));
	}

	int32 GetResolvedHitstopFrame() const
	{
		const int32 Resolved = (HitstopFrame >= 0) ? HitstopFrame : StartupFrames;
		return FMath::Clamp(Resolved, 0, FMath::Max(0, GetTotalFrames() - 1));
	}

	/**
	 * 移动取消点：MoveCancelFrame >= 0 用它；否则跟后摇同步——
	 * ActiveEnd + 后摇长度 × MoveCancelRecoveryRatio。
	 * 语义与 EffectFrame 一致：这一帧仍锁，**之后**才可被移动打断。
	 *
	 * 刻意不跟 CancelWindows 挂钩：移动取消管的是「什么时候能走」，连段窗口管的是「什么时候能接下一招」，
	 * 两者是不同的问题。后摇长度变了它自动跟着走，不需要人回来改这一列。
	 */
	int32 GetResolvedMoveCancelFrame() const
	{
		int32 Resolved = MoveCancelFrame;
		if (Resolved < 0)
		{
			const int32 ActiveEnd = StartupFrames + FMath::Max(1, ActiveFrames) - 1;
			const float Ratio = FMath::Clamp(MoveCancelRecoveryRatio, 0.f, 1.f);
			Resolved = ActiveEnd + FMath::RoundToInt(FMath::Max(0, RecoveryFrames) * Ratio);
		}
		return FMath::Clamp(Resolved, 0, FMath::Max(0, GetTotalFrames() - 1));
	}

	/** 逐行校验：编辑器 Validate Data 与 CSV 导入都会调用（实现见 FeelTableRows.cpp） */
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
};
