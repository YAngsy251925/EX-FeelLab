// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— 纯数学层（header-only）。
//
// 设计约束：
//   * 不访问 UWorld / GEngine / 任何 UObject 实例，只处理 float 与 POD；
//   * 全部 inline，自动化测试（Tests/PressureScoreTest.cpp）直接调用，无链接依赖；
//   * 引擎侧只在这里出现 FMath / TCHAR 字面量，方便单独移植到别的项目。
//
// 对应设计文档：Docs/PRESSURE-DIRECTOR.md

#pragma once

#include "CoreMinimal.h"
#include "PressureTypes.h"

namespace PressureMath
{
	/** 时间步的极小值，避免除零 */
	inline constexpr float MinDeltaSeconds = 1.0e-4f;

	/** 夹到 [0,1] */
	FORCEINLINE float Clamp01(float Value)
	{
		return FMath::Clamp(Value, 0.0f, 1.0f);
	}

	// ------------------------------------------------------------------
	// 劣化指数滑动平均（EMA）
	// ------------------------------------------------------------------

	/**
	 *  EMA 系数：alpha = 1 - exp(-dt / tau)
	 *  用 exp 而不是固定 alpha，是为了让结果与帧率无关：
	 *  不管一帧是 16ms 还是 33ms，经过同样的真实时间后结果一致。
	 */
	FORCEINLINE float EmaAlpha(float DeltaSeconds, float Tau)
	{
		if (Tau <= MinDeltaSeconds)
		{
			return 1.0f;
		}
		return 1.0f - FMath::Exp(-FMath::Max(DeltaSeconds, 0.0f) / Tau);
	}

	/** 单步 EMA：把 Current 朝 Sample 拉 alpha 比例 */
	FORCEINLINE float EmaStep(float Current, float Sample, float DeltaSeconds, float Tau)
	{
		return Current + (Sample - Current) * EmaAlpha(DeltaSeconds, Tau);
	}

	/**
	 *  零输入回落：Current * exp(-dt / tau)
	 *  tau 秒后剩 36.8%，3*tau 秒后剩 5%，足够"记仇"但不会永久挂住。
	 */
	FORCEINLINE float DecayStep(float Current, float DeltaSeconds, float Tau)
	{
		if (Tau <= MinDeltaSeconds)
		{
			return 0.0f;
		}
		return Current * FMath::Exp(-FMath::Max(DeltaSeconds, 0.0f) / Tau);
	}

	// ------------------------------------------------------------------
	// 评分合成
	// ------------------------------------------------------------------

	/**
	 *  Tension = clamp01( 0.5 + 0.5 * (D - S) )
	 *  T > 0.5 表示玩家占优（敌人该收敛），T < 0.5 表示玩家吃力（敌人该压上）。
	 *  D 与 S 都先夹到 [0,1]，保证任何脏输入都不会把 T 推出范围。
	 */
	FORCEINLINE float ComputeTension(float Dominance, float Strain)
	{
		return Clamp01(0.5f + 0.5f * (Clamp01(Dominance) - Clamp01(Strain)));
	}

	/**
	 *  Confidence = 1 - exp(-N / N0)
	 *  N0 是"达到 63.2% 置信度所需的样本数"。N0 <= 0 视为立即满置信。
	 */
	FORCEINLINE float ComputeConfidence(int32 SampleCount, float N0)
	{
		const int32 ClampedSamples = FMath::Max(SampleCount, 0);
		if (N0 <= MinDeltaSeconds)
		{
			return ClampedSamples > 0 ? 1.0f : 0.0f;
		}
		return 1.0f - FMath::Exp(-static_cast<float>(ClampedSamples) / N0);
	}

	/**
	 *  变化率限速：每秒最多变化 MaxDeltaPerSecond。
	 *  MaxDeltaPerSecond <= 0 表示不限速（直接取目标值）。
	 *  限速放在 T 上而不是通道上，是为了让"档位切换"平滑，而不牺牲原始信号分辨率。
	 */
	FORCEINLINE float RateLimit(float Current, float Target, float MaxDeltaPerSecond, float DeltaSeconds)
	{
		if (MaxDeltaPerSecond <= 0.0f)
		{
			return Target;
		}
		const float MaxStep = MaxDeltaPerSecond * FMath::Max(DeltaSeconds, 0.0f);
		return Current + FMath::Clamp(Target - Current, -MaxStep, MaxStep);
	}

	// ------------------------------------------------------------------
	// 档位滞回
	// ------------------------------------------------------------------

	/** 滞回带的最小描述：进入阈值与保持阈值分开 （ExitThreshold < EnterThreshold） */
	struct FHysteresisBand
	{
		float EnterThreshold = 0.0f;
		float ExitThreshold = 0.0f;
	};

	/**
	 *  选档：bands 必须按 EnterThreshold 升序（UPressureProfile::SortBands 保证）。
	 *
	 *  规则：
	 *    * 当前所在档位用 ExitThreshold 判定"是否还留在这一档"；
	 *    * 其它档位用 EnterThreshold 判定"是否够格进入"；
	 *    * 取满足条件的最高档；最低档通常 Enter=0，所以永远有兜底。
	 *
	 *  这就是"不抖动"的来源：上穿 0.66 才进中档，但要掉到 0.58 以下才回低档，
	 *  0.58~0.66 之间来回波动不会切档。
	 */
	FORCEINLINE int32 SelectBand(int32 PreviousIndex, float Tension, const FHysteresisBand* Bands, int32 NumBands)
	{
		if (Bands == nullptr || NumBands <= 0)
		{
			return 0;
		}

		int32 Selected = 0;
		for (int32 Index = 0; Index < NumBands; ++Index)
		{
			const bool bHolding = (Index == PreviousIndex);
			const float Threshold = bHolding ? Bands[Index].ExitThreshold : Bands[Index].EnterThreshold;

			// 保持时用严格大于（避免恰好在阈值上来回翻转），进入时用大于等于（便于首次命中）
			const bool bPass = bHolding ? (Tension > Threshold) : (Tension >= Threshold);
			if (bPass)
			{
				Selected = Index;
			}
		}

		return Selected;
	}

	// ------------------------------------------------------------------
	// 通道聚合
	// ------------------------------------------------------------------

	/**
	 *  某侧的加权平均： sum(weight * value) / sum(weight)
	 *  权重 <= 0 的通道被忽略；全部为 0 时返回 0（等价于"这一侧没有证据"）。
	 */
	FORCEINLINE float WeightedMean(const FPressureChannel* Channels, int32 NumChannels, EPressureSide Side)
	{
		if (Channels == nullptr || NumChannels <= 0)
		{
			return 0.0f;
		}

		float WeightedSum = 0.0f;
		float WeightSum = 0.0f;
		for (int32 Index = 0; Index < NumChannels; ++Index)
		{
			const FPressureChannel& Channel = Channels[Index];
			if (Channel.Side != Side || Channel.Weight <= 0.0f)
			{
				continue;
			}
			WeightedSum += Channel.Weight * Clamp01(Channel.Value);
			WeightSum += Channel.Weight;
		}

		return WeightSum > MinDeltaSeconds ? (WeightedSum / WeightSum) : 0.0f;
	}

	// ------------------------------------------------------------------
	// 通道静态属性
	// ------------------------------------------------------------------

	/** 通道总数（与 EPressureChannel::Count 一致，单独给出来避免到处 cast） */
	inline constexpr int32 NumChannels = static_cast<int32>(EPressureChannel::Count);

	/** 通道归属：前 6 条是 Dominance，后 6 条是 Strain */
	FORCEINLINE EPressureSide GetChannelSide(EPressureChannel Channel)
	{
		return (static_cast<uint8>(Channel) < static_cast<uint8>(EPressureChannel::IncomingHitRate))
			? EPressureSide::Dominance
			: EPressureSide::Strain;
	}

	/** 通道短名（调试输出用） */
	FORCEINLINE const TCHAR* GetChannelName(EPressureChannel Channel)
	{
		switch (Channel)
		{
		case EPressureChannel::HitAccuracy:       return TEXT("HitAccuracy");
		case EPressureChannel::PerfectDodgeRate:  return TEXT("PerfectDodge");
		case EPressureChannel::ParryRate:         return TEXT("ParryRate");
		case EPressureChannel::ComboPersistence:  return TEXT("ComboPersist");
		case EPressureChannel::NoDamageUptime:    return TEXT("NoDamage");
		case EPressureChannel::KillEfficiency:    return TEXT("KillEfficiency");
		case EPressureChannel::IncomingHitRate:   return TEXT("IncomingHit");
		case EPressureChannel::LowHealthRatio:    return TEXT("LowHealth");
		case EPressureChannel::HealingUsage:      return TEXT("Healing");
		case EPressureChannel::DownCount:         return TEXT("DownCount");
		case EPressureChannel::RepeatedPunish:    return TEXT("RepeatedPunish");
		case EPressureChannel::StaminaDepletion:  return TEXT("StaminaDeplete");
		default:                                  return TEXT("Unknown");
		}
	}

	// ------------------------------------------------------------------
	// 事件 -> 通道 写入表
	// ------------------------------------------------------------------

	/** 一次通道写入请求 */
	struct FChannelWrite
	{
		/** 目标通道 */
		EPressureChannel Channel = EPressureChannel::HitAccuracy;
		/** 写入目标值：>0 表示抬升（取 max），==0 表示立即归零 */
		float Target = 0.0f;
	};

	/** 单条事件最多影响 2 条通道 */
	inline constexpr int32 MaxWritesPerEvent = 2;

	/**
	 *  把事件翻译成通道写入，返回写入条数（<= MaxWritesPerEvent）。
	 *  OutWrites 至少要有 MaxWritesPerEvent 个元素。
	 *
	 *  这里的映射就是"设计"本身，改规则只改这一个函数：
	 *    命中       -> 命中率↑ + 连段保持↑
	 *    挥空       -> 命中率清零
	 *    受击       -> 受击频率↑ + 无伤时长清零
	 *    断连       -> 连段保持清零
	 */
	FORCEINLINE int32 GetEventWrites(EPressureEventType EventType, FChannelWrite* OutWrites, int32 MaxWrites)
	{
		if (OutWrites == nullptr || MaxWrites <= 0)
		{
			return 0;
		}

		int32 Count = 0;
		auto Push = [&](EPressureChannel Channel, float Target)
		{
			if (Count < MaxWrites && Count < MaxWritesPerEvent)
			{
				OutWrites[Count].Channel = Channel;
				OutWrites[Count].Target = Target;
				++Count;
			}
		};

		switch (EventType)
		{
		case EPressureEventType::PlayerHitLanded:
			Push(EPressureChannel::HitAccuracy, 1.0f);
			Push(EPressureChannel::ComboPersistence, 1.0f);
			break;

		case EPressureEventType::PlayerWhiff:
			Push(EPressureChannel::HitAccuracy, 0.0f);
			break;

		case EPressureEventType::PlayerPerfectDodge:
			Push(EPressureChannel::PerfectDodgeRate, 1.0f);
			Push(EPressureChannel::NoDamageUptime, 1.0f);
			break;

		case EPressureEventType::PlayerParry:
			Push(EPressureChannel::ParryRate, 1.0f);
			Push(EPressureChannel::NoDamageUptime, 1.0f);
			break;

		case EPressureEventType::PlayerHitTaken:
			Push(EPressureChannel::IncomingHitRate, 1.0f);
			Push(EPressureChannel::NoDamageUptime, 0.0f);
			break;

		case EPressureEventType::PlayerDowned:
			Push(EPressureChannel::DownCount, 1.0f);
			Push(EPressureChannel::IncomingHitRate, 1.0f);
			break;

		case EPressureEventType::PlayerHeal:
			Push(EPressureChannel::HealingUsage, 1.0f);
			break;

		case EPressureEventType::PlayerComboBroken:
			Push(EPressureChannel::ComboPersistence, 0.0f);
			break;

		case EPressureEventType::PlayerStaminaDepleted:
			Push(EPressureChannel::StaminaDepletion, 1.0f);
			break;

		case EPressureEventType::PlayerKilledEnemy:
			Push(EPressureChannel::KillEfficiency, 1.0f);
			break;

		case EPressureEventType::EnemyTelegraphDodged:
			Push(EPressureChannel::RepeatedPunish, 1.0f);
			break;

		default:
			break;
		}

		return Count;
	}

	// ------------------------------------------------------------------
	// 响应参数的对外名字
	// ------------------------------------------------------------------

	/** 参数下标（与 FPressureResponse::GetByIndex 一致） */
	enum class EParam : uint8
	{
		Aggression = 0,
		TelegraphRate = 1,
		FeintRate = 2,
		ReadRate = 3,
		ComboLength = 4,
		Spacing = 5,
		AttackInterval = 6,
		PunishWindow = 7,
		MaxAttackers = 8,

		Count
	};

	/** 参数短名，用于调试输出 */
	FORCEINLINE const TCHAR* GetParamName(EParam Param)
	{
		switch (Param)
		{
		case EParam::Aggression:     return TEXT("Aggression");
		case EParam::TelegraphRate:  return TEXT("TelegraphRate");
		case EParam::FeintRate:      return TEXT("FeintRate");
		case EParam::ReadRate:       return TEXT("ReadRate");
		case EParam::ComboLength:    return TEXT("ComboLength");
		case EParam::Spacing:        return TEXT("Spacing");
		case EParam::AttackInterval: return TEXT("AttackInterval");
		case EParam::PunishWindow:   return TEXT("PunishWindow");
		case EParam::MaxAttackers:   return TEXT("MaxAttackers");
		default:                     return TEXT("Unknown");
		}
	}

	/** 参数默认黑板键名："Pressure_Aggression" 等 */
	FORCEINLINE const TCHAR* GetParamBlackboardKey(EParam Param)
	{
		switch (Param)
		{
		case EParam::Aggression:     return TEXT("Pressure_Aggression");
		case EParam::TelegraphRate:  return TEXT("Pressure_TelegraphRate");
		case EParam::FeintRate:      return TEXT("Pressure_FeintRate");
		case EParam::ReadRate:       return TEXT("Pressure_ReadRate");
		case EParam::ComboLength:    return TEXT("Pressure_ComboLength");
		case EParam::Spacing:        return TEXT("Pressure_Spacing");
		case EParam::AttackInterval: return TEXT("Pressure_AttackInterval");
		case EParam::PunishWindow:   return TEXT("Pressure_PunishWindow");
		case EParam::MaxAttackers:   return TEXT("Pressure_MaxAttackers");
		default:                     return TEXT("Pressure_Unknown");
		}
	}

	// ------------------------------------------------------------------
	// 字符串 -> 事件（调试命令行用）
	// ------------------------------------------------------------------

	/** 把 "PlayerHitTaken" / "hittaken" 之类解析成事件枚举，失败返回 false */
	inline bool ParseEventType(const FString& InName, EPressureEventType& OutEventType)
	{
		struct FEntry { const TCHAR* Name; EPressureEventType Type; };
		static const FEntry Entries[] =
		{
			{ TEXT("PlayerHitLanded"),       EPressureEventType::PlayerHitLanded },
			{ TEXT("PlayerPerfectDodge"),    EPressureEventType::PlayerPerfectDodge },
			{ TEXT("PlayerParry"),           EPressureEventType::PlayerParry },
			{ TEXT("PlayerHitTaken"),        EPressureEventType::PlayerHitTaken },
			{ TEXT("PlayerDowned"),          EPressureEventType::PlayerDowned },
			{ TEXT("PlayerHeal"),            EPressureEventType::PlayerHeal },
			{ TEXT("PlayerComboBroken"),     EPressureEventType::PlayerComboBroken },
			{ TEXT("PlayerStaminaDepleted"), EPressureEventType::PlayerStaminaDepleted },
			{ TEXT("PlayerKilledEnemy"),     EPressureEventType::PlayerKilledEnemy },
			{ TEXT("PlayerWhiff"),           EPressureEventType::PlayerWhiff },
			{ TEXT("EnemyTelegraphDodged"),  EPressureEventType::EnemyTelegraphDodged },
		};

		const FString Probe = InName.TrimStartAndEnd();
		for (const FEntry& Entry : Entries)
		{
			if (Probe.Equals(Entry.Name, ESearchCase::IgnoreCase)
				|| Probe.Equals(FString(Entry.Name).Replace(TEXT("Player"), TEXT("")), ESearchCase::IgnoreCase)
				|| Probe.Equals(FString(Entry.Name).Replace(TEXT("Enemy"), TEXT("")), ESearchCase::IgnoreCase))
			{
				OutEventType = Entry.Type;
				return true;
			}
		}
		return false;
	}
}
