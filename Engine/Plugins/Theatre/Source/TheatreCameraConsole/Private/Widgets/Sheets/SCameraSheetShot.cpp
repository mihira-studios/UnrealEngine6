// Copyright Mihira Visual Labs Pvt Ltd.

#include "Widgets/Sheets/SCameraSheetShot.h"

#include "CameraShakePresets.h"
#include "CameraShotTypeBindings.h"
#include "FTheatreAppStyle.h"
#include "Styling/AppStyle.h"

#include "Widgets/SCameraScrubStrip.h"
#include "Widgets/STheatreIconButton.h"
#include "Widgets/STheatreIconToggleButton.h"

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
		// Camera Shake -- per explicit user request, lives here (below the key-bindings table),
		// deliberately INDEPENDENT of which shot type/preset is selected above it: a stylistic layer
		// on top of whatever else the camera is doing, not a shot-type-specific behavior. See
		// FCameraLiveOperationContext::ApplyCameraShake for the actual application.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 11.f, 0.f, 0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("CameraShakeLabel", "CAMERA SHAKE"))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(STheatreIconToggleButton)
				.bFlat(true)
				.Width(0.f)
				.Height(32.f)
				.CornerRadius(8.f)
				.Label(LOCTEXT("ShakeEnabled", "Shake"))
				.bIsToggled(State->bCameraShakeEnabled)
				.OnToggled(this, &SCameraSheetShot::OnShakeEnabledToggled)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(SHorizontalBox)
				.IsEnabled_Lambda([this]() { return State->bCameraShakeEnabled; })
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 2.f, 0.f)[ MakeShakePresetChip(LOCTEXT("ShakeHandheldSubtle", "Handheld – Subtle"), TEXT("HandheldSubtle")) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 2.f, 0.f)[ MakeShakePresetChip(LOCTEXT("ShakeHandheldHeavy", "Handheld – Heavy"), TEXT("HandheldHeavy")) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 2.f, 0.f)[ MakeShakePresetChip(LOCTEXT("ShakeSteadicam", "Steadicam"), TEXT("Steadicam")) ]
				+ SHorizontalBox::Slot().AutoWidth()[ MakeShakePresetChip(LOCTEXT("ShakeDroneJitter", "Drone / Gimbal"), TEXT("DroneJitter")) ]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SCameraScrubStrip)
				.Label(LOCTEXT("ShakeIntensity", "Intensity"))
				.Suffix(LOCTEXT("PercentSuffix", "%"))
				.MinValue(0.f)
				.MaxValue(200.f)
				.StepSize(5.f)
				.Value_Lambda([this]() { return State->CameraShakeIntensity; })
				.OnValueChanged_Lambda([this](float V) { State->CameraShakeIntensity = V; })
				.IsEnabled_Lambda([this]() { return State->bCameraShakeEnabled; })
			]
		]
		// Smooth Input -- per explicit user request: "lazy" dampening of the RAW gamepad stick,
		// unconditional of Manual/Tracking mode or shot type -- a global config, moved here (below
		// Shake) from the Advanced Settings sheet. Each axis group gets its own enable toggle plus a
		// damping-sensitivity slider (State->TranslationDampingSpeed/RotationDampingSpeed --
		// FMath::FInterpTo's InterpSpeed; higher = snappier/less lag, lower = heavier/more lag) --
		// see FCameraLiveOperationContext::ApplyMovementAndRotation for the actual application.
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 11.f, 0.f, 0.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SmoothInputLabel", "SMOOTH INPUT"))
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
				.ColorAndOpacity(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextMuted")))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STheatreIconToggleButton)
					.bFlat(true)
					.Width(0.f)
					.Height(32.f)
					.CornerRadius(8.f)
					.Label(LOCTEXT("SmoothTranslation", "Smooth Translation"))
					.bIsToggled(State->bSmoothTranslation)
					.OnToggled_Lambda([this](bool bNewValue) { State->bSmoothTranslation = bNewValue; })
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SCameraScrubStrip)
					.Label(LOCTEXT("TranslationDamping", "Translation damping"))
					.MinValue(1.f).MaxValue(20.f).StepSize(0.5f)
					.Value_Lambda([this]() { return State->TranslationDampingSpeed; })
					.OnValueChanged_Lambda([this](float V) { State->TranslationDampingSpeed = V; })
					.IsEnabled_Lambda([this]() { return State->bSmoothTranslation; })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					// Per explicit user request: reverts just this axis group's damping-sensitivity
					// slider to its 6.f default -- same idiom as SCameraSheetFocus's Look Lock offset
					// revert button.
					SNew(STheatreIconButton)
					.bFlat(true)
					.Width(22.f)
					.Height(22.f)
					.IconSize(13.f)
					.CornerRadius(6.f)
					.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Undo"))
					.OnClicked(this, &SCameraSheetShot::OnRevertTranslationDampingClicked)
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(STheatreIconToggleButton)
					.bFlat(true)
					.Width(0.f)
					.Height(32.f)
					.CornerRadius(8.f)
					.Label(LOCTEXT("SmoothRotation", "Smooth Rotation"))
					.bIsToggled(State->bSmoothRotation)
					.OnToggled_Lambda([this](bool bNewValue) { State->bSmoothRotation = bNewValue; })
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
				[
					SNew(SCameraScrubStrip)
					.Label(LOCTEXT("RotationDamping", "Rotation damping"))
					.MinValue(1.f).MaxValue(20.f).StepSize(0.5f)
					.Value_Lambda([this]() { return State->RotationDampingSpeed; })
					.OnValueChanged_Lambda([this](float V) { State->RotationDampingSpeed = V; })
					.IsEnabled_Lambda([this]() { return State->bSmoothRotation; })
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STheatreIconButton)
					.bFlat(true)
					.Width(22.f)
					.Height(22.f)
					.IconSize(13.f)
					.CornerRadius(6.f)
					.IconColor(FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TextSecondary")))
					.Icon(FTheatreAppStyle::Get().GetBrush("Theatre.Icons.Undo"))
					.OnClicked(this, &SCameraSheetShot::OnRevertRotationDampingClicked)
				]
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

TSharedRef<SWidget> SCameraSheetShot::MakeShakePresetChip(const FText& Label, FName PresetId)
{
	static const FSlateBrush ChipBrush = FTheatreAppStyle::MakeRoundedBrush(FLinearColor::White, 8.f);

	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "NoBorder")
		.ContentPadding(0.f)
		.Cursor(EMouseCursor::Default)
		.OnClicked(this, &SCameraSheetShot::OnShakePresetClicked, PresetId)
		[
			SNew(SBorder)
			.BorderImage(&ChipBrush)
			.BorderBackgroundColor_Lambda([this, PresetId]() { return GetShakePresetTint(PresetId); })
			.Padding(FMargin(10.f, 6.f))
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(FTheatreAppStyle::Get().GetFontStyle("Theatre.Font.Small"))
			]
		];
}

FReply SCameraSheetShot::OnShakePresetClicked(FName PresetId)
{
	if (State.IsValid())
	{
		State->SelectedCameraShakePresetId = PresetId;
	}
	return FReply::Handled();
}

FSlateColor SCameraSheetShot::GetShakePresetTint(FName PresetId) const
{
	const bool bActive = State.IsValid() && State->SelectedCameraShakePresetId == PresetId;
	return bActive
		? FSlateColor(FLinearColor(0.91f, 0.7f, 0.51f, 0.3f)) // amber, matches the lock cards' own active tint
		: FSlateColor(FLinearColor(1.f, 1.f, 1.f, 0.05f));
}

void SCameraSheetShot::OnShakeEnabledToggled(bool bNewValue)
{
	if (State.IsValid())
	{
		State->bCameraShakeEnabled = bNewValue;
	}
}

FReply SCameraSheetShot::OnRevertTranslationDampingClicked()
{
	if (State.IsValid())
	{
		State->TranslationDampingSpeed = 6.f;
	}
	return FReply::Handled();
}

FReply SCameraSheetShot::OnRevertRotationDampingClicked()
{
	if (State.IsValid())
	{
		State->RotationDampingSpeed = 6.f;
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
