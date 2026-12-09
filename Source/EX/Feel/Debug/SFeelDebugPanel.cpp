// Feel Lab — 运行时 Slate 调试面板实现
#include "Feel/Debug/SFeelDebugPanel.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Styling/CoreStyle.h"
#include "Rendering/DrawElements.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"

#include "Feel/FeelTypes.h"
#include "Feel/Data/FeelTableRows.h"
#include "Feel/Core/FeelCombatComponent.h"
#include "Game/GameHelperStatics.h"
#include "Feel/Core/FeelProbeComponent.h"
#include "Feel/Core/FeelTuningSubsystem.h"
#include "Feel/Core/FeelRecordSubsystem.h"
#include "Feel/Debug/FeelTransitionProbe.h"

#include "Input/EXInputSubsystem.h"
#include "Input/EXInputTags.h"
#include "Input/EXInputTypes.h"

namespace
{
	TSharedPtr<SWindow> GWindow;

	UFeelCombatComponent* FindCombatComp()
	{
		if (!GEngine)
		{
			return nullptr;
		}
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType != EWorldType::PIE && Context.WorldType != EWorldType::Game)
			{
				continue;
			}
			if (UWorld* World = Context.World())
			{
				if (APlayerController* PC = World->GetFirstPlayerController())
				{
					if (APawn* Pawn = PC->GetPawn())
					{
						if (UFeelCombatComponent* Comp = UGameHelperStatics::GetCombatComponent(Pawn))
						{
							return Comp;
						}
					}
				}
			}
		}
		return nullptr;
	}

	UFeelProbeComponent* FindProbeComp()
	{
		if (UFeelCombatComponent* Combat = FindCombatComp())
		{
			return Combat->GetOwner() ? Combat->GetOwner()->FindComponentByClass<UFeelProbeComponent>() : nullptr;
		}
		return nullptr;
	}

	UFeelTransitionProbe* FindTransitionProbe()
	{
		if (UFeelCombatComponent* Combat = FindCombatComp())
		{
			return Combat->GetOwner() ? Combat->GetOwner()->FindComponentByClass<UFeelTransitionProbe>() : nullptr;
		}
		return nullptr;
	}

	UFeelTuningSubsystem* FindTuningComp()
	{
		if (UFeelCombatComponent* Combat = FindCombatComp())
		{
			return UFeelTuningSubsystem::Get(Combat);
		}
		return nullptr;
	}

	const FLinearColor PanelBg(0.02f, 0.02f, 0.03f, 0.82f);
	const FLinearColor ColorStartup(0.42f, 0.42f, 0.48f, 1.f);
	const FLinearColor ColorActive(0.90f, 0.18f, 0.18f, 1.f);
	const FLinearColor ColorRecovery(0.18f, 0.42f, 0.85f, 1.f);
	const FLinearColor ColorCancel(0.15f, 0.85f, 0.35f, 0.55f);
	const FLinearColor ColorCombo(0.95f, 0.80f, 0.15f, 0.45f);
	const FLinearColor ColorPlayhead(1.f, 1.f, 1.f, 1.f);
}

// ---------------------------------------------------------------------------
// 独立窗口
// ---------------------------------------------------------------------------
void FeelDebug::ToggleWindow()
{
	if (GWindow.IsValid())
	{
		CloseWindow();
		return;
	}

	GWindow = SNew(SWindow)
		.Title(FText::FromString(TEXT("Feel Lab — 手感调试")))
		.ClientSize(FVector2D(660.f, 420.f))
		.SizingRule(ESizingRule::UserSized)
		.SupportsMinimize(true)
		.SupportsMaximize(false)
		.UseOSWindowBorder(true)
		[
			SNew(SFeelDebugPanel)
		];

	FSlateApplication::Get().AddWindow(GWindow.ToSharedRef(), true);
	UE_LOG(LogFeel, Display, TEXT("[FeelDebug] 调试窗口已打开"));
}

void FeelDebug::CloseWindow()
{
	if (GWindow.IsValid())
	{
		GWindow->RequestDestroyWindow();
		GWindow.Reset();
		UE_LOG(LogFeel, Display, TEXT("[FeelDebug] 调试窗口已关闭"));
	}
}

bool FeelDebug::IsWindowOpen()
{
	return GWindow.IsValid();
}

void FeelDebug::SetPanelVisible(bool bVisible)
{
	if (bVisible)
	{
		if (!GWindow.IsValid())
		{
			ToggleWindow();
		}
	}
	else
	{
		CloseWindow();
	}
}

bool FeelDebug::IsPanelVisible()
{
	return IsWindowOpen();
}

// ---------------------------------------------------------------------------
// 时间轴
// ---------------------------------------------------------------------------
void SFeelTimeline::Construct(const FArguments& InArgs)
{
	Combat = InArgs._Combat;
}

FVector2D SFeelTimeline::ComputeDesiredSize(float) const
{
	return FVector2D(600.f, 34.f);
}

void SFeelTimeline::UpdateHitstopFrameFromMouse(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UFeelCombatComponent* Comp = Combat.IsValid() ? Combat.Get() : FindCombatComp();
	const FCombatMoveRow* Move = Comp ? Comp->GetActiveMove() : nullptr;
	if (!Move || !Comp)
	{
		return;
	}
	const FFeelMoveTiming& Timing = Comp->GetActiveTiming();
	if (Timing.GetTotalFrames() <= 0)
	{
		return;
	}

	const float Width = MyGeometry.GetLocalSize().X;
	if (Width <= 0.f)
	{
		return;
	}

	const FVector2D Local = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	const int32 Frame = FMath::Clamp(
		FMath::RoundToInt(Local.X / Width * Timing.GetTotalFrames()), 0, Timing.GetTotalFrames() - 1);

	if (UFeelTuningSubsystem* Tuning = FindTuningComp())
	{
		Tuning->SetByName(TEXT("HitstopFrame"), FString::FromInt(Frame));
	}
}

FReply SFeelTimeline::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDraggingHitstop = true;
		UpdateHitstopFrameFromMouse(MyGeometry, MouseEvent);
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	return FReply::Unhandled();
}

FReply SFeelTimeline::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDraggingHitstop)
	{
		UpdateHitstopFrameFromMouse(MyGeometry, MouseEvent);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SFeelTimeline::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bDraggingHitstop && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bDraggingHitstop = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

int32 SFeelTimeline::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	UFeelCombatComponent* Comp = Combat.IsValid() ? Combat.Get() : FindCombatComp();
	const FCombatMoveRow* Move = Comp ? Comp->GetActiveMove() : nullptr;
	if (!Move)
	{
		return LayerId;
	}

	// 时间轴读组件推导出来的那份（蒙太奇通知），不再读表里的三段
	static const FFeelMoveTiming EmptyTiming;
	const FFeelMoveTiming& Timing = Comp ? Comp->GetActiveTiming() : EmptyTiming;
	if (Timing.GetTotalFrames() <= 0)
	{
		return LayerId;
	}

	const FVector2D Size = AllottedGeometry.GetLocalSize();
	const float Width = Size.X;
	const float Height = Size.Y;
	const float Total = static_cast<float>(Timing.GetTotalFrames());

	auto FrameToX = [Width, Total](int32 Frame)
	{
		return Width * FMath::Clamp(static_cast<float>(Frame) / Total, 0.f, 1.f);
	};

	// 底条：Startup → Active → Recovery
	const int32 StartupEnd = Timing.StartupFrames;
	const int32 ActiveEnd = Timing.StartupFrames + Timing.ActiveFrames;

	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(
		FVector2D(FrameToX(StartupEnd), Height), FSlateLayoutTransform(FVector2D(0.f, 0.f))),
		FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, ColorStartup);

	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(
		FVector2D(FrameToX(ActiveEnd) - FrameToX(StartupEnd), Height),
		FSlateLayoutTransform(FVector2D(FrameToX(StartupEnd), 0.f))),
		FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, ColorActive);

	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(
		FVector2D(Width - FrameToX(ActiveEnd), Height), FSlateLayoutTransform(FVector2D(FrameToX(ActiveEnd), 0.f))),
		FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, ColorRecovery);

	// 叠加：取消窗口（下半）与连段窗口（上半）
	const float HalfH = Height * 0.5f;
	for (const FCombatWindow& Window : Timing.CancelWindows)
	{
		if (!Window.IsOrdered())
		{
			continue;
		}
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(
			FVector2D(FrameToX(Window.CloseFrame + 1) - FrameToX(Window.OpenFrame), Height),
			FSlateLayoutTransform(FVector2D(FrameToX(Window.OpenFrame), 0.f))),
			FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, ColorCancel);
	}

	if (Timing.ComboWindow.IsOrdered())
	{
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(
			FVector2D(FrameToX(Timing.ComboWindow.CloseFrame + 1) - FrameToX(Timing.ComboWindow.OpenFrame), HalfH),
			FSlateLayoutTransform(FVector2D(FrameToX(Timing.ComboWindow.OpenFrame), 0.f))),
			FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, ColorCombo);
	}

	// 播放头
	if (Comp->IsMoveActive())
	{
		const float PlayheadX = FrameToX(Comp->GetCurrentMoveFrame());
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 3, AllottedGeometry.ToPaintGeometry(
			FVector2D(2.f, Height), FSlateLayoutTransform(FVector2D(PlayheadX - 1.f, 0.f))),
			FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, ColorPlayhead);
	}

	// 区域内文字标注：颜色代表什么，直接写在条上
	const FSlateFontInfo LabelFont = FCoreStyle::GetDefaultFontStyle("Regular", 9);
	auto DrawLabel = [&](int32 FromFrame, int32 ToFrame, const FString& Text, const FLinearColor& Tint)
	{
		const float X0 = FrameToX(FromFrame);
		const float X1 = FrameToX(ToFrame + 1);
		if (X1 - X0 < 34.f)
		{
			return; // 太窄就不写，避免糊成一团
		}
		FSlateDrawElement::MakeText(OutDrawElements, LayerId + 5,
			AllottedGeometry.ToPaintGeometry(FVector2D(X1 - X0, Height),
				FSlateLayoutTransform(FVector2D(X0 + 3.f, Height * 0.5f - 6.f))),
			Text, LabelFont, ESlateDrawEffect::None, Tint);
	};

	DrawLabel(0, StartupEnd - 1, FString::Printf(TEXT("Startup %d-%d"), 0, StartupEnd - 1), FLinearColor::White);
	DrawLabel(StartupEnd, ActiveEnd - 1, FString::Printf(TEXT("Active %d-%d"), StartupEnd, ActiveEnd - 1), FLinearColor::White);
	DrawLabel(ActiveEnd, Timing.GetTotalFrames() - 1, FString::Printf(TEXT("Recovery %d-%d"), ActiveEnd, Timing.GetTotalFrames() - 1), FLinearColor::White);

	for (int32 WindowIndex = 0; WindowIndex < Timing.CancelWindows.Num(); ++WindowIndex)
	{
		const FCombatWindow& Window = Timing.CancelWindows[WindowIndex];
		if (Window.IsOrdered())
		{
			DrawLabel(Window.OpenFrame, Window.CloseFrame,
				FString::Printf(TEXT("取消#%d %d-%d"), WindowIndex, Window.OpenFrame, Window.CloseFrame),
				FLinearColor(0.02f, 0.12f, 0.05f, 1.f));
		}
	}

	if (Timing.ComboWindow.IsOrdered())
	{
		DrawLabel(Timing.ComboWindow.OpenFrame, Timing.ComboWindow.CloseFrame,
			FString::Printf(TEXT("连段 %d-%d"), Timing.ComboWindow.OpenFrame, Timing.ComboWindow.CloseFrame),
			FLinearColor(0.12f, 0.09f, 0.0f, 1.f));
	}

	// 顿帧触发指针（可拖动）
	{
		const int32 HitstopFrame = Comp->GetResolvedHitstopFrame();
		if (HitstopFrame >= 0)
		{
			const float X = FrameToX(HitstopFrame);
			const FLinearColor MarkerColor(1.f, 0.55f, 0.05f, 1.f);

			// 竖线
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 7, AllottedGeometry.ToPaintGeometry(
				FVector2D(2.f, Height), FSlateLayoutTransform(FVector2D(X - 1.f, 0.f))),
				FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, MarkerColor);

			// 顶部把手（拖这里更稳）
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId + 8, AllottedGeometry.ToPaintGeometry(
				FVector2D(10.f, 6.f), FSlateLayoutTransform(FVector2D(X - 5.f, 0.f))),
				FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, MarkerColor);

			FSlateDrawElement::MakeText(OutDrawElements, LayerId + 9,
				AllottedGeometry.ToPaintGeometry(FVector2D(90.f, 12.f),
					FSlateLayoutTransform(FVector2D(FMath::Min(X + 4.f, Width - 92.f), Height - 13.f))),
				FString::Printf(TEXT("顿帧 %d"), HitstopFrame), LabelFont, ESlateDrawEffect::None, MarkerColor);
		}
	}

	return LayerId + 10;
}

// ---------------------------------------------------------------------------
// 面板
// ---------------------------------------------------------------------------
namespace
{
	/**
	 * 输入历史条：最近 8 条战斗输入边沿与结局。
	 * 与 EX.Input.History 读同一份数据（输入子系统时间轴），所以面板看到的数和控制台一致。
	 */
	FText BuildInputHistoryTextImpl()
	{
		UFeelCombatComponent* Comp = FindCombatComp();
		if (!Comp)
		{
			return FText::FromString(TEXT("输入历史：等待角色组件…"));
		}

		const APawn* Pawn = Cast<APawn>(Comp->GetOwner());
		const APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
		const UEXInputSubsystem* Sub = PC ? UEXInputSubsystem::Get(PC) : nullptr;
		if (!Sub)
		{
			return FText::FromString(TEXT("输入历史：输入子系统未就绪"));
		}

		auto IsCombatTag = [](const FGameplayTag& Tag) -> bool
		{
			return Tag == TAG_EX_INPUT_LIGHT || Tag == TAG_EX_INPUT_HEAVY
				|| Tag == TAG_EX_INPUT_DODGE || Tag == TAG_EX_INPUT_LOCKON;
		};

		TArray<FEXInputRecord> Rows;
		Sub->GetTrace().ForEachRecent(64, [&Rows, &IsCombatTag](const FEXInputRecord& Rec)
		{
			if (Rec.Phase == ETriggerEvent::Started && IsCombatTag(Rec.InputTag))
			{
				Rows.Add(Rec);
			}
		});

		if (Rows.Num() == 0)
		{
			return FText::FromString(TEXT("输入历史：（还没有战斗输入）"));
		}

		FString Text = TEXT("输入历史（最近 8 条）\n");
		const int32 First = FMath::Max(0, Rows.Num() - 8);
		for (int32 Index = Rows.Num() - 1; Index >= First; --Index)
		{
			const FEXInputRecord& Rec = Rows[Index];
			Text += FString::Printf(TEXT("  #%llu %-10s 引擎帧 %-6llu %s\n"),
				Rec.Seq, *Rec.InputTag.ToString(), Rec.Frame, *EXInput::DescribeOutcome(Rec.Outcome));
		}

		return FText::FromString(Text.TrimEnd());
	}

	FText BuildMetricsTextImpl()
	{
		UFeelCombatComponent* Comp = FindCombatComp();
		UFeelProbeComponent* Probe = FindProbeComp();
		const float LatencyMs = Probe ? Probe->GetLastLatencyMs() : 0.f;

		if (!Comp)
		{
			return FText::FromString(TEXT("等待角色组件…"));
		}

		return FText::FromString(FString::Printf(
			TEXT("A1 输入→逻辑 %.2f ms\n缓冲 %d / 兑现 %d / 丢弃 %d / 取消 %d"),
			LatencyMs, Comp->GetBufferedCount(), Comp->GetFulfilledCount(),
			Comp->GetDiscardedCount(), Comp->GetCancelCount()));
	}

	/**
	 * 招式记录：每一招一行，包含"过渡"和"输入"两侧的数据。
	 * 数据来自过渡探针（采集期间生成），不是临时算的——
	 * 这样面板看到的数和离线 CSV/回归脚本看到的是同一份。
	 */
	FText BuildMoveRecordsTextImpl()
	{
		UFeelTransitionProbe* Trans = FindTransitionProbe();
		if (!Trans)
		{
			return FText::FromString(TEXT("（未找到过渡探针）"));
		}

		const TArray<FFeelMoveRecord>& Records = Trans->GetMoveRecords();
		FString Out = FString::Printf(TEXT("采集中 %s / 逐帧 %d 行 / 招式 %d 条\n"),
			Trans->IsCapturing() ? TEXT("是") : TEXT("否"), Trans->GetRowCount(), Records.Num());

		if (Records.Num() == 0)
		{
			Out += TEXT("  还没有完整招式：先\"开始过渡采集\"，再出招");
			return FText::FromString(Out);
		}

		Out += TEXT("  TAG        帧  in out   D0    峰值角速度(骨)      峰值脚滑\n");
		const int32 First = FMath::Max(0, Records.Num() - 8);
		for (int32 i = First; i < Records.Num(); ++i)
		{
			const FFeelMoveRecord& R = Records[i];
			Out += FString::Printf(TEXT("  %-10s %3d %3d %3d %5.1f° %6.0f (%-8s) %5.0f/%-5.0f\n"),
				*R.MoveTag, R.Rows, R.BlendInFrames, R.BlendOutFrames,
				R.PoseDistAtBlendOut, R.PeakAngVel, *R.PeakAngVelBone.ToString(),
				R.MeanSlide, R.PeakSlide);
		}

		// 判读：in/out 帧数、D0、峰值角速度 是否落在"会被肉眼看见"的区间
		const FFeelMoveRecord& Last = Records.Last();
		const bool bBlendTooShort = Last.BlendOutFrames > 0 && Last.BlendOutFrames < 6;
		const bool bAngVelHigh = Last.PeakAngVel > 900.f;
		const bool bPoseFar = Last.PoseDistAtBlendOut > 35.f;
		Out += FString::Printf(TEXT("  判读：%s%s%s"),
			bBlendTooShort ? TEXT("出场 <6 帧（会被看见） ") : TEXT(""),
			bAngVelHigh ? TEXT("峰值角速度 >900（有跳变） ") : TEXT(""),
			bPoseFar ? TEXT("收招姿势距离 >35°（该做 combat stance）") : TEXT(""));
		return FText::FromString(Out);
	}
}

namespace
{
	/** 统一的参数增减逻辑：每个键有自己的步长与取值范围，布尔键直接翻转 */
	void ApplyTuningDelta(const FString& Key, float Delta)
	{
		UFeelTuningSubsystem* Tuning = FindTuningComp();
		if (!Tuning)
		{
			return;
		}

		const FString CurrentText = Tuning->GetByName(Key);
		if (CurrentText.IsEmpty())
		{
			return;
		}

		// 布尔键：翻转
		if (Key == TEXT("AutoHitstopOnActive") || Key == TEXT("EnableHitstop"))
		{
			const bool bCurrent = CurrentText == TEXT("1") || CurrentText.Equals(TEXT("true"), ESearchCase::IgnoreCase);
			Tuning->SetByName(Key, bCurrent ? TEXT("0") : TEXT("1"));
			return;
		}

		float StepSize = 1.f;
		float MinValue = 0.f;
		float MaxValue = 400.f;
		if (Key == TEXT("HitstopMs")) { StepSize = 5.f; MaxValue = 400.f; }
		else if (Key == TEXT("HitstopScale")) { StepSize = 0.05f; MaxValue = 4.f; }
		else if (Key == TEXT("MaxBufferFrames")) { StepSize = 1.f; MaxValue = 60.f; }

		const float Value = FMath::Clamp(FCString::Atof(*CurrentText) + StepSize * FMath::Sign(Delta), MinValue, MaxValue);

		// 用固定小数位传给 SetByName，避免科学计数法
		Tuning->SetByName(Key, FString::Printf(TEXT("%.4f"), Value));
	}
}

void SFeelDebugPanel::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(640.f)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(PanelBg)
			.Padding(10.f)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("FEEL DEBUG")))
					.ColorAndOpacity(FLinearColor(0.9f, 0.9f, 0.95f, 1.f))
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 2.f)
				[
					SNew(STextBlock)
					.Text(TAttribute<FText>::CreateLambda([]()
					{
						UFeelCombatComponent* Comp = FindCombatComp();
						const FCombatMoveRow* Move = Comp ? Comp->GetActiveMove() : nullptr;
						if (!Move)
						{
							return FText::FromString(TEXT("（未载入招式）"));
						}
						return FText::FromString(FString::Printf(TEXT("%s   帧 %d/%d   %d fps"),
							*Move->MoveTag.ToString(),
							Comp->IsMoveActive() ? Comp->GetCurrentMoveFrame() : 0,
							Comp->GetActiveTiming().GetTotalFrames(), Move->FrameRate));
					}))
					.ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.75f, 1.f))
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
				[
					SNew(SFeelTimeline)
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(STextBlock)
					.Text(TAttribute<FText>::CreateLambda([]() { return BuildMetricsTextImpl(); }))
					.ColorAndOpacity(FLinearColor(0.75f, 0.85f, 0.95f, 1.f))
				]

				// ---- 输入历史条（边沿 + 结局，与 EX.Input.History 同源）----
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
				[
					SNew(STextBlock)
					.Text(TAttribute<FText>::CreateLambda([]() { return BuildInputHistoryTextImpl(); }))
					.ColorAndOpacity(FLinearColor(0.85f, 0.82f, 0.7f, 1.f))
					.Font(FCoreStyle::GetDefaultFontStyle("Mono", 8))
				]

				// ---- 招式记录（过渡 + 输入，每招一行）----
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 2.f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("招式记录（过渡探针）")))
					.ColorAndOpacity(FLinearColor(0.9f, 0.9f, 0.95f, 1.f))
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(STextBlock)
					.Text(TAttribute<FText>::CreateLambda([]() { return BuildMoveRecordsTextImpl(); }))
					.ColorAndOpacity(FLinearColor(0.78f, 0.88f, 0.78f, 1.f))
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SButton)
						.OnClicked_Lambda([]()
						{
							if (UFeelTransitionProbe* Trans = FindTransitionProbe())
							{
								Trans->CaptureBaseline();
								Trans->StartCapture(TEXT("panel"));
							}
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("▶ 开始过渡采集")))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SButton)
						.OnClicked_Lambda([]()
						{
							if (UFeelTransitionProbe* Trans = FindTransitionProbe())
							{
								Trans->StopCapture();
							}
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("■ 停止采集")))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SButton)
						.OnClicked_Lambda([]()
						{
							if (UFeelTransitionProbe* Trans = FindTransitionProbe())
							{
								Trans->ClearMoveRecords();
							}
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("清空记录")))
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(TAttribute<FText>::CreateLambda([]()
						{
							UFeelTransitionProbe* Trans = FindTransitionProbe();
							if (!Trans)
							{
								return FText::FromString(TEXT("-"));
							}
							return FText::FromString(Trans->IsCapturing()
								? FString::Printf(TEXT("采集中：%d 行"), Trans->GetRowCount())
								: FString(TEXT("未采集")));
						}))
						.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.65f, 1.f))
					]
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(SButton)
						.OnClicked_Lambda([]()
						{
							if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(FindCombatComp()))
							{
								Recorder->Start(TEXT("adhoc"));
							}
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("● 开始录制")))
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 10.f, 0.f)
					[
						SNew(SButton)
						.OnClicked_Lambda([]()
						{
							if (UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(FindCombatComp()))
							{
								Recorder->Stop();
							}
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("■ 停止")))
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(TAttribute<FText>::CreateLambda([]()
						{
							UFeelRecordSubsystem* Recorder = UFeelRecordSubsystem::Get(FindCombatComp());
							if (!Recorder)
							{
								return FText::FromString(TEXT("-"));
							}
							return FText::FromString(Recorder->IsRecording()
								? FString::Printf(TEXT("录制中：%s"), *Recorder->GetCurrentLabel())
								: FString(TEXT("未录制")));
						}))
						.ColorAndOpacity(FLinearColor(0.9f, 0.6f, 0.6f, 1.f))
					]
				]

				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
				[
					MakeFloatRow(TEXT("HitstopMs"), TEXT("顿帧(毫秒)"), 0.f, 400.f, 1.f)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeFloatRow(TEXT("HitstopFrame"), TEXT("顿帧触发帧（拖时间轴橙针）"), -1.f, 600.f, 1.f)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeFloatRow(TEXT("MaxBufferFrames"), TEXT("缓冲保留上限(逻辑帧)"), 0.f, 60.f, 1.f)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					MakeBoolRow(TEXT("AutoHitstopOnActive"), TEXT("进入判定自动顿帧"))
				]
			]
		]
	];
}

TSharedRef<SWidget> SFeelDebugPanel::MakeFloatRow(const FString& Key, const FString& Label, float MinValue, float MaxValue, float Step)
{
	const FString KeyCopy = Key;

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.ColorAndOpacity(FLinearColor(0.62f, 0.62f, 0.66f, 1.f))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 2.f)
		[
			SNew(SSpinBox<float>)
			.MinValue(MinValue)
			.MaxValue(MaxValue)
			.MinSliderValue(MinValue)
			.MaxSliderValue(MaxValue)
			.Delta(Step)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
			.Value(TAttribute<float>::CreateLambda([KeyCopy]()
			{
				UFeelTuningSubsystem* Tuning = FindTuningComp();
				return Tuning ? FCString::Atof(*Tuning->GetByName(KeyCopy)) : 0.f;
			}))
			.OnValueChanged_Lambda([KeyCopy](float NewValue)
			{
				if (UFeelTuningSubsystem* Tuning = FindTuningComp())
				{
					Tuning->SetByName(KeyCopy, FString::Printf(TEXT("%.2f"), NewValue));
				}
			})
			.ToolTipText(FText::FromString(TEXT("可直接输入数值，回车生效；也可用右侧箭头微调")))
		];
}

TSharedRef<SWidget> SFeelDebugPanel::MakeBoolRow(const FString& Key, const FString& Label)
{
	const FString KeyCopy = Key;

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Label))
			.ColorAndOpacity(FLinearColor(0.62f, 0.62f, 0.66f, 1.f))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 2.f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([KeyCopy]()
			{
				UFeelTuningSubsystem* Tuning = FindTuningComp();
				const bool bOn = Tuning && Tuning->GetByName(KeyCopy) == TEXT("1");
				return bOn ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([KeyCopy](ECheckBoxState NewState)
			{
				if (UFeelTuningSubsystem* Tuning = FindTuningComp())
				{
					Tuning->SetByName(KeyCopy, NewState == ECheckBoxState::Checked ? TEXT("1") : TEXT("0"));
				}
			})
		];
}

FReply SFeelDebugPanel::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// 返回 Handled：点击落在面板上就不再下发给 PIE 视口，避免按钮偶尔"点不到"
	return FReply::Handled();
}

FText SFeelDebugPanel::BuildMetricsText() const
{
	return BuildMetricsTextImpl();
}

FText SFeelDebugPanel::BuildHeaderText() const
{
	return FText::FromString(TEXT("FEEL DEBUG"));
}

UFeelCombatComponent* SFeelDebugPanel::FindCombat()
{
	return FindCombatComp();
}

UFeelTuningSubsystem* SFeelDebugPanel::FindTuning()
{
	return FindTuningComp();
}
