// Feel Lab — 统一伤害盒组件（UFeelHitboxComponent）
//
// 架构定位：
//   · 独立承担空间命中检测、多帧防穿模刀轨扫掠、帧率无关每目标计数去重与可视化调试线框；
//   · 玩家（AEXSandboxCharacter）与敌人（AFeelEnemyCharacter）共用同一组件与同一套规则；
//   · 三层扫掠源优先级：
//       1) UCombatHitSweepData 离线烘焙胶囊段（帧率无关、严格可复现）
//       2) 实时武器刀刃跨帧插值扫掠（UWeaponEquipComponent 或显式注册的 BladeProxy 组件）
//       3) 数据驱动角色前方胶囊扫掠（徒手或无武器网格兜底）
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Feel/Combat/FeelHitTypes.h"
#include "FeelHitboxComponent.generated.h"

class USceneComponent;

DECLARE_MULTICAST_DELEGATE_OneParam(FOnFeelHitConfirmed, const FFeelHitReport& /*Report*/);

UCLASS(ClassGroup = (Feel), meta = (BlueprintSpawnableComponent))
class EX_API UFeelHitboxComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UFeelHitboxComponent();

	/** 开启一次招式判定窗口：清空本招每目标计数表与上一帧刀轨采样 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Hitbox")
	void BeginHitWindow(const FFeelHitboxSweepSpec& InSpec);

	/**
	 * 在 Active 判定窗口内每帧采样扫掠。
	 * @param MoveFrame 当前招式逻辑帧（供 Tier 1 BakedSweepData 精确索引）
	 * @return 本次采样新命中的目标数量
	 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Hitbox")
	int32 SampleHitWindow(int32 MoveFrame);

	/** 关闭当前判定窗口，清理计数表与刀轨缓存（支持在 OnHitConfirmed 回调内重入安全关闭） */
	UFUNCTION(BlueprintCallable, Category = "Feel|Hitbox")
	void EndHitWindow();

	UFUNCTION(BlueprintPure, Category = "Feel|Hitbox")
	bool IsHitWindowActive() const { return bHitWindowActive; }

	/** 当前判定窗内已命中的去重目标总数 */
	UFUNCTION(BlueprintPure, Category = "Feel|Hitbox")
	int32 GetHitCountThisWindow() const { return HitRecordsThisWindow.Num(); }

	/**
	 * 注册自定义刀刃几何来源（供敌人武器代理网格等无 UWeaponEquipComponent 的战斗体使用）。
	 * 传 nullptr 则自动回退查询 Owner 身上的 UWeaponEquipComponent。
	 */
	UFUNCTION(BlueprintCallable, Category = "Feel|Hitbox")
	void SetCustomBladeComponent(USceneComponent* InBladeComponent, FVector InBaseLocalOffset = FVector::ZeroVector, FVector InTipLocalOffset = FVector(0.f, 0.f, 120.f));

	/** 命中碰撞通道（默认 ECC_Pawn，确保命中角色/敌人胶囊体） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Feel|Hitbox")
	TEnumAsByte<ECollisionChannel> SweepChannel = ECC_Pawn;

	/** 命中确认广播（含 Outcome / HitDirection / BodyPartTag） */
	FOnFeelHitConfirmed OnHitConfirmed;

private:
	/** 帧率无关的每目标命中计数记录：支持单段去重与多段乱舞（MaxHitsPerTarget + MinRehitInterval） */
	struct FFeelHitTargetRecord
	{
		int32 HitCount = 0;
		double LastHitWorldTime = -1000.0;
	};

	bool ResolveWeaponBladeWorldSegment(FVector& OutBase, FVector& OutTip) const;
	bool CanHitTargetNow(AActor* Victim, double WorldNow) const;
	int32 ExecuteSegmentSweep(const FVector& WorldStart, const FVector& WorldEnd, float Radius, int32 MoveFrame, const FColor& DebugColor);

	void DrawDebugSweepSegment(const FVector& Start, const FVector& End, float Radius, const FColor& Color, float Duration) const;
	void DrawDebugHitMarker(const FVector& Point, const FVector& Normal, EFeelHitOutcome Outcome) const;

	bool bHitWindowActive = false;
	uint64 ActiveWindowSeq = 0;
	FFeelHitboxSweepSpec ActiveSpec;

	/** 帧率无关每目标命中记录表（按对象指针键，不依赖帧号） */
	TMap<TWeakObjectPtr<AActor>, FFeelHitTargetRecord> HitRecordsThisWindow;

	/** 上一帧武器刀刃采样（用于跨帧子步插值防高速穿模） */
	bool bHasPrevBladeSample = false;
	FVector PrevBladeBase = FVector::ZeroVector;
	FVector PrevBladeTip = FVector::ZeroVector;

	/** 可选自定义刀刃组件（敌人/怪物无 UWeaponEquipComponent 时注册） */
	TWeakObjectPtr<USceneComponent> CustomBladeComponent;
	FVector CustomBladeBaseOffset = FVector::ZeroVector;
	FVector CustomBladeTipOffset = FVector(0.f, 0.f, 120.f);
};
