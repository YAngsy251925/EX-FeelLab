// Feel Lab — 过渡质量探针（L3 衔接层的骨骼级实现）
//
// 目的：把「动画过渡生不生硬」变成可比较的数字，而不是靠眼睛说「有点弹」。
//       TDD §9.1 的 L3 原本只有 pelvis 位置二阶差分（seam_jitter）、脚滑率、朝向误差；
//       本组件补上「每根关键骨的角度跳变 / 位置跳变 / 姿势距离 / 蒙太奇权重 / 时钟漂移」，
//       用于定位到「哪根骨、哪一帧、哪个窗口」出的问题。
//
// 采什么：
//   · 每帧：slot 权重、montage 播放位置、逻辑帧、胶囊水平速度
//   · 每骨：世界位置、线速度、线加速度、角速度、相对基线姿势的角度距离
//   · 双脚：接地时的水平滑移速度（脚在世界里动、角色没动 = 脚滑）
//
// 怎么用（PIE 里）：
//   Feel.TransProbe baseline       —— 以当前姿势为基线（站在 idle 时按）
//   Feel.TransProbe start light01  —— 开始采集
//   （打一两拳）
//   Feel.TransProbe stop           —— 停止并写 CSV 到 Saved/FeelTransitions/
//   Feel.TransProbe dump           —— 打印本次汇总（blend 实测帧数、峰值跳变、脚滑）
//
// 已知盲区：顿帧（GlobalAnimRateScale=0）期间骨骼不动，算出来的速度/加速度是 0，
//           而顿帧边界会制造"速度从 0 突然跳回"的假峰值 —— 验收时先关掉自动顿帧。
//
// 边界：这是**采样工具**，不改任何动画/战斗行为；骨骼取的是组件空间→世界空间变换，
//       不含 IK 求解后的最终渲染姿势之外的额外修正（Control Rig 在本工程未启用）。
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "FeelTransitionProbe.generated.h"

class USkeletalMeshComponent;
class UAnimInstance;

/** 单根骨在一帧上的采样 */
struct FFeelBoneSample
{
	FName BoneName;
	FVector WorldPos = FVector::ZeroVector;
	FVector LinVel = FVector::ZeroVector;      // cm/s
	FVector LinAcc = FVector::ZeroVector;      // cm/s^2
	float AngVelDeg = 0.f;                     // deg/s
	float PoseDistDeg = 0.f;                   // 与基线的角度距离
	bool bValid = false;
};

/** 一帧的完整采样 */
struct FFeelTransRow
{
	int32 Frame = 0;
	double Seconds = 0.0;
	float SlotWeight = 0.f;        // DefaultSlot 的本地权重 0..1
	float MontagePos = -1.f;       // 当前 montage 播放位置（秒），无 montage 为 -1
	int32 LogicFrame = -1;         // 战斗逻辑帧
	float CapsuleSpeed = 0.f;      // 胶囊水平速度 cm/s
	FString Event;                 // 本帧打点（空 = 无）
	TArray<FFeelBoneSample> Bones;

	// 双脚滑移（cm/s）：接地时脚的水平速度 - 角色水平速度
	float SlideL = 0.f;
	float SlideR = 0.f;
};

/**
 * 一招的过渡记录（面板显示 / 离线对比用）。
 * 只在"采集期间"生成：attack_start/chain_start 开一条，move_end 收一条。
 */
struct FFeelMoveRecord
{
	FString MoveTag;
	int32 StartFrame = 0;
	int32 EndFrame = 0;
	int32 Rows = 0;

	int32 BlendInFrames = 0;
	int32 BlendOutFrames = 0;

	/** 来自战斗组件（同一招的数据） */
	int32 HitstopFrames = 0;
	int32 InputToLogicFrames = INDEX_NONE;

	/** 全程峰值（已排除顿帧及其边界帧） */
	float PeakAngVel = 0.f;
	FName PeakAngVelBone;
	float PeakAccel = 0.f;
	FName PeakAccelBone;

	float MeanSlide = 0.f;
	float PeakSlide = 0.f;

	/** 收招起点（blend-out 第一帧）的姿势距离：这才是"跳变势能" */
	float PoseDistAtBlendOut = 0.f;
	/** 收招结束时的姿势距离 */
	float PoseDistAtEnd = 0.f;

	bool bValid = false;
};

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelTransitionProbe : public UActorComponent
{
	GENERATED_BODY()

public:
	UFeelTransitionProbe();

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** 开始采集（会清空缓冲） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Transition")
	void StartCapture(const FString& InLabel);

	/** 停止采集（不写盘；写盘用 DumpCsv） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Transition")
	void StopCapture();

	/** 打一个事件标记，写进当帧的 Event 列（如 "attack_start" / "blend_out"） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Transition")
	void MarkEvent(const FString& Name);

	/** 以当前姿势作为「姿势距离」的基线（站在 idle 时调用） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Transition")
	void CaptureBaseline();

	/** 写 CSV，返回文件路径 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Transition")
	FString DumpCsv() const;

	/** 打印汇总 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Transition")
	void DumpSummary() const;

	UFUNCTION(BlueprintPure, Category = "Feel|Transition")
	bool IsCapturing() const { return bCapturing; }

	UFUNCTION(BlueprintPure, Category = "Feel|Transition")
	int32 GetRowCount() const { return Rows.Num(); }

	/** 本次采集里已经收尾的招式记录（面板显示 / 回归对比） */
	const TArray<FFeelMoveRecord>& GetMoveRecords() const { return MoveRecords; }

	/** 清空招式记录（不动逐帧数据） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Transition")
	void ClearMoveRecords() { MoveRecords.Reset(); }

	/** 本帧事件（每帧消费一次，避免重复写入多行） */
	void MarkEventInternal(const FString& Name);

	/** 运行时创建/找到玩家身上的探针（控制台命令用） */
	static UFeelTransitionProbe* FindOrCreateForPlayer(UWorld* World);

protected:
	/** 采样的骨骼（默认取根/头/双手/双脚，覆盖「重量感」与「脚滑」两件事） */
	UPROPERTY(EditAnywhere, Category = "Feel|Transition")
	TArray<FName> TrackedBones;

	/** 蒙太奇槽位名（必须与 ABP 的 Slot 节点一致） */
	UPROPERTY(EditAnywhere, Category = "Feel|Transition")
	FName SlotName;

	/** 脚底距胶囊底多高以内算接地（cm） */
	UPROPERTY(EditAnywhere, Category = "Feel|Transition")
	float FootContactHeight;

	/** 缓冲上限，超出丢最旧 */
	UPROPERTY(EditAnywhere, Category = "Feel|Transition")
	int32 MaxRows;

	/** PIE 开始时自动采集（默认关，避免无关数据） */
	UPROPERTY(EditAnywhere, Category = "Feel|Transition")
	bool bAutoStart;

private:
	USkeletalMeshComponent* GetMesh() const;
	UAnimInstance* GetAnimInstance() const;
	int32 GetLogicFrame() const;

	void Sample(float DeltaTime);

	// 上一帧的每骨状态（算速度/加速度）
	TMap<FName, FVector> PrevPos;
	TMap<FName, FVector> PrevVel;
	TMap<FName, FQuat> PrevRot;
	TMap<FName, FQuat> BaselineRot;

	TArray<FFeelTransRow> Rows;

	// ---- 招式记录（attack_start/chain_start 开，move_end 收）----
	void BeginMoveRecord(const FString& MoveTag);
	void AccumulateMoveRecord(const FFeelTransRow& Row);
	void FinalizeMoveRecord();

	TArray<FFeelMoveRecord> MoveRecords;
	FFeelMoveRecord OpenRecord;
	bool bRecordOpen = false;
	bool bRecordSeenFull = false;     // 权重到过 1
	bool bRecordOutStarted = false;   // 已经开始淡出
	bool bRecordWasHitstop = false;   // 上一帧是否顿帧（用于跳过解冻边界）
	int32 RecordBlendInCount = 0;
	int32 RecordBlendOutCount = 0;
	float RecordSlideSum = 0.f;
	int32 RecordSlideCount = 0;

	// 采集期间强制骨骼每帧刷新：探针不能依赖"窗口有没有在渲染"。
	// （实测：编辑器失焦时网格不刷新，采样会从 60 帧/秒掉到 3 帧/秒，混合窗口只剩 1 帧样本。）
	EVisibilityBasedAnimTickOption SavedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	bool bSavedUpdateRateOptimizations = true;

	bool bCapturing = false;
	bool bHasPrev = false;
	FString Label;
	FString PendingEvent;
	double CaptureStartSeconds = 0.0;
	int32 CaptureStartFrame = 0;

	// 汇总缓存（Stop 时算一次，Dump 时打印）
	mutable float MeasuredBlendFrames = -1.f;
	mutable float PeakAccel = 0.f;
	mutable FString PeakAccelBone;
	mutable float PeakAngVel = 0.f;
	mutable FString PeakAngVelBone;
	mutable float MeanSlide = 0.f;
	mutable float StartPoseDist = 0.f;
	mutable float EndPoseDist = 0.f;
	mutable float ClockDriftMs = 0.f;
};
