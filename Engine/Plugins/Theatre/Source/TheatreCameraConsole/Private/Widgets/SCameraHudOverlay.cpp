// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/SCameraHudOverlay.h"

#include "FTheatreAppStyle.h"
#include "ITheatreViewportService.h"
#include "TheatreStatics.h"
#include "Widgets/STheatreHudBindingRow.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	FText ParamDisplayName(ELogicalParam Param)
	{
		switch (Param)
		{
		case ELogicalParam::Pan: return NSLOCTEXT("SCameraHudOverlay", "Pan", "Pan");
		case ELogicalParam::Tilt: return NSLOCTEXT("SCameraHudOverlay", "Tilt", "Tilt");
		case ELogicalParam::Dolly: return NSLOCTEXT("SCameraHudOverlay", "Dolly", "Dolly");
		case ELogicalParam::Truck: return NSLOCTEXT("SCameraHudOverlay", "Truck", "Truck");
		case ELogicalParam::Pedestal: return NSLOCTEXT("SCameraHudOverlay", "Pedestal", "Pedestal");
		case ELogicalParam::Roll: return NSLOCTEXT("SCameraHudOverlay", "Roll", "Roll");
		case ELogicalParam::Focus: return NSLOCTEXT("SCameraHudOverlay", "Focus", "Focus");
		case ELogicalParam::Focal: return NSLOCTEXT("SCameraHudOverlay", "Focal", "Focal");
		case ELogicalParam::SensorShiftH: return NSLOCTEXT("SCameraHudOverlay", "SensorH", "Sensor H");
		case ELogicalParam::SensorShiftV: return NSLOCTEXT("SCameraHudOverlay", "SensorV", "Sensor V");
		default: return FText::GetEmpty();
		}
	}

	// Fixed screen-position order (Doc 17 §3): the operator's eye learns a stable layout instead
	// of re-scanning a re-ordered list on every rebind.
	struct FChannelRowSpec { EPhysicalChannel Channel; const TCHAR* Glyph; };
	const FChannelRowSpec& GetRowSpec(int32 Index)
	{
		static const FChannelRowSpec Specs[6] = {
			{ EPhysicalChannel::LS_Y, TEXT("LS ▲▼") },
			{ EPhysicalChannel::LS_X, TEXT("LS ◄►") },
			{ EPhysicalChannel::RS_Y, TEXT("RS ▲▼") },
			{ EPhysicalChannel::RS_X, TEXT("RS ◄►") },
			{ EPhysicalChannel::LT, TEXT("LT") },
			{ EPhysicalChannel::RT, TEXT("RT") },
		};
		return Specs[Index];
	}
}

void SCameraHudOverlay::Construct(const FArguments& InArgs)
{
	GuideLayer = SNew(SCameraGuideLayer)
		.GridMode_Lambda([this]() { return GuideGridMode; })
		.bSafeAreas_Lambda([this]() { return bGuideSafeAreas; })
		.bAspectMattes_Lambda([this]() { return bGuideAspectMattes; })
		.AspectMatteRatio_Lambda([this]() { return GuideAspectRatio; })
		// Same live query the readout's own BottomClearance Padding below uses, minus that Padding's
		// +24.f UI-chrome margin (irrelevant to the letterbox fit) -- reused, not reimplemented, so
		// this can't drift out of sync with what SCameraHudOverlay itself already clears.
		.BottomReserve_Lambda([]() -> float
		{
			if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
			{
				return ViewportService->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom);
			}
			return 0.f;
		});

	TSharedRef<SVerticalBox> Readout = SNew(SVerticalBox);

	for (int32 Index = 0; Index < 6; ++Index)
	{
		const FChannelRowSpec& Spec = GetRowSpec(Index);
		const EPhysicalChannel Channel = Spec.Channel;
		Readout->AddSlot()
		.AutoHeight()
		.Padding(0.f, 1.f)
		[
			SNew(STheatreHudBindingRow)
			.GlyphText(FText::FromString(Spec.Glyph))
			.AssignedLabel_Lambda([this, Channel]() { return GetChannelAssignedLabel(Channel); })
			.bHeld(false) // a channel's occupant is, by construction, never a Held param (Doc 14 §4.5)
		];
	}

	Readout->AddSlot()
	.AutoHeight()
	.Padding(0.f, 4.f, 0.f, 0.f)
	[
		SNew(STextBlock)
		.Text_Lambda([this]() { return GetHeldStripText(); })
		.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
		.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
	];

	Readout->AddSlot()
	.AutoHeight()
	.Padding(0.f, 4.f, 0.f, 0.f)
	[
		SNew(STextBlock)
		.Text_Lambda([this]() { return GetTrackingLineText(); })
		.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
		.ColorAndOpacity_Lambda([this]() { return GetTrackingLineColor(); })
	];

	ChildSlot
	[
		SNew(SOverlay)
		// Item 2 (hard requirement): the whole atlas (guide layers + binding readout) must never
		// render in Set Design, and must vanish/reappear immediately on a live mode switch while
		// mounted -- not just at next (re)mount. UTheatreStatics::IsShotDesignMode() is a plain
		// queryable mirror with no change-notification delegate (see TheatreStatics.h), so this is
		// bound as a TAttribute re-evaluated every layout pass -- the same live-query idiom this
		// widget's own BottomClearance Padding attribute below already uses -- rather than snapshotted
		// once in Construct()/SetState(). Deliberately does NOT touch where/how the atlas is mounted
		// (AddViewportOverlay/RemoveViewportOverlay in FCameraLiveOperationContext::OnActivated/
		// OnDeactivated stay keyed to camera selection, unchanged); this only gates the widget's own
		// render visibility once mounted.
		.Visibility(TAttribute<EVisibility>::CreateLambda([]()
		{
			return UTheatreStatics::IsShotDesignMode() ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible;
		}))
		+ SOverlay::Slot()
		[
			GuideLayer.ToSharedRef()
		]
		+ SOverlay::Slot()
		.VAlign(VAlign_Bottom)
		.HAlign(HAlign_Right)
		// Fix 6 (task-prompt): Doc 17 anchored this at a STATIC (24,0,0,24) margin, never checked
		// against the Timeline dock's own footprint. Confirmed mechanism: the Timeline panel is a
		// bDisplaceViewport=false float (TheatreEditor.cpp's MakeTimelineDockDesc), so it does NOT
		// shrink the 3D viewport -- it draws OVER it. This readout is mounted INSIDE the viewport's own
		// nested overlay (STheatreViewport::AddOverlayWidget -> SEditorViewport's ViewportOverlay),
		// which is composited as the FIRST (bottom-most) slot in the chip dock's interior overlay
		// (STheatreChipDock::BuildInterior), strictly BELOW every dock-panel float including the
		// Timeline drawer -- so no Z-order value passed to AddViewportOverlay can ever raise this
		// above the drawer; that ordering is fixed by the widget tree, not by ZOrder. The fix instead
		// recomputes the bottom clearance every layout pass via GetDockEdgeChromeExtent(Bottom), the
		// exact API ITheatreViewportService.h documents for this shape of problem ("the camera PIP has
		// to clear the Asset Library in Set Design and the Timeline in Shot Design ... without caring
		// which panel is registered") -- queried live rather than cached, per that header's own advice.
		//
		// Re-anchored right (was left) per follow-up feedback: the readout should be pinned to the
		// Camera Console panel's own geometry rather than a raw screen corner, so it never has to know
		// or care where the console currently sits -- it just clears whatever the Right edge's chrome
		// extent reports (the console panel when open, its collapsed chip when not, 0 if closed
		// entirely), the same edge-agnostic idiom the Bottom clearance already uses. The gap itself uses
		// GetDockChromeGap() rather than a second hardcoded literal, per that accessor's own documented
		// purpose (spacing chrome identically to the dock instead of mirroring a private constant).
		.Padding(TAttribute<FMargin>::CreateLambda([]() -> FMargin
		{
			float BottomClearance = 24.f;
			float RightClearance = 24.f;
			if (ITheatreViewportService* ViewportService = GetTheatreViewportService())
			{
				BottomClearance += ViewportService->GetDockEdgeChromeExtent(ETheatreDockEdge::Bottom);
				RightClearance += ViewportService->GetDockEdgeChromeExtent(ETheatreDockEdge::Right)
					+ ViewportService->GetDockChromeGap();
			}
			return FMargin(0.f, 0.f, RightClearance, BottomClearance);
		}))
		[
			SNew(SBox)
			.WidthOverride(200.f)
			.Visibility(EVisibility::SelfHitTestInvisible)
			[
				SAssignNew(ReadoutBorder, SBorder)
				.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Panels.Background"))
				.BorderBackgroundColor(FLinearColor(1.f, 1.f, 1.f, 1.f))
				.Padding(FMargin(10.f, 8.f))
				.Visibility(EVisibility::SelfHitTestInvisible)
				[
					Readout
				]
			]
		]
	];

	SetCanTick(true);
}

void SCameraHudOverlay::SetState(TSharedPtr<FCameraConsoleState> InState)
{
	State = InState;
	LastBindingsChangeTime = 0.0;
	CurrentOpacity = 0.7f;
}

void SCameraHudOverlay::SetGuideGridMode(ECameraGuideGridMode Mode)
{
	GuideGridMode = Mode;
}

void SCameraHudOverlay::SetGuideSafeAreas(bool bEnabled)
{
	bGuideSafeAreas = bEnabled;
}

void SCameraHudOverlay::SetGuideAspectMattes(bool bEnabled, float AspectRatio)
{
	bGuideAspectMattes = bEnabled;
	GuideAspectRatio = AspectRatio;
}

void SCameraHudOverlay::NotifyBindingsChanged()
{
	LastBindingsChangeTime = 0.0; // resets on next Tick to InCurrentTime -- see Tick()
	CurrentOpacity = 0.7f;
}

void SCameraHudOverlay::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (LastBindingsChangeTime <= 0.0)
	{
		LastBindingsChangeTime = InCurrentTime;
	}

	const double IdleSeconds = InCurrentTime - LastBindingsChangeTime;
	constexpr double FadeStartSeconds = 3.0;
	constexpr double FadeDurationSeconds = 1.0;
	constexpr float BrightOpacity = 0.7f;
	constexpr float DimOpacity = 0.25f;

	if (IdleSeconds <= FadeStartSeconds)
	{
		CurrentOpacity = BrightOpacity;
	}
	else
	{
		const float Alpha = FMath::Clamp(static_cast<float>((IdleSeconds - FadeStartSeconds) / FadeDurationSeconds), 0.f, 1.f);
		CurrentOpacity = FMath::Lerp(BrightOpacity, DimOpacity, Alpha);
	}

	if (ReadoutBorder.IsValid())
	{
		ReadoutBorder->SetRenderOpacity(CurrentOpacity);
	}
}

FText SCameraHudOverlay::GetChannelAssignedLabel(EPhysicalChannel Channel) const
{
	if (!State.IsValid())
	{
		return FText::GetEmpty();
	}
	if (const ELogicalParam* Param = State->Assignment.Find(Channel))
	{
		return ParamDisplayName(*Param);
	}
	return FText::GetEmpty(); // vacant -- STheatreHudBindingRow renders its placeholder
}

FText SCameraHudOverlay::GetHeldStripText() const
{
	if (!State.IsValid() || State->HeldParams.Num() == 0)
	{
		return FText::GetEmpty();
	}

	TArray<FString> Names;
	for (ELogicalParam Param : State->HeldParams)
	{
		Names.Add(ParamDisplayName(Param).ToString());
	}
	Names.Sort();

	return FText::FromString(FString::Printf(TEXT("Held: %s"), *FString::Join(Names, TEXT(", "))));
}

FText SCameraHudOverlay::GetTrackingLineText() const
{
	if (State.IsValid() && State->bEnableLookAtTracking)
	{
		return FText::FromString(FString::Printf(TEXT("TRACKING → %s"), *State->TrackingTargetDescription));
	}
	return NSLOCTEXT("SCameraHudOverlay", "Manual", "MANUAL");
}

FSlateColor SCameraHudOverlay::GetTrackingLineColor() const
{
	const bool bTracking = State.IsValid() && State->bEnableLookAtTracking;
	return FSlateColor(FTheatreAppStyle::Get().GetColor(bTracking ? "Theatre.Colours.Accent" : "Theatre.Colours.TextSecondary"));
}
