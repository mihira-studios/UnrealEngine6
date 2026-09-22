// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/Sheets/SCameraSheetShot.h"

#include "CameraShotTypeBindings.h"
#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"

#include "Widgets/STheatreIconButton.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCameraSheetShot"

void SCameraSheetShot::Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState)
{
	State = InState;

	TSharedRef<SHorizontalBox> Cards = SNew(SHorizontalBox);
	for (const FShotTypeDefinition& Shot : GetShotTypeDefinitions())
	{
		Cards->AddSlot().FillWidth(1.f).Padding(3.f, 0.f)[ MakeShotCard(Shot.Id, Shot.DisplayName, Shot.Description) ];
	}

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 12.f)
		[
			Cards
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("KeyBindingsLabel", "KEY BINDINGS"))
			.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SAssignNew(BindingTableHost, SBox)
			[
				BuildBindingTable()
			]
		]
	];
}

TSharedRef<SWidget> SCameraSheetShot::MakeShotCard(const FName& ShotId, const FText& Name, const FText& Description)
{
	static const FSlateBrush CardBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 12.f);

	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(0.f)
		.Cursor(EMouseCursor::Default)
		.OnClicked(this, &SCameraSheetShot::OnShotCardClicked, ShotId)
		[
			SNew(SBorder)
			.BorderImage(&CardBrush)
			.BorderBackgroundColor_Lambda([this, ShotId]() { return GetCardTint(ShotId); })
			.Padding(FMargin(12.f, 9.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Text(Name).Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f, 0.f, 0.f)
				[
					SNew(STextBlock)
					.Text(Description)
					.AutoWrapText(true)
					.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
					.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
				]
			]
		];
}

FReply SCameraSheetShot::OnShotCardClicked(FName ShotId)
{
	if (State.IsValid())
	{
		State->SelectedShotType = ShotId;
	}
	if (BindingTableHost.IsValid())
	{
		BindingTableHost->SetContent(BuildBindingTable());
	}
	return FReply::Handled();
}

FSlateColor SCameraSheetShot::GetCardTint(FName ShotId) const
{
	const bool bSelected = State.IsValid() && State->SelectedShotType == ShotId;
	return bSelected
		? FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent").CopyWithNewOpacity(0.3f))
		: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.05f));
}

TSharedRef<SWidget> SCameraSheetShot::BuildBindingTable() const
{
	const FName SelectedId = State.IsValid() ? State->SelectedShotType : FName(TEXT("Free"));

	const FShotTypeDefinition* Found = nullptr;
	for (const FShotTypeDefinition& Shot : GetShotTypeDefinitions())
	{
		if (Shot.Id == SelectedId)
		{
			Found = &Shot;
			break;
		}
	}

	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	if (Found)
	{
		for (const FShotBindingRow& Row : Found->Bindings)
		{
			// A row is lockable iff it has a BindingId at all (Record and the two speed dials don't --
			// they're not camera axes). Locked state is read live from State every rebuild, not stored
			// on the row itself, since the SAME BindingId (e.g. "LStickY") appears in all three shot
			// types' tables and a lock set on one must show as locked on the others too.
			const bool bLockable = !Row.BindingId.IsNone();
			const bool bLocked = bLockable && State.IsValid() && State->LockedBindings.Contains(Row.BindingId);

			// Locked and Disabled are deliberately distinct states (per explicit user direction):
			// Locked = the operator turned this SPECIFIC binding off themselves, on top of whatever
			// the preset says; Disabled = the preset itself doesn't use this input at all, fixed, no
			// icon. Disabled gets its own (redder, slightly more visible) dim tint so it doesn't read
			// as "just another locked row".
			const FLinearColor RowColor = bLocked
				? FLinearColor(1.f, 1.f, 1.f, 0.02f)
				: (Row.bDisabled
					? FLinearColor(0.4f, 0.1f, 0.1f, 0.05f)
					: (Row.bChangedByPreset ? FTheatreAppStyle::Get().GetColor("Theatre.Colours.Accent").CopyWithNewOpacity(0.12f) : FLinearColor(1.f, 1.f, 1.f, 0.035f)));
			const FLinearColor TextColor = (bLocked || Row.bDisabled)
				? FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")
				: FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextPrimary");

			static const FSlateBrush RowBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 8.f);
			const FName BindingId = Row.BindingId;

			// Per explicit user request: driven by State->bLookLocked ALONE (not by which target is
			// selected, nor by Focus Lock) -- and read LIVE via _Lambda rather than baked in at this
			// build pass, because this whole table is only rebuilt on a shot-card click or a lock-icon
			// toggle. Look Lock is flipped from the Focus sheet -- a DIFFERENT, persistently-mounted
			// sheet widget in the same switcher -- so a value baked in here would go stale if the user
			// opens Shot, leaves, toggles Look Lock there, then reopens Shot without touching this
			// table in between. A row with no override text is never affected (bHasOverrideNote/
			// Action false), so its rendering below is byte-for-byte the pre-existing static behavior.
			const bool bHasOverrideNote = !Row.LookLockOverrideNote.IsEmpty();
			const bool bHasOverrideAction = !Row.LookLockOverrideAction.IsEmpty();
			const FText OverrideNote = Row.LookLockOverrideNote;
			const FText OverrideAction = Row.LookLockOverrideAction;
			// Per explicit user request: "Not used for this shot" (small, right-side text -- never
			// duplicated into the Action column, see the Row lambda in CameraShotTypeBindings.h).
			const FText BaseAxisTagText = bLocked
				? LOCTEXT("RowLocked", "locked")
				: (Row.bDisabled ? LOCTEXT("RowNotUsed", "Not used for this shot") : FText::FromString(Row.AxisTag));
			const FText BaseActionText = Row.Action;
			const FString InputNameStr = Row.InputName;

			Rows->AddSlot().AutoHeight().Padding(0.f, 1.5f)
			[
				SNew(SBorder)
				.BorderImage(&RowBrush)
				.BorderBackgroundColor_Lambda([this, bHasOverrideNote, RowColor]() -> FSlateColor
				{
					// Same dim tint a manually-Locked row already uses -- both mean "this input
					// currently does nothing", just for a different reason.
					const bool bOverriddenNow = bHasOverrideNote && State.IsValid() && State->bLookLocked;
					return bOverriddenNow ? FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.02f)) : FSlateColor(RowColor);
				})
				.Padding(FMargin(10.f, 6.f))
				[
					SNew(SHorizontalBox)
					// Lock icon -- only for enabled, lockable rows (per explicit user direction:
					// disabled rows get none, they can't be toggled on regardless).
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 8.f, 0.f).VAlign(VAlign_Center)
					[
						SNew(SBox).WidthOverride(16.f)
						[
							bLockable
								? StaticCastSharedRef<SWidget>(SNew(STheatreIconButton)
									.bFlat(true)
									.Width(16.f)
									.Height(16.f)
									.IconSize(12.f)
									.CornerRadius(4.f)
									.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
									.Icon(FAppStyle::GetBrush(bLocked ? "Icons.Lock" : "Icons.Unlock"))
									.OnClicked(this, &SCameraSheetShot::OnToggleBindingLock, BindingId))
								: StaticCastSharedRef<SWidget>(SNullWidget::NullWidget)
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 9.f, 0.f)
					[
						SNew(SBox).MinDesiredWidth(90.f)
						[
							SNew(STextBlock)
							.Text(FText::FromString(InputNameStr))
							.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
							.ColorAndOpacity_Lambda([this, bHasOverrideNote, TextColor]() -> FSlateColor
							{
								const bool bOverriddenNow = bHasOverrideNote && State.IsValid() && State->bLookLocked;
								return bOverriddenNow ? FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")) : FSlateColor(TextColor);
							})
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.f)
					[
						SNew(STextBlock)
						.Text_Lambda([this, bHasOverrideAction, OverrideAction, BaseActionText]()
						{
							return (bHasOverrideAction && State.IsValid() && State->bLookLocked) ? OverrideAction : BaseActionText;
						})
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Label"))
						.ColorAndOpacity_Lambda([this, bHasOverrideNote, TextColor]() -> FSlateColor
						{
							const bool bOverriddenNow = bHasOverrideNote && State.IsValid() && State->bLookLocked;
							return bOverriddenNow ? FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")) : FSlateColor(TextColor);
						})
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(STextBlock)
						.Text_Lambda([this, bHasOverrideNote, OverrideNote, BaseAxisTagText]()
						{
							return (bHasOverrideNote && State.IsValid() && State->bLookLocked) ? OverrideNote : BaseAxisTagText;
						})
						.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
						.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
					]
				]
			];
		}
	}

	return Rows;
}

FReply SCameraSheetShot::OnToggleBindingLock(FName BindingId) const
{
	if (State.IsValid() && !BindingId.IsNone())
	{
		if (State->LockedBindings.Contains(BindingId))
		{
			State->LockedBindings.Remove(BindingId);
		}
		else
		{
			State->LockedBindings.Add(BindingId);
		}
	}
	if (BindingTableHost.IsValid())
	{
		BindingTableHost->SetContent(BuildBindingTable());
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
