// Copyright Mihira Visual Labs Pvt Ltd

#include "Widgets/STheatreOverlayCard.h"

#include "FTheatreAppStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"

#include "SlateOptMacros.h"

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void STheatreOverlayCard::Construct(const FArguments& InArgs)
{
	bContainInput = InArgs._bContainInput;

	SurfaceBrush = FTheatreAppStyle::MakeRoundedBrush(InArgs._SurfaceColor, InArgs._CornerRadius);

	// An unset override means "size to content"; 0 would collapse the card. Same contract as
	// STheatreIconButton's Width/Height.
	const bool bAutoWidth = InArgs._Width <= 0.f;
	const bool bAutoHeight = InArgs._Height <= 0.f;

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(bAutoWidth ? FOptionalSize() : FOptionalSize(InArgs._Width))
		.HeightOverride(bAutoHeight ? FOptionalSize() : FOptionalSize(InArgs._Height))
		[
			SNew(SBorder)
			.BorderImage(&SurfaceBrush)
			.Padding(InArgs._Padding)
			// Set on the border rather than on this widget so it is the innermost thing answering the
			// cursor query - the content's own widgets inherit it simply by not competing.
			.Cursor(EMouseCursor::Default)
			[
				InArgs._Content.Widget
			]
		]
	];
}

FReply STheatreOverlayCard::ContainReply() const
{
	return bContainInput ? FReply::Handled() : FReply::Unhandled();
}

FReply STheatreOverlayCard::OnMouseButtonDown(const FGeometry&, const FPointerEvent&)
{
	return ContainReply();
}

FReply STheatreOverlayCard::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
	return ContainReply();
}

FReply STheatreOverlayCard::OnMouseMove(const FGeometry&, const FPointerEvent&)
{
	return ContainReply();
}

FReply STheatreOverlayCard::OnMouseWheel(const FGeometry&, const FPointerEvent&)
{
	// Scrolling regions inside the content (an SScrollBox) handle the wheel before it reaches here,
	// so containing it does not break scrolling within the card.
	return ContainReply();
}

END_SLATE_FUNCTION_BUILD_OPTIMIZATION
