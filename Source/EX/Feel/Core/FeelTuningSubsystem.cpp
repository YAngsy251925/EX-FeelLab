// Feel Lab — 运行时调参层实现
#include "Feel/Core/FeelTuningSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

#include "Feel/FeelTypes.h"

UFeelTuningSubsystem* UFeelTuningSubsystem::Get(const UObject* WorldContext)
{
	if (!WorldContext)
	{
		return nullptr;
	}

	if (const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull) : nullptr)
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			return GameInstance->GetSubsystem<UFeelTuningSubsystem>();
		}
	}
	return nullptr;
}

void UFeelTuningSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LoadFromIni();

	UE_LOG(LogFeel, Display,
		TEXT("[FeelTuning] 已初始化：顿帧=%.1f ms（=%d 帧@60，启用=%d） 自动触发=%d"),
		Tuning.HitstopMs, Feel::Hitstop::MsToFrames(Tuning.HitstopMs),
		Tuning.bEnableHitstop ? 1 : 0, Tuning.bAutoHitstopOnActive ? 1 : 0);
}

void UFeelTuningSubsystem::LoadFromIni()
{
	// [FeelLab] 段可覆盖默认值，便于不同项目/构建使用不同手感基线
	GConfig->GetFloat(TEXT("FeelLab"), TEXT("HitstopMs"), Tuning.HitstopMs, GGameIni);

	// 帧是唯一真值：ini 里写了 HitstopFrames 就以它为准（-1 = 用招式数据）
	int32 IniFrames = -1;
	if (GConfig->GetInt(TEXT("FeelLab"), TEXT("HitstopFrames"), IniFrames, GGameIni))
	{
		Tuning.HitstopFramesOverride = FMath::Clamp(IniFrames, -1, 30);
		if (Tuning.HitstopFramesOverride >= 0)
		{
			Tuning.HitstopMs = Feel::Hitstop::FramesToMs(Tuning.HitstopFramesOverride);
		}
	}
	GConfig->GetBool(TEXT("FeelLab"), TEXT("EnableHitstop"), Tuning.bEnableHitstop, GGameIni);
	GConfig->GetInt(TEXT("FeelLab"), TEXT("MaxBufferFrames"), Tuning.MaxBufferFrames, GGameIni);
	GConfig->GetFloat(TEXT("FeelLab"), TEXT("PreInputBufferSeconds"), Tuning.PreInputBufferSeconds, GGameIni);
	GConfig->GetBool(TEXT("FeelLab"), TEXT("AutoHitstopOnActive"), Tuning.bAutoHitstopOnActive, GGameIni);
	GConfig->GetBool(TEXT("FeelLab"), TEXT("ShowDebugPanel"), Tuning.bShowDebugPanel, GGameIni);
}

void UFeelTuningSubsystem::BroadcastChanged()
{
	OnTuningChanged.Broadcast();
}

bool UFeelTuningSubsystem::SetByName(const FString& Key, const FString& Value)
{
	const FString K = Key.ToLower();
	bool bOk = false;

	if (K == TEXT("hitstop") || K == TEXT("hitstopms"))
	{
		Tuning.HitstopMs = FMath::Clamp(FCString::Atof(*Value), 0.f, 400.f);
		// 帧是唯一真值：毫秒只是输入方式，立刻换算；不是整数帧就告警
		Tuning.HitstopFramesOverride = Feel::Hitstop::MsToFrames(Tuning.HitstopMs);
		if (!Feel::Hitstop::IsFrameMultiple(Tuning.HitstopMs))
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelTuning] %.1f ms 不是 60Hz 整数帧 → 按 %d 帧（%.1f ms）生效"),
				Tuning.HitstopMs, Tuning.HitstopFramesOverride,
				Feel::Hitstop::FramesToMs(Tuning.HitstopFramesOverride));
		}
		bOk = true;
	}
	else if (K == TEXT("hitstopframes"))
	{
		Tuning.HitstopFramesOverride = FMath::Clamp(FCString::Atoi(*Value), 0, 30);
		Tuning.HitstopMs = Feel::Hitstop::FramesToMs(Tuning.HitstopFramesOverride);
		bOk = true;
	}
	else if (K == TEXT("hitstopframe") || K == TEXT("hitstopframeoverride"))
	{
		Tuning.HitstopFrameOverride = FMath::Clamp(FCString::Atoi(*Value), -1, 600);
		bOk = true;
	}
	else if (K == TEXT("enablehitstop"))
	{
		Tuning.bEnableHitstop = FCString::ToBool(*Value) || Value == TEXT("1");
		bOk = true;
	}
	else if (K == TEXT("maxbufferframes"))
	{
		Tuning.MaxBufferFrames = FMath::Clamp(FCString::Atoi(*Value), 0, 60);
		bOk = true;
	}
	else if (K == TEXT("preinputbuffer") || K == TEXT("preinputbufferseconds"))
	{
		Tuning.PreInputBufferSeconds = FMath::Clamp(FCString::Atof(*Value), 0.f, 0.5f);
		bOk = true;
	}
	else if (K == TEXT("autohitstoponactive"))
	{
		Tuning.bAutoHitstopOnActive = FCString::ToBool(*Value) || Value == TEXT("1");
		bOk = true;
	}
	else if (K == TEXT("showdebugpanel"))
	{
		Tuning.bShowDebugPanel = FCString::ToBool(*Value) || Value == TEXT("1");
		bOk = true;
	}

	if (bOk)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelTuning] %s = %s"), *Key, *Value);
		BroadcastChanged();
	}
	else
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelTuning] 未知参数：%s"), *Key);
	}
	return bOk;
}

FString UFeelTuningSubsystem::GetByName(const FString& Key) const
{
	const FString K = Key.ToLower();
	if (K == TEXT("hitstop") || K == TEXT("hitstopms")) { return FString::SanitizeFloat(Tuning.HitstopMs); }
	if (K == TEXT("hitstopframes")) { return FString::FromInt(Tuning.HitstopFramesOverride); }
	if (K == TEXT("enablehitstop")) { return Tuning.bEnableHitstop ? TEXT("1") : TEXT("0"); }
	if (K == TEXT("hitstopframe") || K == TEXT("hitstopframeoverride")) { return FString::FromInt(Tuning.HitstopFrameOverride); }
	if (K == TEXT("maxbufferframes")) { return FString::FromInt(Tuning.MaxBufferFrames); }
	if (K == TEXT("preinputbuffer") || K == TEXT("preinputbufferseconds")) { return FString::SanitizeFloat(Tuning.PreInputBufferSeconds); }
	if (K == TEXT("autohitstoponactive")) { return Tuning.bAutoHitstopOnActive ? TEXT("1") : TEXT("0"); }
	if (K == TEXT("showdebugpanel")) { return Tuning.bShowDebugPanel ? TEXT("1") : TEXT("0"); }
	return FString();
}

TArray<TPair<FString, FString>> UFeelTuningSubsystem::ListParameters() const
{
	TArray<TPair<FString, FString>> Out;
	Out.Emplace(TEXT("HitstopMs"), FString::SanitizeFloat(Tuning.HitstopMs));
	Out.Emplace(TEXT("HitstopFrames"), FString::FromInt(Tuning.HitstopFramesOverride));
	Out.Emplace(TEXT("EnableHitstop"), Tuning.bEnableHitstop ? TEXT("1") : TEXT("0"));
	Out.Emplace(TEXT("MaxBufferFrames"), FString::FromInt(Tuning.MaxBufferFrames));
	Out.Emplace(TEXT("PreInputBufferSeconds"), FString::SanitizeFloat(Tuning.PreInputBufferSeconds));
	Out.Emplace(TEXT("HitstopFrame"), FString::FromInt(Tuning.HitstopFrameOverride));
	Out.Emplace(TEXT("AutoHitstopOnActive"), Tuning.bAutoHitstopOnActive ? TEXT("1") : TEXT("0"));
	return Out;
}
