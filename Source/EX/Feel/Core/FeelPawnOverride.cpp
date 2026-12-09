// Feel Lab — 默认 Pawn 覆盖（不修改 Blueprint，纯 C++ 基类逻辑）
//
// 背景：Lvl_ThirdPerson 的 WorldSettings 里 GameMode Override = BP_ThirdPersonGameMode，
// 优先于 GlobalDefaultGameMode；而该 BP 的 CDO（DefaultPawnClass）通过 MCP 写不进去（set_properties 返回 false）。
// 因此把「用哪个 Pawn」这件事上移到 AEXGameMode 基类，用 ini 开关控制，可随时改回模板角色。
//
// DefaultEngine.ini:
//   [FeelLab]
//   UseWalkerPawn=True
//   WalkerPawnClass=/Game/IsolatedExamples/Locomotor/BP_Walker.BP_Walker_C

#include "EXGameMode.h"

#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

#include "Feel/FeelTypes.h"

namespace FeelPawnOverride
{
	struct FSettings
	{
		bool bEnabled = false;
		FString PawnClassPath;
		bool bOverrideController = true;
		FString ControllerClassPath;
	};

	static const FSettings& GetSettings()
	{
		static FSettings Cached;
		static bool bInitialized = false;
		if (!bInitialized)
		{
			bInitialized = true;

			GConfig->GetBool(TEXT("FeelLab"), TEXT("UseWalkerPawn"), Cached.bEnabled, GEngineIni);
			if (!GConfig->GetString(TEXT("FeelLab"), TEXT("WalkerPawnClass"), Cached.PawnClassPath, GEngineIni))
			{
				Cached.PawnClassPath = TEXT("/Game/IsolatedExamples/Locomotor/BP_Walker.BP_Walker_C");
			}

			GConfig->GetBool(TEXT("FeelLab"), TEXT("OverridePlayerController"), Cached.bOverrideController, GEngineIni);
			if (!GConfig->GetString(TEXT("FeelLab"), TEXT("WalkerControllerClass"), Cached.ControllerClassPath, GEngineIni))
			{
				Cached.ControllerClassPath = TEXT("/Game/IsolatedExamples/Locomotor/PC_Locomotor.PC_Locomotor_C");
			}

			UE_LOG(LogFeel, Display, TEXT("[Feel] Pawn 覆盖配置：Enable=%d Class=%s | Controller 覆盖：%d Class=%s"),
				Cached.bEnabled ? 1 : 0, *Cached.PawnClassPath,
				Cached.bOverrideController ? 1 : 0, *Cached.ControllerClassPath);
		}
		return Cached;
	}
}

UClass* AEXGameMode::GetDefaultPawnClassForController_Implementation(AController* InController)
{
	const FeelPawnOverride::FSettings& Settings = FeelPawnOverride::GetSettings();
	if (Settings.bEnabled && !Settings.PawnClassPath.IsEmpty())
	{
		if (UClass* OverrideClass = LoadClass<APawn>(nullptr, *Settings.PawnClassPath))
		{
			UE_LOG(LogFeel, Display, TEXT("[Feel] 默认 Pawn 已覆盖为 %s"), *GetNameSafe(OverrideClass));
			return OverrideClass;
		}
		UE_LOG(LogFeel, Error, TEXT("[Feel] 加载覆盖 Pawn 失败：%s"), *Settings.PawnClassPath);
	}
	return Super::GetDefaultPawnClassForController_Implementation(InController);
}

APlayerController* AEXGameMode::SpawnPlayerController(ENetRole InRemoteRole, const FString& Options)
{
	const FeelPawnOverride::FSettings& Settings = FeelPawnOverride::GetSettings();
	if (Settings.bOverrideController && Settings.bEnabled && !Settings.ControllerClassPath.IsEmpty())
	{
		if (UClass* ControllerClass = LoadClass<APlayerController>(nullptr, *Settings.ControllerClassPath))
		{
			PlayerControllerClass = ControllerClass;
			UE_LOG(LogFeel, Display, TEXT("[Feel] 玩家控制器已覆盖为 %s"), *GetNameSafe(ControllerClass));
		}
		else
		{
			UE_LOG(LogFeel, Warning, TEXT("[Feel] 加载覆盖控制器失败：%s（沿用默认）"), *Settings.ControllerClassPath);
		}
	}
	return Super::SpawnPlayerController(InRemoteRole, Options);
}
