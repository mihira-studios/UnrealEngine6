// Copyright Mihira Visual Labs Pvt Ltd
// The Route take's main-timeline bar: parity with STimelineGenAnimSection (doc 55 PF2/5.2).

#include "Widgets/STimelineRouteSection.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Rendering/DrawElements.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreRouteTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	constexpr float RouteSectionLabelPadding = 6.f;
	/** The placeholder's dashed rim: dash and gap lengths in slate units. */
	constexpr float RouteDashLength = 6.f;
	constexpr float RouteGapLength = 4.f;

	/** FTheatreRouteSection::GetSectionColour - the Route amber. */
	FLinearColor RouteAmber()
	{
		return FColor::FromHex("#F59E0B");
	}

	/** STimelineGenAnimSection's paint table, mapped onto the Route states: healthy (FRESH, SOLVER_DRIFT) = a flat fill; the
	 *  "needs a bake" states hatch; UNREFERENCED = grey; everything else no fill. */
	FLinearColor RouteFillColour(ETheatreRouteTakeState State, bool bSelected)
	{
		const FLinearColor Amber = RouteAmber();
		switch (State)
		{
		case ETheatreRouteTakeState::Fresh:
		case ETheatreRouteTakeState::SolverDrift:
			return bSelected ? Amber : FLinearColor(Amber.R, Amber.G, Amber.B, 0.55f);
		case ETheatreRouteTakeState::Unreferenced:
			return FColor::FromHex("#4A4D60");
		default:
			return FLinearColor(Amber.R, Amber.G, Amber.B, 0.f);
		}
	}

	FLinearColor RouteBorderColour(const UTheatreRouteTake* Take, ETheatreRouteTakeState State, bool bSelected)
	{
		if (bSelected)
		{
			return FLinearColor::White;
		}
		if (State == ETheatreRouteTakeState::Unreferenced)
		{
			return FColor::FromHex("#4A4D60");
		}
		// Red for what cannot bake or play as it is: the hard states, a rule-broken (INVALID) take, a missing artifact, unknown.
		if ((Take && Take->IsHardState()) || State == ETheatreRouteTakeState::Invalid || State == ETheatreRouteTakeState::MissingArtifact
			|| State == ETheatreRouteTakeState::Unknown)
		{
			return FLinearColor::Red;
		}
		return RouteAmber().CopyWithNewOpacity(0.9f);
	}

	bool RouteWantsHatch(ETheatreRouteTakeState State)
	{
		switch (State)
		{
		case ETheatreRouteTakeState::Stale:
		case ETheatreRouteTakeState::NeverBaked:
		case ETheatreRouteTakeState::MissingArtifact:
		case ETheatreRouteTakeState::Unverified:
			return true;
		default:
			return false;
		}
	}

	/** One straight dashed edge from A to B (local space). */
	void MakeDashedEdge(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry, const FVector2D& A, const FVector2D& B,
		const FLinearColor& Colour)
	{
		const FVector2D Delta = B - A;
		const double Length = Delta.Size();
		if (Length <= 0.0)
		{
			return;
		}
		const FVector2D Dir = Delta / Length;
		for (double T = 0.0; T < Length; T += RouteDashLength + RouteGapLength)
		{
			TArray<FVector2D> Points;
			Points.Add(A + Dir * T);
			Points.Add(A + Dir * FMath::Min(T + RouteDashLength, Length));
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId, Geometry.ToPaintGeometry(), Points, ESlateDrawEffect::None, Colour, true, 1.f);
		}
	}

	FString RouteTakeLabel(const UTheatreRouteTake* Take)
	{
		if (!Take)
		{
			return TEXT("Invalid Route take");
		}
		if (!Take->GetDisplayName().IsEmpty())
		{
			return Take->GetDisplayName();
		}
		FString Leaf;
		return Take->GetTakePath().Split(TEXT("/"), nullptr, &Leaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ? Leaf : Take->GetTakePath();
	}
}

void STimelineRouteSection::Construct(const FArguments& Args, UTheatreRouteTake* InTake)
{
	WeakTake = InTake;
	Section = InTake ? FStructView(FTheatreRouteSection::StaticStruct(), reinterpret_cast<uint8*>(&InTake->GetBarSectionMutable()))
		: FStructView();

	Clipping = EWidgetClipping::ClipToBounds;

	const FSlateColor LabelColour(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));

	ChildSlot
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		.Padding(RouteSectionLabelPadding, 0.f)
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				return FText::FromString(RouteTakeLabel(WeakTake.Get()));
			})
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(LabelColour)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		]
	];
}

bool STimelineRouteSection::IsRecorded() const
{
	const UTheatreRouteTake* Take = WeakTake.Get();
	return Take && Take->HasBakeRange();
}

FFrameNumber STimelineRouteSection::GetStartFrame() const
{
	const UTheatreRouteTake* Take = WeakTake.Get();
	if (!Take || !HasLiveSection())
	{
		return FFrameNumber();
	}
	// Recorded: the bake record's first STORED frame (a Route cache stores the pre-shot frames too). Placeholder: the shot's start.
	return IsRecorded() ? Section.Get<FTheatreRouteSection>().StartFrame : FFrameNumber(FMath::RoundToInt32(Take->GetTakeShotStartFrame()));
}

FFrameNumber STimelineRouteSection::GetEndFrame() const
{
	const UTheatreRouteTake* Take = WeakTake.Get();
	if (!Take || !HasLiveSection())
	{
		return FFrameNumber();
	}
	if (IsRecorded())
	{
		return Section.Get<FTheatreRouteSection>().EndFrame;
	}
	// The placeholder spans the shot: its length in the take's own fps (GenAnim's fallback is one second; a Route take with no
	// record has no prediction to draw, and the shot is the span its bake will cover at least).
	const double Fps = Take->GetTakeFps() > 0.0 ? Take->GetTakeFps() : 24.0;
	const UTheatreShots* Shot = Take->GetParentShot();
	const int32 ShotFrames = Shot && Shot->ShotDuration > 0.f ? FMath::RoundToInt32(Shot->ShotDuration * Fps) : FMath::RoundToInt32(Fps);
	return FFrameNumber(FMath::RoundToInt32(Take->GetTakeShotStartFrame()) + FMath::Max(1, ShotFrames) - 1);
}

void STimelineRouteSection::SetStartFrame(FFrameNumber StartFrame) const
{
	// Derived range (the bake record, or the shot) - never authored by dragging. Explicit no-op, as STimelineGenAnimSection.
}

FReply STimelineRouteSection::OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	// A dead take's view must never enter the timeline's selection (it would dangle there).
	if (InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton) && TSS && HasLiveSection())
	{
		TSS->OnSectionSelected(Section);
	}
	return STrackAreaWidget::OnPreviewMouseButtonDown(InMyGeometry, InMouseEvent);
}

bool STimelineRouteSection::IsSelected() const
{
	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	return TSS && HasLiveSection() && TSS->GetSelectedSections().Contains(Section);
}

bool STimelineRouteSection::IsBakingThisTake() const
{
	const UTheatreRouteTake* Take = WeakTake.Get();
	UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	return Take && Baker && Baker->IsBaking() && Baker->GetActiveTakePath() == Take->GetTakePath();
}

int32 STimelineRouteSection::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const UTheatreRouteTake* Take = WeakTake.Get();
	const ETheatreRouteTakeState State = Take ? Take->GetRouteState() : ETheatreRouteTakeState::Unknown;
	const bool bSelected = IsSelected();
	const bool bBaking = IsBakingThisTake();
	const bool bRecorded = IsRecorded();
	const FVector2D LocalSize = AllottedGeometry.GetLocalSize();

	// Read fresh from the baker every paint (as the GenAnim bar, PF2b): never cached here or on the projection.
	UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	const float BakeFraction = FMath::Clamp(bBaking && Baker ? Baker->GetActiveFraction() : 0.f, 0.f, 1.f);
	const bool bKeptPreview = !bBaking && Take && Baker && Baker->HasRoutePreview(Take->GetTakePath());

	// ---- Base fill: only a RECORDED range is filled (the placeholder is an outline).
	if (!bBaking && bRecorded)
	{
		const FLinearColor Fill = RouteFillColour(State, bSelected);
		if (Fill.A > 0.f)
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(),
				FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"),
				ESlateDrawEffect::None, Fill);
		}
	}

	// ---- Hatching for the "needs a bake" states over a recorded range (NEVER_BAKED at half alpha), the GenAnim bar's bands.
	if (!bBaking && bRecorded && RouteWantsHatch(State))
	{
		const float Alpha = (State == ETheatreRouteTakeState::NeverBaked) ? 0.5f : 1.f;
		const FLinearColor Amber = RouteAmber();
		const FLinearColor Hatch(Amber.R, Amber.G, Amber.B, 0.35f * Alpha);
		constexpr float BandSpacing = 6.f;
		const float Diagonal = LocalSize.X + LocalSize.Y;
		for (float Offset = -LocalSize.Y; Offset < Diagonal; Offset += BandSpacing)
		{
			TArray<FVector2D> LinePoints;
			LinePoints.Add(FVector2D(Offset, 0.f));
			LinePoints.Add(FVector2D(Offset + LocalSize.Y, LocalSize.Y));
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), LinePoints,
				ESlateDrawEffect::None, Hatch, true, 1.f);
		}
	}

	// ---- Progress fill while the baker runs this take (a bake, or a simulate-only Play).
	if (bBaking)
	{
		FSlateDrawElement::MakeBox(
			OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2D(LocalSize.X * BakeFraction, LocalSize.Y), FSlateLayoutTransform()),
			FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"),
			ESlateDrawEffect::None, RouteAmber());
	}

	// ---- Rim: solid over a recorded range (the GenAnim bar's rim brushes); DASHED for the never-recorded placeholder.
	const FLinearColor Border = RouteBorderColour(Take, State, bSelected);
	if (bRecorded)
	{
		FSlateDrawElement::MakeBox(
			OutDrawElements, LayerId + 2,
			AllottedGeometry.ToPaintGeometry(),
			FTheatreAppStyle::Get().GetBrush(bSelected ? "Theatre.Timeline.Section.RimSelected" : "Theatre.Timeline.Section.Rim"),
			ESlateDrawEffect::None, Border);
	}
	else
	{
		const FVector2D TL(0.5f, 0.5f);
		const FVector2D TR(LocalSize.X - 0.5f, 0.5f);
		const FVector2D BR(LocalSize.X - 0.5f, LocalSize.Y - 0.5f);
		const FVector2D BL(0.5f, LocalSize.Y - 0.5f);
		MakeDashedEdge(OutDrawElements, LayerId + 2, AllottedGeometry, TL, TR, Border);
		MakeDashedEdge(OutDrawElements, LayerId + 2, AllottedGeometry, TR, BR, Border);
		MakeDashedEdge(OutDrawElements, LayerId + 2, AllottedGeometry, BR, BL, Border);
		MakeDashedEdge(OutDrawElements, LayerId + 2, AllottedGeometry, BL, TL, Border);
	}

	int32 ResultLayer = LayerId + 3;

	// ---- Badge (top-left, as the GenAnim bar).
	FString BadgeText;
	if (bBaking)
	{
		BadgeText = FString::Printf(TEXT("%s %d%%"), Baker && Baker->IsSimulatingPreview() ? TEXT("SIMULATING") : TEXT("BAKING"), FMath::RoundToInt(BakeFraction * 100.f));
	}
	else if (bKeptPreview)
	{
		BadgeText = TEXT("Simulated, not recorded");
	}
	else if (Take)
	{
		BadgeText = Take->GetBadgeText();
	}
	if (!BadgeText.IsEmpty())
	{
		const FSlateFontInfo BadgeFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body");
		const FLinearColor BadgeColour = bBaking ? FLinearColor::White : Border;
		FSlateDrawElement::MakeText(
			OutDrawElements, ResultLayer,
			AllottedGeometry.ToOffsetPaintGeometry(FVector2D(RouteSectionLabelPadding, 2.f)),
			BadgeText, BadgeFont, ESlateDrawEffect::None, BadgeColour);
		++ResultLayer;
	}

	ResultLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, ResultLayer, InWidgetStyle, bParentEnabled);
	return ResultLayer;
}
