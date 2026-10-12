// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Content of the `TheatreBlocking` bottom dock panel (doc 66 §9A.2 option A): the tray stacked directly above the
 * promoted timeline bar (SCameraConsoleTimelineBar, §9A.4). One widget so the dock hosts a single self-sizing panel and
 * the tray's collapse / the bar's Hide both just shrink it.
 *
 * The bar is constructed with the Camera Console's own defaults (no Rows, no AddTakeClass, no PrePostRoll, no transport
 * lock override): C5 supplies the cast rows, the Route add-take class and the bake lock. The ONE override is Record,
 * routed to FTheatreBlockingMode::OnRecordRequested (Record = Bake in Blocking, Q13), so that Record can never start a
 * camera take from this mode.
 */
class STheatreBlockingDock : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingDock) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
