// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreToast.h"

#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "LevelEditor.h"
#include "SLevelViewport.h"
#include "Modules/ModuleManager.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SSpacer.h"

static TSharedPtr<SVerticalBox>  ToastContainer;
static TWeakPtr<STheatreToast>   ActiveToast;

void STheatreToast::Construct(const FArguments& InArgs)
{
	TotalDuration = FMath::Max(InArgs._Duration, FadeInDuration + FadeOutDuration + 0.5f);
	FadeSequence  = FCurveSequence(0.f, TotalDuration);
	FadeSequence.Play(AsShared());

	const int32 FontSize = InArgs._FontSize > 0 ? InArgs._FontSize : 12;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
		.Padding(FMargin(24.f, 14.f))
		[
			SAssignNew(MessageTextBlock, STextBlock)
			.Text(InArgs._Message)
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", FontSize))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"))
			.ShadowOffset(FVector2D(0.f, 1.f))
			.ShadowColorAndOpacity(FLinearColor(0.f, 0.f, 0.f, 0.45f))
		]
	];
}

void STheatreToast::Show(const FText& Message, float Duration, int32 FontSize)
{
	// If a toast is already on screen, update its message and restart — no stacking
	if (TSharedPtr<STheatreToast> Existing = ActiveToast.Pin())
	{
		Existing->SetMessageText(Message);
		Existing->Restart();
		return;
	}

	if (!ToastContainer.IsValid())
	{
		ToastContainer = SNew(SVerticalBox);

		TSharedRef<SWidget> Host = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			[ SNew(SSpacer) ]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			.Padding(0.f, 0.f, 0.f, 80.f)
			[
				ToastContainer.ToSharedRef()
			];

		// BUG FIX: this used to mount on the stock Level Editor viewport's own overlay -- several
		// Slate layers BELOW the chip dock's SetDockBlockingOverlay slot. A toast fired while the
		// Camera Console (or the slow-task scrim) owns that slot rendered, but invisibly, entirely
		// hidden behind it -- e.g. the recording countdown never appeared while the console was open.
		// AddTopmostOverlay sits above even the blocking overlay, so this now actually shows.
		if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
		{
			ViewportService->AddTopmostOverlay(Host);
		}
		else
		{
			// Outside Theatre.exe (no chip-dock bus) -- fall back to the stock viewport overlay.
			FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
			TSharedPtr<SLevelViewport> Viewport = LevelEditorModule.GetFirstActiveLevelViewport();
			if (!Viewport.IsValid())
			{
				ToastContainer.Reset();
				return;
			}
			Viewport->AddOverlayWidget(Host);
		}
	}

	TSharedRef<STheatreToast> NewToast = SNew(STheatreToast).Message(Message).Duration(Duration).FontSize(FontSize);
	ActiveToast = NewToast;

	ToastContainer->AddSlot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(0.f, 4.f)
		[ NewToast ];
}

void STheatreToast::Restart()
{
	bSequenceStarted = false;
	bExpired         = false;
	FadeSequence.Play(AsShared());
}

void STheatreToast::UpdateMessage(const FText& NewMessage)
{
	if (TSharedPtr<STheatreToast> Existing = ActiveToast.Pin())
		Existing->SetMessageText(NewMessage);
}

void STheatreToast::SetMessageText(const FText& NewMessage)
{
	if (MessageTextBlock.IsValid())
		MessageTextBlock->SetText(NewMessage);
}

float STheatreToast::GetOpacity() const
{
	const float T           = FadeSequence.GetLerp();
	const float FadeInNorm  = FadeInDuration / TotalDuration;
	const float FadeOutNorm = 1.0f - FadeOutDuration / TotalDuration;

	if (T < FadeInNorm)
	{
		// Cubic ease-out: fast rise, gentle settle
		const float Local = T / FadeInNorm;
		return 1.0f - FMath::Pow(1.0f - Local, 3.0f);
	}
	if (T > FadeOutNorm)
	{
		// Cubic ease-in: gentle start, quick fade
		const float Local = (T - FadeOutNorm) / (1.0f - FadeOutNorm);
		return FMath::Pow(1.0f - Local, 3.0f);
	}
	return 1.0f;
}

float STheatreToast::GetYOffset() const
{
	const float T          = FadeSequence.GetLerp();
	const float FadeInNorm = FadeInDuration / TotalDuration;
	if (T >= FadeInNorm)
		return 0.f;

	const float Local  = T / FadeInNorm;
	const float EasedT = 1.0f - FMath::Pow(1.0f - Local, 3.0f);
	return 16.f * (1.0f - EasedT); // starts 16px below, floats up to final position
}

void STheatreToast::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (FadeSequence.IsPlaying())
		bSequenceStarted = true;

	if (!bExpired && bSequenceStarted && !FadeSequence.IsPlaying())
	{
		bExpired = true;
		ActiveToast.Reset();
		if (ToastContainer.IsValid())
			ToastContainer->RemoveSlot(AsShared());
	}
}

int32 STheatreToast::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	FWidgetStyle FadedStyle = InWidgetStyle;
	FadedStyle.BlendColorAndOpacityTint(FLinearColor(1.f, 1.f, 1.f, GetOpacity()));

	const FGeometry OffsetGeometry = AllottedGeometry.MakeChild(
		AllottedGeometry.GetLocalSize(),
		FSlateLayoutTransform(1.f, FVector2D(0.f, GetYOffset()))
	);

	return SCompoundWidget::OnPaint(Args, OffsetGeometry, MyCullingRect, OutDrawElements, LayerId, FadedStyle, bParentEnabled);
}