// Feel Lab — 控制台命令入口
// Combat.ValidateAll：全量校验 DT_CombatMoves 的帧数据，写 Saved/CombatValidation/report.json（TDD §8.2 / §8.3）
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/DateTime.h"
#include "Modules/ModuleManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"

#include "Feel/FeelTypes.h"
#include "Game/GameHelperStatics.h"
#include "Feel/Data/FeelTableRows.h"
#include "Feel/Combat/CombatMoveValidator.h"
#include "Engine/DataTable.h"
#include "EngineUtils.h"
#include "Feel/Combat/FeelTrainingDummy.h"
#include "Feel/Combat/FeelEnemyCharacter.h"
#include "Feel/Combat/FeelDamageableComponent.h"
#include "Feel/Core/FeelProbeComponent.h"
#include "Feel/Core/FeelCombatComponent.h"
#include "Feel/Core/FeelTuningSubsystem.h"
#include "Feel/Core/FeelRecordSubsystem.h"
#include "Feel/Debug/SFeelDebugPanel.h"
#include "Feel/Debug/FeelTransitionProbe.h"
#include "TimerManager.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"

namespace FeelConsole
{
	static void ValidateAll()
	{
		// 数据源：DT_CombatMoves（DataTable）。DA 已退役。
		UDataTable* Table = LoadObject<UDataTable>(nullptr, TEXT("/Game/Feel/Data/DT_CombatMoves.DT_CombatMoves"));
		if (!Table)
		{
			UE_LOG(LogFeel, Error, TEXT("[Combat] 找不到 DT_CombatMoves"));
			return;
		}

		TArray<FCombatValidationIssue> Issues;
		const int32 ScannedRows = FCombatMoveValidator::ValidateTable(Table, Issues);

		int32 ErrorCount = 0;
		int32 WarningCount = 0;
		for (const FCombatValidationIssue& Issue : Issues)
		{
			(Issue.Severity == ECombatIssueSeverity::Error) ? ++ErrorCount : ++WarningCount;
			if (Issue.Severity == ECombatIssueSeverity::Error)
			{
				UE_LOG(LogFeel, Error, TEXT("[Combat] %s : %s"), *Issue.AssetPath, *Issue.Message);
			}
			else
			{
				UE_LOG(LogFeel, Warning, TEXT("[Combat] %s : %s"), *Issue.AssetPath, *Issue.Message);
			}
		}

		const FString OutputDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("CombatValidation"));
		IFileManager::Get().MakeDirectory(*OutputDir, true);
		const FString OutputPath = FPaths::Combine(OutputDir, TEXT("report.json"));
		const FString IsoTime = FDateTime::UtcNow().ToIso8601();

		if (FFileHelper::SaveStringToFile(
				FCombatMoveValidator::ToJson(IsoTime, Issues, ScannedRows), *OutputPath,
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOG(LogFeel, Display, TEXT("[Combat] 报告已写入 %s"), *OutputPath);
		}
		else
		{
			UE_LOG(LogFeel, Error, TEXT("[Combat] 报告写入失败 %s"), *OutputPath);
		}

		UE_LOG(LogFeel, Display,
			TEXT("[Combat] ValidateAll 扫描 %d 行：error=%d warning=%d"),
			ScannedRows, ErrorCount, WarningCount);

		if (ErrorCount > 0)
		{
			UE_LOG(LogFeel, Error, TEXT("[Combat] ValidateAll 失败：存在 %d 个 error"), ErrorCount);
		}
	}

	/** Feel.SpawnDummy [距离] —— 在玩家前方生成被动训练木桩 */
	static void SpawnDummy(const TArray<FString>& Args, UWorld* World)
	{
		const float Distance = Args.Num() > 0 ? FCString::Atof(*Args[0]) : 180.f;
		AFeelTrainingDummy::SpawnInFrontOfPlayer(World, Distance);
	}

	/** Feel.SpawnEnemy [距离=240] [是否主动攻击 0/1=1] —— 在玩家前方生成可反击敌方战斗体 */
	static void SpawnEnemy(const TArray<FString>& Args, UWorld* World)
	{
		const float Distance = Args.Num() >= 1 ? FCString::Atof(*Args[0]) : 240.f;
		const bool bAutoAttack = Args.Num() >= 2 ? (FCString::Atoi(*Args[1]) != 0) : true;
		AFeelEnemyCharacter::SpawnInFrontOfPlayer(World, Distance, bAutoAttack);
	}

	/** Feel.EnemyAutoAttack [0/1] —— 批量开关场景中所有测试敌兵的主动攻击循环 */
	static void SetEnemyAutoAttack(const TArray<FString>& Args, UWorld* World)
	{
		if (!World) { return; }
		const bool bEnable = (Args.Num() == 0) || (FCString::Atoi(*Args[0]) != 0);
		int32 Count = 0;
		for (TActorIterator<AFeelEnemyCharacter> It(World); It; ++It)
		{
			It->bAutoAttack = bEnable;
			++Count;
		}
		UE_LOG(LogFeel, Display, TEXT("[FeelEnemy] 已切换 %d 名敌兵 AutoAttack=%d"), Count, bEnable ? 1 : 0);
	}

	/** Feel.ResetEnemies —— 重置场景中全部敌兵与木桩的血量、气与战斗状态 */
	static void ResetEnemies(const TArray<FString>& Args, UWorld* World)
	{
		if (!World) { return; }
		int32 EnemyCount = 0;
		for (TActorIterator<AFeelEnemyCharacter> It(World); It; ++It)
		{
			It->ResetCombatant();
			++EnemyCount;
		}
		int32 DummyCount = 0;
		for (TActorIterator<AFeelTrainingDummy> It(World); It; ++It)
		{
			if (UFeelDamageableComponent* Dmg = It->GetDamageable())
			{
				Dmg->ResetVitalsToMax();
				++DummyCount;
			}
		}
		UE_LOG(LogFeel, Display, TEXT("[FeelEnemy] 已重置 %d 名敌兵与 %d 个木桩"), EnemyCount, DummyCount);
	}

	static void PrintVersion()
	{
		UE_LOG(LogFeel, Display, TEXT("[Feel] Feel Lab 骨架 v0.2 — 帧数据层 + 度量层 + 探针组件"));
	}

	/** 打印当前 PIE/Game 世界的探针统计 */
	static void DumpProbe()
	{
		UWorld* TargetWorld = nullptr;
		if (GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game)
				{
					TargetWorld = Context.World();
					if (TargetWorld)
					{
						break;
					}
				}
			}
		}

		if (!TargetWorld)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelProbe] 找不到运行中的世界（先跑 PIE）"));
			return;
		}

		APlayerController* PC = TargetWorld->GetFirstPlayerController();
		APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		UFeelProbeComponent* Probe = Pawn ? Pawn->FindComponentByClass<UFeelProbeComponent>() : nullptr;
		if (!Probe)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelProbe] 玩家 Pawn(%s) 上没有探针"), *GetNameSafe(Pawn));
			return;
		}

		Probe->DumpSummary();
	}

	/** Feel.Set <参数名> <值> —— 运行时热调 */
	static void SetTuning(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelTuning] 用法：Feel.Set <参数名> <值>，例如 Feel.Set HitstopFrames 4（帧；也可 Feel.Set Hitstop 67 用毫秒）"));
			return;
		}

		if (UFeelTuningSubsystem* Subsystem = UFeelTuningSubsystem::Get(World))
		{
			Subsystem->SetByName(Args[0], Args[1]);
		}
		else
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelTuning] 找不到调参子系统（需要先进入游戏/PIE）"));
		}
	}

	/** Feel.DumpTuning —— 打印当前全部可调参数 */
	static void DumpTuning(const TArray<FString>& Args, UWorld* World)
	{
		UFeelTuningSubsystem* Subsystem = UFeelTuningSubsystem::Get(World);
		if (!Subsystem)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelTuning] 找不到调参子系统"));
			return;
		}

		UE_LOG(LogFeel, Display, TEXT("[FeelTuning] 当前参数："));
		for (const TPair<FString, FString>& Item : Subsystem->ListParameters())
		{
			UE_LOG(LogFeel, Display, TEXT("[FeelTuning]   %s = %s"), *Item.Key, *Item.Value);
		}
	}

	/** Feel.Debug —— 开关 Slate 调试面板 */
	static void ToggleDebug(const TArray<FString>& Args, UWorld* World)
	{
		const bool bShow = Args.Num() > 0
			? (FCString::ToBool(*Args[0]) || Args[0] == TEXT("1"))
			: !FeelDebug::IsPanelVisible();
		FeelDebug::SetPanelVisible(bShow);
	}

	/** Feel.Record <标签> —— 开始录制 */
	static void StartRecord(const TArray<FString>& Args, UWorld* World)
	{
		if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(World))
		{
			Recorder->Start(Args.Num() > 0 ? Args[0] : TEXT("session"));
		}
	}

	/** Feel.RecordStop —— 停止并落盘 */
	static void StopRecord(const TArray<FString>& Args, UWorld* World)
	{
		if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(World))
		{
			Recorder->Stop();
		}
	}

	/** Feel.Compare <A> <B> —— 对比两份 summary，输出差异表 */
	static void CompareRecords(const TArray<FString>& Args, UWorld* World)
	{
		if (Args.Num() < 2)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelRecord] 用法：Feel.Compare <A.summary> <B.summary>（可只写文件名，自动到 Saved/FeelLogs 下找）"));
			return;
		}

		auto LoadSummary = [](const FString& Input) -> TMap<FString, FString>
		{
			FString Path = Input;
			if (!FPaths::FileExists(Path))
			{
				Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("FeelLogs"), Input);
			}

			TArray<FString> Lines;
			FFileHelper::LoadFileToStringArray(Lines, *Path);

			TMap<FString, FString> Map;
			for (const FString& Line : Lines)
			{
				FString Key;
				FString Value;
				if (Line.Split(TEXT("="), &Key, &Value))
				{
					Map.Add(Key, Value);
				}
			}
			return Map;
		};

		const TMap<FString, FString> A = LoadSummary(Args[0]);
		const TMap<FString, FString> B = LoadSummary(Args[1]);
		if (A.Num() == 0 || B.Num() == 0)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelRecord] 读不到 summary，检查路径：%s / %s"), *Args[0], *Args[1]);
			return;
		}

		UE_LOG(LogFeel, Display, TEXT("[FeelRecord] 对比 A=%s  B=%s"), *Args[0], *Args[1]);
		UE_LOG(LogFeel, Display, TEXT("[FeelRecord]   %-28s %12s %12s %10s"), TEXT("键"), TEXT("A"), TEXT("B"), TEXT("差值"));

		TSet<FString> Keys;
		for (const TPair<FString, FString>& Pair : A) { Keys.Add(Pair.Key); }
		for (const TPair<FString, FString>& Pair : B) { Keys.Add(Pair.Key); }

		TArray<FString> Sorted = Keys.Array();
		Sorted.Sort();

		for (const FString& Key : Sorted)
		{
			const FString* VA = A.Find(Key);
			const FString* VB = B.Find(Key);
			if (VA && VB && *VA == *VB)
			{
				continue; // 只打印差异
			}

			const FString TextA = VA ? *VA : TEXT("-");
			const FString TextB = VB ? *VB : TEXT("-");

			FString Delta = TEXT("-");
			if (VA && VB && VA->IsNumeric() && VB->IsNumeric())
			{
				Delta = FString::Printf(TEXT("%+.2f"), FCString::Atof(**VB) - FCString::Atof(**VA));
			}

			UE_LOG(LogFeel, Display, TEXT("[FeelRecord]   %-28s %12s %12s %10s"), *Key, *TextA, *TextB, *Delta);
		}
	}

	/** 取当前玩法世界玩家 Pawn 上的战斗组件 */
	static UFeelCombatComponent* GetPlayerCombat(UWorld* World)
	{
		APawn* Pawn = World && World->GetFirstPlayerController() ? World->GetFirstPlayerController()->GetPawn() : nullptr;
		return UGameHelperStatics::GetCombatComponent(Pawn);
	}

	/** Feel.Csv [标签] —— 把逐帧采集写成 CSV，并现场判定 A1/A3 */
	static void DumpCsv(const TArray<FString>& Args, UWorld* World)
	{
		UFeelCombatComponent* Combat = GetPlayerCombat(World);
		if (!Combat)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelCsv] 玩家 Pawn 上没有 UFeelCombatComponent（先跑 PIE，且角色要挂该组件）"));
			return;
		}
		Combat->DumpCsv(Args.Num() > 0 ? Args[0] : TEXT("run"));
	}

	/** Feel.CsvReset —— 清空逐帧采集缓冲（每次测量前调一次） */
	static void ResetCsv(const TArray<FString>& Args, UWorld* World)
	{
		UFeelCombatComponent* Combat = GetPlayerCombat(World);
		if (!Combat)
		{
			UE_LOG(LogFeel, Warning, TEXT("[FeelCsv] 玩家 Pawn 上没有 UFeelCombatComponent"));
			return;
		}
		Combat->ResetCsv();
		UE_LOG(LogFeel, Display, TEXT("[FeelCsv] 采集缓冲已清空"));
	}

	/** Feel.Attack —— 注入一次轻攻击（与真实输入同一条路径；PIE 自动化/基线用） */
	static void InjectAttack(const TArray<FString>& Args, UWorld* World)
	{
		UFeelCombatComponent* Combat = GetPlayerCombat(World);
		if (!Combat)
		{
			UE_LOG(LogFeel, Warning, TEXT("[Feel] 玩家 Pawn 上没有 UFeelCombatComponent（先跑 PIE）"));
			return;
		}
		Combat->DebugInjectAttack();
	}

	/**
	 * Feel.AutoTest —— 一条命令跑完整套基线（实现已挪进组件，便于 ini/CI 复用）。
	 *   抓基线 → 开始采集 → 出招 → 在取消窗口内再按一次（测 A3）→ 再出招 → 停采 → 写 CSV/汇总。
	 */
	static void AutoTest(const TArray<FString>& Args, UWorld* World)
	{
		UFeelCombatComponent* Combat = GetPlayerCombat(World);
		if (!Combat)
		{
			UE_LOG(LogFeel, Warning, TEXT("[Feel] AutoTest 需要先跑 PIE（找不到玩家战斗组件）"));
			return;
		}
		Combat->ScheduleAutoTest(0.1f);
	}

	// ---- A4 验收脚本：帧精确注入 ----
	FGameplayTag ParseCombatTag(const FString& Raw)
	{
		return FGameplayTag::RequestGameplayTag(FName(*Raw), /*ErrorIfNotFound=*/false);
	}

	static void A4Press(const TArray<FString>& Args, UWorld* World)
	{
		UFeelCombatComponent* Combat = GetPlayerCombat(World);
		if (!Combat)
		{
			UE_LOG(LogFeel, Warning, TEXT("[A4] 需要先跑 PIE（找不到玩家战斗组件）"));
			return;
		}
		if (Args.Num() < 2)
		{
			UE_LOG(LogFeel, Warning, TEXT("[A4] 用法：Feel.A4.Press <标签> <逻辑帧>，例如 Feel.A4.Press EX.Input.Light 12"));
			return;
		}

		const FGameplayTag Tag = ParseCombatTag(Args[0]);
		if (!Tag.IsValid())
		{
			UE_LOG(LogFeel, Warning, TEXT("[A4] 未知标签：%s"), *Args[0]);
			return;
		}
		Combat->ScheduleScriptedPress(Tag, FCString::Atoi(*Args[1]), /*bOnHitstopBegin=*/false);
	}

	static void A4PressHitstop(const TArray<FString>& Args, UWorld* World)
	{
		UFeelCombatComponent* Combat = GetPlayerCombat(World);
		if (!Combat)
		{
			UE_LOG(LogFeel, Warning, TEXT("[A4] 需要先跑 PIE（找不到玩家战斗组件）"));
			return;
		}
		const FString Raw = Args.Num() > 0 ? Args[0] : TEXT("EX.Input.Light");
		const FGameplayTag Tag = ParseCombatTag(Raw);
		if (!Tag.IsValid())
		{
			UE_LOG(LogFeel, Warning, TEXT("[A4] 未知标签：%s"), *Raw);
			return;
		}
		Combat->ScheduleScriptedPress(Tag, INDEX_NONE, /*bOnHitstopBegin=*/true);
	}

	static void A4Clear(const TArray<FString>& Args, UWorld* World)
	{
		if (UFeelCombatComponent* Combat = GetPlayerCombat(World))
		{
			Combat->ClearScriptedPresses();
		}
	}

	static void A4Status(const TArray<FString>& Args, UWorld* World)
	{
		if (UFeelCombatComponent* Combat = GetPlayerCombat(World))
		{
			Combat->DumpScriptedPresses();
			Combat->DumpMoveState();
		}
		else
		{
			UE_LOG(LogFeel, Warning, TEXT("[A4] 需要先跑 PIE（找不到玩家战斗组件）"));
		}
	}
}

static FAutoConsoleCommandWithWorldAndArgs GFeelSpawnDummy(
	TEXT("Feel.SpawnDummy"),
	TEXT("在玩家前方生成被动训练木桩：Feel.SpawnDummy [距离]，默认 180"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::SpawnDummy));

static FAutoConsoleCommandWithWorldAndArgs GFeelSpawnEnemy(
	TEXT("Feel.SpawnEnemy"),
	TEXT("在玩家前方生成架构化测试敌兵：Feel.SpawnEnemy [距离=240] [主动攻击 0/1=1]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::SpawnEnemy));

static FAutoConsoleCommandWithWorldAndArgs GFeelEnemyAutoAttack(
	TEXT("Feel.EnemyAutoAttack"),
	TEXT("开关场景内全部测试敌兵的主动攻击循环：Feel.EnemyAutoAttack [0/1]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::SetEnemyAutoAttack));

static FAutoConsoleCommandWithWorldAndArgs GFeelResetEnemies(
	TEXT("Feel.ResetEnemies"),
	TEXT("重置场景内全部测试敌兵与木桩的血量、气与战斗状态"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::ResetEnemies));

static FAutoConsoleCommand GCombatValidateAll(
	TEXT("Combat.ValidateAll"),
	TEXT("校验 DT_CombatMoves 的帧数据，并写出 Saved/CombatValidation/report.json"),
	FConsoleCommandDelegate::CreateStatic(&FeelConsole::ValidateAll));

static FAutoConsoleCommand GFeelVersion(
	TEXT("Feel.Version"),
	TEXT("打印 Feel Lab 骨架版本"),
	FConsoleCommandDelegate::CreateStatic(&FeelConsole::PrintVersion));

static FAutoConsoleCommand GFeelDumpProbe(
	TEXT("Feel.DumpProbe"),
	TEXT("打印当前 PIE/Game 世界的探针统计（A1：输入意图 → 物理响应 延迟）"),
	FConsoleCommandDelegate::CreateStatic(&FeelConsole::DumpProbe));

static FAutoConsoleCommandWithWorldAndArgs GFeelSet(
	TEXT("Feel.Set"),
	TEXT("运行时热调手感参数：Feel.Set <参数名> <值>（如 Feel.Set HitstopFrames 4）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::SetTuning));

static FAutoConsoleCommandWithWorldAndArgs GFeelDumpTuning(
	TEXT("Feel.DumpTuning"),
	TEXT("打印当前全部可热调的手感参数"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::DumpTuning));

static FAutoConsoleCommandWithWorldAndArgs GFeelDebug(
	TEXT("Feel.Debug"),
	TEXT("显示/隐藏 Feel 调试面板：Feel.Debug 1 开，Feel.Debug 0 关，无参数则切换"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::ToggleDebug));

static FAutoConsoleCommandWithWorldAndArgs GFeelRecord(
	TEXT("Feel.Record"),
	TEXT("开始录制手感数据：Feel.Record <标签>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::StartRecord));

static FAutoConsoleCommandWithWorldAndArgs GFeelRecordStop(
	TEXT("Feel.RecordStop"),
	TEXT("停止录制并写出 json + summary"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::StopRecord));

static FAutoConsoleCommandWithWorldAndArgs GFeelCompare(
	TEXT("Feel.Compare"),
	TEXT("对比两份 summary：Feel.Compare <A> <B>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::CompareRecords));

static FAutoConsoleCommandWithWorldAndArgs GFeelCsv(
	TEXT("Feel.Csv"),
	TEXT("把逐帧采集写成 Saved/FeelLogs/feel_<标签>_<时间>.csv，并现场判定 A1/A3：Feel.Csv [标签]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::DumpCsv));

static FAutoConsoleCommandWithWorldAndArgs GFeelCsvReset(
	TEXT("Feel.CsvReset"),
	TEXT("清空逐帧采集缓冲（每次测量前调一次）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::ResetCsv));

static FAutoConsoleCommandWithWorldAndArgs GFeelAttack(
	TEXT("Feel.Attack"),
	TEXT("注入一次轻攻击（等价按一下左键；PIE 自动化/基线用）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::InjectAttack));

static FAutoConsoleCommandWithWorldAndArgs GFeelAutoTest(
	TEXT("Feel.AutoTest"),
	TEXT("一键基线：抓基线→开始采集→出招×3（第2次落在取消窗口）→停采并写 CSV + 打印每招记录"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::AutoTest));

static FAutoConsoleCommandWithWorldAndArgs GFeelA4Press(
	TEXT("Feel.A4.Press"),
	TEXT("A4 验收：在下一招的第 N 逻辑帧注入一次按下。Feel.A4.Press <标签> <逻辑帧>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::A4Press));

static FAutoConsoleCommandWithWorldAndArgs GFeelA4PressHitstop(
	TEXT("Feel.A4.PressHitstop"),
	TEXT("A4 验收：顿帧开始那一刻注入一次按下。Feel.A4.PressHitstop [标签=EX.Input.Light]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::A4PressHitstop));

static FAutoConsoleCommandWithWorldAndArgs GFeelA4Clear(
	TEXT("Feel.A4.Clear"),
	TEXT("A4 验收：清空已排队的脚本按下"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::A4Clear));

static FAutoConsoleCommandWithWorldAndArgs GFeelA4Status(
	TEXT("Feel.A4.Status"),
	TEXT("A4 验收：打印排队的脚本按下 + 守恒式 + 当前帧窗口"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeelConsole::A4Status));
