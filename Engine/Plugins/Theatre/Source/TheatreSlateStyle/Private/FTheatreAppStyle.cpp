// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#include "FTheatreAppStyle.h"

#include "Interfaces/IPluginManager.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"

namespace
{
	const FVector2D Icon16x16(16.f, 16.f);
	const FVector2D Icon20x20(20.f, 20.f);
}

TSharedPtr<FSlateStyleSet> FTheatreAppStyle::StyleSet;

namespace
{
	// The single derivation rule for interactive states.
	constexpr float HoverMultiplier    = 2.0f;
	constexpr float PressedMultiplier  = 0.5f;
	constexpr float DisabledMultiplier = 0.4f;
	constexpr float DisabledAlpha      = 0.45f;
}

FLinearColor FTheatreAppStyle::Hovered(const FLinearColor& Base)
{
	return FLinearColor(Base.R * HoverMultiplier, Base.G * HoverMultiplier, Base.B * HoverMultiplier, Base.A);
}

FLinearColor FTheatreAppStyle::Pressed(const FLinearColor& Base)
{
	return FLinearColor(Base.R * PressedMultiplier, Base.G * PressedMultiplier, Base.B * PressedMultiplier, 1.f);
}

FLinearColor FTheatreAppStyle::Disabled(const FLinearColor& Base)
{
	return FLinearColor(Base.R * DisabledMultiplier, Base.G * DisabledMultiplier, Base.B * DisabledMultiplier, DisabledAlpha);
}

FSlateBrush FTheatreAppStyle::MakeRoundedBrush(const FLinearColor& Color, float CornerRadius)
{
	FSlateBrush Brush;
	Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Brush.OutlineSettings = FSlateBrushOutlineSettings(CornerRadius);
	Brush.TintColor = FSlateColor(Color);
	return Brush;
}

FSlateBrush FTheatreAppStyle::MakeTransparentBrush(float CornerRadius)
{
	FSlateBrush Brush;
	Brush.TintColor = FSlateColor(FLinearColor(0.f, 0.f, 0.f, 0.f));
	Brush.OutlineSettings = FSlateBrushOutlineSettings(CornerRadius);
	return Brush;
}

FButtonStyle FTheatreAppStyle::MakeRoundedButtonStyle(const FLinearColor& Base, float CornerRadius)
{
	FButtonStyle Style;
	Style
	.SetNormal(MakeRoundedBrush(Base, CornerRadius))
	.SetHovered(MakeRoundedBrush(Hovered(Base), CornerRadius))
	.SetPressed(MakeRoundedBrush(Pressed(Base), CornerRadius))
	.SetDisabled(MakeRoundedBrush(Disabled(Base), CornerRadius))
	.SetNormalPadding(FMargin(0.f))
	.SetPressedPadding(FMargin(0.f));
	return Style;
}

FButtonStyle FTheatreAppStyle::MakeFlatButtonStyle(const FLinearColor& HoverColor, float CornerRadius)
{
	FButtonStyle Style;
	Style
	.SetNormal(MakeTransparentBrush(CornerRadius))
	.SetHovered(MakeRoundedBrush(HoverColor, CornerRadius))
	.SetPressed(MakeRoundedBrush(FLinearColor(0.f, 0.f, 0.f, 0.15f), CornerRadius))
	.SetDisabled(MakeTransparentBrush(CornerRadius))
	.SetNormalPadding(FMargin(0.f))
	.SetPressedPadding(FMargin(0.f));
	return Style;
}

FEditableTextBoxStyle FTheatreAppStyle::MakeRoundedInputStyle(const FLinearColor& Base, float CornerRadius, const FMargin& Padding)
{
	FEditableTextBoxStyle Style = FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
	Style
	.SetBackgroundImageNormal(MakeRoundedBrush(Base, CornerRadius))
	.SetBackgroundImageHovered(MakeRoundedBrush(Hovered(Base), CornerRadius))
	.SetBackgroundImageFocused(MakeRoundedBrush(Hovered(Base), CornerRadius))
	.SetBackgroundImageReadOnly(MakeRoundedBrush(Disabled(Base), CornerRadius))
	.SetForegroundColor(FSlateColor(Get().GetColor("Theatre.Colours.TextSecondary")))
	.SetPadding(Padding);
	return Style;
}

void FTheatreAppStyle::Initialize()
{
	if (StyleSet.IsValid())
		return;

	StyleSet = MakeShared<FSlateStyleSet>("TheatreAppStyle");

	StyleSet->SetParentStyleName(FAppStyle::GetAppStyleSetName());

	FString PluginBaseDir = IPluginManager::Get().FindPlugin("Theatre")->GetBaseDir();
	FString ResourcesDir = FPaths::Combine(PluginBaseDir, TEXT("Resources"));
	StyleSet->SetContentRoot(ResourcesDir);

	StyleSet->Set(
		"Theatre.Panels.Background",
		new FSlateColorBrush(FLinearColor(FColor::FromHex("#181614")))	// Baahubali_Previz_v07 Asset Library bar, user-supplied exact value
	);

	StyleSet->Set(
		"Theatre.Section.Background",
		new FSlateRoundedBoxBrush(FLinearColor::White, 5.f)
	);

	StyleSet->Set(
		"Theatre.TakeOutliner.Background",
		new FSlateRoundedBoxBrush(FLinearColor(FColor::FromHex("#232B3D")), 5.f)	// Baahubali_Previz_v07 Asset Library card tone (nested surface on the void)
	);

	StyleSet->Set(
		"Theatre.Toast.Background",
		new FSlateRoundedBoxBrush(FLinearColor(FColor::FromHex("#101119")).CopyWithNewOpacity(0.93f), 12.f)
	);

	// Rounded background for the whole floating left overlay (Outliner + Details column),
	// so it reads as one curved glass card like new_theatre_chrome.png. Cool dark fill at
	// near-full opacity (subtle glass), 12px corners, faint 1px rim light. NOTE: the corners
	// only stay clean because the overlay container pads its content by >= this radius (the
	// Outliner/Details sub-panels paint opaque square fills, and Slate clipping is rectangular
	// only - FSlateClippingZone is a 4-corner quad, no rounded scissor). See BuildOutlinerOverlay.
	StyleSet->Set(
		"Theatre.Overlay.Panel.Background",
		new FSlateRoundedBoxBrush(
			FLinearColor(FColor::FromHex("#101119")).CopyWithNewOpacity(0.96f),	// cool dark fill matching the target chrome
			12.f,																// corner radius (Slate units)
			FLinearColor(1.f, 1.f, 1.f, 0.06f),									// subtle 1px rim light
			1.f)
	);

	StyleSet->Set(
		"Theatre.Icons.Take",
		new FSlateImageBrush(ResourcesDir / "TakeIcon.png", FVector2D(16.0f, 16.0f) )
	);

	StyleSet->Set(
		"Theatre.Icons.AnimationTake",
		new FSlateImageBrush(ResourcesDir / "AnimationTakeIcon.png", FVector2D(16.0f, 16.0f) )
	);

	StyleSet->Set(
		"Theatre.Icons.WaypointTake",
		new FSlateImageBrush(ResourcesDir / "WaypointTakeIcon.png", FVector2D(16.0f, 16.0f) )
	);

	StyleSet->Set(
		"Theatre.Icons.Visible",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/eye"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Invisible",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/eye-off"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.FolderOpen",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/folder-open"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.PointLight",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/point-light"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.HelpCircle",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/help-circle"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Plus",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/plus"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Play",
		new FSlateImageBrush(ResourcesDir / "play.png", FVector2D(24.0f, 24.0f) )
	);

	StyleSet->Set(
		"Theatre.Icons.Rewind",
		new FSlateImageBrush(ResourcesDir / "rewind.png", FVector2D(24.0f, 24.0f) )
		);

	StyleSet->Set(
		"Theatre.Icons.Forward",
		new FSlateImageBrush(ResourcesDir / "forward.png", FVector2D(24.0f, 24.0f) )
		);

	StyleSet->Set(
		"Theatre.Icons.Record",
		new FSlateImageBrush(ResourcesDir / "record.png", FVector2D(24.0f, 24.0f) )
	);

	StyleSet->Set(
		"Theatre.Icons.Delete",
		new FSlateImageBrush(ResourcesDir / "DeleteIcon.png", FVector2D(12.0f, 12.0f) )
	);

	StyleSet->Set(
		"Theatre.Icons.Camera",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/camera"), TEXT(".svg")), FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.Actors",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/people"), TEXT(".svg")), FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.Previous",
		new FSlateImageBrush(ResourcesDir / "previous.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.Next",
		new FSlateImageBrush(ResourcesDir / "next.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.Orientation",
		new FSlateImageBrush(ResourcesDir / "orientcam.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.MoveCamera",
		new FSlateImageBrush(ResourcesDir / "movecam.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.CameraAngles",
		new FSlateImageBrush(ResourcesDir / "camangles.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.Lenses",
		new FSlateImageBrush(ResourcesDir / "lenses.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.Variants",
		new FSlateImageBrush(ResourcesDir / "variants.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.LoadAnimation",
		new FSlateImageBrush(ResourcesDir / "loadanimation.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.GenAnimation",
		new FSlateImageBrush(ResourcesDir / "genanimation.png", FVector2D(48.f, 48.f))
	);

	StyleSet->Set(
		"Theatre.Icons.Close",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/close"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Scene",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/layers"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Timeline",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/filmstrip"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.AssetLibrary",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/books"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Back",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/chevrons-left"), TEXT(".svg")), Icon16x16)
	);

	constexpr int OpacityBlend = 255;

	StyleSet->Set(
		"Theatre.Colours.PlaybackStart",
		FColor(32, 128, 32, OpacityBlend)	// 120, 75, 50 (HSV)
	);

	StyleSet->Set(
		"Theatre.Colours.PlaybackEnd",
		FColor(128, 32, 32, OpacityBlend)	// 75, 120, 50 (HSV)
	);

	StyleSet->Set(
		"Theatre.Colours.TrackLane",
		FColor(199, 207, 214, 20)
	);

	// ── Colour tokens ────────────────────────────────────────────────
	// Palette extracted from the Baahubali_Previz_v07 mockup (2026-07-08).
	// Previous values are preserved in FTheatreAppStyle.cpp.backup_2026-07-08_pre-baahubali-palette.bak — restore from there to revert.

	StyleSet->Set("Theatre.Colours.Accent", FLinearColor(FColor::FromHex(TEXT("#8B5CF6"))));
	StyleSet->Set("Theatre.Colours.ButtonDefault", FLinearColor(FColor::FromHex(TEXT("#242736"))).CopyWithNewOpacity(0.9f));
	StyleSet->Set("Theatre.Colours.InputDefault", FLinearColor(FColor::FromHex(TEXT("#1B1D27"))).CopyWithNewOpacity(0.9f));
	StyleSet->Set("Theatre.Colours.TextPrimary", FLinearColor(FColor::FromHex(TEXT("#F2F3F7"))).CopyWithNewOpacity(0.95f));
	StyleSet->Set("Theatre.Colours.TextSecondary", FLinearColor(FColor::FromHex(TEXT("#9AA1B0"))).CopyWithNewOpacity(0.9f));
	StyleSet->Set("Theatre.Colours.TextMuted", FLinearColor(FColor::FromHex(TEXT("#6B7280"))).CopyWithNewOpacity(0.7f));

	// ── Font tokens ──────────────────────────────────────────────────

	StyleSet->Set("Theatre.Font.Heading", FCoreStyle::GetDefaultFontStyle("Bold", 13));
	StyleSet->Set("Theatre.Font.Label", FCoreStyle::GetDefaultFontStyle("Bold", 10));
	StyleSet->Set("Theatre.Font.Body", FCoreStyle::GetDefaultFontStyle("Regular", 9));
	StyleSet->Set("Theatre.Font.Small", FCoreStyle::GetDefaultFontStyle("Regular", 8));

	// ── Merged from the retired FTheatreUsdEditorStyle ───────────────

	// Height of items in the stage/layer tree views
	StyleSet->Set("Theatre.Outliner.ListItemHeight", 20.f);

	/**
	 * Button without a background, border or foreground color that doesn't move when pressed.
	 * No foreground color is important to let the automatic slate foreground color propagate down.
	 */
	StyleSet->Set(
		"Theatre.Button.NoBorder",
		FButtonStyle()
			.SetNormal(FSlateNoResource())
			.SetHovered(FSlateNoResource())
			.SetPressed(FSlateNoResource())
			.SetDisabled(FSlateNoResource())
			.SetNormalPadding(FMargin(2, 2, 2, 2))
			.SetPressedPadding(FMargin(2, 2, 2, 2))
	);

	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet);
}

void FTheatreAppStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet);
		StyleSet.Reset();
	}
}

const ISlateStyle& FTheatreAppStyle::Get()
{
	return *StyleSet;
}

FName FTheatreAppStyle::GetStyleSetName()
{
	return "TheatreAppStyle";
}
