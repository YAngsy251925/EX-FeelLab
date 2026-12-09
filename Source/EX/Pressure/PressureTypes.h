// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— 数据类型层。
//
// 这一层只放"纯数据"，不含任何 UObject 逻辑，也不依赖世界：
//   * EPressureEventType  —— 外部唯一输入口（玩家侧发生了什么）
//   * EPressureChannel    —— 12 条信号通道（6 条 Dominance / 6 条 Strain）
//   * FPressureEvent      —— 一次事件采样
//   * FPressureChannel    —— 单通道 EMA 状态
//   * FPressureState      —— 某个被追踪玩家的完整运行时状态
//   * FPressureResponse   —— 输出给敌人 AI 的 9 个乘法器
//
// 所有纯数学都在 PressureMath.h 里，方便自动化测试直接调用。

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "PressureTypes.generated.h"

class AActor;

/**
 *  压力事件类型。
 *  这份枚举是 Pressure Director 对游戏层的全部"词汇表"：
 *  游戏侧只需要在合适的钩子里报一个事件，Director 负责把它翻译成通道写入。
 */
UENUM(BlueprintType)
enum class EPressureEventType : uint8
{
	/** 玩家的一次攻击真的打中了敌人（DoAttackTrace 命中） */
	PlayerHitLanded        UMETA(DisplayName = "Player Hit Landed"),
	/** 玩家在敌方起手窗口内成功闪避 */
	PlayerPerfectDodge     UMETA(DisplayName = "Player Perfect Dodge"),
	/** 玩家格挡/招架成功 */
	PlayerParry            UMETA(DisplayName = "Player Parry"),
	/** 玩家挨了一下（ApplyDamage 生效） */
	PlayerHitTaken         UMETA(DisplayName = "Player Hit Taken"),
	/** 玩家倒地/死亡（HandleDeath） */
	PlayerDowned           UMETA(DisplayName = "Player Downed"),
	/** 玩家治疗或使用恢复道具（ApplyHealing） */
	PlayerHeal             UMETA(DisplayName = "Player Heal"),
	/** 玩家连段被打断或自然中断 */
	PlayerComboBroken      UMETA(DisplayName = "Player Combo Broken"),
	/** 玩家体力枯竭（本模板没有体力系统，预留给外部战斗系统调用） */
	PlayerStaminaDepleted  UMETA(DisplayName = "Player Stamina Depleted"),
	/** 玩家击杀了一个敌人 */
	PlayerKilledEnemy      UMETA(DisplayName = "Player Killed Enemy"),
	/** 玩家挥空（攻击判定扫不到任何可伤害目标） */
	PlayerWhiff            UMETA(DisplayName = "Player Whiff"),
	/** 敌方起手被玩家规避（敌方 "telegraph" 打空） */
	EnemyTelegraphDodged   UMETA(DisplayName = "Enemy Telegraph Dodged"),

	Count                  UMETA(Hidden)
};

/**
 *  压力通道。
 *  Dominance（压制）侧是玩家"打得好"的证据，Strain（张力）侧是玩家"扛压"的证据。
 *  D/S 都是本侧所有通道的加权平均，所以两者恒在 [0,1]。
 */
UENUM(BlueprintType)
enum class EPressureChannel : uint8
{
	// ---- Dominance 侧：玩家压制力 ----
	/** 有效命中率：命中抬升，挥空归零 */
	HitAccuracy            UMETA(DisplayName = "Hit Accuracy"),
	/** 完美闪避率 */
	PerfectDodgeRate       UMETA(DisplayName = "Perfect Dodge Rate"),
	/** 格挡/招架成功率 */
	ParryRate              UMETA(DisplayName = "Parry Rate"),
	/** 连段不中断：命中抬升，断连归零 */
	ComboPersistence       UMETA(DisplayName = "Combo Persistence"),
	/** 无伤时长：受击归零，之后随时间爬升 */
	NoDamageUptime         UMETA(DisplayName = "No Damage Uptime"),
	/** 击杀效率：杀敌抬升 */
	KillEfficiency         UMETA(DisplayName = "Kill Efficiency"),

	// ---- Strain 侧：玩家承受的张力 ----
	/** 近期受击频率 */
	IncomingHitRate        UMETA(DisplayName = "Incoming Hit Rate"),
	/** 低血量时长占比（采样通道） */
	LowHealthRatio         UMETA(DisplayName = "Low Health Ratio"),
	/** 治疗/道具使用 */
	HealingUsage           UMETA(DisplayName = "Healing Usage"),
	/** 倒地次数 */
	DownCount              UMETA(DisplayName = "Down Count"),
	/** 同一招被连续反制（敌方起手被看穿） */
	RepeatedPunish         UMETA(DisplayName = "Repeated Punish"),
	/** 体力枯竭 */
	StaminaDepletion       UMETA(DisplayName = "Stamina Depletion"),

	Count                  UMETA(Hidden)
};

/** 通道归属：Dominance 进 D，Strain 进 S */
UENUM(BlueprintType)
enum class EPressureSide : uint8
{
	Dominance              UMETA(DisplayName = "Dominance"),
	Strain                 UMETA(DisplayName = "Strain")
};

/**
 *  一次压力事件。
 *  Magnitude 用来表达"这次事件有多重"（0..1），例如一次重击的受击比一次轻擦更重。
 */
USTRUCT(BlueprintType)
struct FPressureEvent
{
	GENERATED_BODY()

	/** 事件类型 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Pressure")
	EPressureEventType EventType = EPressureEventType::PlayerHitLanded;

	/** 事件强度，0..1，最终写入通道前还会乘通道 Gain */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Pressure", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float Magnitude = 1.0f;

	/** 事件源（通常是玩家） */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Pressure")
	TObjectPtr<AActor> Source = nullptr;

	/** 事件目标（被命中者 / 施加者） */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Pressure")
	TObjectPtr<AActor> Target = nullptr;

	/** 可选上下文标签，方便以后扩规则（例如 Pressure.Event.Heavy） */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Pressure")
	FGameplayTag ContextTag;

	/** 事件发生时的世界时间（秒），由 Listener 填入 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Pressure")
	float Timestamp = 0.0f;

	FPressureEvent() = default;

	/** 便捷构造：只关心类型与强度时用它 */
	static FPressureEvent Make(EPressureEventType InEventType, float InMagnitude = 1.0f)
	{
		FPressureEvent Event;
		Event.EventType = InEventType;
		Event.Magnitude = FMath::Clamp(InMagnitude, 0.0f, 1.0f);
		return Event;
	}
};

/**
 *  单条通道的 EMA 状态。
 *
 *  两级结构：
 *    Raw   —— 最近一次写入的目标值，没有新事件时按 DecayTau 指数回落到 0；
 *    Value —— Raw 的 EMA（时间常数 Tau），也就是这条通道对外呈现的平滑值。
 *  这样做的好处是：一次事件不会让通道瞬间满值，也不会永远挂着不掉。
 */
USTRUCT(BlueprintType)
struct FPressureChannel
{
	GENERATED_BODY()

	/** 通道 ID */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	EPressureChannel Channel = EPressureChannel::HitAccuracy;

	/** 归属侧（写入时决定进 D 还是 S 的分母） */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	EPressureSide Side = EPressureSide::Dominance;

	/** 最近写入的目标值 [0,1]，无输入时指数回落 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Raw = 0.0f;

	/** EMA 平滑值 [0,1]，对外可用 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Value = 0.0f;

	/** EMA 时间常数（秒） */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Tau = 2.5f;

	/** Raw 的回落时间常数（秒） */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float DecayTau = 8.0f;

	/** 聚合权重 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Weight = 1.0f;

	/** 事件强度倍率（来自 Profile 的通道配置） */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Gain = 1.0f;

	/** 本通道累计写入次数（采样通道不计入置信度，见 bSampled） */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	int32 SampleCount = 0;

	/** 最近一次写入的本地时钟 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float LastWriteTime = -1000.0f;

	/** true 表示这是"采样通道"（血量占比、无伤时长这类连续量），不参与置信度计数 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	bool bSampled = false;
};

/**
 *  某个被追踪玩家的完整压力状态。
 *  D/S/T/C 四个量 + 通道明细 + 当前档位，Debug 面板与自动化测试都读它。
 */
USTRUCT(BlueprintType)
struct FPressureState
{
	GENERATED_BODY()

	/** Dominance：玩家压制力 [0,1] */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Dominance = 0.0f;

	/** Strain：玩家承受的张力 [0,1] */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Strain = 0.0f;

	/** 公式直接算出的 Tension（未限速），调试时看它比看 T 更有用 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float RawTension = 0.5f;

	/** 限速后的 Tension，档位与曲线都用它 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Tension = 0.5f;

	/** Confidence = 1 - exp(-N/N0)，低置信度时响应向 Profile 默认值插值 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Confidence = 0.0f;

	/** 有效样本数 N（只有真实事件计入，采样通道不计） */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	int32 TotalSamples = 0;

	/** 当前档位在 Profile.Bands 里的下标 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	int32 BandIndex = 0;

	/** 当前档位标签（Profile 里没配 tag 时为空） */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	FGameplayTag BandTag;

	/** 全部 12 条通道，下标与 EPressureChannel 一致 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	TArray<FPressureChannel> Channels;

	/** 本状态自己的本地时钟（秒），不依赖 World，暂停时也不走 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Clock = 0.0f;

	/** 按通道 ID 取只读指针；不存在返回 nullptr */
	const FPressureChannel* FindChannel(EPressureChannel InChannel) const
	{
		const int32 Index = static_cast<int32>(InChannel);
		return Channels.IsValidIndex(Index) ? &Channels[Index] : nullptr;
	}

	/** 按通道 ID 取可写指针；不存在返回 nullptr */
	FPressureChannel* FindChannelMutable(EPressureChannel InChannel)
	{
		const int32 Index = static_cast<int32>(InChannel);
		return Channels.IsValidIndex(Index) ? &Channels[Index] : nullptr;
	}

	/** 取某通道的平滑值，缺失时返回 0 */
	float GetChannelValue(EPressureChannel InChannel) const
	{
		const FPressureChannel* Found = FindChannel(InChannel);
		return Found ? Found->Value : 0.0f;
	}
};

/**
 *  输出给敌人 AI 的响应。全部是乘法器，默认 1.0（= 没有压力干预）。
 *
 *  这些是"乘在敌人原始参数上"的值，不是绝对值：
 *    起手间隔 = 原始间隔 * AttackIntervalMul
 *    追击距离 = 原始距离 * SpacingMul
 *  这样即使不做任何调参，只要 Response 是单位阵，敌人行为与原始模板完全一致。
 */
USTRUCT(BlueprintType)
struct FPressureResponse
{
	GENERATED_BODY()

	/**
	 *  参数个数（下标顺序即 GetByIndex 的顺序）。
	 *  用无名 enum 而不是 static constexpr：USTRUCT 里这是最稳的写法（FVector 里也是这个模式）。
	 */
	enum { NumParams = 9 };

	/** 攻击性：>1 更主动（起手更频繁、追击更远） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float AggressionMul = 1.0f;

	/** 起手预告频率：>1 更多前摇明显的大招 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float TelegraphRateMul = 1.0f;

	/** 佯攻（feint）频率：>1 更多假动作 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float FeintRateMul = 1.0f;

	/** 读招率：>1 更会针对玩家的固定套路 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float ReadRateMul = 1.0f;

	/** 连段长度：>1 连段更长 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float ComboLengthMul = 1.0f;

	/** 站位间距：>1 保持更远/更愿意绕后 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float SpacingMul = 1.0f;

	/** 攻击间隔：>1 出手更慢（注意与 AggressionMul 方向相反才合理） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float AttackIntervalMul = 1.0f;

	/** 惩罚窗口：>1 玩家露出破绽时敌人反应窗口更长 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float PunishWindowMul = 1.0f;

	/** 同时进攻人数上限倍率：>1 允许更多人一起上 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure", meta = (ClampMin = "0.05", ClampMax = "10.0"))
	float MaxAttackersMul = 1.0f;

	/** 产生本响应的档位标签（调试 / AI 分支用） */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	FGameplayTag BandTag;

	/** 产生本响应的档位下标 */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	int32 BandIndex = 0;

	/** 生成本响应时的置信度 [0,1] */
	UPROPERTY(BlueprintReadOnly, Category = "Pressure")
	float Confidence = 0.0f;

	/** 按下标读取（0=Aggression ... 8=MaxAttackers），越界返回 1.0 */
	float GetByIndex(int32 Index) const
	{
		switch (Index)
		{
		case 0: return AggressionMul;
		case 1: return TelegraphRateMul;
		case 2: return FeintRateMul;
		case 3: return ReadRateMul;
		case 4: return ComboLengthMul;
		case 5: return SpacingMul;
		case 6: return AttackIntervalMul;
		case 7: return PunishWindowMul;
		case 8: return MaxAttackersMul;
		default: return 1.0f;
		}
	}

	/** 按下标写入，越界忽略 */
	void SetByIndex(int32 Index, float Value)
	{
		switch (Index)
		{
		case 0: AggressionMul = Value; break;
		case 1: TelegraphRateMul = Value; break;
		case 2: FeintRateMul = Value; break;
		case 3: ReadRateMul = Value; break;
		case 4: ComboLengthMul = Value; break;
		case 5: SpacingMul = Value; break;
		case 6: AttackIntervalMul = Value; break;
		case 7: PunishWindowMul = Value; break;
		case 8: MaxAttackersMul = Value; break;
		default: break;
		}
	}

	/** 所有乘法器设为同一个值 */
	void SetAll(float Value)
	{
		for (int32 Index = 0; Index < NumParams; ++Index)
		{
			SetByIndex(Index, Value);
		}
	}

	/** 逐参数相乘（档位缩放用） */
	void MultiplyBy(const FPressureResponse& Other)
	{
		for (int32 Index = 0; Index < NumParams; ++Index)
		{
			SetByIndex(Index, GetByIndex(Index) * Other.GetByIndex(Index));
		}
	}

	/** 自身向 Target 线性插值，Alpha=0 不变，Alpha=1 变成 Target；只作用于 9 个乘法器 */
	void LerpTo(const FPressureResponse& Target, float Alpha)
	{
		const float ClampedAlpha = FMath::Clamp(Alpha, 0.0f, 1.0f);
		for (int32 Index = 0; Index < NumParams; ++Index)
		{
			SetByIndex(Index, FMath::Lerp(GetByIndex(Index), Target.GetByIndex(Index), ClampedAlpha));
		}
	}

	/** 9 个乘法器是否与 Other 在容差内相等（忽略调试元数据） */
	bool NearlyEquals(const FPressureResponse& Other, float Tolerance = 1.0e-3f) const
	{
		for (int32 Index = 0; Index < NumParams; ++Index)
		{
			if (!FMath::IsNearlyEqual(GetByIndex(Index), Other.GetByIndex(Index), Tolerance))
			{
				return false;
			}
		}
		return true;
	}

	/** 压缩成一行调试串 */
	FString ToCompactString() const
	{
		return FString::Printf(
			TEXT("Agg=%.2f Tel=%.2f Fei=%.2f Read=%.2f Combo=%.2f Space=%.2f Int=%.2f Pun=%.2f Max=%.2f"),
			AggressionMul, TelegraphRateMul, FeintRateMul, ReadRateMul, ComboLengthMul,
			SpacingMul, AttackIntervalMul, PunishWindowMul, MaxAttackersMul);
	}
};
