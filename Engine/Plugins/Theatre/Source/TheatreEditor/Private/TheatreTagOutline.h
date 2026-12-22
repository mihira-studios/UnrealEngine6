// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "UObject/WeakObjectPtr.h"

class UPrimitiveComponent;
class FTheatreTagOutlineViewExtension;

/**
 * Selection outline in the colour-tag colour (ADR 65, build-plan phase 4).
 *
 * Unreal's outline pass gives each selected primitive a 3-bit colour index: 0 = the selection colour,
 * 1 = its subdued variant, 2..7 = six spare colours that come from the view
 * (FSceneView::AdditionalSelectionOutlineColors, honoured when r.Viewport.EnableSelectionOutlineColors
 * is 1). On every selection or tag change this assigns the distinct tag colours of the selected slots
 * to those six spares and stamps every primitive under each selected slot with its index. Untagged
 * slots stay on index 0, whose colour this module sets to Theatre purple so it never mixes with the
 * warm palette. More than six distinct tag colours selected at once fall back to purple.
 *
 * The colours reach the renderer through a scene view extension that overwrites the view's values in
 * SetupView (after FEditorViewportClient::CalcSceneView fills them from Editor Preferences), so the
 * user's preferences are never touched. Game-thread only.
 */
class FTheatreTagOutline
{
public:
	static void Startup();
	static void Shutdown();

private:
	FTheatreTagOutline();
	~FTheatreTagOutline();

	void OnSelectionChanged(UObject* Object);
	void RequestRefresh();
	bool TickRefresh(float DeltaTime);
	void Refresh();
	void ResetApplied();
	void ApplyParentSelection();
	bool TickKeepAlive(float DeltaTime);

	TSharedPtr<FTheatreTagOutlineViewExtension, ESPMode::ThreadSafe> ViewExtension;
	/** Primitives currently stamped with a non-zero index, so a deselect can put them back. */
	struct FAppliedPrimitive
	{
		TWeakObjectPtr<UPrimitiveComponent> Primitive;
		uint8 ColourIndex = 0;
	};
	TArray<FAppliedPrimitive> Applied;
	/** r.Viewport.EnableSelectionOutlineColors has been switched on (Theatre.exe only, on the first refresh there). */
	bool bSpareColoursEnabled = false;

	FDelegateHandle SelectionChangedHandle;
	FDelegateHandle SelectObjectHandle;
	FDelegateHandle TagsChangedHandle;
	FDelegateHandle StoreBatchHandle;
	FTSTicker::FDelegateHandle PendingRefresh;
	FTSTicker::FDelegateHandle KeepAlive;

	static TUniquePtr<FTheatreTagOutline> Instance;
	friend struct TDefaultDelete<FTheatreTagOutline>;
};
