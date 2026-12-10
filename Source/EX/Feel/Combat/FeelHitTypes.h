// Feel Lab — 伤害盒 / 受击盒 / 三段式伤害管道统一数据结构
//
// 玩家角色（AEXSandboxCharacter）与敌方战斗体（AFeelEnemyCharacter / AFeelTrainingDummy）
// 共享完全一致的阵营过滤、扫掠规格、部位受击盒表、三段式伤害上下文与回报协议。
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "FeelHitTypes.generated.h"

class UCombatHitSweepData;

/** 战斗阵营枚举：用于伤害盒敌我过滤（Neutral 可被任意阵营命中，同阵营免伤） */
UENUM(BlueprintType)
enum class EFeelCombatTeam : uint8
{
	Neutral		UMETA(DisplayName = "中立（训练靶/可破坏物）"),
	Player		UMETA(DisplayName = "玩家阵营"),
	Enemy		UMETA(DisplayName = "敌方阵营"),
};

/** 阶段 G：受击裁决结果（区分正常命中、无敌规避、格挡、同帧破防与 120ms 精防弹反） */
UENUM(BlueprintType)
enum class EFeelHitOutcome : uint8
{
	Ignored		UMETA(DisplayName = "已忽略（死亡、无敌或拦截）"),
	Hit			UMETA(DisplayName = "正常命中"),
	Blocked		UMETA(DisplayName = "格挡成功"),
	GuardBroken	UMETA(DisplayName = "格挡气空破防"),
	Parried		UMETA(DisplayName = "精防弹反成功"),
};

/** 相对受击者的受击来向（供 HitReact 方向性受击动画状态机消费） */
UENUM(BlueprintType)
enum class EFeelHitDirection : uint8
{
	Front		UMETA(DisplayName = "正面受击"),
	Back		UMETA(DisplayName = "背后受击"),
	Left		UMETA(DisplayName = "左侧受击"),
	Right		UMETA(DisplayName = "右侧受击"),
};

/** 攻击受击强度档位（供受击硬直、镜头震动与音效路由） */
UENUM(BlueprintType)
enum class EFeelHitStrength : uint8
{
	Light		UMETA(DisplayName = "轻击"),
	Heavy		UMETA(DisplayName = "重击"),
	GuardBreak	UMETA(DisplayName = "破防重创"),
	Parry		UMETA(DisplayName = "弹反震退"),
};

/**
 * 身体部位受击盒配置（基元 + 部位映射，而非逐三角面网格）：
 * 未配置时默认退回整身胶囊 1.0 倍率；配置后按命中骨骼名或碰撞组件名自动乘算部位倍率。
 */
USTRUCT(BlueprintType)
struct EX_API FFeelHurtboxPart
{
	GENERATED_BODY()

	/** 部位语义标签（如 Hurtbox.Part.Head / Hurtbox.Part.WeakPoint） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hurtbox")
	FGameplayTag PartTag;

	/** 匹配的骨骼名（命中 SkeletalMesh 物理资产时生效，优先于 ComponentName） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hurtbox")
	FName BoneName = NAME_None;

	/** 匹配的碰撞组件名（命中独立 PrimitiveComponent 受击盒时生效） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hurtbox")
	FName ComponentName = NAME_None;

	/** 部位伤害倍率（例如弱点/头部 1.5，四肢 0.8，重甲 0.5） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hurtbox", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float DamageMultiplier = 1.0f;

	/** 部位削气倍率 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hurtbox", meta = (ClampMin = "0.0", ClampMax = "10.0"))
	float GuardQiMultiplier = 1.0f;
};

/**
 * 三段式伤害结算上下文（Precalculation → Pretake → Taken）：
 *   1) Precalculation：计算相对受击方向、部位倍率与攻防加成钩子；
 *   2) Pretake：无敌帧、霸体护盾拦截、120ms 精防弹反、格挡耗气与同帧破防；
 *   3) Taken：真实 GAS GE 扣血、受击顿帧、受击反应元数据广播。
 */
USTRUCT(BlueprintType)
struct EX_API FFeelDamageContext
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	TWeakObjectPtr<AActor> Instigator;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	TWeakObjectPtr<AActor> Victim;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	FGameplayTag MoveTag;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	FGameplayTag BodyPartTag;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	FName HitBoneName = NAME_None;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	FName HitComponentName = NAME_None;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	FVector ImpactPoint = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	FVector ImpactNormal = FVector::UpVector;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	bool bHasImpactPoint = false;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	EFeelHitDirection HitDirection = EFeelHitDirection::Front;

	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	EFeelHitStrength HitStrength = EFeelHitStrength::Light;

	/** 原始招式基础伤害 */
	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	float BaseDamage = 0.f;

	/** Precalculation 阶段后的待结算伤害；Taken 阶段写回实际扣除血量 */
	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	float CalculatedDamage = 0.f;

	/** 格挡削气值（会被部位 GuardQiMultiplier 缩放） */
	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	float GuardQiDamage = 25.f;

	/** 受击顿帧（60Hz 整数帧） */
	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	int32 VictimHitstopFrames = 0;

	/** Pretake 阶段任一监听者可置 true 以完全拦截本次伤害（护盾/无敌/特殊免疫） */
	UPROPERTY(BlueprintReadWrite, Category = "Feel|Damage")
	bool bNegated = false;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Damage")
	EFeelHitOutcome Outcome = EFeelHitOutcome::Hit;
};

/** 伤害盒扫掠规格：由招式数据表或敌方招式配置构造，传入 UFeelHitboxComponent::BeginHitWindow */
USTRUCT(BlueprintType)
struct EX_API FFeelHitboxSweepSpec
{
	GENERATED_BODY()

	/** 所属招式标签（用于日志、事件与指标归因） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox")
	FGameplayTag MoveTag;

	/** 基础伤害值 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "0.0"))
	float Damage = 10.f;

	/** 命中格挡态目标时扣除的格挡气量 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "0.0"))
	float GuardQiDamage = 25.f;

	/** 服务端确认命中后攻击方回复的气量 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "0.0"))
	float QiGainOnHit = 10.f;

	/** 受击方顿帧帧数（60Hz 整数帧） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "0", ClampMax = "30"))
	int32 VictimHitstopFrames = 4;

	/** 攻击强度档位 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox")
	EFeelHitStrength HitStrength = EFeelHitStrength::Light;

	/** 单次判定窗最大命中不同目标数；0 = 不限（允许横斩多目标） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "0"))
	int32 MaxTargets = 0;

	/** 单次判定窗内每个目标允许命中的最大次数（默认 1；多段乱舞/回旋斩可设 >= 2，帧率无关） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "1"))
	int32 MaxHitsPerTarget = 1;

	/** 多段斩对同一目标的最小重击时间间隔（秒，基于 WorldTime，天然帧率无关） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "0.0"))
	float MinRehitInterval = 0.10f;

	/** 攻击方阵营 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox")
	EFeelCombatTeam AttackerTeam = EFeelCombatTeam::Player;

	/** 优先级 1：离线烘焙的帧率无关武器胶囊扫掠数据（可选） */
	UPROPERTY(Transient)
	TObjectPtr<const UCombatHitSweepData> BakedSweepData = nullptr;

	/** 优先级 2：实时武器刀刃轨迹扫掠半径（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "1.0"))
	float WeaponSweepRadius = 18.f;

	/** 实时武器跨帧插值子步数（防高速挥刀穿模，>= 1） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "1", ClampMax = "8"))
	int32 WeaponSubSteps = 3;

	/** 优先级 3：无烘焙数据且无武器网格时的兜底前方扫掠起点（角色本地空间） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox")
	FVector FallbackLocalOffset = FVector(65.f, 0.f, 55.f);

	/** 兜底扫掠向前延伸长度（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "5.0"))
	float FallbackForwardLength = 95.f;

	/** 兜底扫掠半径（cm） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox", meta = (ClampMin = "5.0"))
	float FallbackRadius = 38.f;
};

/** 单次命中确认回报（由 UFeelHitboxComponent 广播给战斗仲裁/AI/表现层） */
USTRUCT(BlueprintType)
struct EX_API FFeelHitReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	TWeakObjectPtr<AActor> Victim;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	FVector ImpactPoint = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	FVector ImpactNormal = FVector::UpVector;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	EFeelHitOutcome Outcome = EFeelHitOutcome::Ignored;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	EFeelHitDirection HitDirection = EFeelHitDirection::Front;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	FGameplayTag BodyPartTag;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	float Damage = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	float QiGainOnHit = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	FGameplayTag MoveTag;

	UPROPERTY(BlueprintReadOnly, Category = "Feel|Hitbox")
	int32 MoveFrame = 0;
};

namespace FeelCombatTeam
{
	/** 判断 AttackerTeam 能否攻击 VictimTeam（Neutral 可被任意阵营命中；同阵营免伤） */
	inline bool CanHarm(EFeelCombatTeam AttackerTeam, EFeelCombatTeam VictimTeam)
	{
		if (VictimTeam == EFeelCombatTeam::Neutral || AttackerTeam == EFeelCombatTeam::Neutral)
		{
			return true;
		}
		return AttackerTeam != VictimTeam;
	}
}
