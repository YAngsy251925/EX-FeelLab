// Feel Lab — 世界空间重定向实现
#include "FeelRetargetFix.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFeelRetarget, Log, All);

namespace
{
	// Mixamo(mixamorig:*) → UE5/UEFN Mannequin
	struct FPair { const TCHAR* Source; const TCHAR* Target; };
	static const FPair BonePairs[] =
	{
		{ TEXT("Hips"),        TEXT("pelvis") },
		{ TEXT("Spine"),       TEXT("spine_01") },
		{ TEXT("Spine1"),      TEXT("spine_02") },
		{ TEXT("Spine2"),      TEXT("spine_03") },
		{ TEXT("Neck"),        TEXT("neck_01") },
		{ TEXT("Head"),        TEXT("head") },
		{ TEXT("LeftShoulder"),TEXT("clavicle_l") },
		{ TEXT("LeftArm"),     TEXT("upperarm_l") },
		{ TEXT("LeftForeArm"), TEXT("lowerarm_l") },
		{ TEXT("LeftHand"),    TEXT("hand_l") },
		{ TEXT("RightShoulder"),TEXT("clavicle_r") },
		{ TEXT("RightArm"),    TEXT("upperarm_r") },
		{ TEXT("RightForeArm"),TEXT("lowerarm_r") },
		{ TEXT("RightHand"),   TEXT("hand_r") },
		{ TEXT("LeftUpLeg"),   TEXT("thigh_l") },
		{ TEXT("LeftLeg"),     TEXT("calf_l") },
		{ TEXT("LeftFoot"),    TEXT("foot_l") },
		{ TEXT("RightUpLeg"),  TEXT("thigh_r") },
		{ TEXT("RightLeg"),    TEXT("calf_r") },
		{ TEXT("RightFoot"),   TEXT("foot_r") },
	};

	/** 用 rest 局部旋转累积出组件空间朝向 */
	static void BuildRestWorld(const FReferenceSkeleton& Ref, TArray<FQuat>& OutWorld)
	{
		const int32 Num = Ref.GetNum();
		OutWorld.SetNum(Num);
		const TArray<FTransform>& Rest = Ref.GetRefBonePose();

		for (int32 Index = 0; Index < Num; ++Index)
		{
			const int32 Parent = Ref.GetParentIndex(Index);
			const FQuat Local = Rest[Index].GetRotation();
			OutWorld[Index] = (Parent != INDEX_NONE ? OutWorld[Parent] : FQuat::Identity) * Local;
		}
	}
}

bool FeelRetargetFix::Apply(UAnimSequence* Source, UAnimSequence* Target)
{
	if (!Source || !Target)
	{
		return false;
	}

	USkeleton* SourceSkeleton = Source->GetSkeleton();
	USkeleton* TargetSkeleton = Target->GetSkeleton();
	const IAnimationDataModel* SourceModel = Source->GetDataModel();
	if (!SourceSkeleton || !TargetSkeleton || !SourceModel)
	{
		UE_LOG(LogFeelRetarget, Warning, TEXT("[RetargetFix] 缺骨架或数据模型"));
		return false;
	}

	const FReferenceSkeleton& SrcRef = SourceSkeleton->GetReferenceSkeleton();
	const FReferenceSkeleton& TgtRef = TargetSkeleton->GetReferenceSkeleton();
	const TArray<FTransform>& SrcRest = SrcRef.GetRefBonePose();
	const TArray<FTransform>& TgtRest = TgtRef.GetRefBonePose();

	// 1. 两侧 rest 的组件空间朝向
	TArray<FQuat> SrcRestWorld, TgtRestWorld;
	BuildRestWorld(SrcRef, SrcRestWorld);
	BuildRestWorld(TgtRef, TgtRestWorld);

	// 2. 骨骼映射（源名可能带 mixamorig: 前缀）
	struct FMapEntry
	{
		int32 SrcIndex = INDEX_NONE;
		int32 TgtIndex = INDEX_NONE;
	};
	TArray<FMapEntry> Map;
	for (const FPair& Pair : BonePairs)
	{
		FMapEntry Entry;
		Entry.TgtIndex = TgtRef.FindBoneIndex(FName(Pair.Target));
		if (Entry.TgtIndex == INDEX_NONE)
		{
			continue;
		}

		Entry.SrcIndex = SrcRef.FindBoneIndex(FName(Pair.Source));
		if (Entry.SrcIndex == INDEX_NONE)
		{
			Entry.SrcIndex = SrcRef.FindBoneIndex(FName(*FString::Printf(TEXT("mixamorig:%s"), Pair.Source)));
		}
		if (Entry.SrcIndex == INDEX_NONE)
		{
			continue;
		}
		Map.Add(Entry);
	}

	if (Map.Num() == 0)
	{
		UE_LOG(LogFeelRetarget, Warning, TEXT("[RetargetFix] 没有任何骨骼匹配上"));
		return false;
	}

	// 3. 常量校正 C(b) = QrestTgt * QrestSrc^-1
	TArray<FQuat> Correction;
	Correction.SetNum(TgtRef.GetNum());
	for (int32 Index = 0; Index < Correction.Num(); ++Index)
	{
		Correction[Index] = FQuat::Identity;
	}
	for (const FMapEntry& Entry : Map)
	{
		Correction[Entry.TgtIndex] = TgtRestWorld[Entry.TgtIndex] * SrcRestWorld[Entry.SrcIndex].Inverse();
	}

	// 诊断：C(b) 的旋转角就是「T-pose / A-pose 差异被吸收掉的量」
	for (const FMapEntry& Entry : Map)
	{
		const double QW = static_cast<double>(Correction[Entry.TgtIndex].W);
		const double ClampedW = FMath::Clamp(QW < 0.0 ? -QW : QW, 0.0, 1.0);
		const double AngleDeg = FMath::RadiansToDegrees(FMath::Acos(ClampedW) * 2.0);
		UE_LOG(LogFeelRetarget, Display, TEXT("[RetargetFix] 校正 %s：%.1f°"),
			*TgtRef.GetBoneName(Entry.TgtIndex).ToString(), AngleDeg);
	}

	// 4. 逐帧计算目标局部旋转
	const int32 NumKeys = SourceModel->GetNumberOfKeys();
	if (NumKeys < 2)
	{
		UE_LOG(LogFeelRetarget, Warning, TEXT("[RetargetFix] 源动画关键帧不足"));
		return false;
	}

	const int32 TgtNum = TgtRef.GetNum();

	// 每根骨累积一帧一个四元数
	TArray<TArray<FQuat>> PerBoneRot;
	PerBoneRot.SetNum(TgtNum);

	TArray<FQuat> SrcWorld, TgtWorld;
	SrcWorld.SetNum(SrcRef.GetNum());
	TgtWorld.SetNum(TgtNum);

	for (int32 Frame = 0; Frame < NumKeys; ++Frame)
	{
		// 源：累积组件空间朝向
		for (int32 Index = 0; Index < SrcRef.GetNum(); ++Index)
		{
			const FName BoneName = SrcRef.GetBoneName(Index);
			FQuat Local = SrcRest[Index].GetRotation();
			if (SourceModel->IsValidBoneTrackName(BoneName))
			{
				Local = SourceModel->EvaluateBoneTrackTransform(BoneName, FFrameTime(Frame), EAnimInterpolationType::Linear).GetRotation();
			}
			const int32 Parent = SrcRef.GetParentIndex(Index);
			SrcWorld[Index] = (Parent != INDEX_NONE ? SrcWorld[Parent] : FQuat::Identity) * Local;
		}

		// 目标：按层级顺序重建
		for (int32 Index = 0; Index < TgtNum; ++Index)
		{
			const int32 Parent = TgtRef.GetParentIndex(Index);
			const FQuat ParentWorld = (Parent != INDEX_NONE) ? TgtWorld[Parent] : FQuat::Identity;

			FQuat LocalTgt = TgtRest[Index].GetRotation();

			// 是否为已映射骨骼
			const FMapEntry* Found = Map.FindByPredicate([Index](const FMapEntry& E) { return E.TgtIndex == Index; });
			if (Found)
			{
				const FQuat DesiredWorld = Correction[Index] * SrcWorld[Found->SrcIndex];
				LocalTgt = ParentWorld.Inverse() * DesiredWorld;
				TgtWorld[Index] = DesiredWorld;
			}
			else
			{
				TgtWorld[Index] = ParentWorld * LocalTgt;
			}

			PerBoneRot[Index].Add(LocalTgt.GetNormalized());
		}
	}

	// 5. 写回目标动画
	TScriptInterface<IAnimationDataController> Controller = Target->GetDataModel()->GetController();
	if (!Controller)
	{
		UE_LOG(LogFeelRetarget, Warning, TEXT("[RetargetFix] 拿不到数据模型控制器"));
		return false;
	}

	Controller->OpenBracket(FText::FromString(TEXT("Feel Retarget Fix")), /*bShouldTransact=*/false);

	// 帧率与帧数跟随源
	Controller->SetFrameRate(SourceModel->GetFrameRate(), /*bShouldTransact=*/false);
	Controller->SetNumberOfFrames(NumKeys, /*bShouldTransact=*/false);

	for (int32 Index = 0; Index < TgtNum; ++Index)
	{
		const FName BoneName = TgtRef.GetBoneName(Index);
		if (PerBoneRot[Index].Num() == 0)
		{
			continue;
		}

		Controller->AddBoneCurve(BoneName, /*bShouldTransact=*/false);

		TArray<FVector3f> Positions;
		TArray<FQuat4f> Rotations;
		TArray<FVector3f> Scales;
		Positions.Reserve(PerBoneRot[Index].Num());
		Rotations.Reserve(PerBoneRot[Index].Num());
		Scales.Reserve(PerBoneRot[Index].Num());

		const FVector RestTranslation = TgtRest[Index].GetTranslation();
		const FVector RestScale = TgtRest[Index].GetScale3D();

		for (const FQuat& Rot : PerBoneRot[Index])
		{
			Positions.Add(FVector3f(RestTranslation));
			Rotations.Add(FQuat4f(Rot));
			Scales.Add(FVector3f(RestScale));
		}

		Controller->SetBoneTrackKeys(BoneName, Positions, Rotations, Scales, /*bShouldTransact=*/false);
	}

	Controller->CloseBracket(/*bShouldTransact=*/false);

	// 探针：写完后立刻从模型读回，确认键真的落盘
	{
		const IAnimationDataModel* VerifyModel = Target->GetDataModel();
		const int32 ProbeBone = TgtRef.FindBoneIndex(FName(TEXT("upperarm_l")));
		if (ProbeBone != INDEX_NONE && VerifyModel->GetNumberOfKeys() > 1)
		{
			const FQuat ReadBack = VerifyModel->EvaluateBoneTrackTransform(
				TgtRef.GetBoneName(ProbeBone), FFrameTime(0), EAnimInterpolationType::Linear).GetRotation();
			const double Diff = FMath::RadiansToDegrees(
				ReadBack.AngularDistance(PerBoneRot[ProbeBone][0]));
			UE_LOG(LogFeelRetarget, Display,
				TEXT("[RetargetFix] 探针 upperarm_l：写入=%.3f,%.3f,%.3f,%.3f 读回=%.3f,%.3f,%.3f,%.3f 差 %.2f°，键数 %d"),
				PerBoneRot[ProbeBone][0].X, PerBoneRot[ProbeBone][0].Y, PerBoneRot[ProbeBone][0].Z, PerBoneRot[ProbeBone][0].W,
				ReadBack.X, ReadBack.Y, ReadBack.Z, ReadBack.W, Diff, VerifyModel->GetNumberOfKeys());
		}
	}
	Target->MarkPackageDirty();

	UE_LOG(LogFeelRetarget, Display,
		TEXT("[RetargetFix] 已修正 %s ← %s：%d 帧，映射 %d 根骨（世界空间重定向）"),
		*Target->GetName(), *Source->GetName(), NumKeys, Map.Num());

	return true;
}
