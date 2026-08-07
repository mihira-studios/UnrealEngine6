// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// SLeafWidget-derived custom painter for the four independent viewport guides (Doc 17 §2): thirds,
// golden-ratio (mutually exclusive with thirds), safe-areas, aspect-mattes. Pure painter -- holds
// no state of its own beyond what it's told to draw; reads nothing from USD or the VM store
// ("outliner panels never touch USD directly," extended to its logical conclusion here).

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

enum class ECameraGuideGridMode : uint8
{
	None,
	Thirds,
	Golden
};

class SCameraGuideLayer : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraGuideLayer)
		: _GridMode(ECameraGuideGridMode::None)
		, _bSafeAreas(false)
		, _bAspectMattes(false)
		, _AspectMatteRatio(1.78f)
		{
		}
		SLATE_ATTRIBUTE(ECameraGuideGridMode, GridMode)
		SLATE_ATTRIBUTE(bool, bSafeAreas)
		SLATE_ATTRIBUTE(bool, bAspectMattes)
		/** Width/height of the previewed sensor mode's aspect ratio. Ignored (mattes not drawn)
		 *  when bAspectMattes is false or the previewed mode's aspectRatio is null (Doc 18 §1.3 --
		 *  the console greys out the toggle in that case, per Doc 16 §3's disclosed gap-handling). */
		SLATE_ATTRIBUTE(float, AspectMatteRatio)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

	TAttribute<ECameraGuideGridMode> GridMode;
	TAttribute<bool> bSafeAreas;
	TAttribute<bool> bAspectMattes;
	TAttribute<float> AspectMatteRatio;
};
