// Feel Lab — 探针与战斗组件挂载实现
#include "Feel/Core/FeelProbeSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"

#include "Feel/FeelTypes.h"
#include "Feel/Core/FeelProbeComponent.h"
#include "EXSandboxCharacter.h"
#include "Feel/Core/FeelCombatComponent.h"
#include "Game/GameHelperStatics.h"

bool UFeelProbeSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// 只在实际跑起来的世界里挂：PIE 与 Game
	return WorldType == EWorldType::PIE || WorldType == EWorldType::Game;
}

void UFeelProbeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// 生成时挂：SpawnActor 完成构造后立刻回调，不用轮询，也不会漏掉之后生成的 AI
	SpawnedHandle = InWorld.AddOnActorSpawnedHandler(
		FOnActorSpawned::FDelegate::CreateUObject(this, &UFeelProbeSubsystem::OnActorSpawned));

	// 关卡里已经摆好的 Pawn 不会触发生成回调，这里补一次
	for (TActorIterator<APawn> It(&InWorld); It; ++It)
	{
		AttachToPawn(*It);
	}
}

void UFeelProbeSubsystem::Deinitialize()
{
	if (SpawnedHandle.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			World->RemoveOnActorSpawnedHandler(SpawnedHandle);
		}
		SpawnedHandle.Reset();
	}

	Super::Deinitialize();
}

void UFeelProbeSubsystem::OnActorSpawned(AActor* Actor)
{
	if (APawn* Pawn = Cast<APawn>(Actor))
	{
		AttachToPawn(Pawn);
	}
}

void UFeelProbeSubsystem::AttachToPawn(APawn* Pawn)
{
	if (!Pawn || Pawn->HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	bool bAdded = false;

	if (!Pawn->FindComponentByClass<UFeelProbeComponent>())
	{
		UFeelProbeComponent* Probe = NewObject<UFeelProbeComponent>(Pawn, TEXT("FeelProbe"));
		Probe->RegisterComponent();
		bAdded = true;
	}

	// 战斗组件：AEXSandboxCharacter 在构造时就有，不该由这里补；
	// 其它 Pawn（AI、模板角色）暂时仍补挂，等基类切换完成后再删这段。
	if (!Pawn->IsA(AEXSandboxCharacter::StaticClass()) && !UGameHelperStatics::GetCombatComponent(Pawn))
	{
		UFeelCombatComponent* Combat = NewObject<UFeelCombatComponent>(Pawn, TEXT("FeelCombat"));
		Combat->RegisterComponent();
		bAdded = true;

		UE_LOG(LogFeel, Warning, TEXT("[FeelProbe] %s 不是 AEXSandboxCharacter，战斗组件是临时补挂的"), *GetNameSafe(Pawn));
	}

	if (bAdded)
	{
		UE_LOG(LogFeel, Display, TEXT("[FeelProbe] 已为 %s 挂上探针/战斗组件"), *GetNameSafe(Pawn));
	}
}
