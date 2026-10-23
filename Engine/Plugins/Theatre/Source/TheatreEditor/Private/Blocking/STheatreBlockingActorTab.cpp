// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingActorTab.h"

#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreRouteClearanceService.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"

#include "Containers/Ticker.h"
#include "InputCoreTypes.h"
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
					.Text(FText::Format(LOCTEXT("TakeInvalid", "INVALID - this take won't bake until fixed: {0}"), FText::FromString(InvalidReason)))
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
	return SNew(SBorder)
		.BorderImage(bOn ? &PillOnBrush : &PillBrush)
		.Padding(FMargin(0.f))
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(bLarge ? FMargin(14.f, 5.f) : FMargin(10.f, 3.f))
			.IsFocusable(false)
			.IsEnabled(bEnabled)
			.ToolTipText(Tooltip)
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
				.Text(Label)
				.Font(TabFont(bLarge ? TEXT("Theatre.Font.Label") : TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TextToken))
			]
		];
}

TSharedRef<SWidget> STheatreBlockingActorTab::MakeMenuPill(const FText& Label, const FText& Tooltip, TArray<FMenuItem> Items, bool bEnabled, bool bLarge, bool bPrimary)
{
	// The shared drop-down pill (TheatreSlateStyle): the tray's pill look with a chevron icon. The popup is the tray's own recipe (no
	// menu-stack panel, no OS popup window) and opens ABOVE the anchor because the tray sits at the bottom of the screen.
	return SNew(STheatreDropDownPill)
		.Label(Label)
		.ToolTipText(Tooltip)
		.Items(MoveTemp(Items))
		.bEnabled(bEnabled)
		.bLarge(bLarge)
		.bPrimary(bPrimary)
		.CornerRadius(TabPillRadius)
		.Placement(MenuPlacement_AboveAnchor);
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
				Line = FString::Printf(TEXT("predicted %s%.1fs"), View.bPreviewStale ? TEXT("~") : TEXT(""), View.PredictedTotalSeconds);
			}
			if (S->IsBusy())
			{
				Line += Line.IsEmpty() ? TEXT("working...") : TEXT("   working...");
			}
			if (S->IsMarkPlacementArmed())
			{
				Line += Line.IsEmpty() ? TEXT("") : TEXT("   ");
				Line += TEXT("Adding marks: click in the viewport to place the next one (Esc stops)");
			}
			return FText::FromString(Line);
		})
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
		Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox)
			.ToolTipText(LOCTEXT("AddMarksTip", "Add marks: while on, each click in the viewport adds the next mark where you click (on the ground, or on top of an obstacle). Each mark is one Ctrl+Z. Esc or this button again stops."))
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
		// Fill: a card takes the full row height, so its beat stack has room to scroll inside it.
		Row->AddSlot().AutoWidth().VAlign(VAlign_Fill)[ bKinematic ? MakeKinematicCard(V, Mark, Mark.Name == Selected) : MakeMarkCard(V, Mark, Mark.Name == Selected) ];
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
		FKindRow{ TEXT("fall"), TEXT("Fall down and stay down to the end of the shot. Must be the last beat of the last mark: anything after it makes the take INVALID. Stored in the route, but bakes can't play it yet."), true } })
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

	TSharedRef<SWrapBox> Buttons = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	Buttons->AddSlot()
	[
		MakeMenuPill(LOCTEXT("AddBeat", "+ Beat"), FText::Format(LOCTEXT("AddBeatTip", "Add a beat to {0}: what the character does while it waits here"), FText::FromString(MarkName)), MoveTemp(BeatKinds), true, true, true)
	];
	// The mark's traversal (doc 89 AUTHORING CHANGE): judged once per card build, shown by the pill and the verdict lines below.
	const UTheatreRouteEditService* TraversalSource = UTheatreRouteEditService::Get();
	const FTheatreRouteTraversalCheck Traversal = (!bIsStart && TraversalSource && Mark.Events.Num() == 1)
		? TraversalSource->CheckTraversal(MarkName) : FTheatreRouteTraversalCheck();
	if (!bIsStart)
	{
		// A traversal belongs to the leg INTO this mark (the route stores it on the destination mark), so START has none.
		Buttons->AddSlot()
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
		Walk.Label = LOCTEXT("EndWalkOn", "Walk on");
		Walk.Tooltip = LOCTEXT("EndWalkOnTip", "The character keeps walking past this mark. Refused while the mark has beats.");
		Walk.bChecked = Mark.EndBehavior == TEXT("walkOn");
		Walk.Action = [this, MarkName]() { SetEndBehavior(MarkName, TEXT("walkOn")); };
		EndItems.Add(MoveTemp(Walk));
		Buttons->AddSlot()
		[
			MakeMenuPill(FText::Format(LOCTEXT("EndLabel", "End: {0}"), Mark.EndBehavior == TEXT("walkOn") ? LOCTEXT("EndWalkOnShort", "walk on") : LOCTEXT("EndStopShort", "stop")),
				LOCTEXT("EndTip", "What happens at the last mark"), MoveTemp(EndItems), true, true)
		];
	}

	// Header: the select area (name / kind / predicted arrival) fills the card's width; Delete sits in the top-right corner.
	const TSharedRef<SWidget> Header = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Top)
		[
			SNew(SButton)
			.ButtonStyle(&FlatStyle)
			.ContentPadding(FMargin(2.f, 2.f))
			.IsFocusable(false)
			.ToolTipText(FText::Format(LOCTEXT("MarkCardTip", "Select mark {0}: its handle in the viewport is selected with the move gizmo, ready to drag."), FText::FromString(MarkName)))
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
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock)
					.Text_Lambda([MarkName]() -> FText
					{
						const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
						const FTheatreRouteMarkView* M = S ? S->GetView().FindMark(MarkName) : nullptr;
						if (!M)
						{
							return FText::GetEmpty();
						}
						if (!M->ArriveSeconds.IsSet())
						{
							return LOCTEXT("NoArrive", "arrive -");
						}
						return FText::FromString(FString::Printf(TEXT("arrive %s%.1fs"), S->GetView().bPreviewStale ? TEXT("~") : TEXT(""), M->ArriveSeconds.GetValue()));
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
			MakePill(LOCTEXT("DeleteMark", "Delete"),
				bIsStart ? LOCTEXT("DeleteStartTip", "The START mark cannot be deleted") : LOCTEXT("DeleteMarkTip", "Remove this mark (and its beats). Ctrl+Z brings it back."),
				[this, MarkName]() { DeleteMark(MarkName); }, !bIsStart, false, true, true)
		];

	TSharedRef<SVerticalBox> Card = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			Header
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			Buttons
		];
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
	// Doc 94 S7: a close approach to another character on this leg (or while standing here): amber, on BOTH characters' cards.
	if (const UTheatreRouteClearanceService* Clearance = UTheatreRouteClearanceService::Get())
	{
		for (const FTheatreRouteClearanceRow& Row : Clearance->BuildRows(PrimPath, &V))
		{
			if (Row.MarkName == MarkName)
			{
				Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 4.f, 0.f, 0.f))
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("ClearanceCardWarning", "Warning: {0}"), FText::FromString(Row.Text)))
					.ToolTipText(LOCTEXT("ClearanceCardWarningTip", "Centre to centre, from the takes that play. A warning only: recording is never refused. The distance is a setting (Project Settings, Theatre GenAnim & Navigation, Route)."))
					.AutoWrapText(true)
					.Font(TabFont(TEXT("Theatre.Font.Small")))
					.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.Warning")))
				];
			}
		}
	}
	if (!DraftKind.IsEmpty() && DraftMark == MarkName)
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakeDraftForm(Mark) ];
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
			.Text_Lambda([TagPrefix]() -> FText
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
	// More than one item (the traversal's verdict and the beats together): the stack takes the rest of the card and scrolls inside it.
	// Zero or one: it sits at its natural height.
	if (BeatStackItems(Mark) > 1)
	{
		Card->AddSlot().FillHeight(1.f).Padding(FMargin(0.f, 8.f, 0.f, 0.f))[ MakeBeatStack(Mark, Traversal) ];
	}
	else
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 8.f, 0.f, 0.f))[ MakeBeatStack(Mark, Traversal) ];
	}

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
				[
					Card
				]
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
		Fields->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 3.f))
		[
			MakeLabeled(LOCTEXT("DraftPlace", "place"),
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
	if (Mark.Index > 0 && Mark.Events.Num() > 0)
	{
		Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 8.f))[ MakeTraversalStatus(Mark, Traversal) ];
	}
	Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 4.f))
	[
		SNew(STextBlock)
		.Text(FText::Format(LOCTEXT("BeatsHeader", "BEATS ({0})  -  what it does while waiting here, top to bottom"), FText::AsNumber(Mark.Beats.Num())))
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
	];
	if (Mark.Beats.Num() == 0)
	{
		Cards->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoBeats", "No beats: the character does not wait here. Add one with + Beat."))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
	}
	for (const FTheatreRouteBeatView& Beat : Mark.Beats)
	{
		Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 2.f))[ MakeBeatRow(Mark, Beat) ];
	}

	// More than one item and the stack scrolls on its own, filling the card's remaining height (the card fills the row); one or none
	// and it is plain, with no scroller.
	if (BeatStackItems(Mark) <= 1)
	{
		SavedBeatOffsets.Remove(Mark.Name); // a stale offset must not be applied if this card grows a second item later
		return Cards;
	}
	TSharedPtr<SScrollBox> BeatScroll;
	TSharedRef<SWidget> Scroll = SAssignNew(BeatScroll, SScrollBox)
		+ SScrollBox::Slot()
		[
			Cards
		];
	BeatScrolls.Add(Mark.Name, BeatScroll);
	return Scroll;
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
		const FString Rise = Auto.RiseCm.IsSet() ? FString::Printf(TEXT("~%d cm "), FMath::RoundToInt(Auto.RiseCm.GetValue())) : FString();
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
			Sentence = FString::Printf(TEXT("Leave by: drop (%s, %d cm down)"), *How, T.JumpDropCm.IsSet() ? FMath::RoundToInt(T.JumpDropCm.GetValue()) : 0);
		}
		else if (T.JumpClass == TEXT("jump"))
		{
			Sentence = FString::Printf(TEXT("Leave by: jump (%s, %d cm gap)"), *How, T.JumpGapCm.IsSet() ? FMath::RoundToInt(T.JumpGapCm.GetValue()) : 0);
		}
		else
		{
			Sentence = FString::Printf(TEXT("Leave by: jump (%s) - cannot be planned"), *How);
		}
		TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox);
		const auto AddLine = [&Lines](const FString& Text, const TCHAR* Colour, const FString& Tooltip = FString())
		{
			Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(Text))
				.ToolTipText(FText::FromString(Tooltip))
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
		MoveTemp(Items), true, true);
}

TSharedPtr<SWidget> STheatreBlockingActorTab::MakeTraversalNotes(const FTheatreRouteMarkView& Mark, const FTheatreRouteTraversalCheck& Check)
{
	const FString MarkName = Mark.Name;
	const FTheatreRouteTraversalPreview* Preview = TabPreviewTraversal(Mark);
	TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox);
	bool bAny = false;
	const auto AddLine = [&Lines, &bAny](const FText& Text, const TCHAR* Colour, const FText& Tooltip = FText::GetEmpty())
	{
		bAny = true;
		Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Text(Text)
			.ToolTipText(Tooltip)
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
		Lines->AddSlot().AutoHeight().Padding(FMargin(0.f, 1.f))
		[
			SNew(STextBlock)
			.Text(Text)
			.ToolTipText(Tooltip)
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
			.Text(FText::Format(LOCTEXT("TraversalObstacleMissing", "Obstacle missing: {0} is not on the stage. Pick another obstacle, or choose back to auto."), FText::FromString(ObstaclePath)))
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

	// Line 1: kind, name, length, delete.
	TSharedRef<SVerticalBox> Content = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Beat.Kind))
				.Font(TabFont(TEXT("Theatre.Font.Label")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextPrimary")))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				.Text(FText::FromString(BeatName))
				.Font(TabFont(TEXT("Theatre.Font.Small")))
				.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).HAlign(HAlign_Right).Padding(FMargin(8.f, 0.f, 8.f, 0.f))
			[
				MakeLabeled(LOCTEXT("BeatLen", "length"),
					MakeTextField(Beat.DurationSeconds.IsSet() ? FormatNumber(Beat.DurationSeconds.GetValue()) : FString(), LOCTEXT("BeatLenHint", "natural"), 56.f,
						[this, MarkName, BeatName](const FString& T) { CommitBeatDuration(MarkName, BeatName, T); }))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				MakePill(LOCTEXT("DeleteBeat", "Delete"), LOCTEXT("DeleteBeatTip", "Delete this beat. Ctrl+Z brings it back."), [this, MarkName, BeatName]() { DeleteBeat(MarkName, BeatName); }, true, false, false, true)
			]
		];

	// Line 2: the kind's key value (turn amount / look target / seat), only for kinds that have one.
	if (Beat.Kind == TEXT("turn") || Beat.Kind == TEXT("lookAt") || Beat.Kind == TEXT("sitOn"))
	{
		Content->AddSlot().AutoHeight().Padding(FMargin(0.f, 3.f, 0.f, 0.f))[ MakeBeatKeyValue(Mark, Beat) ];
	}

	// Start / length inside the mark's stay: from the solve preview, SHOWN only when it reports them.
	Content->AddSlot().AutoHeight()
	[
		SNew(STextBlock)
		.Visibility_Lambda([MarkName, BeatName]()
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			return (B && (B->OffsetSeconds.IsSet() || B->PreviewDurationSeconds.IsSet())) ? EVisibility::Visible : EVisibility::Collapsed;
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
			if (B->OffsetSeconds.IsSet())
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

	// The preview's verdict on this beat ("modeled" / "partial: duration unknown until baked" / "ignored: ...") and the planner's
	// refusal-to-bake reason for a disabled kind. Hidden when there is nothing to say.
	Content->AddSlot().AutoHeight()
	[
		SNew(STextBlock)
		.Visibility_Lambda([MarkName, BeatName]()
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			return (B && (!B->Status.IsEmpty() || !B->DisabledReason.IsEmpty())) ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.Text_Lambda([MarkName, BeatName]() -> FText
		{
			const FTheatreRouteBeatView* B = FindBeat(MarkName, BeatName);
			if (!B)
			{
				return FText::GetEmpty();
			}
			FString Line;
			if (!B->Status.IsEmpty())
			{
				Line = B->Status;
				if (!B->StatusReason.IsEmpty())
				{
					Line += TEXT(": ") + B->StatusReason;
				}
			}
			if (!B->DisabledReason.IsEmpty())
			{
				Line += (Line.IsEmpty() ? TEXT("") : TEXT("  |  ")) + FString(TEXT("not baked: ")) + B->DisabledReason;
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

	// Advanced (collapsed): provider, variant, elastic, until-shot-end. A marker shows when any of them is set.
	const FString Key = BeatKey(MarkName, BeatName);
	const bool bOpen = AdvancedOpen.Contains(Key);
	const bool bAnySet = !Beat.Provider.IsEmpty() || !Beat.Variant.IsEmpty() || Beat.bElastic || Beat.bUntilShotEnd;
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
	if (bOpen)
	{
		Content->AddSlot().AutoHeight().Padding(FMargin(4.f, 2.f, 0.f, 2.f))[ MakeBeatAdvanced(Mark, Beat) ];
	}

	return SNew(SRouteBeatRow)
		.MarkName(MarkName)
		.BeatName(BeatName)
		.Label(FString::Printf(TEXT("%s %s"), *Beat.Kind, *BeatName))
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
		S->SubmitEdit(Cmd, Kwargs, Label);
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

	TSharedRef<SVerticalBox> Card = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[ Header ]
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ Buttons ];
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
				[
					Card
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

#undef LOCTEXT_NAMESPACE
