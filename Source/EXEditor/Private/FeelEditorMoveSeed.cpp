// Feel Lab — 招式表播种（M1 验收：2 招可玩）
//
// 用法：编辑器控制台 / PIE 控制台执行 `Combat.SeedMoves`
//
// 幂等语义（重要）：
//   · 主招 `CrossPunch_Anim1` 已存在 → 只补空的 NextMoveTag，绝不覆盖手工调过的帧数/窗口/顿帧
//   · 第二招 `LightAttack02` 不存在才创建；已存在则原样保留
//   · 两招暂时共用同一个 Montage（动画链路修好前，A3 只看帧数据与窗口）
//
// 为什么用命令而不是编辑器 UI：新招式从建表到可玩要 ≤10 分钟（A8），
// 这条命令是可脚本化、可进 CI 的最小闭环入口。
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Engine/DataTable.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"

#include "Feel/FeelTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogFeelSeed, Log, All);
#include "Feel/Data/FeelTableRows.h"

namespace FeelMoveSeed
{
	static const TCHAR* TablePath = TEXT("/Game/Feel/Data/DT_CombatMoves.DT_CombatMoves");

	/** 表里已有的主招行名 */
	static const FName PrimaryRowName = TEXT("CrossPunch_Anim1");
	/** 要补的第二招行名 */
	static const FName SecondRowName = TEXT("LightAttack02");

	static const TCHAR* PrimaryTagName = TEXT("Attack.Light");
	static const TCHAR* SecondTagName = TEXT("Attack.Light.02");

	static void SeedMoves()
	{
		UDataTable* Table = LoadObject<UDataTable>(nullptr, TablePath);
		if (!Table)
		{
			UE_LOG(LogFeelSeed, Error, TEXT("[SeedMoves] 找不到 %s"), TablePath);
			return;
		}

		const FGameplayTag PrimaryTag = FGameplayTag::RequestGameplayTag(FName(PrimaryTagName), /*ErrorIfNotFound=*/false);
		const FGameplayTag SecondTag = FGameplayTag::RequestGameplayTag(FName(SecondTagName), /*ErrorIfNotFound=*/false);
		if (!PrimaryTag.IsValid() || !SecondTag.IsValid())
		{
			UE_LOG(LogFeelSeed, Error,
				TEXT("[SeedMoves] GameplayTag 缺失：%s=%d，%s=%d（检查 Config/DefaultGameplayTags.ini）"),
				PrimaryTagName, PrimaryTag.IsValid() ? 1 : 0, SecondTagName, SecondTag.IsValid() ? 1 : 0);
			return;
		}

		bool bChanged = false;

		// ---- 1) 主招：把连段指针接到第二招（只在为空时写）----
		FCombatMoveRow* PrimaryRow = Table->FindRow<FCombatMoveRow>(PrimaryRowName, TEXT("SeedMoves"), /*bWarnIfRowMissing=*/false);
		if (!PrimaryRow)
		{
			UE_LOG(LogFeelSeed, Warning, TEXT("[SeedMoves] 表里没有主招行 %s，跳过连段接线"), *PrimaryRowName.ToString());
		}
		else if (!PrimaryRow->NextMoveTag.IsValid())
		{
			PrimaryRow->NextMoveTag = SecondTag;
			bChanged = true;
			UE_LOG(LogFeelSeed, Display, TEXT("[SeedMoves] %s.NextMoveTag → %s"),
				*PrimaryRowName.ToString(), SecondTagName);
		}
		else
		{
			UE_LOG(LogFeelSeed, Display, TEXT("[SeedMoves] %s.NextMoveTag 已是 %s，不动"),
				*PrimaryRowName.ToString(), *PrimaryRow->NextMoveTag.ToString());
		}

		// ---- 2) 第二招：不存在才创建 ----
		const TArray<FName> RowNames = Table->GetRowNames();
		if (RowNames.Contains(SecondRowName))
		{
			UE_LOG(LogFeelSeed, Display, TEXT("[SeedMoves] 第二招 %s 已存在，保留原值"), *SecondRowName.ToString());
		}
		else
		{
			FCombatMoveRow NewRow;
			NewRow.MoveTag = SecondTag;
			NewRow.FrameRate = 30;

			// 比主招更快收招：12 前摇 / 6 判定 / 30 后摇 = 48 帧
			NewRow.StartupFrames = 12;
			NewRow.ActiveFrames = 6;
			NewRow.RecoveryFrames = 30;


			FCombatWindow CancelWindow;
			CancelWindow.OpenFrame = 30;
			CancelWindow.CloseFrame = 33;
			NewRow.CancelWindows.Add(CancelWindow);

			// 顿帧以帧为单位（真值）；受击方 0 = 与攻击方相同（对称，业界默认）
			NewRow.HitstopFrames = 4;
			NewRow.VictimHitstopFrames = 0;
			NewRow.HitstopFrame = -1;      // -1 = 判定帧起点
			NewRow.NextMoveTag = PrimaryTag; // 循环回主招，形成最小连段

			if (PrimaryRow)
			{
				NewRow.Montage = PrimaryRow->Montage; // 暂共用，动画链路修好后再换
			}

			Table->AddRow(SecondRowName, NewRow);
			bChanged = true;
			UE_LOG(LogFeelSeed, Display,
				TEXT("[SeedMoves] 新增 %s：%d 帧（%d/%d/%d @%dfps），顿帧 %d 帧（受击 %d 帧），NextMoveTag=%s"),
				*SecondRowName.ToString(), NewRow.GetTotalFrames(),
				NewRow.StartupFrames, NewRow.ActiveFrames, NewRow.RecoveryFrames, NewRow.FrameRate,
				NewRow.HitstopFrames,
				NewRow.GetResolvedVictimHitstopFrames(), PrimaryTagName);
		}

		// ---- 3) 落盘 ----
		if (!bChanged)
		{
			UE_LOG(LogFeelSeed, Display, TEXT("[SeedMoves] 无需改动，跳过保存"));
			return;
		}

		Table->MarkPackageDirty();
		UPackage* Package = Table->GetOutermost();
		Package->MarkPackageDirty();

		const FString FileName = FPackageName::LongPackageNameToFilename(
			Package->GetName(), FPackageName::GetAssetPackageExtension());

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		const bool bSaved = UPackage::SavePackage(Package, nullptr, *FileName, SaveArgs);

		UE_LOG(LogFeelSeed, Display, TEXT("[SeedMoves] 保存 %s → %s"),
			*FileName, bSaved ? TEXT("成功") : TEXT("失败"));
	}

	static FAutoConsoleCommand GSeedMoves(
		TEXT("Combat.SeedMoves"),
		TEXT("确保 DT_CombatMoves 内有两招：主招 NextMoveTag → Attack.Light.02，缺则补 LightAttack02。幂等"),
		FConsoleCommandDelegate::CreateStatic(&FeelMoveSeed::SeedMoves));
}
