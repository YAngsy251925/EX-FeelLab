// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— 玩家侧采集器。
//
// 职责边界（重要）：
//   * 本组件**只接收外部调用**，不 override 也不绑定 ACombatCharacter / ACombatEnemy 的任何虚函数。
//     —— 因为 Pressure 目录不允许改动 Variant_Combat 下的模板文件，绑定关系由使用方（Lead）
//        用一行 patch 建立，patch 清单见 Docs/PRESSURE-DIRECTOR.md 第 5 节。
//   * 本组件**不扫描世界**（不看敌人、不做距离检测），只观察挂载者自身。
//   * 唯一自动行为是"自身血量采样"：通过反射读 Owner 的 CurrentHP / MaxHP（两个都是 UPROPERTY，
//     不需要改模板代码），由此推导 LowHealthRatio / NoDamageUptime 两条采样通道与倒地事件。
//     bAutoSampleHealth=false 时连这个也关掉，完全靠外部喂。
//
// 玩家侧要做的三件事：
//   1. 在合适的游戏钩子里调 ReportEvent / ReportHitTaken / ReportHitLanded ...；
//   2. BeginPlay 自动把 Owner 注册进 UPressureDirectorSubsystem；
//   3. 什么都不用管了。

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PressureTypes.h"
#include "PressureListenerComponent.generated.h"

class APawn;
class UPressureDirectorSubsystem;

/**
 *  把游戏内事件翻译成 FPressureEvent 并喂给 Pressure Director。
 *  挂在本地玩家角色上（ACombatCharacter 或它的蓝图子类）。
 */
UCLASS(ClassGroup = (Pressure), meta = (BlueprintSpawnableComponent, DisplayName = "Pressure Listener"))
class UPressureListenerComponent : public UActorComponent
{
	GENERATED_BODY()

public:

	UPressureListenerComponent();

	// ~begin UActorComponent
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	// ~end UActorComponent

	// ------------------------------------------------------------------
	// 通用入口（Lead 指定：让蓝图 / 后续系统按需喂）
	// ------------------------------------------------------------------

	/**
	 *  报一个压力事件。
	 *  这是唯一的"万能入口"，任何系统想影响敌人 AI 都可以直接调它。
	 *  @param EventType 事件类型
	 *  @param Magnitude 强度 0..1（默认 1.0）
	 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportEvent(EPressureEventType EventType, float Magnitude = 1.0f);

	/**
	 *  报"玩家挨了一下"。
	 *  内部会同时处理：受击频率通道、无伤时长清零、以及"连段被打断"。
	 *  @param Causer 施加伤害的 Actor（可为空）
	 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportHitTaken(AActor* Causer);

	/**
	 *  带强度的受击（重击比轻擦更"伤"）。
	 *  @param Causer   施加伤害的 Actor
	 *  @param Magnitude 0..1，建议用 Damage / MaxHealth 归一
	 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportHitTakenAmount(AActor* Causer, float Magnitude);

	// ------------------------------------------------------------------
	// 语义糖：全部是 ReportEvent 的薄包装，方便直接挂到钩子/蓝图节点上
	// ------------------------------------------------------------------

	/** 玩家攻击命中（保持连段） */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportHitLanded(AActor* Victim);

	/** 玩家挥空（打断连段信号） */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportWhiff();

	/** 玩家格挡/招架成功（本模板没有该系统，留给后续战斗系统调用） */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportParry(AActor* Attacker);

	/** 玩家完美闪避（本模板没有该系统，留给后续战斗系统调用） */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportPerfectDodge();

	/** 玩家治疗 / 使用恢复道具 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportHeal(float Amount = 1.0f);

	/** 玩家倒地 / 死亡 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportDowned();

	/** 玩家击杀敌人 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportEnemyKilled(AActor* Enemy);

	/** 玩家体力枯竭（本模板没有体力系统） */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportStaminaDepleted();

	/** 玩家连段中断（主动报，例如自然超时） */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportComboBroken();

	// ------------------------------------------------------------------
	// 敌方起手 / 玩家闪避（成对使用）
	// ------------------------------------------------------------------

	/**
	 *  记一次"敌方起手"（红光/前摇）。
	 *  本身不产生事件，只开一个 TelegraphMemorySeconds 的判定窗口；
	 *  窗口内调用 ReportDodgeInput 才会同时产生 PerfectDodge + TelegraphDodged。
	 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportEnemyTelegraph(AActor* Enemy);

	/** 玩家做出闪避输入；只有落在起手窗口内才算完美闪避 */
	UFUNCTION(BlueprintCallable, Category = "Pressure|Events")
	void ReportDodgeInput();

	// ------------------------------------------------------------------
	// 状态与手动控制
	// ------------------------------------------------------------------

	/** 手动覆盖血量快照（读不到反射属性时用，或想接管采样时用） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	void SetHealthSnapshot(float CurrentHealth, float MaxHealth);

	/** 取当前压力状态（未注册时返回默认值：T=0.5 / C=0） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	FPressureState GetPressureState() const;

	/** 取当前响应（未注册时返回单位阵） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	FPressureResponse GetPressureResponse() const;

	/** 被追踪的 Pawn（就是本组件的 Owner） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	APawn* GetTrackedPawn() const;

	/** 手动注册 / 注销（bAutoRegister=false 时用） */
	UFUNCTION(BlueprintCallable, Category = "Pressure")
	void RegisterWithDirector();

	UFUNCTION(BlueprintCallable, Category = "Pressure")
	void UnregisterFromDirector();

	/** 是否已注册 */
	UFUNCTION(BlueprintPure, Category = "Pressure")
	bool IsRegistered() const { return bRegistered; }

protected:

	/** 组事件并推到子系统 */
	void FeedEvent(EPressureEventType EventType, float Magnitude, AActor* Source, AActor* Target);

	/** 通过反射读 Owner 的 CurrentHP / MaxHP */
	bool ReadOwnerHealth(float& OutCurrent, float& OutMax) const;

	/** 周期采样：低血量占比 / 无伤时长 / 倒地 */
	void SampleContinuousChannels(float Now);

	/** 世界时间（没有 World 时返回 0） */
	float GetNow() const;

	/** 取子系统（可能为 null） */
	UPressureDirectorSubsystem* GetDirector() const;

protected:

	// ---- 配置 ----

	/** BeginPlay 时自动注册到 Subsystem */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure|Tracking")
	bool bAutoRegister = true;

	/** 自动通过反射读 Owner 血量（关掉后只能用 SetHealthSnapshot 喂） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure|Tracking")
	bool bAutoSampleHealth = true;

	/** 采样周期（秒） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure|Sampling", meta = (ClampMin = "0.05", ClampMax = "2.0", Units = "s"))
	float SampleInterval = 0.25f;

	/** 血量占比低于此值算"低血量" */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure|Sampling", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float LowHealthRatioThreshold = 0.35f;

	/** 无伤多少秒算"无伤满值" */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure|Sampling", meta = (ClampMin = "0.5", ClampMax = "60.0", Units = "s"))
	float NoDamageFullSeconds = 8.0f;

	/** 多久没有命中就算连段自然中断 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure|Sampling", meta = (ClampMin = "0.1", ClampMax = "10.0", Units = "s"))
	float ComboBreakGraceSeconds = 1.5f;

	/** 敌方起手窗口长度（窗口内闪避才算完美闪避） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pressure|Sampling", meta = (ClampMin = "0.05", ClampMax = "2.0", Units = "s"))
	float TelegraphMemorySeconds = 0.6f;

	// ---- 运行时 ----

	/** 最近一次受击时间 */
	UPROPERTY(Transient)
	float LastHitTakenTime = -1000.0f;

	/** 最近一次命中时间 */
	UPROPERTY(Transient)
	float LastHitLandedTime = -1000.0f;

	/** 最近一次敌方起手时间 */
	UPROPERTY(Transient)
	float LastTelegraphTime = -1000.0f;

	/** 是否处于连段中 */
	UPROPERTY(Transient)
	bool bComboActive = false;

	/** 是否已经报过倒地（避免每帧重复） */
	UPROPERTY(Transient)
	bool bReportedDown = false;

	/** 是否至少见过一次 >0 的血量（防止 BeginPlay 顺序导致误报倒地） */
	UPROPERTY(Transient)
	bool bEverSawPositiveHealth = false;

	/** 采样累加器 */
	UPROPERTY(Transient)
	float SampleAccumulator = 0.0f;

	/** 外部/反射来的血量快照 */
	UPROPERTY(Transient)
	float SnapshotCurrent = -1.0f;

	UPROPERTY(Transient)
	float SnapshotMax = -1.0f;

	/** 是否已注册进子系统 */
	UPROPERTY(Transient)
	bool bRegistered = false;
};
