// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#pragma once

#include "Styling/SlateStyle.h"
#include "Styling/SlateTypes.h"

/**
 * The single style owner for the whole Theatre plugin.
 *
 * Two layers:
 *  - Tokens registered in the style set — colors ("Theatre.Colours.*"),
 *    fonts ("Theatre.Font.*"), brushes and icons. Look up via Get().
 *  - Shared style logic — the rounded-brush helper and the single
 *    hover/pressed/disabled derivation rule for interactive widgets.
 *
 * Widgets consume these instead of computing their own visuals inline.
 */
class THEATRESLATESTYLE_API FTheatreAppStyle
{
public:
	static void Initialize();
	static void Shutdown();

	static const ISlateStyle& Get();
	static FName GetStyleSetName();

	/**
	 * Corner radius of the floating-overlay card tone ("Theatre.Toast.Background" / the
	 * "Theatre.Colours.ToastBackground" colour token). Exposed so a widget that must MATCH that card
	 * but builds its own rounded style - e.g. an STheatreIconButton, which takes a colour + radius
	 * rather than a brush - gets the same silhouette without restating the number.
	 */
	static constexpr float ToastBackgroundRadius = 12.f;

	/**
	 * Corner radius shared by the numeric-input family - the "Theatre.SpinBox" style and the
	 * MakeRoundedInputStyle text box drawn behind it. A spin box and its editable text box are the
	 * SAME control in two states (SNumericEntryBox swaps between them), so a mismatch here shows up
	 * as the field changing silhouette the moment it is clicked into.
	 */
	static constexpr float InputCornerRadius = 6.f;

	/**
	 * Interactive-state derivation — the one rule for the whole plugin.
	 * Widgets must not invent their own multipliers.
	 */
	static FLinearColor Hovered(const FLinearColor& Base);
	static FLinearColor Pressed(const FLinearColor& Base);
	static FLinearColor Disabled(const FLinearColor& Base);

	/** Opaque lerp from A to B (Alpha=0 -> A, Alpha=1 -> B). Used to derive a solid tone from two
	 *  style tokens instead of relying on the widget's own runtime alpha compositing. */
	static FLinearColor Blend(const FLinearColor& A, const FLinearColor& B, float Alpha);

	/** The one rounded-box brush helper; replaces the per-widget MakeRounded copies. */
	static FSlateBrush MakeRoundedBrush(const FLinearColor& Color, float CornerRadius);

	/** Fully transparent brush that still carries corner settings (flat-button rest state). */
	static FSlateBrush MakeTransparentBrush(float CornerRadius);

	/** Rounded button style: normal = Base, other states derived by the rules above. */
	static FButtonStyle MakeRoundedButtonStyle(const FLinearColor& Base, float CornerRadius);

	/** Flat button style: transparent at rest, HoverColor on hover, dark press flash. */
	static FButtonStyle MakeFlatButtonStyle(const FLinearColor& HoverColor, float CornerRadius);

	/** Rounded editable-text style derived from the engine's NormalEditableTextBox. */
	static FEditableTextBoxStyle MakeRoundedInputStyle(const FLinearColor& Base, float CornerRadius, const FMargin& Padding);

private:
	static TSharedPtr<FSlateStyleSet> StyleSet;
};