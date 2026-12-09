// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NativeGameplayTags.h"

/**
 * EX UI 层 tag(原生注册,与 Lyra UI.Layer.* 同名对齐)。
 * 层栈绑定:W_EXRootLayout(BP,UPrimaryGameLayout 子类)里每层 CommonActivatableWidgetStack
 * 的 LayerName 选这里的 tag;推入方(如 UEXGameFeatureAction_AddWidgets / UEXHud)用同名 tag。
 */
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_EX_UI_LAYER_GAME);
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_EX_UI_LAYER_GAMEMENU);
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_EX_UI_LAYER_MENU);
EX_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_EX_UI_LAYER_MODAL);
