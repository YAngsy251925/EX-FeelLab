// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonActivatableWidget.h"
#include "CommonInputModeTypes.h"
#include "Engine/DataTable.h"
#include "Input/EXInputTypes.h"
#include "EXActiveWidget.generated.h"

struct FUIActionBindingHandle;

DECLARE_LOG_CATEGORY_EXTERN(LogEXUI, Log, All);

/** 屏幕激活时的输入模式(参照 Lyra ELyraWidgetInputMode):Default=不干预(回退基类默认),Game=游戏输入+按捕获模式,Menu=纯 UI 输入 */
	UENUM(BlueprintType)
enum class EEXWidgetInputMode : uint8
{
	Default,
	GameAndMenu,
	Game,
	Menu
};

struct FUIActionBindingHandle;

/**
 * EX UI 屏幕基类。
 *
 * 在蓝图子类的细节面板里往 ActionBindings 数组添加 FDataTableRowHandle(选 DT_EXUniversalActions 的某行),
 * 运行时 NativeOnInitialized 会按索引逐项 RegisterUIActionBinding:
 *   - 数组第 i 项的绑定触发时,若蓝图定义了无参函数 Handle_i,则调用之;
 *   - 否则走 HandleAction(i) 兜底事件。
 * 注意:索引即身份——在中间插入/重排数组会使所有 Handle_N 的语义平移,建议只做追加。
 * 行通道的键不进改键系统;需要改键的动作用 IA 通道另开数组。
 */
UCLASS(Abstract)
class EX_API UEXActiveWidget : public UCommonActivatableWidget
{
	GENERATED_BODY()

public:
	/** 每项对应一个 UI 动作绑定:索引 i ↔ 蓝图函数 Handle_i */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "EXUI|Actions")
	TArray<FDataTableRowHandle> ActionBindings;

protected:
	/** 激活时应用的输入模式:HUD 类屏幕选 Game,菜单/弹窗选 Menu;Default=不干预(基类默认,当前等效 Menu 行为来源) */
	UPROPERTY(EditDefaultsOnly, Category = "EXUI|Input")
	EEXWidgetInputMode InputConfig = EEXWidgetInputMode::Default;

	/** Game/GameAndMenu 模式下的鼠标捕获行为 */
	UPROPERTY(EditDefaultsOnly, Category = "EXUI|Input")
	EMouseCaptureMode GameMouseCaptureMode = EMouseCaptureMode::CapturePermanently;

	//~UCommonActivatableWidget interface
	virtual TOptional<FUIInputConfig> GetDesiredInputConfig() const override;
	//~End of UCommonActivatableWidget interface

	/** 兜底分发:ActionBindings 第 BindingIndex 项触发且未定义 Handle_BindingIndex 时调用 */
	UFUNCTION(BlueprintImplementableEvent, Category = "EXUI|Actions")
	void HandleAction(int32 BindingIndex);

	virtual void NativeOnInitialized() override;
	virtual void NativeDestruct() override;

	//~UCommonActivatableWidget：Menu 类屏幕在激活期间压入 EX.InputMode.Menu
	virtual void NativeOnActivated() override;
	virtual void NativeOnDeactivated() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	void HandleActionDispatch(int32 BindingIndex);
	UFunction* FindHandleFunction(int32 BindingIndex) const;

	/** 数组索引 → 注册句柄 */
	TMap<int32, FUIActionBindingHandle> BindingHandles;

	/** Menu 模式的输入模式句柄（仅在 InputConfig == Menu 时有效） */
	FEXInputModeHandle MenuModeHandle;
};
