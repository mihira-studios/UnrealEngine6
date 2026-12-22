// Copyright Mihira Visual Labs Pvt Ltd.
// Created by: Srinath Sourirajan
// Created on: 28/10/2025

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Styling/SlateTypes.h"
#include "FTheatreAppStyle.h"

class UTexture2D;

/**
 * One label/value line in a card's hover tooltip. Text only - callers format their own domain data
 * before handing it over, so the style module never learns a consumer's data model.
 */
struct FTheatreAssetItemDetail
{
	FText Label;
	FText Value;
};

/**
 * Grid tile template: a rounded card holding a thumbnail plate above a two-line label block
 * (name + muted subline), growing an accent ring when IsSelected is true.
 *
 * Takes primitives, not a domain struct - callers unpack their own data type at the construction
 * site. Any "grid of thumbnails" panel can reuse it, and the style module stays free of consumer
 * data models.
 */
class THEATRESLATESTYLE_API STheatreAssetItem : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreAssetItem)
		: _IconTexture(nullptr)
		, _Label(FText::GetEmpty())
		, _Subline(FText::GetEmpty())
		, _IconSize(48.f)
		, _CornerRadius(8.f)
		, _IsSelected(false)
		{
		}
		SLATE_ARGUMENT(UTexture2D*, IconTexture)
		SLATE_ARGUMENT(FText, Label)
		/** Second, muted line under the name. Empty renders nothing and reclaims the space. */
		SLATE_ARGUMENT(FText, Subline)
		/**
		 * Rows for the hover tooltip. The tooltip's heading is Label, shown in full - which is also
		 * how a name too long for the card gets read. Leave this empty and no tooltip is built at all.
		 */
		SLATE_ARGUMENT(TArray<FTheatreAssetItemDetail>, DetailRows)
		SLATE_ARGUMENT(float, IconSize)
		SLATE_ARGUMENT(float, CornerRadius)
		/** Attribute so callers can bind this to live tile-view selection state. */
		SLATE_ATTRIBUTE(bool, IsSelected)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

	/**
	 * Swap the thumbnail after construction (a streamed thumbnail arriving). Null = the empty plate.
	 * The card does NOT own the texture - same as IconTexture - so the caller must keep it alive for as
	 * long as this card shows it.
	 */
	void SetIconTexture(UTexture2D* InTexture);

private:
	TAttribute<bool> IsSelectedAttr;

	/**
	 * Plain brush wrapping IconTexture via SetResourceObject - NOT FSlateDynamicImageBrush. Dynamic
	 * brushes register a named resource slot in the renderer; every tile here can share the same
	 * underlying texture, and per-instance dynamic brushes under the same name collide (one tile's
	 * destructor releases the slot out from under the others still showing it). A plain brush with
	 * ResourceObject set has no such shared registration state.
	 */
	FSlateBrush IconBrush;

	/** Outer ring brush, selected/unselected. Held as members so their address stays valid for SBorder. */
	FSlateBrush SelectedRingBrush;
	FSlateBrush UnselectedRingBrush;

	/** Card fill, inset within the ring. */
	FSlateBrush CardBrush;

	/** Thumbnail plate - the nested surface the icon sits on, one step lighter than the card. */
	FSlateBrush PlateBrush;
};
