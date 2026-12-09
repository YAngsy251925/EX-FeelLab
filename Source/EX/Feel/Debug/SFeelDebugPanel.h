// Feel Lab — 运行时 Slate 调试面板
//
// 为什么用 Slate 而不是 AHUD：Slate 能做出可交互的按钮/滑条/多面板布局，
// 而且通过 AddViewportWidgetContent 挂到 GameViewport 上，PIE 与打包版都能用。
#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class UFeelCombatComponent;
class UFeelTuningSubsystem;

namespace FeelDebug
{
	/** 打开/关闭独立的调试窗口（编辑器工具栏按钮 & 控制台 Feel.Debug 共用） */
	EX_API void ToggleWindow();
	EX_API void CloseWindow();
	EX_API bool IsWindowOpen();

	/** 兼容旧入口：等价于开关窗口 */
	EX_API void SetPanelVisible(bool bVisible);
	EX_API bool IsPanelVisible();
}

/**
 * 时间轴：把 Startup / Active / Recovery / 取消窗口 / 连段窗口 画成一条彩条，
 * 播放头随当前帧移动。参数直接从角色组件读，Slate 每帧重绘。
 */
class SFeelTimeline : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SFeelTimeline) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UFeelCombatComponent>, Combat)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

	// 拖动橙色指针 = 改顿帧触发帧
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	void UpdateHitstopFrameFromMouse(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);

	TWeakObjectPtr<UFeelCombatComponent> Combat;
	bool bDraggingHitstop = false;
};

/** 主面板 */
class SFeelDebugPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFeelDebugPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** 吃掉鼠标点击，避免 PIE 运行时点击穿透到游戏视口（"按了没反应"的原因之一） */
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	TSharedRef<SWidget> MakeFloatRow(const FString& Key, const FString& Label, float MinValue, float MaxValue, float Step);
	TSharedRef<SWidget> MakeBoolRow(const FString& Key, const FString& Label);
	FText BuildMetricsText() const;
	FText BuildHeaderText() const;

	static UFeelCombatComponent* FindCombat();
	static UFeelTuningSubsystem* FindTuning();
};
