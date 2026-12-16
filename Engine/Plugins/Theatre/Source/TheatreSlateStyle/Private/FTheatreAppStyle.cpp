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

FLinearColor FTheatreAppStyle::Blend(const FLinearColor& A, const FLinearColor& B, float Alpha)
{
	// Blended in sRGB space, not linear: interpolating the already-gamma-decoded linear values
	// directly looks visibly lighter/washed out for saturated colors than blending their sRGB
	// bytes and decoding the result once, which is what a color picker / design reference blend
	// assumes.
	const FColor GammaA = A.ToFColorSRGB();
	const FColor GammaB = B.ToFColorSRGB();
	const FColor GammaBlend(
		(uint8)FMath::RoundToInt(FMath::Lerp((float)GammaA.R, (float)GammaB.R, Alpha)),
		(uint8)FMath::RoundToInt(FMath::Lerp((float)GammaA.G, (float)GammaB.G, Alpha)),
		(uint8)FMath::RoundToInt(FMath::Lerp((float)GammaA.B, (float)GammaB.B, Alpha)));
	return FLinearColor(GammaBlend);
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
		new FSlateColorBrush(FLinearColor(FColor::FromHex("#101119")))	// cool near-black panel fill, shared across all panels
	);

	// Recessed content surface, one step lighter than the panel fill: a panel's chrome (header,
	// sub-header strip) stays on Panels.Background and its BODY sits on this, so the two read as
	// separate panels without either needing a border. Cool-toned to stay in the palette - it
	// replaces the engine's FStyleColors::Recessed (#1A1A1A, a neutral grey), which the Outliner
	// tree was inheriting through the editor's default "TreeView" style.
	StyleSet->Set(
		"Theatre.Panels.BodyBackground",
		new FSlateColorBrush(FLinearColor(FColor::FromHex("#1B1D27")))
	);

	StyleSet->Set(
		"Theatre.Section.Background",
		new FSlateRoundedBoxBrush(FLinearColor::White, 5.f)
	);

	// Nested-surface tone - a panel sitting on the void, one step lighter than the panel fill.
	// Exported as a colour as well as a brush so chrome that needs the same surface but builds its
	// own rounded brush (the Asset Library tile's thumbnail plate) matches without restating the hex.
	const FLinearColor CardSurface = FLinearColor(FColor::FromHex("#232B3D"));
	StyleSet->Set("Theatre.Colours.CardSurface", CardSurface);

	StyleSet->Set(
		"Theatre.TakeOutliner.Background",
		new FSlateRoundedBoxBrush(CardSurface, 5.f)
	);

	// Floating-overlay card tone, shared by the toast and the Media Panel. Exported as a COLOUR token
	// as well as a brush so chrome that needs the same fill but cannot use a brush - e.g. an
	// STheatreIconButton, which takes an FLinearColor and builds its own rounded style - matches it
	// exactly instead of restating the hex. Radius is ToastBackgroundRadius, likewise shared.
	const FLinearColor ToastBackground = FLinearColor(FColor::FromHex("#101119")).CopyWithNewOpacity(0.93f);
	StyleSet->Set("Theatre.Colours.ToastBackground", ToastBackground);

	StyleSet->Set(
		"Theatre.Toast.Background",
		new FSlateRoundedBoxBrush(ToastBackground, FTheatreAppStyle::ToastBackgroundRadius)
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
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/motion-file"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.WaypointTake",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/waypoint-spline"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.CameraTake",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/camera"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.VCamTake",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/photo-camera"), TEXT(".svg")), Icon16x16)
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

	// Import Previz (timeline header): a clapperboard with an arrow entering it - shots coming in from the DCC.
	StyleSet->Set(
		"Theatre.Icons.PrevizImport",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/previz-import"), TEXT(".svg")), Icon20x20)
	);

	// Alternative drawn with it (2026-12-16): an arrow landing on a strip of shots.
	StyleSet->Set(
		"Theatre.Icons.PrevizShotsIn",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/previz-shots-in"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.PointLight",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/point-light"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.RectLight",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/light-rect"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.DomeLight",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/light-dome"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.DiskLight",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/light-disk"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.HelpCircle",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/help-circle"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Chat",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/chat"), TEXT(".svg")), Icon20x20)
	);

	// Generic "an agent said this" mark, used on chat bubbles until the stream carries which agent
	// spoke. Also the Director Agent's mark in the reference chrome.
	StyleSet->Set(
		"Theatre.Icons.Sparkles",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/sparkles"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Person",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/person"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Check",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/check"), TEXT(".svg")), Icon16x16)
	);

	// Agent chat: the destructive approval's mark, the conclusion's like/dislike, and the feedback
	// form's project-rule box.
	StyleSet->Set(
		"Theatre.Icons.AlertTriangle",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/alert-triangle"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.ThumbsUp",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/thumbs-up"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.ThumbsDown",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/thumbs-down"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Checkbox",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/checkbox"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.CheckboxChecked",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/checkbox-checked"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Edit",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/pen-tool"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Shot",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/clapperboard"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Filmstrip",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/filmstrip"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Plus",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/plus"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Play",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/play"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Pause",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/pause"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Stop",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/stop"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Rewind",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/chevrons-left"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Forward",
		new FSlateImageBrush(ResourcesDir / "forward.png", FVector2D(24.0f, 24.0f) )
		);

	StyleSet->Set(
		"Theatre.Icons.Record",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/record"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Delete",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/trash"), TEXT(".svg")), Icon20x20)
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
		"Theatre.Icons.Character",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/person"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Environment",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/mountain"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Props",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/cubes"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Lights",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/lights"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Cube",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/cube"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Foliage",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/foliage"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.FoliageLeaf",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/foliage-leaf"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.DirectionalLight",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/sun"), TEXT(".svg")), Icon20x20)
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

	// Camera Console viewfinder redesign -- left-pill icons, paths lifted straight from the Claude
	// Design source's own icon() helper (24-unit viewBox, stroke-width 1.6, round caps/joins) so they
	// match the mockup exactly rather than approximating with an unrelated existing icon.
	StyleSet->Set(
		"Theatre.Icons.GuidesGrid",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/grid-3x3"), TEXT(".svg")), Icon20x20)
	);
	StyleSet->Set(
		"Theatre.Icons.SafeAreaAction",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/safe-area-action"), TEXT(".svg")), Icon20x20)
	);
	StyleSet->Set(
		"Theatre.Icons.SafeAreaTitle",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/safe-area-title"), TEXT(".svg")), Icon20x20)
	);
	StyleSet->Set(
		"Theatre.Icons.Letterbox",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/letterbox"), TEXT(".svg")), Icon20x20)
	);
	StyleSet->Set(
		"Theatre.Icons.FinderHud",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/finder-hud"), TEXT(".svg")), Icon20x20)
	);
	// Per explicit user request: a compact icon for the Advanced Settings sheet's DOF-formula A/B
	// toggle (was an overflowing text button) -- a stylized italic "f", doubling as both the
	// musical "forte" dynamic mark and the photographic f-stop/aperture notation.
	StyleSet->Set(
		"Theatre.Icons.Forte",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/forte"), TEXT(".svg")), Icon20x20)
	);

	// Per explicit user request: the Shot sheet's 3 shot-type cards (and the console's own "Shot"
	// pill, which shows the selected one's icon in place of its label) each get their own icon.
	// Free Operate reuses the existing "Move" 4-arrow glyph (Theatre.Icons.Move, registered above)
	// verbatim -- searched the icon set first, per this codebase's own convention, and it already
	// means exactly "unrestricted movement on every axis". Dolly In/Out and Zolly have no existing
	// equivalent, so these two are new: a horizontal double-arrow (push/pull along one line) for
	// Dolly In/Out, and a trapezoid (the forced-perspective shape a dolly-zoom produces) for Zolly.
	StyleSet->Set(
		"Theatre.Icons.ShotDollyInOut",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/dolly-inout"), TEXT(".svg")), Icon20x20)
	);
	StyleSet->Set(
		"Theatre.Icons.ShotZolly",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/zolly"), TEXT(".svg")), Icon20x20)
	);

	// Per explicit user request: the console's "Direction" pill shows this instead of its text
	// label, same idiom as the Shot pill's icon-in-place-of-text above. The SVG already existed
	// (icons/axis-gizmo.svg) but had never been registered as a style-set brush until now.
	StyleSet->Set(
		"Theatre.Icons.AxisGizmo",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/axis-gizmo"), TEXT(".svg")), Icon20x20)
	);

	// Collapse/expand toggles for the left (Format & overlays) and right (Lens, motion & shot)
	// control-stack panels -- same "lift the path straight from the design" reasoning as the icons
	// just above.
	StyleSet->Set(
		"Theatre.Icons.FormatToggle",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/format-toggle"), TEXT(".svg")), Icon20x20)
	);
	StyleSet->Set(
		"Theatre.Icons.LensToggle",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/lens-toggle"), TEXT(".svg")), Icon20x20)
	);

	StyleSet->Set(
		"Theatre.Icons.Scene",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/layers"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Timeline",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/panel"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.AssetLibrary",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/books"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.Back",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/chevrons-left"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.ChevronLeft",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/chevron-left"), TEXT(".svg")), Icon16x16)
	);

	// Used by the panel "Hide" buttons (Asset Library / Timeline headers) and the collapsed
	// drawer tab, so the collapse direction reads the same in both states.
	StyleSet->Set(
		"Theatre.Icons.ChevronDown",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/chevron-down"), TEXT(".svg")), Icon16x16)
	);

	StyleSet->Set(
		"Theatre.Icons.ChevronUp",
		new FSlateVectorImageBrush(StyleSet->RootToContentDir(TEXT("icons/chevron-up"), TEXT(".svg")), Icon16x16)
	);

	// ── Viewport toolbar ─────────────────────────────────────────────
	// The top-centre viewport toolbar (STheatreViewportToolbar). Icon-only buttons, so these glyphs
	// carry the entire meaning - keep them distinct from each other at 18px. "Camera" deliberately
	// reuses the existing Theatre.Icons.Camera rather than adding a near-duplicate.
	{
		const TCHAR* ToolbarIcons[][2] = {
			{TEXT("Theatre.Icons.Save"), TEXT("icons/save")},
			{TEXT("Theatre.Icons.Settings"), TEXT("icons/settings")},
			{TEXT("Theatre.Icons.Undo"), TEXT("icons/undo")},
			{TEXT("Theatre.Icons.Redo"), TEXT("icons/redo")},
			{TEXT("Theatre.Icons.Cursor"), TEXT("icons/cursor")},
			{TEXT("Theatre.Icons.Move"), TEXT("icons/move")},
			{TEXT("Theatre.Icons.Rotate"), TEXT("icons/rotate")},
			{TEXT("Theatre.Icons.Scale"), TEXT("icons/scale")},
			// Duplicate. Reuses the pre-existing copy.svg (it was on disk but never registered).
			{TEXT("Theatre.Icons.Copy"), TEXT("icons/copy")},
			// Rows in the toolbar's Settings dropdown. There is no log glyph on disk, so the terminal
			// icon stands in for the output log.
			{TEXT("Theatre.Icons.Layers"), TEXT("icons/layers")},
			{TEXT("Theatre.Icons.Log"), TEXT("icons/command")},
			// Waypoint panel's Maintain Offset toggle. Same stroke weight as Rotate, which sits beside it.
			{TEXT("Theatre.Icons.Route"), TEXT("icons/route")},
			// Matte View toggle (ADR 65): a half-filled disc, read as "flat fill" next to the light glyphs.
			{TEXT("Theatre.Icons.Matte"), TEXT("icons/matte")},
		};
		for (const TCHAR* const (&Entry)[2] : ToolbarIcons)
		{
			StyleSet->Set(Entry[0], new FSlateVectorImageBrush(StyleSet->RootToContentDir(Entry[1], TEXT(".svg")), Icon16x16));
		}
	}

	// Playback range guides. Translucent rather than the saturated primaries they used to be:
	// they mark a range the user set, so they should sit behind the content instead of reading
	// like error lines running the height of the track area.
	constexpr uint8 PlaybackGuideAlpha = 110;

	StyleSet->Set(
		"Theatre.Colours.PlaybackStart",
		FColor(94, 214, 143, PlaybackGuideAlpha)
	);

	StyleSet->Set(
		"Theatre.Colours.PlaybackEnd",
		FColor(232, 108, 108, PlaybackGuideAlpha)
	);

	StyleSet->Set(
		"Theatre.Colours.TrackLane",
		// Faint enough to read as a lane the bars sit in, not as a band competing with them
		FColor(199, 207, 214, 10)
	);

	// ── Colour tokens ────────────────────────────────────────────────
	// Palette extracted from the Baahubali_Previz_v07 mockup (2026-07-08).
	// Previous values are preserved in FTheatreAppStyle.cpp.backup_2026-07-08_pre-baahubali-palette.bak — restore from there to revert.

	StyleSet->Set("Theatre.Colours.Accent", FLinearColor(FColor::FromHex(TEXT("#8B5CF6"))));
	StyleSet->Set("Theatre.Colours.PanelBackground", FLinearColor(FColor::FromHex(TEXT("#101119"))));
	StyleSet->Set("Theatre.Colours.ButtonDefault", FLinearColor(FColor::FromHex(TEXT("#242736"))).CopyWithNewOpacity(0.9f));
	StyleSet->Set("Theatre.Colours.InputDefault", FLinearColor(FColor::FromHex(TEXT("#1B1D27"))).CopyWithNewOpacity(0.9f));
	StyleSet->Set("Theatre.Colours.TextPrimary", FLinearColor(FColor::FromHex(TEXT("#F2F3F7"))).CopyWithNewOpacity(0.95f));
	StyleSet->Set("Theatre.Colours.TextSecondary", FLinearColor(FColor::FromHex(TEXT("#9AA1B0"))).CopyWithNewOpacity(0.9f));
	StyleSet->Set("Theatre.Colours.TextMuted", FLinearColor(FColor::FromHex(TEXT("#6B7280"))).CopyWithNewOpacity(0.7f));
	StyleSet->Set("Theatre.Colours.Warning", FLinearColor(FColor::FromHex(TEXT("#F2B84B"))));
	// Irreversible actions - the agent chat's destructive approval bubble. Distinct from Warning, which
	// says "look at this"; this one says "this cannot be undone".
	StyleSet->Set("Theatre.Colours.Destructive", FLinearColor(FColor::FromHex(TEXT("#EF4444"))));

	// Axis identity colours for the transform fields' narrow label bars (Details panel). Red/green/blue
	// per axis is a universal DCC convention - the hues are pulled into the palette's saturation band
	// rather than remapped, because changing which hue means which axis costs recognition for nothing.
	// Deliberately their own tokens and not aliases of Destructive/TakeAnim, which happen to sit at
	// similar hues but mean something else; retoning those must not silently retone the axes.
	StyleSet->Set("Theatre.Colours.AxisX", FLinearColor(FColor::FromHex(TEXT("#EF4444"))));
	StyleSet->Set("Theatre.Colours.AxisY", FLinearColor(FColor::FromHex(TEXT("#4ADE80"))));
	StyleSet->Set("Theatre.Colours.AxisZ", FLinearColor(FColor::FromHex(TEXT("#4A9EFF"))));
  
	// ── Slider (STheatreSlider) ──────────────────────────────────────
	// Nothing slider-shaped existed in this style set before this pass (grepped for "Slider" /
	// FSliderStyle / FProgressBarStyle across TheatreSlateStyle and found none) - registering
	// minimal styles from the already-existing Accent/TextMuted tokens rather than inventing new
	// colours, per house convention.
	{
		// Reference artifact's Sld thumb/track (ImaginariumCamera-ViewRig.jsx's .slider CSS) is a
		// 4px bar with a 14px circular thumb; matched here rather than picking arbitrary numbers.
		constexpr float SliderThumbDiameter = 14.f;
		constexpr float SliderBarThickness = 4.f;

		const FLinearColor Accent = Get().GetColor("Theatre.Colours.Accent");
		const FLinearColor MutedTrack = Get().GetColor("Theatre.Colours.TextMuted");

		FSlateBrush ThumbNormal = MakeRoundedBrush(Accent, SliderThumbDiameter * 0.5f);
		ThumbNormal.ImageSize = FVector2D(SliderThumbDiameter, SliderThumbDiameter);
		FSlateBrush ThumbHovered = MakeRoundedBrush(Hovered(Accent), SliderThumbDiameter * 0.5f);
		ThumbHovered.ImageSize = FVector2D(SliderThumbDiameter, SliderThumbDiameter);
		FSlateBrush ThumbDisabled = MakeRoundedBrush(Disabled(Accent), SliderThumbDiameter * 0.5f);
		ThumbDisabled.ImageSize = FVector2D(SliderThumbDiameter, SliderThumbDiameter);

		// SSlider draws this "bar" the FULL track width in one colour - it has no separate fill
		// segment (see SSlider::OnPaint). STheatreSlider hides this entirely (SliderBarColor set
		// transparent at the call site) and uses Theatre.Slider.Track's SProgressBar for the fill
		// look instead, but this style is still registered as a real, usable slider style in its
		// own right for any future direct SSlider caller.
		FSlateBrush BarNormal = MakeRoundedBrush(MutedTrack, SliderBarThickness * 0.5f);
		FSlateBrush BarDisabled = MakeRoundedBrush(Disabled(MutedTrack), SliderBarThickness * 0.5f);

		FSliderStyle SliderStyle;
		SliderStyle
			.SetNormalBarImage(BarNormal)
			.SetHoveredBarImage(BarNormal)
			.SetDisabledBarImage(BarDisabled)
			.SetNormalThumbImage(ThumbNormal)
			.SetHoveredThumbImage(ThumbHovered)
			.SetDisabledThumbImage(ThumbDisabled)
			.SetBarThickness(SliderBarThickness);
		StyleSet->Set("Theatre.Slider", SliderStyle);

		// The actual "fill" half of STheatreSlider's track+fill+thumb: background = muted track
		// tone, fill = Accent, sized to the caller's normalized value. Animation disabled - a
		// shimmering fill reads as "loading", not as a value readout.
		FProgressBarStyle ProgressBarStyle;
		ProgressBarStyle
			.SetBackgroundImage(MakeRoundedBrush(MutedTrack, SliderBarThickness * 0.5f))
			.SetFillImage(MakeRoundedBrush(Accent, SliderBarThickness * 0.5f))
			.SetEnableFillAnimation(false);
		StyleSet->Set("Theatre.Slider.Track", ProgressBarStyle);
	}

	// Take-type accent colours (STakeRow icon tint) - one hue per UTheatreTakeBase subclass.
	StyleSet->Set("Theatre.Colours.TakeAnim", FLinearColor(FColor::FromHex(TEXT("#4A9EFF"))));
	StyleSet->Set("Theatre.Colours.TakeCamera", FLinearColor(FColor::FromHex(TEXT("#EC4899"))));
	StyleSet->Set("Theatre.Colours.TakeVCam", FLinearColor(FColor::FromHex(TEXT("#22D3EE"))));

	StyleSet->Set(
		"Theatre.Breadcrumb.CurrentPill",
		// Muted accent (accent blended down toward the panel) - the reference's current-segment
		// pill reads darker/less saturated than the full accent used for primary action pills.
		new FSlateRoundedBoxBrush(Blend(Get().GetColor("Theatre.Colours.PanelBackground"), Get().GetColor("Theatre.Colours.Accent"), 0.45f), 6.f)
	);

	// Selected row inside a floating overlay card (the waypoint list). Blended onto the card's own
	// toast surface rather than PanelBackground, and baked opaque for the same reason as
	// Theatre.TableRow's selection brushes.
	StyleSet->Set(
		"Theatre.OverlayCard.RowSelected",
		new FSlateRoundedBoxBrush(Blend(Get().GetColor("Theatre.Colours.ToastBackground"), Get().GetColor("Theatre.Colours.Accent"), 0.35f), 6.f)
	);

	// ── Timeline track-area tokens ───────────────────────────────────

	// Neutral surface every section bar is filled with; take type is carried by the bar's icon
	// tint, not by the fill. Pitched well above the lane wash it sits on - at the card-surface
	// tone (#232B3D) the bar and the lane were within a few values of each other and the bar's
	// rounding and rim both disappeared, leaving a smear instead of a pill.
	StyleSet->Set("Theatre.Colours.SectionFill", FLinearColor(FColor::FromHex(TEXT("#333C52"))));

	// Playhead's current-time readout. The brush carries only the corner radius and rim; its fill
	// is left transparent because FSlateDrawElement::MakeBox REPLACES a rounded box's fill with the
	// tint passed at the draw site (Element.SetTint(InTint)) rather than multiplying by the brush's
	// own, while the rim always comes from OutlineSettings. So the fill colour is the tint below.
	StyleSet->Set("Theatre.Colours.PlayheadChip", FLinearColor(FColor::FromHex(TEXT("#1B1D27"))));

	StyleSet->Set(
		"Theatre.Timeline.PlayheadChip",
		new FSlateRoundedBoxBrush(FLinearColor::Transparent, 5.f, FLinearColor(1.f, 1.f, 1.f, 0.30f), 1.f)
	);

	// Band shared by the sub-header label and the time ruler, lifting that row off the track area.
	StyleSet->Set(
		"Theatre.Timeline.RulerBand",
		new FSlateColorBrush(FLinearColor(FColor::FromHex(TEXT("#16171F"))))
	);

	// Ruler tick hairlines. Major marks run the band's full height, so they stay very faint - at
	// label weight a full-height mark per label turns the band into a grid. Minor marks are only a
	// few pixels tall at the band's edge, so they can carry more contrast and read as ruler detail.
	StyleSet->Set("Theatre.Colours.RulerTick", FLinearColor(1.f, 1.f, 1.f, 0.14f));
	StyleSet->Set("Theatre.Colours.RulerTickMinor", FLinearColor(1.f, 1.f, 1.f, 0.28f));

	// Section bars are a tinted fill (Theatre.Section.Background) with one of these rims drawn
	// over it, giving the bar a defined edge against the lane. For a RoundedBox brush the outline
	// colour comes from the brush's own OutlineSettings and is not multiplied by the element tint,
	// so these are fixed white-on-fill rather than per-section hues.
	StyleSet->Set(
		"Theatre.Timeline.Section.Rim",
		new FSlateRoundedBoxBrush(FLinearColor::Transparent, 5.f, FLinearColor(1.f, 1.f, 1.f, 0.18f), 1.f)
	);

	StyleSet->Set(
		"Theatre.Timeline.Section.RimSelected",
		new FSlateRoundedBoxBrush(FLinearColor::Transparent, 5.f, FLinearColor(1.f, 1.f, 1.f, 0.55f), 1.5f)
	);

	StyleSet->Set("Theatre.Colours.Playhead", FLinearColor(FColor::FromHex(TEXT("#F2F3F7"))));

	// Halo stacked under the playhead's core line. Cool white so the bloom reads as light coming
	// off the line rather than as a coloured outline; per-pass opacity lives in STimeSlider.
	const FLinearColor PlayheadGlow(0.85f, 0.90f, 1.f, 1.f);
	StyleSet->Set("Theatre.Colours.PlayheadGlow", PlayheadGlow);

	// The same halo traced around a section bar (a shot about to be resized): rings centred on the bar's edge, widest
	// and faintest first, with the playhead's band widths and opacities. A ring is a transparent-fill rounded box whose
	// outline is the band, so its colour lives in the brush; the bar's corner radius plus half the band keeps each ring
	// concentric with the bar. Drawn by STakeRow, which reads each ring's width back from its brush.
	{
		struct FSectionHaloPass
		{
			float Width;
			float Opacity;
		};
		const FSectionHaloPass SectionHaloPasses[] = {
			{ 13.0f, 0.08f },
			{ 10.0f, 0.12f },
			{  7.0f, 0.18f },
			{  4.5f, 0.26f },
			{  2.5f, 0.38f },
		};
		for (int32 PassIndex = 0; PassIndex < UE_ARRAY_COUNT(SectionHaloPasses); ++PassIndex)
		{
			const FSectionHaloPass& Pass = SectionHaloPasses[PassIndex];
			StyleSet->Set(
				*FString::Printf(TEXT("Theatre.Timeline.Section.Halo%d"), PassIndex),
				new FSlateRoundedBoxBrush(FLinearColor::Transparent, 5.f + Pass.Width * 0.5f, PlayheadGlow.CopyWithNewOpacity(Pass.Opacity), Pass.Width)
			);
		}
		StyleSet->Set("Theatre.Timeline.Section.HaloPasses", (float)UE_ARRAY_COUNT(SectionHaloPasses));
	}

	// Outline of a section bar's extent before the drag that is changing it, so the change reads against the original.
	StyleSet->Set(
		"Theatre.Timeline.Section.Ghost",
		new FSlateRoundedBoxBrush(FLinearColor::Transparent, 5.f, FLinearColor(1.f, 1.f, 1.f, 0.35f), 1.f)
	);

	// Shade over the frames of a bar that can't be shown yet (a lengthened shot past its saved frames, a new shot).
	// Rounded on the right only, where it meets the bar's own end; the fill is the tint below (MakeBox replaces it).
	StyleSet->Set(
		"Theatre.Timeline.Section.Pending",
		new FSlateRoundedBoxBrush(FLinearColor::Transparent, FVector4(0.f, 5.f, 5.f, 0.f))
	);
	StyleSet->Set("Theatre.Colours.SectionPending", FLinearColor(0.f, 0.f, 0.f, 0.45f));

	// Small pill on a shot bar naming an unapplied scene edit (New, Copy, Resized, Moved).
	StyleSet->Set(
		"Theatre.Timeline.Section.Badge",
		new FSlateRoundedBoxBrush(FLinearColor::White, 4.f)
	);

	// Gap left above and below a section bar inside its lane, so consecutive bars read as separate
	// pills. Deliberately small: take lanes are only as tall as an outliner row, so the bar needs
	// nearly all of that height to hold a 16px icon and its label without looking like a hairline.
	StyleSet->Set("Theatre.Timeline.SectionVerticalInset", 2.f);

	// Horizontal padding inside a section bar, before its icon and after its label.
	StyleSet->Set("Theatre.Timeline.SectionHorizontalPadding", 8.f);

	// Film perforations along the top and bottom edge of a shot bar in the scene view: one hole every Pitch px on a
	// pitch anchored to the timeline, so the holes of neighbouring shots continue as one strip. A hole is the brush
	// tinted ReelHole (a direct tint replaces a rounded box's fill), a see-through dark over the bar's fill.
	StyleSet->Set("Theatre.Timeline.Reel.Hole", new FSlateRoundedBoxBrush(FLinearColor::White, 1.f));
	StyleSet->Set("Theatre.Colours.ReelHole", FLinearColor(0.f, 0.f, 0.f, 0.5f));
	StyleSet->Set("Theatre.Timeline.Reel.HoleWidth", 4.f);
	StyleSet->Set("Theatre.Timeline.Reel.HoleHeight", 3.f);
	StyleSet->Set("Theatre.Timeline.Reel.Pitch", 10.f);
	// Distance from the bar's top (and bottom) edge to its row of holes.
	StyleSet->Set("Theatre.Timeline.Reel.EdgeInset", 3.f);

	// ── Font tokens ──────────────────────────────────────────────────

	StyleSet->Set("Theatre.Font.Heading", FCoreStyle::GetDefaultFontStyle("Bold", 13));
	StyleSet->Set("Theatre.Font.Label", FCoreStyle::GetDefaultFontStyle("Bold", 10));
	StyleSet->Set("Theatre.Font.Body", FCoreStyle::GetDefaultFontStyle("Regular", 9));
	StyleSet->Set("Theatre.Font.Small", FCoreStyle::GetDefaultFontStyle("Regular", 8));
	// Body weight in italic, for transient status text ("Thinking...", "waiting for the agent") where
	// the slant is what separates a machine status line from the conversation around it.
	StyleSet->Set("Theatre.Font.BodyItalic", FCoreStyle::GetDefaultFontStyle("Italic", 9));

	// ── Text-block styles ────────────────────────────────────────────
	//
	// For the widgets that take a whole FTextBlockStyle rather than a font and a colour - the editable
	// text family in particular. SMultiLineEditableText has NO ColorAndOpacity: its colour, highlight
	// and shadow all come from its TextStyle, which defaults to FCoreStyle's NormalText. Setting only
	// the font there leaves engine colour behind, which is the same leak the engine ButtonStyle causes.
	{
		FTextBlockStyle Body = FTextBlockStyle()
			.SetFont(StyleSet->GetFontStyle("Theatre.Font.Body"))
			.SetColorAndOpacity(FSlateColor(StyleSet->GetColor("Theatre.Colours.TextPrimary")))
			.SetHighlightColor(StyleSet->GetColor("Theatre.Colours.Accent"))
			.SetShadowOffset(FVector2D::ZeroVector)
			.SetShadowColorAndOpacity(FLinearColor::Transparent);
		StyleSet->Set("Theatre.Text.Body", Body);
	}

	// Dimming scrim behind a blocking in-window dialog (the slow-task progress card). Translucent
	// rather than opaque so the viewport stays readable underneath - it signals "busy", it is not a
	// curtain. Flat, not rounded: it covers the whole window.
	StyleSet->Set(
		"Theatre.Progress.Scrim",
		new FSlateColorBrush(FLinearColor(0.f, 0.f, 0.f, 0.55f))
	);

	// NOTE: a "Theatre.Window.Borderless" FWindowStyle was tried here so the progress dialog could be a
	// rounded top-level window. It was removed as unreachable: nulling the window's own brushes is not
	// enough, because the window SURFACE stays rectangular unless the window is per-pixel transparent -
	// and that path is compiled out of this engine build (SlateRHIRenderer.cpp guards it with
	// `#if ALPHA_BLENDED_WINDOWS`, which is referenced but never defined). Rounded floating chrome has
	// to be an in-window overlay; see FTheatreFeedbackContext.

	// ── Merged from the retired FTheatreUsdEditorStyle ───────────────

	// Height of items in the stage/layer tree views
	StyleSet->Set("Theatre.Outliner.ListItemHeight", 20.f);
	// The scene view's single row of shots: 2.5x an outliner row, so the shot blocks read as the subject of the view.
	StyleSet->Set("Theatre.Timeline.SceneShotRowHeight", 50.f);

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

	// Row style for STableRow-based list/tree rows (Outliner, Timeline); replaces the engine
	// default's blue selection/hover brushes. Solid tones blended from the Accent/PanelBackground
	// tokens rather than a translucent tint drawn over the row at runtime - a partial-alpha wash
	// renders far lighter on screen than the blend math predicts (washed-out lavender instead of
	// a muted violet), so the blend is computed here and baked into an opaque brush instead. Drop
	// indicators and parent-row brush are inherited from the engine default so drag-drop feedback
	// still works.
	{
		FTableRowStyle RowStyle = FTableRowStyle::GetDefault();
		const FLinearColor RowHoverTint(1.f, 1.f, 1.f, 0.05f);
		const FLinearColor Accent = Get().GetColor("Theatre.Colours.Accent");
		const FLinearColor PanelBackground = Get().GetColor("Theatre.Colours.PanelBackground");
		const FLinearColor SelectedActive = Blend(PanelBackground, Accent, 0.35f);
		const FLinearColor SelectedActiveHovered = Blend(PanelBackground, Accent, 0.45f);
		const FLinearColor SelectedInactive = Blend(PanelBackground, Accent, 0.2f);
		const FLinearColor SelectedInactiveHovered = Blend(PanelBackground, Accent, 0.28f);

		RowStyle
			.SetEvenRowBackgroundBrush(FSlateNoResource())
			.SetEvenRowBackgroundHoveredBrush(MakeRoundedBrush(RowHoverTint, 0.f))
			.SetOddRowBackgroundBrush(FSlateNoResource())
			.SetOddRowBackgroundHoveredBrush(MakeRoundedBrush(RowHoverTint, 0.f))
			.SetActiveBrush(MakeRoundedBrush(SelectedActive, 0.f))
			.SetActiveHoveredBrush(MakeRoundedBrush(SelectedActiveHovered, 0.f))
			.SetInactiveBrush(MakeRoundedBrush(SelectedInactive, 0.f))
			.SetInactiveHoveredBrush(MakeRoundedBrush(SelectedInactiveHovered, 0.f))
			.SetActiveHighlightedBrush(MakeRoundedBrush(SelectedActive, 0.f))
			.SetInactiveHighlightedBrush(MakeRoundedBrush(SelectedInactive, 0.f))
			.SetSelectorFocusedBrush(FSlateNoResource())
			.SetTextColor(FSlateColor(Get().GetColor("Theatre.Colours.TextPrimary")))
			.SetSelectedTextColor(FSlateColor(Get().GetColor("Theatre.Colours.TextPrimary")));

		StyleSet->Set("Theatre.TableRow", RowStyle);
	}

	// Tree/list background. The engine's editor style sets "TreeView" to FStyleColors::Recessed, so any
	// STreeView left on the default paints a neutral #1A1A1A body inside an otherwise cool-toned panel.
	// Same recessed role, Theatre tone.
	StyleSet->Set(
		"Theatre.TreeView",
		FTableViewStyle().SetBackgroundBrush(*Get().GetBrush("Theatre.Panels.BodyBackground"))
	);

	// Spin box for SNumericEntryBox-based fields (the Details panel's transform rows). NOT derived from
	// the engine's "NumericEntrySpinBox": that style paints its ActiveFill and its focused outline with
	// FStyleColors::Primary - Unreal's stock blue - so a dragged transform field flashes engine blue
	// inside an otherwise Theatre-toned panel. Every brush is restated here from Theatre tokens.
	//
	// The fill brushes are the bar that tracks the value as the field is dragged; Accent is the tracking
	// state, InputDefault the resting one. Radius is InputCornerRadius, shared with the editable text box
	// this control swaps to on click (see MakeRoundedInputStyle) so the silhouette does not change.
	{
		const FLinearColor InputDefault = Get().GetColor("Theatre.Colours.InputDefault");
		const FLinearColor Accent       = Get().GetColor("Theatre.Colours.Accent");

		StyleSet->Set(
			"Theatre.SpinBox",
			FSpinBoxStyle()
				.SetBackgroundBrush(MakeRoundedBrush(InputDefault, InputCornerRadius))
				.SetHoveredBackgroundBrush(MakeRoundedBrush(Hovered(InputDefault), InputCornerRadius))
				.SetActiveBackgroundBrush(MakeRoundedBrush(Hovered(InputDefault), InputCornerRadius))
				.SetActiveFillBrush(MakeRoundedBrush(Accent, InputCornerRadius))
				.SetHoveredFillBrush(MakeRoundedBrush(Hovered(InputDefault), InputCornerRadius))
				.SetInactiveFillBrush(MakeRoundedBrush(InputDefault, InputCornerRadius))
				.SetArrowsImage(FSlateNoResource())
				.SetForegroundColor(FSlateColor(Get().GetColor("Theatre.Colours.TextPrimary")))
				// Engine's own text padding and inset - geometry, not colour, and the numeric entry box
				// relies on them to line the text up with the label bar.
				.SetTextPadding(FMargin(7.f, 2.5f, 7.f, 2.5f))
				.SetInsetPadding(FMargin(1.f))
		);
	}

	// Search field for panel headers. Derived from the engine's SearchBox so the clear button and
	// result-navigation arrows keep their engine brushes, with only the text-box chrome swapped for
	// the Theatre rounded input. Glass is left-aligned to put the magnifier ahead of the text.
	{
		FSearchBoxStyle SearchBoxStyle = FAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>("SearchBox");
		SearchBoxStyle
			.SetTextBoxStyle(MakeRoundedInputStyle(
				Get().GetColor("Theatre.Colours.InputDefault"),
				8.f,
				FMargin(8.f, 4.f)))
			.SetLeftAlignGlassImageAndClearButton(true);

		StyleSet->Set("Theatre.SearchBox", SearchBoxStyle);
	}

	// Row style for tile-view rows whose CONTENT draws its own selection state (STheatreAssetItem
	// paints an accent ring). Every state brush is transparent so the row contributes no fill at all -
	// otherwise the row's own highlight would sit behind the card as a second, mismatched selection.
	//
	// Derived from Theatre.TableRow rather than FTableRowStyle::GetDefault(): that default leaves every
	// brush default-constructed, and a default FSlateBrush is DrawAs=Image with no resource, which Slate
	// paints as solid WHITE. Even/Odd background are exactly the brushes STableRow::GetBorder() returns
	// for an unselected row, so the default frames every tile in white.
	{
		// Even/Odd (and their hovered variants) are inherited from Theatre.TableRow, which already
		// sets them to FSlateNoResource - a genuine no-draw, cheaper than a zero-alpha brush.
		FTableRowStyle TileRowStyle = Get().GetWidgetStyle<FTableRowStyle>("Theatre.TableRow");
		const FSlateBrush Transparent = MakeTransparentBrush(0.f);

		TileRowStyle
			.SetActiveBrush(Transparent)
			.SetActiveHoveredBrush(Transparent)
			.SetInactiveBrush(Transparent)
			.SetInactiveHoveredBrush(Transparent)
			.SetActiveHighlightedBrush(Transparent)
			.SetInactiveHighlightedBrush(Transparent);

		StyleSet->Set("Theatre.AssetTile.Row", TileRowStyle);
	}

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
