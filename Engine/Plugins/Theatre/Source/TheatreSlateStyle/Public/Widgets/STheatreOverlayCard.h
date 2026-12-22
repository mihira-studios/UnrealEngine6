// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "FTheatreAppStyle.h"

/**
 * The frame for chrome that FLOATS OVER THE 3D VIEW — the agent chat pill, the media panel, the
 * viewport toolbar.
 *
 * Such chrome is mounted INSIDE the viewport widget, so it is a child of the 3D view rather than a
 * sibling of it (unlike a docked panel, which the launcher slots beside the view). That single fact
 * produces three requirements every floating card shares, and which each one previously restated:
 *
 *  1. The floating-card surface tone + corner radius, so all viewport chrome reads as one system.
 *  2. The ordinary arrow cursor. Slate resolves the cursor leaf-first and only stops at a widget that
 *     actually sets one; buttons do not, so without this the walk continues outward to the viewport
 *     and its gizmo move/plus cursor leaks over the card.
 *  3. Mouse containment. An event a child does not handle keeps bubbling UP the widget path, which
 *     for floating chrome runs through the viewport - so a wheel turn over the card zooms the camera
 *     and a click on the card's padding falls through to the scene. Buttons handle their own clicks,
 *     so what leaks is the gaps between them.
 *
 * Being the frame only, it takes primitives and a content slot; it knows nothing about what it holds.
 */
class THEATRESLATESTYLE_API STheatreOverlayCard : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreOverlayCard)
		: _Width(0.f)
		, _Height(0.f)
		, _SurfaceColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.ToastBackground"))
		, _CornerRadius(FTheatreAppStyle::ToastBackgroundRadius)
		, _Padding(FMargin(10.f, 6.f))
		, _bContainInput(true)
		{
		}
		/** Fixed width in Slate units; <= 0 sizes to content. */
		SLATE_ARGUMENT(float, Width)
		/** Fixed height in Slate units; <= 0 sizes to content. */
		SLATE_ARGUMENT(float, Height)
		SLATE_ARGUMENT(FLinearColor, SurfaceColor)
		/**
		 * Corner radius. Defaults to the shared floating-card radius. Pass half the Height for a
		 * stadium (fully rounded ends) - the chat pill does; the media panel deliberately does not,
		 * its reference calls for a rounded rectangle.
		 */
		SLATE_ARGUMENT(float, CornerRadius)
		/** Space between the card edge and its content. */
		SLATE_ARGUMENT(FMargin, Padding)
		/**
		 * Whether to swallow mouse events so they cannot reach the viewport camera (see the class
		 * comment). Leave true for anything mounted over the 3D view. Set false only when the card is
		 * NOT over the viewport, or when an ancestor already contains input for it.
		 */
		SLATE_ARGUMENT(bool, bContainInput)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	//~ Mouse containment - see requirement 3 in the class comment.
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	/** Reply used by all four handlers: Handled swallows the event, Unhandled lets it bubble. */
	FReply ContainReply() const;

	FSlateBrush SurfaceBrush;
	bool bContainInput = true;
};
