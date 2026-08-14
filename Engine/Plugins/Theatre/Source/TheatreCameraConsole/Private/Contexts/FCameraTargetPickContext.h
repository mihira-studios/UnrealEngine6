// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Viewport-driven target-selection overlay context (Doc 15 §3). Entered from the console panel's
// "Pick Target..." button only (no gamepad chord) and always pops back to
// FCameraLiveOperationContext on confirm or cancel. Three sub-modes, selected by the panel's
// segmented control: Track Prim / Median of Characters / Fixed Point.
//
// All three write ONLY actor-local FCameraLookatTrackingSettings/FCameraTrackingFocusSettings
// state (Doc 15 §1) -- never a USD write, never through Store->Request*. Median-of-Characters is
// the one sub-mode that reads from USD (a query, get_bounds_centroid, via
// UTheatreStatics::TheatreExecutePythonCmd directly -- not a Store->Request* mutation, so this does
// not fall under the Doc 16 §1 static-pose-commit correction).

#include "CoreMinimal.h"
#include "TheatreCameraContextStack.h"

enum class ETargetPickMode : uint8
{
	TrackPrim,
	MedianOfCharacters,
	FixedPoint
};

class FCameraTargetPickContext : public ITheatreCameraInputContext
{
public:
	FCameraTargetPickContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState, ETargetPickMode InMode);

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("FCameraTargetPickContext"); }
	
	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;

	ETargetPickMode GetMode() const { return Mode; }

	/** (a) Track Prim: confirm the actor currently selected in the viewport (existing selection
	 *  bus, GEditor->GetSelectedActors()) as the tracked actor. Gamepad: FaceButton_Bottom (A). */
	void ConfirmTrackPrim();

	/** (b) Median of Characters: one dispatch call (querylib.get_bounds_centroid, skel-aware) over
	 *  the given multi-selected prim paths; the returned centroid (UE cm) becomes a fixed world
	 *  tracking point (ActorToTrack=null, RelativeOffset=centroid). Panel-invoked only (no gamepad
	 *  chord -- "Compute & Set Fixed Point" button). */
	void ConfirmMedianOfCharacters(const TArray<FString>& SelectedPrimPaths);

	/** (c) Fixed Point, entry path 1: raycast from the camera's current position/forward
	 *  (querylib.do_raycast) and use the hit point as a fixed world tracking point. */
	void ConfirmFixedPointFromRaycast();

	/** (c) Fixed Point, entry path 2: capture an already-resolved world point directly (e.g. a
	 *  viewport cursor/raycast hit the panel itself resolved) -- no dispatch call, no USD write. */
	void ConfirmFixedPointFromWorldPoint(const FVector& WorldPoint);

	/** Cancel (viewport bus, gamepad FaceButton_Right / panel Cancel button) -- pops with no
	 *  change to LookatTrackingSettings. */
	void Cancel();

private:
	/** Shared tail of every confirm path (Doc 15 §1): writes LookatTrackingSettings (+ optional
	 *  focus-tracking mirror), updates State's HUD-visible mirror, then pops this context. */
	void ApplyTrackingAndClose(AActor* ActorToTrack, const FVector& FixedWorldPoint, const FString& Description);

	void Close();

	ETargetPickMode Mode;
};
