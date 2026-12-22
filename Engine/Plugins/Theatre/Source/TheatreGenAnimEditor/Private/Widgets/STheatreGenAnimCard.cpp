// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/STheatreGenAnimCard.h"

#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "TheatreGenAnimEditorSubsystem.h"
#include "TheatreGenAnimLog.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "TheatreGenAnimSettings.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Systems/TheatreTimeline.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Input/DragAndDrop.h"
#include "Input/Reply.h"
#include "Styling/CoreStyle.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"
#include "Widgets/STheatreOverlayCard.h"

#define LOCTEXT_NAMESPACE "TheatreGenAnimCard"

namespace
{
	constexpr float CardWidth = 470.f;
	constexpr float ColDrag = 14.f;
	constexpr float ColIndex = 18.f;
	constexpr float ColKind = 50.f;
	constexpr float ColTravel = 58.f;
	constexpr float ColGait = 78.f;
	constexpr float ColHold = 54.f;
	constexpr float ColTurn = 54.f;

	const FLinearColor ColourStateRed(FColor::FromHex(TEXT("#FF6B6B")));
	const FLinearColor ColourStateAmber(FColor::FromHex(TEXT("#F2B84B")));
	const FLinearColor ColourStateGreen(FColor::FromHex(TEXT("#5FD39A")));
	const FLinearColor ColourStateGrey(FColor::FromHex(TEXT("#4A4D60")));
	const FLinearColor ColourAccent(FColor::FromHex(TEXT("#8B5CF6")));
	const FLinearColor ColourDarkText(FColor::FromHex(TEXT("#101119")));
	const FLinearColor ColourGreenText(FColor::FromHex(TEXT("#0E2A1C")));

	const FTheatreGenAnimMark* FindMarkByName(UTheatreGenAnimTake* Take, const FString& MarkName)
	{
		if (!Take)
		{
			return nullptr;
		}
		for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
		{
			if (Mark.Name == MarkName)
			{
				return &Mark;
			}
		}
		return nullptr;
	}

	FText KindLabel(ETheatreGenAnimMarkKind Kind)
	{
		switch (Kind)
		{
		case ETheatreGenAnimMarkKind::Start: return LOCTEXT("KindStart", "START");
		case ETheatreGenAnimMarkKind::Pass:  return LOCTEXT("KindPass", "PASS");
		case ETheatreGenAnimMarkKind::Stop:  return LOCTEXT("KindStop", "STOP");
		case ETheatreGenAnimMarkKind::Goal:  return LOCTEXT("KindGoal", "GOAL");
		default:                             return LOCTEXT("KindUnknown", "?");
		}
	}

	FText GaitDisplayLabel(UTheatreGenAnimTake* Take, int32 MarkIndex, const FTheatreGenAnimMark& Mark)
	{
		if (Mark.Gait != TEXT("auto"))
		{
			if (Mark.Gait == TEXT("walk"))   return LOCTEXT("GaitWalkVal", "Walk");
			if (Mark.Gait == TEXT("run"))    return LOCTEXT("GaitRunVal", "Run");
			if (Mark.Gait == TEXT("sprint")) return LOCTEXT("GaitSprintVal", "Sprint");
			return FText::FromString(Mark.Gait);
		}

		// D16(2): blank Travel = walk, always - never derived from the prediction in that case.
		if (!Mark.bHasTravelSeconds)
		{
			return LOCTEXT("AutoWalk", "Auto (Walk)");
		}

		if (Take)
		{
			const FTheatreGenAnimPrediction& Prediction = Take->GetPrediction();
			if (Prediction.bValid && Prediction.LegGaitIndex.IsValidIndex(MarkIndex))
			{
				switch (Prediction.LegGaitIndex[MarkIndex])
				{
				case 0: return LOCTEXT("AutoWalk2", "Auto (Walk)");
				case 1: return LOCTEXT("AutoRun", "Auto (Run)");
				case 2: return LOCTEXT("AutoSprint", "Auto (Sprint)");
				default: break;
				}
			}
		}
		return LOCTEXT("AutoPlain", "Auto");
	}

	/** One row's drag-drop payload: which mark is being reordered (doc 55 S4.10). */
	class FTheatreGenAnimMarkDragOp : public FDragDropOperation
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FTheatreGenAnimMarkDragOp, FDragDropOperation)

		FString MarkName;

		static TSharedRef<FTheatreGenAnimMarkDragOp> New(const FString& InMarkName)
		{
			TSharedRef<FTheatreGenAnimMarkDragOp> Op = MakeShared<FTheatreGenAnimMarkDragOp>();
			Op->MarkName = InMarkName;
			Op->Construct();
			return Op;
		}
	};

	DECLARE_DELEGATE_ThreeParams(FOnGenAnimReorderDrop, FString /*SourceMarkName*/, FString /*TargetMarkName*/, bool /*bInsertAfter*/);

	/**
	 * One mark row's drag surface. A dedicated SWidget so OnDragDetected/OnDrop can be overridden
	 * per row (SHorizontalBox/SVerticalBox are concrete engine types with no such hook) - the
	 * bubble-routed OnDrop (FSlateApplication routes it to every widget under the cursor on mouse-up
	 * while dragging, regardless of OnDragOver) means no OnDragOver override is needed for Drop to
	 * fire; this trades a visual drop-indicator (not implemented) for a smaller, robust hook.
	 */
	class SGenAnimMarkRow : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SGenAnimMarkRow) {}
			SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_ARGUMENT(FString, MarkName)
			SLATE_ARGUMENT(bool, bIsStart)
			SLATE_EVENT(FOnGenAnimReorderDrop, OnReorderDrop)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			MarkName = InArgs._MarkName;
			bIsStart = InArgs._bIsStart;
			OnReorderDrop = InArgs._OnReorderDrop;
			ChildSlot [ InArgs._Content.Widget ];
		}

		/**
		 * Opts the grip cell into Slate's drag-detection tracking. Only fires for a press that
		 * reaches this widget at all - the row's SELECTABLE area is a child SButton wrapping every
		 * OTHER cell, which is the deeper hit-test target there and answers its own mouse-down first,
		 * so this handler only ever sees presses that land on the grip cell itself (see BuildMarkRow).
		 * Without this, OnDragDetected below is unreachable: Slate only calls it for a widget that
		 * requested tracking via DetectDrag on the preceding mouse-down.
		 */
		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			if (bIsStart || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
			{
				return FReply::Unhandled();
			}
			return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
		}

		virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override
		{
			// START is fixed (doc 55 S4.10) - never the source of a drag.
			if (bIsStart)
			{
				return FReply::Unhandled();
			}
			return FReply::Handled().BeginDragDrop(FTheatreGenAnimMarkDragOp::New(MarkName));
		}

		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override
		{
			TSharedPtr<FTheatreGenAnimMarkDragOp> Op = DragDropEvent.GetOperationAs<FTheatreGenAnimMarkDragOp>();
			if (!Op.IsValid() || Op->MarkName == MarkName)
			{
				return FReply::Unhandled();
			}

			const float LocalY = MyGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition()).Y;
			const bool bInsertAfter = LocalY > MyGeometry.GetLocalSize().Y * 0.5f;

			// Dropping above START is refused outright (doc 55 S4.10: "drop indicator hidden").
			if (bIsStart && !bInsertAfter)
			{
				return FReply::Unhandled();
			}

			OnReorderDrop.ExecuteIfBound(Op->MarkName, MarkName, bInsertAfter);
			return FReply::Handled();
		}

	private:
		FString MarkName;
		bool bIsStart = false;
		FOnGenAnimReorderDrop OnReorderDrop;
	};

	TSharedRef<SWidget> MakeChip(const TAttribute<FText>& Label, const TAttribute<FSlateColor>& Bg, const TAttribute<FSlateColor>& TextColour)
	{
		return SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(Bg)
			.Padding(FMargin(8.f, 3.f))
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(TextColour)
			];
	}
}

void STheatreGenAnimCard::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(STheatreOverlayCard)
		.Width(CardWidth)
		.Padding(FMargin(14.f, 12.f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
			[
				BuildHeaderRow()
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
			[
				SNew(SBox)
				.Visibility(this, &STheatreGenAnimCard::GetToolRowVisibility)
				.IsEnabled_Lambda([this]() { return !IsGridLocked(); })
				[
					BuildToolRow()
				]
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(SBox)
				.IsEnabled_Lambda([this]() { return !IsGridLocked(); })
				[
					SNew(SVerticalBox)

					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
					[
						BuildGridHeader()
					]

					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SBox)
						.MaxDesiredHeight(280.f)
						[
							SNew(SScrollBox)
							+ SScrollBox::Slot()
							[
								SAssignNew(RowContainer, SVerticalBox)
							]
						]
					]
				]
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				BuildFooter()
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
			[
				SNew(SBox)
				.Visibility(this, &STheatreGenAnimCard::GetProgressVisibility)
				[
					BuildProgressBlock()
				]
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)
			[
				BuildPrimaryButtonRow()
			]
		]
	];

	RebuildRows();
}

STheatreGenAnimCard::~STheatreGenAnimCard()
{
}

void STheatreGenAnimCard::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Sync the Add Marks toggle to the subsystem's armed state - placement can be disarmed from
	// outside this card (Esc, or the section being deselected).
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	if (AddMarksButton.IsValid() && Editor && AddMarksButton->IsToggled() != Editor->IsPlacementArmed())
	{
		AddMarksButton->SetToggled(Editor->IsPlacementArmed(), false);
	}

	// Never rebuild mid-drag: a native Slate drag-drop reorder is in flight and rebuilding the row
	// set would destroy the very row being dragged.
	if (!FSlateApplication::Get().IsDragDropping())
	{
		RebuildIfSignatureChanged();
	}
}

UTheatreGenAnimEditorSubsystem* STheatreGenAnimCard::GetEditor() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimEditorSubsystem>() : nullptr;
}

UTheatreGenAnimTake* STheatreGenAnimCard::GetTake() const
{
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	return Editor ? Editor->GetCardedTake() : nullptr;
}

UTheatreGenAnimBaker* STheatreGenAnimCard::GetBaker() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
}

FOnTheatreGenAnimEditDone STheatreGenAnimCard::EditDone() const
{
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	return Editor ? Editor->MakeEditDone() : FOnTheatreGenAnimEditDone();
}

bool STheatreGenAnimCard::IsThisTakeBaking() const
{
	UTheatreGenAnimTake* Take = GetTake();
	UTheatreGenAnimBaker* Baker = GetBaker();
	return Take && Baker && Baker->IsBaking() && Baker->GetActiveTakePath() == Take->GetTakePath();
}

FString STheatreGenAnimCard::ComputeStructuralSignature() const
{
	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return FString();
	}

	TArray<FString> Order;
	for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
	{
		Order.Add(Mark.Name);
	}

	// Mark order/count (row SET) + the selected mark (the row index font is chosen at build time).
	// F2 integration: CurrentInputHash was dropped from the signature - it changed on every landed
	// field edit, so a Tab-commit (OnUserMovedFocus) rebuilt every row on the next tick and threw away
	// the focus the artist had just moved into the next field. Every per-edit value, including the
	// Auto-gait label (Text_Lambda over GetPrediction), is already attribute-bound and updates live.
	const UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	return Take->GetTakeGuid().ToString() + TEXT("|") + FString::Join(Order, TEXT(",")) + TEXT("|")
		+ (Editor ? Editor->GetSelectedMarkName() : FString());
}

void STheatreGenAnimCard::RebuildIfSignatureChanged()
{
	const FString CurrentSignature = ComputeStructuralSignature();
	if (CurrentSignature == LastBuiltSignature)
	{
		return;
	}
	LastBuiltSignature = CurrentSignature;
	RebuildRows();
}

void STheatreGenAnimCard::RebuildRows()
{
	if (!RowContainer.IsValid())
	{
		return;
	}

	RowContainer->ClearChildren();

	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return;
	}

	for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
	{
		RowContainer->AddSlot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 2.f)
		[
			BuildMarkRow(Mark.Name)
		];
	}
}

void STheatreGenAnimCard::HandleReorderDrop(FString SourceMarkName, FString TargetMarkName, bool bInsertAfter)
{
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	UTheatreGenAnimTake* Take = GetTake();
	if (!Editor || !Take || SourceMarkName == TargetMarkName)
	{
		return;
	}

	TArray<FString> Order;
	for (const FTheatreGenAnimMark& Mark : Take->GetMarks())
	{
		Order.Add(Mark.Name);
	}

	Order.Remove(SourceMarkName);
	int32 InsertAt = Order.IndexOfByKey(TargetMarkName);
	if (InsertAt == INDEX_NONE)
	{
		return;
	}
	if (bInsertAfter)
	{
		++InsertAt;
	}
	// START (index 0) is fixed - never insert at or before it.
	InsertAt = FMath::Max(InsertAt, 1);
	Order.Insert(SourceMarkName, InsertAt);

	Editor->ReorderMarksTo(Order);
}

TSharedRef<SWidget> STheatreGenAnimCard::BuildHeaderRow()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("CardTitle", "Gen Anim Take"))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Heading"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"))
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
		[
			SNew(STextBlock)
			.Text(this, &STheatreGenAnimCard::GetTitleSubtitleText)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
		]

		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
		[
			SNew(SEditableTextBox)
			.Text(this, &STheatreGenAnimCard::GetDisplayNameText)
			.HintText(LOCTEXT("DisplayNameHint", "Display name"))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
			.OnTextCommitted(this, &STheatreGenAnimCard::OnDisplayNameCommitted)
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
		[
			MakeChip(
				TAttribute<FText>(this, &STheatreGenAnimCard::GetStateBadgeText),
				TAttribute<FSlateColor>(this, &STheatreGenAnimCard::GetStateBadgeColor),
				TAttribute<FSlateColor>(this, &STheatreGenAnimCard::GetStateBadgeTextColor))
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SBox)
			.Visibility(this, &STheatreGenAnimCard::GetSecondaryChipsVisibility)
			[
				BuildSecondaryChips()
			]
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(STheatreIconButton)
			.Width(20.f)
			.Height(20.f)
			.CornerRadius(4.f)
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Close"))
			.IsFocusable(false)
			.OnClicked(this, &STheatreGenAnimCard::OnCloseClicked)
		];
}

FText STheatreGenAnimCard::GetTitleSubtitleText() const
{
	UTheatreGenAnimTake* Take = GetTake();
	return Take ? FText::FromString(Take->GetSlotName()) : FText::GetEmpty();
}

TSharedRef<SWidget> STheatreGenAnimCard::BuildSecondaryChips()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				UTheatreGenAnimTake* Take = GetTake();
				return (Take && Take->GetGenAnimState() == ETheatreGenAnimTakeState::SolverDrift)
					? EVisibility::Visible : EVisibility::Collapsed;
			})
			.ToolTipText_Lambda([this]()
			{
				UTheatreGenAnimTake* Take = GetTake();
				return Take ? FText::FromString(Take->GetSolverDriftReason()) : FText::GetEmpty();
			})
			[
				// Bake-code drift gets its own words (TheatreGenAnim::CompareSolverFingerprints); a settings change keeps "SOLVER CHANGED".
				MakeChip(TAttribute<FText>::CreateLambda([this]()
				{
					UTheatreGenAnimTake* Take = GetTake();
					return (Take && Take->IsSolverDriftFromBakeCode()) ? LOCTEXT("BakeCodeChanged", "BAKE CODE CHANGED") : LOCTEXT("SolverChanged", "SOLVER CHANGED");
				}), ColourStateAmber, ColourDarkText)
			]
		]

		+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				UTheatreGenAnimTake* Take = GetTake();
				return (Take && Take->IsLayoutVersionMismatch()) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				MakeChip(
					TAttribute<FText>::CreateLambda([this]()
					{
						UTheatreGenAnimTake* Take = GetTake();
						return Take
							? FText::FromString(FString::Printf(TEXT("BAKED IN %s"), *Take->GetBakeLayoutVersion()))
							: FText::GetEmpty();
					}),
					ColourStateGrey, FLinearColor::White)
			]
		]

		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SBox)
			.Visibility_Lambda([this]()
			{
				UTheatreGenAnimTake* Take = GetTake();
				return (Take && Take->GetGenAnimState() == ETheatreGenAnimTakeState::Fresh && !Take->IsTakeActive())
					? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				MakeChip(LOCTEXT("NotActive", "NOT ACTIVE"), ColourStateGrey, FLinearColor::White)
			]
		];
}

EVisibility STheatreGenAnimCard::GetSecondaryChipsVisibility() const
{
	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return EVisibility::Collapsed;
	}
	const bool bAny = Take->GetGenAnimState() == ETheatreGenAnimTakeState::SolverDrift
		|| Take->IsLayoutVersionMismatch()
		|| (Take->GetGenAnimState() == ETheatreGenAnimTakeState::Fresh && !Take->IsTakeActive());
	return bAny ? EVisibility::Visible : EVisibility::Collapsed;
}

FText STheatreGenAnimCard::GetStateBadgeText() const
{
	if (IsThisTakeBaking())
	{
		return LOCTEXT("StateBaking", "BAKING");
	}

	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return FText::GetEmpty();
	}

	switch (Take->GetGenAnimState())
	{
	case ETheatreGenAnimTakeState::Orphaned:      return LOCTEXT("StateOrphaned", "ORPHANED");
	case ETheatreGenAnimTakeState::Shadowed:      return LOCTEXT("StateShadowed", "SHADOWED");
	case ETheatreGenAnimTakeState::Unknown:       return LOCTEXT("StateUnknown", "UNKNOWN STATE");
	case ETheatreGenAnimTakeState::Unreferenced:  return LOCTEXT("StateUnreferenced", "UNREFERENCED");
	case ETheatreGenAnimTakeState::NeverBaked:    return LOCTEXT("StateNeverBaked", "NOT BAKED");
	case ETheatreGenAnimTakeState::MissingCache:  return LOCTEXT("StateMissingCache", "CACHE MISSING");
	case ETheatreGenAnimTakeState::Stale:         return LOCTEXT("StateStale", "DIRTY");
	case ETheatreGenAnimTakeState::SolverDrift:
	case ETheatreGenAnimTakeState::Fresh:         return LOCTEXT("StateBaked", "BAKED");
	default:                                      return FText::GetEmpty();
	}
}

FSlateColor STheatreGenAnimCard::GetStateBadgeColor() const
{
	if (IsThisTakeBaking())
	{
		return FSlateColor(ColourAccent);
	}

	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return FSlateColor(ColourStateGrey);
	}

	switch (Take->GetGenAnimState())
	{
	case ETheatreGenAnimTakeState::Orphaned:
	case ETheatreGenAnimTakeState::Shadowed:
	case ETheatreGenAnimTakeState::Unknown:
	case ETheatreGenAnimTakeState::MissingCache:
		return FSlateColor(ColourStateRed);
	case ETheatreGenAnimTakeState::Unreferenced:
		return FSlateColor(ColourStateGrey);
	case ETheatreGenAnimTakeState::NeverBaked:
	case ETheatreGenAnimTakeState::Stale:
		return FSlateColor(ColourStateAmber);
	case ETheatreGenAnimTakeState::SolverDrift:
	case ETheatreGenAnimTakeState::Fresh:
		return FSlateColor(ColourStateGreen);
	default:
		return FSlateColor(ColourStateGrey);
	}
}

FSlateColor STheatreGenAnimCard::GetStateBadgeTextColor() const
{
	if (IsThisTakeBaking())
	{
		return FSlateColor(FLinearColor::White);
	}

	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return FSlateColor(FLinearColor::White);
	}

	switch (Take->GetGenAnimState())
	{
	case ETheatreGenAnimTakeState::NeverBaked:
	case ETheatreGenAnimTakeState::Stale:
		return FSlateColor(ColourDarkText);
	case ETheatreGenAnimTakeState::SolverDrift:
	case ETheatreGenAnimTakeState::Fresh:
		return FSlateColor(ColourGreenText);
	default:
		return FSlateColor(FLinearColor::White);
	}
}

FText STheatreGenAnimCard::GetDisplayNameText() const
{
	UTheatreGenAnimTake* Take = GetTake();
	return Take ? FText::FromString(Take->GetDisplayName()) : FText::GetEmpty();
}

void STheatreGenAnimCard::OnDisplayNameCommitted(const FText& NewText, ETextCommit::Type CommitType)
{
	// Commit on Enter/focus loss only (doc 55 S4.4); Esc (OnCleared) reverts by simply not committing.
	if (CommitType != ETextCommit::OnEnter && CommitType != ETextCommit::OnUserMovedFocus)
	{
		return;
	}

	UTheatreGenAnimTake* Take = GetTake();
	UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
	if (!Take || !Shot)
	{
		return;
	}

	const FString NewName = NewText.ToString();
	if (NewName == Take->GetDisplayName())
	{
		return; // only if the parsed value differs from the projection
	}

	TheatreGenAnim::Edit::SetDisplayName(Shot, Take->GetTakePath(), NewName, EditDone());
}

TSharedRef<SWidget> STheatreGenAnimCard::BuildToolRow()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
		[
			SAssignNew(AddMarksButton, STheatreIconToggleButton)
			.Height(30.f)
			.CornerRadius(6.f)
			.Label(LOCTEXT("AddMarks", "Add Marks"))
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Plus"))
			.OnToggled(this, &STheatreGenAnimCard::OnAddMarksToggled)
		]

		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(STheatreIconButton)
			.Width(30.f)
			.Height(30.f)
			.CornerRadius(6.f)
			.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Delete"))
			.IsFocusable(false)
			.IsEnabled(this, &STheatreGenAnimCard::IsDeleteMarkEnabled)
			.OnClicked(this, &STheatreGenAnimCard::OnDeleteMarkClicked)
		];
}

EVisibility STheatreGenAnimCard::GetToolRowVisibility() const
{
	return IsThisTakeBaking() ? EVisibility::Collapsed : EVisibility::Visible;
}

void STheatreGenAnimCard::OnAddMarksToggled(bool bToggled)
{
	if (UTheatreGenAnimEditorSubsystem* Editor = GetEditor())
	{
		Editor->SetPlacementArmed(bToggled);
	}
}

FReply STheatreGenAnimCard::OnDeleteMarkClicked()
{
	if (UTheatreGenAnimEditorSubsystem* Editor = GetEditor())
	{
		Editor->DeleteSelectedMark();
	}
	return FReply::Handled();
}

bool STheatreGenAnimCard::IsDeleteMarkEnabled() const
{
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	UTheatreGenAnimTake* Take = GetTake();
	if (!Editor || !Take || Editor->GetSelectedMarkName().IsEmpty())
	{
		return false;
	}
	const FTheatreGenAnimMark* Mark = FindMarkByName(Take, Editor->GetSelectedMarkName());
	return Mark && Mark->Kind != ETheatreGenAnimMarkKind::Start;
}

bool STheatreGenAnimCard::IsGridLocked() const
{
	// ANY bake, not just this take's: TheatreGenAnim::Edit refuses every write while one runs, so an unlocked
	// grid let field commits / drags / Add Marks on another take snap back with only a log line. Also locked
	// ("busy") while a deferred edit is still queued behind an open transaction.
	return IsThisTakeBaking() || TheatreGenAnim::Edit::IsLocked() || TheatreGenAnim::Edit::NumPending() > 0;
}

TSharedRef<SWidget> STheatreGenAnimCard::BuildGridHeader()
{
	auto HeadCell = [](float Width, const FText& Text, bool bRightAlign = false)
	{
		return SNew(SBox)
			.WidthOverride(Width)
			.HAlign(bRightAlign ? HAlign_Right : HAlign_Left)
			[
				SNew(STextBlock)
				.Text(Text)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"))
			];
	};

	return SNew(SVerticalBox)

		// Group headers: "GETTING HERE" over Travel+Gait, "AT THIS MARK" over Hold+Turn.
		+ SVerticalBox::Slot().AutoHeight().Padding(ColDrag + ColIndex + ColKind, 0.f, 0.f, 1.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(ColTravel + ColGait)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("GettingHere", "GETTING HERE"))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FLinearColor(FColor::FromHex(TEXT("#B9A2FA"))))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(ColHold + ColTurn)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AtThisMark", "AT THIS MARK"))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FLinearColor(FColor::FromHex(TEXT("#B9A2FA"))))
				]
			]
		]

		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()[ HeadCell(ColDrag, FText::GetEmpty()) ]
			+ SHorizontalBox::Slot().AutoWidth()[ HeadCell(ColIndex, LOCTEXT("HeadIndex", "#")) ]
			+ SHorizontalBox::Slot().AutoWidth()[ HeadCell(ColKind, LOCTEXT("HeadKind", "KIND")) ]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(ColTravel)
				.ToolTipText(LOCTEXT("TravelTooltip",
					"Time to get here from the previous mark, counted from when it sets off. Blank = natural pace for the gait."))
				[
					SNew(STextBlock)
					.Text(LOCTEXT("HeadTravel", "TRAVEL"))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()[ HeadCell(ColGait, LOCTEXT("HeadGait", "GAIT")) ]
			+ SHorizontalBox::Slot().AutoWidth()[ HeadCell(ColHold, LOCTEXT("HeadHold", "HOLD")) ]
			+ SHorizontalBox::Slot().AutoWidth()[ HeadCell(ColTurn, LOCTEXT("HeadTurn", "TURN")) ]
			+ SHorizontalBox::Slot().FillWidth(1.f).HAlign(HAlign_Right)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("HeadArrives", "ARRIVES"))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"))
			]
		];
}

TSharedRef<SWidget> STheatreGenAnimCard::BuildMarkRow(const FString& MarkName)
{
	UTheatreGenAnimTake* TakeAtBuild = GetTake();
	const FTheatreGenAnimMark* MarkAtBuild = FindMarkByName(TakeAtBuild, MarkName);
	const bool bIsStart = MarkAtBuild && MarkAtBuild->Kind == ETheatreGenAnimMarkKind::Start;
	const int32 MarkIndexAtBuild = MarkAtBuild ? MarkAtBuild->Index : 0;

	auto GetTravel = [this, MarkName]() -> TOptional<float>
	{
		UTheatreGenAnimTake* Take = GetTake();
		const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
		if (!Mark || !Mark->bHasTravelSeconds)
		{
			return TOptional<float>();
		}
		return Mark->TravelSeconds;
	};

	auto CommitTravel = [this, MarkName](float NewValue, ETextCommit::Type CommitType)
	{
		if (CommitType != ETextCommit::OnEnter && CommitType != ETextCommit::OnUserMovedFocus)
		{
			return;
		}
		UTheatreGenAnimTake* Take = GetTake();
		UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
		const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
		if (!Take || !Shot || !Mark)
		{
			return;
		}
		if (Mark->bHasTravelSeconds && FMath::IsNearlyEqual(Mark->TravelSeconds, NewValue))
		{
			return;
		}
		if (NewValue <= 0.f)
		{
			return; // rejected in the field per doc 55 S4.4 - no dispatch
		}
		FTheatreGenAnimMarkEdit Edit;
		Edit.TravelSeconds = NewValue;
		TheatreGenAnim::Edit::SetMark(Shot, Take->GetTakePath(), MarkName, Edit, EditDone());
	};

	// While the field has NO value (Travel unset = natural pace, the default for every new mark),
	// SNumericEntryBox::OnTextCommitted routes EVERY commit here - numbers included - and never calls
	// OnValueCommitted (engine SNumericEntryBox.h OnTextCommitted: Value unset + this delegate bound).
	// So this handles both: blank text = clear travel (doc 55 S4.4: bClearTravel), a number = set it.
	// Handling only blank text here silently dropped every typed time on a mark with no travel yet -
	// e.g. the GOAL of a two-mark take could never be given a time.
	auto CommitTravelBlank = [this, MarkName, CommitTravel](const FText& NewText, ETextCommit::Type CommitType)
	{
		if (CommitType != ETextCommit::OnEnter && CommitType != ETextCommit::OnUserMovedFocus)
		{
			return;
		}
		if (!NewText.IsEmptyOrWhitespace())
		{
			float Parsed = 0.f;
			if (LexTryParseString(Parsed, *NewText.ToString().TrimStartAndEnd()))
			{
				CommitTravel(Parsed, CommitType); // same gates: > 0, differs from the projection
			}
			return; // unparsable, non-blank text - rejected, no dispatch
		}
		UTheatreGenAnimTake* Take = GetTake();
		UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
		const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
		if (!Take || !Shot || !Mark || !Mark->bHasTravelSeconds)
		{
			return; // already blank - no-op
		}
		FTheatreGenAnimMarkEdit Edit;
		Edit.bClearTravel = true;
		TheatreGenAnim::Edit::SetMark(Shot, Take->GetTakePath(), MarkName, Edit, EditDone());
	};

	auto GetHold = [this, MarkName]() -> TOptional<float>
	{
		UTheatreGenAnimTake* Take = GetTake();
		const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
		return Mark ? TOptional<float>(Mark->HoldSeconds) : TOptional<float>();
	};

	auto CommitHold = [this, MarkName](float NewValue, ETextCommit::Type CommitType)
	{
		if (CommitType != ETextCommit::OnEnter && CommitType != ETextCommit::OnUserMovedFocus)
		{
			return;
		}
		UTheatreGenAnimTake* Take = GetTake();
		UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
		const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
		if (!Take || !Shot || !Mark || NewValue < 0.f)
		{
			return;
		}
		if (FMath::IsNearlyEqual(Mark->HoldSeconds, NewValue))
		{
			return;
		}
		FTheatreGenAnimMarkEdit Edit;
		Edit.HoldSeconds = NewValue;
		TheatreGenAnim::Edit::SetMark(Shot, Take->GetTakePath(), MarkName, Edit, EditDone());
	};

	auto GetTurn = [this, MarkName]() -> TOptional<float>
	{
		UTheatreGenAnimTake* Take = GetTake();
		const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
		return Mark ? TOptional<float>(Mark->TurnDegrees) : TOptional<float>();
	};

	auto CommitTurn = [this, MarkName](float NewValue, ETextCommit::Type CommitType)
	{
		if (CommitType != ETextCommit::OnEnter && CommitType != ETextCommit::OnUserMovedFocus)
		{
			return;
		}
		UTheatreGenAnimTake* Take = GetTake();
		UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
		const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
		if (!Take || !Shot || !Mark)
		{
			return;
		}
		const float Clamped = FMath::Clamp(NewValue, -180.f, 180.f);
		if (FMath::IsNearlyEqual(Mark->TurnDegrees, Clamped))
		{
			return;
		}
		FTheatreGenAnimMarkEdit Edit;
		Edit.TurnDegrees = Clamped;
		TheatreGenAnim::Edit::SetMark(Shot, Take->GetTakePath(), MarkName, Edit, EditDone());
	};

	auto CommitGait = [this, MarkName](FString NewGait)
	{
		UTheatreGenAnimTake* Take = GetTake();
		UTheatreShots* Shot = Take ? Take->GetParentShot() : nullptr;
		const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
		if (!Take || !Shot || !Mark || Mark->Gait == NewGait)
		{
			return;
		}
		FTheatreGenAnimMarkEdit Edit;
		Edit.Gait = NewGait;
		TheatreGenAnim::Edit::SetMark(Shot, Take->GetTakePath(), MarkName, Edit, EditDone());
	};

	auto SelectThisRow = [this, MarkName]()
	{
		if (UTheatreGenAnimEditorSubsystem* Editor = GetEditor())
		{
			Editor->SelectMark(MarkName);
		}
	};

	const bool bIsSelected = [this, MarkName]()
	{
		UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
		return Editor && Editor->GetSelectedMarkName() == MarkName;
	}();

	// The grip cell is deliberately NOT inside the selectable SButton built below - it is the
	// widget SGenAnimMarkRow's own OnMouseButtonDown (drag-detection) actually gets a chance to
	// see. A plain STextBlock does not handle mouse-down itself, so a press on the grip bubbles up
	// to SGenAnimMarkRow; a press anywhere else in the row hits the SButton first, which answers it
	// (selecting the row) before it can ever reach SGenAnimMarkRow.
	TSharedRef<SWidget> GripCell = SNew(SBox)
		.WidthOverride(ColDrag)
		.VAlign(VAlign_Center)
		.Visibility(bIsStart ? EVisibility::Hidden : EVisibility::Visible)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT("::")))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"))
		];

	TSharedRef<SWidget> RowContent = SNew(SHorizontalBox)

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(ColIndex)
			[
				SNew(STextBlock)
				.Text(FText::AsNumber(MarkIndexAtBuild))
				.Font(FTheatreAppStyle::Get().GetFontStyle(bIsSelected ? "Theatre.Font.Label" : "Theatre.Font.Body"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"))
			]
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(ColKind)
			[
				SNew(STextBlock)
				.Text_Lambda([this, MarkName]()
				{
					UTheatreGenAnimTake* Take = GetTake();
					const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
					return Mark ? KindLabel(Mark->Kind) : FText::GetEmpty();
				})
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(bIsStart
					? FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")
					: FLinearColor(FColor::FromHex(TEXT("#B9A2FA"))))
			]
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(ColTravel)
			[
				bIsStart
				? StaticCastSharedRef<SWidget>(SNew(STextBlock)
					.Text(LOCTEXT("Dash", "-"))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
					.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
				: StaticCastSharedRef<SWidget>(SNew(SNumericEntryBox<float>)
					// Raw SNumericEntryBox, not the shared STheatreNumericBox wrapper: that wrapper
					// only exposes OnValueChanged (fires per keystroke/drag-tick), which would violate
					// doc 55 S4.4's "one dispatch per COMMITTED edit, never per mouse-move/keystroke".
					// OnValueCommitted covers Enter/focus-loss AND a spin-drag release: SSpinBox::NotifyValueCommitted
					// fires OnValueCommitted(OnEnter) then OnEndSliderMovement on the same release, so binding both
					// committed twice (two SetMark dispatches, two undo steps) per drag. OnValueCommitted only.
					.AllowSpin(true)
					.MinValue(0.f)
					.Value_Lambda(GetTravel)
					.OnValueCommitted_Lambda(CommitTravel)
					.OnUndeterminedValueCommitted_Lambda(CommitTravelBlank))
			]
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(ColGait)
			[
				bIsStart
				? StaticCastSharedRef<SWidget>(SNew(STextBlock)
					.Text(LOCTEXT("Dash2", "-"))
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
					.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
				: StaticCastSharedRef<SWidget>(SNew(SComboButton)
					.ContentPadding(FMargin(6.f, 2.f))
					.OnGetMenuContent_Lambda([this, MarkName, CommitGait]() -> TSharedRef<SWidget>
					{
						FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, nullptr);
						auto AddEntry = [&MenuBuilder, CommitGait](const FText& Label, const FString& Value)
						{
							MenuBuilder.AddMenuEntry(Label, FText::GetEmpty(), FSlateIcon(),
								FUIAction(FExecuteAction::CreateLambda([CommitGait, Value]() { CommitGait(Value); })));
						};
						AddEntry(LOCTEXT("GaitMenuAuto", "Auto"), TEXT("auto"));
						AddEntry(LOCTEXT("GaitMenuWalk", "Walk"), TEXT("walk"));
						AddEntry(LOCTEXT("GaitMenuRun", "Run"), TEXT("run"));
						AddEntry(LOCTEXT("GaitMenuSprint", "Sprint"), TEXT("sprint"));
						return MenuBuilder.MakeWidget();
					})
					.ButtonContent()
					[
						SNew(STextBlock)
						.Text_Lambda([this, MarkName, MarkIndexAtBuild]()
						{
							UTheatreGenAnimTake* Take = GetTake();
							const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
							return Mark ? GaitDisplayLabel(Take, MarkIndexAtBuild, *Mark) : FText::GetEmpty();
						})
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"))
					])
			]
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(ColHold)
			[
				SNew(SNumericEntryBox<float>)
				.AllowSpin(true)
				.MinValue(0.f)
				.Value_Lambda(GetHold)
				.OnValueCommitted_Lambda(CommitHold)
			]
		]

		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SBox)
			.WidthOverride(ColTurn)
			[
				SNew(SNumericEntryBox<float>)
				.AllowSpin(true)
				.MinValue(-180.f)
				.MaxValue(180.f)
				.Value_Lambda(GetTurn)
				.OnValueCommitted_Lambda(CommitTurn)
			]
		]

		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).HAlign(HAlign_Right)
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Text_Lambda([this, MarkName]() -> FText
				{
					UTheatreGenAnimTake* Take = GetTake();
					const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
					if (!Take || !Mark)
					{
						return FText::GetEmpty();
					}
					const ETheatreGenAnimTakeState State = Take->GetGenAnimState();
					const bool bBakedUsable = State == ETheatreGenAnimTakeState::Fresh
						|| State == ETheatreGenAnimTakeState::SolverDrift
						|| (State == ETheatreGenAnimTakeState::Stale && Mark->bHasBakeResult);
					if (bBakedUsable && Mark->bHasBakeResult)
					{
						return FText::FromString(FString::Printf(TEXT("%.2fs%s"), Mark->BakeArriveSeconds,
							State == ETheatreGenAnimTakeState::Stale ? TEXT(" (old)") : TEXT("")));
					}
					return LOCTEXT("ArrivesDirty", "- dirty");
				})
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Body"))
				.ColorAndOpacity_Lambda([this, MarkName]() -> FSlateColor
				{
					UTheatreGenAnimTake* Take = GetTake();
					const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
					const bool bDirty = !Take || !Mark || !Mark->bHasBakeResult;
					return bDirty ? FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"))
						: FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary"));
				})
			]

			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Text_Lambda([this, MarkName]() -> FText
				{
					UTheatreGenAnimTake* Take = GetTake();
					const FTheatreGenAnimMark* Mark = FindMarkByName(Take, MarkName);
					if (!Take || !Mark || !Mark->bHasBakeResult)
					{
						return FText::GetEmpty();
					}
					// Half a frame, in seconds: doc 55 S4.5's "Leave - Arrive > half a frame" gate.
					const double HalfFrameSeconds = 0.5 / FMath::Max(Take->GetTakeFps(), 1.0);
					if ((Mark->BakeLeaveSeconds - Mark->BakeArriveSeconds) <= HalfFrameSeconds)
					{
						return FText::GetEmpty();
					}
					return FText::FromString(FString::Printf(TEXT("leaves %.2fs"), Mark->BakeLeaveSeconds));
				})
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FLinearColor(FColor::FromHex(TEXT("#8A91A0"))))
			]
		];

	return SNew(SGenAnimMarkRow)
		.MarkName(MarkName)
		.bIsStart(bIsStart)
		.OnReorderDrop(this, &STheatreGenAnimCard::HandleReorderDrop)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot().AutoWidth()
			[
				GripCell
			]

			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(SButton)
				.ButtonStyle(FCoreStyle::Get(), "NoBorder")
				.ContentPadding(FMargin(0.f, 2.f))
				.OnClicked_Lambda([SelectThisRow]() { SelectThisRow(); return FReply::Handled(); })
				[
					RowContent
				]
			]
		];
}

TSharedRef<SWidget> STheatreGenAnimCard::BuildFooter()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(this, &STheatreGenAnimCard::GetSummaryText)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted"))
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]() { return HasWarnings() ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				SNew(STextBlock)
				.Text(this, &STheatreGenAnimCard::GetWarningsText)
				.AutoWrapText(true)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(ColourStateAmber)
			]
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(SCheckBox)
			.IsChecked(this, &STheatreGenAnimCard::GetShowOtherTakesState)
			.OnCheckStateChanged(this, &STheatreGenAnimCard::OnShowOtherTakesToggled)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ShowOtherTakes", "Show other takes"))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
			]
		];
}

FText STheatreGenAnimCard::GetSummaryText() const
{
	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return FText::GetEmpty();
	}

	const int32 NumMarks = Take->GetMarks().Num();
	const ETheatreGenAnimTakeState State = Take->GetGenAnimState();
	const bool bBakedUsable = (State == ETheatreGenAnimTakeState::Fresh || State == ETheatreGenAnimTakeState::SolverDrift)
		&& Take->HasBakeFrameRange();

	if (bBakedUsable)
	{
		const int32 Frames = Take->GetBakeEndFrame() - Take->GetBakeStartFrame() + 1;
		double TotalSeconds = 0.0;
		if (Take->GetMarks().Num() > 0 && Take->GetMarks().Last().bHasBakeResult)
		{
			TotalSeconds = Take->GetMarks().Last().BakeLeaveSeconds;
		}
		return FText::FromString(FString::Printf(TEXT("%d marks - %.2fs - baked %d frames @ %.0f fps"),
			NumMarks, TotalSeconds, Frames, Take->GetTakeFps()));
	}

	return FText::FromString(FString::Printf(TEXT("%d marks - arrival times appear after the next solve"), NumMarks));
}

bool STheatreGenAnimCard::HasWarnings() const
{
	return !GetWarningsText().IsEmpty();
}

FText STheatreGenAnimCard::GetWarningsText() const
{
	UTheatreGenAnimTake* Take = GetTake();
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	if (!Take)
	{
		return FText::GetEmpty();
	}

	TArray<FString> Lines;

	// (0) the card's own last refused action (StartBake / ActivateTake), doc 55 S4.6 "refusal -> footer error".
	if (!LastActionError.IsEmpty())
	{
		Lines.Add(LastActionError);
	}
	// ...and the last refused mark/name edit (card fields, handle drags, placement, reorder, delete).
	if (Editor && !Editor->GetLastEditError().IsEmpty())
	{
		Lines.Add(FString::Printf(TEXT("Edit refused: %s"), *Editor->GetLastEditError()));
	}

	// (1) state reasons for hard states.
	const ETheatreGenAnimTakeState State = Take->GetGenAnimState();
	const bool bHardState = State == ETheatreGenAnimTakeState::Orphaned || State == ETheatreGenAnimTakeState::Shadowed
		|| State == ETheatreGenAnimTakeState::Unreferenced || State == ETheatreGenAnimTakeState::Unknown;
	if (bHardState)
	{
		Lines.Append(Take->GetReasons());
	}

	// (2) bake warnings, verbatim.
	Lines.Append(Take->GetBakeWarnings());

	// (3) predicted warnings, only when not FRESH.
	if (State != ETheatreGenAnimTakeState::Fresh)
	{
		for (const FString& W : Take->GetPrediction().Warnings)
		{
			Lines.Add(W);
		}
	}

	// (4) D10 proximity lines.
	if (Editor)
	{
		for (const FTheatreGenAnimProximityWarning& W : Editor->GetProximityWarnings())
		{
			Lines.Add(W.Message);
		}
	}

	// GOAL predicted-vs-measured (doc 55 S4.5/F-9).
	if (Take->GetMarks().Num() > 0)
	{
		const FTheatreGenAnimMark& Goal = Take->GetMarks().Last();
		if (Goal.bHasBakeResult && Goal.bHasPredictedBake)
		{
			const double DeltaFrames = (Goal.BakeArriveSeconds - Goal.BakePredictedArriveSeconds) * Take->GetTakeFps();
			Lines.Add(FString::Printf(TEXT("GOAL arrived %.2fs (predicted %.2fs, %+.1f frames)"),
				Goal.BakeArriveSeconds, Goal.BakePredictedArriveSeconds, DeltaFrames));
		}
	}

	return FText::FromString(FString::Join(Lines, TEXT("\n")));
}

void STheatreGenAnimCard::OnShowOtherTakesToggled(ECheckBoxState NewState)
{
	if (UTheatreGenAnimEditorSubsystem* Editor = GetEditor())
	{
		Editor->SetShowOtherTakes(NewState == ECheckBoxState::Checked);
	}
}

ECheckBoxState STheatreGenAnimCard::GetShowOtherTakesState() const
{
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	return (Editor && Editor->GetShowOtherTakes()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

TSharedRef<SWidget> STheatreGenAnimCard::BuildProgressBlock()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(this, &STheatreGenAnimCard::GetProgressText)
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary"))
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(SProgressBar)
			.Percent_Lambda([this]() { return GetProgressFraction(); })
		];
}

EVisibility STheatreGenAnimCard::GetProgressVisibility() const
{
	return IsThisTakeBaking() ? EVisibility::Visible : EVisibility::Collapsed;
}

TOptional<float> STheatreGenAnimCard::GetProgressFraction() const
{
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (!Baker || !IsThisTakeBaking())
	{
		return TOptional<float>();
	}
	const float Fraction = Baker->GetActiveFraction();
	return Fraction >= 0.f ? TOptional<float>(Fraction) : TOptional<float>();
}

FText STheatreGenAnimCard::GetProgressText() const
{
	UTheatreGenAnimTake* Take = GetTake();
	UTheatreGenAnimBaker* Baker = GetBaker();
	if (!Take || !Baker || !IsThisTakeBaking())
	{
		return FText::GetEmpty();
	}

	const double Sim = Baker->GetActiveSimSeconds();
	const double Predicted = Baker->GetActivePredictedSeconds();
	const double Wall = Baker->GetActiveElapsedWallSeconds();
	const double RealtimeFactor = Wall > KINDA_SMALL_NUMBER ? Sim / Wall : 0.0;
	const double Eta = RealtimeFactor > KINDA_SMALL_NUMBER ? (Predicted - Sim) / RealtimeFactor : 0.0;

	return FText::FromString(FString::Printf(TEXT("Baking %s - %.1f / %.1fs sim  |  %.1fx realtime - ~%.0fs left"),
		*Take->GetSlotName(), Sim, Predicted, RealtimeFactor, FMath::Max(Eta, 0.0)));
}

TSharedRef<SWidget> STheatreGenAnimCard::BuildPrimaryButtonRow()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SBox)
			.Visibility_Lambda([this]() { return ShouldShowRebakeButton() ? EVisibility::Visible : EVisibility::Collapsed; })
			[
				SNew(STheatreIconButton)
				.Height(36.f)
				.CornerRadius(6.f)
				.IsEnabled_Lambda([]() { return !TheatreGenAnim::Edit::IsLocked(); })
				.Label(LOCTEXT("Rebake", "Re-bake"))
				.OnClicked(this, &STheatreGenAnimCard::OnRebakeClicked)
			]
		]

		+ SHorizontalBox::Slot().FillWidth(1.f)
		[
			// A plain SButton rather than STheatreIconButton: that widget's Label is a
			// SLATE_ARGUMENT (fixed at construction), and this button's text changes across
			// "Bake & Play" / "Play" / "Cancel bake" without a row rebuild (doc 55 S4.6) - it needs
			// a live TAttribute-bound STextBlock, which only a raw SButton can host here.
			SNew(SButton)
			.ContentPadding(FMargin(0.f, 8.f))
			.HAlign(HAlign_Center)
			.IsEnabled(this, &STheatreGenAnimCard::IsPrimaryButtonEnabled)
			.OnClicked(this, &STheatreGenAnimCard::OnPrimaryButtonClicked)
			[
				SNew(STextBlock)
				.Text(this, &STheatreGenAnimCard::GetPrimaryButtonText)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				.ColorAndOpacity(FLinearColor::White)
				.Justification(ETextJustify::Center)
			]
		];
}

FText STheatreGenAnimCard::GetPrimaryButtonText() const
{
	if (IsThisTakeBaking())
	{
		return LOCTEXT("CancelBake", "Cancel bake");
	}

	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return FText::GetEmpty();
	}

	switch (Take->GetGenAnimState())
	{
	case ETheatreGenAnimTakeState::NeverBaked:
	case ETheatreGenAnimTakeState::MissingCache:
	case ETheatreGenAnimTakeState::Stale:
		return LOCTEXT("BakeAndPlay", "Bake & Play");
	case ETheatreGenAnimTakeState::SolverDrift:
	case ETheatreGenAnimTakeState::Fresh:
		return LOCTEXT("Play", "Play");
	default:
		return FText::GetEmpty();
	}
}

bool STheatreGenAnimCard::IsPrimaryButtonEnabled() const
{
	if (IsThisTakeBaking())
	{
		return true; // becomes "Cancel bake", always clickable
	}
	if (TheatreGenAnim::Edit::IsLocked())
	{
		return false; // another take is baking: no Play (activate + timeline play) and no second bake mid-bake
	}

	UTheatreGenAnimTake* Take = GetTake();
	if (!Take)
	{
		return false;
	}

	switch (Take->GetGenAnimState())
	{
	case ETheatreGenAnimTakeState::Orphaned:
	case ETheatreGenAnimTakeState::Shadowed:
	case ETheatreGenAnimTakeState::Unknown:
	case ETheatreGenAnimTakeState::Unreferenced:
		return false;
	case ETheatreGenAnimTakeState::NeverBaked:
		return Take->IsBakeable();
	default:
		return true;
	}
}

bool STheatreGenAnimCard::ShouldShowRebakeButton() const
{
	UTheatreGenAnimTake* Take = GetTake();
	return !IsThisTakeBaking() && Take && Take->GetGenAnimState() == ETheatreGenAnimTakeState::SolverDrift;
}

FReply STheatreGenAnimCard::OnRebakeClicked()
{
	// F2 integration: the secondary "Re-bake" (SolverDrift only) bakes; the primary button in that
	// state is "Play" and must play (doc 55 S4.6). W-UI originally routed both through the primary
	// handler with SolverDrift in its bake set, so "Play" on a drifted take started a bake.
	UTheatreGenAnimTake* Take = GetTake();
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	if (!Take || !Editor || IsThisTakeBaking())
	{
		return FReply::Handled();
	}
	FString Error;
	if (!Editor->StartBakeAndPlayWhenDone(Error))
	{
		LastActionError = FString::Printf(TEXT("Bake refused: %s"), *Error);
		UE_LOG(LogTheatreGenAnimEditor, Warning, TEXT("[%s] StartBake refused: %s"), *Take->GetTakePath(), *Error);
	}
	else
	{
		LastActionError.Reset();
	}
	return FReply::Handled();
}

FReply STheatreGenAnimCard::OnPrimaryButtonClicked()
{
	UTheatreGenAnimTake* Take = GetTake();
	UTheatreGenAnimBaker* Baker = GetBaker();
	UTheatreGenAnimEditorSubsystem* Editor = GetEditor();
	if (!Take || !Baker || !Editor)
	{
		return FReply::Handled();
	}

	if (IsThisTakeBaking())
	{
		Baker->CancelBake();
		return FReply::Handled();
	}

	const ETheatreGenAnimTakeState State = Take->GetGenAnimState();
	const bool bNeedsBake = State == ETheatreGenAnimTakeState::NeverBaked
		|| State == ETheatreGenAnimTakeState::MissingCache
		|| State == ETheatreGenAnimTakeState::Stale; // SolverDrift plays here; Re-bake is OnRebakeClicked

	if (bNeedsBake)
	{
		FString Error;
		if (!Editor->StartBakeAndPlayWhenDone(Error))
		{
			LastActionError = FString::Printf(TEXT("Bake refused: %s"), *Error);
			UE_LOG(LogTheatreGenAnimEditor, Warning, TEXT("[%s] StartBake refused: %s"), *Take->GetTakePath(), *Error);
		}
		else
		{
			LastActionError.Reset();
		}
		return FReply::Handled();
	}

	// "Play": activate if not already active, then set time to shot start and play.
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!Timeline)
	{
		return FReply::Handled();
	}

	if (!Take->IsTakeActive())
	{
		FString Error;
		if (!TheatreGenAnim::ActivateTake(Take->GetParentShot(), Take->GetTakePath(), Error))
		{
			LastActionError = FString::Printf(TEXT("Activate failed: %s"), *Error);
			UE_LOG(LogTheatreGenAnimEditor, Warning, TEXT("[%s] ActivateTake failed: %s"), *Take->GetTakePath(), *Error);
			return FReply::Handled();
		}
	}
	LastActionError.Reset();

	Timeline->SetCurrentTime(FFrameNumber(static_cast<int32>(Take->GetTakeShotStartFrame())));
	Timeline->Play();

	return FReply::Handled();
}

FReply STheatreGenAnimCard::OnCloseClicked()
{
	if (UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr)
	{
		Timeline->ClearSectionSelection();
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
