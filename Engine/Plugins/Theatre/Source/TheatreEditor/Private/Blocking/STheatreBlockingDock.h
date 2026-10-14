// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Content of the `TheatreBlocking` bottom dock panel (doc 66 §9A.2 option A): the tray stacked directly above the
 * promoted timeline bar (SCameraConsoleTimelineBar, §9A.4). One widget so the dock hosts a single self-sizing panel and
 * the tray's collapse / the bar's Hide both just shrink it.
 *
 * The bar is constructed with the Camera Console's own defaults (no AddTakeClass, no PrePostRoll) except: Record, routed to
 * FTheatreBlockingMode::OnRecordRequested (Record = Bake in Blocking, Q13), so that Record can never start a camera take from
 * this mode; and, from doc 92 (FTheatreBlockingBakeController, owned here): one row per cast member (P1), Play that simulates every
 * dirty cast take before playing (P2 / P3), Record that writes every dirty cast take (P4; the controller binds OnRecordRequested),
 * the batch's status / progress in the header, and the transport lock while a bake / simulation / batch runs.
 */
class STheatreBlockingDock : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingDock) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
