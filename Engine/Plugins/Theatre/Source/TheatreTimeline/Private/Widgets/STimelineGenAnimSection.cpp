// Copyright Mihira Visual Labs Pvt Ltd
// doc 55 (Phase F) PF2/5.2 - the GenAnimTake timeline bar.

#include "Widgets/STimelineGenAnimSection.h"

#include "Blocking/TheatreGenAnimBaker.h"
#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "Rendering/DrawElements.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	constexpr float SectionLabelPadding = 6.f;

	/** doc 55 5.2 paint table - fill/border/label per ETheatreGenAnimTakeState. Baking overrides the
	 *  table's own fill (progress overlay, painted separately) but keeps its border/label rules. */
	FLinearColor StateFillColour(ETheatreGenAnimTakeState State, bool bSelected)
	{
		const FLinearColor Violet = FColor::FromHex("#8B5CF6");
		switch (State)
		{
		case ETheatreGenAnimTakeState::Fresh:
		case ETheatreGenAnimTakeState::SolverDrift:
			return bSelected ? Violet : FLinearColor(Violet.R, Violet.G, Violet.B, 0.55f);
		case ETheatreGenAnimTakeState::Unreferenced:
			return FColor::FromHex("#4A4D60");
		default:
			// Stale / NeverBaked / MissingCache / Orphaned / Shadowed / Unknown all paint via the
			// hatching pass in OnPaint rather than a flat fill (doc 55 5.2's own hatch bands).
			return FLinearColor(Violet.R, Violet.G, Violet.B, 0.f);
		}
	}

	FLinearColor StateBorderColour(ETheatreGenAnimTakeState State, bool bSelected)
	{
		if (bSelected)
		{
			return FLinearColor::White;
		}
		switch (State)
		{
		case ETheatreGenAnimTakeState::MissingCache:
		case ETheatreGenAnimTakeState::Orphaned:
		case ETheatreGenAnimTakeState::Shadowed:
		case ETheatreGenAnimTakeState::Unknown:
			return FLinearColor::Red;
		case ETheatreGenAnimTakeState::Unreferenced:
			return FColor::FromHex("#4A4D60");
		default:
			return FLinearColor(FColor::FromHex("#8B5CF6")).CopyWithNewOpacity(0.9f);
		}
	}

	FString StateBadgeText(ETheatreGenAnimTakeState State)
	{
		switch (State)
		{
		case ETheatreGenAnimTakeState::NeverBaked: return TEXT("NOT BAKED");
		case ETheatreGenAnimTakeState::MissingCache: return TEXT("CACHE MISSING");
		case ETheatreGenAnimTakeState::Stale: return TEXT("STALE");
		case ETheatreGenAnimTakeState::SolverDrift: return TEXT("SOLVER CHANGED");
		case ETheatreGenAnimTakeState::Orphaned: return TEXT("ORPHANED");
		case ETheatreGenAnimTakeState::Shadowed: return TEXT("SHADOWED");
		case ETheatreGenAnimTakeState::Unreferenced: return TEXT("UNREFERENCED");
		case ETheatreGenAnimTakeState::Unknown: return TEXT("UNKNOWN STATE");
		default: return FString();
		}
	}

	/** Hatch bands per doc 55 5.2: STALE/NeverBaked/MissingCache get diagonal hatching (STALE at full
	 *  alpha, NeverBaked at half alpha per its own row); Fresh/SolverDrift/Unreferenced never hatch. */
	bool StateWantsHatch(ETheatreGenAnimTakeState State)
	{
		switch (State)
		{
		case ETheatreGenAnimTakeState::Stale:
		case ETheatreGenAnimTakeState::NeverBaked:
		case ETheatreGenAnimTakeState::MissingCache:
			return true;
		default:
			return false;
		}
	}
}

void STimelineGenAnimSection::Construct(const FArguments& Args, UTheatreGenAnimTake* InTake)
{
	WeakTake = InTake;
	Section = InTake ? FStructView(FTheatreGenAnimSection::StaticStruct(), reinterpret_cast<uint8*>(&InTake->GetBarSectionMutable()))
		: FStructView();

	Clipping = EWidgetClipping::ClipToBounds;

	const FSlateColor LabelColour(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));

	ChildSlot
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		.Padding(SectionLabelPadding, 0.f)
		[
			SNew(STextBlock)
			.Text_Lambda([this]()
			{
				UTheatreGenAnimTake* Take = WeakTake.Get();
				return FText::FromString(Take ? Take->GetBarSection().Name.ToString() : TEXT("Invalid GenAnimTake"));
			})
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.ColorAndOpacity(LabelColour)
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		]
	];
}

FFrameNumber STimelineGenAnimSection::GetStartFrame() const
{
	// Reads the struct directly (doc 55 5.2) rather than SectionLength*fps (STimelineSection.cpp:80-84
	// floors that, which is wrong for a bar whose length is solved/recorded exactly).
	// Section points INTO the take: only dereferenced while the take is alive (doc 55 5.2: invalid weak take -> 0).
	return HasLiveSection() ? Section.Get<FTheatreGenAnimSection>().StartFrame : FFrameNumber();
}

FFrameNumber STimelineGenAnimSection::GetEndFrame() const
{
	return HasLiveSection() ? Section.Get<FTheatreGenAnimSection>().EndFrame : FFrameNumber();
}

void STimelineGenAnimSection::SetStartFrame(FFrameNumber StartFrame) const
{
	// A GenAnim bar's range is always derived (a recorded bake or the PF17 prediction) - never
	// authored by dragging it. STrackAreaWidget's own drag path is already commented out
	// (STrackAreaWidget.cpp:71-100); this override makes the refusal explicit for this bar type too,
	// regardless of what that code does or stops doing.
}

FReply STimelineGenAnimSection::OnPreviewMouseButtonDown(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	// A dead take's view must never enter the timeline's selection (it would dangle there).
	if (InMouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton) && TSS && HasLiveSection())
	{
		TSS->OnSectionSelected(Section);
	}
	return STrackAreaWidget::OnPreviewMouseButtonDown(InMyGeometry, InMouseEvent);
}

bool STimelineGenAnimSection::IsSelected() const
{
	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	return TSS && HasLiveSection() && TSS->GetSelectedSections().Contains(Section);
}

bool STimelineGenAnimSection::IsBakingThisTake() const
{
	UTheatreGenAnimTake* Take = WeakTake.Get();
	UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	return Take && Baker && Baker->IsBaking() && Baker->GetActiveTakePath() == Take->GetTakePath();
}

int32 STimelineGenAnimSection::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	UTheatreGenAnimTake* Take = WeakTake.Get();
	const ETheatreGenAnimTakeState State = Take ? Take->GetGenAnimState() : ETheatreGenAnimTakeState::Unknown;
	const bool bSelected = IsSelected();
	const bool bBaking = IsBakingThisTake();
	const FVector2D LocalSize = AllottedGeometry.GetLocalSize();

	// PF2b: read fresh from the baker every paint, never cached on the projection or this widget --
	// a missed OnBakeProgress delegate can never leave a stale percentage on screen this way.
	UTheatreGenAnimBaker* Baker = bBaking && GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
	const float BakeFraction = FMath::Clamp(Baker ? Baker->GetActiveFraction() : 0.f, 0.f, 1.f);

	// ---- Base fill (doc 55 5.2's table). Baking paints its own progress fill below instead.
	if (!bBaking)
	{
		const FLinearColor Fill = StateFillColour(State, bSelected);
		if (Fill.A > 0.f)
		{
			FSlateDrawElement::MakeBox(
				OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(),
				FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"),
				ESlateDrawEffect::None, Fill);
		}
	}

	// ---- Hatching for STALE / NeverBaked / MissingCache (doc 55 5.2), diagonal lines clipped to the
	// bar - no new brush asset needed (FSlateDrawElement::MakeLines per the doc's own instruction).
	if (!bBaking && StateWantsHatch(State))
	{
		const float Alpha = (State == ETheatreGenAnimTakeState::NeverBaked) ? 0.5f : 1.f;
		const FLinearColor HatchA(0.545f, 0.361f, 0.965f, 0.35f * Alpha); // rgba(139,92,246,.35)
		constexpr float BandSpacing = 6.f;
		const float Diagonal = LocalSize.X + LocalSize.Y;
		for (float Offset = -LocalSize.Y; Offset < Diagonal; Offset += BandSpacing)
		{
			TArray<FVector2D> LinePoints;
			LinePoints.Add(FVector2D(Offset, 0.f));
			LinePoints.Add(FVector2D(Offset + LocalSize.Y, LocalSize.Y));
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), LinePoints,
				ESlateDrawEffect::None, HatchA, true, 1.f);
		}
	}

	// ---- BAKING progress fill, read from the baker AT PAINT TIME (PF2b) - never cached on the
	// projection, so a missed OnBakeProgress delegate can never leave a stale percentage on screen.
	if (bBaking)
	{
		const FLinearColor Violet = FColor::FromHex("#8B5CF6");
		FSlateDrawElement::MakeBox(
			OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2D(LocalSize.X * BakeFraction, LocalSize.Y), FSlateLayoutTransform()),
			FTheatreAppStyle::Get().GetBrush("Theatre.Section.Background"),
			ESlateDrawEffect::None, Violet);
	}

	// ---- Rim / border - white when selected, else per-state (doc 55 5.2). Dashed rendering for a
	// predicted NeverBaked range is left to the border colour/label distinguishing it (no dashed-line
	// Slate primitive is used here, to avoid inventing a rim brush variant this doc does not name).
	const FLinearColor Border = StateBorderColour(State, bSelected);
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId + 2,
		AllottedGeometry.ToPaintGeometry(),
		FTheatreAppStyle::Get().GetBrush(bSelected ? "Theatre.Timeline.Section.RimSelected" : "Theatre.Timeline.Section.Rim"),
		ESlateDrawEffect::None, Border);

	int32 ResultLayer = LayerId + 3;

	// ---- State badge (top-right corner text) + BAKING n% (doc 55 5.2's own label rules).
	FString BadgeText = bBaking
		? FString::Printf(TEXT("BAKING %d%%"), FMath::RoundToInt(BakeFraction * 100.f))
		: StateBadgeText(State);
	if (!bBaking && Take && Take->IsSolverDriftFromBakeCode())
	{
		BadgeText = TEXT("BAKE CODE CHANGED"); // a SolverDrift caused by the bake code (TheatreGenAnim::CompareSolverFingerprints), not a setting
	}
	if (!bBaking && Take && Take->GetBarSection().bRangeIsPredicted && State == ETheatreGenAnimTakeState::NeverBaked)
	{
		BadgeText += TEXT(" · predicted");
	}
	if (!BadgeText.IsEmpty())
	{
		const FSlateFontInfo BadgeFont = FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body");
		const FLinearColor BadgeColour = bBaking ? FLinearColor::White : Border;
		FSlateDrawElement::MakeText(
			OutDrawElements, ResultLayer,
			AllottedGeometry.ToOffsetPaintGeometry(FVector2D(SectionLabelPadding, 2.f)),
			BadgeText, BadgeFont, ESlateDrawEffect::None, BadgeColour);
		++ResultLayer;
	}

	ResultLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, ResultLayer, InWidgetStyle, bParentEnabled);
	return ResultLayer;
}
