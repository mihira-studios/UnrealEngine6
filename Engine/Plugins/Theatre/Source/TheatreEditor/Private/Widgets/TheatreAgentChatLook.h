// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Layout/Margin.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
#include "Fonts/SlateFontInfo.h"

class SWidget;

/**
 * The agent chat's LOOK, shared by the viewport chat pill (STheatreViewportAgentChat) and the choreoGRAPH tray's chat
 * line (STheatreBlockingChatLine), so the two are one design rather than a design and an imitation of it.
 *
 * Extracted from STheatreViewportAgentChat.cpp unchanged: every value and recipe below is the one that file used
 * inline, and it now reads them from here. Changing anything in this file changes the viewport pill too - that is
 * the point.
 *
 * Look only. Behaviour (send, history, animation) stays in each widget.
 */
namespace TheatreAgentChatLook
{
	// -- Token readers over FTheatreAppStyle -------------------------------------------------------------------------

	FLinearColor   Col(const FName& Token);
	FSlateFontInfo Font(const FName& Token);

	/** The floating-overlay card tone, shared with the toast and Media Panel. */
	FLinearColor Surface();
	FLinearColor Accent();

	/** Text tones, named by role rather than by token so the call sites read as intent. */
	FSlateColor TextPrimary();
	FSlateColor TextSecondary();
	FSlateColor TextMuted();

	// -- The pill (the chat line) ------------------------------------------------------------------------------------

	/** Pill metrics. The finished height is derived, so the stadium radius can never drift from it. */
	inline constexpr float PillContentHeight = 40.f;
	inline constexpr float PillPaddingH      = 8.f;
	inline constexpr float PillPaddingV      = 6.f;
	inline constexpr float PillHeight        = PillContentHeight + PillPaddingV * 2.f;

	/** Leading chat-icon badge: a circular plate (radius = half its box) with the icon centred in it. */
	inline constexpr float IconBadgeSize   = 36.f;
	inline constexpr float IconBadgeRadius = IconBadgeSize * 0.5f;
	inline constexpr float IconBadgeGlyph  = 18.f;

	/** The badge's slot padding once the pill is open: 2 before it (off the card's own padding), 4 between it and the input. */
	inline const FMargin   BadgeSettledPadding(2.f, 0.f, 4.f, 0.f);

	/** The input well inside the pill: its slot gap, inner padding and the minimum width it refuses to shrink below. */
	inline const FMargin    InputSlotPadding(8.f, 0.f, 8.f, 0.f);
	inline const FMargin    InputPadding(12.f, 6.f);
	inline constexpr float  InputMinWidth = 280.f;

	/** The pill's action button (Send). */
	inline constexpr float ActionButtonMinWidth = 88.f;

	/** Input field background - the recessed tone, one step darker than the pill it sits in. */
	FSlateBrush MakeInputBrush();

	/** The pill's action button: ButtonDefault, radius 20, 18 x 8 padding. */
	FButtonStyle MakeActionButtonStyle();

	/**
	 * The badge plate's fill: the accent mixed down into the surface, so the badge reads as tinted glass on the pill
	 * rather than a saturated dot. Blend (not a runtime alpha) keeps it opaque.
	 */
	FLinearColor IconBadgeFill();

	// -- The transcript (message list) -------------------------------------------------------------------------------

	/**
	 * Transcript bubble metrics. The text wraps at a fixed width rather than a fraction of the panel: a hard wrap point
	 * is what keeps a right-aligned user bubble from jittering as its content changes.
	 */
	inline constexpr float BubbleIconSize     = 22.f;
	inline constexpr float BubbleIconRadius   = BubbleIconSize * 0.5f;
	inline constexpr float BubbleIconGlyph    = 13.f;
	inline constexpr float BubbleIconGap      = 8.f;
	inline constexpr float BubbleMaxTextWidth = 420.f;
	inline const FMargin   BubblePadding(10.f, 8.f);

	/** Vertical gap around each transcript row. */
	inline const FMargin   TranscriptRowPadding(0.f, 3.f);

	/** Bubble fill - one step lighter than the panel behind it, so a run of messages reads as separate cards. */
	FSlateBrush MakeBubbleBrush();

	/** Icon plates: the agent's carries the accent, the user's stays neutral, so the accent always means "the agent". */
	FSlateBrush MakeAgentIconPlateBrush();
	FSlateBrush MakeUserIconPlateBrush();

	/** A bubble's message text: body font, primary tone, wrapped at BubbleMaxTextWidth. */
	TSharedRef<SWidget> MakeBubbleText(const FString& Text);

	/**
	 * One User / Agent transcript row: the bubble (icon plate + Content) placed right for the user, left for the
	 * agent. The brushes are the caller's members - Slate holds brushes by raw pointer.
	 */
	TSharedRef<SWidget> MakeBubbleRow(bool bIsUser, const FSlateBrush* BubbleBrush, const FSlateBrush* PlateBrush,
		const TSharedRef<SWidget>& Content);

	/** A System row (tool call, delegation, error): a muted italic line indented to the bubbles' text column. */
	TSharedRef<SWidget> MakeActivityLine(const FString& Text);
}
