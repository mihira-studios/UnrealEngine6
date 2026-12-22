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

// Whether some host has taken the container and put it on screen. Set by GetOrCreateContainer (the
// shell route) and by the Level Editor fallback, so neither runs on top of the other.
static bool                      bHostMounted = false;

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

TSharedRef<SWidget> STheatreToast::GetOrCreateContainer()
{
	if (!ToastContainer.IsValid())
	{
		// Nothing in a toast is clickable, and the container spans the full width of whatever hosts
		// it, so it must never intercept a mouse event meant for viewport navigation.
		ToastContainer = SNew(SVerticalBox).Visibility(EVisibility::HitTestInvisible);
	}

	// The caller mounts what it is handed, so the Level Editor fallback must not also run.
	bHostMounted = true;
	return ToastContainer.ToSharedRef();
}

bool STheatreToast::EnsureHostMounted()
{
	if (bHostMounted)
		return true;

	// In Theatre.exe the host is mounted by FTheatreEditorModule::MountToastOverlay, onto the chip
	// dock's overlay bus. If that has not run there is nothing to improvise onto - the Level Editor
	// path below would force-load a module the shell never uses and still find no viewport, since the
	// shell never creates an SLevelEditor.
	if (GetTheatreViewportService())
		return false;

	// Stock editor: the plugin is loaded inside the normal UE editor, so the Level Editor viewport is
	// the host, and it owns the placement the shell's wrapper owns on the other route.
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	TSharedPtr<SLevelViewport> Viewport = LevelEditorModule.GetFirstActiveLevelViewport();
	if (!Viewport.IsValid())
		return false;

	Viewport->AddOverlayWidget(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[ SNew(SSpacer) ]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		.Padding(0.f, 0.f, 0.f, 80.f)
		[
			GetOrCreateContainer()
		]
	);
	return true;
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

	if (!EnsureHostMounted())
		return;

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

void STheatreToast::Shutdown()
{
	ToastContainer.Reset();
	ActiveToast.Reset();
	bHostMounted = false;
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