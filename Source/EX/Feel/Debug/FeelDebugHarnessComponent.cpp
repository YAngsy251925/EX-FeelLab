// Feel Lab — 开发期调试与量化采集组件实现
#include "Feel/Debug/FeelDebugHarnessComponent.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Feel/Core/FeelMetrics.h"
#include "Feel/FeelTypes.h"

UFeelDebugHarnessComponent::UFeelDebugHarnessComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UFeelDebugHarnessComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	DestroyDebugCamera();
	Super::EndPlay(EndPlayReason);
}

FFeelCsvRow& UFeelDebugHarnessComponent::AddCsvRow(int32 Frame, const FString& MoveId, const FString& State, float FrameTimeMs)
{
	FFeelCsvRow Row;
	Row.Frame = Frame;
	Row.MoveId = MoveId;
	Row.State = State;
	Row.FrameTimeMs = FrameTimeMs;

	if (CsvRows.Num() >= MaxCsvRows)
	{
		CsvRows.RemoveAt(0, CsvRows.Num() - MaxCsvRows + 1);
	}
	return CsvRows.Add_GetRef(Row);
}

void UFeelDebugHarnessComponent::ResetCsv()
{
	CsvRows.Reset();
}

FString UFeelDebugHarnessComponent::DumpCsv(const FString& RunId) const
{
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("FeelLogs"));
	IFileManager::Get().MakeDirectory(*Dir, true);

	const FString SafeRun = RunId.IsEmpty() ? TEXT("run") : RunId;
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"));
	const FString Path = FPaths::Combine(Dir, FString::Printf(TEXT("feel_%s_%s.csv"), *SafeRun, *Stamp));

	TArray<FString> Lines;
	Lines.Reserve(CsvRows.Num() + 1);
	Lines.Add(TEXT("run_id,frame,move_id,state,input_to_logic_frames,cancel_error_frames,hitstop_frames,frame_time_ms"));

	TArray<float> LatencyFrames;
	TArray<float> CancelErrors;
	int32 MoveStarts = 0;

	for (const FFeelCsvRow& Row : CsvRows)
	{
		FString LatencyText;
		if (Row.InputToLogicFrames != INDEX_NONE)
		{
			LatencyText = FString::FromInt(Row.InputToLogicFrames);
			LatencyFrames.Add(static_cast<float>(Row.InputToLogicFrames));
			++MoveStarts;
		}

		FString CancelText;
		if (Row.CancelErrorFrames != INDEX_NONE)
		{
			CancelText = FString::FromInt(Row.CancelErrorFrames);
			CancelErrors.Add(static_cast<float>(Row.CancelErrorFrames));
		}

		Lines.Add(FString::Printf(TEXT("%s,%d,%s,%s,%s,%s,%d,%.2f"),
			*SafeRun, Row.Frame, *Row.MoveId, *Row.State,
			*LatencyText, *CancelText, Row.HitstopFrames, Row.FrameTimeMs));
	}

	if (!FFileHelper::SaveStringArrayToFile(Lines, *Path))
	{
		UE_LOG(LogFeel, Error, TEXT("[FeelCsv] 写文件失败：%s"), *Path);
		return FString();
	}

	const float P50 = FFeelTrace::Percentile(LatencyFrames, 0.5f);
	const float P95 = FFeelTrace::Percentile(LatencyFrames, 0.95f);

	float MaxLatency = 0.f;
	for (const float Value : LatencyFrames)
	{
		MaxLatency = FMath::Max(MaxLatency, Value);
	}

	float MaxCancelError = 0.f;
	int32 CancelOverThreshold = 0;
	for (const float Value : CancelErrors)
	{
		MaxCancelError = FMath::Max(MaxCancelError, FMath::Abs(Value));
		if (FMath::Abs(Value) > 1.f)
		{
			++CancelOverThreshold;
		}
	}

	const bool bA1Pass = (LatencyFrames.Num() > 0) && (P50 <= 2.f) && (P95 <= 3.f);
	const bool bA3Pass = (CancelErrors.Num() > 0) && (CancelOverThreshold == 0);

	UE_LOG(LogFeel, Display, TEXT("[FeelCsv] 写出 %s（CSV %d 行，招式起手 %d 次）"), *Path, CsvRows.Num(), MoveStarts);
	UE_LOG(LogFeel, Display, TEXT("[FeelCsv] A1 input_to_logic：样本 %d，P50 %.1f 帧，P95 %.1f 帧，最大 %.1f 帧 → %s"),
		LatencyFrames.Num(), P50, P95, MaxLatency, bA1Pass ? TEXT("PASS") : TEXT("未达标/无样本"));
	UE_LOG(LogFeel, Display, TEXT("[FeelCsv] A3 cancel_error：样本 %d，最大 %.1f 帧，超 1 帧 %d 次 → %s"),
		CancelErrors.Num(), MaxCancelError, CancelOverThreshold, bA3Pass ? TEXT("PASS") : TEXT("未达标/无样本"));

	return Path;
}

void UFeelDebugHarnessComponent::SpawnDebugCameraIfNeeded()
{
	UWorld* World = GetWorld();
	if (!World || DebugCamera)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	DebugCamera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, Params);
	if (!DebugCamera)
	{
		return;
	}
	DebugCamera->GetCameraComponent()->SetFieldOfView(55.f);

	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		PC->bAutoManageActiveCameraTarget = false;
		PC->SetViewTarget(DebugCamera);
	}
	UE_LOG(LogFeel, Display, TEXT("[FeelDebug] 调试相机已挂到角色侧后方（[FeelLab] DebugCam=1）"));
}

void UFeelDebugHarnessComponent::UpdateDebugCamera()
{
	if (!DebugCamera || !GetOwner())
	{
		return;
	}
	const FVector Base = GetOwner()->GetActorLocation();
	const FRotator Yaw(0.f, GetOwner()->GetActorRotation().Yaw, 0.f);
	const FVector Offset = Yaw.RotateVector(FVector(-320.f, 160.f, 150.f));
	const FVector CamLoc = Base + Offset;
	const FVector Target = Base + FVector(0.f, 0.f, 90.f);
	DebugCamera->SetActorLocationAndRotation(CamLoc, (Target - CamLoc).Rotation());
}

void UFeelDebugHarnessComponent::DestroyDebugCamera()
{
	if (DebugCamera)
	{
		DebugCamera->Destroy();
		DebugCamera = nullptr;
	}
}
