// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/EXGameFeatureAction_AddWidget.h"

#include "CommonLocalPlayer.h"
#include "CommonUIExtensions.h"
#include "Components/GameFrameworkComponentManager.h"
#include "Engine/GameInstance.h"
#include "GameModes/EXExperienceManagerComponent.h"
#include "Misc/ConfigCacheIni.h"
#include "PrimaryGameLayout.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#define LOCTEXT_NAMESPACE "EXGameFeatures"

void UEXGameFeatureAction_AddWidgets::OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context)
{
	Super::OnGameFeatureDeactivating(Context);

	if (FPerContextData* ActiveData = ContextData.Find(Context))
	{
		ensure(ActiveData);
		Reset(*ActiveData);
	}
}

#if WITH_EDITOR
EDataValidationResult UEXGameFeatureAction_AddWidgets::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = CombineDataValidationResults(Super::IsDataValid(Context), EDataValidationResult::Valid);

	int32 EntryIndex = 0;
	for (const FEXHUDLayoutRequest& Entry : Layout)
	{
		if (Entry.LayoutClass.IsNull())
		{
			Result = EDataValidationResult::Invalid;
			Context.AddError(FText::Format(LOCTEXT("LayoutHasNullClass", "Layout[{0}] 的 LayoutClass 为空"), FText::AsNumber(EntryIndex)));
		}
		if (!Entry.LayerID.IsValid())
		{
			Result = EDataValidationResult::Invalid;
			Context.AddError(FText::Format(LOCTEXT("LayoutHasNoTag", "Layout[{0}] 的 LayerID 未设置"), FText::AsNumber(EntryIndex)));
		}
		++EntryIndex;
	}

	EntryIndex = 0;
	for (const FEXHUDElementEntry& Entry : Widgets)
	{
		if (Entry.WidgetClass.IsNull())
		{
			Result = EDataValidationResult::Invalid;
			Context.AddError(FText::Format(LOCTEXT("EntryHasNullClass", "Widgets[{0}] 的 WidgetClass 为空"), FText::AsNumber(EntryIndex)));
		}
		if (!Entry.SlotID.IsValid())
		{
			Result = EDataValidationResult::Invalid;
			Context.AddError(FText::Format(LOCTEXT("EntryHasNoTag", "Widgets[{0}] 的 SlotID 未设置"), FText::AsNumber(EntryIndex)));
		}
		++EntryIndex;
	}

	return Result;
}
#endif

void UEXGameFeatureAction_AddWidgets::AddToWorld(const FWorldContext& WorldContext, const FGameFeatureStateChangeContext& ChangeContext)
{
	UWorld* World = WorldContext.World();
	UGameInstance* GameInstance = WorldContext.OwningGameInstance;
	FPerContextData& ActiveData = ContextData.FindOrAdd(ChangeContext);

	if ((GameInstance != nullptr) && (World != nullptr) && World->IsGameWorld())
	{
		if (UGameFrameworkComponentManager* ComponentManager = UGameInstance::GetSubsystem<UGameFrameworkComponentManager>(GameInstance))
		{
			TSoftClassPtr<AActor> ReceiverClass = APlayerController::StaticClass();

			TSharedPtr<FComponentRequestHandle> ExtensionRequestHandle = ComponentManager->AddExtensionHandler(
				ReceiverClass,
				UGameFrameworkComponentManager::FExtensionHandlerDelegate::CreateUObject(this, &ThisClass::HandleActorExtension, ChangeContext));
			ActiveData.ComponentRequests.Add(ExtensionRequestHandle);

			UE_LOG(LogEXExperience, Log, TEXT("[AddWidgets] 已注册扩展处理器(世界:%s,已有 PC 将补发 ExtensionAdded)"), *GetNameSafe(World));
		}
	}
}

void UEXGameFeatureAction_AddWidgets::Reset(FPerContextData& ActiveData)
{
	ActiveData.ComponentRequests.Empty();

	for (TPair<FObjectKey, FPerActorData>& Pair : ActiveData.ActorData)
	{
		for (FUIExtensionHandle& Handle : Pair.Value.ExtensionHandles)
		{
			Handle.Unregister();
		}
	}
	ActiveData.ActorData.Empty();
}

void UEXGameFeatureAction_AddWidgets::HandleActorExtension(AActor* Actor, FName EventName, FGameFeatureStateChangeContext ChangeContext)
{
	FPerContextData& ActiveData = ContextData.FindOrAdd(ChangeContext);
	if ((EventName == UGameFrameworkComponentManager::NAME_ExtensionRemoved) || (EventName == UGameFrameworkComponentManager::NAME_ReceiverRemoved))
	{
		RemoveWidgets(Actor, ActiveData);
	}
	else if ((EventName == UGameFrameworkComponentManager::NAME_ExtensionAdded) || (EventName == UGameFrameworkComponentManager::NAME_GameActorReady))
	{
		UE_LOG(LogEXExperience, Log, TEXT("[AddWidgets] 收到扩展事件 %s(Actor:%s)"), *EventName.ToString(), *GetNameSafe(Actor));
		AddWidgets(Actor, ActiveData);
	}
}

namespace
{
	/**
	 * Feel Lab：HUD 组装总开关。
	 * 当前默认角色换成了 GASP 的 SandboxCharacter + PC_Sandbox，UI Policy 链没接通，
	 * 推层必然报错。与其删体验里的动作（不可逆、要改 BP），不如用 ini 开关关掉：
	 *   [FeelLab] EnableHUDAssembly=True 即可恢复。
	 */
	bool IsHUDAssemblyEnabled()
	{
		static bool bEnabled = false;
		static bool bInitialized = false;
		if (!bInitialized)
		{
			bInitialized = true;
			GConfig->GetBool(TEXT("FeelLab"), TEXT("EnableHUDAssembly"), bEnabled, GEngineIni);
		}
		return bEnabled;
	}
}

void UEXGameFeatureAction_AddWidgets::AddWidgets(AActor* Actor, FPerContextData& ActiveData)
{
	if (!IsHUDAssemblyEnabled())
	{
		UE_LOG(LogEXExperience, Display, TEXT("[AddWidgets] 已按配置关闭 HUD 组装（[FeelLab] EnableHUDAssembly）"));
		return;
	}

	APlayerController* PlayerController = CastChecked<APlayerController>(Actor);

	// 专用服务器上的 PC 没有 LocalPlayer,直接跳过
	UCommonLocalPlayer* LocalPlayer = Cast<UCommonLocalPlayer>(PlayerController->Player);
	if (LocalPlayer == nullptr)
	{
		UE_LOG(LogEXExperience, Warning, TEXT("[AddWidgets] PC %s 无 LocalPlayer(专用服务器?),跳过"), *GetNameSafe(PlayerController));
		return;
	}

	FPerActorData& ActorData = ActiveData.ActorData.FindOrAdd(PlayerController);

 	UE_LOG(LogEXExperience, Log, TEXT("[AddWidgets] 开始推入(PC:%s,Layout=%d 条,Widgets=%d 条)"),
		*GetNameSafe(PlayerController), Layout.Num(), Widgets.Num());

	for (const FEXHUDLayoutRequest& Entry : Layout)
	{
		// LoadSynchronous 返回 UClass*;运行时链路全程用 UClass*,只在推入 API 的 TSubclassOf 参数处由构造函数接管
		if (UClass* LoadedLayoutClass = Entry.LayoutClass.LoadSynchronous())
		{
			if (!LoadedLayoutClass->IsChildOf(UCommonActivatableWidget::StaticClass()))
			{
				UE_LOG(LogEXExperience, Error, TEXT("[AddWidgets] LayoutClass %s 不是 UCommonActivatableWidget 的子类,无法推入层栈"), *LoadedLayoutClass->GetName());
				continue;
			}

			// 先判别失败原因:根布局缺失(Policy 链)还是层未注册(构造脚本)
			UPrimaryGameLayout* RootLayout = UPrimaryGameLayout::GetPrimaryGameLayout(LocalPlayer);
			UCommonActivatableWidgetContainerBase* Layer = RootLayout ? RootLayout->GetLayerWidget(Entry.LayerID) : nullptr;

			if (RootLayout == nullptr)
			{
				UE_LOG(LogEXExperience, Error, TEXT("[AddWidgets] 找不到根布局——Policy 链未生效:① ini 注入 DefaultUIPolicyClass 后是否重启过编辑器;② B_EXUIPolicy 的 LayoutClass 是否已设为 W_EXRootLayout"));
				continue;
			}
			if (Layer == nullptr)
			{
				UE_LOG(LogEXExperience, Error, TEXT("[AddWidgets] 根布局存在但层 %s 未注册——检查 W_EXRootLayout 构造脚本的 RegisterLayer(LayerTag,Stack),tag 必须与动作里的 LayerID 逐字一致"), *Entry.LayerID.ToString());
				continue;
			}

			UCommonActivatableWidget* Pushed = UCommonUIExtensions::PushContentToLayer_ForPlayer(LocalPlayer, Entry.LayerID, LoadedLayoutClass);
			ActorData.LayoutsAdded.Add(Pushed);
			UE_LOG(LogEXExperience, Log, TEXT("[AddWidgets] 推层 %s → %s:%s"), *Entry.LayerID.ToString(), *GetNameSafe(LoadedLayoutClass), Pushed ? TEXT("成功") : TEXT("失败"));
		}
		else
		{
			UE_LOG(LogEXExperience, Warning, TEXT("[AddWidgets] Layout 条目的 LayoutClass 未加载(null),跳过"));
		}
	}

	if (UUIExtensionSubsystem* ExtensionSubsystem = PlayerController->GetWorld()->GetSubsystem<UUIExtensionSubsystem>())
	{
		for (const FEXHUDElementEntry& Entry : Widgets)
		{
			ActorData.ExtensionHandles.Add(ExtensionSubsystem->RegisterExtensionAsWidgetForContext(Entry.SlotID, LocalPlayer, Entry.WidgetClass.LoadSynchronous(), -1));
		}
	}
}

void UEXGameFeatureAction_AddWidgets::RemoveWidgets(AActor* Actor, FPerContextData& ActiveData)
{
	APlayerController* PlayerController = CastChecked<APlayerController>(Actor);

	// 同一时刻可能有多个 PC 实例(无缝切换等),只拆登记过的那个
	FPerActorData* ActorData = ActiveData.ActorData.Find(PlayerController);
	if (ActorData)
	{
		for (TWeakObjectPtr<UCommonActivatableWidget>& AddedLayout : ActorData->LayoutsAdded)
		{
			if (AddedLayout.IsValid())
			{
				AddedLayout->DeactivateWidget();
			}
		}

		for (FUIExtensionHandle& Handle : ActorData->ExtensionHandles)
		{
			Handle.Unregister();
		}
		ActiveData.ActorData.Remove(PlayerController);
	}
}

#undef LOCTEXT_NAMESPACE
