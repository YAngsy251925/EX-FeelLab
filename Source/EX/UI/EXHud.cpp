// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/EXHud.h"

#include "CommonUIExtensions.h"
#include "Input/CommonUIInputTypes.h"
#include "NativeGameplayTags.h"

// 原生 tag(模块加载期注册,无需 DefaultGameplayTags.ini):
// UI.Action.ESCMENU → DefaultInput.ini [CommonUIInputSettings] +InputActions 的查表键(键位来源);
//   注意 FUIActionTag 的根 tag 是 "UI.Action"(UITag.h:138),Esc 动作 tag 必须在它之下,否则 ConvertChecked 直接 check 崩溃;
// UI.Layer.Menu → 菜单屏目标层(与 W_EXRootLayout 的层栈绑定名对齐)。
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_EX_UI_ESCMENU, "UI.Action.ESCMENU");
UE_DEFINE_GAMEPLAY_TAG_STATIC(TAG_EX_UI_LAYER_MENU, "UI.Layer.Menu");

DEFINE_LOG_CATEGORY_STATIC(LogEXHud, Log, All);

void UEXHud::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	// Lyra 模式(LyraHUDLayout.cpp:39):tag 通道,bDisplayInActionBar=false,
	// 键位在绑定时由 CommonUIInputSettings 查表拷成裸 FKey(不进改键系统)。
	FBindUIActionArgs BindArgs(FUIActionTag::ConvertChecked(TAG_EX_UI_ESCMENU), /*bShouldDisplayInActionBar=*/false,
		FSimpleDelegate::CreateUObject(this, &ThisClass::HandleEscAction));
	EscBindingHandle = RegisterUIActionBinding(BindArgs);
}

void UEXHud::NativeDestruct()
{
	if (EscBindingHandle.IsValid())
	{
		RemoveActionBinding(EscBindingHandle);
		EscBindingHandle = FUIActionBindingHandle();
	}

	Super::NativeDestruct();
}

void UEXHud::HandleEscAction()
{
	if (EscMenuClass.IsNull())
	{
		UE_LOG(LogEXHud, Warning, TEXT("[%s] Esc 触发,但 EscMenuClass 未配置,无屏可推。"), *GetName());
		return;
	}

	if (ULocalPlayer* LocalPlayer = GetOwningLocalPlayer())
	{
		UCommonUIExtensions::PushStreamedContentToLayer_ForPlayer(LocalPlayer, TAG_EX_UI_LAYER_MENU, EscMenuClass);
	}
}
