// Feel Lab — 手感录制实现
#include "Feel/Core/FeelRecordSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"

#include "Feel/FeelTypes.h"
#include "Feel/Core/FeelTuningSubsystem.h"

UFeelRecordSubsystem* UFeelRecordSubsystem::Get(const UObject* WorldContext)
{
	if (!WorldContext || !GEngine)
	{
		return nullptr;
	}
	if (const UWorld* World = GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::ReturnNull))
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			return GameInstance->GetSubsystem<UFeelRecordSubsystem>();
		}
	}
	return nullptr;
}

FString UFeelRecordSubsystem::MakeFileName(const FString& Extension) const
{
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("FeelLogs"));
	IPlatformFile& FileSystem = FPlatformFileManager::Get().GetPlatformFile();
	FileSystem.CreateDirectoryTree(*Dir);

	const FString SafeLabel = Label.IsEmpty() ? TEXT("session") : Label;
	return FPaths::Combine(Dir, FString::Printf(TEXT("%s_%s.%s"), *SafeLabel, *StartedAt, *Extension));
}

void UFeelRecordSubsystem::Start(const FString& InLabel)
{
	Label = InLabel;
	StartedAt = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
	JsonLines.Reset();
	Counters.Reset();
	Accumulators.Reset();
	bRecording = true;

	// 头部：把当时的参数一起记下来，comparison 才有意义
	JsonLines.Add(FString::Printf(TEXT("{\"type\":\"header\",\"label\":\"%s\",\"time\":\"%s\""), *Label, *StartedAt));

	if (UFeelTuningSubsystem* Tuning = UFeelTuningSubsystem::Get(this))
	{
		for (const TPair<FString, FString>& Item : Tuning->ListParameters())
		{
			JsonLines.Add(FString::Printf(TEXT("{\"type\":\"tuning\",\"key\":\"%s\",\"value\":\"%s\"}"), *Item.Key, *Item.Value));
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelRecord] 开始录制：%s（%s）"), *Label, *StartedAt);
}

void UFeelRecordSubsystem::LogEvent(const FString& Category, const FString& Detail)
{
	if (!bRecording)
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	JsonLines.Add(FString::Printf(
		TEXT("{\"type\":\"event\",\"t\":%.4f,\"cat\":\"%s\",\"detail\":\"%s\"}"),
		Now, *Category, *Detail));

	Counters.FindOrAdd(Category) += 1;
}

void UFeelRecordSubsystem::LogFrame(int32 Frame, const FString& State)
{
	if (!bRecording)
	{
		return;
	}

	JsonLines.Add(FString::Printf(TEXT("{\"type\":\"frame\",\"frame\":%d,\"state\":\"%s\"}"), Frame, *State));
	Counters.FindOrAdd(TEXT("FrameSamples")) += 1;
}

void UFeelRecordSubsystem::LogMetric(const FString& Key, float Value)
{
	if (!bRecording)
	{
		return;
	}

	Accumulators.FindOrAdd(Key) += Value;
	Counters.FindOrAdd(Key + TEXT(".count")) += 1;

	JsonLines.Add(FString::Printf(TEXT("{\"type\":\"metric\",\"key\":\"%s\",\"value\":%.4f}"), *Key, Value));
}

void UFeelRecordSubsystem::Stop()
{
	if (!bRecording)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelRecord] 当前没有在录制"));
		return;
	}

	Flush();
	bRecording = false;
}

void UFeelRecordSubsystem::Flush()
{
	// ① 明细 json：一行一条，便于 grep 与脚本处理
	const FString JsonPath = MakeFileName(TEXT("json"));
	FString JsonText = FString::Join(JsonLines, TEXT("\n"));
	FFileHelper::SaveStringToFile(JsonText, *JsonPath);

	// ② summary：key=value，供 Feel.Compare 直接对照
	TArray<FString> Summary;
	Summary.Add(FString::Printf(TEXT("label=%s"), *Label));
	Summary.Add(FString::Printf(TEXT("started=%s"), *StartedAt));

	if (UFeelTuningSubsystem* Tuning = UFeelTuningSubsystem::Get(this))
	{
		for (const TPair<FString, FString>& Item : Tuning->ListParameters())
		{
			Summary.Add(FString::Printf(TEXT("tuning.%s=%s"), *Item.Key, *Item.Value));
		}
	}

	for (const TPair<FString, int32>& Counter : Counters)
	{
		Summary.Add(FString::Printf(TEXT("count.%s=%d"), *Counter.Key, Counter.Value));
	}

	for (const TPair<FString, float>& Accumulator : Accumulators)
	{
		const int32 Count = Counters.FindRef(Accumulator.Key + TEXT(".count"));
		const float Average = Count > 0 ? Accumulator.Value / Count : 0.f;
		Summary.Add(FString::Printf(TEXT("avg.%s=%.2f"), *Accumulator.Key, Average));
	}

	const FString SummaryPath = MakeFileName(TEXT("summary.txt"));
	FFileHelper::SaveStringToFile(FString::Join(Summary, TEXT("\n")), *SummaryPath);

	UE_LOG(LogFeel, Display, TEXT("[FeelRecord] 已保存：%s"), *JsonPath);
	UE_LOG(LogFeel, Display, TEXT("[FeelRecord] 汇总：%s"), *SummaryPath);
}
