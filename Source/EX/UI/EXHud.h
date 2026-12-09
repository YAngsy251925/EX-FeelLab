// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonActivatableWidget.h"
#include "EXActiveWidget.h"
#include "EXHud.generated.h"

struct FUIActionBindingHandle;

/**
 * EX HUD 布局基类(由体验/层栈推入 Game 层使用)。
 *
 * 按 Lyra 方式用 tag 通道绑定 Esc:原生 tag UI.ESCMENU(本类 cpp 中注册),
 * 键位由 DefaultInput.ini [/Script/CommonUI.CommonUIInputSettings] +InputActions 的 ActionTag=UI.ESCMENU 提供。
 * 触发时 EscMenuClass 非空则 PushStreamedContentToLayer_ForPlayer 推入 UI.Layer.Menu。
 * HUD 非持久绑定:仅当本 widget 在激活树内才命中 Esc;菜单打开后激活树切走,
 * Esc 自动改由菜单层消费并按栈顶关闭——无需写任何屏蔽代码。
 */
UCLASS()
class EX_API UEXHud : public UEXActiveWidget
{
	GENERATED_BODY()

public:
	/** Esc 触发时推入菜单层的屏幕类(软类引用,流送加载;为空则只打日志) */
	UPROPERTY(EditDefaultsOnly, Category = "EXUI|HUD")
	TSoftClassPtr<UCommonActivatableWidget> EscMenuClass;

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeDestruct() override;

private:
	void HandleEscAction();

	/** tag 通道注册句柄(HUD 非持久,仅激活树内生效) */
	FUIActionBindingHandle EscBindingHandle;
};
