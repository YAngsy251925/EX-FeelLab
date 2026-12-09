// Copyright Epic Games, Inc. All Rights Reserved.

#include "UI/EXActiveWidget.h"

#include "CommonUITypes.h"
#include "Input/CommonUIInputTypes.h"

#include "Input/EXInputSubsystem.h"
#include "Input/EXInputTags.h"

DEFINE_LOG_CATEGORY(LogEXUI);

TOptional<FUIInputConfig> UEXActiveWidget::GetDesiredInputConfig() const
{
	// 参照 ULyraActivatableWidget:把屏幕上的输入模式下拉映射成激活栈的 FUIInputConfig
	switch (InputConfig)
	{
	case EEXWidgetInputMode::GameAndMenu:
		return FUIInputConfig(ECommonInputMode::All, GameMouseCaptureMode);
	case EEXWidgetInputMode::Game:
		return FUIInputConfig(ECommonInputMode::Game, GameMouseCaptureMode);
	case EEXWidgetInputMode::Menu:
		return FUIInputConfig(ECommonInputMode::Menu, EMouseCaptureMode::NoCapture);
	case EEXWidgetInputMode::Default:
	default:
		return TOptional<FUIInputConfig>();
	}
}

void UEXActiveWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	for (int32 Index = 0; Index < ActionBindings.Num(); ++Index)
	{
		const FDataTableRowHandle& RowHandle = ActionBindings[Index];
		if (RowHandle.IsNull())
		{
			UE_LOG(LogEXUI, Warning, TEXT("[%s] ActionBindings[%d] 未配置(DataTable/RowName 为空),已跳过。"), *GetName(), Index);
			continue;
		}

		FBindUIActionArgs Args(RowHandle, /*bShouldDisplayInActionBar=*/true,
			FSimpleDelegate::CreateWeakLambda(this, [this, Index]()
			{
				HandleActionDispatch(Index);
			}));
		BindingHandles.Add(Index, RegisterUIActionBinding(Args));

		UE_LOG(LogEXUI, Verbose, TEXT("[%s] ActionBindings[%d] (%s/%s) 已注册 → %s"),
			*GetName(), Index,
			*RowHandle.DataTable->GetName(), *RowHandle.RowName.ToString(),
			FindHandleFunction(Index) ? *FString::Printf(TEXT("Handle_%d"), Index) : TEXT("HandleAction(兜底)"));
	}
}

void UEXActiveWidget::NativeDestruct()
{
	for (TPair<int32, FUIActionBindingHandle>& Pair : BindingHandles)
	{
		RemoveActionBinding(Pair.Value);
	}
	BindingHandles.Reset();

	Super::NativeDestruct();
}

void UEXActiveWidget::NativeOnActivated()
{
	Super::NativeOnActivated();

	// 纯 UI 屏幕：整类游戏输入不参与映射（方案 §5.4）。GameAndMenu 对应 ECommonInputMode::All，游戏输入照常，所以不压模式。
	if (InputConfig == EEXWidgetInputMode::Menu && !MenuModeHandle.IsValid())
	{
		if (const APlayerController* PC = GetOwningPlayer())
		{
			if (UEXInputSubsystem* Input = UEXInputSubsystem::Get(PC))
			{
				MenuModeHandle = Input->PushInputMode(TAG_EX_INPUT_MODE_MENU);
			}
		}
	}
}

void UEXActiveWidget::NativeOnDeactivated()
{
	if (MenuModeHandle.IsValid())
	{
		if (const APlayerController* PC = GetOwningPlayer())
		{
			if (UEXInputSubsystem* Input = UEXInputSubsystem::Get(PC))
			{
				Input->PopInputMode(MenuModeHandle);
			}
		}
		MenuModeHandle = FEXInputModeHandle();
	}

	Super::NativeOnDeactivated();
}

void UEXActiveWidget::HandleActionDispatch(const int32 BindingIndex)
{
	if (UFunction* Function = FindHandleFunction(BindingIndex))
	{
		if (Function->NumParms == 0)
		{
			ProcessEvent(Function, nullptr);
			return;
		}
		UE_LOG(LogEXUI, Error, TEXT("[%s] 函数 Handle_%d 存在但带参数(须为无参 void),本次走 HandleAction 兜底。"), *GetName(), BindingIndex);
	}
	HandleAction(BindingIndex);
}

UFunction* UEXActiveWidget::FindHandleFunction(const int32 BindingIndex) const
{
	return GetClass()->FindFunctionByName(*FString::Printf(TEXT("Handle_%d"), BindingIndex));
}

#if WITH_EDITOR
void UEXActiveWidget::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	for (int32 Index = 0; Index < ActionBindings.Num(); ++Index)
	{
		const FDataTableRowHandle& RowHandle = ActionBindings[Index];
		if (RowHandle.IsNull())
		{
			UE_LOG(LogEXUI, Warning, TEXT("[编辑器校验][%s] ActionBindings[%d] 未配置。"), *GetName(), Index);
			continue;
		}
		const UScriptStruct* RowStruct = RowHandle.DataTable ? RowHandle.DataTable->GetRowStruct() : nullptr;
		if (RowStruct && !RowStruct->IsChildOf(FCommonInputActionDataBase::StaticStruct()))
		{
			UE_LOG(LogEXUI, Warning, TEXT("[编辑器校验][%s] ActionBindings[%d] 的表 %s 行结构不是 FCommonInputActionDataBase,注册时会被拒绝。"),
				*GetName(), Index, *RowHandle.DataTable->GetName());
		}
		if (!FindHandleFunction(Index))
		{
			UE_LOG(LogEXUI, Warning, TEXT("[编辑器校验][%s] 未找到 BP 函数 Handle_%d(若刚添加请先编译蓝图);触发时将走 HandleAction 兜底。"), *GetName(), Index);
		}
	}
}
#endif
