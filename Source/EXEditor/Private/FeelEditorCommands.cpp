// Feel Lab — 编辑器命令
// Combat.CreateSampleMove：生成一个样例招式资产，供校验器/工具链自测用。
// 为什么不走 MCP 直接建 DataAsset：DataAsset 的工厂路径会把编辑器卡在模态里（已踩过）。
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "UObject/ObjectSaveContext.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"

#include "Feel/FeelTypes.h"
#include "AssetToolsModule.h"
#include "AssetImportTask.h"
#include "Factories/FbxImportUI.h"
#include "Animation/Skeleton.h"
#include "Factories/FbxFactory.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"

#include "Animation/AnimMontage.h"
#include "Animation/AnimationAsset.h"
#include "Feel/Data/FeelTableRows.h"
#include "Feel/Anim/FeelAnimNotifies.h"
#include "FeelRetargetFix.h"
#include "Containers/Ticker.h"
#include "Misc/FileHelper.h"
#include "Framework/Application/SlateApplication.h"
#include "Editor/EditorEngine.h"
#include "Engine/Engine.h"
#include "Misc/StringOutputDevice.h"
#include "Animation/AnimSequence.h"
#include "UObject/Package.h"
#include "Misc/PackageName.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "AssetToolsModule.h"
#include "AssetImportTask.h"
#include "Misc/Paths.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"

// 本模块自己的日志类别：EX 模块的 LogFeel 没有导出符号，跨 DLL 引用会 LNK2001
DEFINE_LOG_CATEGORY_STATIC(LogFeelEditor, Log, All);

// 前向声明：命令注册在定义之前（定义在文件后段的全局作用域）
static class UAnimSequence* RetargetByBoneName(class UAnimSequence* Source, class USkeleton* TargetSkeleton,
	const FString& AssetName, const FString& DestPath);

// 资产维护函数：原先由 EXEditor 模块的启动 ticker 自动调用（每次启动重写 /Game/Feel/MixamoT/*），
// 已改为下面的显式控制台命令。定义在文件后段全局作用域。
void FeelReimportMixamo();
void FeelCopyAnimToNewSkeleton();
void FeelCheckSkeletons();
void FeelLabMeasureRetarget();

/** 播种四等分时临时置真：避免"播种 → 自动保存 → 自动写回"把四等分立刻写进表 */
static bool bSuppressFeelAutoCompile = false;

namespace FeelEditorCommands
{

// 说明：Montage 默认由美术手工创建；但 P1 的资产接入是自动化的，所以保留一个**命令行入口**，
// 只在显式调用时生成，不参与运行时逻辑。
	/**
	 * 从一个 AnimSequence 生成单段 Montage（槽名 DefaultSlot）。
	 * 用途：Mixamo 动画重定向到 UEFN 骨架后，把结果包成可被 PlayAnimMontage 播放的资产。
	 */
	static UAnimMontage* CreateMontageFromSequence(UAnimSequence* Sequence, const FString& AssetName,
		const FString& DestPath = TEXT("/Game/Feel/Montage"))
	{
		if (!Sequence)
		{
			return nullptr;
		}

		const FString PackageName = DestPath / AssetName;
		UPackage* Package = CreatePackage(*PackageName);

		// 已存在就复用（避免 NewObject 生成 _0 之类的重名副本）
		UAnimMontage* Montage = FindObject<UAnimMontage>(Package, *AssetName);
		if (Montage)
		{
			Montage->SlotAnimTracks.Reset();
		}
		else
		{
			Montage = NewObject<UAnimMontage>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
			FAssetRegistryModule::AssetCreated(Montage);
		}
		if (!Montage)
		{
			return nullptr;
		}

		// 关键：**每次**都清空槽轨道。重复创建时若沿用旧对象而不清，会留下两条同名 DefaultSlot，
		// 引擎直接判 "not properly setup. Slot named 'DefaultSlot' is already used"，Montage_Play 返回 0。
		Montage->SlotAnimTracks.Reset();

		FSlotAnimationTrack& Slot = Montage->SlotAnimTracks.AddDefaulted_GetRef();
		Slot.SlotName = FName(TEXT("DefaultSlot"));

		FAnimSegment& Segment = Slot.AnimTrack.AnimSegments.AddDefaulted_GetRef();
		Segment.SetAnimReference(Sequence);
		Segment.AnimStartTime = 0.f;
		Segment.AnimEndTime = Sequence->GetPlayLength();
		Segment.AnimPlayRate = 1.f;
		Segment.StartPos = 0.f;
		Segment.LoopingCount = 1;

		// SequenceLength 是 protected（UAnimSequenceBase），编辑器侧用反射写入
		if (FFloatProperty* LengthProp = FindFProperty<FFloatProperty>(UAnimMontage::StaticClass(), TEXT("SequenceLength")))
		{
			LengthProp->SetPropertyValue_InContainer(Montage, Segment.AnimEndTime);
		}
		// 必须有至少一个 CompositeSection，否则 Montage 实例初始化后拿不到 section，
		// Montage_Play 会返回 0（表现为"动画蓝图拒播"）。编辑器里手工建的 montage 默认就有一个。
		Montage->CompositeSections.Reset();
		{
			FCompositeSection Section;
			Section.SectionName = FName(TEXT("Default"));
			Section.Link(Sequence, 0.f, 0);
			Montage->CompositeSections.Add(Section);
		}

		Montage->BlendIn.SetBlendTime(0.05f);
		Montage->BlendOut.SetBlendTime(0.08f);

		// 关键：UAnimationAsset::GetSkeleton() 读的是这个字段，手工构造的 Montage 必须显式写，
		// 否则 Montage_Play 会以 "wrong Skeleton ... instead of (None)" 拒绝播放。
		if (FObjectProperty* SkeletonProperty = FindFProperty<FObjectProperty>(UAnimationAsset::StaticClass(), TEXT("Skeleton")))
		{
			SkeletonProperty->SetObjectPropertyValue_InContainer(Montage, Sequence->GetSkeleton());
		}

		Montage->MarkPackageDirty();
		Package->MarkPackageDirty();
		const FString FileName = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		UPackage::SavePackage(Package, Montage, *FileName, SaveArgs);

		UE_LOG(LogFeelEditor, Display, TEXT("[Feel] 生成 Montage %s ← %s（%.3fs，槽 DefaultSlot，轨道数 %d，section %d）"),
			*PackageName, *Sequence->GetName(), Segment.AnimEndTime, Montage->SlotAnimTracks.Num(), Montage->CompositeSections.Num());
		return Montage;
	}

	/**
	 * Combat.CreateMontageFromAnims <资产名> <目标目录> <AnimSequence 路径...>
	 * 把多段动画（例：出剑 + 收招）顺序拼成一个 Montage，仍是单槽 DefaultSlot。
	 */
	static void CreateMontageFromAnimsArgs(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 3)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 用法：Combat.CreateMontageFromAnims <资产名> <目标目录> <AnimSequence 路径...>"));
			return;
		}

		TArray<UAnimSequence*> Sequences;
		for (int32 Index = 2; Index < Args.Num(); ++Index)
		{
			if (UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *Args[Index]))
			{
				Sequences.Add(Sequence);
			}
			else
			{
				UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 找不到 AnimSequence：%s"), *Args[Index]);
				return;
			}
		}

		const FString AssetName = Args[0];
		const FString DestPath = Args[1];
		const FString PackageName = DestPath / AssetName;
		UPackage* Package = CreatePackage(*PackageName);

		UAnimMontage* Montage = FindObject<UAnimMontage>(Package, *AssetName);
		if (!Montage)
		{
			Montage = NewObject<UAnimMontage>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
			FAssetRegistryModule::AssetCreated(Montage);
		}
		if (!Montage)
		{
			return;
		}

		Montage->SlotAnimTracks.Reset();
		FSlotAnimationTrack& Slot = Montage->SlotAnimTracks.AddDefaulted_GetRef();
		Slot.SlotName = FName(TEXT("DefaultSlot"));

		// 程序化建的 Montage 没有通知轨道，Notifies 会报 "track index (0) that does not exist"
		Montage->AnimNotifyTracks.Reset();
		{
			FAnimNotifyTrack& NotifyTrack = Montage->AnimNotifyTracks.AddDefaulted_GetRef();
			NotifyTrack.TrackName = FName(TEXT("Feel"));
			NotifyTrack.TrackColor = FLinearColor::White;
		}

		float Total = 0.f;
		for (UAnimSequence* Sequence : Sequences)
		{
			FAnimSegment& Segment = Slot.AnimTrack.AnimSegments.AddDefaulted_GetRef();
			Segment.SetAnimReference(Sequence);
			Segment.AnimStartTime = 0.f;
			Segment.AnimEndTime = Sequence->GetPlayLength();
			Segment.AnimPlayRate = 1.f;
			Segment.StartPos = Total;
			Segment.LoopingCount = 1;
			Total += Sequence->GetPlayLength();
		}

		if (FFloatProperty* LengthProp = FindFProperty<FFloatProperty>(UAnimMontage::StaticClass(), TEXT("SequenceLength")))
		{
			LengthProp->SetPropertyValue_InContainer(Montage, Total);
		}

		Montage->CompositeSections.Reset();
		{
			FCompositeSection Section;
			Section.SectionName = FName(TEXT("Default"));
			Section.Link(Sequences[0], 0.f, 0);
			Montage->CompositeSections.Add(Section);
		}

		Montage->BlendIn.SetBlendTime(0.05f);
		Montage->BlendOut.SetBlendTime(0.12f);

		if (FObjectProperty* SkeletonProperty = FindFProperty<FObjectProperty>(UAnimationAsset::StaticClass(), TEXT("Skeleton")))
		{
			SkeletonProperty->SetObjectPropertyValue_InContainer(Montage, Sequences[0]->GetSkeleton());
		}

		Montage->MarkPackageDirty();
		Package->MarkPackageDirty();
		const FString FileName = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		UPackage::SavePackage(Package, Montage, *FileName, SaveArgs);

		UE_LOG(LogFeelEditor, Display, TEXT("[Feel] 生成多段 Montage %s：%d 段，共 %.3fs"), *PackageName, Sequences.Num(), Total);
	}

	/**
	 * Combat.SetFeelSegments <Montage 路径> <帧率> <Startup起> <Startup止> <Active起> <Active止> <Combo起> <Combo止> <Recovery起> <Recovery止>
	 * 帧号是**闭区间**，按给定帧率换算成秒。区间为空用 -1 -1 表示（例如某招没有 Combo 段）。
	 * 会先清掉蒙太奇上已有的 FeelSegment 通知。
	 */
	static void SetFeelSegmentsArgs(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 10)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 用法：Combat.SetFeelSegments <Montage> <帧率> <Startup起> <Startup止> <Active起> <Active止> <Combo起> <Combo止> <Recovery起> <Recovery止>"));
			return;
		}

		UAnimMontage* Montage = LoadObject<UAnimMontage>(nullptr, *Args[0]);
		if (!Montage)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 找不到 Montage：%s"), *Args[0]);
			return;
		}

		const float Rate = FMath::Max(1.f, static_cast<float>(FCString::Atoi(*Args[1])));

		if (Montage->AnimNotifyTracks.Num() == 0)
		{
			FAnimNotifyTrack& NotifyTrack = Montage->AnimNotifyTracks.AddDefaulted_GetRef();
			NotifyTrack.TrackName = FName(TEXT("Feel"));
			NotifyTrack.TrackColor = FLinearColor::White;
		}

		Montage->Notifies.RemoveAll([](const FAnimNotifyEvent& Event)
		{
			return Cast<UAnimNotifyState_FeelSegment>(Event.NotifyStateClass.Get()) != nullptr;
		});

		const EFeelSegmentKind Kinds[4] = { EFeelSegmentKind::Startup, EFeelSegmentKind::Active, EFeelSegmentKind::Combo, EFeelSegmentKind::Recovery };
		for (int32 KindIndex = 0; KindIndex < 4; ++KindIndex)
		{
			const int32 StartFrame = FCString::Atoi(*Args[2 + KindIndex * 2]);
			const int32 EndFrame = FCString::Atoi(*Args[3 + KindIndex * 2]);
			if (StartFrame < 0 || EndFrame < StartFrame)
			{
				continue;
			}

			FAnimNotifyEvent Event;
			UAnimNotifyState_FeelSegment* State = NewObject<UAnimNotifyState_FeelSegment>(Montage);
			State->Segment = Kinds[KindIndex];
			Event.NotifyStateClass = State;
			Event.NotifyName = FName(TEXT("FeelSegment"));
			Event.SetTime(StartFrame / Rate);
			Event.SetDuration((EndFrame - StartFrame + 1) / Rate);
			Montage->Notifies.Add(Event);

			UE_LOG(LogFeelEditor, Display, TEXT("[Feel] %s 段 %d：帧 %d–%d（%.3fs 起，%.3fs 长）"),
				*Montage->GetName(), static_cast<int32>(Kinds[KindIndex]), StartFrame, EndFrame,
				StartFrame / Rate, (EndFrame - StartFrame + 1) / Rate);
		}

		Montage->SortNotifies();
		Montage->RefreshCacheData();
		Montage->MarkPackageDirty();
		bSuppressFeelAutoCompile = true;
		const FString FileName = FPackageName::LongPackageNameToFilename(Montage->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		UPackage::SavePackage(Montage->GetOutermost(), Montage, *FileName, SaveArgs);
		bSuppressFeelAutoCompile = false;
	}

	/** Combat.DumpMontageNotifies <Montage 路径>：诊断用，打印通知数与每条的状态类 */
	static void DumpMontageNotifiesArgs(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 用法：Combat.DumpMontageNotifies <Montage 路径>"));
			return;
		}

		UAnimMontage* Montage = LoadObject<UAnimMontage>(nullptr, *Args[0]);
		if (!Montage)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 加载失败：%s"), *Args[0]);
			return;
		}

		UE_LOG(LogFeelEditor, Display, TEXT("[Feel] %s：通知 %d 条，通知轨道 %d 条，时长 %.3fs"),
			*Montage->GetName(), Montage->Notifies.Num(), Montage->AnimNotifyTracks.Num(), Montage->GetPlayLength());
		for (const FAnimNotifyEvent& Event : Montage->Notifies)
		{
			const UAnimNotifyState* State = Event.NotifyStateClass.Get();
			const UAnimNotifyState_FeelSegment* Segment = Cast<UAnimNotifyState_FeelSegment>(State);
			UE_LOG(LogFeelEditor, Display, TEXT("[Feel]    %s | 类=%s | FeelSegment=%s | 轨道=%d | %.3f–%.3fs"),
				*Event.NotifyName.ToString(),
				State ? *State->GetClass()->GetName() : TEXT("<空>"),
				Segment ? *UEnum::GetValueAsString(Segment->Segment) : TEXT("否"),
				Event.TrackIndex, Event.GetTriggerTime(), Event.GetEndTriggerTime());
		}
	}

	/** Combat.SetRowMontage <行名> <Montage 路径> */
	static void SetRowMontageArgs(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 用法：Combat.SetRowMontage <行名> <Montage 路径>"));
			return;
		}

		UDataTable* Table = LoadObject<UDataTable>(nullptr, TEXT("/Game/Feel/Data/DT_CombatMoves"));
		FCombatMoveRow* Row = Table ? Table->FindRow<FCombatMoveRow>(FName(*Args[0]), TEXT("SetRowMontage"), false) : nullptr;
		if (!Row)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 表里没有行 %s"), *Args[0]);
			return;
		}

		// TSoftObjectPtr 需要完整对象路径（包名.资产名）；只给包名会解析失败，
		// 表现为「时间轴退回表数据、阶段日志正常，但没有动画可播」。
		FString MontagePath = Args[1];
		if (!MontagePath.Contains(TEXT(".")))
		{
			MontagePath = MontagePath + TEXT(".") + FPackageName::GetLongPackageAssetName(MontagePath);
		}
		Row->Montage = TSoftObjectPtr<UAnimMontage>(FSoftObjectPath(MontagePath));

		Table->MarkPackageDirty();
		const FString FileName = FPackageName::LongPackageNameToFilename(
			Table->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		bSuppressFeelAutoCompile = true;
		UPackage::SavePackage(Table->GetOutermost(), Table, *FileName, SaveArgs);
		bSuppressFeelAutoCompile = false;
		UE_LOG(LogFeelEditor, Display, TEXT("[Feel] %s.Montage = %s（已保存）"), *Args[0], *Args[1]);
	}

	/** Combat.CreateMontageFromAnim <AnimSequencePath> [AssetName] */
	static void CreateMontageFromAnimArgs(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 用法：Combat.CreateMontageFromAnim <AnimSequence 路径> [资产名]"));
			return;
		}

		UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *Args[0]);
		if (!Sequence)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 找不到 AnimSequence：%s"), *Args[0]);
			return;
		}

		const FString AssetName = Args.Num() >= 2 ? Args[1] : TEXT("AM_Light_Atk_01");
		const FString DestPath = Args.Num() >= 3 ? Args[2] : TEXT("/Game/Feel/Montage");
		CreateMontageFromSequence(Sequence, AssetName, DestPath);
	}
	/** Combat.ImportFbx <绝对路径> [目标目录] —— 用 UAssetImportTask 走自动化导入 */
	static void ImportFbx(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 用法：Combat.ImportFbx <fbx 绝对路径> [目标目录，默认 /Game/Feel/Mixamo]"));
			return;
		}

		const FString FilePath = Args[0];
		const FString DestPath = Args.Num() >= 2 ? Args[1] : TEXT("/Game/Feel/Mixamo");
		// 第三个参数 "animonly"：只导动画（骨架交给导入器创建/复用），并且保留 Interchange 管线
		const bool bAnimOnly = Args.Num() >= 3 && Args[2].Equals(TEXT("animonly"), ESearchCase::IgnoreCase);

		if (!FPaths::FileExists(FilePath))
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 文件不存在：%s"), *FilePath);
			return;
		}

	// 5.8 默认走 Interchange 管线，会忽略传统 FBX 导入选项；网格导入走传统工厂，动画导入走 Interchange。
	if (!bAnimOnly)
	{
		if (IConsoleVariable* InterchangeFbx = IConsoleManager::Get().FindConsoleVariable(TEXT("Interchange.FeatureFlags.Import.FBX")))
		{
			InterchangeFbx->Set(0, ECVF_SetByCode);
			UE_LOG(LogFeelEditor, Display, TEXT("[Reimport] 已关闭 Interchange FBX 导入，改用传统 FBX 工厂"));
		}
	}

	UAssetImportTask* Task = NewObject<UAssetImportTask>();
		Task->AddToRoot();
		Task->Filename = FilePath;
		Task->DestinationPath = DestPath;
		Task->bAutomated = true;
		Task->bSave = true;
		Task->bReplaceExisting = true;

		// 关键：不建选项时 FBX 工厂只导网格、不导动画。
		// 我们的 UAL1 是"一个网格 + 46 个 AnimationStack"，必须显式打开"导入全部动画"，否则只会得到一个 SkeletalMesh。
		UFbxImportUI* Options = NewObject<UFbxImportUI>(Task);
		Options->bImportAnimations = true;
		Options->MeshTypeToImport = FBXIT_SkeletalMesh;

		// 两个阶段：第一次导入产出网格 + 骨架；第二次（骨架已存在）只导动画、挂到该骨架上。
		// 不这么做的话，FBX 工厂在有网格时只走网格路径，动画一个都不会产出（实测只得到 1 个 SkeletalMesh）。
		// 用资产注册表找骨架，不猜对象路径（网格导入时 Skeleton 和 Mesh 同包，名字后缀受导入器影响）
		USkeleton* ExistingSkeleton = nullptr;
		USkeletalMesh* ExistingMesh = nullptr;
		{
			FAssetRegistryModule& AR = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
			TArray<FAssetData> Found;
			AR.Get().GetAssetsByPath(FName(*DestPath), Found, /*bRecursive=*/true, /*bIncludeOnlyOnDiskAssets=*/false);
			for (const FAssetData& Data : Found)
			{
				UE_LOG(LogFeelEditor, Display, TEXT("[Feel] 目标目录已有：%s : %s"), *Data.AssetClassPath.ToString(), *Data.GetObjectPathString());
				if (!ExistingSkeleton && Data.GetClass() == USkeleton::StaticClass())
				{
					ExistingSkeleton = Cast<USkeleton>(Data.GetAsset());
				}
				if (!ExistingMesh && Data.GetClass() == USkeletalMesh::StaticClass())
				{
					ExistingMesh = Cast<USkeletalMesh>(Data.GetAsset());
				}
			}
		}

		if (bAnimOnly)
		{
			Options->bImportMesh = false;
			Options->bImportAnimations = true;
			Options->Skeleton = ExistingSkeleton; // 可能为空：交给导入器自行创建
			UE_LOG(LogFeelEditor, Display, TEXT("[Feel] animonly：只导动画（骨架=%s，管线=Interchange）"),
				ExistingSkeleton ? *ExistingSkeleton->GetPathName() : TEXT("由导入器创建"));
		}
		else if (ExistingSkeleton)
		{
			// 只给 Skeleton 时传统工厂不产出动画；必须同时给 SkeletalMesh（"导入动画到已有网格"那条路径）
			Options->bImportMesh = false;
			Options->Skeleton = ExistingSkeleton;
			UE_LOG(LogFeelEditor, Display, TEXT("[Feel] 找到骨架 %s（网格 %s），按「只导动画」处理"),
				*ExistingSkeleton->GetPathName(), ExistingMesh ? *ExistingMesh->GetPathName() : TEXT("无"));
		}
		else
		{
			Options->bImportMesh = true;
		}
		Task->Options = Options;

		TArray<UAssetImportTask*> Tasks;
		Tasks.Add(Task);
		FAssetToolsModule::GetModule().Get().ImportAssetTasks(Tasks);

		const TArray<UObject*>& Objects = Task->GetObjects();
		UE_LOG(LogFeelEditor, Display, TEXT("[Feel] 导入完成：%s → %d 个对象"), *FilePath, Objects.Num());
		for (UObject* Object : Objects)
		{
			if (Object)
			{
				UE_LOG(LogFeelEditor, Display, TEXT("[Feel]   %s : %s"),
					*Object->GetClass()->GetName(), *Object->GetPathName());
			}
		}

		Task->RemoveFromRoot();
	}

	/** Combat.ImportAuto <绝对路径> [目标目录] —— 不指定工厂，按扩展名走（.glb/.gltf 走 Interchange） */
	static void ImportAuto(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 用法：Combat.ImportAuto <绝对路径> [目标目录]"));
			return;
		}
		const FString FilePath = Args[0];
		const FString DestPath = Args.Num() >= 2 ? Args[1] : TEXT("/Game/Feel/Imported");
		if (!FPaths::FileExists(FilePath))
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 文件不存在：%s"), *FilePath);
			return;
		}

		UAssetImportTask* Task = NewObject<UAssetImportTask>();
		Task->AddToRoot();
		Task->Filename = FilePath;
		Task->DestinationPath = DestPath;
		Task->bAutomated = true;
		Task->bSave = true;
		Task->bReplaceExisting = true;

		TArray<UAssetImportTask*> Tasks;
		Tasks.Add(Task);
		FAssetToolsModule::GetModule().Get().ImportAssetTasks(Tasks);

		UE_LOG(LogFeelEditor, Display, TEXT("[Feel] 自动导入完成：%s → %d 个对象"), *FilePath, Task->GetObjects().Num());
		for (UObject* Object : Task->GetObjects())
		{
			if (Object)
			{
				UE_LOG(LogFeelEditor, Display, TEXT("[Feel]   %s : %s"), *Object->GetClass()->GetName(), *Object->GetPathName());
			}
		}
		Task->RemoveFromRoot();
	}


	/** Combat.RetargetByName <源序列> <目标网格或骨架> <资产名> [目标目录] */
	static void RetargetByNameArgs(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 3)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 用法：Combat.RetargetByName <源序列路径> <目标网格/骨架路径> <资产名> [目标目录]"));
			return;
		}
		UAnimSequence* Source = LoadObject<UAnimSequence>(nullptr, *Args[0]);
		if (!Source)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 找不到序列：%s"), *Args[0]);
			return;
		}
		USkeleton* TargetSkeleton = nullptr;
		if (USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *Args[1]))
		{
			TargetSkeleton = Mesh->GetSkeleton();
		}
		if (!TargetSkeleton)
		{
			TargetSkeleton = LoadObject<USkeleton>(nullptr, *Args[1]);
		}
		if (!TargetSkeleton)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 找不到骨架（也没从网格取到）：%s"), *Args[1]);
			return;
		}
		const FString DestPath = Args.Num() >= 4 ? Args[3] : TEXT("/Game/Feel/Retargeted");
		RetargetByBoneName(Source, TargetSkeleton, Args[2], DestPath);
	}


	/**
	 * Combat.WireQuaterniusMoves —— 把三招接到 Quaternius 重定向后的 montage 上（P1 数据接线）
	 */
	static void WireQuaterniusMoves(const TArray<FString>& Args, UWorld* World)
	{
		const FString TablePath = TEXT("/Game/Feel/Data/DT_CombatMoves");
		UDataTable* Table = LoadObject<UDataTable>(nullptr, *TablePath);
		if (!Table) { UE_LOG(LogFeelEditor, Error, TEXT("[Wire] 找不到表 %s"), *TablePath); return; }

		const FGameplayTag LightTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Attack.Light")), false);
		const FGameplayTag Light2Tag = FGameplayTag::RequestGameplayTag(FName(TEXT("Attack.Light.02")), false);
		const FGameplayTag HeavyTag = FGameplayTag::RequestGameplayTag(FName(TEXT("Attack.Heavy")), false);
		if (!LightTag.IsValid() || !Light2Tag.IsValid() || !HeavyTag.IsValid())
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Wire] GameplayTag 缺失，先检查 DefaultGameplayTags.ini"));
			return;
		}

		auto LoadMontage = [](const TCHAR* Path) -> UAnimMontage* { return LoadObject<UAnimMontage>(nullptr, Path); };
		UAnimMontage* MCross = LoadMontage(TEXT("/Game/Feel/Montage/AM_Q_PunchCross.AM_Q_PunchCross"));
		UAnimMontage* MJab = LoadMontage(TEXT("/Game/Feel/Montage/AM_Q_PunchJab.AM_Q_PunchJab"));
		UAnimMontage* MSword = LoadMontage(TEXT("/Game/Feel/Montage/AM_Q_SwordAttack.AM_Q_SwordAttack"));
		if (!MCross || !MJab || !MSword)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Wire] 缺 montage：Cross=%d Jab=%d Sword=%d"), MCross?1:0, MJab?1:0, MSword?1:0);
			return;
		}

		auto Apply = [&](FName RowName, const FGameplayTag& Tag, UAnimMontage* Montage,
			int32 Startup, int32 Active, int32 Recovery, int32 CancelOpen, int32 CancelClose, const FGameplayTag& Next)
		{
			if (!Table->FindRow<FCombatMoveRow>(RowName, TEXT("Wire"), false))
			{
				FCombatMoveRow NewRow;
				NewRow.MoveTag = Tag;
				Table->AddRow(RowName, NewRow);
			}
			FCombatMoveRow* Row = Table->FindRow<FCombatMoveRow>(RowName, TEXT("Wire"), false);
			if (!Row) { UE_LOG(LogFeelEditor, Error, TEXT("[Wire] 建行失败 %s"), *RowName.ToString()); return; }

			Row->MoveTag = Tag;
			Row->FrameRate = 30;
			Row->StartupFrames = Startup;
			Row->ActiveFrames = Active;
			Row->RecoveryFrames = Recovery;
			Row->Montage = Montage;
			Row->CancelWindows.Reset();
			if (CancelClose > CancelOpen)
			{
				FCombatWindow W; W.OpenFrame = CancelOpen; W.CloseFrame = CancelClose;
				Row->CancelWindows.Add(W);
			}
			Row->NextMoveTag = Next;
			Row->HitstopFrames = 4;
			Row->VictimHitstopFrames = 0;
			Row->HitstopFrame = -1;
			Row->Priority = (Tag == HeavyTag) ? 60 : 40;
			UE_LOG(LogFeelEditor, Display, TEXT("[Wire] %s → %s：%d 帧（%d/%d/%d），取消 %d-%d，Next=%s"),
				*RowName.ToString(), *Montage->GetName(), Startup + Active + Recovery, Startup, Active, Recovery,
				CancelOpen, CancelClose, Next.IsValid() ? *Next.ToString() : TEXT("空"));
		};

		Apply(TEXT("CrossPunch_Anim1"), LightTag, MCross, 10, 4, 17, 18, 26, Light2Tag);
		Apply(TEXT("LightAttack02"), Light2Tag, MJab, 8, 3, 15, 15, 22, HeavyTag);
		Apply(TEXT("HeavyAttack01"), HeavyTag, MSword, 14, 6, 26, 0, 0, FGameplayTag());

		Table->MarkPackageDirty();
		const FString FileName = FPackageName::LongPackageNameToFilename(TablePath, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		UPackage::SavePackage(Table->GetOutermost(), Table, *FileName, SaveArgs);
		UE_LOG(LogFeelEditor, Display, TEXT("[Wire] 已写回 %s"), *TablePath);
	}


	/** Combat.WireMixamoMoves —— 把三招指回原来的 Mixamo montage（重定向姿势没修好之前的兜底） */
	static void WireMixamoMoves(const TArray<FString>& Args, UWorld* World)
	{
		const FString TablePath = TEXT("/Game/Feel/Data/DT_CombatMoves");
		UDataTable* Table = LoadObject<UDataTable>(nullptr, *TablePath);
		if (!Table) { UE_LOG(LogFeelEditor, Error, TEXT("[WireMix] 找不到表")); return; }

		UAnimMontage* Montage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Feel/Montage/CrossPunch_Anim_mixamo_com_Montage.CrossPunch_Anim_mixamo_com_Montage"));
		if (!Montage)
		{
			Montage = LoadObject<UAnimMontage>(nullptr, TEXT("/Game/Feel/Montage/LightAttack01CrossPunch_Anim_mixamo_com_Montage.LightAttack01CrossPunch_Anim_mixamo_com_Montage"));
		}
		if (!Montage)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[WireMix] 找不到 Mixamo montage"));
			return;
		}

		for (const FName RowName : { FName(TEXT("CrossPunch_Anim1")), FName(TEXT("LightAttack02")), FName(TEXT("HeavyAttack01")) })
		{
			if (FCombatMoveRow* Row = Table->FindRow<FCombatMoveRow>(RowName, TEXT("WireMix"), false))
			{
				Row->Montage = Montage;
				UE_LOG(LogFeelEditor, Display, TEXT("[WireMix] %s → %s"), *RowName.ToString(), *Montage->GetName());
			}
		}
		Table->MarkPackageDirty();
		const FString FileName = FPackageName::LongPackageNameToFilename(TablePath, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		UPackage::SavePackage(Table->GetOutermost(), Table, *FileName, SaveArgs);
	}

	/** Combat.CompilePhases：换算通知为帧号并打印，不写表。 */
	static void CompilePhases(const TArray<FString>& Args, UWorld* World)
	{
		const FString TablePath = TEXT("/Game/Feel/Data/DT_CombatMoves");
		UDataTable* Table = LoadObject<UDataTable>(nullptr, *TablePath);
		if (!Table)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Compile] 找不到表 %s"), *TablePath);
			return;
		}

		TArray<FName> RowNames;
		if (Args.Num() > 0)
		{
			for (const FString& Arg : Args)
			{
				RowNames.Add(FName(*Arg));
			}
		}
		else
		{
			RowNames = Table->GetRowNames();
		}

		int32 CompiledCount = 0;
		int32 SkippedCount = 0;

		for (const FName& RowName : RowNames)
		{
			FCombatMoveRow* Row = Table->FindRow<FCombatMoveRow>(RowName, TEXT("CompilePhases"), false);
			if (!Row)
			{
				continue;
			}

			UAnimMontage* Montage = Row->Montage.LoadSynchronous();
			if (!Montage)
			{
				UE_LOG(LogFeelEditor, Warning, TEXT("[Compile] %s：没有绑定 Montage，跳过"), *RowName.ToString());
				++SkippedCount;
				continue;
			}

			const float Rate = static_cast<float>(FMath::Max(1, Row->FrameRate));
			auto ToFrame = [Rate](float Seconds) { return FMath::RoundToInt(Seconds * Rate); };

			int32 ActiveStart = INDEX_NONE;
			int32 ActiveEndExclusive = INDEX_NONE;
			int32 ComboStart = INDEX_NONE;
			int32 ComboEndExclusive = INDEX_NONE;
			int32 StartupEndExclusive = INDEX_NONE;
			int32 RecoveryStart = INDEX_NONE;
			int32 IFrameOpen = INDEX_NONE;
			int32 IFrameClose = INDEX_NONE;
			int32 MoveFreeStart = INDEX_NONE;
			bool bSawPhase = false;
			TArray<FCombatWindow> CancelWindows;
			TArray<FString> Notes;

			for (const FAnimNotifyEvent& Event : Montage->Notifies)
			{
				UAnimNotifyState* State = Event.NotifyStateClass.Get();
				if (!State)
				{
					continue;
				}

				const int32 StartFrame = ToFrame(Event.GetTriggerTime());
				int32 EndExclusive = ToFrame(Event.GetEndTriggerTime());
				if (EndExclusive <= StartFrame)
				{
					EndExclusive = StartFrame + 1;
				}

				if (const UAnimNotifyState_FeelSegment* Segment = Cast<UAnimNotifyState_FeelSegment>(State))
				{
					bSawPhase = true;
					switch (Segment->Segment)
					{
					case EFeelSegmentKind::Active:
						ActiveStart = (ActiveStart == INDEX_NONE) ? StartFrame : FMath::Min(ActiveStart, StartFrame);
						ActiveEndExclusive = (ActiveEndExclusive == INDEX_NONE) ? EndExclusive : FMath::Max(ActiveEndExclusive, EndExclusive);
						break;
					case EFeelSegmentKind::Combo:
						ComboStart = (ComboStart == INDEX_NONE) ? StartFrame : FMath::Min(ComboStart, StartFrame);
						ComboEndExclusive = (ComboEndExclusive == INDEX_NONE) ? EndExclusive : FMath::Max(ComboEndExclusive, EndExclusive);
						break;
					case EFeelSegmentKind::Startup:
						// 不落表（前摇 = 判定段起点），只用来校验四段是否首尾相接
						StartupEndExclusive = (StartupEndExclusive == INDEX_NONE) ? EndExclusive : FMath::Max(StartupEndExclusive, EndExclusive);
						break;
					case EFeelSegmentKind::Recovery:
						RecoveryStart = (RecoveryStart == INDEX_NONE) ? StartFrame : FMath::Min(RecoveryStart, StartFrame);
						break;
					default:
						break;
					}
				}
				else if (const UAnimNotifyState_FeelWindow* Window = Cast<UAnimNotifyState_FeelWindow>(State))
				{
					switch (Window->Kind)
					{
					case EFeelWindowKind::Cancel:
						{
							FCombatWindow W;
							W.OpenFrame = StartFrame;
							W.CloseFrame = EndExclusive - 1;
							CancelWindows.Add(W);
						}
						break;
					case EFeelWindowKind::IFrame:
						IFrameOpen = (IFrameOpen == INDEX_NONE) ? StartFrame : FMath::Min(IFrameOpen, StartFrame);
						IFrameClose = (IFrameClose == INDEX_NONE) ? EndExclusive - 1 : FMath::Max(IFrameClose, EndExclusive - 1);
						break;
					case EFeelWindowKind::MoveFree:
						MoveFreeStart = (MoveFreeStart == INDEX_NONE) ? StartFrame : FMath::Min(MoveFreeStart, StartFrame);
						break;
					case EFeelWindowKind::TurnAim:
						Notes.Add(TEXT("TurnAim 未映射到表列"));
						break;
					default:
						break;
					}
				}
			}

			if (!bSawPhase || ActiveStart == INDEX_NONE)
			{
				UE_LOG(LogFeelEditor, Warning,
					TEXT("[Compile] %s：蒙太奇上没有 Feel 阶段通知（至少需要一个「判定 Active」），跳过"),
					*RowName.ToString());
				++SkippedCount;
				continue;
			}

			const int32 TotalFrames = FMath::Max(1, ToFrame(Montage->GetPlayLength()));
			const int32 Startup = FMath::Clamp(ActiveStart, 0, TotalFrames - 1);
			const int32 Active = FMath::Clamp(ActiveEndExclusive - Startup, 1, TotalFrames - Startup);
			const int32 Recovery = FMath::Max(0, TotalFrames - Startup - Active);

			// 只报告，不写表：Gameplay 已经在运行时直接读通知了。
			// 表里的三段只是派生快照，写回去只会制造第二份真相。
			if (CancelWindows.Num() > 0)
			{
				CancelWindows.Sort([](const FCombatWindow& A, const FCombatWindow& B) { return A.OpenFrame < B.OpenFrame; });
			}

			const int32 ComboOpenReport = (ComboStart != INDEX_NONE) ? ComboStart : INDEX_NONE;
			const int32 ComboCloseReport = (ComboStart != INDEX_NONE) ? (ComboEndExclusive - 1) : INDEX_NONE;
			const int32 IFrameOpenReport = (IFrameOpen != INDEX_NONE) ? IFrameOpen : Row->IFrameStart;
			const int32 IFrameCloseReport = (IFrameOpen != INDEX_NONE) ? IFrameClose : Row->IFrameEnd;
			const int32 MoveFreeReport = (MoveFreeStart != INDEX_NONE) ? FMath::Max(0, MoveFreeStart - 1) : Row->MoveCancelFrame;

			// 四段应当首尾相接；断开说明拖边界时漏了一段，读出来的前后摇会与实际不符
			{
				const int32 ComboBegin = (ComboStart != INDEX_NONE) ? ComboStart : ActiveEndExclusive;
				const int32 ComboFinish = (ComboStart != INDEX_NONE) ? ComboEndExclusive : ActiveEndExclusive;
				if (StartupEndExclusive != INDEX_NONE && StartupEndExclusive != Startup)
				{
					UE_LOG(LogFeelEditor, Warning,
						TEXT("[Compile] %s：Startup 段结束于第 %d 帧，但 Active 段从 %d 开始——中间有缝，前摇按 Active 起点算"),
						*RowName.ToString(), StartupEndExclusive, Startup);
				}
				if (ComboStart != INDEX_NONE && ComboStart != ActiveEndExclusive)
				{
					UE_LOG(LogFeelEditor, Warning,
						TEXT("[Compile] %s：Combo 段从第 %d 帧开始，但 Active 段结束于 %d——中间有缝，连段窗口按通知位置算"),
						*RowName.ToString(), ComboStart, ActiveEndExclusive);
				}
				if (RecoveryStart != INDEX_NONE && RecoveryStart != ComboFinish)
				{
					UE_LOG(LogFeelEditor, Warning,
						TEXT("[Compile] %s：Recovery 段从第 %d 帧开始，但 Combo/Active 结束于 %d——中间有缝，后摇含这段缝"),
						*RowName.ToString(), RecoveryStart, ComboFinish);
				}
				(void)ComboBegin;
			}

			++CompiledCount;
			UE_LOG(LogFeelEditor, Display,
				TEXT("[Compile] %s：总 %d 帧 @%dfps（前摇 %d / 判定 %d / 后摇 %d）｜连段 %d-%d｜取消 %d 段｜无敌 %d-%d｜可移动 from %d%s%s"),
				*RowName.ToString(), TotalFrames, Row->FrameRate, Startup, Active, Recovery,
				ComboOpenReport, ComboCloseReport, CancelWindows.Num(),
				IFrameOpenReport, IFrameCloseReport, MoveFreeReport,
				Notes.Num() > 0 ? TEXT("｜") : TEXT(""),
				Notes.Num() > 0 ? *FString::Join(Notes, TEXT("; ")) : TEXT(""));
		}

		UE_LOG(LogFeelEditor, Display,
			TEXT("[Compile] 完成：%d 行已报告，%d 行跳过。**未写表**——Gameplay 以蒙太奇通知为准"),
			CompiledCount, SkippedCount);
	}

	/** Combat.SeedFeelSegments：清旧分段，按 1/4 铺四段。会覆盖手调边界。 */
	static void SeedSegmentsOnMontage(UAnimMontage* Montage)
	{
		if (!Montage)
		{
			return;
		}

		Montage->Notifies.RemoveAll([](const FAnimNotifyEvent& Event)
		{
			return Cast<UAnimNotifyState_FeelSegment>(Event.NotifyStateClass.Get()) != nullptr;
		});

		const float Length = Montage->GetPlayLength();
		const float Step = Length / 4.f;
		const EFeelSegmentKind Kinds[4] =
		{
			EFeelSegmentKind::Startup,
			EFeelSegmentKind::Active,
			EFeelSegmentKind::Combo,
			EFeelSegmentKind::Recovery,
		};

		for (int32 Index = 0; Index < 4; ++Index)
		{
			FAnimNotifyEvent Event;
			UAnimNotifyState_FeelSegment* State = NewObject<UAnimNotifyState_FeelSegment>(Montage);
			State->Segment = Kinds[Index];
			Event.NotifyStateClass = State;
			Event.NotifyName = FName(TEXT("FeelSegment"));
			Event.SetTime(Step * Index);
			Event.SetDuration(Step);
			Montage->Notifies.Add(Event);
		}

		Montage->SortNotifies();

		// 面板订阅了 UAnimSequenceBase::OnNotifyChanged，而 RefreshCacheData 会广播它，
		// 于是轨道会自己重建——不需要重开编辑器。
		Montage->RefreshCacheData();
		Montage->MarkPackageDirty();

		const FString MontageFile = FPackageName::LongPackageNameToFilename(
			Montage->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs MontageSave;
		MontageSave.TopLevelFlags = RF_Public | RF_Standalone;
		MontageSave.SaveFlags = SAVE_NoError;

		// 播种只是铺初始四等分，不该立刻回写表——作者还要拖边界
		bSuppressFeelAutoCompile = true;
		UPackage::SavePackage(Montage->GetOutermost(), Montage, *MontageFile, MontageSave);
		bSuppressFeelAutoCompile = false;

		UE_LOG(LogFeelEditor, Display, TEXT("[Seed] 四段各 %.3fs（总 %.3fs）→ %s"),
			Step, Length, *Montage->GetName());
	}

	static void SeedFeelSegments(const TArray<FString>& Args, UWorld* World)
	{
		UDataTable* Table = LoadObject<UDataTable>(nullptr, TEXT("/Game/Feel/Data/DT_CombatMoves"));
		if (!Table)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[Seed] 找不到 DT_CombatMoves"));
			return;
		}

		TArray<FName> RowNames;
		if (Args.Num() > 0)
		{
			for (const FString& Arg : Args)
			{
				RowNames.Add(FName(*Arg));
			}
		}
		else
		{
			RowNames = Table->GetRowNames();
		}

		int32 Seeded = 0;
		for (const FName& RowName : RowNames)
		{
			FCombatMoveRow* Row = Table->FindRow<FCombatMoveRow>(RowName, TEXT("SeedFeelSegments"), false);
			if (!Row)
			{
				continue;
			}
			UAnimMontage* Montage = Row->Montage.LoadSynchronous();
			if (!Montage)
			{
				UE_LOG(LogFeelEditor, Warning, TEXT("[Seed] %s：没有绑定 Montage，跳过"), *RowName.ToString());
				continue;
			}

			SeedSegmentsOnMontage(Montage);
			++Seeded;
			UE_LOG(LogFeelEditor, Display, TEXT("[Seed] %s：已铺四等分"), *RowName.ToString());
		}

		UE_LOG(LogFeelEditor, Display, TEXT("[Seed] 完成：%d 个蒙太奇已铺分段（保存后 Gameplay 直接生效）"), Seeded);
	}

	// -----------------------------------------------------------------------
	// P4 验收：窗口与输入标签（幂等，可用 -ExecCmds 驱动）
	// -----------------------------------------------------------------------

	/** 存盘工具：蒙太奇 / 表的保存参数在项目里已踩过坑，这里统一 */
	static void SaveAssetPackage(UObject* Asset, bool& bSuppress)
	{
		if (!Asset)
		{
			return;
		}
		Asset->MarkPackageDirty();
		const FString FileName = FPackageName::LongPackageNameToFilename(
			Asset->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		bSuppress = true;
		UPackage::SavePackage(Asset->GetOutermost(), Asset, *FileName, SaveArgs);
		bSuppress = false;
	}

	/** Combat.SetInputTags <行名> <标签...>（空 = 清空） */
	static void SetRowInputTags(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[P4] 用法：Combat.SetInputTags <行名> <标签...>"));
			return;
		}

		UDataTable* Table = LoadObject<UDataTable>(nullptr, TEXT("/Game/Feel/Data/DT_CombatMoves"));
		FCombatMoveRow* Row = Table ? Table->FindRow<FCombatMoveRow>(FName(*Args[0]), TEXT("SetInputTags"), false) : nullptr;
		if (!Row)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[P4] 找不到行 %s"), *Args[0]);
			return;
		}

		Row->InputTags.Reset();
		for (int32 Index = 1; Index < Args.Num(); ++Index)
		{
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*Args[Index]), false);
			if (Tag.IsValid())
			{
				Row->InputTags.AddTag(Tag);
			}
			else
			{
				UE_LOG(LogFeelEditor, Warning, TEXT("[P4] 未知标签 %s"), *Args[Index]);
			}
		}

		SaveAssetPackage(Table, bSuppressFeelAutoCompile);
		UE_LOG(LogFeelEditor, Display, TEXT("[P4] %s.InputTags = %s（已保存）"),
			*Args[0], *Row->InputTags.ToStringSimple());
	}

	/** Combat.SetCancelTargets <行名> <标签...>（空 = 清空） */
	static void SetRowCancelTargets(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[P4] 用法：Combat.SetCancelTargets <行名> <标签...>"));
			return;
		}

		UDataTable* Table = LoadObject<UDataTable>(nullptr, TEXT("/Game/Feel/Data/DT_CombatMoves"));
		FCombatMoveRow* Row = Table ? Table->FindRow<FCombatMoveRow>(FName(*Args[0]), TEXT("SetCancelTargets"), false) : nullptr;
		if (!Row)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[P4] 找不到行 %s"), *Args[0]);
			return;
		}

		Row->CancelTargets.Reset();
		for (int32 Index = 1; Index < Args.Num(); ++Index)
		{
			const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(*Args[Index]), false);
			if (Tag.IsValid())
			{
				Row->CancelTargets.AddTag(Tag);
			}
			else
			{
				UE_LOG(LogFeelEditor, Warning, TEXT("[P4] 未知标签 %s"), *Args[Index]);
			}
		}

		SaveAssetPackage(Table, bSuppressFeelAutoCompile);
		UE_LOG(LogFeelEditor, Display, TEXT("[P4] %s.CancelTargets = %s（已保存）"),
			*Args[0], *Row->CancelTargets.ToStringSimple());
	}

	/** Combat.SetPriority <行名> <优先级>：A4-4 需要两行优先级不同 */
	static void SetRowPriority(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[P4] 用法：Combat.SetPriority <行名> <优先级>"));
			return;
		}

		UDataTable* Table = LoadObject<UDataTable>(nullptr, TEXT("/Game/Feel/Data/DT_CombatMoves"));
		FCombatMoveRow* Row = Table ? Table->FindRow<FCombatMoveRow>(FName(*Args[0]), TEXT("SetPriority"), false) : nullptr;
		if (!Row)
		{
			UE_LOG(LogFeelEditor, Error, TEXT("[P4] 找不到行 %s"), *Args[0]);
			return;
		}

		Row->Priority = FCString::Atoi(*Args[1]);
		SaveAssetPackage(Table, bSuppressFeelAutoCompile);
		UE_LOG(LogFeelEditor, Display, TEXT("[P4] %s.Priority = %d（已保存）"), *Args[0], Row->Priority);
	}

	static FAutoConsoleCommandWithWorldAndArgs GCombatSetPriority(
		TEXT("Combat.SetPriority"),
		TEXT("P4：写招式行优先级：Combat.SetPriority <行名> <优先级>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetRowPriority));

	static FAutoConsoleCommandWithWorldAndArgs GCombatSetInputTags(
		TEXT("Combat.SetInputTags"),
		TEXT("P4：写招式行的 InputTags：Combat.SetInputTags <行名> <标签...>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetRowInputTags));

	static FAutoConsoleCommandWithWorldAndArgs GCombatSetCancelTargets(
		TEXT("Combat.SetCancelTargets"),
		TEXT("P4：写招式行的 CancelTargets：Combat.SetCancelTargets <行名> <标签...>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetRowCancelTargets));

	// 注册成控制台命令，才能在无人值守时用 -ExecCmds 跑（P1 的自动导入就靠它）
	static FAutoConsoleCommandWithWorldAndArgs GCombatWireMix(
		TEXT("Combat.WireMixamoMoves"),
		TEXT("把三招指回 Mixamo montage（兜底）"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&WireMixamoMoves));

	static FAutoConsoleCommandWithWorldAndArgs GCombatSeedSegments(
		TEXT("Combat.SeedFeelSegments"),
		TEXT("把 Startup/Active/Combo/Recovery 四段平均铺到蒙太奇：Combat.SeedFeelSegments [行名...]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SeedFeelSegments));

	static FAutoConsoleCommandWithWorldAndArgs GCombatCompilePhases(
		TEXT("Combat.CompilePhases"),
		TEXT("把蒙太奇通知换算成帧号并打印（不写表）：Combat.CompilePhases [行名...]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CompilePhases));

	static FAutoConsoleCommandWithWorldAndArgs GCombatWire(
		TEXT("Combat.WireQuaterniusMoves"),
		TEXT("把三招接到 Quaternius 重定向后的 montage 上"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&WireQuaterniusMoves));

	static FAutoConsoleCommandWithWorldAndArgs GCombatRetarget(
		TEXT("Combat.RetargetByName"),
		TEXT("按规范化骨名重定向：Combat.RetargetByName <源序列> <目标网格/骨架> <资产名> [目标目录]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RetargetByNameArgs));

	static FAutoConsoleCommandWithWorldAndArgs GCombatCreateMontage(
		TEXT("Combat.CreateMontageFromAnim"),
		TEXT("从 AnimSequence 生成单段 Montage（槽 DefaultSlot）：Combat.CreateMontageFromAnim <序列路径> <资产名> [目标目录]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CreateMontageFromAnimArgs));

	static FAutoConsoleCommandWithWorldAndArgs GCombatCreateMontageMulti(
		TEXT("Combat.CreateMontageFromAnims"),
		TEXT("把多段动画拼成一个 Montage：Combat.CreateMontageFromAnims <资产名> <目标目录> <序列路径...>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CreateMontageFromAnimsArgs));

	static FAutoConsoleCommandWithWorldAndArgs GCombatSetFeelSegments(
		TEXT("Combat.SetFeelSegments"),
		TEXT("按帧区间重铺 FeelSegment 通知：Combat.SetFeelSegments <Montage> <帧率> <Startup起> <Startup止> <Active起> <Active止> <Combo起> <Combo止> <Recovery起> <Recovery止>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetFeelSegmentsArgs));

	static FAutoConsoleCommandWithWorldAndArgs GCombatDumpMontageNotifies(
		TEXT("Combat.DumpMontageNotifies"),
		TEXT("诊断：打印蒙太奇的通知与轨道：Combat.DumpMontageNotifies <Montage 路径>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&DumpMontageNotifiesArgs));

	static FAutoConsoleCommandWithWorldAndArgs GCombatSetRowMontage(
		TEXT("Combat.SetRowMontage"),
		TEXT("改招式行的 Montage 指向：Combat.SetRowMontage <行名> <Montage 路径>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetRowMontageArgs));

	static FAutoConsoleCommandWithWorldAndArgs GCombatImportAuto(
		TEXT("Combat.ImportAuto"),
		TEXT("按扩展名自动导入（glb/gltf 走 Interchange）：Combat.ImportAuto <绝对路径> [目标目录]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ImportAuto));

	static FAutoConsoleCommandWithWorldAndArgs GCombatImportFbx(
		TEXT("Combat.ImportFbx"),
		TEXT("自动化导入 FBX：Combat.ImportFbx <绝对路径> [目标目录，默认 /Game/Feel/Mixamo]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ImportFbx));

	// ---- 资产维护：原先由 EXEditor 模块启动 25 秒后自动执行，会在每次启动编辑器时重写资产。
	//      已改为显式命令，需要时手动跑一次（与 Combat.Set* 的处理一致：保留能力，去掉自动执行）。
	static FAutoConsoleCommand GFeelReimportMixamo(
		TEXT("Feel.ReimportMixamo"),
		TEXT("重导 CH45_TPose.fbx 到 /Game/Feel/MixamoT（bReplaceExisting，会覆盖同名资产）"),
		FConsoleCommandDelegate::CreateStatic(&FeelReimportMixamo));

	static FAutoConsoleCommand GFeelCopyAnimToSkeleton(
		TEXT("Feel.CopyAnimToSkeleton"),
		TEXT("把 CrossPunch_Anim_mixamo_com 的骨骼轨道复制到 /Game/Feel/MixamoT/CrossPunch_Anim（会覆盖）"),
		FConsoleCommandDelegate::CreateStatic(&FeelCopyAnimToNewSkeleton));

	static FAutoConsoleCommand GFeelCheckSkeletons(
		TEXT("Feel.CheckSkeletons"),
		TEXT("打印骨架参考姿势与手臂夹角（T-pose / A-pose 判据），只读"),
		FConsoleCommandDelegate::CreateStatic(&FeelCheckSkeletons));

	static FAutoConsoleCommand GFeelMeasureRetarget(
		TEXT("Feel.MeasureRetarget"),
		TEXT("测量 CrossPunch 重定向质量（长度/内容对照），只读"),
		FConsoleCommandDelegate::CreateStatic(&FeelLabMeasureRetarget));
}


/** 【已停用】保存后写回表；保留以便将来烘焙只读数据。 */
void FeelAutoCompileOnMontageSaved(const FString& PackageFileName, UPackage* Package, FObjectPostSaveContext Context)
{
	if (bSuppressFeelAutoCompile || !Package)
	{
		return;
	}

	UAnimMontage* Montage = Cast<UAnimMontage>(Package->FindAssetInPackage());
	if (!Montage)
	{
		return;
	}

	// 必须挂了分段才写回——否则任何一次蒙太奇保存都会改写表
	bool bHasSegment = false;
	for (const FAnimNotifyEvent& Event : Montage->Notifies)
	{
		if (Cast<UAnimNotifyState_FeelSegment>(Event.NotifyStateClass.Get()))
		{
			bHasSegment = true;
			break;
		}
	}
	if (!bHasSegment)
	{
		return;
	}

	UDataTable* Table = LoadObject<UDataTable>(nullptr, TEXT("/Game/Feel/Data/DT_CombatMoves"));
	if (!Table)
	{
		return;
	}

	const FSoftObjectPath MontagePath(Montage);
	TArray<FString> RowNames;
	for (const FName& RowName : Table->GetRowNames())
	{
		const FCombatMoveRow* Row = Table->FindRow<FCombatMoveRow>(RowName, TEXT("AutoCompile"), false);
		if (Row && Row->Montage.ToSoftObjectPath() == MontagePath)
		{
			RowNames.Add(RowName.ToString());
		}
	}

	if (RowNames.Num() == 0)
	{
		return;
	}

	UE_LOG(LogFeelEditor, Display,
		TEXT("[AutoCompile] %s 已保存 → 排队写回 %d 行（%s）"),
		*Montage->GetName(), RowNames.Num(), *FString::Join(RowNames, TEXT(", ")));

	// 不能在保存回调里直接再存盘：CompilePhases 结尾会 SavePackage(表)，
	// 那是在 DelegateBroadcast 内部触发第二次保存，属于重入。
	// 排到下一段 GameThread 任务里执行，回调先返回。
	AsyncTask(ENamedThreads::GameThread, [RowNames]()
	{
		FeelEditorCommands::CompilePhases(RowNames, nullptr);
	});
}

/**
 * 右键菜单入口：把四段铺到"当前正在编辑的 Montage"上。
 *
 * 为什么不用菜单上下文里传进来的序列：那个 UAnimNotifyPanelContextMenuContext 定义在
 * Persona 模块的 Private 目录，没有导出，我们 Cast 不了。打开中的资产是等价的替代信息。
 */
void FeelSeedSegmentsOnOpenAsset()
{
	if (!GEditor)
	{
		return;
	}

	UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (!AssetEditors)
	{
		return;
	}

	// 只处理"恰好打开了一个 Montage"的情况。
	// 为什么不遍历所有打开中的资产：SeedSegmentsOnMontage 会先清空再存盘，
	// 同时开着两个蒙太奇时右键一次就会把另一个也覆盖掉。
	TArray<UAnimMontage*> OpenMontages;
	for (UObject* Asset : AssetEditors->GetAllEditedAssets())
	{
		if (UAnimMontage* Montage = Cast<UAnimMontage>(Asset))
		{
			OpenMontages.Add(Montage);
		}
	}

	if (OpenMontages.Num() == 0)
	{
		UE_LOG(LogFeelEditor, Warning,
			TEXT("[Seed] 当前没有打开中的 Montage——先打开要铺分段的蒙太奇，再右键"));
		return;
	}

	if (OpenMontages.Num() > 1)
	{
		// 不猜：宁可什么都不做，也不覆盖到别的蒙太奇
		FString Names;
		for (const UAnimMontage* Montage : OpenMontages)
		{
			Names += Montage->GetName() + TEXT("  ");
		}
		UE_LOG(LogFeelEditor, Warning,
			TEXT("[Seed] 同时开着 %d 个 Montage（%s），不知道你想铺哪一个。先只留一个，或用 Combat.SeedFeelSegments <行名>"),
			OpenMontages.Num(), *Names);
		return;
	}

	FeelEditorCommands::SeedSegmentsOnMontage(OpenMontages[0]);
}

// ---------------------------------------------------------------------------
// Mixamo → UEFN 骨骼移植
// 为什么不用 IK Retargeter：5.6 起重定向器改成 op 栈，链映射存在 op 资产里，
// 编辑器侧配置稍有偏差就整段输出成 T-pose（本项目已经踩到）。这里直接按语义映射
// 逐骨复制局部变换，结果确定、可复现、可在启动时自愈。
// ---------------------------------------------------------------------------
namespace FeelBoneMap
{
	struct FPair { const TCHAR* Source; const TCHAR* Target; };

	// Mixamo(mixamorig:*) → UE5/UEFN Mannequin 命名
	static const FPair Pairs[] =
	{
		{ TEXT("Hips"),       TEXT("pelvis") },
		{ TEXT("Spine"),      TEXT("spine_01") },
		{ TEXT("Spine1"),     TEXT("spine_02") },
		{ TEXT("Spine2"),     TEXT("spine_03") },
		{ TEXT("Neck"),       TEXT("neck_01") },
		{ TEXT("Head"),       TEXT("head") },
		{ TEXT("LeftShoulder"), TEXT("clavicle_l") },
		{ TEXT("LeftArm"),    TEXT("upperarm_l") },
		{ TEXT("LeftForeArm"), TEXT("lowerarm_l") },
		{ TEXT("LeftHand"),   TEXT("hand_l") },
		{ TEXT("RightShoulder"), TEXT("clavicle_r") },
		{ TEXT("RightArm"),   TEXT("upperarm_r") },
		{ TEXT("RightForeArm"), TEXT("lowerarm_r") },
		{ TEXT("RightHand"),  TEXT("hand_r") },
		{ TEXT("LeftUpLeg"),  TEXT("thigh_l") },
		{ TEXT("LeftLeg"),    TEXT("calf_l") },
		{ TEXT("LeftFoot"),   TEXT("foot_l") },
		{ TEXT("LeftToeBase"), TEXT("ball_l") },
		{ TEXT("RightUpLeg"), TEXT("thigh_r") },
		{ TEXT("RightLeg"),   TEXT("calf_r") },
		{ TEXT("RightFoot"),  TEXT("foot_r") },
		{ TEXT("RightToeBase"), TEXT("ball_r") },
	};
}

#if 0  // 手动重定向方案取代，保留实现备查
static UAnimSequence* BoneMapRetarget(UAnimSequence* Source, USkeleton* TargetSkeleton, const FString& AssetName)
{
	if (!Source || !TargetSkeleton)
	{
		return nullptr;
	}

	const IAnimationDataModel* SourceModel = Source->GetDataModel();
	if (!SourceModel)
	{
		return nullptr;
	}

	const int32 LastFrame = SourceModel->GetNumberOfKeys() - 1;
	if (LastFrame < 1)
	{
		return nullptr;
	}

	const FString PackageName = FString::Printf(TEXT("/Game/Feel/Mixamo/%s"), *AssetName);
	UPackage* Package = CreatePackage(*PackageName);

	UAnimSequence* Result = FindObject<UAnimSequence>(Package, *AssetName);
	if (!Result)
	{
		Result = NewObject<UAnimSequence>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
		FAssetRegistryModule::AssetCreated(Result);
	}
	Result->SetSkeleton(TargetSkeleton);

	TScriptInterface<IAnimationDataController> Controller = Result->GetDataModel()->GetController();
	Controller->InitializeModel();
	Controller->OpenBracket(FText::FromString(TEXT("Feel 骨骼移植")), false);
	Controller->SetFrameRate(SourceModel->GetFrameRate(), false);
	Controller->SetNumberOfFrames(FFrameNumber(LastFrame), false);

	const FReferenceSkeleton& RefSkeleton = TargetSkeleton->GetReferenceSkeleton();
	int32 MappedCount = 0;

	for (const FeelBoneMap::FPair& Pair : FeelBoneMap::Pairs)
	{
		// 源骨骼可能带 mixamorig: 前缀，两种都试
		FName SourceBone(*Pair.Source);
		if (SourceModel->GetBoneTrackByName(SourceBone) == nullptr)
		{
			SourceBone = FName(*FString::Printf(TEXT("mixamorig:%s"), Pair.Source));
			if (SourceModel->GetBoneTrackByName(SourceBone) == nullptr)
			{
				continue;
			}
		}

		const FName TargetBone(*Pair.Target);
		if (RefSkeleton.FindBoneIndex(TargetBone) == INDEX_NONE)
		{
			continue;
		}

		TArray<FVector3f> Positions;
		TArray<FQuat4f> Rotations;
		TArray<FVector3f> Scales;
		Positions.Reserve(LastFrame + 1);
		Rotations.Reserve(LastFrame + 1);
		Scales.Reserve(LastFrame + 1);

		for (int32 Frame = 0; Frame <= LastFrame; ++Frame)
		{
			const FTransform Xform = SourceModel->EvaluateBoneTrackTransform(
				SourceBone, FFrameTime(Frame), EAnimInterpolationType::Linear);
			Positions.Add(FVector3f(Xform.GetLocation()));
			Rotations.Add(FQuat4f(Xform.GetRotation()));
			Scales.Add(FVector3f(Xform.GetScale3D()));
		}

		Controller->AddBoneCurve(TargetBone, false);
		Controller->SetBoneTrackKeys(TargetBone, Positions, Rotations, Scales, false);
		++MappedCount;
	}

	Controller->CloseBracket(true);
	Controller->NotifyPopulated();
	NewAnim->PostEditChange();
	Result->MarkPackageDirty();
	Package->MarkPackageDirty();

	const FString FileName = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	UPackage::SavePackage(Package, Result, *FileName, SaveArgs);

	UE_LOG(LogFeelEditor, Display, TEXT("[Feel] 骨骼移植完成：%s → %s（%d 根骨，%d 帧）"),
		*Source->GetName(), *AssetName, MappedCount, LastFrame + 1);
	return Result;
}
#endif

// ---------------------------------------------------------------------------
// 按「规范化骨名」重定向：Quaternius(DEF-hand.L) → UEFN(hand_l)
//
// 为什么不维护映射表：两套命名的差异只是前缀/分隔符/序号补零，规范化后能直接对上；
// 只有 toe→ball 这类语义差异需要特判。表会漂移，规范化不会。
// ---------------------------------------------------------------------------
namespace FeelRetargetByName
{
	static FString Norm(const FString& In)
	{
		FString S = In.ToLower();
		S.ReplaceInline(TEXT("mixamorig:"), TEXT(""));
		S.ReplaceInline(TEXT("def-"), TEXT(""));
		S.ReplaceInline(TEXT("def_"), TEXT(""));
		S.ReplaceInline(TEXT("_"), TEXT(""));
		S.ReplaceInline(TEXT("."), TEXT(""));
		S.ReplaceInline(TEXT("001"), TEXT("1"));
		S.ReplaceInline(TEXT("01"), TEXT("1"));
		S.ReplaceInline(TEXT("02"), TEXT("2"));
		S.ReplaceInline(TEXT("03"), TEXT("3"));
		S.ReplaceInline(TEXT("toe"), TEXT("ball"));
		// Quaternius/Rigify 的手指带 f_ 前缀：DEF-f_index.01.L → findex1l；目标叫 index_01_l
		S.ReplaceInline(TEXT("findex"), TEXT("index"));
		S.ReplaceInline(TEXT("fmiddle"), TEXT("middle"));
		S.ReplaceInline(TEXT("fpinky"), TEXT("pinky"));
		S.ReplaceInline(TEXT("fring"), TEXT("ring"));
		S.ReplaceInline(TEXT("fthumb"), TEXT("thumb"));
		return S;
	}
}

static UAnimSequence* RetargetByBoneName(UAnimSequence* Source, USkeleton* TargetSkeleton,
	const FString& AssetName, const FString& DestPath)
{
	if (!Source || !TargetSkeleton)
	{
		return nullptr;
	}
	const IAnimationDataModel* SrcModel = Source->GetDataModel();
	USkeleton* SrcSkeleton = Source->GetSkeleton();
	if (!SrcModel || !SrcSkeleton)
	{
		return nullptr;
	}
	const int32 LastFrame = SrcModel->GetNumberOfKeys() - 1;
	if (LastFrame < 1)
	{
		return nullptr;
	}

	const FReferenceSkeleton& SrcRef = SrcSkeleton->GetReferenceSkeleton();
	const FReferenceSkeleton& TgtRef = TargetSkeleton->GetReferenceSkeleton();

	// —— 源骨名（规范化）→ 索引 ——
	TArray<FName> SrcTracks;
	SrcModel->GetBoneTrackNames(SrcTracks);
	TMap<FString, FName> SrcTrackByNorm;
	for (const FName& Track : SrcTracks)
	{
		SrcTrackByNorm.Add(FeelRetargetByName::Norm(Track.ToString()), Track);
	}
	TMap<FString, int32> SrcIndexByNorm;
	for (int32 i = 0; i < SrcRef.GetNum(); ++i)
	{
		SrcIndexByNorm.Add(FeelRetargetByName::Norm(SrcRef.GetBoneName(i).ToString()), i);
	}

	// —— 映射：目标骨索引 → 源骨索引 ——
	TArray<int32> MapTgtToSrc;
	MapTgtToSrc.Init(INDEX_NONE, TgtRef.GetNum());
	int32 MappedCount = 0;
	for (int32 t = 0; t < TgtRef.GetNum(); ++t)
	{
		const FString N = FeelRetargetByName::Norm(TgtRef.GetBoneName(t).ToString());
		if (const int32* SrcIdx = SrcIndexByNorm.Find(N))
		{
			if (SrcTrackByNorm.Contains(N))
			{
				MapTgtToSrc[t] = *SrcIdx;
				++MappedCount;
			}
		}
	}
	if (MappedCount == 0)
	{
		UE_LOG(LogFeelEditor, Error, TEXT("[Feel] 骨名映射为空：源 %s → 目标 %s"), *SrcSkeleton->GetName(), *TargetSkeleton->GetName());
		return nullptr;
	}

	// —— rest 世界朝向（两侧都按父链累加）——
	auto BuildRestWorld = [](const FReferenceSkeleton& Ref)
	{
		const TArray<FTransform>& Pose = Ref.GetRefBonePose();
		TArray<FQuat> World;
		World.SetNum(Ref.GetNum());
		for (int32 i = 0; i < Ref.GetNum(); ++i)
		{
			const int32 Parent = Ref.GetParentIndex(i);
			World[i] = (Parent != INDEX_NONE ? World[Parent] : FQuat::Identity) * Pose[i].GetRotation();
		}
		return World;
	};
	const TArray<FQuat> SrcRest = BuildRestWorld(SrcRef);
	const TArray<FQuat> TgtRest = BuildRestWorld(TgtRef);

	// 标准世界空间重定向公式（不是 TgtRest*SrcRest^-1 * SrcAnim，那会把骨轴约定差异拧成 90°）：
	//     delta     = SrcAnimWorld * SrcRestWorld^-1     ← 源骨"从休息姿势转了多少"
	//     desired   = delta * TgtRestWorld               ← 把这个增量套到目标自己的休息姿势上
	// 这样目标保留自己的骨轴约定（UE 是 +X 沿骨，Blender/glTF 是 +Y 沿骨），只继承旋转量。
	TArray<FQuat> SrcRestInv;
	SrcRestInv.SetNum(SrcRef.GetNum());
	for (int32 i = 0; i < SrcRef.GetNum(); ++i)
	{
		SrcRestInv[i] = SrcRest[i].Inverse();
	}

	const FString PackageName = DestPath / AssetName;
	UPackage* Package = CreatePackage(*PackageName);
	UAnimSequence* Result = FindObject<UAnimSequence>(Package, *AssetName);
	if (!Result)
	{
		Result = NewObject<UAnimSequence>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
		FAssetRegistryModule::AssetCreated(Result);
	}
	if (!Result)
	{
		return nullptr;
	}
	Result->SetSkeleton(TargetSkeleton);

	TScriptInterface<IAnimationDataController> Controller = Result->GetDataModel()->GetController();
	Controller->InitializeModel();
	Controller->SetFrameRate(SrcModel->GetFrameRate(), false);
	Controller->SetNumberOfFrames(FFrameNumber(LastFrame), false);
	Controller->OpenBracket(FText::FromString(TEXT("RetargetByName(world)")), false);

	// 逐骨准备缓冲
	TArray<TArray<FVector3f>> Positions;
	TArray<TArray<FQuat4f>> Rotations;
	TArray<TArray<FVector3f>> Scales;
	Positions.SetNum(TgtRef.GetNum());
	Rotations.SetNum(TgtRef.GetNum());
	Scales.SetNum(TgtRef.GetNum());
	TArray<FName> TargetTracks;
	TargetTracks.SetNum(TgtRef.GetNum());

	const TArray<FTransform>& TgtPose = TgtRef.GetRefBonePose();
	for (int32 t = 0; t < TgtRef.GetNum(); ++t)
	{
		if (MapTgtToSrc[t] == INDEX_NONE)
		{
			continue;
		}
		TargetTracks[t] = TgtRef.GetBoneName(t);
		Positions[t].Reserve(LastFrame + 1);
		Rotations[t].Reserve(LastFrame + 1);
		Scales[t].Reserve(LastFrame + 1);
	}

	// 逐帧：源世界朝向 → 校正 → 目标局部 = 父世界^-1 * 期望世界
	const int32 SrcNum = SrcRef.GetNum();
	TArray<FQuat> SrcLocal; SrcLocal.SetNum(SrcNum);
	TArray<FQuat> SrcWorld; SrcWorld.SetNum(SrcNum);
	TArray<FQuat> TgtWorld; TgtWorld.SetNum(TgtRef.GetNum());

	for (int32 Frame = 0; Frame <= LastFrame; ++Frame)
	{
		// 源：本帧所有骨的局部旋转（没有 track 的骨用 rest）
		for (int32 i = 0; i < SrcNum; ++i)
		{
			SrcLocal[i] = SrcRef.GetRefBonePose()[i].GetRotation();
		}
		for (int32 i = 0; i < SrcNum; ++i)
		{
			const FName BoneName = SrcRef.GetBoneName(i);
			if (SrcModel->IsValidBoneTrackName(BoneName))
			{
				SrcLocal[i] = SrcModel->EvaluateBoneTrackTransform(BoneName, FFrameTime(Frame), EAnimInterpolationType::Linear).GetRotation();
			}
			const int32 Parent = SrcRef.GetParentIndex(i);
			SrcWorld[i] = ((Parent != INDEX_NONE) ? SrcWorld[Parent] : FQuat::Identity) * SrcLocal[i];
		}

		// 目标：按父序写局部旋转
		for (int32 t = 0; t < TgtRef.GetNum(); ++t)
		{
			const int32 Parent = TgtRef.GetParentIndex(t);
			const FQuat ParentWorld = (Parent != INDEX_NONE) ? TgtWorld[Parent] : FQuat::Identity;
			const int32 s = MapTgtToSrc[t];
			if (s == INDEX_NONE)
			{
				TgtWorld[t] = ParentWorld * TgtPose[t].GetRotation();
				continue;
			}
			const FQuat Delta = (SrcWorld[s] * SrcRestInv[s]).GetNormalized();
			const FQuat Desired = (Delta * TgtRest[t]).GetNormalized();
			const FQuat Local = (ParentWorld.Inverse() * Desired).GetNormalized();
			TgtWorld[t] = Desired;

			Positions[t].Add(FVector3f(TgtPose[t].GetLocation()));
			Rotations[t].Add(FQuat4f(Local));
			Scales[t].Add(FVector3f(TgtPose[t].GetScale3D()));
		}
	}

	for (int32 t = 0; t < TgtRef.GetNum(); ++t)
	{
		if (MapTgtToSrc[t] == INDEX_NONE)
		{
			continue;
		}
		Controller->AddBoneCurve(TargetTracks[t], false);
		Controller->SetBoneTrackKeys(TargetTracks[t], Positions[t], Rotations[t], Scales[t], false);
	}

	Controller->CloseBracket(true);
	Controller->NotifyPopulated();
	Result->MarkPackageDirty();
	Package->MarkPackageDirty();

	const FString FileName = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	UPackage::SavePackage(Package, Result, *FileName, SaveArgs);

	// —— 保真度自检：结果第 0 帧 vs 源第 0 帧（校正后）的世界朝向，应当接近 0° ——
	{
		const TCHAR* ProbeBones[] = { TEXT("upperarm_l"), TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"), TEXT("thigh_l") };
		for (const TCHAR* BoneName : ProbeBones)
		{
			const int32 TgtIdx = TgtRef.FindBoneIndex(FName(BoneName));
			if (TgtIdx == INDEX_NONE) continue;
			const int32 SrcIdx = MapTgtToSrc[TgtIdx];
			if (SrcIdx == INDEX_NONE) continue;

			TArray<FQuat> TW; TW.SetNum(TgtRef.GetNum());
			for (int32 t = 0; t < TgtRef.GetNum(); ++t)
			{
				const int32 Parent = TgtRef.GetParentIndex(t);
				const FQuat P = (Parent != INDEX_NONE) ? TW[Parent] : FQuat::Identity;
				FQuat Local = TgtPose[t].GetRotation();
				if (MapTgtToSrc[t] != INDEX_NONE) { Local = FQuat(Rotations[t][0]); }
				TW[t] = P * Local;
			}

			TArray<FQuat> SW; SW.SetNum(SrcRef.GetNum());
			for (int32 i = 0; i < SrcRef.GetNum(); ++i)
			{
				const FName BN = SrcRef.GetBoneName(i);
				FQuat Local = SrcRef.GetRefBonePose()[i].GetRotation();
				if (SrcModel->IsValidBoneTrackName(BN))
				{
					Local = SrcModel->EvaluateBoneTrackTransform(BN, FFrameTime(0), EAnimInterpolationType::Linear).GetRotation();
				}
				const int32 Parent = SrcRef.GetParentIndex(i);
				SW[i] = ((Parent != INDEX_NONE) ? SW[Parent] : FQuat::Identity) * Local;
			}

			// 比较骨骼 +X（UE 约定为沿骨方向）在两侧的世界指向差
			const FVector TgtDir = TW[TgtIdx].GetAxisX();
			const FVector SrcDir = SW[SrcIdx].GetAxisX();
			const double Ang = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp((double)FVector::DotProduct(TgtDir, SrcDir), -1.0, 1.0)));
			UE_LOG(LogFeelEditor, Display, TEXT("[RetargetCheck] %s：结果 vs 源 骨骼指向差 %.2f°"), BoneName, Ang);
		}
	}

	UE_LOG(LogFeelEditor, Display, TEXT("[Feel] 世界空间重定向完成：%s → %s（%d 根骨，%d 帧）"),
		*Source->GetName(), *AssetName, MappedCount, LastFrame + 1);
	return Result;
}

// ---------------------------------------------------------------------------
// U11：重定向失真量化
//
// 为什么不比世界坐标：源/目标骨架骨长不同，绝对位置差主要反映体格差异，不是重定向误差。
// 这里比较的是「每根骨相对自身静止姿势的旋转增量」，沿父子链累积后取两套骨架的角度差，
// 即：动作有没有被忠实传递，而不是两个人长得像不像。
// ---------------------------------------------------------------------------
static void MeasureRetargetQuality(UAnimSequence* Source, UAnimSequence* Target)
{
	if (!Source || !Target)
	{
		return;
	}

	USkeleton* SourceSkeleton = Source->GetSkeleton();
	USkeleton* TargetSkeleton = Target->GetSkeleton();
	const IAnimationDataModel* SourceModel = Source->GetDataModel();
	const IAnimationDataModel* TargetModel = Target->GetDataModel();
	if (!SourceSkeleton || !TargetSkeleton || !SourceModel || !TargetModel)
	{
		UE_LOG(LogFeelEditor, Warning, TEXT("[U11] 缺少骨架或数据模型，跳过量化"));
		return;
	}

	const FReferenceSkeleton& SourceRef = SourceSkeleton->GetReferenceSkeleton();
	const FReferenceSkeleton& TargetRef = TargetSkeleton->GetReferenceSkeleton();
	const TArray<FTransform>& SourceRest = SourceRef.GetRefBonePose();
	const TArray<FTransform>& TargetRest = TargetRef.GetRefBonePose();

	const int32 SourceLast = SourceModel->GetNumberOfKeys() - 1;
	const int32 TargetLast = TargetModel->GetNumberOfKeys() - 1;
	if (SourceLast < 1 || TargetLast < 1)
	{
		return;
	}

	// 沿链累积「相对 rest 的旋转增量」
	auto BuildAccumulatedDelta = [](const FReferenceSkeleton& Ref, const TArray<FTransform>& Rest,
		const IAnimationDataModel* Model, int32 Frame)
	{
		const int32 Num = Ref.GetNum();
		TArray<FQuat> Accum;
		Accum.SetNum(Num);

		for (int32 BoneIndex = 0; BoneIndex < Num; ++BoneIndex)
		{
			const FName BoneName = Ref.GetBoneName(BoneIndex);
			FTransform AnimXform = Rest[BoneIndex];
			if (Model->IsValidBoneTrackName(BoneName))
			{
				AnimXform = Model->EvaluateBoneTrackTransform(BoneName, FFrameTime(Frame), EAnimInterpolationType::Linear);
			}

			const FQuat Delta = Rest[BoneIndex].GetRotation().Inverse() * AnimXform.GetRotation();
			const int32 ParentIndex = Ref.GetParentIndex(BoneIndex);
			Accum[BoneIndex] = (ParentIndex != INDEX_NONE ? Accum[ParentIndex] : FQuat::Identity) * Delta;
		}
		return Accum;
	};

	struct FBoneStat
	{
		FString Name;
		double SumDeg = 0.0;
		double SumSqDeg = 0.0;
		double MaxDeg = 0.0;
		double MinDeg = 360.0;
		int32 Samples = 0;
	};

	TArray<FBoneStat> Stats;
	TSet<FName> Seen;

	double OverallSum = 0.0;
	double OverallSumSq = 0.0;
	double OverallMax = 0.0;
	int32 OverallSamples = 0;

	const int32 NumSamples = 32;
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		const float Alpha = NumSamples > 1 ? static_cast<float>(SampleIndex) / (NumSamples - 1) : 0.f;
		const int32 SourceFrame = FMath::RoundToInt(SourceLast * Alpha);
		const int32 TargetFrame = FMath::RoundToInt(TargetLast * Alpha);

		const TArray<FQuat> SourceAccum = BuildAccumulatedDelta(SourceRef, SourceRest, SourceModel, SourceFrame);
		const TArray<FQuat> TargetAccum = BuildAccumulatedDelta(TargetRef, TargetRest, TargetModel, TargetFrame);

		for (const FeelBoneMap::FPair& Pair : FeelBoneMap::Pairs)
		{
			const FName TargetBoneName(Pair.Target);
			const int32 TargetIndex = TargetRef.FindBoneIndex(TargetBoneName);
			if (TargetIndex == INDEX_NONE)
			{
				continue;
			}

			FName SourceBoneName(Pair.Source);
			int32 SourceIndex = SourceRef.FindBoneIndex(SourceBoneName);
			if (SourceIndex == INDEX_NONE)
			{
				SourceBoneName = FName(FString::Printf(TEXT("mixamorig:%s"), Pair.Source));
				SourceIndex = SourceRef.FindBoneIndex(SourceBoneName);
			}
			if (SourceIndex == INDEX_NONE)
			{
				continue;
			}

			const double AngleDeg = FMath::RadiansToDegrees(
				SourceAccum[SourceIndex].AngularDistance(TargetAccum[TargetIndex]));

			if (!Seen.Contains(TargetBoneName))
			{
				Seen.Add(TargetBoneName);
				FBoneStat NewStat;
				NewStat.Name = Pair.Target;
				Stats.Add(NewStat);
			}

			FBoneStat& Stat = Stats[Stats.Num() - 1];
			// 注意：Stat 可能不是当前骨（因为 Seen 判断在循环里），这里按名字查找更稳
			for (FBoneStat& Candidate : Stats)
			{
				if (Candidate.Name == Pair.Target)
				{
					Candidate.SumDeg += AngleDeg;
					Candidate.SumSqDeg += AngleDeg * AngleDeg;
					Candidate.MaxDeg = FMath::Max(Candidate.MaxDeg, AngleDeg);
					Candidate.MinDeg = FMath::Min(Candidate.MinDeg, AngleDeg);
					++Candidate.Samples;
					break;
				}
			}

			OverallSum += AngleDeg;
			OverallMax = FMath::Max(OverallMax, AngleDeg);
			OverallSumSq += AngleDeg * AngleDeg;
			++OverallSamples;
		}
	}

	if (OverallSamples == 0)
	{
		UE_LOG(LogFeelEditor, Warning, TEXT("[U11] 没有可比对的骨骼对"));
		return;
	}

	// —— 世界朝向误差：直接回答"肢体指向是否一致"（修复后的真正验收指标）——
	double DirSum = 0.0, DirMax = 0.0;
	int32 DirCount = 0;
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
	{
		const float Alpha = (NumSamples > 1) ? static_cast<float>(SampleIndex) / (NumSamples - 1) : 0.f;
		const int32 SourceFrame = FMath::RoundToInt(SourceLast * Alpha);
		const int32 TargetFrame = FMath::RoundToInt(TargetLast * Alpha);

		auto BuildWorld = [](const FReferenceSkeleton& Ref, const TArray<FTransform>& Rest,
			const IAnimationDataModel* Model, int32 Frame)
		{
			const int32 Num = Ref.GetNum();
			TArray<FQuat> World;
			World.SetNum(Num);
			for (int32 b = 0; b < Num; ++b)
			{
				const FName Name = Ref.GetBoneName(b);
				FTransform X = Rest[b];
				if (Model->IsValidBoneTrackName(Name))
				{
					X = Model->EvaluateBoneTrackTransform(Name, FFrameTime(Frame), EAnimInterpolationType::Linear);
				}
				const int32 Parent = Ref.GetParentIndex(b);
				World[b] = (Parent != INDEX_NONE ? World[Parent] : FQuat::Identity) * X.GetRotation();
			}
			return World;
		};

		const TArray<FQuat> SW = BuildWorld(SourceRef, SourceRest, SourceModel, SourceFrame);
		const TArray<FQuat> TW = BuildWorld(TargetRef, TargetRest, TargetModel, TargetFrame);

		for (const FeelBoneMap::FPair& Pair : FeelBoneMap::Pairs)
		{
			const int32 TI = TargetRef.FindBoneIndex(FName(Pair.Target));
			if (TI == INDEX_NONE) continue;
			FName SN(Pair.Source);
			int32 SI = SourceRef.FindBoneIndex(SN);
			if (SI == INDEX_NONE) { SN = FName(FString::Printf(TEXT("mixamorig:%s"), Pair.Source)); SI = SourceRef.FindBoneIndex(SN); }
			if (SI == INDEX_NONE) continue;

			const FVector SrcDir = SW[SI].GetForwardVector();
			const FVector TgtDir = TW[TI].GetForwardVector();
			const double Ang = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<double>(FVector::DotProduct(SrcDir, TgtDir)), -1.0, 1.0)));
			DirSum += Ang; DirMax = FMath::Max(DirMax, Ang); ++DirCount;
		}
	}

	if (DirCount > 0)
	{
		UE_LOG(LogFeelEditor, Display,
			TEXT("[U11] 世界朝向误差（修复验收）：平均 %.1f°，最大 %.1f°（%d 次比对）"),
			DirSum / DirCount, DirMax, DirCount);
	}

	Stats.Sort([](const FBoneStat& A, const FBoneStat& B) { return A.SumDeg > B.SumDeg; });

	const double OverallMean = OverallSum / OverallSamples;
	const double OverallVariance = FMath::Max(0.0, OverallSumSq / OverallSamples - OverallMean * OverallMean);
	const double OverallStd = FMath::Sqrt(OverallVariance);

	UE_LOG(LogFeelEditor, Display,
		TEXT("[U11] 重定向保真度：%d 帧采样 × %d 根骨，平均角度偏差 %.1f°，标准差 %.1f°（恒定偏差≈%.1f°），峰值 %.1f°"),
		NumSamples, Stats.Num(), OverallMean, OverallStd,
		FMath::Sqrt(FMath::Max(0.0, OverallMean * OverallMean - OverallVariance)), OverallMax);

	const int32 ReportCount = FMath::Min(6, Stats.Num());
	for (int32 Index = 0; Index < ReportCount; ++Index)
	{
		const FBoneStat& Stat = Stats[Index];
		const double Mean = Stat.Samples > 0 ? Stat.SumDeg / Stat.Samples : 0.0;
		const double Variance = Stat.Samples > 0 ? FMath::Max(0.0, Stat.SumSqDeg / Stat.Samples - Mean * Mean) : 0.0;
		UE_LOG(LogFeelEditor, Display,
			TEXT("[U11]   %-14s 平均 %6.1f°  标准差 %5.1f°  范围 %5.1f~%6.1f°"),
			*Stat.Name, Mean, FMath::Sqrt(Variance), Stat.MinDeg, Stat.MaxDeg);
	}
}


// 供 EXEditor 模块在启动后延迟调用：量化 U11（Mixamo → UEFN 的重定向保真度）
void FeelLabMeasureRetarget()
{
	// 资产实际叫 CrossPunch_Anim_mixamo_com；目标用 CopyAnim 的产物（MixamoT/CrossPunch_Anim）
	// 源必须是"同一动作的另一套骨架版本"，否则长度/内容都不同，比出来没意义：
	// AnimationLibrary_UE_Skeleton 版 1.0s ↔ UEFN Mannequin 版 1.0s。
	UAnimSequence* SourceAnim = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Feel/UE/AnimationLibrary_UE/SkeletalMeshes/AnimationLibrary_UEPunch_Cross.AnimationLibrary_UEPunch_Cross"));
	// 目标必须是游戏里实际在播的那份（UEFN Mannequin 骨架），
	// 不能拿 CopyAnim 的"纯搬运拷贝"当目标——那不是重定向，会假通过。
	UAnimSequence* TargetAnim = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/AnimationLibrary_UEPunch_Cross.AnimationLibrary_UEPunch_Cross"));
	MeasureRetargetQuality(SourceAnim, TargetAnim);
}

// 供 EXEditor 模块在启动后延迟调用：用世界空间重定向修正 Mixamo(T-pose) → UEFN(A-pose) 的动画
void FeelLabFixRetarget()
{
	UAnimSequence* Source = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Feel/Mixamo/CrossPunch_Anim.CrossPunch_Anim"));
	UAnimSequence* Target = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Feel/Mixamo/CrossPunch_Anim1.CrossPunch_Anim1"));
	if (!Source || !Target)
	{
		return;
	}

	if (FeelRetargetFix::Apply(Source, Target))
	{
		UPackage* Package = Target->GetOutermost();
		Package->MarkPackageDirty();
		const FString FileName = FPackageName::LongPackageNameToFilename(
			Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		const bool bSaved = UPackage::SavePackage(Package, Target, *FileName, SaveArgs);
		UE_LOG(LogFeelEditor, Display, TEXT("[RetargetFix] 保存 %s"), bSaved ? TEXT("成功") : TEXT("失败"));
	}
}

// ---------------------------------------------------------------------------
// 按正确流程重新导入 Mixamo：先导角色（带蒙皮）建骨架，绑定姿势=T-pose
//   bUseT0AsRefPose=false  → 用 FBX 绑定姿势，而不是动画第 0 帧
//   bForceFrontXAxis=true  → 朝向 +X，和 UE Mannequin 一致
// 导入后自检：打印骨骼数 + 手臂是否水平（T-pose 判据）
// ---------------------------------------------------------------------------
void FeelReimportMixamo()
{
	const FString FbxPath = TEXT("D:/ZcodeUEProject/Assets/mixamo/CH45_TPose.fbx");
	const FString DestPath = TEXT("/Game/Feel/MixamoT");

	if (!FPaths::FileExists(FbxPath))
	{
		UE_LOG(LogFeelEditor, Error, TEXT("[Reimport] 找不到 FBX：%s"), *FbxPath);
		return;
	}

	UAssetImportTask* Task = NewObject<UAssetImportTask>();
	Task->Filename = FbxPath;
	Task->DestinationPath = DestPath;
	Task->bAutomated = true;
	Task->bReplaceExisting = true;
	Task->bSave = true;

	UFbxImportUI* Options = NewObject<UFbxImportUI>(Task);
	Options->bImportMesh = true;
	Options->bImportAnimations = true;
	Options->bImportMaterials = false;
	Options->bImportTextures = false;
	Options->bCreatePhysicsAsset = false;
	if (Options->SkeletalMeshImportData)
	{
		Options->SkeletalMeshImportData->bUseT0AsRefPose = false;   // 关键：用绑定姿势
		Options->SkeletalMeshImportData->bForceFrontXAxis = true;   // 关键：朝向 +X
	}
	Task->Options = Options;

	// 关键：显式指定传统 FBX 工厂，绕过 Interchange 管线（否则 ImportUI 选项会被忽略）
	UFbxFactory* FbxFactory = NewObject<UFbxFactory>(Task);
	FbxFactory->ImportUI = Options;
	Task->Factory = FbxFactory;

	TArray<UAssetImportTask*> Tasks;
	Tasks.Add(Task);
	FAssetToolsModule& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
	AssetTools.Get().ImportAssetTasks(Tasks);

	for (const FString& ImportedPath : Task->ImportedObjectPaths)
	{
		UE_LOG(LogFeelEditor, Display, TEXT("[Reimport] 已导入：%s"), *ImportedPath);
	}

	// ---- 自检：骨架参考姿势是否为 T-pose ----
	USkeletalMesh* Mesh = nullptr;
	for (const FString& ImportedPath : Task->ImportedObjectPaths)
	{
		UE_LOG(LogFeelEditor, Display, TEXT("[Reimport] 产物：%s"), *ImportedPath);
		if (ImportedPath.Contains(TEXT("Skeleton")))
		{
			if (USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, *ImportedPath))
			{
				const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
				const TArray<FTransform>& Rest = Ref.GetRefBonePose();

				auto WorldPos = [&Ref, &Rest](int32 BoneIndex)
				{
					FTransform Acc = Rest[BoneIndex];
					int32 P = Ref.GetParentIndex(BoneIndex);
					while (P != INDEX_NONE)
					{
						Acc = Acc * Rest[P];
						P = Ref.GetParentIndex(P);
					}
					return Acc.GetLocation();
				};

				const FName UpperArm(TEXT("LeftArm"));
				const FName LowerArm(TEXT("LeftForeArm"));
				const int32 UI = Ref.FindBoneIndex(UpperArm);
				const int32 LI = Ref.FindBoneIndex(LowerArm);

				UE_LOG(LogFeelEditor, Display, TEXT("[Reimport] 骨架 %s：%d 根骨"), *Skeleton->GetName(), Ref.GetNum());

				if (UI != INDEX_NONE && LI != INDEX_NONE)
				{
					const FVector Dir = (WorldPos(LI) - WorldPos(UI)).GetSafeNormal();
					const double AngleFromHorizontal = FMath::RadiansToDegrees(
						FMath::Asin(FMath::Clamp(static_cast<double>(Dir.Z), -1.0, 1.0)));
					UE_LOG(LogFeelEditor, Display,
						TEXT("[Reimport] T-pose 自检：上臂方向 (%.2f, %.2f, %.2f)，与水平面夹角 %.1f°（T-pose 应接近 0°，A-pose 约 -40°）"),
						Dir.X, Dir.Y, Dir.Z, AngleFromHorizontal);
				}
				else
				{
					UE_LOG(LogFeelEditor, Warning, TEXT("[Reimport] 找不到 LeftArm / LeftForeArm，骨骼命名可能不同"));
				}
			}
		}
	}
}

// 检查骨架参考姿势：打印手臂/腿/脊柱的方向角，判断是 T-pose 还是 A-pose 还是动作姿势
void FeelCheckSkeletons()
{
	const TCHAR* Paths[] = {
		TEXT("/Game/Feel/Mixamo/CrossPunch_Skeleton.CrossPunch_Skeleton"),
		TEXT("/Game/Feel/MixamoT/CH45_TPose_Skeleton.CH45_TPose_Skeleton"),
	};

	for (const TCHAR* Path : Paths)
	{
		USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, Path);
		if (!Skeleton)
		{
			UE_LOG(LogFeelEditor, Display, TEXT("[CheckSkel] 不存在：%s"), Path);
			continue;
		}

		const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
		const TArray<FTransform>& Rest = Ref.GetRefBonePose();

		auto WorldPos = [&Ref, &Rest](int32 BoneIndex)
		{
			FTransform Acc = Rest[BoneIndex];
			int32 P = Ref.GetParentIndex(BoneIndex);
			while (P != INDEX_NONE) { Acc = Acc * Rest[P]; P = Ref.GetParentIndex(P); }
			return Acc.GetLocation();
		};

		auto AngleFromHorizontal = [&](const TCHAR* A, const TCHAR* B) -> float
		{
			const int32 IA = Ref.FindBoneIndex(FName(A));
			const int32 IB = Ref.FindBoneIndex(FName(B));
			if (IA == INDEX_NONE || IB == INDEX_NONE) return -999.f;
			const FVector Dir = (WorldPos(IB) - WorldPos(IA)).GetSafeNormal();
			return FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(static_cast<double>(Dir.Z), -1.0, 1.0)));
		};

		if (USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Feel/MixamoT/CH45_TPose.CH45_TPose")))
		{
			if (USkeleton* MeshSkel = Mesh->GetSkeleton())
			{
				const FReferenceSkeleton& MRef = MeshSkel->GetReferenceSkeleton();
				const TArray<FTransform>& MRest = MRef.GetRefBonePose();
				auto MWorld = [&MRef, &MRest](int32 B)
				{
					FTransform A = MRest[B];
					int32 P = MRef.GetParentIndex(B);
					while (P != INDEX_NONE) { A = A * MRest[P]; P = MRef.GetParentIndex(P); }
					return A.GetLocation();
				};
				const int32 LA = MRef.FindBoneIndex(FName(TEXT("LeftArm")));
				const int32 LF = MRef.FindBoneIndex(FName(TEXT("LeftForeArm")));
				if (LA != INDEX_NONE && LF != INDEX_NONE)
				{
					const FVector D = (MWorld(LF) - MWorld(LA)).GetSafeNormal();
					UE_LOG(LogFeelEditor, Display,
						TEXT("[CheckSkel] 新网格骨架 %s：%d 根骨，左上臂相对水平 %.1f°"),
						*MeshSkel->GetName(), MRef.GetNum(),
						FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(static_cast<double>(D.Z), -1.0, 1.0))));
				}
			}
		}

		UE_LOG(LogFeelEditor, Display, TEXT("[CheckSkel] %s：%d 根骨"), *Skeleton->GetName(), Ref.GetNum());
		UE_LOG(LogFeelEditor, Display,
			TEXT("[CheckSkel]   左上臂 相对水平 %.1f°（T≈0，A≈-40）"),
			AngleFromHorizontal(TEXT("LeftArm"), TEXT("LeftForeArm")));
		UE_LOG(LogFeelEditor, Display,
			TEXT("[CheckSkel]   右上臂 相对水平 %.1f°"),
			AngleFromHorizontal(TEXT("RightArm"), TEXT("RightForeArm")));
		UE_LOG(LogFeelEditor, Display,
			TEXT("[CheckSkel]   脊柱 相对水平 %.1f°（直立≈90）"),
			AngleFromHorizontal(TEXT("Spine"), TEXT("Spine1")));
	}
}

// 把动画曲线原样复制到另一个骨架（同一套 Mixamo 骨骼命名，纯搬运不涉及姿势校正）
void FeelCopyAnimToNewSkeleton()
{
	// 资产实际叫 CrossPunch_Anim_mixamo_com（2026-12-04 修正：旧路径不存在，CopyAnim 一直静默失败）
	UAnimSequence* Source = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Feel/Mixamo/CrossPunch_Anim_mixamo_com.CrossPunch_Anim_mixamo_com"));
	USkeleton* NewSkeleton = LoadObject<USkeleton>(nullptr, TEXT("/Game/Feel/MixamoT/CH45_TPose_Skeleton.CH45_TPose_Skeleton"));
	if (!Source || !NewSkeleton)
	{
		UE_LOG(LogFeelEditor, Warning, TEXT("[CopyAnim] 缺源动画或新骨架"));
		return;
	}

	const IAnimationDataModel* SourceModel = Source->GetDataModel();
	if (!SourceModel)
	{
		return;
	}

	const FString PackageName = TEXT("/Game/Feel/MixamoT/CrossPunch_Anim");
	const FString AssetName = TEXT("CrossPunch_Anim");
	UPackage* Package = CreatePackage(*PackageName);

	UAnimSequence* NewAnim = FindObject<UAnimSequence>(Package, *AssetName);
	if (!NewAnim)
	{
		NewAnim = NewObject<UAnimSequence>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
		FAssetRegistryModule::AssetCreated(NewAnim);
	}
	NewAnim->SetSkeleton(NewSkeleton);

	TScriptInterface<IAnimationDataController> Controller = NewAnim->GetDataModel()->GetController();
	Controller->InitializeModel();
	Controller->OpenBracket(FText::FromString(TEXT("Copy From Mixamo")), false);
	Controller->SetFrameRate(SourceModel->GetFrameRate(), false);
	Controller->SetNumberOfFrames(SourceModel->GetNumberOfKeys(), false);

	TArray<FName> TrackNames;
	SourceModel->GetBoneTrackNames(TrackNames);

	int32 CopiedBones = 0;
	for (const FName& BoneName : TrackNames)
	{
		TArray<FVector3f> Positions;
		TArray<FQuat4f> Rotations;
		TArray<FVector3f> Scales;
		const int32 NumKeys = SourceModel->GetNumberOfKeys();
		Positions.Reserve(NumKeys);
		Rotations.Reserve(NumKeys);
		Scales.Reserve(NumKeys);

		for (int32 Frame = 0; Frame < NumKeys; ++Frame)
		{
			const FTransform X = SourceModel->EvaluateBoneTrackTransform(BoneName, FFrameTime(Frame), EAnimInterpolationType::Linear);
			Positions.Add(FVector3f(X.GetLocation()));
			Rotations.Add(FQuat4f(X.GetRotation()));
			Scales.Add(FVector3f(X.GetScale3D()));
		}

		Controller->AddBoneCurve(BoneName, false);
		Controller->SetBoneTrackKeys(BoneName, Positions, Rotations, Scales, false);
		++CopiedBones;
	}

	Controller->CloseBracket(false);

	NewAnim->MarkPackageDirty();
	Package->MarkPackageDirty();
	const FString FileName = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	UPackage::SavePackage(Package, NewAnim, *FileName, SaveArgs);

	const IAnimationDataModel* VerifyModel = NewAnim->GetDataModel();
	TArray<FName> VerifyTracks;
	VerifyModel->GetBoneTrackNames(VerifyTracks);
	UE_LOG(LogFeelEditor, Display,
		TEXT("[CopyAnim] 复制 %d 根骨 × %d 帧 → %s | 读回：轨道 %d，键 %d，帧率 %.1f，时长 %.2fs"),
		CopiedBones, SourceModel->GetNumberOfKeys(), *PackageName,
		VerifyTracks.Num(), VerifyModel->GetNumberOfKeys(),
		VerifyModel->GetFrameRate().AsDecimal(), VerifyModel->GetPlayLength());
}

