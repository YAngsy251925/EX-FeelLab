// Copyright Epic Games, Inc. All Rights Reserved.

#include "PressureProfile.h"

#include "Curves/CurveFloat.h"

// ---------------------------------------------------------------------------
// FPressureResponseCurves
// ---------------------------------------------------------------------------

FPressureResponse FPressureResponseCurves::Evaluate(float Tension, const FPressureResponse& Defaults) const
{
	const float CurveX = FMath::Clamp(Tension, 0.0f, 1.0f);

	// 缺曲线的参数保持 Defaults 的值，这样"只配一条曲线"也能正常工作
	FPressureResponse Result = Defaults;
	if (Aggression)     { Result.AggressionMul     = Aggression->GetFloatValue(CurveX); }
	if (TelegraphRate)  { Result.TelegraphRateMul  = TelegraphRate->GetFloatValue(CurveX); }
	if (FeintRate)      { Result.FeintRateMul      = FeintRate->GetFloatValue(CurveX); }
	if (ReadRate)       { Result.ReadRateMul       = ReadRate->GetFloatValue(CurveX); }
	if (ComboLength)    { Result.ComboLengthMul    = ComboLength->GetFloatValue(CurveX); }
	if (Spacing)        { Result.SpacingMul        = Spacing->GetFloatValue(CurveX); }
	if (AttackInterval) { Result.AttackIntervalMul = AttackInterval->GetFloatValue(CurveX); }
	if (PunishWindow)   { Result.PunishWindowMul   = PunishWindow->GetFloatValue(CurveX); }
	if (MaxAttackers)   { Result.MaxAttackersMul   = MaxAttackers->GetFloatValue(CurveX); }

	return Result;
}

// ---------------------------------------------------------------------------
// UPressureProfile
// ---------------------------------------------------------------------------

UPressureProfile::UPressureProfile()
{
	// 通道默认值：攻击/闪避/命中这类高频信号用较短时间常数，长期统计（倒地、击杀）用长常数
	Channels = GetDefaultChannelConfigs();

	// 三档：低（玩家吃亏）/ 中（均势）/ 高（玩家压制）
	// 注意 T 是"玩家优势度"：T 高 = 玩家打得好 = 敌人该变聪明、变狠
	{
		FPressureBand LowBand;
		LowBand.BandTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Pressure.Band.Low")), /*ErrorIfNotFound*/ false);
		LowBand.EnterThreshold = 0.0f;
		LowBand.ExitThreshold = 0.0f;
		// 玩家被压着打时给喘息空间：降低进攻密度、拉开间距、少人围殴
		LowBand.BandScale.AggressionMul = 0.90f;
		LowBand.BandScale.TelegraphRateMul = 1.0f;
		LowBand.BandScale.FeintRateMul = 0.85f;
		LowBand.BandScale.ReadRateMul = 0.85f;
		LowBand.BandScale.ComboLengthMul = 0.90f;
		LowBand.BandScale.SpacingMul = 1.15f;
		LowBand.BandScale.AttackIntervalMul = 1.25f;
		LowBand.BandScale.PunishWindowMul = 0.90f;
		LowBand.BandScale.MaxAttackersMul = 0.70f;
		Bands.Add(LowBand);
	}
	{
		FPressureBand MidBand;
		MidBand.BandTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Pressure.Band.Mid")), /*ErrorIfNotFound*/ false);
		MidBand.EnterThreshold = 0.62f;
		MidBand.ExitThreshold = 0.55f;
		// 均势：基本不动，只把"读招"和"惩罚窗口"提一点
		MidBand.BandScale.AggressionMul = 1.0f;
		MidBand.BandScale.TelegraphRateMul = 1.05f;
		MidBand.BandScale.FeintRateMul = 1.05f;
		MidBand.BandScale.ReadRateMul = 1.10f;
		MidBand.BandScale.ComboLengthMul = 1.0f;
		MidBand.BandScale.SpacingMul = 1.0f;
		MidBand.BandScale.AttackIntervalMul = 1.0f;
		MidBand.BandScale.PunishWindowMul = 1.05f;
		MidBand.BandScale.MaxAttackersMul = 1.0f;
		Bands.Add(MidBand);
	}
	{
		FPressureBand HighBand;
		HighBand.BandTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Pressure.Band.High")), /*ErrorIfNotFound*/ false);
		HighBand.EnterThreshold = 0.88f;
		HighBand.ExitThreshold = 0.80f;
		// 玩家压制时：读招、佯攻、起手预告变多，同时出手更谨慎（间隔变长、更会站位）
		HighBand.BandScale.AggressionMul = 0.95f;
		HighBand.BandScale.TelegraphRateMul = 1.15f;
		HighBand.BandScale.FeintRateMul = 1.20f;
		HighBand.BandScale.ReadRateMul = 1.35f;
		HighBand.BandScale.ComboLengthMul = 1.10f;
		HighBand.BandScale.SpacingMul = 1.10f;
		HighBand.BandScale.AttackIntervalMul = 1.10f;
		HighBand.BandScale.PunishWindowMul = 1.25f;
		HighBand.BandScale.MaxAttackersMul = 1.0f;
		Bands.Add(HighBand);
	}

	DefaultResponse = FPressureResponse();
}

const TArray<FPressureChannelConfig>& UPressureProfile::GetDefaultChannelConfigs()
{
	static TArray<FPressureChannelConfig> Defaults;
	if (Defaults.Num() == 0)
	{
		// (Channel, Weight, Tau, DecayTau, Gain, bSampled)
		Defaults.Add(FPressureChannelConfig(EPressureChannel::HitAccuracy,      1.0f, 1.5f,  6.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::PerfectDodgeRate, 1.2f, 2.5f, 10.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::ParryRate,        1.0f, 2.5f, 10.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::ComboPersistence, 0.8f, 2.0f,  4.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::NoDamageUptime,   1.0f, 3.0f,  8.0f, 1.0f, true));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::KillEfficiency,   1.5f, 4.0f, 15.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::IncomingHitRate,  1.2f, 2.0f,  7.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::LowHealthRatio,   1.0f, 3.0f,  8.0f, 1.0f, true));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::HealingUsage,     0.8f, 3.0f, 12.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::DownCount,        1.5f, 5.0f, 20.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::RepeatedPunish,   1.0f, 3.0f, 12.0f, 1.0f, false));
		Defaults.Add(FPressureChannelConfig(EPressureChannel::StaminaDepletion, 0.7f, 2.0f,  6.0f, 1.0f, false));
	}
	return Defaults;
}

const FPressureChannelConfig& UPressureProfile::GetChannelConfig(EPressureChannel Channel) const
{
	const int32 TargetIndex = static_cast<int32>(Channel);
	for (const FPressureChannelConfig& Config : Channels)
	{
		if (Config.Channel == Channel)
		{
			return Config;
		}
	}

	// 没配就退回内置默认值（保证下标有效）
	const TArray<FPressureChannelConfig>& Defaults = GetDefaultChannelConfigs();
	if (Defaults.IsValidIndex(TargetIndex))
	{
		return Defaults[TargetIndex];
	}
	return Defaults[0];
}

const FPressureBand* UPressureProfile::GetBand(int32 Index) const
{
	return Bands.IsValidIndex(Index) ? &Bands[Index] : nullptr;
}

void UPressureProfile::SortBands()
{
	Bands.Sort([](const FPressureBand& A, const FPressureBand& B)
	{
		return A.EnterThreshold < B.EnterThreshold;
	});
}

void UPressureProfile::BuildHysteresisBands(TArray<PressureMath::FHysteresisBand>& OutBands) const
{
	OutBands.Reset();
	OutBands.Reserve(Bands.Num());
	for (const FPressureBand& Band : Bands)
	{
		PressureMath::FHysteresisBand Entry;
		Entry.EnterThreshold = FMath::Clamp(Band.EnterThreshold, 0.0f, 1.0f);
		Entry.ExitThreshold = FMath::Clamp(Band.ExitThreshold, -1.0f, 1.0f);
		OutBands.Add(Entry);
	}
}

void UPressureProfile::EnsureDefaultBandTags()
{
	// 只给"确实带着默认阈值"的档位补 tag，避免覆盖策划手工配的标签
	static const TCHAR* DefaultTags[] =
	{
		TEXT("Pressure.Band.Low"),
		TEXT("Pressure.Band.Mid"),
		TEXT("Pressure.Band.High")
	};
	const int32 NumDefaultTags = UE_ARRAY_COUNT(DefaultTags);

	for (int32 Index = 0; Index < Bands.Num(); ++Index)
	{
		if (Bands[Index].BandTag.IsValid() || Index >= NumDefaultTags)
		{
			continue;
		}
		Bands[Index].BandTag = FGameplayTag::RequestGameplayTag(FName(DefaultTags[Index]), /*ErrorIfNotFound*/ false);
	}
}

void UPressureProfile::PostLoad()
{
	Super::PostLoad();

	// 资产载入后保证：档位升序（SelectBand 的前提）、没配 tag 的档位有兜底标签
	SortBands();
	EnsureDefaultBandTags();
}
