// Feel Lab — 公共类型
// 帧语义与窗口定义，见 Docs/FEEL_LAB_TDD_v1.md §6.1
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "FeelTypes.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogFeel, Log, All);

/** 手感轨迹上的事件类型（A1 延迟层的最小集合） */
UENUM(BlueprintType)
enum class EFeelEvent : uint8
{
	InputPressed  UMETA(DisplayName = "InputPressed"),
	LogicStarted  UMETA(DisplayName = "LogicStarted"),
	HitStopBegin  UMETA(DisplayName = "HitStopBegin"),
	HitStopEnd    UMETA(DisplayName = "HitStopEnd"),
	MoveEnded     UMETA(DisplayName = "MoveEnded"),
};

/** 招式窗口种类（用于状态查询与调试显示） */
UENUM(BlueprintType)
enum class ECombatWindowKind : uint8
{
	None        UMETA(DisplayName = "None"),
	Startup     UMETA(DisplayName = "Startup（前摇）"),
	Active      UMETA(DisplayName = "Active（判定）"),
	Recovery    UMETA(DisplayName = "Recovery（后摇）"),
	IFrame      UMETA(DisplayName = "IFrame（无敌）"),
	CancelOpen  UMETA(DisplayName = "CancelOpen（可取消）"),
	ComboInput  UMETA(DisplayName = "ComboInput（可输入连段）"),
};

/**
 * 战斗状态机（显式枚举，不用 bool 拼）。
 * Idle 之外的四个状态由窗口求值派生；Hitstop 是全局打断，优先级最高。
 * 后续加闪避/受击/死亡时在这里扩，不在代码里加 bool。
 */
UENUM(BlueprintType)
enum class EFeelCombatState : uint8
{
	Idle      UMETA(DisplayName = "Idle"),
	Startup   UMETA(DisplayName = "Startup"),
	Active    UMETA(DisplayName = "Active"),
	Recovery  UMETA(DisplayName = "Recovery"),
	Hitstop   UMETA(DisplayName = "Hitstop"),
};

/**
 * 招式期间的移动策略（阶段 A）。
 *
 * 只作用于 Startup / Active：Recovery 期间一律放开，否则"打完不能走"会比"边打边跑"更难受。
 * 用乘法缩放而不是 SetMovementMode(None)，因为后者会让 GASP 的 Motion Matching 状态机错乱。
 */
UENUM(BlueprintType)
enum class EFeelMovePolicy : uint8
{
	Free   UMETA(DisplayName = "Free（不干预）"),
	// 值 1 曾用于 Restricted（按倍率降速）。已删除：没有任何招式用它，
	// 留着只是一列无人填的表字段。故意空出 1，避免旧 DataTable 里的 2（Locked）错位。
	Locked = 2 UMETA(DisplayName = "Locked（禁止位移）"),
};

/**
 * 打断强度分级。
 *   Weak  位移 / 跳跃这类弱打断：判定帧结束（进入后摇）就放开。
 *   Dodge 闪避这类强打断：除判定帧外都能用（前摇、连段、后摇）。
 *
 * 为什么分级：弱打断不该等整段收招，但也不该在招式已经挥出去时把判定吃掉；
 * 闪避是玩家的保命手段，容忍度要更高，只挡"已经挥出去"这一小段。
 */
UENUM(BlueprintType)
enum class EFeelInterruptKind : uint8
{
	Weak  UMETA(DisplayName = "弱打断（移动/跳跃）"),
	Dodge UMETA(DisplayName = "强打断（闪避）"),
};

/**
 * 闪避取消权限，按招分级（设计文档 §2）。
 *   None            整招不可被闪避取消（必杀、处决）
 *   AfterActive     只有判定帧结束后才能取消
 *   NotDuringActive 除判定帧外都能取消（前摇 / 连段 / 后摇）—— 2026-12-05 定为默认：
 *                   闪避是比位移更强的打断，前摇按空、后摇想翻滚都应当成立，
 *                   只有"招式已经挥出去"这一小段不给取消。
 */
UENUM(BlueprintType)
enum class EFeelDodgeCancel : uint8
{
	None            UMETA(DisplayName = "None（不可取消）"),
	AfterActive     UMETA(DisplayName = "AfterActive（判定帧后可取消）"),
	NotDuringActive UMETA(DisplayName = "NotDuringActive（除判定帧外都可取消）"),
};

/**
 * 移动取消：后摇阶段能否被"移动输入"打断。
 * 与闪避取消是两条独立通道。
 *
 * 默认 None：2026-12-05 对照影之刃零实测——连续按攻击时，不管按住方向键进入攻击，
 * 还是连段中途按方向键，攻击都不会被打断，只有闪避能取消。
 * 之前把它当成"按住方向就接跑"是误读，代价是按住方向永远接不上第二段。
 * 保留这个枚举是给个别招显式开放用（例如希望某招能提前跑开的收招）。
 */
UENUM(BlueprintType)
enum class EFeelMoveCancel : uint8
{
	None           UMETA(DisplayName = "None（不可被移动打断）"),
	AfterEffect    UMETA(DisplayName = "AfterEffect（效果帧后可打断）"),
	AnyAfterActive UMETA(DisplayName = "AnyAfterActive（判定帧结束即可打断）"),
};

/**
 * 顿帧的时间基准（见 Docs/FEEL_LAB_帧数据与窗口模型_v1.md §6.2）。
 *
 * 业界共识：**真值是「整数帧 @60Hz」**——格斗游戏的帧表直接写 4F/6F，日式动作内部是 60Hz 固定步长；
 * 毫秒只是显示/调试单位。因此：
 *   · 数据层存整数帧（FCombatMoveRow::HitstopFrames）
 *   · 需要从毫秒换算时，一律 **四舍五入到最近帧**（ceil 会让所有值系统性变长，floor 变短）
 *   · 换算后若不是整数帧，导入期告警，而不是运行时偷偷改
 */
namespace Feel
{
	namespace Hitstop
	{
		inline constexpr float ReferenceFps = 60.f;
		inline constexpr float MsPerFrame = 1000.f / ReferenceFps;

		inline float FramesToSeconds(int32 Frames) { return Frames * MsPerFrame / 1000.f; }
		inline float FramesToMs(int32 Frames) { return Frames * MsPerFrame; }

		/** 毫秒 → 帧（四舍五入；负数按 0） */
		inline int32 MsToFrames(float Ms)
		{
			return FMath::Max(0, FMath::RoundToInt(Ms / MsPerFrame));
		}

		/** 毫秒值是否落在整数帧上（导入/配表校验用） */
		inline bool IsFrameMultiple(float Ms, float ToleranceMs = 0.5f)
		{
			return FMath::Abs(Ms - FramesToMs(MsToFrames(Ms))) <= ToleranceMs;
		}
	}
}



/**
 * 可取消窗口。
 * 注意：OpenFrame/CloseFrame 皆为闭区间，单位是「帧」，基准为 Asset 的 FrameRate。
 */
USTRUCT(BlueprintType)
struct FCombatWindow
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Window", meta = (ClampMin = "0"))
	int32 OpenFrame = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Window", meta = (ClampMin = "0"))
	int32 CloseFrame = 0;

	/** 允许取消进入的招式类别（空 = 不限制） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Window")
	FGameplayTagContainer AllowMoveTags;

	/** 取消后跳转的 Montage 段落（NAME_None = 保持当前段） */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Window")
	FName TargetSection = NAME_None;

	bool IsOrdered() const { return CloseFrame >= OpenFrame; }
	bool Contains(int32 Frame) const { return Frame >= OpenFrame && Frame <= CloseFrame; }
	int32 Length() const { return IsOrdered() ? (CloseFrame - OpenFrame + 1) : 0; }
};

/** 某一帧上的窗口状态快照 */
USTRUCT(BlueprintType)
struct FCombatWindowState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Window") bool bStartup = false;
	UPROPERTY(BlueprintReadOnly, Category = "Window") bool bActive = false;
	UPROPERTY(BlueprintReadOnly, Category = "Window") bool bRecovery = false;
	UPROPERTY(BlueprintReadOnly, Category = "Window") bool bIFrame = false;
	/** 当前帧落在任一 CancelWindow 内 */
	UPROPERTY(BlueprintReadOnly, Category = "Window") bool bCanCancel = false;
	/** 当前帧落在哪个 CancelWindow（INDEX_NONE = 不在任何窗口）—— A3 需要区分窗口身份 */
	UPROPERTY(BlueprintReadOnly, Category = "Window") int32 CancelWindowIndex = INDEX_NONE;
	/** 当前帧落在 Combo 分段内 */
	UPROPERTY(BlueprintReadOnly, Category = "Window") bool bComboInputOpen = false;
};
