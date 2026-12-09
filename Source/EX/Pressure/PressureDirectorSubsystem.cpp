// Copyright Epic Games, Inc. All Rights Reserved.

#include "PressureDirectorSubsystem.h"

#include "PressureProfile.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

DEFINE_LOG_CATEGORY_STATIC(LogPressureDirector, Log, All);

namespace
{
	/** 单帧最大可信步长：卡帧/断点回来时不要把 EMA 一步冲到位 */
	constexpr float MaxTickDeltaSeconds = 0.25f;

	/** 屏幕调试文字用的键，避免每帧堆叠 */
	constexpr int32 DebugMessageKeyBase = 0x50525000;
}

// ---------------------------------------------------------------------------
// 生命周期
// ---------------------------------------------------------------------------

UPressureDirectorSubsystem::UPressureDirectorSubsystem()
{
}

bool UPressureDirectorSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	// 只在 Game / PIE / GamePreview 世界创建；编辑器预览世界不需要这个子系统
	const UWorld* World = Cast<UWorld>(Outer);
	return World != nullptr && World->IsGameWorld();
}

void UPressureDirectorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	EnsureProfile();

	// UWorldSubsystem 本身不带 Tick，这里挂到 Core 的 FTSTicker 上：
	//   * 0.0f 表示"下一帧开始"，之后每帧一次；
	//   * 返回 true 自动续期，返回 false 自注销。
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UPressureDirectorSubsystem::TickDirector), 0.0f);

	UE_LOG(LogPressureDirector, Log, TEXT("PressureDirector 已启动（Bands=%d, N0=%.1f, MaxDelta=%.2f/s）"),
		CachedHysteresis.Num(),
		Profile ? Profile->ConfidenceN0 : 0.0f,
		Profile ? Profile->MaxTensionDeltaPerSecond : 0.0f);
}

void UPressureDirectorSubsystem::Deinitialize()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickHandle);
		TickHandle.Reset();
	}

	Entries.Reset();
	CachedHysteresis.Reset();

	Super::Deinitialize();
}

UPressureDirectorSubsystem* UPressureDirectorSubsystem::Get(const UObject* WorldContextObject)
{
	if (WorldContextObject == nullptr || GEngine == nullptr)
	{
		return nullptr;
	}

	const UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull);
	return World ? World->GetSubsystem<UPressureDirectorSubsystem>() : nullptr;
}

// ---------------------------------------------------------------------------
// 配置
// ---------------------------------------------------------------------------

void UPressureDirectorSubsystem::EnsureProfile()
{
	if (Profile == nullptr)
	{
		// 没有配 DataAsset 时用瞬态默认对象，保证系统开箱即跑（默认响应=单位阵）
		Profile = NewObject<UPressureProfile>(this, TEXT("PressureTransientProfile"));
	}

	Profile->SortBands();
	Profile->EnsureDefaultBandTags();
	RebuildHysteresisCache();
}

void UPressureDirectorSubsystem::SetProfile(UPressureProfile* InProfile)
{
	Profile = InProfile;
	EnsureProfile();

	// 通道配置可能整体换了，重建所有被追踪玩家的通道
	for (FPressureTrackedEntry& Entry : Entries)
	{
		RebuildChannels(Entry.State);
	}

	// 档位下标可能越界，夹一下
	const int32 MaxBandIndex = FMath::Max(CachedHysteresis.Num() - 1, 0);
	for (FPressureTrackedEntry& Entry : Entries)
	{
		Entry.State.BandIndex = FMath::Clamp(Entry.State.BandIndex, 0, MaxBandIndex);
		Entry.PreviousBandIndex = Entry.State.BandIndex;
	}
}

UPressureProfile* UPressureDirectorSubsystem::GetProfile() const
{
	return Profile;
}

void UPressureDirectorSubsystem::RebuildHysteresisCache()
{
	CachedHysteresis.Reset();
	if (Profile)
	{
		Profile->BuildHysteresisBands(CachedHysteresis);
	}

	// 完全没有档位时，给一条"永远 0 档"的兜底，避免 SelectBand 拿空指针
	if (CachedHysteresis.Num() == 0)
	{
		PressureMath::FHysteresisBand Fallback;
		Fallback.EnterThreshold = 0.0f;
		Fallback.ExitThreshold = 0.0f;
		CachedHysteresis.Add(Fallback);
	}
}

// ---------------------------------------------------------------------------
// 追踪注册
// ---------------------------------------------------------------------------

void UPressureDirectorSubsystem::RegisterTrackedPawn(APawn* TrackedPawn)
{
	if (TrackedPawn == nullptr || FindEntry(TrackedPawn) != nullptr)
	{
		return;
	}

	EnsureProfile();

	FPressureTrackedEntry Entry;
	Entry.Pawn = TrackedPawn;
	Entry.State.Clock = 0.0f;
	Entry.State.Tension = 0.5f;
	Entry.State.RawTension = 0.5f;
	Entry.State.Confidence = 0.0f;
	Entry.State.TotalSamples = 0;
	Entry.State.BandIndex = 0;
	Entry.PreviousBandIndex = 0;

	RebuildChannels(Entry.State);
	EvaluateResponse(Entry);

	Entries.Add(MoveTemp(Entry));

	UE_LOG(LogPressureDirector, Log, TEXT("注册被追踪玩家：%s（当前 %d 个）"),
		*GetNameSafe(TrackedPawn), Entries.Num());
}

void UPressureDirectorSubsystem::UnregisterTrackedPawn(APawn* TrackedPawn)
{
	const int32 Index = Entries.IndexOfByPredicate([TrackedPawn](const FPressureTrackedEntry& Entry)
	{
		return Entry.Pawn.Get() == TrackedPawn;
	});

	if (Index != INDEX_NONE)
	{
		Entries.RemoveAtSwap(Index);
	}
}

bool UPressureDirectorSubsystem::IsTracked(const APawn* TrackedPawn) const
{
	return FindEntry(TrackedPawn) != nullptr;
}

APawn* UPressureDirectorSubsystem::GetPrimaryTrackedPawn() const
{
	for (const FPressureTrackedEntry& Entry : Entries)
	{
		if (APawn* Pawn = Entry.Pawn.Get())
		{
			return Pawn;
		}
	}
	return nullptr;
}

// ---------------------------------------------------------------------------
// 输入
// ---------------------------------------------------------------------------

bool UPressureDirectorSubsystem::PushEvent(APawn* TrackedPawn, const FPressureEvent& Event)
{
	FPressureTrackedEntry* Entry = FindEntry(TrackedPawn);
	if (Entry == nullptr)
	{
		return false;
	}

	WriteEventToChannels(Entry->State, Event);

	// 只有真实事件计入置信度：采样通道（血量/无伤）不参与，否则 C 会虚假饱和
	Entry->State.TotalSamples = Entry->State.TotalSamples + 1;

	return true;
}

bool UPressureDirectorSubsystem::PushChannelSample(APawn* TrackedPawn, EPressureChannel InChannel, float Value)
{
	FPressureTrackedEntry* Entry = FindEntry(TrackedPawn);
	if (Entry == nullptr)
	{
		return false;
	}

	FPressureChannel* Channel = Entry->State.FindChannelMutable(InChannel);
	if (Channel == nullptr)
	{
		return false;
	}

	// 采样通道直接覆盖 Raw（不做 max 累计），否则"无伤时长"永远涨不回去
	Channel->Raw = PressureMath::Clamp01(Value);
	Channel->LastWriteTime = Entry->State.Clock;

	return true;
}

void UPressureDirectorSubsystem::WriteEventToChannels(FPressureState& State, const FPressureEvent& Event)
{
	PressureMath::FChannelWrite Writes[PressureMath::MaxWritesPerEvent];
	const int32 NumWrites = PressureMath::GetEventWrites(Event.EventType, Writes, PressureMath::MaxWritesPerEvent);
	const float Magnitude = FMath::Clamp(Event.Magnitude, 0.0f, 1.0f);

	for (int32 Index = 0; Index < NumWrites; ++Index)
	{
		FPressureChannel* Channel = State.FindChannelMutable(Writes[Index].Channel);
		if (Channel == nullptr)
		{
			continue;
		}

		if (Writes[Index].Target <= 0.0f)
		{
			// 归零类写入（挥空 / 断连 / 受击清空无伤）：立刻清零，交给 DecayTau 慢慢淡出
			Channel->Raw = 0.0f;
		}
		else
		{
			// 抬升类写入：取 max，连击不会把通道叠到 >1，Magnitude 决定抬多高
			const float Target = PressureMath::Clamp01(Writes[Index].Target * Channel->Gain * Magnitude);
			Channel->Raw = FMath::Max(Channel->Raw, Target);
		}

		Channel->LastWriteTime = State.Clock;
		Channel->SampleCount = Channel->SampleCount + 1;
	}
}

// ---------------------------------------------------------------------------
// 查询
// ---------------------------------------------------------------------------

const FPressureState* UPressureDirectorSubsystem::GetState(const APawn* TrackedPawn) const
{
	const FPressureTrackedEntry* Entry = FindEntry(TrackedPawn);
	return Entry ? &Entry->State : nullptr;
}

const FPressureResponse* UPressureDirectorSubsystem::GetResponse(const APawn* TrackedPawn) const
{
	const FPressureTrackedEntry* Entry = FindEntry(TrackedPawn);
	return Entry ? &Entry->Response : nullptr;
}

bool UPressureDirectorSubsystem::TryGetState(APawn* TrackedPawn, FPressureState& OutState) const
{
	const FPressureState* State = GetState(TrackedPawn);
	if (State == nullptr)
	{
		return false;
	}

	OutState = *State;
	return true;
}

FPressureResponse UPressureDirectorSubsystem::GetResponseFor(APawn* TrackedPawn) const
{
	const FPressureResponse* Response = GetResponse(TrackedPawn);
	return Response ? *Response : FPressureResponse();
}

// ---------------------------------------------------------------------------
// 调试
// ---------------------------------------------------------------------------

void UPressureDirectorSubsystem::SetTensionOverride(bool bEnable, float Tension)
{
	bOverrideTension = bEnable;
	OverrideTension = PressureMath::Clamp01(Tension);
	UE_LOG(LogPressureDirector, Log, TEXT("Tension 强制：%s (%.3f)"),
		bEnable ? TEXT("开") : TEXT("关"), OverrideTension);
}

void UPressureDirectorSubsystem::SetDominanceOverride(bool bEnable, float Value)
{
	bOverrideDominance = bEnable;
	OverrideDominance = PressureMath::Clamp01(Value);
	UE_LOG(LogPressureDirector, Log, TEXT("Dominance 强制：%s (%.3f)"),
		bEnable ? TEXT("开") : TEXT("关"), OverrideDominance);
}

void UPressureDirectorSubsystem::SetStrainOverride(bool bEnable, float Value)
{
	bOverrideStrain = bEnable;
	OverrideStrain = PressureMath::Clamp01(Value);
	UE_LOG(LogPressureDirector, Log, TEXT("Strain 强制：%s (%.3f)"),
		bEnable ? TEXT("开") : TEXT("关"), OverrideStrain);
}

void UPressureDirectorSubsystem::SetTensionLocked(bool bLocked)
{
	bTensionLocked = bLocked;
	UE_LOG(LogPressureDirector, Log, TEXT("Tension 冻结：%s"), bLocked ? TEXT("开") : TEXT("关"));
}

void UPressureDirectorSubsystem::SetDebugEnabled(bool bEnabled)
{
	bDebugEnabled = bEnabled;
}

FString UPressureDirectorSubsystem::BuildDebugString() const
{
	FString Output;

	Output += FString::Printf(TEXT("[PressureDirector] tracked=%d  bands=%d  profile=%s\n"),
		Entries.Num(),
		CachedHysteresis.Num(),
		Profile ? *Profile->GetName() : TEXT("<none>"));

	for (const FPressureTrackedEntry& Entry : Entries)
	{
		const FPressureState& State = Entry.State;
		const FPressureBand* Band = Profile ? Profile->GetBand(State.BandIndex) : nullptr;
		const FString BandName = Band && Band->BandTag.IsValid()
			? Band->BandTag.ToString()
			: FString::Printf(TEXT("Band#%d"), State.BandIndex);

		Output += FString::Printf(TEXT("  %s  D=%.3f S=%.3f T=%.3f(raw %.3f) C=%.3f N=%d  %s%s\n"),
			*GetNameSafe(Entry.Pawn.Get()),
			State.Dominance,
			State.Strain,
			State.Tension,
			State.RawTension,
			State.Confidence,
			State.TotalSamples,
			*BandName,
			bTensionLocked ? TEXT(" [LOCKED]") : TEXT(""));

		FString ChannelLine = TEXT("    ");
		for (const FPressureChannel& Channel : State.Channels)
		{
			ChannelLine += FString::Printf(TEXT("%s=%.2f "), PressureMath::GetChannelName(Channel.Channel), Channel.Value);
		}
		Output += ChannelLine + TEXT("\n");

		Output += FString::Printf(TEXT("    %s\n"), *Entry.Response.ToCompactString());
	}

	return Output;
}

void UPressureDirectorSubsystem::DumpToLog() const
{
	UE_LOG(LogPressureDirector, Log, TEXT("\n%s"), *BuildDebugString());
}

void UPressureDirectorSubsystem::DrawDebugText() const
{
	if (GEngine == nullptr)
	{
		return;
	}

	TArray<FString> Lines;
	BuildDebugString().ParseIntoArrayLines(Lines, /*bCullEmpty*/ false);

	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FColor Color = (Index == 0) ? FColor::Cyan : FColor::White;
		// TimeToDisplay = 0 表示"本帧有效"，配合固定 Key 每帧覆盖，不会在屏幕上堆叠
		GEngine->AddOnScreenDebugMessage(DebugMessageKeyBase + Index, 0.0f, Color, Lines[Index]);
	}
}

// ---------------------------------------------------------------------------
// 每帧推进
// ---------------------------------------------------------------------------

bool UPressureDirectorSubsystem::TickDirector(float DeltaTime)
{
	const UWorld* World = GetWorld();
	if (World == nullptr || !World->IsGameWorld())
	{
		// 世界没了，自注销（Deinitialize 里也会 RemoveTicker，这里只是兜底）
		return false;
	}

	// 暂停时完全不推进：否则 delta 会把 EMA 拉平
	if (World->IsPaused())
	{
		return true;
	}

	const float DeltaSeconds = FMath::Clamp(DeltaTime, 0.0f, MaxTickDeltaSeconds);

	// 清理被销毁的 Pawn（RemoveAtSwap 从后往前删是安全的）
	for (int32 Index = Entries.Num() - 1; Index >= 0; --Index)
	{
		if (!IsValid(Entries[Index].Pawn))
		{
			Entries.RemoveAtSwap(Index);
		}
	}

	if (Entries.Num() == 0)
	{
		return true;
	}

	EnsureProfile();

	for (FPressureTrackedEntry& Entry : Entries)
	{
		TickEntry(Entry, DeltaSeconds);
	}

	if (bDebugEnabled)
	{
		DrawDebugText();
	}

	return true;
}

void UPressureDirectorSubsystem::TickEntry(FPressureTrackedEntry& Entry, float DeltaSeconds)
{
	const UPressureProfile* ActiveProfile = GetProfile();
	if (ActiveProfile == nullptr)
	{
		return;
	}

	FPressureState& State = Entry.State;
	State.Clock += DeltaSeconds;

	// --- 1) 通道平滑：Raw 先按 DecayTau 回落，Value 再对 Raw 做 EMA ---
	for (FPressureChannel& Channel : State.Channels)
	{
		Channel.Raw = PressureMath::DecayStep(Channel.Raw, DeltaSeconds, Channel.DecayTau);
		Channel.Value = PressureMath::EmaStep(Channel.Value, Channel.Raw, DeltaSeconds, Channel.Tau);
	}

	// --- 2) 聚合 D / S ---
	const float Dominance = bOverrideDominance
		? OverrideDominance
		: PressureMath::WeightedMean(State.Channels.GetData(), State.Channels.Num(), EPressureSide::Dominance);

	const float Strain = bOverrideStrain
		? OverrideStrain
		: PressureMath::WeightedMean(State.Channels.GetData(), State.Channels.Num(), EPressureSide::Strain);

	State.Dominance = PressureMath::Clamp01(Dominance);
	State.Strain = PressureMath::Clamp01(Strain);

	// --- 3) Tension：公式值 -> 限速 -> (可选) 冻结 ---
	State.RawTension = bOverrideTension
		? OverrideTension
		: PressureMath::ComputeTension(State.Dominance, State.Strain);

	if (!bTensionLocked)
	{
		State.Tension = PressureMath::RateLimit(
			State.Tension, State.RawTension, ActiveProfile->MaxTensionDeltaPerSecond, DeltaSeconds);
		State.Tension = PressureMath::Clamp01(State.Tension);
	}

	// --- 4) 置信度 ---
	State.Confidence = PressureMath::ComputeConfidence(State.TotalSamples, ActiveProfile->ConfidenceN0);

	// --- 5) 档位：带滞回，避免在阈值附近抖动 ---
	const int32 NewBandIndex = PressureMath::SelectBand(
		Entry.PreviousBandIndex,
		State.Tension,
		CachedHysteresis.GetData(),
		CachedHysteresis.Num());

	if (NewBandIndex != Entry.PreviousBandIndex)
	{
		const int32 OldBandIndex = Entry.PreviousBandIndex;
		Entry.PreviousBandIndex = NewBandIndex;
		State.BandIndex = NewBandIndex;

		// 广播给订阅者（UI / AI 分支 / 音效）
		OnPressureBandChanged.Broadcast(Entry.Pawn.Get(), NewBandIndex, OldBandIndex);
	}
	else
	{
		State.BandIndex = NewBandIndex;
	}

	// 档位标签每帧对齐（首次注册时也保证有值）
	if (const FPressureBand* CurrentBand = ActiveProfile->GetBand(State.BandIndex))
	{
		State.BandTag = CurrentBand->BandTag;
	}

	// --- 6) 响应 ---
	EvaluateResponse(Entry);
}

void UPressureDirectorSubsystem::EvaluateResponse(FPressureTrackedEntry& Entry) const
{
	const UPressureProfile* ActiveProfile = GetProfile();
	const FPressureResponse Defaults = ActiveProfile ? ActiveProfile->DefaultResponse : FPressureResponse();

	FPressureResponse Computed = Defaults;
	if (const FPressureBand* Band = ActiveProfile ? ActiveProfile->GetBand(Entry.State.BandIndex) : nullptr)
	{
		// 曲线 X = Tension，缺曲线时用 Defaults 补齐；再乘档位整体缩放
		Computed = Band->Curves.Evaluate(Entry.State.Tension, Defaults);
		Computed.MultiplyBy(Band->BandScale);
	}

	// 低置信度时向默认值插值：刚进关的 5 秒不该突然变成"读招大师"
	Computed.LerpTo(Defaults, 1.0f - Entry.State.Confidence);

	Computed.BandIndex = Entry.State.BandIndex;
	Computed.Confidence = Entry.State.Confidence;
	Computed.BandTag = Entry.State.BandTag;

	Entry.Response = Computed;
}

void UPressureDirectorSubsystem::RebuildChannels(FPressureState& State) const
{
	const UPressureProfile* ActiveProfile = GetProfile();

	State.Channels.Reset();
	State.Channels.Reserve(PressureMath::NumChannels);

	for (int32 Index = 0; Index < PressureMath::NumChannels; ++Index)
	{
		const EPressureChannel ChannelId = static_cast<EPressureChannel>(Index);

		FPressureChannel Channel;
		Channel.Channel = ChannelId;
		Channel.Side = PressureMath::GetChannelSide(ChannelId);

		if (ActiveProfile)
		{
			const FPressureChannelConfig& Config = ActiveProfile->GetChannelConfig(ChannelId);
			Channel.Weight = Config.Weight;
			Channel.Tau = FMath::Max(Config.Tau, PressureMath::MinDeltaSeconds);
			Channel.DecayTau = FMath::Max(Config.DecayTau, PressureMath::MinDeltaSeconds);
			Channel.Gain = FMath::Max(Config.Gain, 0.0f);
			Channel.bSampled = Config.bSampled;
		}

		State.Channels.Add(Channel);
	}
}

// ---------------------------------------------------------------------------
// 查找
// ---------------------------------------------------------------------------

FPressureTrackedEntry* UPressureDirectorSubsystem::FindEntry(const APawn* TrackedPawn)
{
	if (TrackedPawn == nullptr)
	{
		return nullptr;
	}

	for (FPressureTrackedEntry& Entry : Entries)
	{
		if (Entry.Pawn.Get() == TrackedPawn)
		{
			return &Entry;
		}
	}
	return nullptr;
}

const FPressureTrackedEntry* UPressureDirectorSubsystem::FindEntry(const APawn* TrackedPawn) const
{
	if (TrackedPawn == nullptr)
	{
		return nullptr;
	}

	for (const FPressureTrackedEntry& Entry : Entries)
	{
		if (Entry.Pawn.Get() == TrackedPawn)
		{
			return &Entry;
		}
	}
	return nullptr;
}
