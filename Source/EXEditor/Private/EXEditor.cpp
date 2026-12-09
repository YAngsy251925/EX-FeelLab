// Feel Lab — 编辑器模块入口
#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Containers/Ticker.h"

#include "UObject/Package.h"
#include "UObject/ObjectSaveContext.h"
#include "ToolMenus.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "ToolMenuEntry.h"
#include "Styling/AppStyle.h"

#include "Feel/Debug/SFeelDebugPanel.h"

// 资产维护函数仍定义在 FeelEditorCommands.cpp，但本模块不再引用它们：
// 已改为显式控制台命令 Feel.ReimportMixamo / Feel.CopyAnimToSkeleton /
// Feel.CheckSkeletons / Feel.MeasureRetarget，启动期不自动执行。
extern void FeelSeedSegmentsOnOpenAsset();

namespace
{
	void ToggleFeelDebugWindow()
	{
		FeelDebug::ToggleWindow();
	}

	void RegisterFeelToolbar()
	{
		UToolMenu* Toolbar = UToolMenus::Get() ? UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.LevelEditorToolBar.PlayToolBar")) : nullptr;
		if (!Toolbar)
		{
			return;
		}

		FToolMenuSection& Section = Toolbar->FindOrAddSection(TEXT("FeelLab"), FText::FromString(TEXT("Feel Lab")));

		FToolMenuEntry Entry = FToolMenuEntry::InitToolBarButton(
			TEXT("FeelLab.ToggleDebugWindow"),
			FExecuteAction::CreateStatic(&ToggleFeelDebugWindow),
			FText::FromString(TEXT("Feel Debug")),
			FText::FromString(TEXT("打开/关闭 Feel Lab 手感调试窗口")),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Debug")));

		Section.AddEntry(Entry);
	}

	/** 蒙太奇的通知轨道右键菜单里加一项：一次铺满四段（引擎原生没有这个能力） */
	void RegisterAnimNotifyMenu()
	{
		UToolMenus* ToolMenus = UToolMenus::Get();
		if (!ToolMenus)
		{
			return;
		}

		UToolMenu* Menu = ToolMenus->ExtendMenu(TEXT("Persona.AnimNotifyTrackContextMenu"));
		if (!Menu)
		{
			return;
		}

		FToolMenuSection& Section = Menu->FindOrAddSection(
			TEXT("FeelLab"), FText::FromString(TEXT("Feel Lab")));

		Section.AddMenuEntry(
			TEXT("FeelLab.SeedSegments"),
			FText::FromString(TEXT("添加招式分段（四等分）")),
			FText::FromString(TEXT("清掉旧的 Feel 分段，把 Startup / Active / Combo / Recovery 平均铺满整段动画")),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Debug")),
			FUIAction(FExecuteAction::CreateStatic(&FeelSeedSegmentsOnOpenAsset)));
	}
}

class FEXEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE_LOG(LogTemp, Display, TEXT("[EXEditor] Feel 编辑器模块已加载"));

		// 工具栏按钮：等 ToolMenus 就绪后注册
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateStatic(&RegisterFeelToolbar));
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateStatic(&RegisterAnimNotifyMenu));

		// 时间轴改为运行时从蒙太奇通知推导，表里的三段不再参与 Gameplay，
		// 因此不再订阅保存事件（详见 FeelEditorCommands.cpp 里已停用的 FeelAutoCompileOnMontageSaved）。

		// 启动期不自动改写任何资产。
		// 原先这里挂了一个延迟 25 秒的 ticker，每次启动都会：
		//   FeelReimportMixamo()        → 重导 CH45_TPose.fbx，覆盖 /Game/Feel/MixamoT/*
		//   FeelCopyAnimToNewSkeleton() → 重写 /Game/Feel/MixamoT/CrossPunch_Anim
		//   FeelCheckSkeletons() / FeelLabMeasureRetarget() → 只读诊断
		// FeelLabFixRetarget() 早已因同一理由停用。现全部改为显式控制台命令（Feel.*），
		// 需要时手动执行一次。
	}

	virtual void ShutdownModule() override
	{
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
	}
};

IMPLEMENT_MODULE(FEXEditorModule, EXEditor)
