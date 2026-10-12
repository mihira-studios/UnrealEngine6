// Copyright Mihira Visual Labs Pvt Ltd.

#include "STheatreBlockingActorTab.h"

#include "Blocking/TheatreBlockingMode.h"

#include "FTheatreAppStyle.h"
#include "Widgets/STheatreIconButton.h"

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
	else if (V.Body != TEXT("character"))
	{
		Body->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("NotACharacter", "This is a {0} take. Manual editing in the choreoGRAPH tray covers character takes for now."), FText::FromString(V.Body)))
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
	// The popup is the tray's own recipe (STheatreBlockingTray::MakeAddButton): no menu-stack panel, no OS popup window, opens
	// ABOVE the anchor because the tray sits at the bottom of the screen.
	const TSharedRef<TWeakPtr<SMenuAnchor>> Holder = MakeShared<TWeakPtr<SMenuAnchor>>();
	TSharedPtr<SMenuAnchor> Anchor;

	TSharedRef<SWidget> Result = SAssignNew(Anchor, SMenuAnchor)
		.Placement(MenuPlacement_AboveAnchor)
		.ShowMenuBackground(false)
		.Method(EPopupMethod::UseCurrentWindow)
		.OnGetMenuContent_Lambda([this, Items, Holder]() -> TSharedRef<SWidget>
		{
			TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
			for (const FMenuItem& Item : Items)
			{
				const FText RowLabel = Item.bChecked ? FText::Format(LOCTEXT("MenuChecked", "* {0}"), Item.Label) : Item.Label;
				List->AddSlot().AutoHeight()
				[
					SNew(SButton)
					.ButtonStyle(&FlatStyle)
					.ContentPadding(FMargin(8.f, 5.f))
					.IsFocusable(false)
					.IsEnabled(Item.bEnabled)
					.ToolTipText(Item.Tooltip)
					.OnClicked_Lambda([Action = Item.Action, Holder]()
					{
						if (TSharedPtr<SMenuAnchor> A = Holder->Pin())
						{
							A->SetIsOpen(false);
						}
						if (Action)
						{
							Action();
						}
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(RowLabel)
						.Font(TabFont(TEXT("Theatre.Font.Body")))
						.ColorAndOpacity(TabColour(Item.bEnabled ? TEXT("Theatre.Colours.TextPrimary") : TEXT("Theatre.Colours.TextMuted")))
					]
				];
			}
			return SNew(SBox)
				.Padding(FMargin(0.f, 0.f, 0.f, 8.f))
				[
					SNew(SBorder)
					.BorderImage(FTheatreAppStyle::Get().GetBrush("Theatre.Toast.Background"))
					.Padding(FMargin(6.f))
					[
						SNew(SBox)
						.MinDesiredWidth(170.f)
						[
							List
						]
					]
				];
		})
		[
			SNew(SBorder)
			.BorderImage(bPrimary ? &PillOnBrush : &PillBrush)
			.Padding(FMargin(0.f))
			[
				SNew(SButton)
				.ButtonStyle(&FlatStyle)
				.ContentPadding(bLarge ? FMargin(14.f, 5.f) : FMargin(10.f, 3.f))
				.IsFocusable(false)
				.IsEnabled(bEnabled)
				.ToolTipText(Tooltip)
				.OnClicked_Lambda([Holder]()
				{
					if (TSharedPtr<SMenuAnchor> A = Holder->Pin())
					{
						A->SetIsOpen(!A->IsOpen());
					}
					return FReply::Handled();
				})
				[
					SNew(STextBlock)
					.Text(FText::Format(LOCTEXT("MenuPillLabel", "{0} v"), Label))
					.Font(TabFont(bLarge ? TEXT("Theatre.Font.Label") : TEXT("Theatre.Font.Small")))
					.ColorAndOpacity(TabColour(bEnabled ? TEXT("Theatre.Colours.TextPrimary") : TEXT("Theatre.Colours.TextMuted")))
				]
			]
		];
	*Holder = Anchor;
	return Result;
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
		Item.Tooltip = FText::FromString(Choice.TakePath);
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
	if (Choices.Num() > 1)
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
			return FText::FromString(Line);
		})
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
	];

	if (V.bValid && V.Body == TEXT("character"))
	{
		Bar->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			MakePill(LOCTEXT("AddMark", "+ Mark"), LOCTEXT("AddMarkTip", "Add a mark after the last one (about 2 m ahead); drag its handle in the viewport to place it."),
				[this]() { AddMarkAfterLast(); }, true, true, true)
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
	const bool bIsCharacter = PrimPath.Contains(TEXT("/chr/"));
	if (Choices.Num() > 0)
	{
		// A take exists but could not be read (a hard state): the reason is in the message above; the selector switches takes.
		return SNew(STextBlock)
			.Text(LOCTEXT("TakeUnreadable", "The selected take is not readable (see above). Pick another take, or fix it with the agent."))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Body")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")));
	}
	if (!bIsCharacter)
	{
		return SNew(STextBlock)
			.Text(LOCTEXT("NotCharacterPrim", "Manual Route editing in the choreoGRAPH tray covers characters for now."))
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
				.ToolTipText(LOCTEXT("CreateRouteTakeTip", "Create a Route take for this character with its START mark where it stands. Ctrl+Z removes it again."))
				.OnClicked_Lambda([Prim]()
				{
					if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
					{
						const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
						Kw->SetStringField(TEXT("prim_path"), Prim);
						S->SubmitEdit(TEXT("animlib.create_route_take"), Kw,
							FText::Format(LOCTEXT("CreateTakeLabel", "Create Route take for {0}"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Prim))));
					}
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
		if (I > 0)
		{
			Row->AddSlot().AutoWidth().VAlign(VAlign_Top).Padding(FMargin(6.f, 36.f, 6.f, 0.f))[ MakeLegPill(Mark) ];
		}
		// Fill: a card takes the full row height, so its beat stack has room to scroll inside it.
		Row->AddSlot().AutoWidth().VAlign(VAlign_Fill)[ MakeMarkCard(V, Mark, Mark.Name == Selected) ];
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
	struct FKindRow { const TCHAR* Kind; const TCHAR* Tip; };
	for (const FKindRow& Row : {
		FKindRow{ TEXT("idle"), TEXT("Stand and wait (1 s; edit the length after)") },
		FKindRow{ TEXT("turn"), TEXT("Turn in place (90 degrees to the right; edit after)") },
		FKindRow{ TEXT("lookAround"), TEXT("Look around while waiting") },
		FKindRow{ TEXT("sitOn"), TEXT("Sit on a seat: asks for the place and slot") },
		FKindRow{ TEXT("standUp"), TEXT("Stand up from a seat") },
		FKindRow{ TEXT("lookAt"), TEXT("Look at a prim: asks for the target (stored; not baked until the S4 spike)") } })
	{
		FMenuItem Item;
		Item.Label = FText::FromString(Row.Kind);
		Item.Tooltip = FText::FromString(Row.Tip);
		Item.Action = [this, MarkName, KindName = FString(Row.Kind)]() { AddBeat(MarkName, KindName); };
		BeatKinds.Add(MoveTemp(Item));
	}

	TSharedRef<SWrapBox> Buttons = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6.f, 4.f));
	Buttons->AddSlot()
	[
		MakeMenuPill(LOCTEXT("AddBeat", "+ Beat"), FText::Format(LOCTEXT("AddBeatTip", "Add a beat to {0}: what the character does while it waits here"), FText::FromString(MarkName)), MoveTemp(BeatKinds), true, true, true)
	];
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
			.ToolTipText(FText::Format(LOCTEXT("MarkCardTip", "Select mark {0}. Its handle in the viewport can be dragged."), FText::FromString(MarkName)))
			.OnClicked_Lambda([MarkName]()
			{
				if (UTheatreRouteEditService* S = UTheatreRouteEditService::Get())
				{
					S->SelectMark(MarkName);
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
	if (!DraftKind.IsEmpty() && DraftMark == MarkName)
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 6.f, 0.f, 0.f))[ MakeDraftForm(Mark) ];
	}
	// More than one beat: the stack takes the rest of the card and scrolls inside it. Zero or one: it sits at its natural height.
	if (Mark.Beats.Num() > 1)
	{
		Card->AddSlot().FillHeight(1.f).Padding(FMargin(0.f, 8.f, 0.f, 0.f))[ MakeBeatStack(Mark) ];
	}
	else
	{
		Card->AddSlot().AutoHeight().Padding(FMargin(0.f, 8.f, 0.f, 0.f))[ MakeBeatStack(Mark) ];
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

	TArray<FMenuItem> GaitItems;
	for (const TCHAR* Gait : { TEXT("auto"), TEXT("walk"), TEXT("run") })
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
				MakeMenuPill(FText::FromString(GaitLabel), FText::Format(LOCTEXT("GaitTip", "Gait of the leg into {0}: auto, walk or run"), FText::FromString(MarkName)), MoveTemp(GaitItems))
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

TSharedRef<SWidget> STheatreBlockingActorTab::MakeBeatStack(const FTheatreRouteMarkView& Mark)
{
	TSharedRef<SVerticalBox> Stack = SNew(SVerticalBox);
	Stack->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 4.f))
	[
		SNew(STextBlock)
		.Text(FText::Format(LOCTEXT("BeatsHeader", "BEATS ({0})  -  what it does while waiting here, top to bottom"), FText::AsNumber(Mark.Beats.Num())))
		.Font(TabFont(TEXT("Theatre.Font.Small")))
		.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
	];
	if (Mark.Beats.Num() == 0)
	{
		Stack->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("NoBeats", "No beats: the character does not wait here. Add one with + Beat."))
			.AutoWrapText(true)
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(TEXT("Theatre.Colours.TextMuted")))
		];
		return Stack;
	}

	// The beats stack vertically INSIDE the mark card. With more than one beat the stack scrolls on its own, filling the card's
	// remaining height (the card fills the row); with exactly one beat it is plain, with no scroller.
	TSharedRef<SVerticalBox> Cards = SNew(SVerticalBox);
	for (const FTheatreRouteBeatView& Beat : Mark.Beats)
	{
		Cards->AddSlot().AutoHeight().Padding(FMargin(0.f, 0.f, 0.f, 2.f))[ MakeBeatRow(Mark, Beat) ];
	}
	if (Mark.Beats.Num() <= 1)
	{
		SavedBeatOffsets.Remove(Mark.Name); // a stale offset must not be applied if this card grows a second beat later
		Stack->AddSlot().AutoHeight()[ Cards ];
		return Stack;
	}
	TSharedPtr<SScrollBox> BeatScroll;
	Stack->AddSlot().FillHeight(1.f)
	[
		SAssignNew(BeatScroll, SScrollBox)
		+ SScrollBox::Slot()
		[
			Cards
		]
	];
	BeatScrolls.Add(Mark.Name, BeatScroll);
	return Stack;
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
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("AdvancedLabel", "{0} Advanced{1}"), bOpen ? FText::FromString(TEXT("v")) : FText::FromString(TEXT(">")), bAnySet ? FText::FromString(TEXT(" *")) : FText::GetEmpty()))
			.Font(TabFont(TEXT("Theatre.Font.Small")))
			.ColorAndOpacity(TabColour(bAnySet ? TEXT("Theatre.Colours.Accent") : TEXT("Theatre.Colours.TextMuted")))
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

void STheatreBlockingActorTab::AddMarkAfterLast()
{
	const UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
	if (!S || !S->GetView().bValid || S->GetView().Marks.Num() == 0)
	{
		return;
	}
	const TArray<FTheatreRouteMarkView>& Marks = S->GetView().Marks;
	const FTheatreRouteMarkView& Last = Marks.Last();
	if (!Last.bHasLocation)
	{
		return;
	}
	// About 2 m beyond the last mark along the last leg's direction (+X when there is no leg); the user drags it from there.
	FVector Dir(1.0, 0.0, 0.0);
	if (Marks.Num() >= 2 && Marks[Marks.Num() - 2].bHasLocation)
	{
		FVector Leg = Last.Location - Marks[Marks.Num() - 2].Location;
		Leg.Z = 0.0;
		if (!Leg.IsNearlyZero())
		{
			Dir = Leg.GetSafeNormal();
		}
	}
	const FVector At = Last.Location + Dir * 200.0;
	const TSharedRef<FJsonObject> Kw = NewKw(FString());
	Kw->SetArrayField(TEXT("location"), TArray<TSharedPtr<FJsonValue>>{ JNum(At.X), JNum(At.Y), JNum(At.Z) });
	Submit(TEXT("animlib.add_route_mark"), Kw, LOCTEXT("AddMarkLabel", "Add mark"));
}

void STheatreBlockingActorTab::DeleteMark(const FString& MarkName)
{
	Submit(TEXT("animlib.remove_route_mark"), NewKw(MarkName), FText::Format(LOCTEXT("DeleteMarkLabel", "Delete mark {0}"), FText::FromString(MarkName)));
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

#undef LOCTEXT_NAMESPACE
