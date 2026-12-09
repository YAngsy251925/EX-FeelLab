// Copyright Epic Games, Inc. All Rights Reserved.
//
// Pressure Director —— 控制台调试命令。
//
//   Pressure.Dump                 打印所有被追踪玩家的 D/S/T/C、通道明细、当前响应
//   Pressure.Set D <v>            强制 Dominance（0..1），Pressure.Set S <v> 同理
//   Pressure.Set T <v>            强制 Tension（等价于 SetTensionOverride）
//   Pressure.Lock <0|1>           冻结 / 解冻 Tension（观察单档敌人行为用）
//   Pressure.Debug <0|1>          屏幕调试文字
//   Pressure.Event <Name> [Mag]   手动喂一个事件（Name 见 EPressureEventType，可省略 Player 前缀）
//   Pressure.Reset                清除所有强制项，恢复自动评分
//
// 所有命令都是"作用于当前世界的主玩家"，不需要选中对象。

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

#include "PressureDirectorSubsystem.h"
#include "PressureMath.h"

DEFINE_LOG_CATEGORY_STATIC(LogPressureConsole, Log, All);

namespace
{
	/** 取当前世界的 Pressure 子系统 */
	UPressureDirectorSubsystem* GetDirector(UWorld* World)
	{
		// PIE 下命令行的 World 可能是编辑器世界，这里显式兜一下
		if (World != nullptr)
		{
			if (UPressureDirectorSubsystem* Director = World->GetSubsystem<UPressureDirectorSubsystem>())
			{
				return Director;
			}
		}

		if (GEngine != nullptr)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.World() != nullptr && Context.World()->IsGameWorld())
				{
					if (UPressureDirectorSubsystem* Director = Context.World()->GetSubsystem<UPressureDirectorSubsystem>())
					{
						return Director;
					}
				}
			}
		}

		return nullptr;
	}

	/** 同时打日志和屏幕，方便 PIE 里直接看 */
	void Echo(const FString& Message, bool bWarning = false)
	{
		if (bWarning)
		{
			UE_LOG(LogPressureConsole, Warning, TEXT("%s"), *Message);
		}
		else
		{
			UE_LOG(LogPressureConsole, Log, TEXT("%s"), *Message);
		}

		if (GEngine != nullptr)
		{
			GEngine->AddOnScreenDebugMessage(-1, 4.0f, bWarning ? FColor::Red : FColor::Cyan, Message);
		}
	}

	/** 解析 0/1 或 true/false */
	bool ParseBoolArg(const FString& Arg, bool& bOutValue)
	{
		const FString Lower = Arg.TrimStartAndEnd().ToLower();
		if (Lower == TEXT("1") || Lower == TEXT("true") || Lower == TEXT("on") || Lower == TEXT("yes"))
		{
			bOutValue = true;
			return true;
		}
		if (Lower == TEXT("0") || Lower == TEXT("false") || Lower == TEXT("off") || Lower == TEXT("no"))
		{
			bOutValue = false;
			return true;
		}
		return false;
	}

	/** 解析 float，成功返回 true */
	bool ParseFloatArg(const FString& Arg, float& OutValue)
	{
		const FString Trimmed = Arg.TrimStartAndEnd();
		if (!Trimmed.IsNumeric())
		{
			return false;
		}
		OutValue = FCString::Atof(*Trimmed);
		return true;
	}

	// ------------------------------------------------------------------
	// 命令实现
	// ------------------------------------------------------------------

	void CommandDump(const TArray<FString>& /*Args*/, UWorld* World)
	{
		UPressureDirectorSubsystem* Director = GetDirector(World);
		if (Director == nullptr)
		{
			Echo(TEXT("[Pressure] 当前世界没有 PressureDirectorSubsystem（需要在 PIE / 游戏世界运行）"), /*bWarning*/ true);
			return;
		}

		Director->DumpToLog();

		// 逐行打到屏幕上，方便不切日志窗口
		TArray<FString> Lines;
		Director->BuildDebugString().ParseIntoArrayLines(Lines, /*bCullEmpty*/ false);
		for (const FString& Line : Lines)
		{
			if (GEngine != nullptr)
			{
				GEngine->AddOnScreenDebugMessage(-1, 6.0f, FColor::Cyan, Line);
			}
		}
	}

	void CommandSet(const TArray<FString>& Args, UWorld* World)
	{
		UPressureDirectorSubsystem* Director = GetDirector(World);
		if (Director == nullptr)
		{
			Echo(TEXT("[Pressure] 没有 PressureDirectorSubsystem"), /*bWarning*/ true);
			return;
		}

		if (Args.Num() < 2)
		{
			Echo(TEXT("用法: Pressure.Set <D|S|T> <0..1>"), /*bWarning*/ true);
			return;
		}

		float Value = 0.0f;
		if (!ParseFloatArg(Args[1], Value))
		{
			Echo(FString::Printf(TEXT("[Pressure] 无法解析数值: %s"), *Args[1]), /*bWarning*/ true);
			return;
		}

		const FString Channel = Args[0].TrimStartAndEnd().ToUpper();
		if (Channel == TEXT("D") || Channel == TEXT("DOMINANCE"))
		{
			Director->SetDominanceOverride(true, Value);
			Echo(FString::Printf(TEXT("[Pressure] Dominance 强制 = %.3f"), FMath::Clamp(Value, 0.0f, 1.0f)));
		}
		else if (Channel == TEXT("S") || Channel == TEXT("STRAIN"))
		{
			Director->SetStrainOverride(true, Value);
			Echo(FString::Printf(TEXT("[Pressure] Strain 强制 = %.3f"), FMath::Clamp(Value, 0.0f, 1.0f)));
		}
		else if (Channel == TEXT("T") || Channel == TEXT("TENSION"))
		{
			Director->SetTensionOverride(true, Value);
			Echo(FString::Printf(TEXT("[Pressure] Tension 强制 = %.3f"), FMath::Clamp(Value, 0.0f, 1.0f)));
		}
		else
		{
			Echo(FString::Printf(TEXT("[Pressure] 未知通道 %s（可用 D / S / T）"), *Channel), /*bWarning*/ true);
		}
	}

	void CommandSetSingle(const TArray<FString>& Args, UWorld* World, const TCHAR* Channel)
	{
		// Pressure.SetD 0.8 这种单参数写法
		TArray<FString> Forwarded;
		Forwarded.Add(Channel);
		if (Args.Num() > 0)
		{
			Forwarded.Add(Args[0]);
		}
		CommandSet(Forwarded, World);
	}

	void CommandSetD(const TArray<FString>& Args, UWorld* World)
	{
		CommandSetSingle(Args, World, TEXT("D"));
	}

	void CommandSetS(const TArray<FString>& Args, UWorld* World)
	{
		CommandSetSingle(Args, World, TEXT("S"));
	}

	void CommandLock(const TArray<FString>& Args, UWorld* World)
	{
		UPressureDirectorSubsystem* Director = GetDirector(World);
		if (Director == nullptr)
		{
			Echo(TEXT("[Pressure] 没有 PressureDirectorSubsystem"), /*bWarning*/ true);
			return;
		}

		bool bLock = true;
		if (Args.Num() > 0 && !ParseBoolArg(Args[0], bLock))
		{
			Echo(TEXT("用法: Pressure.Lock <0|1>"), /*bWarning*/ true);
			return;
		}

		Director->SetTensionLocked(bLock);
		Echo(FString::Printf(TEXT("[Pressure] Tension %s"), bLock ? TEXT("已冻结") : TEXT("已解冻")));
	}

	void CommandDebug(const TArray<FString>& Args, UWorld* World)
	{
		UPressureDirectorSubsystem* Director = GetDirector(World);
		if (Director == nullptr)
		{
			Echo(TEXT("[Pressure] 没有 PressureDirectorSubsystem"), /*bWarning*/ true);
			return;
		}

		bool bEnabled = true;
		if (Args.Num() > 0 && !ParseBoolArg(Args[0], bEnabled))
		{
			Echo(TEXT("用法: Pressure.Debug <0|1>"), /*bWarning*/ true);
			return;
		}

		Director->SetDebugEnabled(bEnabled);
		Echo(FString::Printf(TEXT("[Pressure] 屏幕调试 %s"), bEnabled ? TEXT("开") : TEXT("关")));
	}

	void CommandEvent(const TArray<FString>& Args, UWorld* World)
	{
		UPressureDirectorSubsystem* Director = GetDirector(World);
		if (Director == nullptr)
		{
			Echo(TEXT("[Pressure] 没有 PressureDirectorSubsystem"), /*bWarning*/ true);
			return;
		}

		APawn* TrackedPawn = Director->GetPrimaryTrackedPawn();
		if (TrackedPawn == nullptr)
		{
			Echo(TEXT("[Pressure] 还没有被追踪的玩家（Listener 未注册）"), /*bWarning*/ true);
			return;
		}

		EPressureEventType EventType = EPressureEventType::PlayerHitLanded;
		if (Args.Num() < 1 || !PressureMath::ParseEventType(Args[0], EventType))
		{
			Echo(TEXT("用法: Pressure.Event <PlayerHitLanded|PlayerHitTaken|PlayerPerfectDodge|...> [0..1]"), /*bWarning*/ true);
			return;
		}

		float Magnitude = 1.0f;
		if (Args.Num() > 1)
		{
			ParseFloatArg(Args[1], Magnitude);
		}

		FPressureEvent Event = FPressureEvent::Make(EventType, Magnitude);
		Event.Source = TrackedPawn;

		Director->PushEvent(TrackedPawn, Event);
		Echo(FString::Printf(TEXT("[Pressure] 注入事件 %s (%.2f)"), *Args[0], Magnitude));
	}

	void CommandReset(const TArray<FString>& /*Args*/, UWorld* World)
	{
		UPressureDirectorSubsystem* Director = GetDirector(World);
		if (Director == nullptr)
		{
			Echo(TEXT("[Pressure] 没有 PressureDirectorSubsystem"), /*bWarning*/ true);
			return;
		}

		Director->SetDominanceOverride(false);
		Director->SetStrainOverride(false);
		Director->SetTensionOverride(false);
		Director->SetTensionLocked(false);
		Echo(TEXT("[Pressure] 已清除所有强制项"));
	}
}

// ---------------------------------------------------------------------------
// 命令注册
// ---------------------------------------------------------------------------

static FAutoConsoleCommandWithWorldAndArgs GPressureDump(
	TEXT("Pressure.Dump"),
	TEXT("打印 Pressure Director 的完整状态（D/S/T/C + 12 条通道 + 当前响应）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandDump));

static FAutoConsoleCommandWithWorldAndArgs GPressureSet(
	TEXT("Pressure.Set"),
	TEXT("强制输入轴: Pressure.Set <D|S|T> <0..1>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandSet));

static FAutoConsoleCommandWithWorldAndArgs GPressureSetD(
	TEXT("Pressure.SetD"),
	TEXT("强制 Dominance: Pressure.SetD <0..1>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandSetD));

static FAutoConsoleCommandWithWorldAndArgs GPressureSetS(
	TEXT("Pressure.SetS"),
	TEXT("强制 Strain: Pressure.SetS <0..1>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandSetS));

static FAutoConsoleCommandWithWorldAndArgs GPressureLock(
	TEXT("Pressure.Lock"),
	TEXT("冻结/解冻 Tension: Pressure.Lock <0|1>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandLock));

static FAutoConsoleCommandWithWorldAndArgs GPressureDebug(
	TEXT("Pressure.Debug"),
	TEXT("开关屏幕调试文字: Pressure.Debug <0|1>"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandDebug));

static FAutoConsoleCommandWithWorldAndArgs GPressureEvent(
	TEXT("Pressure.Event"),
	TEXT("手动注入一个压力事件: Pressure.Event <EventName> [0..1]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandEvent));

static FAutoConsoleCommandWithWorldAndArgs GPressureReset(
	TEXT("Pressure.Reset"),
	TEXT("清除所有强制/冻结项，恢复自动评分"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandReset));
