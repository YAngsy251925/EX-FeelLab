// Feel Lab — 手感录制
//
// 目的：把「手感」变成可比较的数据。录一次 = 一份 json（逐帧事件）+ 一份 summary（可比指标）。
// 两次录制之间用 Feel.Compare 直接出对照表，替代"凭感觉说哪版好"。
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "FeelRecordSubsystem.generated.h"

UCLASS()
class EX_API UFeelRecordSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UFeelRecordSubsystem* Get(const UObject* WorldContext);

	void Start(const FString& Label);
	void Stop();

	bool IsRecording() const { return bRecording; }
	const FString& GetCurrentLabel() const { return Label; }

	/** 通用事件（招式开始/结束、输入仲裁、顿帧…） */
	void LogEvent(const FString& Category, const FString& Detail);

	/** 逐帧窗口状态 */
	void LogFrame(int32 Frame, const FString& State);

	/** 数值型指标（用于 summary 汇总） */
	void LogMetric(const FString& Key, float Value);

private:
	bool bRecording = false;
	FString Label;
	FString StartedAt;
	TArray<FString> JsonLines;

	/** 计数 / 数值累积 */
	TMap<FString, int32> Counters;
	TMap<FString, float> Accumulators;

	FString MakeFileName(const FString& Extension) const;
	void Flush();
};
