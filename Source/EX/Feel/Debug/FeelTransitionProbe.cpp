// Feel Lab — 过渡质量探针（实现）
#include "Feel/Debug/FeelTransitionProbe.h"
#include "Game/GameHelperStatics.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Feel/Core/FeelCombatComponent.h"
#include "Feel/Data/FeelTableRows.h"
#include "Feel/FeelTypes.h"

namespace
{
	constexpr float RadToDeg = 57.29577951308232f;

	/** 角度距离（度），0..180 */
	float QuatAngleDeg(const FQuat& A, const FQuat& B)
	{
		return A.AngularDistance(B) * RadToDeg;
	}

	/** 一帧里所有有效骨的平均姿势距离（相对基线） */
	float AveragePoseDist(const FFeelTransRow& Row)
	{
		float Sum = 0.f;
		int32 Count = 0;
		for (const FFeelBoneSample& Bone : Row.Bones)
		{
			if (Bone.bValid)
			{
				Sum += Bone.PoseDistDeg;
				++Count;
			}
		}
		return Count > 0 ? Sum / Count : 0.f;
	}
}

UFeelTransitionProbe::UFeelTransitionProbe()
{
	PrimaryComponentTick.bCanEverTick = true;
	// 动画求值在 PrePhysics 之后并行完成，这里取「本帧最终姿势」，避免读到上一帧
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;

	TrackedBones = {
		FName(TEXT("pelvis")),
		FName(TEXT("spine_03")),
		FName(TEXT("head")),
		FName(TEXT("hand_l")),
		FName(TEXT("hand_r")),
		FName(TEXT("foot_l")),
		FName(TEXT("foot_r")),
	};

	SlotName = FName(TEXT("DefaultSlot"));
	FootContactHeight = 3.f;
	MaxRows = 20000;
	bAutoStart = false;
}

void UFeelTransitionProbe::BeginPlay()
{
	Super::BeginPlay();

	if (bAutoStart)
	{
		StartCapture(TEXT("auto"));
	}
}

USkeletalMeshComponent* UFeelTransitionProbe::GetMesh() const
{
	if (const ACharacter* Character = Cast<ACharacter>(GetOwner()))
	{
		return Character->GetMesh();
	}
	return GetOwner() ? GetOwner()->FindComponentByClass<USkeletalMeshComponent>() : nullptr;
}

UAnimInstance* UFeelTransitionProbe::GetAnimInstance() const
{
	USkeletalMeshComponent* Mesh = GetMesh();
	return Mesh ? Mesh->GetAnimInstance() : nullptr;
}

int32 UFeelTransitionProbe::GetLogicFrame() const
{
	if (const UFeelCombatComponent* Combat = UGameHelperStatics::GetCombatComponent(GetOwner()))
	{
		return Combat->GetCurrentMoveFrame();
	}
	return INDEX_NONE;
}

void UFeelTransitionProbe::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (!bCapturing)
	{
		return;
	}
	Sample(DeltaTime);
}

void UFeelTransitionProbe::StartCapture(const FString& InLabel)
{
	Label = InLabel.IsEmpty() ? TEXT("run") : InLabel;
	Rows.Reset();
	MoveRecords.Reset();
	OpenRecord = FFeelMoveRecord();
	bRecordOpen = false;
	PrevPos.Reset();
	PrevVel.Reset();
	PrevRot.Reset();
	bHasPrev = false;
	bCapturing = true;
	PendingEvent.Reset();
	CaptureStartSeconds = FPlatformTime::Seconds();
	CaptureStartFrame = static_cast<int32>(GFrameCounter);

	if (BaselineRot.Num() == 0)
	{
		CaptureBaseline();
	}

	// 采集期间强制每帧刷新骨骼：否则编辑器失焦/窗口被遮挡时网格不更新，
	// 采样率会从 60 帧/秒掉到个位数，混合窗口只剩 1 帧样本（实测：in 1 帧 / out 0 帧 / D0 0°）。
	if (USkeletalMeshComponent* Mesh = GetMesh())
	{
		SavedAnimTickOption = Mesh->VisibilityBasedAnimTickOption;
		bSavedUpdateRateOptimizations = Mesh->bEnableUpdateRateOptimizations;
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Mesh->bEnableUpdateRateOptimizations = false;
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelTrans] 开始采集 %s（%d 根骨，槽位 %s）"),
		*Label, TrackedBones.Num(), *SlotName.ToString());
}

void UFeelTransitionProbe::StopCapture()
{
	if (!bCapturing)
	{
		return;
	}

	// 采集结束时如果还有一招没收尾（比如在收招中停止），也把它记下来
	FinalizeMoveRecord();
	bCapturing = false;

	// 还原骨骼刷新策略（探针不该永久改变角色的开销）
	if (USkeletalMeshComponent* Mesh = GetMesh())
	{
		Mesh->VisibilityBasedAnimTickOption = SavedAnimTickOption;
		Mesh->bEnableUpdateRateOptimizations = bSavedUpdateRateOptimizations;
	}

	// 汇总一次（Dump 用）
	MeasuredBlendFrames = -1.f;
	PeakAccel = 0.f;
	PeakAccelBone.Reset();
	PeakAngVel = 0.f;
	PeakAngVelBone.Reset();
	MeanSlide = 0.f;

	float FloatSlideSum = 0.f;
	int32 BlendFrames = 0;
	int32 MaxBlendRun = 0;
	int32 CurrentRun = 0;

	for (const FFeelTransRow& Row : Rows)
	{
		// blend 实测：slot 权重处于 (0,1) 之间的连续帧数
		if (Row.SlotWeight > 0.001f && Row.SlotWeight < 0.999f)
		{
			++BlendFrames;
			++CurrentRun;
			MaxBlendRun = FMath::Max(MaxBlendRun, CurrentRun);
		}
		else
		{
			CurrentRun = 0;
		}

		FloatSlideSum += FMath::Max(Row.SlideL, Row.SlideR);

		for (const FFeelBoneSample& Bone : Row.Bones)
		{
			if (!Bone.bValid)
			{
				continue;
			}
			const float Accel = Bone.LinAcc.Size();
			if (Accel > PeakAccel)
			{
				PeakAccel = Accel;
				PeakAccelBone = Bone.BoneName.ToString();
			}
			if (Bone.AngVelDeg > PeakAngVel)
			{
				PeakAngVel = Bone.AngVelDeg;
				PeakAngVelBone = Bone.BoneName.ToString();
			}
		}
	}

	MeasuredBlendFrames = static_cast<float>(MaxBlendRun);
	MeanSlide = Rows.Num() > 0 ? FloatSlideSum / Rows.Num() : 0.f;

	// 首尾姿势距离（相对基线）与时钟漂移
	auto AvgPoseDist = [](const FFeelTransRow& Row) -> float
	{
		float Sum = 0.f;
		int32 Count = 0;
		for (const FFeelBoneSample& Bone : Row.Bones)
		{
			if (Bone.bValid) { Sum += Bone.PoseDistDeg; ++Count; }
		}
		return Count > 0 ? Sum / Count : 0.f;
	};

	StartPoseDist = Rows.Num() > 0 ? AvgPoseDist(Rows[0]) : 0.f;
	EndPoseDist = Rows.Num() > 0 ? AvgPoseDist(Rows.Last()) : 0.f;

	ClockDriftMs = 0.f;
	for (int32 Index = Rows.Num() - 1; Index >= 0; --Index)
	{
		const FFeelTransRow& Row = Rows[Index];
		if (Row.MontagePos >= 0.f && Row.LogicFrame >= 0)
		{
			const float FrameRate = 30.f; // 兜底；精确值在 Dump 时用当前招式行覆盖
			ClockDriftMs = (Row.LogicFrame / FrameRate - Row.MontagePos) * 1000.f;
			break;
		}
	}

	UE_LOG(LogFeel, Display, TEXT("[FeelTrans] 停止采集 %s：%d 帧（平均脚滑 %.1f cm/s）"),
		*Label, Rows.Num(), MeanSlide);
}

void UFeelTransitionProbe::MarkEvent(const FString& Name)
{
	MarkEventInternal(Name);
}

void UFeelTransitionProbe::MarkEventInternal(const FString& Name)
{
	PendingEvent = Name;

	// 招式边界：开一条记录 / 收一条记录（只统计"采集期间"的招式）
	if (Name == TEXT("attack_start") || Name == TEXT("chain_start"))
	{
		FinalizeMoveRecord();

		FString MoveTag;
		if (const UFeelCombatComponent* Combat = UGameHelperStatics::GetCombatComponent(GetOwner()))
		{
			if (const FCombatMoveRow* Move = Combat->GetActiveMove())
			{
				MoveTag = Move->MoveTag.ToString();
			}
		}
		BeginMoveRecord(MoveTag);
	}
	else if (Name == TEXT("move_end"))
	{
		FinalizeMoveRecord();
	}
}

void UFeelTransitionProbe::BeginMoveRecord(const FString& MoveTag)
{
	OpenRecord = FFeelMoveRecord();
	OpenRecord.MoveTag = MoveTag.IsEmpty() ? TEXT("?") : MoveTag;
	OpenRecord.StartFrame = static_cast<int32>(GFrameCounter);
	OpenRecord.EndFrame = OpenRecord.StartFrame;
	OpenRecord.bValid = false;

	bRecordOpen = true;
	bRecordSeenFull = false;
	bRecordOutStarted = false;
	bRecordWasHitstop = false;
	RecordBlendInCount = 0;
	RecordBlendOutCount = 0;
	RecordSlideSum = 0.f;
	RecordSlideCount = 0;

	// A1 在这里取：ExecuteMove 已经把它写好了（连段时下一招会覆盖，所以不能等 Finalize）
	if (const UFeelCombatComponent* Combat = UGameHelperStatics::GetCombatComponent(GetOwner()))
	{
		OpenRecord.InputToLogicFrames = Combat->GetLastInputToLogicFrames();
	}
}

void UFeelTransitionProbe::AccumulateMoveRecord(const FFeelTransRow& Row)
{
	if (!bRecordOpen)
	{
		return;
	}

	++OpenRecord.Rows;
	OpenRecord.EndFrame = Row.Frame;

	// ---- blend 窗口（权重在 0/1 之间）----
	const float W = Row.SlotWeight;
	if (W > 0.001f && W < 0.999f && !bRecordSeenFull)
	{
		++RecordBlendInCount;
	}
	if (W >= 0.999f)
	{
		bRecordSeenFull = true;
		OpenRecord.BlendInFrames = FMath::Max(OpenRecord.BlendInFrames, RecordBlendInCount);
	}
	if (bRecordSeenFull && !bRecordOutStarted && W < 0.95f)
	{
		// blend-out 第一帧：此时还是完整的 montage 姿势，是真正的"跳变势能"
		bRecordOutStarted = true;
		OpenRecord.PoseDistAtBlendOut = AveragePoseDist(Row);
	}
	if (bRecordOutStarted)
	{
		++RecordBlendOutCount;
		if (W <= 0.001f)
		{
			OpenRecord.BlendOutFrames = RecordBlendOutCount;
		}
	}

	// ---- 峰值 / 脚滑：排除顿帧及其解冻边界帧（有限差分伪影）----
	const UFeelCombatComponent* Combat = UGameHelperStatics::GetCombatComponent(GetOwner());
	const bool bHitstop = Combat && Combat->IsInHitstop();
	const bool bSkip = bHitstop || bRecordWasHitstop;
	bRecordWasHitstop = bHitstop;

	if (!bSkip)
	{
		for (const FFeelBoneSample& Bone : Row.Bones)
		{
			if (!Bone.bValid)
			{
				continue;
			}
			if (Bone.AngVelDeg > OpenRecord.PeakAngVel)
			{
				OpenRecord.PeakAngVel = Bone.AngVelDeg;
				OpenRecord.PeakAngVelBone = Bone.BoneName;
			}
			const float Accel = Bone.LinAcc.Size();
			if (Accel > OpenRecord.PeakAccel)
			{
				OpenRecord.PeakAccel = Accel;
				OpenRecord.PeakAccelBone = Bone.BoneName;
			}
		}

		const float Slide = FMath::Max(Row.SlideL, Row.SlideR);
		RecordSlideSum += Slide;
		++RecordSlideCount;
		OpenRecord.PeakSlide = FMath::Max(OpenRecord.PeakSlide, Slide);
	}
}

void UFeelTransitionProbe::FinalizeMoveRecord()
{
	if (!bRecordOpen)
	{
		return;
	}
	bRecordOpen = false;

	OpenRecord.BlendInFrames = FMath::Max(OpenRecord.BlendInFrames, RecordBlendInCount);
	if (bRecordOutStarted)
	{
		OpenRecord.BlendOutFrames = FMath::Max(OpenRecord.BlendOutFrames, RecordBlendOutCount);
	}
	OpenRecord.MeanSlide = RecordSlideCount > 0 ? RecordSlideSum / RecordSlideCount : 0.f;
	OpenRecord.PoseDistAtEnd = Rows.Num() > 0 ? AveragePoseDist(Rows.Last()) : 0.f;

	if (const UFeelCombatComponent* Combat = UGameHelperStatics::GetCombatComponent(GetOwner()))
	{
		// 顿帧只有在这一招打到判定帧后才有值，所以在收尾时取
		OpenRecord.HitstopFrames = Combat->GetLastHitstopFrames();
	}

	OpenRecord.bValid = true;
	MoveRecords.Add(OpenRecord);
	if (MoveRecords.Num() > 20)
	{
		MoveRecords.RemoveAt(0, MoveRecords.Num() - 20);
	}

	UE_LOG(LogFeel, Display,
		TEXT("[FeelTrans] 招式记录 %s：in %d 帧 / out %d 帧，D0 %.1f°，峰值角速度 %.0f deg/s（%s），脚滑 %.1f/%.1f cm/s"),
		*OpenRecord.MoveTag, OpenRecord.BlendInFrames, OpenRecord.BlendOutFrames,
		OpenRecord.PoseDistAtBlendOut, OpenRecord.PeakAngVel, *OpenRecord.PeakAngVelBone.ToString(),
		OpenRecord.MeanSlide, OpenRecord.PeakSlide);
}

void UFeelTransitionProbe::CaptureBaseline()
{
	USkeletalMeshComponent* Mesh = GetMesh();
	if (!Mesh)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelTrans] 没有骨骼网格，基线未采集"));
		return;
	}

	BaselineRot.Reset();
	for (const FName& BoneName : TrackedBones)
	{
		if (Mesh->GetBoneIndex(BoneName) == INDEX_NONE)
		{
			continue;
		}
		BaselineRot.Add(BoneName, Mesh->GetBoneTransform(BoneName).GetRotation());
	}
	PrevRot.Reset();
	PrevPos.Reset();
	PrevVel.Reset();
	bHasPrev = false;

	UE_LOG(LogFeel, Display, TEXT("[FeelTrans] 基线已采集（%d 根骨）"), BaselineRot.Num());
}

void UFeelTransitionProbe::Sample(float DeltaTime)
{
	USkeletalMeshComponent* Mesh = GetMesh();
	if (!Mesh)
	{
		return;
	}

	// 关键：骨骼变换还没算出来时，GetBoneTransform 会**静默返回 Identity**（不报错），
	// 采到的就是一整段「角色突然变成 T-pose」的假数据。
	// 注意：AreBoneTransformsValid() 在 USkeletalMeshComponent 里是 protected，外部不能直接调；
	// 用组件空间变换数组的长度做等价判据（未计算时为 0）。
	if (Mesh->GetNumComponentSpaceTransforms() <= 0)
	{
		static bool bWarned = false;
		if (!bWarned)
		{
			bWarned = true;
			UE_LOG(LogFeel, Warning, TEXT("[FeelTrans] 骨骼变换尚未生成（ComponentSpaceTransforms 为空），本帧跳过采样"));
		}
		return;
	}

	const float SafeDt = FMath::Max(DeltaTime, 1e-4f);
	UAnimInstance* AnimInstance = Mesh->GetAnimInstance();

	FFeelTransRow Row;
	Row.Frame = static_cast<int32>(GFrameCounter);
	Row.Seconds = FPlatformTime::Seconds();
	Row.SlotWeight = AnimInstance ? AnimInstance->GetSlotMontageLocalWeight(SlotName) : 0.f;
	Row.LogicFrame = GetLogicFrame();
	Row.Event = PendingEvent;
	PendingEvent.Reset();

	if (AnimInstance)
	{
		if (UAnimMontage* ActiveMontage = AnimInstance->GetCurrentActiveMontage())
		{
			Row.MontagePos = AnimInstance->Montage_GetPosition(ActiveMontage);
		}
	}

	if (const APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		Row.CapsuleSpeed = Pawn->GetVelocity().Size2D();
	}

	float FootZ[2] = { TNumericLimits<float>::Max(), TNumericLimits<float>::Max() };
	FVector FootVel[2] = { FVector::ZeroVector, FVector::ZeroVector };
	FName FootNames[2] = { FName(TEXT("foot_l")), FName(TEXT("foot_r")) };

	Row.Bones.Reserve(TrackedBones.Num());

	for (const FName& BoneName : TrackedBones)
	{
		if (Mesh->GetBoneIndex(BoneName) == INDEX_NONE)
		{
			continue;
		}

		const FTransform BoneTransform = Mesh->GetBoneTransform(BoneName);
		const FVector Pos = BoneTransform.GetLocation();
		const FQuat Rot = BoneTransform.GetRotation();

		FFeelBoneSample Sample;
		Sample.BoneName = BoneName;
		Sample.WorldPos = Pos;
		Sample.bValid = true;

		if (const FVector* PrevP = PrevPos.Find(BoneName))
		{
			if (bHasPrev)
			{
				Sample.LinVel = (Pos - *PrevP) / SafeDt;
				if (const FVector* PrevV = PrevVel.Find(BoneName))
				{
					Sample.LinAcc = (Sample.LinVel - *PrevV) / SafeDt;
				}
			}
			PrevPos.Add(BoneName, Pos);
		}
		else
		{
			PrevPos.Add(BoneName, Pos);
		}
		PrevVel.Add(BoneName, Sample.LinVel);

		if (const FQuat* PrevQ = PrevRot.Find(BoneName))
		{
			if (bHasPrev)
			{
				Sample.AngVelDeg = QuatAngleDeg(Rot, *PrevQ) / SafeDt;
			}
		}
		PrevRot.Add(BoneName, Rot);

		if (const FQuat* BaseQ = BaselineRot.Find(BoneName))
		{
			Sample.PoseDistDeg = QuatAngleDeg(Rot, *BaseQ);
		}

		for (int32 FootIndex = 0; FootIndex < 2; ++FootIndex)
		{
			if (BoneName == FootNames[FootIndex])
			{
				FootZ[FootIndex] = Pos.Z;
				FootVel[FootIndex] = Sample.LinVel;
			}
		}

		Row.Bones.Add(Sample);
	}

	bHasPrev = true;

	// 双脚：以较低的那只脚作为地面参考，另一只高于 FootContactHeight 视为离地
	const float GroundZ = FMath::Min(FootZ[0], FootZ[1]);
	for (int32 FootIndex = 0; FootIndex < 2; ++FootIndex)
	{
		float Slide = 0.f;
		if (FootZ[FootIndex] < TNumericLimits<float>::Max() && (FootZ[FootIndex] - GroundZ) <= FootContactHeight)
		{
			Slide = (FootVel[FootIndex] - FVector(0.f, 0.f, FootVel[FootIndex].Z)).Size();
		}
		(FootIndex == 0 ? Row.SlideL : Row.SlideR) = Slide;
	}

	Rows.Add(MoveTemp(Row));
	AccumulateMoveRecord(Rows.Last());
	if (Rows.Num() > MaxRows)
	{
		Rows.RemoveAt(0, Rows.Num() - MaxRows);
	}
}

FString UFeelTransitionProbe::DumpCsv() const
{
	if (Rows.Num() == 0)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelTrans] 没有采集到数据"));
		return FString();
	}

	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("FeelTransitions"));
	IFileManager::Get().MakeDirectory(*Dir, true);
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
	const FString FilePath = FPaths::Combine(Dir, FString::Printf(TEXT("feeltrans_%s_%s.csv"), *Label, *Stamp));

	// 表头：每骨四列（速度/加速度/角速度/姿势距离）
	FString Csv;
	Csv.Reserve(256 + Rows.Num() * (64 + TrackedBones.Num() * 40));
	Csv += TEXT("frame,time,slot_weight,montage_pos,logic_frame,capsule_speed,event");
	for (const FName& BoneName : TrackedBones)
	{
		const FString Prefix = BoneName.ToString();
		Csv += FString::Printf(TEXT(",%s_speed,%s_acc,%s_angvel,%s_posedeg"),
			*Prefix, *Prefix, *Prefix, *Prefix);
	}
	Csv += TEXT(",slide_l,slide_r\n");

	for (const FFeelTransRow& Row : Rows)
	{
		Csv += FString::Printf(TEXT("%d,%.4f,%.4f,%.4f,%d,%.2f,%s"),
			Row.Frame, Row.Seconds, Row.SlotWeight, Row.MontagePos, Row.LogicFrame, Row.CapsuleSpeed, *Row.Event);

		for (const FName& BoneName : TrackedBones)
		{
			const FFeelBoneSample* Found = Row.Bones.FindByPredicate(
				[&BoneName](const FFeelBoneSample& Sample) { return Sample.BoneName == BoneName; });
			if (Found && Found->bValid)
			{
				Csv += FString::Printf(TEXT(",%.2f,%.2f,%.2f,%.2f"),
					Found->LinVel.Size(), Found->LinAcc.Size(), Found->AngVelDeg, Found->PoseDistDeg);
			}
			else
			{
				Csv += TEXT(",,,,");
			}
		}

		Csv += FString::Printf(TEXT(",%.2f,%.2f\n"), Row.SlideL, Row.SlideR);
	}

	if (FFileHelper::SaveStringToFile(Csv, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelTrans] CSV 已写入 %s（%d 行）"), *FilePath, Rows.Num());
	}
	else
	{
		UE_LOG(LogFeel, Error, TEXT("[FeelTrans] CSV 写入失败 %s"), *FilePath);
	}

	return FilePath;
}

void UFeelTransitionProbe::DumpSummary() const
{
	if (Rows.Num() == 0)
	{
		UE_LOG(LogFeel, Warning, TEXT("[FeelTrans] 没有采集到数据"));
		return;
	}

	UE_LOG(LogFeel, Display, TEXT("---- FeelTrans 汇总：%s ----"), *Label);
	UE_LOG(LogFeel, Display, TEXT("  采样 %d 帧（%d..%d），时长 %.2fs"),
		Rows.Num(), Rows[0].Frame, Rows.Last().Frame, Rows.Last().Seconds - Rows[0].Seconds);
	UE_LOG(LogFeel, Display, TEXT("  blend 实测：最长连续混合 %d 帧（槽位权重不在 0/1）"),
		FMath::RoundToInt(MeasuredBlendFrames));
	UE_LOG(LogFeel, Display, TEXT("  峰值线加速度：%.0f cm/s²（%s）"), PeakAccel, *PeakAccelBone);
	UE_LOG(LogFeel, Display, TEXT("  峰值角速度：%.0f deg/s（%s）"), PeakAngVel, *PeakAngVelBone);
	UE_LOG(LogFeel, Display, TEXT("  平均脚滑：%.1f cm/s"), MeanSlide);
	UE_LOG(LogFeel, Display, TEXT("  姿势距离：起始 %.1f° → 结束 %.1f°（相对基线）"),
		StartPoseDist, EndPoseDist);
	UE_LOG(LogFeel, Display, TEXT("  逻辑/动画时钟漂移：%.0f ms（正 = 逻辑领先动画）"), ClockDriftMs);
	UE_LOG(LogFeel, Display, TEXT("  —— 判读：blend 帧数 < 6 或 峰值角速度 > 900 deg/s 基本必被肉眼看见"));
}

UFeelTransitionProbe* UFeelTransitionProbe::FindOrCreateForPlayer(UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn)
	{
		return nullptr;
	}

	if (UFeelTransitionProbe* Existing = Pawn->FindComponentByClass<UFeelTransitionProbe>())
	{
		return Existing;
	}

	UFeelTransitionProbe* Created = NewObject<UFeelTransitionProbe>(Pawn, TEXT("FeelTransitionProbe"));
	if (Created)
	{
		Created->RegisterComponent();
	}
	return Created;
}

// ---------------------------------------------------------------------------
// 控制台：Feel.TransProbe <start|stop|mark|baseline|dump|summary> [参数]
// ---------------------------------------------------------------------------
namespace FeelTransConsole
{
	static void HandleCommand(const TArray<FString>& Args, UWorld* World)
	{
		UFeelTransitionProbe* Probe = UFeelTransitionProbe::FindOrCreateForPlayer(World);
		if (!Probe)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelTrans] 找不到玩家 Pawn（先跑 PIE）"));
			return;
		}

		const FString Sub = Args.Num() > 0 ? Args[0].ToLower() : TEXT("summary");
		if (Sub == TEXT("start"))
		{
			Probe->StartCapture(Args.Num() > 1 ? Args[1] : TEXT("run"));
		}
		else if (Sub == TEXT("stop"))
		{
			Probe->StopCapture();
		}
		else if (Sub == TEXT("baseline"))
		{
			Probe->CaptureBaseline();
		}
		else if (Sub == TEXT("mark"))
		{
			Probe->MarkEvent(Args.Num() > 1 ? Args[1] : TEXT("mark"));
		}
		else if (Sub == TEXT("dump"))
		{
			Probe->StopCapture();
			Probe->DumpCsv();
			Probe->DumpSummary();
		}
		else if (Sub == TEXT("summary"))
		{
			Probe->DumpSummary();
		}
		else
		{
			UE_LOG(LogFeel, Display, TEXT("用法：Feel.TransProbe <start [标签]|stop|mark <事件>|baseline|dump|summary>"));
		}
	}
}

static FAutoConsoleCommandWithWorldAndArgs GFeelTransProbe(
	TEXT("Feel.TransProbe"),
	TEXT("过渡质量采样：Feel.TransProbe <start [标签]|stop|mark <事件>|baseline|dump|summary>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelTransConsole::HandleCommand));
