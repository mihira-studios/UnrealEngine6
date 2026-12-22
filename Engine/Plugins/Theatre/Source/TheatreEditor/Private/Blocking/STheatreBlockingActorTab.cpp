// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingActorTab.h"

#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreRouteClearanceService.h"
#include "Blocking/TheatreRoutePropTray.h"
#include "Blocking/TheatreRouteTakeReader.h"
#include "TheatreBlockingCastLayout.h"
#include "TimelineObjects/TheatreRouteTake.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"

#include "Containers/Ticker.h"
#include "InputCoreTypes.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Input/DragAndDrop.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Editor.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "TheatreBlockingTieService.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "USDStageActor.h"

#define LOCTEXT_NAMESPACE "STheatreBlockingActorTab"

namespace
{
	constexpr float TabPillRadius = 11.f;
	constexpr float TabCardRadius = 6.f;
	/** A mark card: fixed width so a long route scrolls horizontally instead of squashing the cards. */
	constexpr float TabMarkCardWidth = 320.f;
	/** The refusal / proposal banner above the marks row never takes more than this; longer text scrolls inside the banner. */
	constexpr float TabMessagesMaxHeight = 72.f;

	FSlateColor TabColour(const TCHAR* Token)
	{
		return FSlateColor(FTheatreAppStyle::Get().GetColor(Token));
	}

	FSlateFontInfo TabFont(const TCHAR* Token)
	{
		return FTheatreAppStyle::Get().GetFontStyle(Token);
	}

	/** animlib.create_route_take for Prim through the tray's one write path, START where the character stands at shot start (the
	 *  atomic's default). A character that already has a take gets ANOTHER one in its slot; the service selects whatever take the
	 *  create returns (UTheatreRouteEditService::SubmitSteps) - it is never activated. Refused there while a bake / batch runs. */
	void TabSubmitCreateTake(const FString& Prim)
	{
		if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
		{
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("prim_path"), Prim);
			S->SubmitEdit(TEXT("animlib.create_route_take"), Kw,
				FText::Format(LOCTEXT("CreateTakeLabel", "Create Route take for {0}"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Prim))));
		}
	}

	/** Doc 91 "Leave by" lines (defined with the traversal helpers below). */
	TSharedPtr<SWidget> TabLeaveByLines(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark);
	/** The observed take's mark / the beat's Place decision, read live (defined with the "Arrive with" / takedown helpers below). */
	const FTheatreRouteMarkView* TabLiveMark(const FString& MarkName);
	TheatreBlockingPair::FPlaceDecision TabPlaceDecision(const FString& MarkName, const FString& BeatName);
	/** The card headline (tray round 2), read live; Warnings = the card's other amber sentences (built with the card). Defined with the
	 *  takedown helpers below. */
	TheatreBlockingPair::FHeadline TabHeadline(const FString& MarkName, const TArray<FString>& Warnings);
	/** The paired beat's short card lines, read live (defined with the takedown helpers below). */
	TArray<TheatreBlockingPair::FLine> TabPairCardLines(const FString& MarkName, const FString& BeatName);
	/** The mark's first paired beat (the takedown / attack), or null. */
	const FTheatreRouteBeatView* TabPairedBeat(const FTheatreRouteMarkView& Mark)
	{
		return Mark.Beats.FindByPredicate([](const FTheatreRouteBeatView& B) { return B.Kind == TEXT("paired"); });
	}

	// ---- clamped, elided labels (doc 95 "As built (tray layout + takedown setup)", defects L3 / L4) ----
	float TabMeasure(const FString& Text, const FSlateFontInfo& Font)
	{
		if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer())
		{
			return Text.Len() * 7.f; // no renderer (a commandlet): a coarse estimate, only ever used for eliding
		}
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return static_cast<float>(Measure->Measure(Text, Font).X);
	}

	/** Label elided to fit Budget px in Font; bOutElided says whether it was cut (the tooltip then carries the full label). */
	FText TabElide(const FText& Label, const FSlateFontInfo& Font, float Budget, bool& bOutElided)
	{
		const FString Full = Label.ToString();
		const FString Cut = TheatreBlockingCast::ElideToWidth(Full, Budget, [&Font](const FString& T) { return TabMeasure(T, Font); });
		bOutElided = Cut != Full;
		return bOutElided ? FText::FromString(Cut) : Label;
	}

	/** Tooltip + (when the label was cut) the full label, so nothing is lost by eliding. */
	FText TabTipWithFull(const FText& Tooltip, const FText& FullLabel, bool bElided)
	{
		if (!bElided)
		{
			return Tooltip;
		}
		return Tooltip.IsEmpty() ? FullLabel : FText::Format(LOCTEXT("TipWithFull", "{0}\n{1}"), FullLabel, Tooltip);
	}

	// ---- JSON kwargs ----
	TSharedPtr<FJsonValue> JNum(double V) { return MakeShared<FJsonValueNumber>(V); }
	TSharedPtr<FJsonValue> JStr(const FString& V) { return MakeShared<FJsonValueString>(V); }

	TSharedRef<FJsonObject> NewKw(const FString& MarkName)
	{
		const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
		if (!MarkName.IsEmpty())
		{
			Kw->SetStringField(TEXT("mark_name"), MarkName);
		}
		return Kw;
	}

	void SetClear(const TSharedRef<FJsonObject>& Kw, const TArray<FString>& Names)
	{
		if (Names.Num() == 0)
		{
			return;
		}
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FString& N : Names)
		{
			Values.Add(JStr(N));
		}
		Kw->SetArrayField(TEXT("clear"), Values);
	}

	bool ParseNumber(const FString& Text, double& Out)
	{
		const FString T = Text.TrimStartAndEnd();
		if (T.IsEmpty() || !T.IsNumeric())
		{
			return false;
		}
		Out = FCString::Atod(*T);
		return true;
	}

	/** Who V's take follows (doc 101: a prop's leader; doc 102: a camera's vehicle), its display name; empty = it does not follow. */
	FString TabFollowedName(const FTheatreRouteTakeView& V)
	{
		if (!V.bValid)
		{
			return FString();
		}
		if (V.Body == TEXT("prop") && V.Follows.Num() > 0)
		{
			const FTheatreRoutePropFollowView& F = V.Follows[0];
			return F.LeaderName.IsEmpty() ? FTheatreBlockingMode::GetPrimDisplayName(F.Leader) : F.LeaderName;
		}
		if (V.Body == TEXT("camera") && V.CameraFollow.bSet)
		{
			return V.CameraFollow.Vehicle.IsEmpty() ? FString(TEXT("its vehicle")) : FTheatreBlockingMode::GetPrimDisplayName(V.CameraFollow.Vehicle);
		}
		return FString();
	}

	/** The cast's props a take can follow (doc 101 leader / doc 102 vehicle): not OwnPrim, no characters, no cameras. Python refuses
	 *  anything that is not a prop. */
	TArray<FString> TabFollowCandidates(const FString& OwnPrim)
	{
		TArray<FString> Out;
		if (const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			for (const FString& Prim : Mode->GetCast())
			{
				if (Prim != OwnPrim && !Prim.Contains(TEXT("/chr/")) && !Prim.Contains(TEXT("/cameras/")))
				{
					Out.Add(Prim);
				}
			}
		}
		return Out;
	}

	/** "x y", "x,y" or "x,y,0": a HORIZONTAL UE direction (z is dropped to 0; Python normalises and never projects). */
	bool ParseFaceDirection(const FString& Text, FVector& Out)
	{
		FString Spaced = Text;
		Spaced.ReplaceInline(TEXT(","), TEXT(" "));
		TArray<FString> Parts;
		Spaced.ParseIntoArrayWS(Parts);
		double X = 0.0, Y = 0.0, Z = 0.0;
		if (Parts.Num() < 2 || Parts.Num() > 3 || !ParseNumber(Parts[0], X) || !ParseNumber(Parts[1], Y) || (Parts.Num() == 3 && !ParseNumber(Parts[2], Z)))
		{
			return false;
		}
		if (!FMath::IsNearlyZero(Z))
		{
			return false; // a face direction must be horizontal
		}
		Out = FVector(X, Y, 0.0);
		return !Out.IsNearlyZero();
	}

	FString FormatNumber(double V)
	{
		return FString::SanitizeFloat(V, 0);
	}

	FString BeatKey(const FString& Mark, const FString& Beat)
	{
		return Mark + TEXT("/") + Beat;
	}

	// ---- drag to reorder a beat within its mark ----
	class FRouteBeatDragOp : public FDragDropOperation
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FRouteBeatDragOp, FDragDropOperation)

		FString MarkName;
		FString BeatName;
		FString Label;

		static TSharedRef<FRouteBeatDragOp> New(const FString& InMark, const FString& InBeat, const FString& InLabel)
		{
			TSharedRef<FRouteBeatDragOp> Op = MakeShared<FRouteBeatDragOp>();
			Op->MarkName = InMark;
			Op->BeatName = InBeat;
			Op->Label = InLabel;
			Op->Construct();
			return Op;
		}

		virtual TSharedPtr<SWidget> GetDefaultDecorator() const override
		{
			return SNew(SBorder)
				.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
				.Padding(FMargin(8.f, 4.f))
				[
					SNew(STextBlock)
					.Text(FText::FromString(Label))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				];
		}
	};

	DECLARE_DELEGATE_ThreeParams(FOnBeatRowDropped, const FString& /*Dragged*/, const FString& /*Target*/, bool /*bAfter*/);

	/** One beat's row: a grip on the left starts a drag; the upper / lower half of a row is a drop-before / drop-after zone. */
	class SRouteBeatRow : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SRouteBeatRow) {}
			SLATE_ARGUMENT(FString, MarkName)
			SLATE_ARGUMENT(FString, BeatName)
			SLATE_ARGUMENT(FString, Label)
			SLATE_ARGUMENT(const FSlateBrush*, RowBrush)
			SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_EVENT(FOnBeatRowDropped, OnDropped)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			MarkName = InArgs._MarkName;
			BeatName = InArgs._BeatName;
			Label = InArgs._Label;
			OnDropped = InArgs._OnDropped;

			ChildSlot
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).HeightOverride(2.f)
					[
						SNew(SBorder)
						.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
						.BorderBackgroundColor_Lambda([this]() { return DropZone == 1 ? TabColour(TEXT("Theatre.Colours.Accent")).GetSpecifiedColor() : FLinearColor::Transparent; })
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBorder)
					.BorderImage(InArgs._RowBrush)
					.Padding(FMargin(4.f, 3.f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(FMargin(0.f, 2.f, 6.f, 0.f))
						[
							SAssignNew(GripBox, SBox)
							.WidthOverride(14.f)
							.ToolTipText(LOCTEXT("GripTip", "Drag to reorder this beat within the mark"))
							[
								SNew(STextBlock)
								.Text(FText::FromString(TEXT("::")))
								.Font(TabFont(TEXT("Theatre.Font.Label")))
								.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
							]
						]
						+ SHorizontalBox::Slot().FillWidth(1.f)
						[
							InArgs._Content.Widget
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SBox).HeightOverride(2.f)
					[
						SNew(SBorder)
						.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
						.BorderBackgroundColor_Lambda([this]() { return DropZone == 2 ? TabColour(TEXT("Theatre.Colours.Accent")).GetSpecifiedColor() : FLinearColor::Transparent; })
					]
				]
			];
		}

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && GripBox.IsValid()
				&& GripBox->GetCachedGeometry().IsUnderLocation(MouseEvent.GetScreenSpacePosition()))
			{
				return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
			}
			return FReply::Unhandled();
		}

		virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			return FReply::Handled().BeginDragDrop(FRouteBeatDragOp::New(MarkName, BeatName, Label));
		}

		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
		{
			const TSharedPtr<FRouteBeatDragOp> Op = DragDropEvent.GetOperationAs<FRouteBeatDragOp>();
			if (!Op.IsValid() || Op->MarkName != MarkName)
			{
				DropZone = 0;
				return FReply::Unhandled();
			}
			DropZone = IsLowerHalf(MyGeometry, DragDropEvent) ? 2 : 1;
			return FReply::Handled();
		}

		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override
		{
			DropZone = 0;
		}

		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
		{
			DropZone = 0;
			const TSharedPtr<FRouteBeatDragOp> Op = DragDropEvent.GetOperationAs<FRouteBeatDragOp>();
			if (!Op.IsValid() || Op->MarkName != MarkName)
			{
				return FReply::Unhandled();
			}
			OnDropped.ExecuteIfBound(Op->BeatName, BeatName, IsLowerHalf(MyGeometry, DragDropEvent));
			return FReply::Handled();
		}

	private:
		static bool IsLowerHalf(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
		{
			const FVector2D Local = MyGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition());
			return Local.Y > MyGeometry.GetLocalSize().Y * 0.5f;
		}

		FString MarkName;
		FString BeatName;
		FString Label;
		FOnBeatRowDropped OnDropped;
		TSharedPtr<SBox> GripBox;
		/** 0 = none, 1 = drop before this row, 2 = drop after it. */
		int32 DropZone = 0;
	};

	/**
	 * The graph-editor grid behind the marks row: the engine's SNodePanel::PaintBackgroundAsLines look (a dark fill, minor lines,
	 * a darker major line every GridRulePeriod cells) with the engine's own colours / period read from the app style. Plain lines,
	 * no texture. It scrolls with the row (ScrollX is the row's horizontal offset), like a graph panel panned sideways, and never
	 * takes input.
	 */
	class SRouteGridBackground : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SRouteGridBackground) {}
			SLATE_ATTRIBUTE(float, ScrollX)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			ScrollX = InArgs._ScrollX;
			SetVisibility(EVisibility::HitTestInvisible);
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			// The engine graph's own grid colours and rule period (UE 5.x app style); the nominal cell is the graph's 16 px snap size.
			// The fill is approximated (the engine tints a texture): a touch lighter than its minor line so the minor lines read as
			// they do in a Blueprint graph.
			const FLinearColor Fill(0.030f, 0.030f, 0.030f);
			const FLinearColor Minor = FAppStyle::GetColor("Graph.Panel.GridLineColor");
			const FLinearColor Major = FAppStyle::GetColor("Graph.Panel.GridRuleColor");
			const int32 Period = FMath::Max(1, FMath::RoundToInt(FAppStyle::GetFloat("Graph.Panel.GridRulePeriod")));
			constexpr float Cell = 16.f;

			const FVector2f Size = AllottedGeometry.GetLocalSize();
			const float OffsetX = FMath::Max(0.f, ScrollX.Get(0.f));

			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(),
				FCoreStyle::Get().GetBrush("GenericWhiteBox"), ESlateDrawEffect::None, Fill);

			TArray<FVector2f> Points;
			Points.SetNumUninitialized(2);

			// Vertical lines: line i sits at content x = i * Cell, so the grid slides with the row.
			for (int32 I = FMath::FloorToInt(OffsetX / Cell); ; ++I)
			{
				const float X = I * Cell - OffsetX;
				if (X > Size.X)
				{
					break;
				}
				const bool bMajor = (I % Period) == 0;
				Points[0] = FVector2f(X, 0.f);
				Points[1] = FVector2f(X, Size.Y);
				FSlateDrawElement::MakeLines(OutDrawElements, bMajor ? LayerId + 2 : LayerId + 1, AllottedGeometry.ToPaintGeometry(),
					Points, ESlateDrawEffect::None, bMajor ? Major : Minor, false);
			}
			// Horizontal lines: the row never scrolls vertically, so these stay put.
			for (int32 I = 0; I * Cell <= Size.Y; ++I)
			{
				const bool bMajor = (I % Period) == 0;
				Points[0] = FVector2f(0.f, I * Cell);
				Points[1] = FVector2f(Size.X, I * Cell);
				FSlateDrawElement::MakeLines(OutDrawElements, bMajor ? LayerId + 2 : LayerId + 1, AllottedGeometry.ToPaintGeometry(),
					Points, ESlateDrawEffect::None, bMajor ? Major : Minor, false);
			}
			return LayerId + 3;
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D::ZeroVector;
		}

	private:
		TAttribute<float> ScrollX;
	};
}

// =========================================================================================================
// Construction
// =========================================================================================================

void STheatreBlockingActorTab::Construct(const FArguments& InArgs)
{
	PrimPath = InArgs._PrimPath;

	const ISlateStyle& Style = FTheatreAppStyle::Get();
	PillBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.ButtonDefault"), TabPillRadius);
	PillOnBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.Accent"), TabPillRadius);
	CardBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.ButtonDefault"), TabCardRadius);
	CardSelectedBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.Accent"), TabCardRadius);
	RowBrush = FTheatreAppStyle::MakeRoundedBrush(Style.GetColor("Theatre.Colours.PanelBackground"), TabCardRadius);
	FlatStyle = FTheatreAppStyle::MakeFlatButtonStyle(Style.GetColor("Theatre.Colours.ButtonDefault"), TabPillRadius);

	ChildSlot
	[
		SAssignNew(Host, SBox)
	];

	if (UTheatreRouteEditService* Service = UTheatreRouteEditService::Get())
	{
		ViewChangedHandle = Service->OnViewChanged.AddSP(this, &STheatreBlockingActorTab::Rebuild);
		Service->BeginObserving(PrimPath);
		bObserving = true;
	}
	Rebuild();
}

STheatreBlockingActorTab::~STheatreBlockingActorTab()
{
	if (UTheatreRouteEditService* Service = UTheatreRouteEditService::Get())
	{
		if (ViewChangedHandle.IsValid())
		{
			Service->OnViewChanged.Remove(ViewChangedHandle);
		}
		if (bObserving)
		{
			Service->EndObserving(PrimPath);
		}
	}
}

void STheatreBlockingActorTab::RequestRebuild()
{
	if (bRebuildQueued)
	{
		return;
	}
	bRebuildQueued = true;
	TWeakPtr<STheatreBlockingActorTab> WeakThis = StaticCastSharedRef<STheatreBlockingActorTab>(AsShared());
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float)
	{
		if (TSharedPtr<STheatreBlockingActorTab> Self = WeakThis.Pin())
		{
			Self->bRebuildQueued = false;
			Self->Rebuild();
		}
		return false;
	}), 0.f);
}

void STheatreBlockingActorTab::Rebuild()
{
	UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	if (!Host.IsValid() || !Service)
	{
		return;
	}
	if (MarksScroll.IsValid())
	{
		SavedMarksOffset = MarksScroll->GetScrollOffset();
	}
	// Each mark card's beat stack scrolls on its own: remember where, so editing the fifth beat does not jump the stack to the top.
	for (const TPair<FString, TWeakPtr<SScrollBox>>& Pair : BeatScrolls)
	{
		if (const TSharedPtr<SScrollBox> Scroll = Pair.Value.Pin())
		{
			SavedBeatOffsets.Add(Pair.Key, Scroll->GetScrollOffset());
		}
	}
	BeatScrolls.Reset();

	const FTheatreRouteTakeView& V = Service->GetView();
	const TArray<FTheatreRouteTakeChoice> Choices = Service->GetTakeChoices();

	TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
	Body->AddSlot().AutoHeight()[ MakeToolbar(V, Choices) ];
	// The take breaks an ordering / posture rule (lead 2026-10-13, "validity, not edit blocks"): every edit still applies, but the
	// take will not bake until it is fixed. Said at the TOP, in red, outside the capped message banner, so it is never scrolled away.
	{
		FString InvalidReason = V.bValid ? V.InvalidReason : FString();
		if (InvalidReason.IsEmpty())
		{
			const FString Selected = Service->GetSelectedTakePath();
			if (const FTheatreRouteTakeChoice* Chosen = Choices.FindByPredicate([&Selected](const FTheatreRouteTakeChoice& C) { return C.TakePath == Selected; }))
			{
				InvalidReason = Chosen->bReadableInvalid ? Chosen->Reason : FString();
			}
		}
		if (!InvalidReason.IsEmpty())
		{
			Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
			[
				SNew(SBorder)
				.BorderImage(&CardBrush)
				.Padding(FMargin(8.f, 4.f))
				[
					SNew(STextBlock)
					// Tray round 2 wording: short (the take-wide banner sits above every card); the sentence is the tooltip.
					.Text(FText::Format(LOCTEXT("TakeInvalidShort", "INVALID: {0}"), FText::FromString(TheatreBlockingCast::Shorten(InvalidReason, 80))))
					.ToolTipText(FText::Format(LOCTEXT("TakeInvalid", "INVALID - this take won't bake until fixed: {0}"), FText::FromString(InvalidReason)))
					.AutoWrapText(true)
					.Font(TabFont(TEXT("Theatre.Font.Label")))
					.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Destructive")))
				]
			];
		}
	}
	Body->AddSlot().AutoHeight()
	[
		// A long refusal must not squeeze the marks row to nothing now there is no outer scroller: the banner is capped and
		// scrolls inside itself (verbatim text is never truncated).
		SNew(SBox)
		.MaxDesiredHeight(TabMessagesMaxHeight)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				MakeMessages()
			]
		]
	];

	MarksScroll.Reset();
	if (!V.bValid)
	{
		Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakeNoTake(Choices) ];
	}
	else if (V.Body != TEXT("character") && V.Body != TEXT("prop") && V.Body != TEXT("camera"))
	{
		Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("NotACharacter", "This take's body ({0}) cannot be edited here."), FText::FromString(V.Body)))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Body")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}
	else
	{
		// Doc 100 G5 / doc 99 H6: a prop take's own row (Follow ground, Held by) above its marks; a character's "Holds:" line.
		if (V.Body == TEXT("prop"))
		{
			Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakePropTakeRow(V) ];
		}
		else if (V.Body == TEXT("character"))
		{
			Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ MakeHoldsLine().ToSharedRef() ];
			Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ MakeArmsRow(V) ];
			Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ MakeLooseRow(V) ]; // doc 129: Pace %
		}
		else if (V.Body == TEXT("camera"))
		{
			// Doc 102: the camera take's own row (Follows a vehicle, Capture offset, lag, pitch / roll).
			Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakeCameraTakeRow(V) ];
		}
		Body->AddSlot().FillHeight(1.f).Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakeMarksRow(V) ];
	}

	// No outer scroller: the marks row scrolls sideways only, and each mark card scrolls its own beat stack.
	Host->SetContent(Body);
	if (MarksScroll.IsValid())
	{
		MarksScroll->SetScrollOffset(SavedMarksOffset);
	}
	for (const TPair<FString, TWeakPtr<SScrollBox>>& Pair : BeatScrolls)
	{
		if (const TSharedPtr<SScrollBox> Scroll = Pair.Value.Pin())
		{
			if (const float* Offset = SavedBeatOffsets.Find(Pair.Key))
			{
				Scroll->SetScrollOffset(*Offset);
			}
		}
	}
}

// =========================================================================================================
// Small factories
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingActorTab::MakePill(const FText& Label, const FText& Tooltip, TFunction<void()> OnClicked, bool bEnabled, bool bOn, bool bLarge, bool bDestructive)
{
	const TCHAR* TextToken = !bEnabled ? TEXT("Theatre.Colours.TextMuted") : (bDestructive ? TEXT("Theatre.Colours.Destructive") : TEXT("Theatre.Colours.TextPrimary"));
	// Defect L3: a pill never draws wider than a card - its label is elided to fit and the full label joins the tooltip.
	const FSlateFontInfo Font = TabFont(bLarge ? TEXT("Theatre.Font.Label") : TEXT("Theatre.Font.Small"));
	const float PadX = bLarge ? 14.f : 10.f;
	bool bElided = false;
	const FText Shown = TabElide(Label, Font, TheatreBlockingCast::GCardContentWidth - 2.f * PadX - 4.f, bElided);
	return SNew(SBox)
		.MaxDesiredWidth(TheatreBlockingCast::GCardContentWidth)
		[
		SNew(SBorder)
		.BorderImage(bOn ? &PillOnBrush : &PillBrush)
		.Padding(FMargin(0.f))
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(bLarge ? FMargin(PadX, 5.f) : FMargin(PadX, 3.f))
			.IsFocusable(false)
			.IsEnabled(bEnabled)
			.ToolTipText(TabTipWithFull(Tooltip, Label, bElided))
			.OnClicked_Lambda([OnClicked]()
			{
				if (OnClicked)
				{
					OnClicked();
				}
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(Shown)
				.Font(Font)
				.ColorAndOpacity(TabColour(TextToken))
			]
		]
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeMenuPill(const FText& Label, const FText& Tooltip, TArray<FMenuItem> Items, bool bEnabled, bool bLarge, bool bPrimary)
{
	// The shared drop-down pill (TheatreSlateStyle): the tray's pill look with a chevron icon. The popup is the tray's own recipe (no
	// menu-stack panel, no OS popup window) and opens ABOVE the anchor because the tray sits at the bottom of the screen.
	// Defect L4 (lead: "sometimes i see the drop down box exceeding the card's drawing area"): the BUTTON is clamped to the card and its
	// label elided (full label in the tooltip); the popup menu keeps its own width (it draws over the viewport, not in the card).
	const FSlateFontInfo Font = TabFont(bLarge ? TEXT("Theatre.Font.Label") : TEXT("Theatre.Font.Small"));
	const float PadX = bLarge ? 14.f : 10.f;
	const float Chevron = STheatreDropDownPill::ChevronSizeFor(bLarge) + 4.f;
	bool bElided = false;
	const FText Shown = TabElide(Label, Font, TheatreBlockingCast::GCardContentWidth - 2.f * PadX - Chevron - 4.f, bElided);
	return SNew(SBox)
		.MaxDesiredWidth(TheatreBlockingCast::GCardContentWidth)
		[
			SNew(STheatreDropDownPill)
			.Label(Shown)
			.ToolTipText(TabTipWithFull(Tooltip, Label, bElided))
			.Items(MoveTemp(Items))
			.bEnabled(bEnabled)
			.bLarge(bLarge)
			.bPrimary(bPrimary)
			.CornerRadius(TabPillRadius)
			.Placement(MenuPlacement_AboveAnchor)
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeTextField(const FString& Value, const FText& Hint, float Width, TFunction<void(const FString&)> OnCommit, TAttribute<FText> HintOverride)
{
	const TAttribute<FText> UseHint = HintOverride.IsSet() ? HintOverride : TAttribute<FText>(Hint);
	return SNew(SBox)
		.WidthOverride(Width)
		[
			SNew(SEditableTextBox)
			.Text(FText::FromString(Value))
			.HintText(UseHint)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.SelectAllTextWhenFocused(true)
			// Release keyboard focus on Enter: the editor's Ctrl+Z / Ctrl+Y only reach the undo buffer when no text box owns them.
			.ClearKeyboardFocusOnCommit(true)
			.OnTextCommitted_Lambda([OnCommit, Value](const FText& NewText, ETextCommit::Type CommitType)
			{
				if (CommitType != ETextCommit::OnEnter && CommitType != ETextCommit::OnUserMovedFocus)
				{
					return;
				}
				const FString Entered = NewText.ToString().TrimStartAndEnd();
				if (Entered == Value.TrimStartAndEnd())
				{
					return; // unchanged: no write, no undo step
				}
				if (OnCommit)
				{
					OnCommit(Entered);
				}
			})
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeLabeled(const FText& Label, TSharedRef<SWidget> Field)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 4.f, 0.f))
		[
			SNew(STextBlock)
			.Text(Label)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			Field
		];
}

FText STheatreBlockingActorTab::Secs(double Value)
{
	return FText::FromString(FString::Printf(TEXT("%.1fs"), Value));
}

const FTheatreRouteBeatView* STheatreBlockingActorTab::FindBeat(const FString& MarkName, const FString& BeatName)
{
	const UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	const FTheatreRouteMarkView* Mark = Service ? Service->GetView().FindMark(MarkName) : nullptr;
	return Mark ? Mark->Beats.FindByPredicate([&BeatName](const FTheatreRouteBeatView& B) { return B.Name == BeatName; }) : nullptr;
}

const FTheatreRouteEventKind* STheatreBlockingActorTab::FindEventKind(const FString& Kind)
{
	const UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	return Service ? Service->GetEventKinds().FindByPredicate([&Kind](const FTheatreRouteEventKind& K) { return K.Kind == Kind; }) : nullptr;
}

// =========================================================================================================
// Toolbar / messages / no take
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingActorTab::MakeToolbar(const FTheatreRouteTakeView& V, const TArray<FTheatreRouteTakeChoice>& Choices)
{
	UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	const FString Selected = Service ? Service->GetSelectedTakePath() : FString();

	// The take selector: a character can own several takes (paler_1 has two in sc_02 sh001). Editing one never activates it.
	FText SelectedLabel = LOCTEXT("NoTake", "no Route take");
	TArray<FMenuItem> TakeItems;
	for (const FTheatreRouteTakeChoice& Choice : Choices)
	{
		const FText Row = FText::FromString(FString::Printf(TEXT("%s  [%s]"), *Choice.Label, *Choice.State));
		if (Choice.TakePath == Selected)
		{
			SelectedLabel = Row;
		}
		FMenuItem Item;
		Item.Label = Row;
		Item.Tooltip = Choice.bReadableInvalid
			? FText::FromString(FString::Printf(TEXT("%s\nINVALID (won't bake until fixed): %s"), *Choice.TakePath, *Choice.Reason))
			: FText::FromString(Choice.TakePath);
		Item.bChecked = Choice.TakePath == Selected;
		Item.Action = [TakePath = Choice.TakePath]()
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->SelectTake(TakePath);
			}
		};
		TakeItems.Add(MoveTemp(Item));
	}

	TSharedRef<SHorizontalBox> Bar = SNew(SHorizontalBox);
	Bar->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 8.f, 0.f))
	[
		SNew(STextBlock)
		.Text(LOCTEXT("RouteTitle", "ROUTE"))
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Accent")))
	];
	// The picker shows as soon as there is ONE take, so a "+ New take" can always be switched back from.
	if (Choices.Num() > 0)
	{
		Bar->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 8.f, 0.f))
		[
			MakeMenuPill(SelectedLabel, LOCTEXT("TakeSelectorTip", "Which Route take of this character to edit. Selecting one does not activate it."), MoveTemp(TakeItems))
		];
	}
	else
	{
		Bar->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 8.f, 0.f))
		[
			SNew(STextBlock)
			.Text(SelectedLabel)
			.Font(TabFont(TEXT("Theatre.Font.Label")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
			.ToolTipText(FText::FromString(Selected))
		];
	}

	// "+ New take": another Route take for a character that already has one (the first one is created from the no-take panel).
	// Disabled live while a bake / batch holds the edit lock or an edit is in flight; SubmitEdit refuses a locked submit anyway.
	if (Choices.Num() > 0)
	{
		const FString Prim = PrimPath;
		Bar->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 8.f, 0.f))
		[
			SNew(SBox)
			.IsEnabled_Lambda([]()
			{
				const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
				return S && !S->IsBusy() && !TheatreGenAnim::Edit::IsLocked();
			})
			[
				MakePill(LOCTEXT("NewTake", "+ New take"),
					LOCTEXT("NewTakeTip", "Create another Route take for this character, its START mark where it stands at shot start, and select it here (it is not activated). Ctrl+Z removes it again."),
					[Prim]() { TabSubmitCreateTake(Prim); })
			]
		];
	}

	Bar->AddSlot().FillWidth(1.f).VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text_Lambda([]() -> FText
		{
			const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			if (!S)
			{
				return FText::GetEmpty();
			}
			const FTheatreRouteTakeView& View = S->GetView();
			FString Line;
			if (View.bValid && View.bHasPreview && View.bPreviewOk)
			{
				// Tray round 2: the preview's predicted_total_seconds is the LAST mark's departure (TheatreRouteSolvePreview: the end of its
				// last beat, e.g. the attack clip) - the take's predicted end, not its arrival. "ends" says so.
				Line = FString::Printf(TEXT("ends %s%.1fs"), View.bPreviewStale ? TEXT("~") : TEXT(""), View.PredictedTotalSeconds);
			}
			if (S->IsBusy())
			{
				Line += Line.IsEmpty() ? TEXT("working...") : TEXT("   working...");
			}
			if (S->IsMarkPlacementArmed())
			{
				Line += Line.IsEmpty() ? TEXT("") : TEXT("   ");
				Line += TEXT("adding marks: click the viewport (Esc stops)");
			}
			return FText::FromString(Line);
		})
		.ToolTipText(LOCTEXT("PredictedEndTip", "ends = when this take's last beat ends, predicted from the marks (the shot's first frame is 0). ~ = from before the last edit.\nWhile Add Marks is on, each click in the viewport places the next mark; Esc stops."))
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
	];

	if (V.bValid && (V.Body == TEXT("character") || V.Body == TEXT("prop") || V.Body == TEXT("camera")))
	{
		// GenAnim's Add Marks (STheatreGenAnimCard::BuildToolRow): the same toggle widget, icon and label. On = every click in the
		// viewport places the next mark (UTheatreRouteEditService::SetMarkPlacementArmed); Esc or a second press turns it off. Built
		// with the service's state on every rebuild, and the service marks the view dirty whenever placement arms or disarms, so the
		// toggle follows an Esc / a pick / a take change without a per-frame sync.
		const bool bPlacing = Service && Service->IsMarkPlacementArmed();
		// Doc 101 / 102: a follower's take has only its START mark (its path is the leader's / the vehicle's).
		const FString FollowBlocks = TheatreRoutePropTray::FollowBlocksMarksReason(V.Body, TabFollowedName(V));
		Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox)
			.IsEnabled(FollowBlocks.IsEmpty())
			.ToolTipText(FollowBlocks.IsEmpty()
				? LOCTEXT("AddMarksTip", "Add marks: while on, each click in the viewport adds the next mark where you click (on the ground, or on top of an obstacle). Each mark is one Ctrl+Z. Esc or this button again stops.")
				: FText::FromString(FollowBlocks))
			[
				SNew(STheatreIconToggleButton)
				.Width(0.f)
				.Height(24.f)
				.CornerRadius(TabPillRadius)
				.Label(LOCTEXT("AddMarks", "Add Marks"))
				.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
				.bIsToggled(bPlacing)
				.OnToggled_Lambda([](bool bToggled)
				{
					if (bToggled)
					{
						// One click-in-the-viewport tool at a time: an armed cast / obstacle pick would read the placement click too.
						if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
						{
							Mode->SetPickArmed(false);
						}
					}
					if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
					{
						S->SetMarkPlacementArmed(bToggled);
					}
				})
			]
		];
	}
	return Bar;
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeMessages()
{
	const UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
	if (!Service)
	{
		return Box;
	}

	// A refusal is shown VERBATIM, inline, until the next edit (and was also raised as a toast): never swallowed.
	if (!Service->GetLastRefusal().IsEmpty())
	{
		Box->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
		[
			SNew(SBorder)
			.BorderImage(&CardBrush)
			.Padding(FMargin(8.f, 4.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Service->GetLastRefusal()))
					.AutoWrapText(true)
					.Font(TabFont(TEXT("Theatre.Font.Small")))
					.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(8.f, 0.f, 0.f, 0.f))
				[
					MakePill(LOCTEXT("DismissRefusal", "Dismiss"), LOCTEXT("DismissRefusalTip", "Hide this message"), []()
					{
						if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
						{
							S->ClearRefusal();
						}
					})
				]
			]
		];
	}

	// An agent proposal is open: this edit applied anyway (the user's edit wins) - and that is ALL this says.
	if (Service->ProposalMayBeRefused())
	{
		Box->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ProposalMayRefuse", "A choreoGRAPH proposal is open. Your edit changed the shot underneath it, so its Accept may be refused and ask for a fresh review."))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")))
		];
	}

	// Doc 94 S7: a close approach whose leg could not be named (no solve preview yet) - the rest sit on their mark's card.
	if (const UTheatreRouteClearanceService* Clearance = UTheatreRouteClearanceService::Get())
	{
		for (const FTheatreRouteClearanceRow& Row : Clearance->BuildRows(PrimPath, &Service->GetView()))
		{
			if (Row.MarkName.IsEmpty())
			{
				Box->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("ClearanceWarning", "Warning: {0}"), FText::FromString(Row.Text)))
					.ToolTipText(LOCTEXT("ClearanceWarningTip", "Centre to centre, from the takes that play. A warning only: recording is never refused. The distance is a setting (Project Settings, Theatre GenAnim & Navigation, Route)."))
					.AutoWrapText(true)
					.Font(TabFont(TEXT("Theatre.Font.Small")))
					.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")))
				];
			}
		}
	}

	Box->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))
	[
		SNew(STextBlock)
		.Visibility_Lambda([]()
		{
			const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			return (S && !S->GetView().PreviewMessage.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.Text_Lambda([]()
		{
			const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			return S ? FText::FromString(S->GetView().PreviewMessage) : FText::GetEmpty();
		})
		.AutoWrapText(true)
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
	];
	return Box;
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeNoTake(const TArray<FTheatreRouteTakeChoice>& Choices)
{
	if (Choices.Num() > 0)
	{
		// A take exists but could not be read (a hard state): the reason is in the message above; the selector switches takes.
		return SNew(STextBlock)
			.Text(LOCTEXT("TakeUnreadable", "The selected take is not readable (see above). Pick another take, or fix it with the agent."))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Body")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")));
	}
	const FString Prim = PrimPath;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("NoRouteTake", "{0} has no Route take in this shot yet."), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath))))
			.Font(TabFont(TEXT("Theatre.Font.Body")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 8.f, 0.f, 0.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(STheatreIconButton)
				.Width(0.f)
				.Height(28.f)
				.CornerRadius(14.f)
				.DefaultBtnColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent"))
				.Label(LOCTEXT("CreateRouteTake", "Create Route take"))
				.IsFocusable(false)
				.ToolTipText(LOCTEXT("CreateRouteTakeTip", "Create a Route take (character, prop or camera) with its START mark where it stands. Ctrl+Z removes it again."))
				.OnClicked_Lambda([Prim]()
				{
					TabSubmitCreateTake(Prim);
					return FReply::Handled();
				})
			]
		];
}

// =========================================================================================================
// Marks row + leg pills
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingActorTab::MakeMarksRow(const FTheatreRouteTakeView& V)
{
	const UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	const FString Selected = Service ? Service->GetSelectedMark() : FString();

	// One horizontal row: [mark card] (leg pill) [mark card] ... Fixed-width cards, so a long route scrolls instead of squashing.
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	for (int32 I = 0; I < V.Marks.Num(); ++I)
	{
		const FTheatreRouteMarkView& Mark = V.Marks[I];
		const bool bKinematic = V.Body == TEXT("prop") || V.Body == TEXT("camera"); // doc 93 K7: their own pills
		if (I > 0)
		{
			Row->AddSlot().AutoWidth().VAlign(VAlign_Top).Padding(FMargin(6.f, 36.f, 6.f, 0.f))[ bKinematic ? MakeKinematicLegPill(Mark) : MakeLegPill(Mark) ];
		}
		// Fill: a card with beats takes the full row height, so its beat stack has room to scroll inside it. A card with no beats keeps its
		// natural height (header + "+ Beat") - an empty full-height card read as a big empty box (main agent 2026-10-25, lead's review).
		Row->AddSlot().AutoWidth().VAlign(Mark.Beats.Num() > 0 ? VAlign_Fill : VAlign_Top)[ bKinematic ? MakeKinematicCard(V, Mark, Mark.Name == Selected) : MakeMarkCard(V, Mark, Mark.Name == Selected) ];
	}

	SAssignNew(MarksScroll, SScrollBox)
	.Orientation(Orient_Horizontal)
	+ SScrollBox::Slot()
	.Padding(FMargin(6.f))
	[
		Row
	];

	// The graph grid sits behind the row and pans with it.
	const TWeakPtr<SScrollBox> WeakScroll = MarksScroll;
	return SNew(SOverlay)
		.Clipping(EWidgetClipping::ClipToBounds)
		+ SOverlay::Slot()
		[
			SNew(SRouteGridBackground)
			.ScrollX_Lambda([WeakScroll]() -> float
			{
				const TSharedPtr<SScrollBox> Scroll = WeakScroll.Pin();
				return Scroll.IsValid() ? Scroll->GetScrollOffset() : 0.f;
			})
		]
		+ SOverlay::Slot()
		[
			MarksScroll.ToSharedRef()
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeMarkCard(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark, bool bSelected)
{
	const FString MarkName = Mark.Name;
	const bool bIsStart = Mark.Index == 0;
	const bool bIsLast = Mark.Index == V.Marks.Num() - 1;

	FString Where = TEXT("no location");
	if (Mark.bHasLocation)
	{
		Where = FString::Printf(TEXT("(%.0f, %.0f, %.0f) cm"), Mark.Location.X, Mark.Location.Y, Mark.Location.Z);
	}

	TArray<FMenuItem> BeatKinds;
	// bWontBake: labelled "(won't bake yet)" like the traversal menu's non-bakeable kinds. Hard-coded here (the beat kinds are not
	// read from the registry's bake table yet); clear it in the same change that lands the kind's bake.
	struct FKindRow { const TCHAR* Kind; const TCHAR* Tip; bool bWontBake = false; };
	for (const FKindRow& Row : {
		FKindRow{ TEXT("idle"), TEXT("Stand and wait (1 s; edit the length after)") },
		FKindRow{ TEXT("turn"), TEXT("Turn in place (90 degrees to the right; edit after)") },
		FKindRow{ TEXT("lookAround"), TEXT("Look around while waiting") },
		FKindRow{ TEXT("sitOn"), TEXT("Sit on a seat: asks for the place and slot") },
		FKindRow{ TEXT("standUp"), TEXT("Stand up from a seat") },
		FKindRow{ TEXT("lookAt"), TEXT("Look at a prim: asks for the target (stored; not baked until the S4 spike)") },
		FKindRow{ TEXT("fall"), TEXT("Fall down where they stand - the body goes limp - and stay down to the end of the shot. Must be the last beat of the last mark: anything after it makes the take INVALID. A fall with a clip chosen for it won't bake yet. On a take with only a START mark, \"Already down\" has them lying there from the first frame.") } })
	{
		FMenuItem Item;
		Item.Label = FText::FromString(Row.Kind);
		if (Row.bWontBake)
		{
			Item.Label = FText::Format(LOCTEXT("BeatNoBake", "{0}  (won't bake yet)"), Item.Label);
		}
		Item.Tooltip = FText::FromString(Row.Tip);
		Item.Action = [this, MarkName, KindName = FString(Row.Kind)]() { AddBeat(MarkName, KindName); };
		BeatKinds.Add(MoveTemp(Item));
	}
	// Doc 95 C3: the two halves of a directed takedown. Offered on every card and greyed with the reason where they cannot go (the
	// takedown must be the last beat of the last mark, PAIR_NOT_LAST; one per character in v1) - never hidden. No "(won't bake yet)"
	// here: the card says "Not recordable yet" from get_route_take's own PAIR_NOT_BAKED_YET, which follows _route_bakeable.
	{
		const FString Blocked = TheatreBlockingPair::AddPairedBlockedReason(bIsLast, V.Marks.Num() > 0 ? V.Marks.Last().Name : FString(), FindExistingPairedBeat(V));
		const FText Suffix = Blocked.IsEmpty() ? FText::GetEmpty()
			: (FindExistingPairedBeat(V).IsEmpty() ? LOCTEXT("PairLastOnly", "  (last mark only)") : LOCTEXT("PairHasOne", "  (has one already)"));
		FMenuItem Takedown;
		Takedown.Label = FText::Format(LOCTEXT("PairTakedownItem", "Takedown...{0}"), Suffix);
		Takedown.Tooltip = Blocked.IsEmpty()
			? LOCTEXT("PairTakedownTip", "This character is taken down here by another character: pick the side the attacker comes from and the takedown. It is the last thing this character does.")
			: FText::FromString(Blocked);
		Takedown.bEnabled = Blocked.IsEmpty();
		Takedown.Action = [this, MarkName]() { OpenTakedownForm(MarkName, FString(), FString()); };
		BeatKinds.Add(MoveTemp(Takedown));
		FMenuItem Attack;
		Attack.Label = FText::Format(LOCTEXT("PairAttackItem", "Attack (tie to a takedown)...{0}"), Suffix);
		Attack.Tooltip = Blocked.IsEmpty()
			? LOCTEXT("PairAttackTip", "This character attacks another character's takedown: pick whose. Then Place attacker puts this mark where the takedown needs it.")
			: FText::FromString(Blocked);
		Attack.bEnabled = Blocked.IsEmpty();
		Attack.Action = [this, MarkName]() { OpenTieForm(MarkName, FString()); };
		BeatKinds.Add(MoveTemp(Attack));
	}

	// Tray round 2 (lead: "the current mark + beat cards are leaking ALL over the place"): + Beat and the rarely-used settings - Pass by /
	// Arrive by, End, Arrive with - are ONE compact wrapping row of small pills (each was a large pill or a block of its own); the "Arrive
	// with" status and the leader-side note ride in the same row as short words. The headline in the fixed header says the worst of it.
	TSharedRef<SWrapBox> Buttons = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
	Buttons->AddSlot().VAlign(VAlign_Center)
	[
		MakeMenuPill(LOCTEXT("AddBeat", "+ Beat"), FText::Format(LOCTEXT("AddBeatTip", "Add a beat to {0}: what the character does while it waits here"), FText::FromString(MarkName)), MoveTemp(BeatKinds), true, false, true)
	];
	// The mark's traversal (doc 89 AUTHORING CHANGE): judged once per card build, shown by the pill and the verdict lines below.
	const UTheatreRouteEditService* TraversalSource = UTheatreRouteEditService::Get();
	const FTheatreRouteTraversalCheck Traversal = (!bIsStart && TraversalSource && Mark.Events.Num() == 1)
		? TraversalSource->CheckTraversal(MarkName) : FTheatreRouteTraversalCheck();
	if (!bIsStart)
	{
		// A traversal belongs to the leg INTO this mark (the route stores it on the destination mark), so START has none.
		Buttons->AddSlot().VAlign(VAlign_Center)
		[
			MakeTraversalPill(Mark, Traversal)
		];
	}
	if (bIsLast && !bIsStart)
	{
		// The LAST mark's end: Stop (the default) or Walk on. "Stop" CLEARS the setting - add_route_mark refuses to append after a
		// last mark that carries ANY end behaviour, an explicit 'stop' included.
		TArray<FMenuItem> EndItems;
		FMenuItem Stop;
		Stop.Label = LOCTEXT("EndStop", "Stop (default)");
		Stop.Tooltip = LOCTEXT("EndStopTip", "The character stops on this mark (clears the setting)");
		Stop.bChecked = Mark.EndBehavior.IsEmpty() || Mark.EndBehavior == TEXT("stop");
		Stop.Action = [this, MarkName]() { SetEndBehavior(MarkName, FString()); };
		EndItems.Add(MoveTemp(Stop));
		FMenuItem Walk;
		// 2026-11-20: the Route bake refuses a walk-on last mark (the solver always stops on it) - say so here, as the prop's does.
		Walk.Label = LOCTEXT("EndWalkOn", "Walk on  (won't record yet)");
		Walk.Tooltip = LOCTEXT("EndWalkOnTip", "The character keeps walking past this mark. Stored, but Play / Record refuse it for now: the bake always stops on the last mark. Refused while the mark has beats.");
		Walk.bChecked = Mark.EndBehavior == TEXT("walkOn");
		Walk.Action = [this, MarkName]() { SetEndBehavior(MarkName, TEXT("walkOn")); };
		EndItems.Add(MoveTemp(Walk));
		Buttons->AddSlot().VAlign(VAlign_Center)
		[
			MakeMenuPill(FText::Format(LOCTEXT("EndLabel", "End: {0}"), Mark.EndBehavior == TEXT("walkOn") ? LOCTEXT("EndWalkOnShort", "walk on") : LOCTEXT("EndStopShort", "stop")),
				LOCTEXT("EndTip", "What happens at the last mark"), MoveTemp(EndItems), true, false)
		];
	}
	if (bIsStart && (V.Body.IsEmpty() || V.Body == TEXT("character")))
	{
		// Doc 103: PRE-SHOT START - "Leaves: at frame 1 | 0.25 / 0.5 / 0.75 / 1.0 s before". One set_route_mark (clear for "at frame 1"),
		// one Ctrl+Z. MAIN-AGENT default: a menu of quarter seconds; other values through animlib.set_route_mark(start_seconds=).
		TArray<FMenuItem> LeaveItems;
		const double Current = Mark.StartSeconds.Get(0.0);
		for (const double Before : { 0.0, 0.25, 0.5, 0.75, 1.0 })
		{
			FMenuItem Item;
			Item.Label = Before == 0.0 ? LOCTEXT("LeavesAtStart", "At the shot's first frame (default)")
				: FText::Format(LOCTEXT("LeavesBefore", "{0} s before the shot"), FText::FromString(FormatNumber(Before)));
			Item.Tooltip = LOCTEXT("LeavesItemTip", "Leave START this long before the shot so the character is already in stride at the first frame");
			Item.bChecked = FMath::IsNearlyEqual(-Current, Before, 1e-6);
			Item.Action = [this, MarkName, Before]()
			{
				const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
				if (Before == 0.0)
				{
					TArray<TSharedPtr<FJsonValue>> Clear;
					Clear.Add(MakeShared<FJsonValueString>(TEXT("start_seconds")));
					Kw->SetArrayField(TEXT("clear"), Clear);
				}
				else
				{
					Kw->SetNumberField(TEXT("start_seconds"), -Before);
				}
				Submit(TEXT("animlib.set_route_mark"), Kw, Before == 0.0
					? FText::Format(LOCTEXT("LeavesClearLabel", "{0} leaves at the shot's first frame"), FText::FromString(MarkName))
					: FText::Format(LOCTEXT("LeavesSetLabel", "{0} leaves {1} s before the shot"), FText::FromString(MarkName), FText::FromString(FormatNumber(Before))));
			};
			LeaveItems.Add(MoveTemp(Item));
		}
		Buttons->AddSlot().VAlign(VAlign_Center)
		[
			MakeMenuPill(Current < 0.0 ? FText::Format(LOCTEXT("LeavesPill", "Leaves: {0} s before"), FText::FromString(FormatNumber(-Current)))
				: LOCTEXT("LeavesPillDefault", "Leaves: at frame 1"),
				LOCTEXT("LeavesTip", "Pre-shot start: when the character leaves START. Before the shot = already walking at the first frame (no start-up in the shot)."),
				MoveTemp(LeaveItems), true, false)
		];
	}
	AddLooseDelaySlot(V, Mark, Buttons); // doc 129: "leaves +x.xx s" on START and every STOP card
	// Doc 94 S5: "Arrive with" (every non-START mark) + its short status + the leader-side note, in the same compact row.
	AddSyncItems(Mark, Buttons);

	// The card's other amber sentences (a close approach), for the headline as well as their own line below.
	TArray<FString> CardWarnings;
	if (const UTheatreRouteClearanceService* Clearance = UTheatreRouteClearanceService::Get())
	{
		for (const FTheatreRouteClearanceRow& Row : Clearance->BuildRows(PrimPath, &V))
		{
			if (Row.MarkName == MarkName)
			{
				CardWarnings.Add(Row.Text);
			}
		}
	}

	// Header: the select area (name / kind / predicted arrival) fills the card's width; Delete sits in the top-right corner.
	const TSharedRef<SWidget> Header = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Top)
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(FMargin(2.f, 2.f))
			.IsFocusable(false)
			.ToolTipText(FText::Format(LOCTEXT("MarkCardTipWhere", "Select mark {0}: its handle in the viewport is selected with the move gizmo, ready to drag.\n{1}"), FText::FromString(MarkName), FText::FromString(Where)))
			.OnClicked_Lambda([MarkName]()
			{
				if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
				{
					// Not while a cast / obstacle pick is armed: the pick reads the next editor selection change as its click, and
					// would take the handle for it (and refuse it as "not an obstacle").
					const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
					S->SelectMark(MarkName, /*bSelectHandle=*/!(Mode && Mode->IsPickArmed()));
				}
				return FReply::Handled();
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(MarkName))
						.Font(TabFont(TEXT("Theatre.Font.Heading")))
						.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(8.f, 0.f, 0.f, 0.f)).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Mark.Kind))
						.Font(TabFont(TEXT("Theatre.Font.Label")))
						.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
					]
				]
				// Tray round 2 (1a): the HEADLINE - arrive time + the worst status ("late 0.4 s" red, "stands 0.2 s at contact" amber,
				// "takedown at 4.0s: ...", "with Manny1") - in the FIXED header, so it is never below the fold; every full sentence is its
				// tooltip. Bound: a preview landing changes it without a rebuild. The location line moved into the select tooltip.
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text_Lambda([MarkName, CardWarnings]() -> FText
					{
						return FText::FromString(TabHeadline(MarkName, CardWarnings).Text);
					})
					.ToolTipText_Lambda([MarkName, CardWarnings]() -> FText
					{
						return FText::FromString(TabHeadline(MarkName, CardWarnings).Tooltip);
					})
					.ColorAndOpacity_Lambda([MarkName, CardWarnings]() -> FSlateColor
					{
						const TheatreBlockingCast::ESyncTone Tone = TabHeadline(MarkName, CardWarnings).Tone;
						return TabColour(Tone == TheatreBlockingCast::ESyncTone::Problem ? TEXT("Theatre.Colours.Destructive")
							: Tone == TheatreBlockingCast::ESyncTone::Warning ? TEXT("Theatre.Colours.Warning") : TEXT("Theatre.Colours.TextSecondary"));
					})
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Font(TabFont(TEXT("Theatre.Font.Small")))
				]
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
		[
			MakePill(LOCTEXT("DeleteMark", "Delete"),
				bIsStart ? LOCTEXT("DeleteStartTip", "The START mark cannot be deleted") : LOCTEXT("DeleteMarkTip", "Remove this mark (and its beats). Ctrl+Z brings it back."),
				[this, MarkName]() { DeleteMark(MarkName); }, !bIsStart, false, true, true)
		];

	// Doc 95 "As built (tray layout + takedown setup)", defect L1: EVERYTHING below the header scrolls inside the card (one scroll box per
	// card). Before, only a stack of two or more beats scrolled, so one tall beat (the takedown block) or an open picker pushed the lower
	// controls (Place / Re-place, Untie, the beat buttons) out of the card with no way down to them. "Card" is that scrolling body.
	TSharedRef<SVerticalBox> Card = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			Buttons
		];
	// Doc 94 S5: the "Arrive with" pill sits in the compact row above (AddSyncItems); its picker still opens inline here.
	if (!bIsStart && SyncFormMark == MarkName)
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ MakeSyncForm(Mark) ];
	}
	if (!bIsStart)
	{
		// Directly under the Pass by / Arrive by pill and outside the scrolling stack, so it is never scrolled or buried.
		if (const TSharedPtr<SWidget> Notes = MakeTraversalNotes(Mark, Traversal))
		{
			Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ Notes.ToSharedRef() ];
		}
	}
	// Doc 91: the leg OUT of this mark is a jump / drop - said on this card (the mark the character leaves).
	if (const TSharedPtr<SWidget> LeaveBy = TabLeaveByLines(V, Mark))
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ LeaveBy.ToSharedRef() ];
	}
	// Doc 94 S7: a close approach to another character on this leg (or while standing here): amber, on BOTH characters' cards (and in the
	// headline when it is the worst thing here).
	for (const FString& Warning : CardWarnings)
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TheatreBlockingCast::Shorten(Warning, 44)))
			.ToolTipText(FText::Format(LOCTEXT("ClearanceCardWarningTipFull", "Warning: {0}\n{1}"), FText::FromString(Warning),
				LOCTEXT("ClearanceCardWarningTip", "Centre to centre, from the takes that play. A warning only: recording is never refused. The distance is a setting (Project Settings, Theatre GenAnim & Navigation, Route).")))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")))
		];
	}
	if (!DraftKind.IsEmpty() && DraftMark == MarkName)
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakeDraftForm(Mark) ];
	}
	// Doc 95 C3: the takedown / tie pickers open inline on the card they were asked from.
	if (TakedownFormMark == MarkName)
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakeTakedownForm(Mark) ];
	}
	if (TieFormMark == MarkName)
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakeTieForm(Mark) ];
	}
	// While this card's traversal obstacle pick is armed, say so here too (the tray header carries the same prompt).
	{
		const FString TagPrefix = FString::Printf(TEXT("routeTraversal|%s|"), *MarkName);
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Visibility_Lambda([TagPrefix]()
			{
				const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
				return (M && M->GetPrimPickTag().StartsWith(TagPrefix)) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			// Tray round 2 wording: short on the card, the sentence in the tooltip.
			.Text(LOCTEXT("PickingObstacleShort", "click the obstacle (Esc cancels)"))
			.ToolTipText_Lambda([TagPrefix]() -> FText
			{
				const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
				const FString Tag = M ? M->GetPrimPickTag() : FString();
				return FText::Format(LOCTEXT("PickingObstacle", "Picking the obstacle for {0}: click it in the viewport (Esc cancels)."),
					FText::FromString(Tag.Mid(TagPrefix.Len())));
			})
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Accent")))
		];
	}
	Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 8.f, 0.f, 0.f))[ MakeBeatStack(Mark, Traversal) ];

	// Header (fixed) + the takedown's stale-contact banner (fixed, never scrolled away) + the scrolling body.
	TSharedRef<SVerticalBox> Outer = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			Header
		];
	if (const TSharedPtr<SWidget> Banner = MakeContactBanner(Mark))
	{
		Outer->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ Banner.ToSharedRef() ];
	}
	TSharedPtr<SScrollBox> CardScroll;
	Outer->AddSlot().FillHeight(1.f).Padding(FMargin(0.f, 6.f, 0.f, 0.f))
	[
		SAssignNew(CardScroll, SScrollBox)
		.Orientation(Orient_Vertical)
		+ SScrollBox::Slot()
		[
			Card
		]
	];
	BeatScrolls.Add(MarkName, CardScroll); // its offset survives a rebuild (Rebuild saves / restores it)

	// The selected card gets an accent rim; the card body keeps the normal card colour so the beat cards stay legible.
	return SNew(SBox)
		.WidthOverride(TabMarkCardWidth)
		[
			SNew(SBorder)
			.BorderImage(bSelected ? &CardSelectedBrush : &CardBrush)
			.Padding(FMargin(2.f))
			[
				SNew(SBorder)
				.BorderImage(&CardBrush)
				.Padding(FMargin(8.f, 6.f))
				.Clipping(EWidgetClipping::ClipToBounds)
				[
					Outer
				]
			]
		];
}

TSharedPtr<SWidget> STheatreBlockingActorTab::MakeContactBanner(const FTheatreRouteMarkView& Mark)
{
	// Doc 95 "As built (tray layout + takedown setup)" (c): an attacker's contact mark that is off the spot its victim's takedown needs gets
	// a prominent amber "Re-place <attacker>" at the TOP of its card. Before, Re-place sat at the bottom of the takedown block - below the
	// card's edge (defect L1) - and the lead hand-dragged the mark five times instead.
	const FTheatreRouteBeatView* Attack = Mark.Beats.FindByPredicate([](const FTheatreRouteBeatView& B)
	{
		return B.Kind == TEXT("paired") && TheatreBlockingPair::AuthoredOf(B).IsAttacker();
	});
	if (!Attack)
	{
		return nullptr;
	}
	const FString MarkName = Mark.Name;
	const FString BeatName = Attack->Name;
	const FString Self = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);
	// Bound: the preview landing (not a rebuild) is what makes a mark stale.
	auto OffCm = [MarkName, BeatName]() -> TOptional<double>
	{
		const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
		const TheatreBlockingPair::FPlaceDecision D = TabPlaceDecision(MarkName, BeatName);
		if (!M || !D.bEnabled || !D.bReplace || !M->bHasLocation)
		{
			return TOptional<double>();
		}
		const FVector Here(M->Location);
		const double Off = FVector2D(D.Location.X - Here.X, D.Location.Y - Here.Y).Size();
		return Off > TheatreBlockingPair::GContactStaleCm ? TOptional<double>(Off) : TOptional<double>();
	};
	return SNew(SBox)
		.Visibility_Lambda([OffCm]() { return OffCm().IsSet() ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBorder)
				.BorderImage(&PillBrush)
				.Padding(FMargin(0.f))
				[
					SNew(SButton)
					.ButtonStyle(&FlatStyle)
					.ContentPadding(FMargin(12.f, 4.f))
					.IsFocusable(false)
					.ToolTipText(FText::Format(LOCTEXT("ContactBannerTip", "{0}'s mark is off the spot the takedown needs: move it there (one Ctrl+Z). Play and Record also do this by themselves."), FText::FromString(Self)))
					.OnClicked_Lambda([this, MarkName, BeatName]()
					{
						const TheatreBlockingPair::FPlaceDecision D = TabPlaceDecision(MarkName, BeatName);
						if (D.bEnabled)
						{
							SubmitPlace(MarkName, BeatName, D);
						}
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(FText::Format(LOCTEXT("ContactBanner", "Re-place {0}"), FText::FromString(Self)))
						.Font(TabFont(TEXT("Theatre.Font.Label")))
						.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")))
					]
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.Text_Lambda([OffCm]() { return FText::FromString(FString::Printf(TEXT("%.0f cm off"), OffCm().Get(0.0))); })
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")))
			]
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeLegPill(const FTheatreRouteMarkView& Mark)
{
	const FString MarkName = Mark.Name;
	const FString GaitLabel = Mark.Gait.IsEmpty() ? TEXT("auto") : Mark.Gait;
	// Route-baker/11: an auto leg that keeps the gait it arrives with over a PASS mark (the preview's gait_carried) says which -
	// "auto (carries run)". The menu still checks the authored value.
	const FString PillLabel = GaitLabel == TEXT("auto") && Mark.bLegGaitCarried && !Mark.LegResolvedGait.IsEmpty()
		? FString::Printf(TEXT("auto (carries %s)"), *Mark.LegResolvedGait) : GaitLabel;

	TArray<FMenuItem> GaitItems;
	for (const TCHAR* Gait : { TEXT("auto"), TEXT("walk"), TEXT("run"), TEXT("sprint") }) // animlib/_route_take.py GAITS
	{
		FMenuItem Item;
		Item.Label = FText::FromString(Gait);
		Item.bChecked = GaitLabel == Gait;
		Item.Tooltip = FText::FromString(FString::Printf(TEXT("The leg into %s: %s"), *MarkName, Gait));
		Item.Action = [this, MarkName, GaitName = FString(Gait)]() { SetGait(MarkName, GaitName); };
		GaitItems.Add(MoveTemp(Item));
	}

	const FString TravelValue = Mark.TravelSeconds.IsSet() ? FormatNumber(Mark.TravelSeconds.GetValue()) : FString();

	return SNew(SBorder)
		.BorderImage(&RowBrush)
		.Padding(FMargin(6.f, 4.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				MakeMenuPill(FText::FromString(PillLabel), FText::Format(LOCTEXT("GaitTip", "Gait of the leg into {0}: auto, walk or run"), FText::FromString(MarkName)), MoveTemp(GaitItems))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 3.f, 0.f, 0.f))
			[
				MakeLabeled(LOCTEXT("TravelLabel", "time"),
					MakeTextField(TravelValue, LOCTEXT("TravelHint", "natural"), 64.f,
						[this, MarkName](const FString& Text) { SetTravel(MarkName, Text); },
						TAttribute<FText>::CreateLambda([MarkName]() -> FText
						{
							// The predicted natural pace of this leg, so "natural" says how long that is.
							const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
							const FTheatreRouteMarkView* M = S ? S->GetView().FindMark(MarkName) : nullptr;
							if (M && M->LegSeconds.IsSet())
							{
								return FText::FromString(FString::Printf(TEXT("natural %.1fs"), M->LegSeconds.GetValue()));
							}
							return LOCTEXT("TravelHintPlain", "natural");
						})))
			]
		];
}

// =========================================================================================================
// Draft form + beat stack (inside a mark card)
// =========================================================================================================

TSharedRef<SWidget> STheatreBlockingActorTab::MakeDraftForm(const FTheatreRouteMarkView& Mark)
{
	const FString MarkName = Mark.Name;
	const bool bSit = DraftKind == TEXT("sitOn");

	TSharedRef<SVerticalBox> Fields = SNew(SVerticalBox);
	if (bSit)
	{
		// "Pick the seat" (2026-11-11) is the way in; a typed place id stays for places the agent made.
		Fields->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 4.f))
		[
			MakePill(LOCTEXT("PickSeat", "Pick the seat..."),
				LOCTEXT("PickSeatTip", "Click the seat in the viewport (a bench, chair, ledge...): where you click is where the character sits, facing the mark before this one. Makes the sit place and this beat in one step."),
				[this, MarkName]() { PickSeat(MarkName); }, true, false, true)
		];
		Fields->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 3.f))
		[
			MakeLabeled(LOCTEXT("DraftPlace", "or place"),
				MakeTextField(DraftPlaceRef, LOCTEXT("DraftPlaceHint", "place id"), 150.f, [this](const FString& T) { DraftPlaceRef = T; }))
		];
		Fields->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 3.f))
		[
			MakeLabeled(LOCTEXT("DraftSlot", "slot"),
				MakeTextField(DraftSlot, LOCTEXT("DraftSlotHint", "0"), 60.f, [this](const FString& T) { DraftSlot = T; }))
		];
	}
	else
	{
		Fields->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 3.f))
		[
			MakeLabeled(LOCTEXT("DraftTarget", "target"),
				MakeTextField(DraftTarget, LOCTEXT("DraftTargetHint", "prim path or place:<id>"), 170.f, [this](const FString& T) { DraftTarget = T; }))
		];
	}

	return SNew(SBorder)
		.BorderImage(&RowBrush)
		.Padding(FMargin(8.f, 6.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("DraftTitle", "New {0} beat on {1}"), FText::FromString(DraftKind), FText::FromString(MarkName)))
				.Font(TabFont(TEXT("Theatre.Font.Label")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
			[
				Fields
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 3.f, 0.f, 0.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(0.f, 0.f, 6.f, 0.f))
				[
					MakePill(LOCTEXT("DraftAdd", "Add"), LOCTEXT("DraftAddTip", "Write this beat now"), [this, MarkName]() { CommitDraft(MarkName); }, true, false, true)
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					MakePill(LOCTEXT("DraftCancel", "Cancel"), LOCTEXT("DraftCancelTip", "Discard this draft"), [this]()
					{
						DraftKind.Reset();
						DraftMark.Reset();
						RequestRebuild();
					}, true, false, true)
				]
			]
		];
}

int32 STheatreBlockingActorTab::BeatStackItems(const FTheatreRouteMarkView& Mark)
{
	return Mark.Beats.Num() + ((Mark.Index > 0 && Mark.Events.Num() > 0) ? 1 : 0);
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeBeatStack(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Traversal)
{
	// The traversal's verdict first (it happens on the way IN, before the character arrives), then the beats (while it waits here).
	TSharedRef<SVerticalBox> Cards = SNew(SVerticalBox);
	// Tray round 2 (1c): the takedown / attack block FIRST - before the traversal verdict and the beat list - so its controls ("Attack from",
	// Re-place) are the first thing in the scroll area, never under the rarely-used rows. The beat itself keeps its place (last) in the list
	// below as a one-line row: the list is the play order, top to bottom (MY call: a block above, not the row moved out of order).
	if (const FTheatreRouteBeatView* Paired = TabPairedBeat(Mark))
	{
		const TheatreBlockingPair::FAuthored Pair = TheatreBlockingPair::AuthoredOf(*Paired);
		Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 2.f))
		[
			SNew(STextBlock)
			.Text(Pair.IsAttacker() ? LOCTEXT("AttackHeader", "ATTACK") : LOCTEXT("TakedownHeader", "TAKEDOWN"))
			.ToolTipText(FText::Format(LOCTEXT("PairHeaderTip", "Beat {0}: the directed takedown (doc 95). It is the last beat of this mark; its details and actions are here."), FText::FromString(Paired->Name)))
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Accent")))
		];
		Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 8.f))
		[
			SNew(SBorder)
			.BorderImage(&RowBrush)
			.Padding(FMargin(6.f, 4.f))
			[
				MakePairBlock(Mark, *Paired)
			]
		];
	}
	if (Mark.Index > 0 && Mark.Events.Num() > 0)
	{
		Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 8.f))[ MakeTraversalStatus(Mark, Traversal) ];
	}
	// Defect L2: the header was one 60-character line with no wrap ("BEATS (n)  -  what it does while waiting here, top to bottom"),
	// wider than the card. Short now; the explanation is its tooltip.
	Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 4.f))
	[
		SNew(STextBlock)
		.Text(FText::Format(LOCTEXT("BeatsHeader", "BEATS ({0})"), FText::AsNumber(Mark.Beats.Num())))
		.ToolTipText(LOCTEXT("BeatsHeaderTip", "What the character does while it waits here, top to bottom. Drag a beat's grip to reorder."))
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
	];
	if (Mark.Beats.Num() == 0)
	{
		Cards->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoBeats", "no beats - doesn't wait here"))
			.ToolTipText(LOCTEXT("NoBeatsTip", "No beats: the character does not wait here. Add one with + Beat."))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}
	for (const FTheatreRouteBeatView& Beat : Mark.Beats)
	{
		Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 2.f))[ MakeBeatRow(Mark, Beat) ];
	}
	// No scroller of its own any more: the whole card body scrolls (MakeMarkCard, defect L1) - a nested vertical scroll inside it would
	// size to its content and never scroll.
	return Cards;
}

// ---- traversal marks: Pass by / Arrive by (doc 89, lead AUTHORING CHANGE 2026-10-13) ----

namespace
{
	FString TabObstacleName(const FString& ObstaclePath)
	{
		int32 Slash = INDEX_NONE;
		return ObstaclePath.FindLastChar(TEXT('/'), Slash) ? ObstaclePath.Mid(Slash + 1) : ObstaclePath;
	}

	/** mantle = "Arrive by" (ends on the top); vault / hurdle = "Pass by" (a pass-through mark). */
	bool TabIsArriveKind(const FString& Kind)
	{
		return Kind == TEXT("mantle");
	}

	/** "Pass by: vault" / "Arrive by: climb / mantle" - the menu wording of a kind. */
	FString TabTraversalChoice(const FString& Kind)
	{
		return TabIsArriveKind(Kind) ? FString(TEXT("Arrive by: climb / mantle")) : FString::Printf(TEXT("Pass by: %s"), *Kind);
	}

	/** The solve preview's traversal for a mark, when it agrees with what the route holds (the preview lags an edit by a debounce): an
	 *  "auto" one only on a mark with no stored traversal, a "stored" one only on a mark with exactly one. Null otherwise - no preview
	 *  yet, source none, or a preview that has not caught up. */
	const FTheatreRouteTraversalPreview* TabPreviewTraversal(const FTheatreRouteMarkView& Mark)
	{
		const FTheatreRouteTraversalPreview& Preview = Mark.Traversal;
		if (!Preview.bPresent || Preview.bJump)
		{
			return nullptr; // (doc 91: a jump into this mark is shown on the card of the mark before - "Leave by")
		}
		if (Preview.Source == TEXT("auto"))
		{
			return Mark.Events.Num() == 0 ? &Preview : nullptr;
		}
		return (Preview.Source == TEXT("stored") && Mark.Events.Num() == 1) ? &Preview : nullptr;
	}

	/** "Arrive by: mantle (auto, ~100 cm onto box_1)": the automatic climb / mantle of a mark on top of an obstacle. */
	FString TabAutoSentence(const FTheatreRouteTraversalPreview& Auto)
	{
		const FString Verb = !Auto.ClassName.IsEmpty() ? Auto.ClassName : (!Auto.Kind.IsEmpty() ? Auto.Kind : FString(TEXT("climb / mantle")));
		const FString Rise = Auto.RiseCm.IsSet() ? FString::Printf(TEXT("~%d cm "), FMath::RoundToInt32(Auto.RiseCm.GetValue())) : FString();
		return FString::Printf(TEXT("Arrive by: %s (auto, %sonto %s)"), *Verb, *Rise, *TabObstacleName(Auto.ObstaclePath));
	}

	/** Doc 91 section 5: the "Leave by: jump / drop" lines on the card of the mark the character LEAVES, read from the NEXT mark's
	 *  preview (the jump is on the leg into it): the pill sentence, then its INVALID reason (red) or its amber lines. Null when the leg
	 *  out of this mark is not a jump. */
	TSharedPtr<SWidget> TabLeaveByLines(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark)
	{
		const FTheatreRouteMarkView* Next = V.Marks.IsValidIndex(Mark.Index + 1) ? &V.Marks[Mark.Index + 1] : nullptr;
		if (!Next || !Next->Traversal.bPresent || !Next->Traversal.bJump)
		{
			return nullptr;
		}
		const FTheatreRouteTraversalPreview& T = Next->Traversal;
		const FString How = T.Source == TEXT("stored") ? FString(TEXT("set")) : FString(TEXT("auto"));
		FString Sentence;
		if (T.JumpClass == TEXT("drop"))
		{
			Sentence = FString::Printf(TEXT("Leave by: drop (%s, %d cm down)"), *How, T.JumpDropCm.IsSet() ? FMath::RoundToInt32(T.JumpDropCm.GetValue()) : 0);
		}
		else if (T.JumpClass == TEXT("jump"))
		{
			Sentence = FString::Printf(TEXT("Leave by: jump (%s, %d cm gap)"), *How, T.JumpGapCm.IsSet() ? FMath::RoundToInt32(T.JumpGapCm.GetValue()) : 0);
		}
		else
		{
			Sentence = FString::Printf(TEXT("Leave by: jump (%s) - cannot be planned"), *How);
		}
		TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox);
		const auto AddLine = [&Lines](const FString& Text, const TCHAR* Colour, const FString& Tooltip = FString())
		{
			// Short on the card, the sentence in the tooltip (lead: "too verbose").
			const FString Short = TheatreBlockingCast::Shorten(Text, 44);
			Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Short))
				.ToolTipText(FText::FromString(Short == Text ? Tooltip : (Tooltip.IsEmpty() ? Text : Text + TEXT("\n") + Tooltip)))
				.AutoWrapText(true)
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(Colour))
			];
		};
		AddLine(Sentence, TEXT("Theatre.Colours.Accent"),
			FString::Printf(TEXT("The leg into %s is a %s: nothing walkable joins the two, so it is played automatically (doc 91). The arc is drawn in the viewport."),
				*Next->Name, T.JumpClass.IsEmpty() ? TEXT("jump") : *T.JumpClass));
		if (!T.bUsed && !T.IgnoredReason.IsEmpty())
		{
			AddLine(T.IgnoredReason, TEXT("Theatre.Colours.Destructive"),
				FString::Printf(TEXT("%s: the jump is INVALID and the leg is solved without it."), *T.IgnoredCode));
		}
		for (const FString& Warning : T.JumpWarnings)
		{
			AddLine(FString::Printf(TEXT("Warning: %s"), *Warning), TEXT("Theatre.Colours.Warning"));
		}
		return Lines;
	}

	/** The card's sentence: "Pass by: vault over box_1" / "Arrive by: climb onto box_1". A mantle names what the height plays once the
	 *  crossing measured it (climb above 150 cm, lead D4), else "climb / mantle". */
	FString TabTraversalSentence(const FTheatreRouteEventView& Event, const FTheatreRouteTraversalCheck& Check)
	{
		const FString Obstacle = TabObstacleName(Event.ObstaclePath);
		if (Event.Kind == TEXT("jump"))
		{
			return FString(TEXT("Arrive by: the jump from the mark before")); // doc 91: a stored jump; its verdict is on the mark before
		}
		if (TabIsArriveKind(Event.Kind))
		{
			const FString Verb = (Check.ClassName == TEXT("mantle") || Check.ClassName == TEXT("climb")) ? Check.ClassName : FString(TEXT("climb / mantle"));
			return FString::Printf(TEXT("Arrive by: %s onto %s"), *Verb, *Obstacle);
		}
		return FString::Printf(TEXT("Pass by: %s over %s"), *Event.Kind, *Obstacle);
	}
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeTraversalPill(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Check)
{
	const FString MarkName = Mark.Name;
	const FTheatreRouteEventView* Event = Mark.Events.Num() == 1 ? &Mark.Events[0] : nullptr;
	const bool bSeveral = Mark.Events.Num() > 1;
	const FTheatreRouteTraversalPreview* Preview = TabPreviewTraversal(Mark);
	// A mark on top of an obstacle plays its climb / mantle by itself (nothing stored); a stored traversal is an override of that.
	const bool bAuto = Preview && Preview->Source == TEXT("auto");
	const FString CurrentKind = Event ? Event->Kind : (bAuto ? Preview->Kind : FString());

	FText Label;
	if (bSeveral)
	{
		Label = FText::Format(LOCTEXT("TraversalSeveral", "{0} traversals (old)"), FText::AsNumber(Mark.Events.Num()));
	}
	else if (Event)
	{
		Label = FText::Format(LOCTEXT("TraversalSet", "{0} (set)"), FText::FromString(TabTraversalSentence(*Event, Check)));
	}
	else if (bAuto)
	{
		Label = FText::FromString(TabAutoSentence(*Preview));
	}
	else
	{
		Label = LOCTEXT("TraversalWalk", "Pass by / Arrive by: walk");
	}

	const UTheatreRouteEditService* KindSource = UTheatreRouteEditService::Get();
	const bool bKindsLoaded = KindSource && KindSource->AreEventKindsLoaded();
	const FString KindsError = KindSource ? KindSource->GetEventKindsError() : FString();

	TArray<FMenuItem> Items;
	if (Event)
	{
		FMenuItem BackToAuto;
		BackToAuto.Label = LOCTEXT("TraversalBackToAuto", "back to auto");
		BackToAuto.Tooltip = (Preview && Preview->bDetectedClimb)
			? FText::Format(LOCTEXT("TraversalBackToAutoClimbTip", "Removes the stored traversal: {0} is on top of an obstacle, so the climb / mantle plays by itself again (one undo step)."), FText::FromString(MarkName))
			: FText::Format(LOCTEXT("TraversalBackToAutoTip", "Removes the stored traversal: the character walks to {0} on its own, around anything in the way (one undo step)."), FText::FromString(MarkName));
		BackToAuto.Action = [this, MarkName, EventName = Event->Name]() { RemoveTraversal(MarkName, EventName); };
		Items.Add(MoveTemp(BackToAuto));
	}
	else if (!bAuto)
	{
		FMenuItem Walk;
		Walk.Label = LOCTEXT("TraversalWalkItem", "walk");
		Walk.bChecked = Mark.Events.Num() == 0;
		Walk.bEnabled = !bSeveral;
		Walk.Tooltip = bSeveral
			? LOCTEXT("TraversalWalkSeveralTip", "This mark carries several traversals from the earlier + Event menu: remove them one by one below.")
			: FText::Format(LOCTEXT("TraversalWalkTip", "No traversal: the character just walks to {0}."), FText::FromString(MarkName));
		Items.Add(MoveTemp(Walk));
	}
	for (const TCHAR* KindName : { TEXT("vault"), TEXT("hurdle"), TEXT("mantle") })
	{
		const FString Kind = KindName;
		if (bAuto && !TabIsArriveKind(Kind))
		{
			continue; // the override of an automatic climb is a mantle / climb; walking is not a way onto the top
		}
		const FTheatreRouteEventKind* Registry = FindEventKind(Kind);
		const bool bCurrent = Event && Event->Kind == Kind;
		FMenuItem Item;
		Item.bChecked = bCurrent;
		Item.Label = FText::FromString(TabTraversalChoice(Kind));
		if (Registry && !Registry->bBakeable)
		{
			Item.Label = FText::Format(LOCTEXT("TraversalNoBake", "{0}  (won't bake yet)"), Item.Label);
		}
		FText Tip = TabIsArriveKind(Kind)
			? FText::Format(LOCTEXT("TraversalArriveTip", "{0} stands ON TOP of an obstacle: the character mantles up onto it (a climb when the obstacle is taller than 150 cm)."), FText::FromString(MarkName))
			: FText::Format(LOCTEXT("TraversalPassTip", "{0} is ON an obstacle the character passes over with a {1}, landing toward the next mark."), FText::FromString(MarkName), FText::FromString(Kind));
		if (bCurrent)
		{
			Tip = FText::Format(LOCTEXT("TraversalRepinTip", "{0}\nChosen again: re-pins the crossing to where the marks are now."), Tip);
		}
		else if (bAuto)
		{
			Tip = FText::Format(LOCTEXT("TraversalOverrideTip", "{0}\nStores it on the route: it then overrides the automatic climb."), Tip);
		}
		else if (!Event)
		{
			Tip = FText::Format(LOCTEXT("TraversalPickTip", "{0}\nThen click the obstacle in the viewport."), Tip);
		}
		Item.bEnabled = !bSeveral;
		if (bSeveral)
		{
			Tip = LOCTEXT("TraversalSeveralTip", "This mark carries several traversals from the earlier + Event menu: remove them one by one below first.");
		}
		else if (!bKindsLoaded)
		{
			Item.bEnabled = false;
			Tip = LOCTEXT("TraversalKindsLoading", "Reading the traversal kinds from the direction registry...");
		}
		else if (!KindsError.IsEmpty())
		{
			Item.bEnabled = false;
			Tip = FText::Format(LOCTEXT("TraversalKindsFailed", "The traversal kinds could not be read: {0}"), FText::FromString(KindsError));
		}
		else if (!Registry)
		{
			Item.bEnabled = false;
			Tip = FText::Format(LOCTEXT("TraversalKindMissing", "The direction registry does not list '{0}'."), FText::FromString(Kind));
		}
		else if (!Registry->bAvailable)
		{
			Item.bEnabled = false;
			Tip = FText::FromString(Registry->DisabledReason.IsEmpty() ? TEXT("Not available in the direction registry.") : Registry->DisabledReason);
		}
		else if (!Registry->bBakeable)
		{
			Tip = FText::Format(LOCTEXT("TraversalNoBakeTip", "{0}\nStored in the route, but bakes can't play it yet: {1}"), Tip,
				FText::FromString(Registry->BakeNote.IsEmpty() ? TEXT("no reason given") : Registry->BakeNote));
		}
		Item.Tooltip = Tip;
		Item.Action = [this, MarkName, Kind]() { SetTraversal(MarkName, Kind, /*bPickObstacle*/ false); };
		Items.Add(MoveTemp(Item));
	}
	if (Event || bAuto)
	{
		FMenuItem Repick;
		Repick.Label = LOCTEXT("TraversalRepick", "Pick another obstacle...");
		Repick.Tooltip = FText::Format(LOCTEXT("TraversalRepickTip", "Click a different obstacle in the viewport for {0}; the kind stays {1}."), FText::FromString(MarkName), FText::FromString(CurrentKind));
		Repick.Action = [this, MarkName, CurrentKind]() { SetTraversal(MarkName, CurrentKind, /*bPickObstacle*/ true); };
		Items.Add(MoveTemp(Repick));
	}

	return MakeMenuPill(Label,
		bAuto
			? FText::Format(LOCTEXT("TraversalAutoPillTip", "{0} is on top of an obstacle, so the character climbs / mantles onto it by itself (nothing is stored). Open the menu to override it."), FText::FromString(MarkName))
			: FText::Format(LOCTEXT("TraversalPillTip", "How the character gets to {0}: by default it walks (around anything in the way). Choose to pass over the obstacle the mark is on (vault / hurdle), or to arrive on top of it (climb / mantle)."), FText::FromString(MarkName)),
		MoveTemp(Items), true, /*bLarge*/ false); // tray round 2: a small pill in the card's compact row
}

TSharedPtr<SWidget> STheatreBlockingActorTab::MakeTraversalNotes(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Check)
{
	const FString MarkName = Mark.Name;
	const FTheatreRouteTraversalPreview* Preview = TabPreviewTraversal(Mark);
	TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox);
	bool bAny = false;
	// Short on the card, the sentence in the tooltip (lead: "too verbose"; TheatreBlockingCast::Shorten).
	const auto AddLine = [&Lines, &bAny](const FText& Text, const TCHAR* Colour, const FText& Tooltip = FText::GetEmpty())
	{
		bAny = true;
		const FString Full = Text.ToString();
		const FString Short = TheatreBlockingCast::Shorten(Full, 44);
		Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Short))
			.ToolTipText(Short == Full ? Tooltip : (Tooltip.IsEmpty() ? Text : FText::Format(LOCTEXT("NoteTipFull", "{0}\n{1}"), Text, Tooltip)))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(Colour))
		];
	};

	// Why a stored / automatic traversal is not played (the preview's own sentence, e.g. "no climb-down"). A stored traversal the
	// crossing check below already judged INVALID in the same words is not repeated.
	if (Preview && !Preview->bUsed && !Preview->IgnoredReason.IsEmpty() && !(Check.bEvaluated && !Check.bValid && Check.Reason == Preview->IgnoredReason))
	{
		AddLine(FText::FromString(Preview->IgnoredReason), TEXT("Theatre.Colours.Destructive"),
			FText::FromString(FString::Printf(TEXT("%s: this traversal is ignored and the leg is solved without it."), *Preview->IgnoredCode)));
	}

	// Guideline breaches (lead 2026-10-13: sizes are "a guideline and not a rule"): amber; they never stop the traversal.
	TArray<FString> Warnings = Check.Warnings;
	if (Preview && Preview->Source == TEXT("auto"))
	{
		Warnings.Append(Preview->Warnings);
	}
	for (const FString& Warning : Warnings)
	{
		AddLine(FText::Format(LOCTEXT("TraversalWarning", "Warning: {0}"), FText::FromString(Warning)), TEXT("Theatre.Colours.Warning"));
	}

	// Doc 94 S7 (lead 2026-10-23): a STOP / GOAL whose arrival is carried far past it by the jump / drop / clip into it. From the solve
	// preview, so it is here before any bake.
	if (!Mark.Traversal.LandingNote.IsEmpty())
	{
		AddLine(FText::Format(LOCTEXT("LandingCarriedNote", "Warning: {0}"), FText::FromString(Mark.Traversal.LandingNote)), TEXT("Theatre.Colours.Warning"),
			LOCTEXT("LandingCarriedNoteTip", "The jump / drop / climb into this mark lands well away from it, and a STOP or GOAL arrives where the character lands (no walk back). Either set the leg into this mark to walk, or move the mark to where it lands."));
	}

	// A vault in the way of the leg into this mark (DETECT AND SUGGEST): the take keeps walking around until it is accepted.
	if (Mark.Traversal.bSuggested)
	{
		const FTheatreRouteTraversalPreview& Suggestion = Mark.Traversal;
		const FString Obstacle = TabObstacleName(Suggestion.SuggestionObstaclePath);
		const FText Detour = Suggestion.SuggestionDetourCm.IsSet()
			? FText::Format(LOCTEXT("VaultDetour", " (walk-around +{0} m)"), FText::AsNumber(FMath::RoundToDouble(Suggestion.SuggestionDetourCm.GetValue() / 10.0) / 10.0))
			: FText::GetEmpty();
		AddLine(FText::Format(LOCTEXT("VaultAvailable", "vault available: {0} in the way{1}"), FText::FromString(Obstacle), Detour), TEXT("Theatre.Colours.TextSecondary"));

		TSharedRef<SWrapBox> Offers = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
		for (const TCHAR* KindName : { TEXT("vault"), TEXT("hurdle") })
		{
			const FString Kind = KindName;
			const FTheatreRouteEventKind* Registry = FindEventKind(Kind);
			const bool bOffered = Registry && Registry->bAvailable;
			if (Kind == TEXT("hurdle") && !bOffered)
			{
				continue; // the vault is the detector's suggestion; a hurdle is offered beside it only when the registry allows one
			}
			FText Tip = FText::Format(LOCTEXT("AcceptTraversalTip", "Pass over {0} with a {1} instead of walking around: adds a mark on it and stores the traversal (one undo step; Ctrl+Z removes both). Not accepted, the character walks around."),
				FText::FromString(Obstacle), FText::FromString(Kind));
			if (!bOffered)
			{
				Tip = Registry ? FText::FromString(Registry->DisabledReason.IsEmpty() ? TEXT("Not available in the direction registry.") : Registry->DisabledReason)
					: LOCTEXT("AcceptKindsLoading", "The traversal kinds have not been read from the direction registry yet.");
			}
			else if (!Registry->bBakeable)
			{
				Tip = FText::Format(LOCTEXT("AcceptNoBakeTip", "{0}\nStored in the route, but bakes can't play it yet: {1}"), Tip,
					FText::FromString(Registry->BakeNote.IsEmpty() ? TEXT("no reason given") : Registry->BakeNote));
			}
			Offers->AddSlot()
			[
				MakePill(Kind == TEXT("vault") ? LOCTEXT("AcceptVault", "Accept") : LOCTEXT("AcceptHurdle", "Hurdle"), Tip,
					[MarkName, Kind]()
					{
						if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
						{
							S->SubmitSuggestedTraversal(MarkName, Kind);
						}
					}, bOffered)
			];
		}
		Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))[ Offers ];
	}
	if (!bAny)
	{
		return nullptr;
	}
	return Lines;
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeTraversalStatus(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Check)
{
	if (Mark.Events.Num() == 0)
	{
		return SNullWidget::NullWidget;
	}
	const FString MarkName = Mark.Name;
	TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox);
	auto AddLine = [&Lines](const FText& Text, const TCHAR* Colour, const FText& Tooltip = FText::GetEmpty())
	{
		// Short on the card, the sentence in the tooltip (lead: "too verbose").
		const FString Full = Text.ToString();
		const FString Short = TheatreBlockingCast::Shorten(Full, 44);
		Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Short))
			.ToolTipText(Short == Full ? Tooltip : (Tooltip.IsEmpty() ? Text : FText::Format(LOCTEXT("StatusTipFull", "{0}\n{1}"), Text, Tooltip)))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(Colour))
		];
	};

	if (Mark.Events.Num() > 1)
	{
		// Only the earlier "+ Event" menu (or an outside edit) can leave several on one mark; the tray authors one. Read-only, each
		// removable on its own (one undo step each), never guessed into one.
		AddLine(FText::Format(LOCTEXT("TraversalSeveralNote", "{0} traversals on the leg into {1} (written by the earlier + Event menu). A mark carries one: remove the extras."),
			FText::AsNumber(Mark.Events.Num()), FText::FromString(MarkName)), TEXT("Theatre.Colours.Warning"));
		for (const FTheatreRouteEventView& E : Mark.Events)
		{
			Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(TEXT("%s over %s (%s)"), *E.Kind, *TabObstacleName(E.ObstaclePath), *E.Name)))
					.ToolTipText(FText::FromString(E.ObstaclePath))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Font(TabFont(TEXT("Theatre.Font.Small")))
					.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
				[
					MakePill(LOCTEXT("TraversalRemoveOld", "Remove"), LOCTEXT("TraversalRemoveOldTip", "Remove this traversal. Ctrl+Z brings it back."),
						[this, MarkName, EventName = E.Name]() { RemoveTraversal(MarkName, EventName); }, true, false, false, true)
				]
			];
		}
	}
	else
	{
		const FTheatreRouteEventView& Event = Mark.Events[0];
		const FString ObstaclePath = Event.ObstaclePath;

		// The obstacle prim is not on the stage (deleted, renamed, or never there): stored, but nothing to cross.
		Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Visibility_Lambda([ObstaclePath]()
			{
				const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
				return (S && !S->IsPrimOnStage(ObstaclePath)) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text(FText::Format(LOCTEXT("TraversalObstacleMissingShort", "obstacle missing: {0}"), FText::FromString(TabObstacleName(ObstaclePath))))
			.ToolTipText(FText::Format(LOCTEXT("TraversalObstacleMissing", "Obstacle missing: {0} is not on the stage. Pick another obstacle, or choose back to auto."), FText::FromString(ObstaclePath)))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Destructive")))
		];

		// The crossing's verdict, in its own words.
		const FText CodeTip = Check.Code.IsEmpty() ? FText::GetEmpty() : FText::FromString(FString::Printf(TEXT("%s: %s"), *Check.Code, *Check.Reason));
		if (!Event.bPinned)
		{
			AddLine(LOCTEXT("TraversalUnpinned", "Read-only: not pinned (written by the earlier + Event menu). Re-pick to pin: choose the option again in the menu above."),
				TEXT("Theatre.Colours.Warning"));
		}
		else if (!Check.bEvaluated)
		{
			AddLine(FText::Format(LOCTEXT("TraversalNotChecked", "Not checked: {0}"), FText::FromString(Check.Reason)), TEXT("Theatre.Colours.Warning"));
		}
		else if (Check.bValid)
		{
			AddLine(FText::Format(LOCTEXT("TraversalValid", "Crossing OK: plays a {0} over a {1} cm obstacle."),
				FText::FromString(Check.ClassName), FText::AsNumber(FMath::RoundToInt(Check.HeightCm.Get(0.0)))), TEXT("Theatre.Colours.TextSecondary"));
		}
		else
		{
			FString Reason = Check.Reason;
			if (Check.Code == TEXT("PIN_STALE"))
			{
				Reason += TEXT(" (choose the option again to re-pin)");
			}
			AddLine(FText::Format(LOCTEXT("TraversalInvalid", "INVALID {0}: {1}"), FText::FromString(Check.Code), FText::FromString(Reason)), TEXT("Theatre.Colours.Destructive"), CodeTip);
		}
		if (Check.HeightCm.IsSet() && !Check.bValid)
		{
			AddLine(FText::Format(LOCTEXT("TraversalHeight", "obstacle height {0} cm{1}"), FText::AsNumber(FMath::RoundToInt(Check.HeightCm.GetValue())),
				Check.ClassName.IsEmpty() ? FText::GetEmpty() : FText::FromString(FString::Printf(TEXT(" - plays a %s"), *Check.ClassName))), TEXT("Theatre.Colours.TextMuted"));
		}

		// The bake's verdict on this kind, from the registry read at run time.
		if (const FTheatreRouteEventKind* Kind = FindEventKind(Event.Kind))
		{
			if (!Kind->bBakeable)
			{
				AddLine(FText::Format(LOCTEXT("TraversalNoBakeLine", "won't bake yet: {0}"), FText::FromString(Kind->BakeNote.IsEmpty() ? TEXT("no reason given") : Kind->BakeNote)),
					TEXT("Theatre.Colours.Warning"));
			}
		}
	}

	return SNew(SBorder)
		.BorderImage(&RowBrush)
		.Padding(FMargin(8.f, 4.f))
		[
			Lines
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeBeatRow(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat)
{
	const FString MarkName = Mark.Name;
	const FString BeatName = Beat.Name;
	// Doc 95: a `paired` beat is a takedown (victim) or an attack (attacker); its length is the clip's, and theatre_py refuses length /
	// elastic / until-shot-end on it, so those fields are not offered.
	const bool bPaired = Beat.Kind == TEXT("paired");
	FString KindLabel = Beat.Kind;
	if (bPaired)
	{
		const TheatreBlockingPair::FAuthored Pair = TheatreBlockingPair::AuthoredOf(Beat);
		KindLabel = Pair.IsVictim() ? TEXT("takedown") : (Pair.IsAttacker() ? TEXT("attack") : TEXT("paired"));
	}

	// Line 1: kind, name, length, delete.
	TSharedRef<SHorizontalBox> Line1 = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(KindLabel))
			.Font(TabFont(TEXT("Theatre.Font.Label")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(BeatName))
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	if (bPaired)
	{
		Line1->AddSlot().FillWidth(1.f)[ SNullWidget::NullWidget ];
	}
	else
	{
		Line1->AddSlot().FillWidth(1.f).VAlign(VAlign_Center).HAlign(HAlign_Right).Padding(FMargin(8.f, 0.f, 8.f, 0.f))
		[
			MakeLabeled(LOCTEXT("BeatLen", "length"),
				MakeTextField(Beat.DurationSeconds.IsSet() ? FormatNumber(Beat.DurationSeconds.GetValue()) : FString(), LOCTEXT("BeatLenHint", "natural"), 56.f,
					[this, MarkName, BeatName](const FString& T) { CommitBeatDuration(MarkName, BeatName, T); }))
		];
	}
	Line1->AddSlot().AutoWidth().VAlign(VAlign_Center)
	[
		MakePill(LOCTEXT("DeleteBeat", "Delete"), LOCTEXT("DeleteBeatTip", "Delete this beat. Ctrl+Z brings it back."), [this, MarkName, BeatName]() { DeleteBeat(MarkName, BeatName); }, true, false, false, true)
	];
	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			Line1
		];

	// Line 2: the kind's key value (turn amount / look target / seat), only for kinds that have one. 2026-11-11: a fall's "already down"
	// pill, only where it is offered (a fall on START, or one already set so it can be cleared) - every other fall row is unchanged.
	if (Beat.Kind == TEXT("turn") || Beat.Kind == TEXT("lookAt") || Beat.Kind == TEXT("sitOn")
		|| (Beat.Kind == TEXT("fall") && (Mark.Index == 0 || Beat.bAlreadyDown)))
	{
		Content->AddSlot().AutoHeight().Padding(FMargin(0.f, 3.f, 0.f, 0.f))[ MakeBeatKeyValue(Mark, Beat) ];
	}
	if (bPaired)
	{
		// Tray round 2 (1c): the block itself sits at the top of the card (MakeBeatStack); here one line, the takedown's short title.
		Content->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text_Lambda([MarkName, BeatName]() -> FText
			{
				const TArray<TheatreBlockingPair::FLine> Lines = TabPairCardLines(MarkName, BeatName);
				return FText::FromString(Lines.Num() > 0 ? Lines[0].Text : FString(TEXT("takedown")));
			})
			.ToolTipText(LOCTEXT("PairRowAboveTip", "The takedown's details and actions are at the top of this card."))
			.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}

	// Start / length inside the mark's stay: from the solve preview, SHOWN only when it reports them.
	Content->AddSlot().AutoHeight()
	[
		SNew(STextBlock)
		.Visibility_Lambda([MarkName, BeatName]()
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			return (B && (B->OffsetSeconds.IsSet() || B->PreviewDurationSeconds.IsSet() || B->bPreviewAfterGetUp)) ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.Text_Lambda([MarkName, BeatName]() -> FText
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			if (!B || !S)
			{
				return FText::GetEmpty();
			}
			FString Line;
			if (B->bPreviewAfterGetUp)
			{
				// Doc 95 "As built (beats after a get-up)": it starts when the get-up ends - known only when recorded; "about" is the preview's
				// display-only estimate (approx_offset_seconds).
				Line += B->PreviewApproxOffsetSeconds.IsSet() ? FString::Printf(TEXT("after the get-up (about +%.0fs)"), B->PreviewApproxOffsetSeconds.GetValue())
					: FString(TEXT("after the get-up"));
			}
			else if (B->OffsetSeconds.IsSet())
			{
				Line += FString::Printf(TEXT("starts +%.1fs"), B->OffsetSeconds.GetValue());
			}
			if (B->PreviewDurationSeconds.IsSet())
			{
				Line += FString::Printf(TEXT("%slasts %.1fs"), Line.IsEmpty() ? TEXT("") : TEXT(", "), B->PreviewDurationSeconds.GetValue());
			}
			if (S->GetView().bPreviewStale)
			{
				Line += TEXT(" (stale)");
			}
			return FText::FromString(Line);
		})
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
	];

	// The preview's verdict on this beat and the planner's refusal-to-bake reason for a disabled kind. "modeled" (timed normally) is the
	// common case and says nothing to a director, so it is not shown (main agent 2026-10-25, lead: "too verbose"); "partial" / "ignored"
	// are shown in plain words. Hidden when there is nothing to say; the full verdict is always the tooltip.
	Content->AddSlot().AutoHeight()
	[
		SNew(STextBlock)
		.Visibility_Lambda([MarkName, BeatName]()
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			const bool bVerdict = B && !B->Status.IsEmpty() && B->Status != TEXT("modeled");
			return (B && (bVerdict || !B->DisabledReason.IsEmpty())) ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.Text_Lambda([MarkName, BeatName]() -> FText
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			if (!B)
			{
				return FText::GetEmpty();
			}
			FString Line;
			if (!B->Status.IsEmpty() && B->Status != TEXT("modeled"))
			{
				Line = B->Status == TEXT("partial") ? FString(TEXT("timing estimated"))
					: B->Status == TEXT("ignored") ? FString(TEXT("not timed")) : B->Status;
				if (!B->StatusReason.IsEmpty())
				{
					Line += TEXT(": ") + B->StatusReason;
				}
			}
			if (!B->DisabledReason.IsEmpty())
			{
				Line += (Line.IsEmpty() ? TEXT("") : TEXT("  |  ")) + FString(TEXT("not baked: ")) + B->DisabledReason;
			}
			return FText::FromString(TheatreBlockingCast::Shorten(Line, 44)); // the full line is the tooltip (lead: "too verbose")
		})
		.ToolTipText_Lambda([MarkName, BeatName]() -> FText
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			if (!B)
			{
				return FText::GetEmpty();
			}
			FString Line = B->Status.IsEmpty() ? FString() : (B->StatusReason.IsEmpty() ? B->Status : B->Status + TEXT(": ") + B->StatusReason);
			if (!B->DisabledReason.IsEmpty())
			{
				Line += (Line.IsEmpty() ? TEXT("") : TEXT("\n")) + FString(TEXT("not baked: ")) + B->DisabledReason;
			}
			return FText::FromString(Line);
		})
		.AutoWrapText(true)
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity_Lambda([MarkName, BeatName]() -> FSlateColor
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			const bool bWarn = B && (B->Status == TEXT("partial") || B->Status == TEXT("ignored") || !B->DisabledReason.IsEmpty());
			return TabColour(bWarn ? TEXT("Theatre.Colours.Warning") : TEXT("Theatre.Colours.TextMuted"));
		})
	];

	// Advanced (collapsed): provider, variant, elastic, until-shot-end. A marker shows when any of them is set. Not on a paired beat: its
	// variant is the picker's catalogue id, and elastic / until-shot-end are refused on it.
	const FString Key = BeatKey(MarkName, BeatName);
	const bool bOpen = AdvancedOpen.Contains(Key) && !bPaired;
	const bool bAnySet = !Beat.Provider.IsEmpty() || !Beat.Variant.IsEmpty() || Beat.bElastic || Beat.bUntilShotEnd;
	if (!bPaired)
	{
	Content->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))
	[
		SNew(SButton)
		.ButtonStyle(&FlatStyle)
		.ContentPadding(FMargin(4.f, 1.f))
		.IsFocusable(false)
		.HAlign(HAlign_Left)
		.ToolTipText(LOCTEXT("AdvancedTip", "Provider, variant, elastic and until-shot-end: rarely needed"))
		.OnClicked_Lambda([this, Key, bOpen]()
		{
			if (bOpen) { AdvancedOpen.Remove(Key); } else { AdvancedOpen.Add(Key); }
			RequestRebuild();
			return FReply::Handled();
		})
		[
			// The drop-down pill's chevron: down when open, the same icon turned -90 deg (pointing right) when closed.
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 4.f, 0.f))
			[
				STheatreDropDownPill::MakeChevron(TabColour(bAnySet ? TEXT("Theatre.Colours.Accent") : TEXT("Theatre.Colours.TextMuted")),
					STheatreDropDownPill::ChevronSizeFor(false), bOpen ? 0.f : -90.f)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("AdvancedLabel", "Advanced{0}"), bAnySet ? FText::FromString(TEXT(" *")) : FText::GetEmpty()))
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(bAnySet ? TEXT("Theatre.Colours.Accent") : TEXT("Theatre.Colours.TextMuted")))
			]
		]
	];
	}
	if (bOpen)
	{
		Content->AddSlot().AutoHeight().Padding(FMargin(4.f, 2.f, 0.f, 2.f))[ MakeBeatAdvanced(Mark, Beat) ];
	}

	return SNew(SRouteBeatRow)
		.MarkName(MarkName)
		.BeatName(BeatName)
		.Label(FString::Printf(TEXT("%s %s"), *KindLabel, *BeatName))
		.RowBrush(&RowBrush)
		.OnDropped(FOnBeatRowDropped::CreateLambda([this, MarkName](const FString& Dragged, const FString& Target, bool bAfter) { ReorderBeat(MarkName, Dragged, Target, bAfter); }))
		[
			Content
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeBeatKeyValue(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat)
{
	const FString MarkName = Mark.Name;
	const FString BeatName = Beat.Name;
	const FTheatreRouteBeatView BeatCopy = Beat;

	TSharedRef<SWrapBox> Fields = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 3.f));

	if (Beat.Kind == TEXT("turn"))
	{
		const FString Key = BeatKey(MarkName, BeatName);
		int32 Mode = 0;
		if (const int32* Overridden = TurnModeUI.Find(Key))
		{
			Mode = *Overridden;
		}
		else if (Beat.FaceDirection.IsSet())
		{
			Mode = 1;
		}
		else if (!Beat.Target.IsEmpty())
		{
			Mode = 2;
		}

		TArray<FMenuItem> Modes;
		const TCHAR* ModeNames[3] = { TEXT("degrees (+ = right)"), TEXT("face direction"), TEXT("face a target") };
		const TCHAR* ModeShort[3] = { TEXT("degrees"), TEXT("face dir"), TEXT("target") };
		for (int32 M = 0; M < 3; ++M)
		{
			FMenuItem Item;
			Item.Label = FText::FromString(ModeNames[M]);
			Item.bChecked = M == Mode;
			Item.Action = [this, Key, M]() { TurnModeUI.Add(Key, M); RequestRebuild(); };
			Modes.Add(MoveTemp(Item));
		}
		FString Value;
		FText Hint;
		if (Mode == 0)
		{
			Value = Beat.TurnDegrees.IsSet() ? FormatNumber(Beat.TurnDegrees.GetValue()) : FString();
			Hint = LOCTEXT("TurnDegHint", "degrees");
		}
		else if (Mode == 1)
		{
			Value = Beat.FaceDirection.IsSet() ? FString::Printf(TEXT("%s %s"), *FormatNumber(Beat.FaceDirection->X), *FormatNumber(Beat.FaceDirection->Y)) : FString();
			Hint = LOCTEXT("TurnFaceHint", "x y");
		}
		else
		{
			Value = Beat.Target;
			Hint = LOCTEXT("TurnTargetHint", "prim path or place:<id>");
		}
		Fields->AddSlot()
		[
			MakeMenuPill(FText::FromString(ModeShort[Mode]), LOCTEXT("TurnModeTip", "How this turn is specified. Entering a value switches the beat to this mode."), MoveTemp(Modes))
		];
		Fields->AddSlot()
		[
			MakeTextField(Value, Hint, Mode == 2 ? 150.f : 80.f, [this, MarkName, BeatCopy, Mode](const FString& T) { CommitTurn(MarkName, BeatCopy, Mode, T); })
		];
		// Doc 103: "on arrival" - offered on the first beat of a mark after START (or wherever it is already set, so it can be cleared).
		if ((Mark.Index > 0 && Mark.Beats.Num() > 0 && Mark.Beats[0].Name == BeatName) || Beat.bOnArrival)
		{
			Fields->AddSlot()
			[
				MakePill(LOCTEXT("BeatOnArrival", "on arrival"),
					LOCTEXT("BeatOnArrivalTip", "Turn on arrival: start turning toward this facing while still walking in (over the last part of the walk, up to the whole turn), instead of stopping and then turning in place. Only the first beat of a mark after START."),
					[this, MarkName, BeatName, bOn = Beat.bOnArrival]() { ToggleBeatFlag(MarkName, BeatName, TEXT("on_arrival"), !bOn); }, true, Beat.bOnArrival)
			];
		}
		// Doc 95 "As built (beats after a get-up)": a turn after a victim's get-up may face only the attacker tied to that takedown (PAIR_AFTER_TARGET
		// otherwise) - offered as one pill per tied attacker; one set_route_beat (target = its prim), one Ctrl+Z.
		const FTheatreRouteBeatView* Takedown = nullptr;
		for (const FTheatreRouteBeatView& Other : Mark.Beats)
		{
			if (Other.Name == BeatName)
			{
				break;
			}
			Takedown = Other.Kind == TEXT("paired") ? &Other : Takedown;
		}
		const TheatreBlockingPair::FAuthored Pair = Takedown ? TheatreBlockingPair::AuthoredOf(*Takedown) : TheatreBlockingPair::FAuthored();
		if (Pair.IsVictim() && Pair.GetsUp())
		{
			for (const TheatreBlockingPair::FPartner& Attacker : Pair.FollowedBy)
			{
				if (Attacker.PrimPath.IsEmpty())
				{
					continue;
				}
				const FString Who = Attacker.Character.IsEmpty() ? FPaths::GetCleanFilename(Attacker.PrimPath) : Attacker.Character;
				Fields->AddSlot()
				[
					MakePill(FText::Format(LOCTEXT("TurnFaceAttacker", "face {0}"), FText::FromString(Who)),
						FText::Format(LOCTEXT("TurnFaceAttackerTip", "After the get-up, turn to face where {0} ends its strike (worked out from the takedown itself when you record)."), FText::FromString(Who)),
						[this, MarkName, BeatCopy, Prim = Attacker.PrimPath]() { CommitTurn(MarkName, BeatCopy, 2, Prim); }, true, Beat.Target == Attacker.PrimPath)
				];
			}
		}
	}
	else if (Beat.Kind == TEXT("fall"))
	{
		// 2026-11-11 "already down": offered on a fall on START (or wherever it is already set, so it can be cleared). Valid only as the one beat
		// of a take's lone START mark - anywhere else the take reads INVALID (FALL_ALREADY_DOWN_NOT_START), never refused here.
		if (Mark.Index == 0 || Beat.bAlreadyDown)
		{
			Fields->AddSlot()
			[
				MakePill(LOCTEXT("BeatAlreadyDown", "already down"),
					LOCTEXT("BeatAlreadyDownTip", "Already down: the character is lying on the ground from the shot's first frame (the fall happens before the shot starts). Works only when the fall is the only beat on the START mark of a take with no other marks."),
					[this, MarkName, BeatName, bOn = Beat.bAlreadyDown]() { ToggleBeatFlag(MarkName, BeatName, TEXT("already_down"), !bOn); }, true, Beat.bAlreadyDown)
			];
		}
	}
	else if (Beat.Kind == TEXT("lookAt"))
	{
		Fields->AddSlot()
		[
			MakeLabeled(LOCTEXT("BeatTarget", "target"),
				MakeTextField(Beat.Target, LOCTEXT("BeatTargetHint", "prim path or place:<id>"), 170.f,
					[this, MarkName, BeatName](const FString& T) { CommitBeatText(MarkName, BeatName, TEXT("target"), T); }))
		];
	}
	else if (Beat.Kind == TEXT("sitOn"))
	{
		Fields->AddSlot()
		[
			SNew(STextBlock)
			.Text(FText::FromString(FString::Printf(TEXT("seat %s slot %d"), *Beat.PlaceRef, Beat.PlaceSlot.IsSet() ? Beat.PlaceSlot.GetValue() : 0)))
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
		];
	}
	return Fields;
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeBeatAdvanced(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat)
{
	const FString MarkName = Mark.Name;
	const FString BeatName = Beat.Name;

	TSharedRef<SWrapBox> Fields = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8.f, 3.f));
	Fields->AddSlot()
	[
		MakeLabeled(LOCTEXT("BeatProvider", "provider"),
			MakeTextField(Beat.Provider, LOCTEXT("BeatProviderHint", "auto"), 84.f,
				[this, MarkName, BeatName](const FString& T) { CommitBeatText(MarkName, BeatName, TEXT("provider"), T); }))
	];
	Fields->AddSlot()
	[
		MakeLabeled(LOCTEXT("BeatVariant", "variant"),
			MakeTextField(Beat.Variant, LOCTEXT("BeatVariantHint", "auto"), 84.f,
				[this, MarkName, BeatName](const FString& T) { CommitBeatText(MarkName, BeatName, TEXT("variant"), T); }))
	];
	Fields->AddSlot()
	[
		MakePill(LOCTEXT("BeatElastic", "elastic"), LOCTEXT("BeatElasticTip", "Absorbs slack when the leg or other beats are timed (slack is split in proportion to authored lengths)"),
			[this, MarkName, BeatName, bOn = Beat.bElastic]() { ToggleBeatFlag(MarkName, BeatName, TEXT("elastic"), !bOn); }, true, Beat.bElastic)
	];
	Fields->AddSlot()
	[
		MakePill(LOCTEXT("BeatUntilEnd", "until shot end"), LOCTEXT("BeatUntilEndTip", "Runs through the end of the shot. Valid only on the final beat of the GOAL mark; anything else is refused."),
			[this, MarkName, BeatName, bOn = Beat.bUntilShotEnd]() { ToggleBeatFlag(MarkName, BeatName, TEXT("until_shot_end"), !bOn); }, true, Beat.bUntilShotEnd)
	];
	return Fields;
}

// =========================================================================================================
// Edits: each builds ONE kwargs object and calls the service once
// =========================================================================================================

void STheatreBlockingActorTab::Submit(const TCHAR* Cmd, const TSharedRef<FJsonObject>& Kwargs, const FText& Label) const
{
	if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
	{
		// Doc 95 C3: read BEFORE the edit (the edit may run synchronously and replace the view). Any edit of a take with a paired beat can
		// change its PAIR_* problems (an added beat after it = PAIR_NOT_LAST), and the edit's own view carries no problems.
		const bool bHasPair = !FindExistingPairedBeat(S->GetView()).IsEmpty();
		S->SubmitEdit(Cmd, Kwargs, Label);
		if (bHasPair)
		{
			RequestPairReload();
		}
	}
}

// "+ Mark" (a mark ~2 m past the last, to be dragged into place) was replaced 2026-10-23 by GenAnim's click-to-place Add Marks: the
// toolbar toggle arms UTheatreRouteEditService::SetMarkPlacementArmed and every viewport click is one PlaceMarkAt.

void STheatreBlockingActorTab::DeleteMark(const FString& MarkName)
{
	// Through the service: the mark after this one gets a new previous mark, so its traversal is re-pinned in the SAME edit.
	if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
	{
		S->SubmitRemoveMark(MarkName, FText::Format(LOCTEXT("DeleteMarkLabel", "Delete mark {0}"), FText::FromString(MarkName)));
	}
}

void STheatreBlockingActorTab::SetGait(const FString& MarkName, const FString& Gait)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("gait"), Gait);
	Submit(TEXT("animlib.set_route_mark"), Kw, FText::Format(LOCTEXT("SetGaitLabel", "Set gait into {0} to {1}"), FText::FromString(MarkName), FText::FromString(Gait)));
}

void STheatreBlockingActorTab::SetTravel(const FString& MarkName, const FString& Text)
{
	const FString T = Text.TrimStartAndEnd().ToLower();
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	if (T.IsEmpty() || T == TEXT("natural"))
	{
		const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		const FTheatreRouteMarkView* M = S ? S->GetView().FindMark(MarkName) : nullptr;
		if (M && !M->TravelSeconds.IsSet())
		{
			return; // already natural
		}
		SetClear(Kw, { TEXT("travel_seconds") });
		Submit(TEXT("animlib.set_route_mark"), Kw, FText::Format(LOCTEXT("TravelNaturalLabel", "Set travel into {0} to natural pace"), FText::FromString(MarkName)));
		return;
	}
	double Seconds = 0.0;
	if (!ParseNumber(T, Seconds) || Seconds <= 0.0)
	{
		if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
		{
			S->ReportInputError(FString::Printf(TEXT("Travel time '%s' is not a number of seconds greater than 0 (leave it blank, or type 'natural', for the natural pace)."), *Text));
		}
		return;
	}
	Kw->SetNumberField(TEXT("travel_seconds"), Seconds);
	Submit(TEXT("animlib.set_route_mark"), Kw, FText::Format(LOCTEXT("TravelSecondsLabel", "Set travel into {0} to {1}s"), FText::FromString(MarkName), FText::FromString(FormatNumber(Seconds))));
}

void STheatreBlockingActorTab::SetEndBehavior(const FString& MarkName, const FString& Behavior)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	if (Behavior.IsEmpty())
	{
		SetClear(Kw, { TEXT("end_behavior") });
	}
	else
	{
		Kw->SetStringField(TEXT("end_behavior"), Behavior);
	}
	Submit(TEXT("animlib.set_route_mark"), Kw, FText::Format(LOCTEXT("EndBehaviorLabel", "Set end of {0} to {1}"), FText::FromString(MarkName), FText::FromString(Behavior.IsEmpty() ? FString(TEXT("stop")) : Behavior)));
}

void STheatreBlockingActorTab::AddBeat(const FString& MarkName, const FString& Kind)
{
	if (Kind == TEXT("sitOn") || Kind == TEXT("lookAt"))
	{
		// These cannot be created without a place / target: collect them first (ONE add_route_beat when the user says Add).
		DraftMark = MarkName;
		DraftKind = Kind;
		DraftTarget.Reset();
		DraftPlaceRef.Reset();
		DraftSlot = TEXT("0");
		RequestRebuild();
		if (Kind == TEXT("sitOn"))
		{
			PickSeat(MarkName); // the usual way in: click the seat (the draft's typed place id stays as the fallback)
		}
		return;
	}
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("kind"), Kind);
	if (Kind == TEXT("idle"))
	{
		Kw->SetNumberField(TEXT("duration_seconds"), 1.0);
	}
	else if (Kind == TEXT("turn"))
	{
		Kw->SetNumberField(TEXT("turn_degrees"), 90.0);
	}
	Submit(TEXT("animlib.add_route_beat"), Kw, FText::Format(LOCTEXT("AddBeatLabel", "Add {0} beat to {1}"), FText::FromString(Kind), FText::FromString(MarkName)));
}

void STheatreBlockingActorTab::CommitDraft(const FString& MarkName)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("kind"), DraftKind);
	if (DraftKind == TEXT("sitOn"))
	{
		double Slot = 0.0;
		if (DraftPlaceRef.TrimStartAndEnd().IsEmpty() || !ParseNumber(DraftSlot, Slot) || Slot < 0.0)
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->ReportInputError(TEXT("A sitOn beat needs the seat's place id and a slot number (0 or more)."));
			}
			return;
		}
		Kw->SetStringField(TEXT("place_ref"), DraftPlaceRef.TrimStartAndEnd());
		Kw->SetNumberField(TEXT("place_slot"), Slot);
	}
	else
	{
		if (DraftTarget.TrimStartAndEnd().IsEmpty())
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->ReportInputError(TEXT("A lookAt beat needs a target: a prim path under the scope, or place:<id>."));
			}
			return;
		}
		Kw->SetStringField(TEXT("target"), DraftTarget.TrimStartAndEnd());
	}
	const FString Kind = DraftKind;
	DraftKind.Reset();
	DraftMark.Reset();
	Submit(TEXT("animlib.add_route_beat"), Kw, FText::Format(LOCTEXT("AddDraftBeatLabel", "Add {0} beat to {1}"), FText::FromString(Kind), FText::FromString(MarkName)));
	RequestRebuild();
}

void STheatreBlockingActorTab::PickSeat(const FString& MarkName)
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	if (!S || S->GetSelectedTakePath().IsEmpty())
	{
		return;
	}
	const FString TakePath = S->GetSelectedTakePath();
	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const TWeakPtr<STheatreBlockingActorTab> WeakTab = StaticCastSharedRef<STheatreBlockingActorTab>(AsShared());
	const FText Prompt = FText::Format(LOCTEXT("PickSeatPrompt", "Click the seat for {0} (a bench, chair, ledge...): where you click is where the character sits. Esc cancels."),
		FText::FromString(MarkName));
	const bool bArmed = Mode && Mode->ArmPrimPick(Prompt, FString::Printf(TEXT("routeSit|%s"), *MarkName),
		[TakePath, MarkName, WeakTab](const FString& SeatPath)
		{
			WriteSit(TakePath, MarkName, SeatPath);
			if (const TSharedPtr<STheatreBlockingActorTab> Tab = WeakTab.Pin())
			{
				if (Tab->DraftMark == MarkName && Tab->DraftKind == TEXT("sitOn"))
				{
					Tab->DraftKind.Reset();
					Tab->DraftMark.Reset();
					Tab->RequestRebuild();
				}
			}
		});
	if (!bArmed)
	{
		S->ReportInputError(TEXT("The seat pick could not start: choreoGRAPH is not active."));
	}
}

void STheatreBlockingActorTab::WriteSit(const FString& TakePath, const FString& MarkName, const FString& SeatPath)
{
	UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!Service)
	{
		return;
	}
	if (Service->GetSelectedTakePath() != TakePath)
	{
		Service->ReportInputError(TEXT("The selected Route take changed while the seat was being picked; nothing was written."));
		return;
	}
	const TOptional<FVector> Hit = Mode ? Mode->GetLastPrimPickHit() : TOptional<FVector>();
	if (!Hit.IsSet())
	{
		Service->ReportInputError(FString::Printf(TEXT("Could not tell where the click hit %s - click on the seat surface itself."), *TabObstacleName(SeatPath)));
		return;
	}
	UE_LOG(LogTemp, Display, TEXT("[blocking] sit at %s: seat %s, clicked at %s"), *MarkName, *SeatPath, *Hit->ToString());
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("take_path"), TakePath);
	Kw->SetStringField(TEXT("anchor_prim_path"), SeatPath);
	Kw->SetArrayField(TEXT("location"), TArray<TSharedPtr<FJsonValue>>{ JNum(Hit->X), JNum(Hit->Y), JNum(Hit->Z) });
	Service->SubmitEdit(TEXT("animlib.add_route_sit"), Kw,
		FText::FromString(FString::Printf(TEXT("Sit on %s at %s"), *TabObstacleName(SeatPath), *MarkName)));
}

void STheatreBlockingActorTab::DeleteBeat(const FString& MarkName, const FString& BeatName)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("beat_name"), BeatName);
	Submit(TEXT("animlib.remove_route_beat"), Kw, FText::Format(LOCTEXT("DeleteBeatLabel", "Delete beat {0} of {1}"), FText::FromString(BeatName), FText::FromString(MarkName)));
}

void STheatreBlockingActorTab::ReorderBeat(const FString& MarkName, const FString& DraggedBeat, const FString& TargetBeat, bool bAfter)
{
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const FTheatreRouteMarkView* Mark = S ? S->GetView().FindMark(MarkName) : nullptr;
	if (!Mark || DraggedBeat == TargetBeat)
	{
		return;
	}
	TArray<FString> Order;
	for (const FTheatreRouteBeatView& B : Mark->Beats)
	{
		Order.Add(B.Name);
	}
	const TArray<FString> Before = Order;
	Order.Remove(DraggedBeat);
	int32 At = Order.IndexOfByKey(TargetBeat);
	if (At == INDEX_NONE)
	{
		return;
	}
	Order.Insert(DraggedBeat, bAfter ? At + 1 : At);
	if (Order == Before)
	{
		return; // dropped where it already is
	}
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FString& Name : Order)
	{
		Values.Add(JStr(Name));
	}
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetArrayField(TEXT("beat_order"), Values);
	Submit(TEXT("animlib.reorder_route_beats"), Kw, FText::Format(LOCTEXT("ReorderBeatsLabel", "Reorder beats of {0}"), FText::FromString(MarkName)));
}

void STheatreBlockingActorTab::SetTraversal(const FString& MarkName, const FString& Kind, bool bPickObstacle)
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const FTheatreRouteMarkView* Mark = S ? S->GetView().FindMark(MarkName) : nullptr;
	if (!S || !Mark || S->GetSelectedTakePath().IsEmpty())
	{
		return;
	}
	// The pick may land a while later: pin the take it was asked for (WriteTraversal refuses if the tab moved to another take).
	const FString TakePath = S->GetSelectedTakePath();
	const FString Known = Mark->Events.Num() == 1 ? Mark->Events[0].ObstaclePath : FString();
	FString KnownRefusal;
	if (!bPickObstacle && !Known.IsEmpty() && S->IsPrimOnStage(Known))
	{
		// A known obstacle that is ground / building scale (an earlier mis-pick, e.g. a ground slab) is not reused: re-choosing the
		// option then finds the real one, so a bad take is fixed without hunting for "Pick another obstacle...".
		if (S->CheckObstacleScale(MarkName, Known, KnownRefusal))
		{
			WriteTraversal(TakePath, MarkName, Kind, Known, TEXT("the mark's known obstacle"));
			return;
		}
	}

	// No click needed when the mark stands on (or against) an obstacle: found the way the click would resolve it.
	FString AutoRefusals;
	if (!bPickObstacle)
	{
		FString Found, FoundHow;
		TArray<FString> Rejected;
		if (S->FindObstacleAtMark(MarkName, [](const FString& AnyPrimPath) { return FTheatreBlockingMode::ResolveObstaclePrimPath(AnyPrimPath); },
			Found, FoundHow, Rejected))
		{
			WriteTraversal(TakePath, MarkName, Kind, Found, FoundHow);
			return;
		}
		if (!KnownRefusal.IsEmpty())
		{
			Rejected.Insert(KnownRefusal, 0);
		}
		AutoRefusals = FString::Join(Rejected, TEXT("; "));
	}

	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const FString How = TabTraversalChoice(Kind);
	const FString RouteTg = FString::Printf(TEXT("routeTraversal|%s|%s"), *MarkName, *How);
	FText Prompt = TabIsArriveKind(Kind)
		? FText::Format(LOCTEXT("PickArriveObstacle", "Click the obstacle {0} stands on top of (a prop, or a piece of the environment). Esc cancels."), FText::FromString(MarkName))
		: FText::Format(LOCTEXT("PickPassObstacle", "Click the obstacle the character passes over at {0} (a prop, or a piece of the environment). Esc cancels."), FText::FromString(MarkName));
	if (!bPickObstacle)
	{
		Prompt = AutoRefusals.IsEmpty()
			? FText::Format(LOCTEXT("PickAfterNoObstacle", "Nothing under {0} is an obstacle. {1}"), FText::FromString(MarkName), Prompt)
			: FText::Format(LOCTEXT("PickAfterRefused", "No obstacle found under {0} ({1}). {2}"), FText::FromString(MarkName), FText::FromString(AutoRefusals), Prompt);
	}
	TWeakObjectPtr<UTheatreRouteEditService> WeakService(S);
	const bool bArmed = Mode && Mode->ArmPrimPick(Prompt, RouteTg,
		[TakePath, MarkName, Kind](const FString& ObstaclePath)
		{
			WriteTraversal(TakePath, MarkName, Kind, ObstaclePath, TEXT("clicked in the viewport"));
		},
		[WeakService, MarkName](const FString& ObstaclePath, FText& OutRefusal)
		{
			UTheatreRouteEditService* Service = WeakService.Get();
			FString Why;
			if (Service && !Service->CheckObstacleScale(MarkName, ObstaclePath, Why))
			{
				OutRefusal = FText::FromString(Why);
				return false;
			}
			return true;
		});
	if (!bArmed)
	{
		S->ReportInputError(TEXT("The obstacle pick could not start: Blocking mode is not active."));
	}
}

void STheatreBlockingActorTab::WriteTraversal(const FString& TakePath, const FString& MarkName, const FString& Kind, const FString& ObstaclePath, const FString& How)
{
	UE_LOG(LogTemp, Display, TEXT("[blocking] traversal %s at %s: obstacle %s - %s"), *Kind, *MarkName, *ObstaclePath, *How);
	UTheatreRouteEditService* Service = UTheatreRouteEditService::Get();
	if (!Service)
	{
		return;
	}
	if (Service->GetSelectedTakePath() != TakePath)
	{
		Service->ReportInputError(TEXT("The selected Route take changed while the obstacle was being picked; nothing was written."));
		return;
	}
	const FTheatreRouteMarkView* Mark = Service->GetView().FindMark(MarkName);
	if (!Mark)
	{
		Service->ReportInputError(FString::Printf(TEXT("Mark %s is gone; nothing was written."), *MarkName));
		return;
	}
	if (Mark->Events.Num() > 1)
	{
		Service->ReportInputError(FString::Printf(TEXT("%s carries several traversals from the earlier + Event menu; remove the extras first."), *MarkName));
		return;
	}

	// ALWAYS pinned (lead, storage option 1): the two values TheatreRouteCrossing says to store. An INVALID crossing is still
	// written - the director may be mid-layout - and the card shows why (ComputeTraversalPin documents its placeholder pin).
	FVector Point = FVector::ZeroVector;
	FVector Direction = FVector::ZeroVector;
	FTheatreRouteTraversalCheck Check;
	FString Error;
	if (!Service->ComputeTraversalPin(MarkName, Kind, ObstaclePath, Point, Direction, Check, Error))
	{
		Service->ReportInputError(FString::Printf(TEXT("Not written: %s"), *Error));
		return;
	}

	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("take_path"), TakePath);
	Kw->SetStringField(TEXT("kind"), Kind);
	Kw->SetStringField(TEXT("obstacle_path"), ObstaclePath);
	Kw->SetArrayField(TEXT("cross_point"), TArray<TSharedPtr<FJsonValue>>{ JNum(Point.X), JNum(Point.Y), JNum(Point.Z) });
	Kw->SetArrayField(TEXT("cross_direction"), TArray<TSharedPtr<FJsonValue>>{ JNum(Direction.X), JNum(Direction.Y), JNum(0.0) });
	const FString Sentence = TabIsArriveKind(Kind)
		? FString::Printf(TEXT("Arrive by: %s onto %s at %s"), *Kind, *TabObstacleName(ObstaclePath), *MarkName)
		: FString::Printf(TEXT("Pass by: %s over %s at %s"), *Kind, *TabObstacleName(ObstaclePath), *MarkName);
	if (Mark->Events.Num() == 1)
	{
		Kw->SetStringField(TEXT("event_name"), Mark->Events[0].Name);
		Service->SubmitEdit(TEXT("animlib.set_route_event"), Kw, FText::FromString(Sentence));
	}
	else
	{
		Service->SubmitEdit(TEXT("animlib.add_route_event"), Kw, FText::FromString(Sentence));
	}
}

void STheatreBlockingActorTab::RemoveTraversal(const FString& MarkName, const FString& EventName)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("event_name"), EventName);
	Submit(TEXT("animlib.remove_route_event"), Kw, FText::Format(LOCTEXT("RemoveTraversalLabel", "Back to auto at {0} (traversal {1} removed)"), FText::FromString(MarkName), FText::FromString(EventName)));
}

void STheatreBlockingActorTab::CommitBeatDuration(const FString& MarkName, const FString& BeatName, const FString& Text)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("beat_name"), BeatName);
	const FString T = Text.TrimStartAndEnd().ToLower();
	if (T.IsEmpty() || T == TEXT("natural"))
	{
		const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
		if (B && !B->DurationSeconds.IsSet())
		{
			return;
		}
		SetClear(Kw, { TEXT("duration_seconds") });
	}
	else
	{
		double Seconds = 0.0;
		if (!ParseNumber(T, Seconds) || Seconds <= 0.0)
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->ReportInputError(FString::Printf(TEXT("A beat's length '%s' is not a number of seconds greater than 0 (blank = the natural length)."), *Text));
			}
			return;
		}
		Kw->SetNumberField(TEXT("duration_seconds"), Seconds);
	}
	Submit(TEXT("animlib.set_route_beat"), Kw, FText::Format(LOCTEXT("BeatLengthLabel", "Set length of beat {0} on {1}"), FText::FromString(BeatName), FText::FromString(MarkName)));
}

void STheatreBlockingActorTab::ToggleBeatFlag(const FString& MarkName, const FString& BeatName, const TCHAR* Field, bool bNewValue)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("beat_name"), BeatName);
	Kw->SetBoolField(Field, bNewValue);
	Submit(TEXT("animlib.set_route_beat"), Kw,
		FText::Format(LOCTEXT("BeatFlagLabel", "Set {0} {1} on beat {2} of {3}"), FText::FromString(Field), FText::FromString(bNewValue ? TEXT("on") : TEXT("off")), FText::FromString(BeatName), FText::FromString(MarkName)));
}

void STheatreBlockingActorTab::SetPairAfter(const FString& MarkName, const FString& BeatName, const FString& Value)
{
	// Doc 95 "As built (get-up)": theatre_py writes "getsUp" and turns "staysDown" (the default) into a clear - never stored.
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("beat_name"), BeatName);
	Kw->SetStringField(TEXT("pair_after"), Value);
	Submit(TEXT("animlib.set_route_beat"), Kw,
		FText::Format(LOCTEXT("PairAfterLabel", "Takedown {0} on {1}: {2}"), FText::FromString(BeatName), FText::FromString(MarkName),
			Value == TEXT("getsUp") ? LOCTEXT("PairAfterUp", "gets up") : LOCTEXT("PairAfterDown", "stays down")));
}

void STheatreBlockingActorTab::CommitBeatText(const FString& MarkName, const FString& BeatName, const TCHAR* Field, const FString& Text)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("beat_name"), BeatName);
	if (Text.TrimStartAndEnd().IsEmpty())
	{
		SetClear(Kw, { FString(Field) });
	}
	else
	{
		Kw->SetStringField(Field, Text.TrimStartAndEnd());
	}
	Submit(TEXT("animlib.set_route_beat"), Kw,
		FText::Format(LOCTEXT("BeatTextLabel", "Set {0} of beat {1} on {2}"), FText::FromString(Field), FText::FromString(BeatName), FText::FromString(MarkName)));
}

void STheatreBlockingActorTab::CommitTurn(const FString& MarkName, const FTheatreRouteBeatView& Beat, int32 Mode, const FString& Text)
{
	// A turn beat has EXACTLY ONE of turn_degrees / face_direction / target: switching mode is one call that sets the new field and
	// clears whichever of the others is authored.
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("beat_name"), Beat.Name);
	TArray<FString> Clear;
	if (Mode == 0)
	{
		double Degrees = 0.0;
		if (!ParseNumber(Text, Degrees))
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->ReportInputError(FString::Printf(TEXT("A turn needs degrees as a number ('%s' is not one); + turns right."), *Text));
			}
			return;
		}
		Kw->SetNumberField(TEXT("turn_degrees"), Degrees);
		if (Beat.FaceDirection.IsSet()) { Clear.Add(TEXT("face_direction")); }
		if (!Beat.Target.IsEmpty()) { Clear.Add(TEXT("target")); }
	}
	else if (Mode == 1)
	{
		FVector Face;
		if (!ParseFaceDirection(Text, Face))
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->ReportInputError(FString::Printf(TEXT("A face direction needs a horizontal 'x y' (for example '1 0' faces +X); '%s' is not one."), *Text));
			}
			return;
		}
		Kw->SetArrayField(TEXT("face_direction"), TArray<TSharedPtr<FJsonValue>>{ JNum(Face.X), JNum(Face.Y), JNum(0.0) });
		if (Beat.TurnDegrees.IsSet()) { Clear.Add(TEXT("turn_degrees")); }
		if (!Beat.Target.IsEmpty()) { Clear.Add(TEXT("target")); }
	}
	else
	{
		if (Text.TrimStartAndEnd().IsEmpty())
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->ReportInputError(TEXT("A turn toward a target needs the target: a prim path under the scope, or place:<id>."));
			}
			return;
		}
		Kw->SetStringField(TEXT("target"), Text.TrimStartAndEnd());
		if (Beat.TurnDegrees.IsSet()) { Clear.Add(TEXT("turn_degrees")); }
		if (Beat.FaceDirection.IsSet()) { Clear.Add(TEXT("face_direction")); }
	}
	SetClear(Kw, Clear);
	TurnModeUI.Remove(BeatKey(MarkName, Beat.Name));
	Submit(TEXT("animlib.set_route_beat"), Kw, FText::Format(LOCTEXT("TurnLabel", "Edit turn beat {0} on {1}"), FText::FromString(Beat.Name), FText::FromString(MarkName)));
}

// =========================================================================================================
// Prop / camera takes (doc 93 K7)
// =========================================================================================================

namespace
{
	FString TabAimLabel(const FTheatreRouteMarkView& Mark)
	{
		if (Mark.AimMode == TEXT("target"))
		{
			FString Leaf = Mark.AimTarget;
			Leaf = Leaf.Mid(Leaf.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1);
			return FString::Printf(TEXT("Aim: look at %s"), *Leaf);
		}
		if (Mark.AimMode == TEXT("point") && Mark.AimPoint.IsSet())
		{
			const FVector P = Mark.AimPoint.GetValue();
			return FString::Printf(TEXT("Aim: point (%.0f, %.0f, %.0f)"), P.X, P.Y, P.Z);
		}
		if (Mark.AimMode == TEXT("direction"))
		{
			return FString::Printf(TEXT("Aim: rotation (yaw %.0f, pitch %.0f)"), Mark.AimYawDegrees.Get(0.0), Mark.AimPitchDegrees.Get(0.0));
		}
		return Mark.Index == 0 ? FString(TEXT("Aim: not set (needed)")) : FString(TEXT("Aim: held from before"));
	}

	/** set_route_camera_aim through the tray's one write path (Submit's static twin: the aim pick lands after the tab may be gone). */
	void TabSubmitAim(const FString& TakePath, const FString& MarkName, const TSharedRef<FJsonObject>& Kw, const FText& Label)
	{
		UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		if (!S)
		{
			return;
		}
		if (!TakePath.IsEmpty() && S->GetSelectedTakePath() != TakePath)
		{
			S->ReportInputError(FString::Printf(TEXT("Not set: the tray moved to another take while the aim of %s was being picked."), *MarkName));
			return;
		}
		Kw->SetStringField(TEXT("mark_name"), MarkName);
		S->SubmitEdit(TEXT("animlib.set_route_camera_aim"), Kw, Label);
	}
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeKinematicCard(const FTheatreRouteTakeView& V, const FTheatreRouteMarkView& Mark, bool bSelected)
{
	const FString MarkName = Mark.Name;
	const bool bIsStart = Mark.Index == 0;
	const bool bIsLast = Mark.Index == V.Marks.Num() - 1;
	const bool bCamera = V.Body == TEXT("camera");
	const FString Where = Mark.bHasLocation ? FString::Printf(TEXT("(%.0f, %.0f, %.0f) cm"), Mark.Location.X, Mark.Location.Y, Mark.Location.Z) : FString(TEXT("no location"));

	TSharedRef<SWrapBox> Buttons = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	Buttons->AddSlot()
	[
		MakeLabeled(LOCTEXT("HoldLabel", "hold"),
			MakeTextField(Mark.HoldSeconds.IsSet() ? FormatNumber(Mark.HoldSeconds.GetValue()) : FString(), LOCTEXT("HoldHint", "0 s"), 56.f,
				[this, MarkName](const FString& Text) { SetHold(MarkName, Text); }))
	];
	if (!bCamera && !bIsStart)
	{
		// Props: how the prop faces on the leg into this mark (unauthored = fixed, doc 93).
		TArray<FMenuItem> OrientItems;
		for (const TPair<const TCHAR*, const TCHAR*>& O : { TPair<const TCHAR*, const TCHAR*>(TEXT("fixed"), TEXT("Keep the prop's own rotation (default)")),
			TPair<const TCHAR*, const TCHAR*>(TEXT("faceTravel"), TEXT("Turn to face where it travels (yaw only; its forward is +Y); it turns during a hold")) })
		{
			FMenuItem Item;
			Item.Label = FText::FromString(O.Key);
			Item.Tooltip = FText::FromString(O.Value);
			Item.bChecked = (Mark.Orient.IsEmpty() ? FString(TEXT("fixed")) : Mark.Orient) == O.Key;
			Item.Action = [this, MarkName, Value = FString(O.Key)]()
			{
				SetMarkString(MarkName, TEXT("orient"), Value == TEXT("fixed") ? FString() : Value,
					FText::Format(LOCTEXT("OrientLabel", "Set orient into {0} to {1}"), FText::FromString(MarkName), FText::FromString(Value)));
			};
			OrientItems.Add(MoveTemp(Item));
		}
		Buttons->AddSlot()
		[
			MakeMenuPill(FText::Format(LOCTEXT("OrientPill", "Faces: {0}"), FText::FromString(Mark.Orient.IsEmpty() ? FString(TEXT("fixed")) : Mark.Orient)),
				LOCTEXT("OrientTip", "How the prop faces on the leg into this mark"), MoveTemp(OrientItems), true, true)
		];
		// 2026-11-17: yaw / pitch / roll layered on that facing (blank or 0, 0, 0 clears it).
		const FString OffsetText = Mark.FaceOffsetDeg.IsSet()
			? FString::Printf(TEXT("%s, %s, %s"), *FormatNumber(Mark.FaceOffsetDeg->X), *FormatNumber(Mark.FaceOffsetDeg->Y), *FormatNumber(Mark.FaceOffsetDeg->Z))
			: FString();
		Buttons->AddSlot()
		[
			SNew(SBox)
			.ToolTipText(LOCTEXT("FaceOffsetTip", "Offset on top of how the prop faces on this leg, in degrees: yaw (+ turns it right: a drift / crab angle), "
				"pitch (+ nose up), roll (+ right side down), about the prop's own axes. It changes during a hold at a mark between legs with "
				"different offsets. Blank or 0, 0, 0 clears it."))
			[
				MakeLabeled(LOCTEXT("FaceOffsetLabel", "offset"),
					MakeTextField(OffsetText, LOCTEXT("FaceOffsetHint", "yaw, pitch, roll"), 110.f,
						[this, MarkName](const FString& Text) { SetFaceOffset(MarkName, Text); }))
			]
		];
		if (bIsLast)
		{
			TArray<FMenuItem> EndItems;
			FMenuItem Stop;
			Stop.Label = LOCTEXT("PropEndStop", "Stop (default)");
			Stop.bChecked = Mark.EndBehavior != TEXT("walkOn");
			Stop.Action = [this, MarkName]() { SetEndBehavior(MarkName, FString()); };
			EndItems.Add(MoveTemp(Stop));
			FMenuItem Walk;
			Walk.Label = LOCTEXT("PropEndWalkOn", "Walk on  (won't record)");
			Walk.Tooltip = LOCTEXT("PropEndWalkOnTip", "Stored, but a prop's walk-on is not recorded in v1 (doc 93)");
			Walk.bChecked = Mark.EndBehavior == TEXT("walkOn");
			Walk.Action = [this, MarkName]() { SetEndBehavior(MarkName, TEXT("walkOn")); };
			EndItems.Add(MoveTemp(Walk));
			Buttons->AddSlot()
			[
				MakeMenuPill(FText::Format(LOCTEXT("PropEndLabel", "End: {0}"), Mark.EndBehavior == TEXT("walkOn") ? LOCTEXT("PropEndWalkOnShort", "walk on") : LOCTEXT("PropEndStopShort", "stop")),
					LOCTEXT("PropEndTip", "What happens at the last mark"), MoveTemp(EndItems), true, true)
			];
		}
	}
	if (bCamera)
	{
		// Cameras: where the camera looks at this mark (lead ruling 2026-10-23: a look-at target OR an authored rotation).
		TArray<FMenuItem> AimItems;
		FMenuItem Look;
		Look.Label = LOCTEXT("AimLookAt", "Look at... (click a character or prop)");
		Look.Tooltip = LOCTEXT("AimLookAtTip", "Click what the camera looks at here. A character is followed (its head) through its recording.");
		Look.Action = [this, MarkName]() { PickAimTarget(MarkName); };
		AimItems.Add(MoveTemp(Look));
		FMenuItem AsNow;
		AsNow.Label = LOCTEXT("AimAsNow", "Rotation: as the camera looks now");
		AsNow.Tooltip = LOCTEXT("AimAsNowTip", "Store the camera's current pan / tilt (pilot or rotate the camera first). No roll in v1.");
		AsNow.Action = [this, MarkName]() { AimAsCameraLooks(MarkName); };
		AimItems.Add(MoveTemp(AsNow));
		if (!bIsStart)
		{
			FMenuItem Hold;
			Hold.Label = LOCTEXT("AimHold", "Hold the earlier aim");
			Hold.Tooltip = LOCTEXT("AimHoldTip", "Remove this mark's aim: it keeps the aim set at an earlier mark (a target keeps being followed)");
			Hold.bChecked = Mark.AimMode.IsEmpty();
			Hold.Action = [this, MarkName]() { ClearAim(MarkName); };
			AimItems.Add(MoveTemp(Hold));
		}
		Buttons->AddSlot()
		[
			MakeMenuPill(FText::FromString(TabAimLabel(Mark)), LOCTEXT("AimTip", "Where the camera looks at this mark"), MoveTemp(AimItems), true, true, bIsStart && Mark.AimMode.IsEmpty())
		];
		Buttons->AddSlot()
		[
			MakeLabeled(LOCTEXT("AimPointLabel", "look at point"),
				MakeTextField(FString(), LOCTEXT("AimPointHint", "x, y, z cm"), 110.f,
					[this, MarkName](const FString& Text) { SetAimPoint(MarkName, Text); }))
		];
	}

	const TSharedRef<SWidget> Header = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Top)
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(FMargin(2.f, 2.f))
			.IsFocusable(false)
			.ToolTipText(FText::Format(LOCTEXT("KinMarkCardTip", "Select mark {0}: its handle in the viewport is selected with the move gizmo (drag it, height included)."), FText::FromString(MarkName)))
			.OnClicked_Lambda([MarkName]()
			{
				if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
				{
					const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
					S->SelectMark(MarkName, /*bSelectHandle=*/!(Mode && Mode->IsPickArmed()));
				}
				return FReply::Handled();
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(MarkName))
						.Font(TabFont(TEXT("Theatre.Font.Heading")))
						.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(FMargin(8.f, 0.f, 0.f, 0.f)).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Mark.Kind))
						.Font(TabFont(TEXT("Theatre.Font.Label")))
						.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
					]
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text_Lambda([MarkName]() -> FText
					{
						// Exact (the kinematic schedule), not a prediction: "~" only while it predates the last edit.
						const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
						const FTheatreRouteMarkView* M = S ? S->GetView().FindMark(MarkName) : nullptr;
						if (!M || !M->ArriveSeconds.IsSet())
						{
							return LOCTEXT("KinNoArrive", "arrive -");
						}
						const TCHAR* Stale = S->GetView().bPreviewStale ? TEXT("~") : TEXT("");
						return M->LeaveSeconds.IsSet() && M->LeaveSeconds.GetValue() > M->ArriveSeconds.GetValue()
							? FText::FromString(FString::Printf(TEXT("arrive %s%.2fs, leave %s%.2fs"), Stale, M->ArriveSeconds.GetValue(), Stale, M->LeaveSeconds.GetValue()))
							: FText::FromString(FString::Printf(TEXT("arrive %s%.2fs"), Stale, M->ArriveSeconds.GetValue()));
					})
					.Font(TabFont(TEXT("Theatre.Font.Small")))
					.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text(FText::FromString(Where))
					.Font(TabFont(TEXT("Theatre.Font.Small")))
					.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
				]
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
		[
			MakePill(LOCTEXT("KinDeleteMark", "Delete"),
				bIsStart ? LOCTEXT("KinDeleteStartTip", "The START mark cannot be deleted") : LOCTEXT("KinDeleteMarkTip", "Remove this mark. Ctrl+Z brings it back."),
				[this, MarkName]() { DeleteMark(MarkName); }, !bIsStart, false, true, true)
		];

	// Defect L1 (same as the character card): the body below the header scrolls inside the card.
	TSharedRef<SVerticalBox> Card = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[ Buttons ];
	{
		const FString TagPrefix = FString::Printf(TEXT("routeAim|%s"), *MarkName);
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Visibility_Lambda([TagPrefix]()
			{
				const FTheatreBlockingMode* M = FTheatreBlockingMode::Get();
				return (M && M->GetPrimPickTag() == TagPrefix) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text(FText::Format(LOCTEXT("PickingAim", "Picking what {0} looks at: click a character or prop in the viewport (Esc cancels)."), FText::FromString(MarkName)))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Accent")))
		];
	}

	TSharedPtr<SScrollBox> CardScroll;
	TSharedRef<SVerticalBox> Outer = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[ Header ]
		+ SVerticalBox::Slot().FillHeight(1.f).Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SAssignNew(CardScroll, SScrollBox)
			.Orientation(Orient_Vertical)
			+ SScrollBox::Slot()
			[
				Card
			]
		];
	BeatScrolls.Add(MarkName, CardScroll);

	return SNew(SBox)
		.WidthOverride(TabMarkCardWidth)
		[
			SNew(SBorder)
			.BorderImage(bSelected ? &CardSelectedBrush : &CardBrush)
			.Padding(FMargin(2.f))
			[
				SNew(SBorder)
				.BorderImage(&CardBrush)
				.Padding(FMargin(8.f, 6.f))
				.Clipping(EWidgetClipping::ClipToBounds)
				[
					Outer
				]
			]
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeKinematicLegPill(const FTheatreRouteMarkView& Mark)
{
	const FString MarkName = Mark.Name;
	const FString EaseLabel = Mark.Ease.IsEmpty() ? FString(TEXT("none")) : Mark.Ease;
	TArray<FMenuItem> EaseItems;
	for (const TCHAR* Ease : { TEXT("none"), TEXT("easeIn"), TEXT("easeOut"), TEXT("easeInOut") }) // animlib/_route_take.py EASES
	{
		FMenuItem Item;
		Item.Label = FText::FromString(Ease);
		Item.bChecked = EaseLabel == Ease;
		Item.Tooltip = FText::FromString(FString::Printf(TEXT("The leg into %s: %s"), *MarkName, Ease));
		Item.Action = [this, MarkName, Value = FString(Ease)]()
		{
			SetMarkString(MarkName, TEXT("ease"), Value == TEXT("none") ? FString() : Value,
				FText::Format(LOCTEXT("EaseLabel", "Set ease into {0} to {1}"), FText::FromString(MarkName), FText::FromString(Value)));
		};
		EaseItems.Add(MoveTemp(Item));
	}
	const FString TravelValue = Mark.TravelSeconds.IsSet() ? FormatNumber(Mark.TravelSeconds.GetValue()) : FString();
	return SNew(SBorder)
		.BorderImage(&RowBrush)
		.Padding(FMargin(6.f, 4.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				MakeMenuPill(FText::FromString(EaseLabel), FText::Format(LOCTEXT("EaseTip", "Ease of the leg into {0}"), FText::FromString(MarkName)), MoveTemp(EaseItems))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 3.f, 0.f, 0.f))
			[
				// A prop / camera leg has no natural pace (doc 93 D5): blank = won't record until a time is set.
				MakeLabeled(LOCTEXT("KinTravelLabel", "time"),
					MakeTextField(TravelValue, LOCTEXT("KinTravelHint", "set s"), 64.f,
						[this, MarkName](const FString& Text) { SetTravel(MarkName, Text); }))
			]
		];
}

void STheatreBlockingActorTab::SetMarkString(const FString& MarkName, const TCHAR* Field, const FString& Value, const FText& Label)
{
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	if (Value.IsEmpty())
	{
		SetClear(Kw, { Field });
	}
	else
	{
		Kw->SetStringField(Field, Value);
	}
	Submit(TEXT("animlib.set_route_mark"), Kw, Label);
}

void STheatreBlockingActorTab::SetHold(const FString& MarkName, const FString& Text)
{
	const FString T = Text.TrimStartAndEnd();
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	if (T.IsEmpty())
	{
		SetClear(Kw, { TEXT("hold_seconds") });
		Submit(TEXT("animlib.set_route_mark"), Kw, FText::Format(LOCTEXT("HoldClearLabel", "Clear the hold at {0}"), FText::FromString(MarkName)));
		return;
	}
	double Seconds = 0.0;
	if (!ParseNumber(T, Seconds) || Seconds < 0.0)
	{
		if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
		{
			S->ReportInputError(FString::Printf(TEXT("Hold '%s' is not a number of seconds (0 or more; blank clears it)."), *Text));
		}
		return;
	}
	Kw->SetNumberField(TEXT("hold_seconds"), Seconds);
	Submit(TEXT("animlib.set_route_mark"), Kw, FText::Format(LOCTEXT("HoldLabelSet", "Hold {1}s at {0}"), FText::FromString(MarkName), FText::FromString(FormatNumber(Seconds))));
}

void STheatreBlockingActorTab::SetFaceOffset(const FString& MarkName, const FString& Text)
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	if (!S)
	{
		return;
	}
	FString Spaced = Text;
	Spaced.ReplaceInline(TEXT(","), TEXT(" "));
	TArray<FString> Parts;
	Spaced.ParseIntoArrayWS(Parts);
	FVector YawPitchRoll = FVector::ZeroVector; // blank = clear (all zero)
	if (Parts.Num() != 0 && (Parts.Num() != 3 || !ParseNumber(Parts[0], YawPitchRoll.X) || !ParseNumber(Parts[1], YawPitchRoll.Y)
		|| !ParseNumber(Parts[2], YawPitchRoll.Z)))
	{
		S->ReportInputError(FString::Printf(TEXT("'%s' is not an offset: type yaw, pitch, roll in degrees (blank clears it)."), *Text));
		return;
	}
	S->SubmitPropFaceOffset(FString(), MarkName, YawPitchRoll, YawPitchRoll.IsZero()
		? FText::Format(LOCTEXT("FaceOffsetClear", "Clear the offset into {0}"), FText::FromString(MarkName))
		: FText::Format(LOCTEXT("FaceOffsetSet", "Offset into {0}: yaw {1}, pitch {2}, roll {3}"), FText::FromString(MarkName),
			FText::FromString(FormatNumber(YawPitchRoll.X)), FText::FromString(FormatNumber(YawPitchRoll.Y)), FText::FromString(FormatNumber(YawPitchRoll.Z))));
}

void STheatreBlockingActorTab::SetAimPoint(const FString& MarkName, const FString& Text)
{
	FString Spaced = Text;
	Spaced.ReplaceInline(TEXT(","), TEXT(" "));
	TArray<FString> Parts;
	Spaced.ParseIntoArrayWS(Parts);
	double X = 0.0, Y = 0.0, Z = 0.0;
	if (Parts.Num() != 3 || !ParseNumber(Parts[0], X) || !ParseNumber(Parts[1], Y) || !ParseNumber(Parts[2], Z))
	{
		if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
		{
			S->ReportInputError(FString::Printf(TEXT("'%s' is not a point: type x, y, z in cm."), *Text));
		}
		return;
	}
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetStringField(TEXT("mode"), TEXT("point"));
	Kw->SetArrayField(TEXT("point"), TArray<TSharedPtr<FJsonValue>>{ JNum(X), JNum(Y), JNum(Z) });
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	TabSubmitAim(S ? S->GetSelectedTakePath() : FString(), MarkName, Kw, FText::Format(LOCTEXT("AimPointSet", "Aim {0} at a point"), FText::FromString(MarkName)));
}

void STheatreBlockingActorTab::AimAsCameraLooks(const FString& MarkName)
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	const UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
	AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	const USceneComponent* Camera = (StageActor && S) ? StageActor->GetGeneratedComponent(S->GetView().PrimPath) : nullptr;
	if (!S || !Camera)
	{
		if (S)
		{
			S->ReportInputError(TEXT("Not set: the camera has no component in the viewport to read its rotation from."));
		}
		return;
	}
	// A cine camera looks down its component's +X (UE camera convention); stored as a UE direction (set_route_camera_aim).
	const FVector Forward = Camera->GetForwardVector();
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetStringField(TEXT("mode"), TEXT("direction"));
	Kw->SetArrayField(TEXT("direction"), TArray<TSharedPtr<FJsonValue>>{ JNum(Forward.X), JNum(Forward.Y), JNum(Forward.Z) });
	TabSubmitAim(S->GetSelectedTakePath(), MarkName, Kw, FText::Format(LOCTEXT("AimAsNowSet", "Aim {0} as the camera looks now"), FText::FromString(MarkName)));
}

void STheatreBlockingActorTab::PickAimTarget(const FString& MarkName)
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	if (!S || S->GetSelectedTakePath().IsEmpty())
	{
		return;
	}
	if (S->IsMarkPlacementArmed())
	{
		S->SetMarkPlacementArmed(false); // one click-in-the-viewport tool at a time
	}
	const FString TakePath = S->GetSelectedTakePath();
	const FString CameraPrim = S->GetView().PrimPath;
	const bool bArmed = Mode && Mode->ArmPrimPick(
		FText::Format(LOCTEXT("PickAimPrompt", "Click what the camera looks at from {0} (a character or a prop). Esc cancels."), FText::FromString(MarkName)),
		FString::Printf(TEXT("routeAim|%s"), *MarkName),
		[TakePath, MarkName](const FString& Target)
		{
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("mode"), TEXT("target"));
			Kw->SetStringField(TEXT("target"), Target);
			TabSubmitAim(TakePath, MarkName, Kw, FText::Format(LOCTEXT("AimTargetSet", "Aim {0} at {1}"), FText::FromString(MarkName),
				FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Target))));
		},
		[CameraPrim](const FString& Target, FText& OutRefusal)
		{
			if (Target == CameraPrim || Target.StartsWith(CameraPrim + TEXT("/")) || CameraPrim.StartsWith(Target + TEXT("/")))
			{
				OutRefusal = LOCTEXT("AimSelf", "That is the camera itself: pick what it should look at.");
				return false;
			}
			return true;
		},
		ETheatrePrimPickKind::AimTarget);
	if (!bArmed)
	{
		S->ReportInputError(TEXT("The aim pick could not start: Blocking mode is not active."));
	}
}

void STheatreBlockingActorTab::ClearAim(const FString& MarkName)
{
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetBoolField(TEXT("clear"), true);
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	TabSubmitAim(S ? S->GetSelectedTakePath() : FString(), MarkName, Kw, FText::Format(LOCTEXT("AimClear", "{0} holds the earlier aim"), FText::FromString(MarkName)));
}

// =========================================================================================================
// "Arrive with" (doc 94 4.4, slice S5)
// =========================================================================================================

namespace
{
	UTheatreShots* TabCurrentShot()
	{
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		return Timeline ? Timeline->GetCurrentShot() : nullptr;
	}

	const TCHAR* TabSyncToneColour(TheatreBlockingCast::ESyncTone Tone)
	{
		switch (Tone)
		{
		case TheatreBlockingCast::ESyncTone::Warning: return TEXT("Theatre.Colours.Warning");
		case TheatreBlockingCast::ESyncTone::Problem: return TEXT("Theatre.Colours.Destructive");
		default: return TEXT("Theatre.Colours.TextSecondary");
		}
	}

	/** The observed take's mark, read live (the status line follows a preview landing without a rebuild). */
	const FTheatreRouteMarkView* TabLiveMark(const FString& MarkName)
	{
		const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		return S ? S->GetView().FindMark(MarkName) : nullptr;
	}
}

void STheatreBlockingActorTab::AddSyncItems(const FTheatreRouteMarkView& Mark, const TSharedRef<SWrapBox>& Row)
{
	const FString MarkName = Mark.Name;
	const bool bIsStart = Mark.Index == 0;

	if (!bIsStart)
	{
		const bool bOpen = SyncFormMark == MarkName;
		// Tray round 2: a small pill in the compact row. Unset reads "Arrive with..." (MY call: "(on its own)" said nothing the pill's
		// absence of a name does not).
		const FText PillLabel = Mark.Sync.bSet ? FText::FromString(TheatreBlockingCast::SyncPillLabel(Mark.Sync)) : LOCTEXT("SyncPillUnset", "Arrive with...");
		Row->AddSlot().VAlign(VAlign_Center)
		[
			MakePill(PillLabel,
				FText::Format(LOCTEXT("SyncPillTipUnset", "{0}\nMake {1} arrive when another character reaches one of its marks (offset after / before). One Ctrl+Z per change."),
					FText::FromString(TheatreBlockingCast::SyncPillLabel(Mark.Sync)), FText::FromString(MarkName)),
				[this, MarkName]()
				{
					if (SyncFormMark == MarkName)
					{
						CloseSyncForm();
					}
					else if (const FTheatreRouteMarkView* M = TabLiveMark(MarkName))
					{
						OpenSyncForm(*M);
					}
				}, true, bOpen)
		];
		// The preview's verdict, bound: it changes when a preview lands, which does not rebuild the tab. SHORT on the card ("late 0.4 s",
		// "with Manny1"); the preview's sentence and the basis ("predicted from Manny1's plan") are the tooltip (lead: "too verbose").
		Row->AddSlot().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.Visibility_Lambda([MarkName]()
			{
				const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
				return (M && M->Sync.bSet) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text_Lambda([MarkName]() -> FText
			{
				const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
				return M ? FText::FromString(TheatreBlockingCast::ShortSyncStatus(M->Sync).Text) : FText::GetEmpty();
			})
			.ToolTipText_Lambda([MarkName]() -> FText
			{
				const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
				if (!M)
				{
					return FText::GetEmpty();
				}
				const FString Basis = TheatreBlockingCast::SyncBasisLine(M->Sync);
				const FString Full = TheatreBlockingCast::SyncStatusLine(M->Sync).Text;
				return FText::FromString(Basis.IsEmpty() ? Full : FString::Printf(TEXT("%s\n%s"), *Full, *Basis));
			})
			.ColorAndOpacity_Lambda([MarkName]() -> FSlateColor
			{
				const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
				return TabColour(TabSyncToneColour(M ? TheatreBlockingCast::ShortSyncStatus(M->Sync).Tone : TheatreBlockingCast::ESyncTone::Neutral));
			})
		];
	}

	// The leader side: so the director sees who depends on this mark before deleting or moving it ("leads Manny2"; the sentence is the tip).
	const FString Note = TheatreBlockingCast::ShortFollowedByNote(Mark.FollowedBy);
	if (!Note.IsEmpty())
	{
		Row->AddSlot().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Note))
			.ToolTipText(FText::FromString(TheatreBlockingCast::FollowedByNote(Mark.FollowedBy)))
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Accent")))
		];
	}
}

TSet<FString> STheatreBlockingActorTab::FindPrimsFollowingThis() const
{
	TSet<FString> Followers;
	const UTheatreShots* Shot = TabCurrentShot();
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	if (!Shot || !S)
	{
		return Followers;
	}
	// prim -> what its CHOSEN take waits for (get_shot_direction's depends_on: sync links, moments, ...). MY call: the chosen take per
	// prim (the one the tray shows and Play / Record use), not every take of it - a loop is between the takes that actually play.
	TMap<FString, TArray<FString>> DependsOn;
	for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
	{
		const UTheatreRouteTake* Take = Pair.Value.Get();
		if (!Take)
		{
			continue;
		}
		const FString Prim = Take->GetRoutePrimPath();
		if (!Prim.IsEmpty() && S->GetChosenTakeForPrim(Shot, Prim) == Take->GetTakePath())
		{
			DependsOn.Add(Prim, Take->GetDependsOnPrims());
		}
	}
	// Everyone who reaches this prim through the dependency edges.
	bool bGrew = true;
	while (bGrew)
	{
		bGrew = false;
		for (const TPair<FString, TArray<FString>>& Pair : DependsOn)
		{
			if (Pair.Key == PrimPath || Followers.Contains(Pair.Key))
			{
				continue;
			}
			for (const FString& Dep : Pair.Value)
			{
				if (Dep == PrimPath || Followers.Contains(Dep))
				{
					Followers.Add(Pair.Key);
					bGrew = true;
					break;
				}
			}
		}
	}
	return Followers;
}

void STheatreBlockingActorTab::OpenSyncForm(const FTheatreRouteMarkView& Mark)
{
	SyncFormMark = Mark.Name;
	SyncFormLeaderPrim.Reset();
	SyncFormLeaderMark.Reset();
	SyncFormOffset.Reset();
	bSyncFormBefore = false;
	// Fresh reads every time the picker opens: another character's marks may have changed since.
	SyncLeaderViews.Reset();
	SyncLeaderErrors.Reset();
	if (Mark.Sync.bSet)
	{
		// Start from what is stored: the leader's prim (from the projection), its mark, the offset as after / before.
		if (const UTheatreRouteTake* Leader = TheatreRoute::FindTakeByPath(TabCurrentShot(), Mark.Sync.LeaderTakePath))
		{
			SyncFormLeaderPrim = Leader->GetRoutePrimPath();
		}
		SyncFormLeaderMark = Mark.Sync.LeaderMark;
		bSyncFormBefore = Mark.Sync.OffsetSeconds < 0.0;
		SyncFormOffset = FMath::Abs(Mark.Sync.OffsetSeconds) < 0.0005 ? FString() : TheatreBlockingCast::FormatSeconds(FMath::Abs(Mark.Sync.OffsetSeconds));
	}
	if (!SyncFormLeaderPrim.IsEmpty())
	{
		const FString Keep = SyncFormLeaderMark;
		ChooseSyncLeader(SyncFormLeaderPrim);
		SyncFormLeaderMark = Keep;
	}
	RequestRebuild();
}

void STheatreBlockingActorTab::CloseSyncForm()
{
	SyncFormMark.Reset();
	SyncFormLeaderPrim.Reset();
	SyncFormLeaderMark.Reset();
	RequestRebuild();
}

void STheatreBlockingActorTab::ChooseSyncLeader(const FString& LeaderPrim)
{
	SyncFormLeaderPrim = LeaderPrim;
	SyncFormLeaderMark.Reset();
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const FString TakePath = S ? S->GetChosenTakeForPrim(TabCurrentShot(), LeaderPrim) : FString();
	if (!TakePath.IsEmpty() && !SyncLeaderViews.Contains(TakePath) && !SyncLeaderReadsInFlight.Contains(TakePath))
	{
		// One querylib.get_route_take, through the open-transaction gate like every Python call of the route editors; the picker
		// says "reading..." until it lands.
		SyncLeaderReadsInFlight.Add(TakePath);
		TWeakPtr<STheatreBlockingActorTab> WeakThis = StaticCastSharedRef<STheatreBlockingActorTab>(AsShared());
		TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, TakePath](bool /*bWasDeferred*/)
		{
			FTheatreRouteTakeView View;
			FString Error;
			const bool bOk = TheatreRouteTakeReader::ReadTakeView(TakePath, View, Error);
			if (const TSharedPtr<STheatreBlockingActorTab> Self = WeakThis.Pin())
			{
				Self->SyncLeaderReadsInFlight.Remove(TakePath);
				if (bOk)
				{
					Self->SyncLeaderViews.Add(TakePath, MoveTemp(View));
				}
				else
				{
					Self->SyncLeaderErrors.Add(TakePath, Error);
				}
				Self->RequestRebuild();
			}
		});
	}
	RequestRebuild();
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeSyncForm(const FTheatreRouteMarkView& Mark)
{
	const FString MarkName = Mark.Name;
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const UTheatreShots* Shot = TabCurrentShot();
	const FString Self = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);
	const TSet<FString> Followers = FindPrimsFollowingThis();

	TSharedRef<SVerticalBox> Form = SNew(SVerticalBox);
	Form->AddSlot().AutoHeight()
	[
		SNew(STextBlock)
		.Text(FText::Format(LOCTEXT("SyncFormTitle", "{0} arrives with..."), FText::FromString(MarkName)))
		.Font(TabFont(TEXT("Theatre.Font.Label")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
	];

	// 1. The character: the other cast characters (v1: characters only, SYNC_NOT_CHARACTER). Ones that already follow this character
	// (directly or through others) are left out, each with a line, because naming one would make a loop (DEPENDENCY_CYCLE).
	TSharedRef<SWrapBox> Characters = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
	TArray<FString> LeftOut;
	int32 NumListed = 0;
	if (Mode)
	{
		for (const FString& Prim : Mode->GetCast())
		{
			if (Prim == PrimPath || !Prim.Contains(TEXT("/chr/")))
			{
				continue;
			}
			const FString Name = FTheatreBlockingMode::GetPrimDisplayName(Prim);
			if (Followers.Contains(Prim))
			{
				LeftOut.Add(FString::Printf(TEXT("%s is not listed: it already follows %s."), *Name, *Self));
				continue;
			}
			const bool bHasTake = S && Shot && !S->GetChosenTakeForPrim(Shot, Prim).IsEmpty();
			++NumListed;
			Characters->AddSlot()
			[
				MakePill(FText::FromString(Name),
					bHasTake ? FText::Format(LOCTEXT("SyncCharTip", "Arrive with one of {0}'s marks"), FText::FromString(Name))
						: FText::Format(LOCTEXT("SyncCharNoTake", "{0} has no Route take yet"), FText::FromString(Name)),
					[this, Prim]() { ChooseSyncLeader(Prim); }, bHasTake, SyncFormLeaderPrim == Prim)
			];
		}
	}
	Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
	[
		NumListed > 0 ? StaticCastSharedRef<SWidget>(Characters)
			: StaticCastSharedRef<SWidget>(SNew(STextBlock)
				.Text(LOCTEXT("SyncNoChars", "No other character in the cast to arrive with."))
				.AutoWrapText(true)
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted"))))
	];
	for (const FString& Line : LeftOut)
	{
		Form->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(FText::FromString(Line))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}

	// 2. That character's marks (START cannot be arrived with: it is the shot's first frame for everyone).
	if (!SyncFormLeaderPrim.IsEmpty())
	{
		const FString LeaderName = FTheatreBlockingMode::GetPrimDisplayName(SyncFormLeaderPrim);
		const FString TakePath = (S && Shot) ? S->GetChosenTakeForPrim(Shot, SyncFormLeaderPrim) : FString();
		const FTheatreRouteTakeView* LeaderView = SyncLeaderViews.Find(TakePath);
		if (const FString* Error = SyncLeaderErrors.Find(TakePath))
		{
			Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("SyncReadError", "{0}'s marks could not be read: {1}"), FText::FromString(LeaderName), FText::FromString(*Error)))
				.AutoWrapText(true)
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Destructive")))
			];
		}
		else if (!LeaderView)
		{
			Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("SyncReading", "reading {0}'s marks..."), FText::FromString(LeaderName)))
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
			];
		}
		else
		{
			TSharedRef<SWrapBox> Marks = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
			for (const FTheatreRouteMarkView& LeaderMark : LeaderView->Marks)
			{
				if (LeaderMark.Index == 0)
				{
					continue;
				}
				const FString LeaderMarkName = LeaderMark.Name;
				Marks->AddSlot()
				[
					MakePill(FText::FromString(FString::Printf(TEXT("%s  %s"), *LeaderMarkName, *LeaderMark.Kind)),
						FText::Format(LOCTEXT("SyncMarkTip", "Arrive with {0} at {1}"), FText::FromString(LeaderName), FText::FromString(LeaderMarkName)),
						[this, LeaderMarkName]() { SyncFormLeaderMark = LeaderMarkName; RequestRebuild(); }, true, SyncFormLeaderMark == LeaderMarkName)
				];
			}
			Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
			[
				LeaderView->Marks.Num() > 1 ? StaticCastSharedRef<SWidget>(Marks)
					: StaticCastSharedRef<SWidget>(SNew(STextBlock)
						.Text(FText::Format(LOCTEXT("SyncNoMarks", "{0} has no marks after START yet."), FText::FromString(LeaderName)))
						.Font(TabFont(TEXT("Theatre.Font.Small")))
						.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted"))))
			];
		}
	}

	// 3. The offset: seconds, after or before. Kept as typed (OnTextChanged), so Set reads it even while the box still has focus.
	Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 4.f, 0.f))
		[
			SNew(SBox)
			.WidthOverride(48.f)
			[
				SNew(SEditableTextBox)
				.Text(FText::FromString(SyncFormOffset))
				.HintText(LOCTEXT("SyncOffsetHint", "0"))
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.SelectAllTextWhenFocused(true)
				.ClearKeyboardFocusOnCommit(true)
				.OnTextChanged_Lambda([this](const FText& NewText) { SyncFormOffset = NewText.ToString(); })
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 4.f, 0.f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("SyncOffsetUnit", "s"))
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 4.f, 0.f))
		[
			MakePill(LOCTEXT("SyncAfter", "after"), LOCTEXT("SyncAfterTip", "Arrive this long after the other character"),
				[this]() { bSyncFormBefore = false; RequestRebuild(); }, true, !bSyncFormBefore)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			MakePill(LOCTEXT("SyncBefore", "before"), LOCTEXT("SyncBeforeTip", "Arrive this long before the other character"),
				[this]() { bSyncFormBefore = true; RequestRebuild(); }, true, bSyncFormBefore)
		]
	];

	// 4. Set / Clear / Cancel.
	TSharedRef<SWrapBox> Actions = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	Actions->AddSlot()
	[
		MakePill(LOCTEXT("SyncSet", "Set"), LOCTEXT("SyncSetTip", "Write it (one Ctrl+Z)"),
			[this, MarkName]() { SubmitSync(MarkName); }, !SyncFormLeaderPrim.IsEmpty() && !SyncFormLeaderMark.IsEmpty(), true)
	];
	if (Mark.Sync.bSet)
	{
		Actions->AddSlot()
		[
			MakePill(LOCTEXT("SyncClear", "Clear"), LOCTEXT("SyncClearTip", "The mark goes back to its own timing (one Ctrl+Z)"),
				[this, MarkName]() { ClearSync(MarkName); }, true, false, false, true)
		];
	}
	Actions->AddSlot()
	[
		MakePill(LOCTEXT("SyncCancel", "Cancel"), LOCTEXT("SyncCancelTip", "Close without changing anything"), [this]() { CloseSyncForm(); })
	];
	Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ Actions ];

	return SNew(SBorder)
		.BorderImage(&RowBrush)
		.Padding(FMargin(6.f, 4.f))
		[
			Form
		];
}

void STheatreBlockingActorTab::SubmitSync(const FString& MarkName)
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const UTheatreShots* Shot = TabCurrentShot();
	if (!S || !Shot)
	{
		return;
	}
	double Offset = 0.0;
	if (!TheatreBlockingCast::ParseOffsetSeconds(SyncFormOffset, bSyncFormBefore, Offset))
	{
		S->ReportInputError(FString::Printf(TEXT("Offset '%s' is not a number of seconds of 0 or more (pick after / before for the direction)."), *SyncFormOffset));
		return;
	}
	const FString LeaderTake = S->GetChosenTakeForPrim(Shot, SyncFormLeaderPrim);
	if (LeaderTake.IsEmpty() || SyncFormLeaderMark.IsEmpty())
	{
		S->ReportInputError(TEXT("Pick the character and its mark to arrive with first."));
		return;
	}
	const FString LeaderName = FTheatreBlockingMode::GetPrimDisplayName(SyncFormLeaderPrim);
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	Kw->SetStringField(TEXT("leader_take_path"), LeaderTake);
	Kw->SetStringField(TEXT("leader_mark"), SyncFormLeaderMark);
	Kw->SetNumberField(TEXT("offset_seconds"), Offset);
	FTheatreRouteSyncView Shown;
	Shown.bSet = true;
	Shown.LeaderCharacter = LeaderName;
	Shown.LeaderMark = SyncFormLeaderMark;
	Shown.OffsetSeconds = Offset;
	// The undo step reads like the pill: "m005: Arrive 0.5 s after Manny1 at m004".
	Submit(TEXT("animlib.set_route_mark_sync"), Kw,
		FText::FromString(FString::Printf(TEXT("%s: %s"), *MarkName, *TheatreBlockingCast::SyncPillLabel(Shown))));
	CloseSyncForm();
}

void STheatreBlockingActorTab::ClearSync(const FString& MarkName)
{
	// No leader_take_path / leader_mark (and no offset) = clear (set_route_mark_sync's own spelling).
	Submit(TEXT("animlib.set_route_mark_sync"), NewKw(MarkName),
		FText::Format(LOCTEXT("SyncClearLabel", "{0}: arrive on its own"), FText::FromString(MarkName)));
	CloseSyncForm();
}

// =========================================================================================================
// Directed takedowns (doc 95 slice C3)
// =========================================================================================================

namespace
{
	const FTheatreRouteBeatView* TabLiveBeat(const FString& MarkName, const FString& BeatName)
	{
		const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
		return M ? M->Beats.FindByPredicate([&BeatName](const FTheatreRouteBeatView& B) { return B.Name == BeatName; }) : nullptr;
	}

	/** A take path -> its character's name ("Manny1"), through the shot's projection; empty when not found. */
	FString TabCharacterOfTake(const FString& TakePath)
	{
		if (TakePath.IsEmpty())
		{
			return FString();
		}
		const UTheatreRouteTake* Take = TheatreRoute::FindTakeByPath(TabCurrentShot(), TakePath);
		return Take ? FTheatreBlockingMode::GetPrimDisplayName(Take->GetRoutePrimPath()) : FString();
	}

	/** The beat card's preview-driven lines, read live (a preview landing does not rebuild the tab). A stale preview (it predates the
	 *  last edit) is treated as "predicting...": a hit time or an arrival from before the edit is never shown as current. */
	TArray<TheatreBlockingPair::FLine> TabPairCardLines(const FString& MarkName, const FString& BeatName)
	{
		const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
		const FTheatreRouteBeatView* B = TabLiveBeat(MarkName, BeatName);
		if (!S || !M || !B)
		{
			return {};
		}
		const FTheatreRouteTakeView& V = S->GetView();
		const bool bStale = V.bPreviewStale;
		const bool bPredicting = bStale || !V.bHasPreview;
		const TheatreBlockingPair::FAuthored A = TheatreBlockingPair::AuthoredOf(*B);
		const TheatreBlockingPair::FPreview P = bStale ? TheatreBlockingPair::FPreview() : TheatreBlockingPair::PreviewOf(*B);
		// The card's SHORT lines, each with its full sentence as the tooltip (lead 2026-10-25: "i feel our messages there are too verbose").
		if (A.IsVictim())
		{
			return TheatreBlockingPair::ShortVictimLines(A, P, bPredicting);
		}
		return TheatreBlockingPair::ShortAttackerLines(A, P, bStale ? TOptional<double>() : M->ArriveSeconds, TabCharacterOfTake(P.Partner.TakePath), bPredicting);
	}

	TheatreBlockingPair::FHeadline TabHeadline(const FString& MarkName, const TArray<FString>& Warnings)
	{
		const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
		if (!S || !M)
		{
			return TheatreBlockingPair::FHeadline();
		}
		const FTheatreRouteTakeView& V = S->GetView();
		TheatreBlockingPair::FHeadlineInput In;
		In.ArriveSeconds = M->ArriveSeconds;
		In.bPreviewStale = V.bPreviewStale;
		// As the beat lines: a stale preview is "predicting..." for the takedown (its late / off-the-spot would describe the marks before the edit).
		In.bPredicting = V.bPreviewStale || !V.bHasPreview;
		if (M->Sync.bSet)
		{
			In.bSyncSet = true;
			In.SyncShort = TheatreBlockingCast::ShortSyncStatus(M->Sync);
			const FString Basis = TheatreBlockingCast::SyncBasisLine(M->Sync);
			In.SyncLong = TheatreBlockingCast::SyncStatusLine(M->Sync).Text + (Basis.IsEmpty() ? FString() : TEXT("\n") + Basis);
		}
		In.FollowedShort = TheatreBlockingCast::ShortFollowedByNote(M->FollowedBy);
		In.FollowedLong = TheatreBlockingCast::FollowedByNote(M->FollowedBy);
		if (const FTheatreRouteBeatView* B = TabPairedBeat(*M))
		{
			In.Pair = TheatreBlockingPair::AuthoredOf(*B);
			In.PairPreview = In.bPredicting ? TheatreBlockingPair::FPreview() : TheatreBlockingPair::PreviewOf(*B);
			In.PairOffsetSeconds = B->OffsetSeconds;
			In.PartnerName = TabCharacterOfTake(In.PairPreview.Partner.TakePath);
		}
		In.Warnings = Warnings;
		return TheatreBlockingPair::CardHeadline(In);
	}

	/** Place / Re-place for the beat as the view holds it now. */
	TheatreBlockingPair::FPlaceDecision TabPlaceDecision(const FString& MarkName, const FString& BeatName)
	{
		const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		const FTheatreRouteMarkView* M = TabLiveMark(MarkName);
		const FTheatreRouteBeatView* B = TabLiveBeat(MarkName, BeatName);
		if (!S || !M || !B)
		{
			return TheatreBlockingPair::FPlaceDecision();
		}
		const FTheatreRouteTakeView& V = S->GetView();
		const bool bLastMark = M->Index == V.Marks.Num() - 1;
		const bool bLastBeat = M->Beats.Num() > 0 && M->Beats.Last().Name == BeatName;
		return TheatreBlockingPair::DecidePlace(TheatreBlockingPair::AuthoredOf(*B), TheatreBlockingPair::PreviewOf(*B), bLastMark && bLastBeat,
			M->Index == 0, !M->PlaceRef.IsEmpty(), V.bPreviewStale);
	}

	TSharedRef<FJsonObject> TabTieKwargs(const FString& LeaderTakePath, const FString& LeaderMark, const FString& LeaderBeat)
	{
		const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
		Kw->SetStringField(TEXT("leader_take_path"), LeaderTakePath);
		Kw->SetStringField(TEXT("leader_mark"), LeaderMark);
		Kw->SetStringField(TEXT("leader_beat"), LeaderBeat);
		return Kw;
	}
}

FString STheatreBlockingActorTab::FindExistingPairedBeat(const FTheatreRouteTakeView& V)
{
	for (const FTheatreRouteMarkView& M : V.Marks)
	{
		for (const FTheatreRouteBeatView& B : M.Beats)
		{
			if (B.Kind == TEXT("paired"))
			{
				return FString::Printf(TEXT("%s on %s"), *B.Name, *M.Name);
			}
		}
	}
	return FString();
}

void STheatreBlockingActorTab::RequestPairReload()
{
	// Queued; the service runs it once no edit is in flight (its tick: bReloadQueued && NumInFlight == 0), so it reads the edited take.
	if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
	{
		S->RequestReload();
	}
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakePairBlock(const FTheatreRouteMarkView& Mark, const FTheatreRouteBeatView& Beat)
{
	const FString MarkName = Mark.Name;
	const FString BeatName = Beat.Name;
	const TheatreBlockingPair::FAuthored A = TheatreBlockingPair::AuthoredOf(Beat);
	TSharedRef<SVerticalBox> Block = SNew(SVerticalBox);
	// Tray round 2 (1c): an attacker's "Attack from" + Place / Re-place at the TOP of the block (filled at the end, shown first).
	TSharedRef<SVerticalBox> Top = SNew(SVerticalBox);
	Block->AddSlot().AutoHeight()[ Top ];

	// 1. The card lines (victim: takedown, strikes + hit times, who attacks; attacker: whom it attacks + arrival, clip, the preview's
	// sentence). Preview-driven, so bound: at most four lines (VictimCardLines / AttackerCardLines), extra slots collapse.
	for (int32 I = 0; I < 4; ++I)
	{
		Block->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.ToolTipText_Lambda([MarkName, BeatName, I]() -> FText
			{
				const TArray<TheatreBlockingPair::FLine> Lines = TabPairCardLines(MarkName, BeatName);
				return Lines.IsValidIndex(I) ? FText::FromString(Lines[I].Tooltip) : FText::GetEmpty();
			})
			.Visibility_Lambda([MarkName, BeatName, I]()
			{
				return TabPairCardLines(MarkName, BeatName).Num() > I ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text_Lambda([MarkName, BeatName, I]() -> FText
			{
				const TArray<TheatreBlockingPair::FLine> Lines = TabPairCardLines(MarkName, BeatName);
				return Lines.IsValidIndex(I) ? FText::FromString(Lines[I].Text) : FText::GetEmpty();
			})
			.Font_Lambda([MarkName, BeatName, I]() -> FSlateFontInfo
			{
				const TArray<TheatreBlockingPair::FLine> Lines = TabPairCardLines(MarkName, BeatName);
				return TabFont(Lines.IsValidIndex(I) && Lines[I].bStrong ? TEXT("Theatre.Font.Label") : TEXT("Theatre.Font.Small"));
			})
			.ColorAndOpacity_Lambda([MarkName, BeatName, I]() -> FSlateColor
			{
				const TArray<TheatreBlockingPair::FLine> Lines = TabPairCardLines(MarkName, BeatName);
				if (!Lines.IsValidIndex(I))
				{
					return TabColour(TEXT("Theatre.Colours.TextSecondary"));
				}
				if (Lines[I].bStrong && Lines[I].Tone == TheatreBlockingCast::ESyncTone::Neutral)
				{
					return TabColour(TEXT("Theatre.Colours.TextPrimary"));
				}
				return TabColour(TabSyncToneColour(Lines[I].Tone));
			})
		];
	}

	// 2. Validity problems (authored: they change only with a re-read, which rebuilds), red; then "Not recordable yet", amber.
	for (const TheatreBlockingPair::FLine& Line : TheatreBlockingPair::ShortProblemLines(A))
	{
		Block->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Line.Text))
			.ToolTipText(FText::FromString(Line.Tooltip))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Destructive")))
		];
	}
	if (TheatreBlockingPair::IsNotRecordableYet(A))
	{
		FString Detail;
		for (const TheatreBlockingPair::FProblem& P : A.Problems)
		{
			if (P.Code == TEXT("PAIR_NOT_BAKED_YET"))
			{
				Detail = P.Detail;
				break;
			}
		}
		Block->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NotRecordableShort", "not recordable yet"))
			.ToolTipText(FText::FromString(Detail.IsEmpty() ? TheatreBlockingPair::NotRecordableLine() : TheatreBlockingPair::NotRecordableLine() + TEXT("\n") + Detail))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")))
		];
	}
	else if (!A.bResolved)
	{
		// An edit's view: the catalogue entry, partner names and problems arrive with the re-read RequestPairReload queued.
		Block->AddSlot().AutoHeight().Padding(FMargin(0.f, 2.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("PairChecking", "checking the takedown..."))
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}

	// 3. Actions.
	TSharedRef<SWrapBox> Actions = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	if (A.IsVictim())
	{
		Actions->AddSlot()
		[
			MakePill(LOCTEXT("PairChangeTakedown", "Change takedown..."), LOCTEXT("PairChangeTakedownTip", "Pick another side or another takedown from the catalogue (one Ctrl+Z)."),
				[this, MarkName, BeatName, Direction = A.Direction]() { OpenTakedownForm(MarkName, BeatName, Direction); }, true, TakedownFormMark == MarkName)
		];
		// Doc 95 "As built (get-up)" (lead 2026-10-26: "go ahead, stays down as default."): "after: stays down / gets up", a 2-way pill row
		// (TheatreBlockingPair::AfterRow: short labels, the explanation in the tooltips). Authored state, so it changes only with a re-read,
		// which rebuilds. One set_route_beat, one Ctrl+Z; picking the current one does nothing.
		const TheatreBlockingPair::FAfterRow AfterChoice = TheatreBlockingPair::AfterRow(A, FTheatreBlockingMode::GetPrimDisplayName(PrimPath));
		if (AfterChoice.bShow)
		{
			TSharedRef<SWrapBox> After = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
			After->AddSlot().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(AfterChoice.Caption))
				.ToolTipText(FText::FromString(AfterChoice.CaptionTooltip))
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
			];
			for (const TheatreBlockingPair::FAfterPill& Pill : AfterChoice.Pills)
			{
				After->AddSlot().VAlign(VAlign_Center)
				[
					MakePill(FText::FromString(Pill.Label), FText::FromString(Pill.Tooltip),
						[this, MarkName, BeatName, Value = Pill.Value, bOn = Pill.bOn]()
						{
							if (!bOn)
							{
								SetPairAfter(MarkName, BeatName, Value);
							}
						}, Pill.bEnabled, Pill.bOn)
				];
			}
			Block->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ After ];
		}
	}
	else if (A.IsAttacker())
	{
		Actions->AddSlot()
		[
			MakePill(A.IsTied() ? LOCTEXT("PairChangeTie", "Change tie...") : LOCTEXT("PairTie", "Tie to takedown..."),
				LOCTEXT("PairTieTip", "Pick whose takedown this character attacks (another character's takedown beat). One Ctrl+Z."),
				[this, MarkName, BeatName]() { OpenTieForm(MarkName, BeatName); }, true, TieFormMark == MarkName)
		];
	}
	Block->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ Actions ];
	if (A.IsAttacker())
	{
		// Tray round 2 (1c): the side first, then Place / Re-place and why it is greyed - all in Top, the block's first rows.
		if (A.IsTied())
		{
			Top->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 4.f))[ MakeAttackSideRow(Mark, A) ];
		}
		TSharedRef<SWrapBox> PlaceRow = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
		Top->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 4.f))[ PlaceRow ];
		// Place / Re-place: enabled only once the preview has the derived spot for THIS tie (bound: the preview lands without a rebuild).
		PlaceRow->AddSlot().VAlign(VAlign_Center)
		[
			SNew(SBorder)
			.BorderImage(&PillBrush)
			.Padding(FMargin(0.f))
			[
				SNew(SButton)
				.ButtonStyle(&FlatStyle)
				.ContentPadding(FMargin(10.f, 3.f))
				.IsFocusable(false)
				.IsEnabled_Lambda([MarkName, BeatName]() { return TabPlaceDecision(MarkName, BeatName).bEnabled; })
				.ToolTipText_Lambda([MarkName, BeatName]() { return FText::FromString(TabPlaceDecision(MarkName, BeatName).Reason); })
				.OnClicked_Lambda([this, MarkName, BeatName]()
				{
					const TheatreBlockingPair::FPlaceDecision D = TabPlaceDecision(MarkName, BeatName);
					if (D.bEnabled)
					{
						SubmitPlace(MarkName, BeatName, D);
					}
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text_Lambda([MarkName, BeatName]() { return FText::FromString(TabPlaceDecision(MarkName, BeatName).Label); })
					.Font(TabFont(TEXT("Theatre.Font.Small")))
					.ColorAndOpacity_Lambda([MarkName, BeatName]() -> FSlateColor
					{
						return TabColour(TabPlaceDecision(MarkName, BeatName).bEnabled ? TEXT("Theatre.Colours.TextPrimary") : TEXT("Theatre.Colours.TextMuted"));
					})
				]
			]
		];
		// Why Place is greyed, said where it can be read (a disabled button's tooltip is easy to miss); beside the button.
		PlaceRow->AddSlot().VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
			.Visibility_Lambda([MarkName, BeatName]()
			{
				const TheatreBlockingPair::FPlaceDecision D = TabPlaceDecision(MarkName, BeatName);
				return (D.bShow && !D.bEnabled && !D.Reason.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.Text_Lambda([MarkName, BeatName]() -> FText
			{
				const TheatreBlockingPair::FPlaceDecision D = TabPlaceDecision(MarkName, BeatName);
				return FText::FromString(TheatreBlockingCast::Shorten(D.Reason, 30));
			})
			.ToolTipText_Lambda([MarkName, BeatName]() -> FText
			{
				const TheatreBlockingPair::FPlaceDecision D = TabPlaceDecision(MarkName, BeatName);
				return FText::FromString(FString::Printf(TEXT("%s: %s"), *D.Label, *D.Reason));
			})
		];
	}
	return Block;
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeAttackSideRow(const FTheatreRouteMarkView& Mark, const TheatreBlockingPair::FAuthored& A)
{
	// Doc 95 "As built (tray layout + takedown setup)" task 3 (lead: "when i tried to place trailer 1 to the right of the paler, and tried
	// to ask for a right side attack, it simply refused"): the side is the VICTIM's, so the attacker could only tie to it as it was. Here
	// the attacker picks it: one pill per side, the catalogue's standing takedown for it in the tooltip; the side NEAREST to where this
	// character comes from is marked. Choosing one rewrites the victim's beat (one Ctrl+Z) and re-places this character right after.
	const FString Self = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);
	const TheatreBlockingPair::FCatalogue Catalogue = TheatreBlockingPair::LoadCatalogue();

	// The nearest side: the victim's facing at its clip start, recovered from the takedown's derived spot for the side it is set to; where
	// this character comes from = its contact mark when that is off the spot (where the user put it), else the mark before it.
	FString Nearest;
	{
		const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
		const FTheatreBlockingTieService* Ties = Mode ? Mode->GetTieService() : nullptr;
		const FTheatreRouteTakeView* VictimView = Ties ? Ties->FindCachedView(A.Leader.TakePath) : nullptr;
		const FTheatreRouteMarkView* VictimMark = VictimView ? VictimView->FindMark(A.LeaderMark) : nullptr;
		const FTheatreRouteBeatView* Beat = Mark.Beats.FindByPredicate([](const FTheatreRouteBeatView& B) { return B.Kind == TEXT("paired"); });
		const TheatreBlockingPair::FPreview P = (Beat && S && !S->GetView().bPreviewStale) ? TheatreBlockingPair::PreviewOf(*Beat) : TheatreBlockingPair::FPreview();
		if (VictimMark && VictimMark->bHasLocation && P.DerivedLocation.IsSet())
		{
			const TOptional<double> Facing = TheatreBlockingPair::VictimFacingFromDerived(VictimMark->Location, P.DerivedLocation.GetValue(), A.Direction);
			const TOptional<double> Off = Mark.bHasLocation ? TheatreBlockingPair::ContactOffCm(P, Mark.Location) : TOptional<double>();
			FVector From = Mark.Location;
			if (Off.IsSet() && Off.GetValue() <= TheatreBlockingPair::GContactStaleCm && S && S->GetView().Marks.IsValidIndex(Mark.Index - 1)
				&& S->GetView().Marks[Mark.Index - 1].bHasLocation)
			{
				From = S->GetView().Marks[Mark.Index - 1].Location;
			}
			if (Facing.IsSet())
			{
				Nearest = TheatreBlockingPair::NearestSide(VictimMark->Location, Facing.GetValue(), From);
			}
		}
	}

	TSharedRef<SWrapBox> Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
	Row->AddSlot().VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("AttackFrom", "Attack from:"))
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
	];
	for (const FString& Side : TheatreBlockingPair::Sides())
	{
		const TheatreBlockingPair::FCatalogueEntry* Entry = TheatreBlockingPair::DefaultEntryFor(Catalogue, Side);
		const bool bCurrent = A.Direction == Side;
		// Main agent 2026-10-25: the chosen side is the one visual accent; "nearest" lives in the tooltip only (a marker on another
		// side read as a second selection).
		const FString Word = TheatreBlockingPair::SideWord(Side);
		const FText Tip = !Entry
			? FText::Format(LOCTEXT("AttackFromNone", "No standing takedown {0} in the clip catalogue."), FText::FromString(TheatreBlockingPair::DirectionPhrase(Side)))
			: bCurrent
				? FText::Format(LOCTEXT("AttackFromCurrent", "Now: {0} ({1})"), FText::FromString(Entry->Label), FText::FromString(TheatreBlockingPair::PickerSecondLine(*Entry)))
				: FText::Format(LOCTEXT("AttackFromTip", "{0} ({1}){2}\nRewrites {3}'s takedown to come {4} (one Ctrl+Z), then re-places {5}."),
					FText::FromString(Entry->Label), FText::FromString(TheatreBlockingPair::PickerSecondLine(*Entry)),
					Side == Nearest ? LOCTEXT("AttackFromNearest", "\nNearest to where this character comes from.") : FText::GetEmpty(),
					FText::FromString(A.Leader.Character.IsEmpty() ? FString(TEXT("the victim")) : A.Leader.Character),
					FText::FromString(TheatreBlockingPair::DirectionPhrase(Side)), FText::FromString(Self));
		Row->AddSlot()
		[
			MakePill(FText::FromString(Word), Tip, [Prim = PrimPath, Side, bCurrent]()
			{
				if (bCurrent)
				{
					return; // already this side
				}
				FString What;
				const bool bOk = FTheatreBlockingTieService::ChangeAttackSide(Prim, Side, What);
				UE_LOG(LogTemp, Display, TEXT("[blocking] takedown side %s: %s"), *Side, *What);
				if (!bOk)
				{
					if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
					{
						S->ReportInputError(What);
					}
				}
			}, Entry != nullptr, bCurrent)
		];
	}
	return Row;
}

void STheatreBlockingActorTab::OpenTakedownForm(const FString& MarkName, const FString& BeatName, const FString& Direction)
{
	CloseTieForm();
	TakedownFormMark = MarkName;
	TakedownFormBeat = BeatName;
	TakedownFormDirection = Direction;
	// Read the catalogue now (a small file; the lead edits it by hand, so never cached across openings). Located exactly as the C++ clip
	// resolver locates it (TheatreBeatClips: the Theatre plugin's Content/Direction/beat_clips.json).
	TakedownCatalogue = TheatreBlockingPair::LoadCatalogue(); // shared with "Attack from" (one path rule)
	RequestRebuild();
}

void STheatreBlockingActorTab::CloseTakedownForm()
{
	TakedownFormMark.Reset();
	TakedownFormBeat.Reset();
	TakedownFormDirection.Reset();
	RequestRebuild();
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeTakedownForm(const FTheatreRouteMarkView& Mark)
{
	const FString MarkName = Mark.Name;
	const FString BeatName = TakedownFormBeat;
	const FTheatreRouteBeatView* Existing = BeatName.IsEmpty() ? nullptr : FindBeat(MarkName, BeatName);
	const FString CurrentVariant = Existing ? Existing->Variant : FString();

	TSharedRef<SVerticalBox> Form = SNew(SVerticalBox);
	Form->AddSlot().AutoHeight()
	[
		SNew(STextBlock)
		.Text(BeatName.IsEmpty()
			? FText::Format(LOCTEXT("TakedownFormTitle", "Takedown on {0}: where does the attacker come from?"), FText::FromString(MarkName))
			: FText::Format(LOCTEXT("TakedownFormChange", "Change takedown {0} on {1}"), FText::FromString(BeatName), FText::FromString(MarkName)))
		.AutoWrapText(true)
		.Font(TabFont(TEXT("Theatre.Font.Label")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
	];

	// 1. The side, relative to where this character faces when the takedown starts (pairDirection).
	TSharedRef<SWrapBox> Sides = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4.f, 4.f));
	for (const TCHAR* Side : { TEXT("front"), TEXT("back"), TEXT("left"), TEXT("right") }) // animlib/_route_take.py PAIR_DIRECTIONS
	{
		const FString SideName = Side;
		Sides->AddSlot()
		[
			MakePill(FText::FromString(TheatreBlockingPair::DirectionPhrase(SideName)),
				FText::Format(LOCTEXT("TakedownSideTip", "The attacker comes {0}, relative to where this character faces when the takedown starts"), FText::FromString(TheatreBlockingPair::DirectionPhrase(SideName))),
				[this, SideName]() { TakedownFormDirection = SideName; RequestRebuild(); }, true, TakedownFormDirection == SideName)
		];
	}
	Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ Sides ];

	if (!TakedownCatalogue.Problem.IsEmpty())
	{
		Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(TakedownCatalogue.Problem))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Destructive")))
		];
	}

	// 2. The catalogue's standing takedowns for that side: the lead's label, the strike text under it. v1 = standing only (lead Q3).
	if (!TakedownFormDirection.IsEmpty())
	{
		const TArray<TheatreBlockingPair::FCatalogueEntry> Entries = TheatreBlockingPair::EntriesFor(TakedownCatalogue, TakedownFormDirection, TEXT("stand"));
		if (Entries.Num() == 0)
		{
			Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.Text(FText::Format(LOCTEXT("TakedownNone", "No standing takedown {0} in the clip catalogue."), FText::FromString(TheatreBlockingPair::DirectionPhrase(TakedownFormDirection))))
				.AutoWrapText(true)
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
			];
		}
		for (const TheatreBlockingPair::FCatalogueEntry& Entry : Entries)
		{
			const bool bCurrent = !CurrentVariant.IsEmpty() && CurrentVariant == Entry.Id;
			const FString Direction = TakedownFormDirection;
			Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
			[
				SNew(SBorder)
				.BorderImage(bCurrent ? &PillOnBrush : &PillBrush)
				.Padding(FMargin(0.f))
				[
					SNew(SButton)
					.ButtonStyle(&FlatStyle)
					.ContentPadding(FMargin(10.f, 4.f))
					.IsFocusable(false)
					.ToolTipText(FText::Format(LOCTEXT("TakedownEntryTip", "{0} ({1}). Writes it now: one Ctrl+Z."), FText::FromString(Entry.Label), FText::FromString(Entry.Id)))
					.OnClicked_Lambda([this, MarkName, BeatName, Direction, Id = Entry.Id, Label = Entry.Label]()
					{
						SubmitTakedown(MarkName, BeatName, Direction, Id, Label);
						return FReply::Handled();
					})
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock)
							.Text(FText::FromString(Entry.Label))
							.Font(TabFont(TEXT("Theatre.Font.Label")))
							.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock)
							.Text(FText::FromString(TheatreBlockingPair::PickerSecondLine(Entry)))
							.Font(TabFont(TEXT("Theatre.Font.Small")))
							.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
						]
					]
				]
			];
		}
	}

	Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("TakedownStandOnly", "Standing takedowns only in this beta."))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			MakePill(LOCTEXT("TakedownCancel", "Cancel"), LOCTEXT("TakedownCancelTip", "Close without changing anything"), [this]() { CloseTakedownForm(); })
		]
	];

	return SNew(SBorder)
		.BorderImage(&RowBrush)
		.Padding(FMargin(6.f, 4.f))
		[
			Form
		];
}

void STheatreBlockingActorTab::SubmitTakedown(const FString& MarkName, const FString& BeatName, const FString& Direction, const FString& VariantId, const FString& Label)
{
	if (Direction.IsEmpty() || VariantId.IsEmpty())
	{
		return;
	}
	const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
	// The intent lives on the victim's beat (doc 95 2.2): side, entry, and the catalogue id as `variant` (one spelling, one hash).
	Kw->SetStringField(TEXT("pair_direction"), Direction);
	Kw->SetStringField(TEXT("pair_entry"), TEXT("stand"));
	Kw->SetStringField(TEXT("variant"), VariantId);
	if (BeatName.IsEmpty())
	{
		Kw->SetStringField(TEXT("kind"), TEXT("paired"));
		Kw->SetStringField(TEXT("pair_role"), TEXT("victim"));
		Kw->SetStringField(TEXT("pair_kind"), TEXT("takedown"));
		Submit(TEXT("animlib.add_route_beat"), Kw,
			FText::Format(LOCTEXT("TakedownAddLabel", "{0}: takedown {1} ({2})"), FText::FromString(MarkName), FText::FromString(TheatreBlockingPair::DirectionPhrase(Direction)), FText::FromString(Label)));
	}
	else
	{
		Kw->SetStringField(TEXT("beat_name"), BeatName);
		// Who attacks this takedown - read BEFORE the edit (an edit's returned view carries no followers).
		TArray<FString> Attackers;
		if (const FTheatreRouteBeatView* Existing = FindBeat(MarkName, BeatName))
		{
			for (const TheatreBlockingPair::FPartner& Attacker : TheatreBlockingPair::AuthoredOf(*Existing).FollowedBy)
			{
				Attackers.AddUnique(Attacker.TakePath);
			}
		}
		Submit(TEXT("animlib.set_route_beat"), Kw,
			FText::Format(LOCTEXT("TakedownSetLabel", "{0}: change takedown to {1} ({2})"), FText::FromString(MarkName), FText::FromString(TheatreBlockingPair::DirectionPhrase(Direction)), FText::FromString(Label)));
		// A changed side / clip moves the spot the attacker must stand on: re-place every attacker tied to this takedown right after.
		FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
		if (FTheatreBlockingTieService* Ties = Mode ? Mode->GetTieService() : nullptr)
		{
			for (const FString& Attacker : Attackers)
			{
				Ties->RequestContactReplace(Attacker, TEXT("takedown changed"));
			}
		}
	}
	RequestPairReload(); // a first takedown: the view had no paired beat, so Submit did not queue it
	CloseTakedownForm();
}

void STheatreBlockingActorTab::OpenTieForm(const FString& MarkName, const FString& BeatName)
{
	CloseTakedownForm();
	TieFormMark = MarkName;
	TieFormBeat = BeatName;
	// Fresh reads every time the picker opens: another character's takedown may have changed since.
	TieViews.Reset();
	TieErrors.Reset();
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const UTheatreShots* Shot = TabCurrentShot();
	const TSet<FString> Followers = FindPrimsFollowingThis();
	if (Mode && S && Shot)
	{
		for (const FString& Prim : Mode->GetCast())
		{
			if (Prim == PrimPath || !Prim.Contains(TEXT("/chr/")) || Followers.Contains(Prim))
			{
				continue;
			}
			const FString TakePath = S->GetChosenTakeForPrim(Shot, Prim);
			if (TakePath.IsEmpty() || TieReadsInFlight.Contains(TakePath))
			{
				continue;
			}
			// One querylib.get_route_take per character, through the open-transaction gate (the "Arrive with" picker's own recipe).
			TieReadsInFlight.Add(TakePath);
			TWeakPtr<STheatreBlockingActorTab> WeakThis = StaticCastSharedRef<STheatreBlockingActorTab>(AsShared());
			TheatreGenAnim::Edit::RunOutsideTransaction([WeakThis, TakePath](bool /*bWasDeferred*/)
			{
				FTheatreRouteTakeView View;
				FString Error;
				const bool bOk = TheatreRouteTakeReader::ReadTakeView(TakePath, View, Error);
				if (const TSharedPtr<STheatreBlockingActorTab> Self = WeakThis.Pin())
				{
					Self->TieReadsInFlight.Remove(TakePath);
					if (bOk)
					{
						Self->TieViews.Add(TakePath, MoveTemp(View));
					}
					else
					{
						Self->TieErrors.Add(TakePath, Error);
					}
					Self->RequestRebuild();
				}
			});
		}
	}
	RequestRebuild();
}

void STheatreBlockingActorTab::CloseTieForm()
{
	TieFormMark.Reset();
	TieFormBeat.Reset();
	RequestRebuild();
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeTieForm(const FTheatreRouteMarkView& Mark)
{
	const FString MarkName = Mark.Name;
	const FString BeatName = TieFormBeat;
	const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const UTheatreShots* Shot = TabCurrentShot();
	const FString Self = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);
	const TSet<FString> Followers = FindPrimsFollowingThis();

	TheatreBlockingPair::FAuthored Current;
	if (const FTheatreRouteBeatView* B = BeatName.IsEmpty() ? nullptr : FindBeat(MarkName, BeatName))
	{
		Current = TheatreBlockingPair::AuthoredOf(*B);
	}

	TSharedRef<SVerticalBox> Form = SNew(SVerticalBox);
	Form->AddSlot().AutoHeight()
	[
		SNew(STextBlock)
		.Text(BeatName.IsEmpty()
			? FText::Format(LOCTEXT("TieFormTitle", "{0} attacks whose takedown?"), FText::FromString(Self))
			: FText::Format(LOCTEXT("TieFormRetie", "Tie {0} on {1} to..."), FText::FromString(BeatName), FText::FromString(MarkName)))
		.AutoWrapText(true)
		.Font(TabFont(TEXT("Theatre.Font.Label")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
	];

	// The other cast characters' chosen takes, as read; a line for each that is still reading / could not be read / has no take.
	TArray<TheatreBlockingPair::FTieSource> Sources;
	TArray<FString> StatusLines;
	bool bAnyReading = false;
	if (Mode && S && Shot)
	{
		for (const FString& Prim : Mode->GetCast())
		{
			if (Prim == PrimPath || !Prim.Contains(TEXT("/chr/")))
			{
				continue;
			}
			TheatreBlockingPair::FTieSource Source;
			Source.Prim = Prim;
			Source.Character = FTheatreBlockingMode::GetPrimDisplayName(Prim);
			Source.bFollowsThis = Followers.Contains(Prim);
			if (Source.bFollowsThis)
			{
				Sources.Add(MoveTemp(Source)); // left out with its line by BuildTieCandidates
				continue;
			}
			Source.TakePath = S->GetChosenTakeForPrim(Shot, Prim);
			if (Source.TakePath.IsEmpty())
			{
				StatusLines.Add(FString::Printf(TEXT("%s has no Route take yet."), *Source.Character));
				continue;
			}
			if (const FString* Error = TieErrors.Find(Source.TakePath))
			{
				StatusLines.Add(FString::Printf(TEXT("%s's takes could not be read: %s"), *Source.Character, **Error));
				continue;
			}
			const FTheatreRouteTakeView* View = TieViews.Find(Source.TakePath);
			if (!View)
			{
				bAnyReading = true;
				StatusLines.Add(FString::Printf(TEXT("reading %s's takedowns..."), *Source.Character));
				continue;
			}
			for (const FTheatreRouteMarkView& M : View->Marks)
			{
				for (const FTheatreRouteBeatView& B : M.Beats)
				{
					if (B.Kind == TEXT("paired"))
					{
						Source.Beats.Add(TheatreBlockingPair::FTieSource::FBeat{ M.Name, B.Name, B.PairJson });
					}
				}
			}
			Sources.Add(MoveTemp(Source));
		}
	}

	TArray<FString> LeftOut;
	const TArray<TheatreBlockingPair::FTieCandidate> Candidates = TheatreBlockingPair::BuildTieCandidates(Sources, S ? S->GetView().TakePath : FString(), Self,
		Current.Leader.TakePath, Current.LeaderMark, Current.LeaderBeat, LeftOut);
	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	for (const TheatreBlockingPair::FTieCandidate& C : Candidates)
	{
		List->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 4.f))
		[
			MakePill(FText::FromString(C.Label),
				C.bEnabled ? FText::Format(LOCTEXT("TieCandidateTip", "{0} attacks this takedown (one Ctrl+Z)"), FText::FromString(Self)) : FText::FromString(C.Why),
				[this, MarkName, BeatName, C]() { SubmitTie(MarkName, BeatName, C.TakePath, C.Mark, C.Beat, C.Label); }, C.bEnabled, C.bCurrent)
		];
		if (!C.bEnabled && !C.Why.IsEmpty())
		{
			List->AddSlot().AutoHeight().Padding(FMargin(8.f, 0.f, 0.f, 4.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(C.Why))
				.AutoWrapText(true)
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
			];
		}
	}
	if (Candidates.Num() == 0 && !bAnyReading)
	{
		List->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("TieNone", "No other character has a takedown yet: on the victim's last mark, + Beat > Takedown..."))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}
	Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))[ List ];
	StatusLines.Append(LeftOut);
	for (const FString& Line : StatusLines)
	{
		Form->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(FText::FromString(Line))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}

	TSharedRef<SWrapBox> Actions = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	if (Current.IsTied())
	{
		Actions->AddSlot()
		[
			MakePill(LOCTEXT("TieClear", "Untie"), LOCTEXT("TieClearTip", "This attack follows nobody (one Ctrl+Z); the card reads broken until it is tied again"),
				[this, MarkName, BeatName]()
				{
					// No leader triple = clear (set_route_beat_pair's own spelling).
					const TSharedRef<FJsonObject> Kw = NewKw(MarkName);
					Kw->SetStringField(TEXT("beat_name"), BeatName);
					Submit(TEXT("animlib.set_route_beat_pair"), Kw, FText::Format(LOCTEXT("TieClearLabel", "{0}: untie {1}"), FText::FromString(MarkName), FText::FromString(BeatName)));
					CloseTieForm();
				}, true, false, false, true)
		];
	}
	Actions->AddSlot()
	[
		MakePill(LOCTEXT("TieCancel", "Cancel"), LOCTEXT("TieCancelTip", "Close without changing anything"), [this]() { CloseTieForm(); })
	];
	Form->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ Actions ];

	return SNew(SBorder)
		.BorderImage(&RowBrush)
		.Padding(FMargin(6.f, 4.f))
		[
			Form
		];
}

void STheatreBlockingActorTab::SubmitTie(const FString& MarkName, const FString& BeatName, const FString& LeaderTakePath, const FString& LeaderMark, const FString& LeaderBeat, const FString& Label)
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	if (!S || LeaderTakePath.IsEmpty() || LeaderMark.IsEmpty() || LeaderBeat.IsEmpty())
	{
		return;
	}
	const FText UndoLabel = FText::Format(LOCTEXT("TieLabel", "{0}: attack {1}"), FText::FromString(MarkName), FText::FromString(Label));
	if (!BeatName.IsEmpty())
	{
		const TSharedRef<FJsonObject> Kw = TabTieKwargs(LeaderTakePath, LeaderMark, LeaderBeat);
		Kw->SetStringField(TEXT("mark_name"), MarkName);
		Kw->SetStringField(TEXT("beat_name"), BeatName);
		Submit(TEXT("animlib.set_route_beat_pair"), Kw, UndoLabel);
	}
	else
	{
		// No attacker beat yet: add it and tie it as ONE batch (one Ctrl+Z). The new beat's name is the take's next serial (b%03d,
		// stagelib/_route_paths.serial_name - add_route_beat names it from nextSerial), so the second step can name it.
		const int32 Serial = S->GetView().NextSerial;
		if (Serial < 1)
		{
			S->ReportInputError(TEXT("This take's next beat name is not known yet; try again in a moment (Theatre.Route.ReloadView re-reads it)."));
			return;
		}
		FTheatreRouteEditStep Add;
		Add.Cmd = TEXT("animlib.add_route_beat");
		Add.Kwargs = NewKw(MarkName);
		Add.Kwargs->SetStringField(TEXT("kind"), TEXT("paired"));
		Add.Kwargs->SetStringField(TEXT("pair_role"), TEXT("attacker"));
		FTheatreRouteEditStep Tie;
		Tie.Cmd = TEXT("animlib.set_route_beat_pair");
		Tie.Kwargs = TabTieKwargs(LeaderTakePath, LeaderMark, LeaderBeat);
		Tie.Kwargs->SetStringField(TEXT("mark_name"), MarkName);
		Tie.Kwargs->SetStringField(TEXT("beat_name"), FString::Printf(TEXT("b%03d"), Serial));
		S->SubmitSteps({ Add, Tie }, UndoLabel);
	}
	RequestPairReload();
	CloseTieForm();
	// Doc 95 "As built (tray layout + takedown setup)" (a): tying also places the contact mark. The spot is the solve preview's (C++, from the
	// victim's pose and the clip pair's offset), which exists only once the tie is stored - so the Re-place runs right after this edit lands,
	// automatically, as its own labelled undo step (MY call; see FTheatreBlockingTieService::ChangeAttackSide for why it cannot be the same
	// step). One action for the director either way.
	if (FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		if (FTheatreBlockingTieService* Ties = Mode->GetTieService())
		{
			Ties->RequestContactReplace(S->GetView().TakePath, TEXT("after the tie"));
		}
	}
}

void STheatreBlockingActorTab::SubmitPlace(const FString& MarkName, const FString& BeatName, const TheatreBlockingPair::FPlaceDecision& Decision)
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	if (!S || !Decision.bEnabled)
	{
		return;
	}
	const TSharedRef<FJsonObject> Place = TabTieKwargs(Decision.LeaderTakePath, Decision.LeaderMark, Decision.LeaderBeat);
	Place->SetArrayField(TEXT("location"), TArray<TSharedPtr<FJsonValue>>{ JNum(Decision.Location.X), JNum(Decision.Location.Y), JNum(Decision.Location.Z) });
	if (Decision.bReplace)
	{
		Place->SetStringField(TEXT("mark_name"), MarkName);
		Submit(TEXT("animlib.place_route_pair_attacker"), Place, FText::Format(LOCTEXT("ReplaceLabel", "Re-place {0} for the takedown"), FText::FromString(MarkName)));
	}
	else
	{
		// Place adds a NEW contact mark with its own tied attacker beat; this beat leaves its old mark in the same batch, so the take never
		// holds two attacks on one takedown (PAIR_TWICE). One Ctrl+Z restores both.
		FTheatreRouteEditStep Remove;
		Remove.Cmd = TEXT("animlib.remove_route_beat");
		Remove.Kwargs = NewKw(MarkName);
		Remove.Kwargs->SetStringField(TEXT("beat_name"), BeatName);
		FTheatreRouteEditStep Add;
		Add.Cmd = TEXT("animlib.place_route_pair_attacker");
		Add.Kwargs = Place;
		S->SubmitSteps({ Remove, Add }, LOCTEXT("PlaceLabel", "Place attacker for the takedown"));
	}
	RequestPairReload();
}

// =========================================================================================================
// The prop take's own row (doc 100 G5 Follow ground; doc 99 H6 Held by / Capture grip / Copy grip from / Discard nudge)
// =========================================================================================================

namespace
{
	/** The prop take chosen for each cast prop that is held (the shot projection's held_by), as copy sources. */
	TArray<TheatreRoutePropTray::FCopySource> TabHeldPropSources(const FString& OwnPrim)
	{
		TArray<TheatreRoutePropTray::FCopySource> Out;
		const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
		const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		UTheatreShots* Shot = TabCurrentShot();
		if (!Mode || !S || !Shot)
		{
			return Out;
		}
		for (const FString& Prim : Mode->GetCast())
		{
			if (Prim == OwnPrim || Prim.Contains(TEXT("/chr/")))
			{
				continue;
			}
			const FString Chosen = S->GetChosenTakeForPrim(Shot, Prim);
			for (const UTheatreRouteTake* T : Shot->GetRouteTakesForPrim(Prim))
			{
				if (T && T->GetTakePath() == Chosen && T->GetBody() == ETheatreRouteBody::Prop && T->GetHeldBy().Num() > 0)
				{
					TheatreRoutePropTray::FCopySource Source;
					Source.TakePath = T->GetTakePath();
					Source.PropName = FTheatreBlockingMode::GetPrimDisplayName(Prim);
					Source.HolderName = FTheatreBlockingMode::GetPrimDisplayName(T->GetHeldBy()[0].Holder);
					Source.Joint = T->GetHeldBy()[0].Joint;
					Out.Add(MoveTemp(Source));
				}
			}
		}
		return Out;
	}

	/** "Holds: rifle_1 (right hand)" for Holder: the CHOSEN take of every prop whose hold names it. Read per paint (the projection
	 *  only; no Python). */
	FString TabHoldsLine(const FString& Holder)
	{
		const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
		UTheatreShots* Shot = TabCurrentShot();
		if (!S || !Shot || Holder.IsEmpty())
		{
			return FString();
		}
		TArray<TPair<FString, FString>> Held;
		TSet<FString> SeenPrims;
		for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
		{
			const UTheatreRouteTake* T = Pair.Value;
			if (!T || T->GetBody() != ETheatreRouteBody::Prop)
			{
				continue;
			}
			const FString Prop = T->GetRoutePrimPath();
			if (SeenPrims.Contains(Prop) || T->GetTakePath() != S->GetChosenTakeForPrim(Shot, Prop))
			{
				continue; // only the take the prop's tab and Play use - an unused alternative does not hold anything
			}
			for (const FTheatreRouteTakeHeldBy& H : T->GetHeldBy())
			{
				if (H.Holder == Holder)
				{
					SeenPrims.Add(Prop);
					Held.Emplace(FTheatreBlockingMode::GetPrimDisplayName(Prop), H.Joint);
					break;
				}
			}
		}
		Held.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B) { return A.Key < B.Key; });
		return TheatreRoutePropTray::HoldsLine(Held);
	}
}

TSharedPtr<SWidget> STheatreBlockingActorTab::MakeHoldsLine()
{
	const FString Holder = PrimPath;
	return SNew(STextBlock)
		.Visibility_Lambda([Holder]() { return TabHoldsLine(Holder).IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
		.Text_Lambda([Holder]() { return FText::FromString(TabHoldsLine(Holder)); })
		.ToolTipText(LOCTEXT("HoldsTip", "Props this character carries. The hold lives on each prop's own tab (Held by), and the prop follows this character's recording: record the character first, then the prop."))
		.AutoWrapText(true)
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")));
}

// =========================================================================================================
// Arms (2026-11-19): weapon stances and actions on a character take, for any weapon
// =========================================================================================================

namespace
{
	/** Room for the items before the marks row; more items scroll inside it. */
	constexpr float TabArmsItemsMaxHeight = 150.f;

	FString UpperWords(const FString& Word)
	{
		// The catalogue's camelCase action names, and the stance tokens, as the tray says them.
		if (Word == TEXT("ads")) { return TEXT("aim down sights"); }
		if (Word == TEXT("hip")) { return TEXT("hip fire"); }
		if (Word == TEXT("dryFire")) { return TEXT("dry fire"); }
		return Word;
	}

	FString UpperAnchorWords(const FTheatreRouteUpperItemView& Item)
	{
		if (Item.AnchorMark.IsEmpty())
		{
			return TEXT("shot start");
		}
		return FString::Printf(TEXT("%s %s"), Item.Anchor == TEXT("depart") ? TEXT("leaves") : TEXT("at"), *Item.AnchorMark);
	}
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeArmsRow(const FTheatreRouteTakeView& V)
{
	const FTheatreRouteArmsView& Arms = V.Arms;
	const bool bWeapon = !Arms.Weapon.IsEmpty();
	const bool bHasStance = V.Upper.ContainsByPredicate([](const FTheatreRouteUpperItemView& I) { return I.Kind == TEXT("stance"); });

	TSharedRef<SWrapBox> Header = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8.f, 4.f));
	FText Status;
	if (bWeapon)
	{
		Status = FText::Format(LOCTEXT("ArmsHolding", "Arms: {0} as a {1} ({2} hand)"),
			FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Arms.Prop)), FText::FromString(Arms.Weapon), FText::FromString(Arms.Hand));
	}
	else if (!V.bArmsReported)
	{
		Status = LOCTEXT("ArmsReading", "Arms: ...");
	}
	else
	{
		Status = Arms.InHand.Num() > 0
			? LOCTEXT("ArmsNotWeapon", "Arms: the prop in hand is not a weapon")
			: LOCTEXT("ArmsNoWeapon", "Arms: no weapon in hand");
	}
	Header->AddSlot()
	[
		SNew(STextBlock)
		.Text(Status)
		.ToolTipText(bWeapon
			? LOCTEXT("ArmsHoldingTip", "Stances and actions this weapon can play. The weapon type is set on the prop's tab (Weapon pill).")
			: LOCTEXT("ArmsNoWeaponTip", "To aim or fire: on the prop's tab set Held by this character, in a hand, and set its Weapon pill (or use a prop that is already a gun)."))
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
	];

	// + Stance: carry / hip / ads - every weapon takes them.
	{
		TArray<FMenuItem> Items;
		for (const FString& Stance : Arms.Stances)
		{
			FMenuItem Item;
			Item.Label = FText::FromString(UpperWords(Stance));
			Item.Tooltip = FText::Format(LOCTEXT("AddStanceItemTip", "Hold the {0} {1} from the selected mark until the next stance (or the shot's end)."),
				FText::FromString(Arms.Weapon), FText::FromString(UpperWords(Stance)));
			Item.Action = [this, Stance]() { AddUpperItem(TEXT("stance"), Stance); };
			Items.Add(MoveTemp(Item));
		}
		Header->AddSlot()
		[
			MakeMenuPill(LOCTEXT("AddStance", "+ Stance"),
				bWeapon ? LOCTEXT("AddStanceTip", "How the character holds the weapon from the selected mark on: hip fire or aim down sights.")
						: LOCTEXT("AddStanceNoWeaponTip", "Needs a weapon in hand (the prop's tab: Held by + Weapon)."),
				MoveTemp(Items), bWeapon && Arms.Stances.Num() > 0)
		];
	}
	// + Action: the weapon's own list (fire, reload, ...) from the clip catalogue.
	{
		TArray<FMenuItem> Items;
		for (const FString& Action : Arms.Actions)
		{
			FMenuItem Item;
			Item.Label = FText::FromString(UpperWords(Action));
			Item.Tooltip = FText::Format(LOCTEXT("AddActionItemTip", "Play the {0} '{1}' clip once at the selected mark (set a length and Loop to repeat it)."),
				FText::FromString(Arms.Weapon), FText::FromString(UpperWords(Action)));
			Item.Action = [this, Action]() { AddUpperItem(TEXT("action"), Action); };
			Items.Add(MoveTemp(Item));
		}
		const bool bCanAct = bWeapon && bHasStance && Arms.Actions.Num() > 0;
		Header->AddSlot()
		[
			MakeMenuPill(LOCTEXT("AddAction", "+ Action"),
				!bWeapon ? LOCTEXT("AddActionNoWeaponTip", "Needs a weapon in hand (the prop's tab: Held by + Weapon).")
				: !bHasStance ? LOCTEXT("AddActionNoStanceTip", "Add a stance first: an action plays from a stance.")
				: Arms.Actions.Num() == 0 ? FText::Format(LOCTEXT("AddActionNoneTip", "The clip list has no actions for a {0}."), FText::FromString(Arms.Weapon))
				: LOCTEXT("AddActionTip", "An action at the selected mark: fire, reload, ..."),
				MoveTemp(Items), bCanAct)
		];
	}

	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	for (const FTheatreRouteUpperItemView& Item : V.Upper)
	{
		List->AddSlot().AutoHeight().Padding(FMargin(12.f, 2.f, 0.f, 2.f))[ MakeUpperItemRow(V, Item) ];
	}

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[ Header ]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox)
			.MaxDesiredHeight(TabArmsItemsMaxHeight)
			.Visibility(V.Upper.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot()[ List ]
			]
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeUpperItemRow(const FTheatreRouteTakeView& V, const FTheatreRouteUpperItemView& Item)
{
	const FString ItemName = Item.Name;
	TSharedRef<SWrapBox> Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8.f, 4.f));

	// What it is - a stance / action can be switched in place; a gesture is shown (the agent adds those) and can be removed.
	if (Item.Kind == TEXT("stance") || Item.Kind == TEXT("action"))
	{
		const bool bStance = Item.Kind == TEXT("stance");
		const TArray<FString>& Choices = bStance ? V.Arms.Stances : V.Arms.Actions;
		const FString Current = bStance ? Item.Stance : Item.Clip;
		TArray<FMenuItem> Items;
		for (const FString& Choice : Choices)
		{
			FMenuItem M;
			M.Label = FText::FromString(UpperWords(Choice));
			M.bChecked = Choice == Current;
			M.Action = [this, ItemName, Choice, bStance]()
			{
				const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
				Kw->SetStringField(bStance ? TEXT("stance") : TEXT("clip"), Choice);
				SetUpperItem(ItemName, Kw, FText::Format(LOCTEXT("UpperChangeLabel", "{0}: {1}"), FText::FromString(ItemName), FText::FromString(UpperWords(Choice))));
			};
			Items.Add(MoveTemp(M));
		}
		// An action named by object path (the agent may pass one) is shown by its asset name.
		FString Shown = Current;
		Current.Split(TEXT("."), nullptr, &Shown, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		Row->AddSlot()
		[
			MakeMenuPill(FText::Format(bStance ? LOCTEXT("StancePill", "Stance: {0}") : LOCTEXT("ActionPill", "Action: {0}"), FText::FromString(UpperWords(Shown))),
				bStance ? LOCTEXT("StancePillTip", "How the weapon is held.") : LOCTEXT("ActionPillTip", "Which of the weapon's clips plays."),
				MoveTemp(Items), Choices.Num() > 0)
		];
	}
	else
	{
		Row->AddSlot()
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("GestureItem", "Gesture: {0} ({1} hand)"), FText::FromString(Item.Gesture), FText::FromString(Item.Hand)))
			.ToolTipText(LOCTEXT("GestureItemTip", "A hand gesture (added by the agent). Its timing can be edited here."))
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
		];
	}

	// From: the shot start or a mark (its arrival, or "leaves" = its departure).
	{
		TArray<FMenuItem> Items;
		{
			FMenuItem M;
			M.Label = LOCTEXT("UpperFromShotStart", "shot start");
			M.bChecked = Item.AnchorMark.IsEmpty();
			M.Action = [this, ItemName]()
			{
				const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
				SetClear(Kw, { TEXT("anchor_mark") });
				SetUpperItem(ItemName, Kw, FText::Format(LOCTEXT("UpperFromStartLabel", "{0} from the shot start"), FText::FromString(ItemName)));
			};
			Items.Add(MoveTemp(M));
		}
		for (const FTheatreRouteMarkView& Mark : V.Marks)
		{
			for (const TCHAR* AnchorWord : { TEXT("arrive"), TEXT("depart") })
			{
				const FString Anchor = AnchorWord;
				const FString MarkName = Mark.Name;
				FMenuItem M;
				M.Label = FText::FromString(FString::Printf(TEXT("%s %s"), Anchor == TEXT("depart") ? TEXT("leaves") : TEXT("at"), *MarkName));
				M.bChecked = Item.AnchorMark == MarkName && (Item.Anchor == Anchor || (Item.Anchor.IsEmpty() && Anchor == TEXT("arrive")));
				M.Action = [this, ItemName, MarkName, Anchor]()
				{
					const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
					Kw->SetStringField(TEXT("anchor_mark"), MarkName);
					Kw->SetStringField(TEXT("anchor"), Anchor);
					SetUpperItem(ItemName, Kw, FText::Format(LOCTEXT("UpperFromMarkLabel", "{0} from {1}"), FText::FromString(ItemName), FText::FromString(MarkName)));
				};
				Items.Add(MoveTemp(M));
			}
		}
		Row->AddSlot()
		[
			MakeMenuPill(FText::Format(LOCTEXT("UpperFromPill", "from: {0}"), FText::FromString(UpperAnchorWords(Item))),
				LOCTEXT("UpperFromPillTip", "What it is timed from. A re-timed route keeps it on its mark."), MoveTemp(Items))
		];
	}
	Row->AddSlot()
	[
		MakeLabeled(LOCTEXT("UpperOffset", "+"),
			MakeTextField(Item.OffsetSeconds != 0.0 ? FString::Printf(TEXT("%g"), Item.OffsetSeconds) : FString(), LOCTEXT("UpperOffsetHint", "0 s"), 52.f,
				[this, ItemName](const FString& Text) { CommitUpperSeconds(ItemName, TEXT("offset_seconds"), Text, false); }))
	];
	const FText LengthHint = Item.Kind == TEXT("stance") ? LOCTEXT("UpperLenStanceHint", "to next")
		: Item.Kind == TEXT("action") ? LOCTEXT("UpperLenActionHint", "clip") : LOCTEXT("UpperLenGestureHint", "s");
	Row->AddSlot()
	[
		MakeLabeled(LOCTEXT("UpperLength", "for"),
			MakeTextField(Item.DurationSeconds.IsSet() ? FString::Printf(TEXT("%g"), Item.DurationSeconds.GetValue()) : FString(), LengthHint, 58.f,
				[this, ItemName](const FString& Text) { CommitUpperSeconds(ItemName, TEXT("duration_seconds"), Text, true); }))
	];
	if (Item.Kind == TEXT("action"))
	{
		const bool bLoop = Item.bLoop;
		Row->AddSlot()
		[
			MakePill(LOCTEXT("UpperLoop", "Loop"),
				LOCTEXT("UpperLoopTip", "Repeat the clip for the length set (sustained fire). Needs a length."),
				[this, ItemName, bLoop]()
				{
					const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
					if (bLoop)
					{
						SetClear(Kw, { TEXT("loop") });
					}
					else
					{
						Kw->SetBoolField(TEXT("loop"), true);
					}
					SetUpperItem(ItemName, Kw, FText::Format(bLoop ? LOCTEXT("UpperLoopOff", "{0}: play once") : LOCTEXT("UpperLoopOn", "{0}: loop"), FText::FromString(ItemName)));
				},
				Item.DurationSeconds.IsSet() || bLoop, bLoop)
		];
	}
	if (Item.Kind == TEXT("stance") || Item.Kind == TEXT("action"))
	{
		Row->AddSlot()
		[
			MakeLabeled(LOCTEXT("UpperAim", "aim at"),
				MakeTextField(Item.AimTarget, LOCTEXT("UpperAimHint", "ahead (or a prim path)"), 150.f,
					[this, ItemName](const FString& Text)
					{
						const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
						if (Text.IsEmpty() || Text.Equals(TEXT("ahead"), ESearchCase::IgnoreCase))
						{
							SetClear(Kw, { TEXT("aim_target") });
						}
						else
						{
							Kw->SetStringField(TEXT("aim_target"), Text);
						}
						SetUpperItem(ItemName, Kw, FText::Format(LOCTEXT("UpperAimLabel", "{0}: aim"), FText::FromString(ItemName)));
					}))
		];
	}
	Row->AddSlot()
	[
		MakePill(LOCTEXT("UpperRemove", "Remove"), LOCTEXT("UpperRemoveTip", "Remove this item (one Ctrl+Z brings it back)."),
			[this, ItemName]() { RemoveUpperItem(ItemName); }, true, false, false, true)
	];

	TSharedRef<SVerticalBox> Out = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[ Row ];
	for (const FString& Problem : Item.Problems)
	{
		Out->AddSlot().AutoHeight().Padding(FMargin(4.f, 1.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Problem))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(Item.bProblemsAmberOnly ? TEXT("Theatre.Colours.Warning") : TEXT("Theatre.Colours.Destructive")))
		];
	}
	return Out;
}

void STheatreBlockingActorTab::AddUpperItem(const FString& Kind, const FString& Value)
{
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	if (!S)
	{
		return;
	}
	const FTheatreRouteTakeView& V = S->GetView();
	const FTheatreRouteMarkView* Mark = V.FindMark(S->GetSelectedMark());
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetStringField(TEXT("kind"), Kind);
	Kw->SetStringField(Kind == TEXT("stance") ? TEXT("stance") : TEXT("clip"), Value);
	if (Mark && Mark->Index > 0) // START (or nothing selected) = the shot start
	{
		Kw->SetStringField(TEXT("anchor_mark"), Mark->Name);
	}
	Submit(TEXT("animlib.add_route_upper_item"), Kw,
		FText::Format(LOCTEXT("AddUpperLabel", "{0}: {1} {2}"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath)),
			FText::FromString(Kind), FText::FromString(UpperWords(Value))));
}

void STheatreBlockingActorTab::SetUpperItem(const FString& ItemName, const TSharedRef<FJsonObject>& Kw, const FText& Label)
{
	Kw->SetStringField(TEXT("item_name"), ItemName);
	Submit(TEXT("animlib.set_route_upper_item"), Kw, Label);
}

void STheatreBlockingActorTab::CommitUpperSeconds(const FString& ItemName, const TCHAR* Field, const FString& Text, bool bMustBePositive)
{
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	const FString T = Text.TrimStartAndEnd();
	if (T.IsEmpty())
	{
		SetClear(Kw, { Field });
	}
	else
	{
		double Seconds = 0.0;
		if (!ParseNumber(T, Seconds) || (bMustBePositive && Seconds <= 0.0))
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->ReportInputError(FString::Printf(TEXT("'%s' is not a number of seconds%s (blank = the default)."), *Text,
					bMustBePositive ? TEXT(" greater than 0") : TEXT("")));
			}
			return;
		}
		Kw->SetNumberField(Field, Seconds);
	}
	SetUpperItem(ItemName, Kw, FText::Format(LOCTEXT("UpperSecondsLabel", "{0}: timing"), FText::FromString(ItemName)));
}

void STheatreBlockingActorTab::RemoveUpperItem(const FString& ItemName)
{
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetStringField(TEXT("item_name"), ItemName);
	Submit(TEXT("animlib.remove_route_upper_item"), Kw, FText::Format(LOCTEXT("RemoveUpperLabel", "Remove {0}"), FText::FromString(ItemName)));
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakePropTakeRow(const FTheatreRouteTakeView& V)
{
	const FTheatreRouteHoldView* Hold = V.Holds.Num() > 0 ? &V.Holds[0] : nullptr;
	// Doc 101: a convoy follower is driven by its leader, so it is never also held (and a held prop never follows): one driver.
	const FTheatreRoutePropFollowView* Follow = V.Follows.Num() > 0 ? &V.Follows[0] : nullptr;
	TSharedRef<SWrapBox> Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8.f, 4.f));
	TSharedRef<SVerticalBox> FollowProblems = SNew(SVerticalBox);

	// ---- Follow ground (doc 100 G5): not on a held prop - the hand moves it, and a held take has only its START mark ----
	if (!Hold)
	{
		TArray<FString> Modes;
		for (const FTheatreRouteMarkView& M : V.Marks)
		{
			Modes.Add(M.HeightMode);
		}
		const TheatreRoutePropTray::EFollowGround State = TheatreRoutePropTray::FollowGroundState(Modes);
		const bool bOn = State == TheatreRoutePropTray::EFollowGround::On;
		const FText Tip = State == TheatreRoutePropTray::EFollowGround::Mixed
			? LOCTEXT("FollowGroundMixedTip", "Some marks follow the ground and some do not, so the take will not record. Click to make every mark follow the ground (one Ctrl+Z).")
			: bOn
				? LOCTEXT("FollowGroundOnTip", "The prop rests on the environment's ground at every frame - height, pitch and roll from the terrain under it; the marks' own heights are ignored. Click to turn it off for every mark (one Ctrl+Z).")
				: LOCTEXT("FollowGroundOffTip", "Off: the prop moves straight between its marks at their own heights. Click to make it rest on the environment's ground (height, pitch and roll from the terrain) - every mark, one Ctrl+Z. New marks follow it too.");
		Row->AddSlot()
		[
			MakePill(FText::FromString(TheatreRoutePropTray::FollowGroundLabel(State)), Tip,
				[this, bOn]() { SetFollowGround(!bOn); }, V.Marks.Num() > 0, bOn, true)
		];
		// ---- Bank into turns (2026-11-04, opt-in): beside Follow ground; not on a held prop either ----
		AddPropBankSlots(V, Row);
	}

	// ---- Held by (doc 99 H6): a cast character, or Not held ----
	TArray<FMenuItem> HolderItems;
	{
		FMenuItem None;
		None.Label = LOCTEXT("NotHeld", "Not held");
		None.Tooltip = LOCTEXT("NotHeldTip", "The prop moves by its own marks. Removing a hold removes its grip too (Ctrl+Z brings both back).");
		None.bChecked = Hold == nullptr;
		None.Action = [this]() { RemoveHold(); };
		HolderItems.Add(MoveTemp(None));
	}
	if (const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
	{
		for (const FString& Prim : Mode->GetCast())
		{
			if (Prim == PrimPath || !Prim.Contains(TEXT("/chr/")))
			{
				continue;
			}
			const FString Name = FTheatreBlockingMode::GetPrimDisplayName(Prim);
			FMenuItem Item;
			Item.Label = FText::FromString(Name);
			Item.Tooltip = FText::Format(LOCTEXT("HolderItemTip", "{0} carries the prop for the whole shot (keeps the joint and grip already set). Record {0} first, then the prop."), FText::FromString(Name));
			Item.bChecked = Hold && Hold->Holder == Prim;
			Item.Action = [this, Prim, Name]()
			{
				SetHolder(Prim, FString(), FText::Format(LOCTEXT("SetHolderLabel", "{0} holds {1}"), FText::FromString(Name),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath))));
			};
			HolderItems.Add(MoveTemp(Item));
		}
	}
	const FString HolderName = Hold ? (Hold->HolderName.IsEmpty() ? FTheatreBlockingMode::GetPrimDisplayName(Hold->Holder) : Hold->HolderName) : FString();
	Row->AddSlot()
	[
		MakeMenuPill(FText::FromString(TheatreRoutePropTray::HeldByLabel(HolderName, Hold ? Hold->Joint : FString())),
			Follow
				? FText::FromString(TheatreRoutePropTray::FollowerCannotBeHeldReason(Follow->LeaderName.IsEmpty() ? FTheatreBlockingMode::GetPrimDisplayName(Follow->Leader) : Follow->LeaderName))
				: LOCTEXT("HeldByTip", "Who carries this prop: a character in the cast holds it at a joint for the whole shot (the prop follows that character's recording)."),
			MoveTemp(HolderItems), Follow == nullptr, true, false)
	];

	// ---- Follows (doc 101): a cast prop leads this one, a convoy ----
	AddPropFollowSlots(V, Row, FollowProblems);

	if (Hold)
	{
		const FString Holder = Hold->Holder;
		// ---- the joint ----
		TArray<FMenuItem> JointItems;
		for (const TCHAR* Joint : { TEXT("hand_r"), TEXT("hand_l"), TEXT("spine_05") }) // _route_holds.JOINT_PRESETS
		{
			FMenuItem Item;
			const FString Words = TheatreRoutePropTray::JointWords(Joint);
			Item.Label = FText::FromString(Words.Left(1).ToUpper() + Words.Mid(1));
			Item.bChecked = Hold->Joint == Joint;
			Item.Action = [this, Holder, JointName = FString(Joint), Words]()
			{
				bHoldJointFieldOpen = false;
				SetHolder(Holder, JointName, FText::Format(LOCTEXT("SetJointLabel", "Hold {0} in the {1}"),
					FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath)), FText::FromString(Words)));
			};
			JointItems.Add(MoveTemp(Item));
		}
		{
			FMenuItem Other;
			Other.Label = LOCTEXT("OtherJoint", "Other joint...");
			Other.Tooltip = LOCTEXT("OtherJointTip", "Type a joint name the character's skeleton has exactly once (not an ik_ joint).");
			Other.bChecked = Hold->Joint != TEXT("hand_r") && Hold->Joint != TEXT("hand_l") && Hold->Joint != TEXT("spine_05");
			Other.Action = [this]() { bHoldJointFieldOpen = true; RequestRebuild(); };
			JointItems.Add(MoveTemp(Other));
		}
		Row->AddSlot()
		[
			MakeMenuPill(FText::Format(LOCTEXT("JointPill", "at: {0}"), FText::FromString(TheatreRoutePropTray::JointWords(Hold->Joint))),
				LOCTEXT("JointPillTip", "Where on the character the prop is held"), MoveTemp(JointItems))
		];
		// ---- Weapon (2026-11-10): what the prop is in this hold - only in a hand (a prop on the back is carried, not used) ----
		if (Hold->Joint == TEXT("hand_r") || Hold->Joint == TEXT("hand_l"))
		{
			TArray<FMenuItem> WeaponItems;
			auto AddWeapon = [this, &WeaponItems, &Hold](const FText& Label, const FText& Tip, const FString& Value)
			{
				FMenuItem Item;
				Item.Label = Label;
				Item.Tooltip = Tip;
				Item.bChecked = Hold->Weapon == Value;
				Item.Action = [this, Value]() { SetHoldWeapon(Value); };
				WeaponItems.Add(MoveTemp(Item));
			};
			AddWeapon(Hold->WeaponFromProp.IsEmpty()
					? LOCTEXT("WeaponFromPropNone", "Whatever the prop is (not a weapon)")
					: FText::Format(LOCTEXT("WeaponFromProp", "Whatever the prop is ({0})"), FText::FromString(Hold->WeaponFromProp)),
				LOCTEXT("WeaponFromPropTip", "Use the prop's own setting. A gun from the kit already knows it is a gun."), FString());
			AddWeapon(LOCTEXT("WeaponRifle", "Rifle"), LOCTEXT("WeaponRifleTip", "Hold it like a rifle: two hands, rifle poses and rifle fire."), TEXT("rifle"));
			AddWeapon(LOCTEXT("WeaponPistol", "Pistol"), LOCTEXT("WeaponPistolTip", "Hold it like a pistol."), TEXT("pistol"));
			AddWeapon(LOCTEXT("WeaponShotgun", "Shotgun"), LOCTEXT("WeaponShotgunTip", "Hold it like a shotgun."), TEXT("shotgun"));
			AddWeapon(LOCTEXT("WeaponNone", "Not a weapon"), LOCTEXT("WeaponNoneTip", "Just carry it, even if the prop is a gun."), TEXT("none"));
			Row->AddSlot()
			[
				MakeMenuPill(FText::FromString(TheatreRoutePropTray::WeaponPillLabel(Hold->Weapon, Hold->WeaponFromProp)),
					LOCTEXT("WeaponPillTip", "What the character holds this as. A weapon lets the character take aim and fire (arms on the character's tab)."),
					MoveTemp(WeaponItems))
			];
		}
		if (bHoldJointFieldOpen)
		{
			Row->AddSlot()
			[
				MakeLabeled(LOCTEXT("OtherJointLabel", "joint"),
					MakeTextField(FString(), LOCTEXT("OtherJointHint", "e.g. weapon_r"), 110.f, [this, Holder](const FString& Text)
					{
						bHoldJointFieldOpen = false;
						SetHolder(Holder, Text, FText::Format(LOCTEXT("SetOtherJointLabel", "Hold {0} at {1}"),
							FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath)), FText::FromString(Text)));
					}))
			];
		}
		// ---- the grip, then its actions ----
		Row->AddSlot()
		[
			SNew(SBox)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(TheatreRoutePropTray::GripLine(Hold->GripLocation, Hold->GripForward, Hold->GripUp, Hold->bGripIsIdentity)))
				.ToolTipText(LOCTEXT("GripTip", "Where the prop sits from the joint, in the joint's own axes (forward, right, up). Set it by dragging the prop into place in the viewport, then Capture grip."))
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextSecondary")))
			]
		];
		Row->AddSlot()
		[
			MakePill(LOCTEXT("CaptureGrip", "Capture grip"),
				LOCTEXT("CaptureGripTip", "Keep the prop where it is now, at this frame, relative to the hand: drag / rotate it into place in the viewport first. The drag is used up (the prop then needs recording again). Ctrl+Z restores the old grip but not the drag."),
				[this]() { CaptureGrip(); }, true, false, true)
		];
		const TArray<TheatreRoutePropTray::FCopySource> Sources = TheatreRoutePropTray::CopySources(TabHeldPropSources(PrimPath), V.TakePath);
		if (Sources.Num() > 0)
		{
			TArray<FMenuItem> CopyItems;
			for (const TheatreRoutePropTray::FCopySource& Source : Sources)
			{
				FMenuItem Item;
				const FString Label = TheatreRoutePropTray::CopySourceLabel(Source);
				Item.Label = FText::FromString(Label);
				Item.Tooltip = LOCTEXT("CopyGripItemTip", "Use that prop's grip AND joint here (it stays with its own character). Meant for the same asset: a rifle's grip on a pistol shows the rifle's offset.");
				Item.Action = [this, TakePath = Source.TakePath, Label]() { CopyGripFrom(TakePath, FText::FromString(Label)); };
				CopyItems.Add(MoveTemp(Item));
			}
			Row->AddSlot()
			[
				MakeMenuPill(LOCTEXT("CopyGripFrom", "Copy grip from"), LOCTEXT("CopyGripFromTip", "Copy the grip of another held prop in the cast (one Ctrl+Z)"), MoveTemp(CopyItems))
			];
		}
		Row->AddSlot()
		[
			MakePill(LOCTEXT("DiscardNudge", "Discard nudge"),
				LOCTEXT("DiscardNudgeTip", "Throw away a viewport drag of this prop in this shot, so it sits where its grip puts it (Record skips a held prop that still has one). Ctrl+Z does not bring it back."),
				[this]() { DiscardNudge(); }, true, false, true)
		];
	}

	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[ Row ];
	Box->AddSlot().AutoHeight()[ FollowProblems ];
	Box->AddSlot().AutoHeight()[ MakeKinematicNotes() ];
	if (Hold)
	{
		for (const FString& Problem : Hold->Problems)
		{
			Box->AddSlot().AutoHeight().Padding(FMargin(0.f, 3.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Problem))
				.AutoWrapText(true)
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Destructive")))
			];
		}
	}
	return Box;
}

void STheatreBlockingActorTab::SetFollowGround(bool bOn)
{
	if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
	{
		S->SubmitFollowGround(bOn); // the console twin (Theatre.Route.FollowGround) runs the same function
	}
}

void STheatreBlockingActorTab::SetHolder(const FString& Holder, const FString& Joint, const FText& Label)
{
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetStringField(TEXT("holder"), Holder);
	const FString J = Joint.TrimStartAndEnd();
	if (!J.IsEmpty())
	{
		Kw->SetStringField(TEXT("joint"), J);
	}
	Submit(TEXT("animlib.set_route_hold"), Kw, Label);
}

void STheatreBlockingActorTab::SetHoldWeapon(const FString& Weapon)
{
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetStringField(TEXT("weapon"), Weapon); // "" = unset (the prop decides)
	const FString Name = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);
	Submit(TEXT("animlib.set_route_hold_weapon"), Kw,
		Weapon.IsEmpty() ? FText::Format(LOCTEXT("HoldWeaponUnsetLabel", "{0}: use the prop's own setting"), FText::FromString(Name))
		: Weapon == TEXT("none") ? FText::Format(LOCTEXT("HoldWeaponNoneLabel", "{0}: not a weapon"), FText::FromString(Name))
		: FText::Format(LOCTEXT("HoldWeaponLabel", "{0}: hold as a {1}"), FText::FromString(Name), FText::FromString(Weapon)));
}

void STheatreBlockingActorTab::RemoveHold()
{
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	if (!S || S->GetView().Holds.Num() == 0)
	{
		return; // not held: nothing to remove
	}
	Submit(TEXT("animlib.remove_route_hold"), MakeShared<FJsonObject>(),
		FText::Format(LOCTEXT("RemoveHoldLabel", "{0} is not held"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath))));
}

void STheatreBlockingActorTab::CaptureGrip()
{
	UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	const UTheatreShots* Shot = TabCurrentShot();
	const AUsdStageActor* StageActor = Shot ? Shot->GetUsdStageActor().Get() : nullptr;
	if (!S)
	{
		return;
	}
	if (!StageActor)
	{
		S->ReportInputError(TEXT("Not captured: the shot's stage is not loaded in the viewport."));
		return;
	}
	// The time the viewport shows = the time a drag's nudge was solved at (TheatreTakeOffsetWriteBack reads the same stage actor time).
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetNumberField(TEXT("frame"), StageActor->GetTime());
	Submit(TEXT("animlib.capture_route_hold_grip"), Kw,
		FText::Format(LOCTEXT("CaptureGripLabel", "Capture grip of {0}"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath))));
}

void STheatreBlockingActorTab::DiscardNudge()
{
	Submit(TEXT("animlib.discard_route_hold_nudge"), MakeShared<FJsonObject>(),
		FText::Format(LOCTEXT("DiscardNudgeLabel", "Discard the nudge of {0}"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(PrimPath))));
}

void STheatreBlockingActorTab::CopyGripFrom(const FString& FromTakePath, const FText& Label)
{
	const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
	Kw->SetStringField(TEXT("from_take_path"), FromTakePath);
	Submit(TEXT("animlib.copy_route_hold_grip"), Kw, FText::Format(LOCTEXT("CopyGripLabel", "Copy grip from {0}"), Label));
}

// =========================================================================================================
// Follows (doc 101 convoy on a prop take, doc 102 follow camera on a camera take). Every write is ONE service edit = one Ctrl+Z; the
// console twins (Theatre.Blocking.Follow.* / CamFollow.*, TheatreBlockingFollowConsole.cpp) call the same service functions.
// =========================================================================================================

namespace
{
	/** A red line under a take row (the hold problems' look). */
	TSharedRef<SWidget> TabFollowProblemLine(const FString& Problem)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(Problem))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Destructive")));
	}
}

void STheatreBlockingActorTab::AddPropFollowSlots(const FTheatreRouteTakeView& V, const TSharedRef<SWrapBox>& Row, const TSharedRef<SVerticalBox>& Problems)
{
	const FTheatreRouteHoldView* Hold = V.Holds.Num() > 0 ? &V.Holds[0] : nullptr;
	const FTheatreRoutePropFollowView* Follow = V.Follows.Num() > 0 ? &V.Follows[0] : nullptr;
	const FString OwnName = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);

	// ---- the leader: a cast prop, or Not following ----
	TArray<FMenuItem> LeaderItems;
	{
		FMenuItem None;
		None.Label = LOCTEXT("FollowNone", "Not following");
		None.Tooltip = LOCTEXT("FollowNoneTip", "The prop moves by its own marks again (it needs a START and at least one more mark to record). Ctrl+Z brings the follow back.");
		None.bChecked = Follow == nullptr;
		None.Action = [OwnName]()
		{
			UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			if (S && S->GetView().Follows.Num() > 0)
			{
				S->SubmitRemovePropFollow(FString(), FText::Format(LOCTEXT("RemoveFollowLabel", "{0} stops following"), FText::FromString(OwnName)));
			}
		};
		LeaderItems.Add(MoveTemp(None));
	}
	for (const FString& Prim : TabFollowCandidates(PrimPath))
	{
		const FString Name = FTheatreBlockingMode::GetPrimDisplayName(Prim);
		FMenuItem Item;
		Item.Label = FText::FromString(Name);
		Item.Tooltip = FText::Format(LOCTEXT("FollowItemTip", "{0} drives along {1}'s recorded path for the whole shot (a new follow starts {2} cm behind; a gap and side offset already set are kept). Record {1} first, then {0}."),
			FText::FromString(OwnName), FText::FromString(Name), FText::FromString(TheatreRoutePropTray::CompactNum(TheatreRoutePropTray::GDefaultFollowSpacingCm)));
		Item.bChecked = Follow && Follow->Leader == Prim;
		Item.Action = [Prim, Name, OwnName]()
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->SubmitPropFollow(FString(), Prim, TOptional<double>(), TOptional<double>(), TOptional<double>(),
					FText::Format(LOCTEXT("SetFollowLabel", "{0} follows {1}"), FText::FromString(OwnName), FText::FromString(Name)));
			}
		};
		LeaderItems.Add(MoveTemp(Item));
	}
	const FString LeaderName = TabFollowedName(V);
	const FString HolderName = Hold ? (Hold->HolderName.IsEmpty() ? FTheatreBlockingMode::GetPrimDisplayName(Hold->Holder) : Hold->HolderName) : FString();
	const FString PillText = Follow
		? TheatreRoutePropTray::PropFollowLabel(LeaderName, Follow->Mode, Follow->SpacingCm, Follow->DelaySeconds, Follow->LateralCm)
		: TheatreRoutePropTray::PropFollowLabel(FString(), FString(), TOptional<double>(), TOptional<double>(), 0.0);
	Row->AddSlot()
	[
		MakeMenuPill(FText::FromString(PillText),
			Hold
				? FText::FromString(TheatreRoutePropTray::HeldCannotFollowReason(HolderName))
				: LOCTEXT("FollowsTip", "Convoy: this prop drives along another cast prop's RECORDED path for the whole shot, a distance or a time behind it, optionally to one side. Its take keeps only its START mark."),
			MoveTemp(LeaderItems), Hold == nullptr, true, false)
	];
	if (!Follow)
	{
		return;
	}

	// ---- the gap: spacing (cm along the leader's path) OR delay (s); switching the mode writes nothing until a number is entered ----
	const FString StoredMode = Follow->Mode == TEXT("delay") ? FString(TEXT("delay")) : FString(TEXT("spacing"));
	const bool bDelay = (FollowGapModeUI.IsEmpty() ? StoredMode : FollowGapModeUI) == TEXT("delay");
	TArray<FMenuItem> ModeItems;
	for (const bool bItemDelay : { false, true })
	{
		FMenuItem Item;
		Item.Label = bItemDelay ? LOCTEXT("FollowGapDelay", "Delay (seconds behind)") : LOCTEXT("FollowGapSpacing", "Spacing (cm behind)");
		Item.Tooltip = bItemDelay
			? LOCTEXT("FollowGapDelayTip", "Where the leader was that long ago: the follower closes up on the leader when it stops. Type the seconds, then Enter.")
			: LOCTEXT("FollowGapSpacingTip", "A distance along the leader's path: the column stops with the leader. Type the cm, then Enter.");
		Item.bChecked = bItemDelay == bDelay;
		Item.Action = [this, bItemDelay, StoredMode]()
		{
			const FString Mode = bItemDelay ? FString(TEXT("delay")) : FString(TEXT("spacing"));
			FollowGapModeUI = Mode == StoredMode ? FString() : Mode;
			RequestRebuild();
		};
		ModeItems.Add(MoveTemp(Item));
	}
	Row->AddSlot()
	[
		MakeMenuPill(bDelay ? LOCTEXT("FollowGapDelayPill", "gap: delay") : LOCTEXT("FollowGapSpacingPill", "gap: spacing"),
			LOCTEXT("FollowGapPillTip", "How far behind the leader: a distance along its path (spacing), or a time (delay)"), MoveTemp(ModeItems))
	];
	TOptional<double> StoredValue;
	if (bDelay == (StoredMode == TEXT("delay")))
	{
		StoredValue = bDelay ? Follow->DelaySeconds : Follow->SpacingCm;
	}
	const FString Leader = Follow->Leader;
	Row->AddSlot()
	[
		MakeLabeled(bDelay ? LOCTEXT("FollowGapSecondsLabel", "s behind") : LOCTEXT("FollowGapCmLabel", "cm behind"),
			MakeTextField(StoredValue.IsSet() ? TheatreRoutePropTray::CompactNum(StoredValue.GetValue()) : FString(),
				bDelay ? LOCTEXT("FollowGapSecondsHint", "e.g. 0.5") : LOCTEXT("FollowGapCmHint", "e.g. 1200"), 64.f,
				[this, bDelay, Leader, OwnName](const FString& Text)
				{
					UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
					double Value = 0.0;
					if (!S || Text.IsEmpty())
					{
						RequestRebuild(); // emptied: show the stored value again
						return;
					}
					if (!ParseNumber(Text, Value))
					{
						S->ReportInputError(FString::Printf(TEXT("Follows: '%s' is not a number."), *Text));
						return;
					}
					FollowGapModeUI.Reset();
					S->SubmitPropFollow(FString(), Leader, bDelay ? TOptional<double>() : TOptional<double>(Value), bDelay ? TOptional<double>(Value) : TOptional<double>(),
						TOptional<double>(),
						FText::Format(bDelay ? LOCTEXT("FollowDelayLabel", "{0} follows {1} s behind") : LOCTEXT("FollowSpacingLabel", "{0} follows {1} cm behind"),
							FText::FromString(OwnName), FText::FromString(TheatreRoutePropTray::CompactNum(Value))));
				}))
	];

	// ---- sideways: + right of the direction of travel, - left ----
	Row->AddSlot()
	[
		SNew(SBox)
		.ToolTipText(LOCTEXT("FollowLateralTip", "Sideways from the leader's path, cm: + to the right of the direction of travel, - to the left (two columns side by side: +300 and -300). 0 = on the path."))
		[
			MakeLabeled(LOCTEXT("FollowLateralLabel", "cm right"),
				MakeTextField(TheatreRoutePropTray::CompactNum(Follow->LateralCm), LOCTEXT("FollowLateralHint", "0"), 56.f,
					[this, Leader, OwnName](const FString& Text)
					{
						UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
						double Value = 0.0;
						if (!S || Text.IsEmpty())
						{
							RequestRebuild();
							return;
						}
						if (!ParseNumber(Text, Value))
						{
							S->ReportInputError(FString::Printf(TEXT("Follows: '%s' is not a number."), *Text));
							return;
						}
						S->SubmitPropFollow(FString(), Leader, TOptional<double>(), TOptional<double>(), TOptional<double>(Value),
							FText::Format(LOCTEXT("FollowLateralEditLabel", "{0} follows {1} cm to the side"), FText::FromString(OwnName),
								FText::FromString(TheatreRoutePropTray::CompactNum(Value))));
					}))
		]
	];

	for (const FString& Problem : Follow->Problems)
	{
		Problems->AddSlot().AutoHeight().Padding(FMargin(0.f, 3.f, 0.f, 0.f))[ TabFollowProblemLine(Problem) ];
	}
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeCameraTakeRow(const FTheatreRouteTakeView& V)
{
	const FTheatreRouteCameraFollowView& CF = V.CameraFollow;
	const FString OwnName = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);
	const FString Vehicle = CF.Vehicle;
	// set_route_camera_follow refuses a take with marks after START (a follow camera is where the vehicle puts it all shot).
	const bool bHasMoreMarks = V.Marks.Num() > 1;
	TSharedRef<SWrapBox> Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(8.f, 4.f));

	// ---- the vehicle: a cast prop, or Not following ----
	TArray<FMenuItem> VehicleItems;
	{
		FMenuItem None;
		None.Label = LOCTEXT("CamFollowNone", "Not following");
		None.Tooltip = LOCTEXT("CamFollowNoneTip", "The camera moves by its own marks again (its START keeps aiming at the vehicle). Ctrl+Z brings the follow back.");
		None.bChecked = !CF.bSet;
		None.Action = [OwnName]()
		{
			UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			if (S && S->GetView().CameraFollow.bSet)
			{
				S->SubmitClearCameraFollow(FString(), FText::Format(LOCTEXT("CamFollowClearLabel", "{0} stops following"), FText::FromString(OwnName)));
			}
		};
		VehicleItems.Add(MoveTemp(None));
	}
	for (const FString& Prim : TabFollowCandidates(PrimPath))
	{
		const FString Name = FTheatreBlockingMode::GetPrimDisplayName(Prim);
		FMenuItem Item;
		Item.Label = FText::FromString(Name);
		Item.bEnabled = !bHasMoreMarks;
		Item.Tooltip = bHasMoreMarks
			? LOCTEXT("CamFollowHasMarksTip", "A follow camera is wherever its vehicle puts it for the whole shot: remove this take's marks after START first.")
			: FText::Format(LOCTEXT("CamFollowItemTip", "The camera rides with {0}'s recording and looks at it (a new follow starts 800 cm behind, 250 cm up: place the camera in the viewport and Capture offset to change that). Record {0} first, then the camera."),
				FText::FromString(Name));
		Item.bChecked = CF.bSet && Vehicle == Prim;
		Item.Action = [Prim, Name, OwnName]()
		{
			if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
			{
				S->SubmitCameraFollow(FString(), Prim, TOptional<double>(), TOptional<bool>(),
					FText::Format(LOCTEXT("CamFollowSetLabel", "{0} follows {1}"), FText::FromString(OwnName), FText::FromString(Name)));
			}
		};
		VehicleItems.Add(MoveTemp(Item));
	}
	Row->AddSlot()
	[
		MakeMenuPill(FText::FromString(TheatreRoutePropTray::CameraFollowLabel(CF.bSet ? TabFollowedName(V) : FString(), CF.Offset)),
			LOCTEXT("CamFollowTip", "Follow camera: the camera rides with a cast prop (a vehicle) for the whole shot, at an offset in the vehicle's own frame (forward / right / up), looking at it. It reads the vehicle's RECORDING."),
			MoveTemp(VehicleItems), true, true, false)
	];
	// ---- Ground clearance (2026-11-04): every camera take, following or not ----
	AddCameraClearanceSlots(V, Row);
	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[ Row ];
	Box->AddSlot().AutoHeight()[ MakeKinematicNotes() ];
	if (!CF.bSet)
	{
		return Box;
	}

	Row->AddSlot()
	[
		MakePill(LOCTEXT("CamFollowCapture", "Capture offset"),
			LOCTEXT("CamFollowCaptureTip", "Keep the camera where it is now, at this frame, relative to the vehicle: scrub to a frame, place the camera in the viewport, then click. The vehicle is read from its recording (record it first). Then Record the camera. One Ctrl+Z."),
			[OwnName]()
			{
				if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
				{
					S->SubmitCaptureCameraFollowOffset(FString(), FString(),
						FText::Format(LOCTEXT("CamFollowCaptureLabel", "Capture follow offset of {0}"), FText::FromString(OwnName)));
				}
			}, true, false, true)
	];
	const bool bHasVehicle = !Vehicle.IsEmpty();
	Row->AddSlot()
	[
		SNew(SBox)
		.IsEnabled(bHasVehicle)
		.ToolTipText(LOCTEXT("CamFollowLagTip", "Seconds the camera trails its spot (0 = rigid). A smooth, critically damped lag: at a steady speed it trails by speed x lag, and never overshoots a stop. 0 to 10."))
		[
			MakeLabeled(LOCTEXT("CamFollowLagLabel", "lag s"),
				MakeTextField(TheatreRoutePropTray::CompactNum(CF.LagSeconds), LOCTEXT("CamFollowLagHint", "0"), 48.f,
					[this, Vehicle, OwnName](const FString& Text)
					{
						UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
						double Value = 0.0;
						if (!S || Text.IsEmpty())
						{
							RequestRebuild();
							return;
						}
						if (!ParseNumber(Text, Value))
						{
							S->ReportInputError(FString::Printf(TEXT("Follow lag: '%s' is not a number of seconds."), *Text));
							return;
						}
						S->SubmitCameraFollow(FString(), Vehicle, TOptional<double>(Value), TOptional<bool>(),
							FText::Format(LOCTEXT("CamFollowLagEditLabel", "{0} follow lag {1} s"), FText::FromString(OwnName), FText::FromString(TheatreRoutePropTray::CompactNum(Value))));
					}))
		]
	];
	const bool bFull = CF.Frame == TEXT("full");
	Row->AddSlot()
	[
		MakePill(bFull ? LOCTEXT("CamFollowPitchRollOn", "Pitch / roll: on") : LOCTEXT("CamFollowPitchRollOff", "Pitch / roll: off"),
			bFull
				? LOCTEXT("CamFollowPitchRollOnTip", "The offset rides the vehicle's pitch and roll too (the camera itself never rolls). Click for heading only.")
				: LOCTEXT("CamFollowPitchRollOffTip", "Heading only: the offset turns with the vehicle's heading, so terrain pitch / roll does not shake the camera. Click to ride pitch and roll too."),
			[Vehicle, OwnName, bFull]()
			{
				if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
				{
					S->SubmitCameraFollow(FString(), Vehicle, TOptional<double>(), TOptional<bool>(!bFull),
						FText::Format(bFull ? LOCTEXT("CamFollowYawLabel", "{0} follows the heading only") : LOCTEXT("CamFollowFullLabel", "{0} follows pitch and roll"),
							FText::FromString(OwnName)));
				}
			}, bHasVehicle, bFull)
	];
	Row->AddSlot()
	[
		MakePill(LOCTEXT("CamFollowClear", "Clear"),
			LOCTEXT("CamFollowClearTip", "The camera stops following (its START keeps aiming at the vehicle). One Ctrl+Z."),
			[OwnName]()
			{
				if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
				{
					S->SubmitClearCameraFollow(FString(), FText::Format(LOCTEXT("CamFollowClearLabel2", "{0} stops following"), FText::FromString(OwnName)));
				}
			}, true, false, false, true)
	];
	return Box;
}

// =========================================================================================================
// 2026-11-04: Ground clearance (camera, on by default) and Bank into turns (prop, opt-in). Every write is ONE service edit = one Ctrl+Z;
// the console twins (Theatre.Blocking.CamClearance / Theatre.Blocking.Bank, TheatreBlockingFollowConsole.cpp) call the same functions.
// =========================================================================================================

namespace
{
	/** theatre_py _route_clearance.DEFAULT_CLEARANCE_CM: what "on" means when the pill turns it back on. */
	constexpr double GTabDefaultClearanceCm = 50.0;
}

void STheatreBlockingActorTab::AddCameraClearanceSlots(const FTheatreRouteTakeView& V, const TSharedRef<SWrapBox>& Row)
{
	if (!V.CameraClearanceCm.IsSet())
	{
		return; // an older theatre_py: nothing reported, nothing guessed
	}
	const double Cm = V.CameraClearanceCm.GetValue();
	const bool bOn = Cm > 0.0;
	const FString OwnName = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);
	Row->AddSlot()
	[
		MakePill(bOn ? FText::Format(LOCTEXT("ClearancePillOn", "Ground clearance: {0} cm"), FText::FromString(TheatreRoutePropTray::CompactNum(Cm)))
				: LOCTEXT("ClearancePillOff", "Ground clearance: off"),
			bOn
				? LOCTEXT("ClearanceOnTip", "The camera is kept at least this high above the environment's ground under it, every frame: where its path would dip lower it rises smoothly a little before and settles after, still aiming at its target (an authored rotation is kept). Click to turn it off for a deliberately low camera (one Ctrl+Z).")
				: LOCTEXT("ClearanceOffTip", "Off: the camera goes exactly where its marks / follow put it, even under the ground. Click to keep it 50 cm above the ground (one Ctrl+Z)."),
			[bOn, OwnName]()
			{
				if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
				{
					S->SubmitCameraClearance(FString(), bOn ? 0.0 : GTabDefaultClearanceCm,
						FText::Format(bOn ? LOCTEXT("ClearanceOffLabel", "{0} may go under the ground") : LOCTEXT("ClearanceOnLabel", "{0} stays above the ground"),
							FText::FromString(OwnName)));
				}
			}, true, bOn)
	];
	if (!bOn)
	{
		return;
	}
	Row->AddSlot()
	[
		SNew(SBox)
		.ToolTipText(LOCTEXT("ClearanceCmTip", "How many cm above the ground the camera is kept (50 by default; 0 turns it off)."))
		[
			MakeLabeled(LOCTEXT("ClearanceCmLabel", "cm above ground"),
				MakeTextField(TheatreRoutePropTray::CompactNum(Cm), LOCTEXT("ClearanceCmHint", "50"), 48.f,
					[this, OwnName](const FString& Text)
					{
						UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
						double Value = 0.0;
						if (!S || Text.IsEmpty())
						{
							RequestRebuild(); // emptied: show the stored value again
							return;
						}
						if (!ParseNumber(Text, Value) || Value < 0.0)
						{
							S->ReportInputError(FString::Printf(TEXT("Ground clearance: '%s' is not a number of cm (0 or more)."), *Text));
							return;
						}
						S->SubmitCameraClearance(FString(), Value,
							FText::Format(LOCTEXT("ClearanceCmEditLabel", "{0} stays {1} cm above the ground"), FText::FromString(OwnName),
								FText::FromString(TheatreRoutePropTray::CompactNum(Value))));
					}))
		]
	];
}

void STheatreBlockingActorTab::AddPropBankSlots(const FTheatreRouteTakeView& V, const TSharedRef<SWrapBox>& Row)
{
	const bool bOn = V.BankStrength > 0.0;
	const FString OwnName = FTheatreBlockingMode::GetPrimDisplayName(PrimPath);
	Row->AddSlot()
	[
		MakePill(bOn ? LOCTEXT("BankPillOn", "Bank into turns: on") : LOCTEXT("BankPillOff", "Bank into turns: off"),
			bOn
				? FText::Format(LOCTEXT("BankOnTip", "The prop leans into its turns like a motorbike (strength 1 = the physical lean for its speed and the turn's tightness, at most {0} deg), rolling about the line its wheels touch the ground on, after Follow ground's tilt. Click to turn it off (one Ctrl+Z)."),
					FText::FromString(TheatreRoutePropTray::CompactNum(V.BankMaxDeg)))
				: LOCTEXT("BankOffTip", "Off: the prop stays upright through its turns (right for cars). Click to make it lean into them like a bike, at the physical lean (one Ctrl+Z)."),
			[bOn, OwnName]()
			{
				if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
				{
					S->SubmitPropBank(FString(), bOn ? 0.0 : 1.0,
						FText::Format(bOn ? LOCTEXT("BankOffLabel", "{0} stays upright in turns") : LOCTEXT("BankOnLabel", "{0} banks into turns"),
							FText::FromString(OwnName)));
				}
			}, true, bOn, true)
	];
	if (!bOn)
	{
		return;
	}
	Row->AddSlot()
	[
		SNew(SBox)
		.ToolTipText(LOCTEXT("BankStrengthTip", "How hard it leans: 1 = physical, 0.5 = half, 1.5 = a dramatic lean (0 to 5; 0 turns it off)."))
		[
			MakeLabeled(LOCTEXT("BankStrengthLabel", "strength"),
				MakeTextField(TheatreRoutePropTray::CompactNum(V.BankStrength), LOCTEXT("BankStrengthHint", "1"), 40.f,
					[this, OwnName](const FString& Text)
					{
						UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
						double Value = 0.0;
						if (!S || Text.IsEmpty())
						{
							RequestRebuild();
							return;
						}
						if (!ParseNumber(Text, Value) || Value < 0.0)
						{
							S->ReportInputError(FString::Printf(TEXT("Bank into turns: '%s' is not a strength (0 or more)."), *Text));
							return;
						}
						S->SubmitPropBank(FString(), Value,
							FText::Format(LOCTEXT("BankStrengthEditLabel", "{0} banks at strength {1}"), FText::FromString(OwnName),
								FText::FromString(TheatreRoutePropTray::CompactNum(Value))));
					}))
		]
	];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeKinematicNotes()
{
	// Bound, not built: the preview lands after the tab was built (like the PreviewMessage line).
	return SNew(STextBlock)
		.Visibility_Lambda([]()
		{
			const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			return (S && S->GetView().KinematicNotes.Num() > 0) ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.Text_Lambda([]()
		{
			const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			return S ? FText::FromString(FString::Join(S->GetView().KinematicNotes, TEXT("\n"))) : FText::GetEmpty();
		})
		.AutoWrapText(true)
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")));
}

#undef LOCTEXT_NAMESPACE
