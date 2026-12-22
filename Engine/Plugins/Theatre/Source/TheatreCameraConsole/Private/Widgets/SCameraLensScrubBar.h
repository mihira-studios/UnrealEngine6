// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Floating lens scrub bar (Viewfinder redesign): the design's "measuring tape" popup that opens
// when a Lens-pill chip (Focal/Stop/Focus) is clicked. Matches the design's own placement exactly
// -- mounted by SCameraConsoleViewfinder in the SAME bottom-centre overlay slot as
// SCameraConsoleSheetHost (opening one closes the other), NOT a small popup anchored under the
// chip. Two reasons that placement matters, not just visual fidelity:
//  - It keeps the whole drag interaction inside this SAME top-level window as the piloted 3D
//    viewport. An earlier SMenuAnchor-per-chip version spawned a SEPARATE OS popup window per
//    chip, which starved the viewport of repaint/tick priority while the popup held mouse capture
//    -- the live camera value WAS being written every frame during the drag, but the viewport
//    simply didn't repaint to show it until the popup closed and focus returned. Being a plain
//    child overlay (like the sheet host) avoids that entirely.
//  - It's one shared bar for all three fields (only ActiveField changes what it reads/writes),
//    rather than three separate popups, matching the design's own single `scrub` state.
//
// Whole bar is the drag surface (not just a small value box), same as the design's
// `onPointerDown` on the bar's own outer div -- SCameraLensScrubBar overrides
// OnMouseButtonDown/Up/Move directly rather than reusing SCameraScrubStrip's row-scoped drag.
//
// Get/set/range for whichever field is open all go through CameraConsoleCameraAccess.h's shared
// Lens helpers -- the same ones SCameraLensPill's chip text reads, so the two can never disagree
// about what a value currently is.

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "CameraConsoleState.h"
#include "Widgets/EConsoleLensField.h"
#include "Types/SlateStructs.h"

class SCameraLensScrubBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCameraLensScrubBar) : _DragPxPerFullRange(0.f) {}
		/** The bar's own desired width -- bound by SCameraConsoleViewfinder to the right pill's own
		 *  on-screen width (the Lens-pill fields this bar edits only ever open from the right pill).
		 *  Applied via WidthOverride on this widget's OWN top-level SBox (see Construct), the same fix
		 *  SCameraConsoleSheetHost needed -- a WidthOverride on the SBox that WRAPS this widget in
		 *  SCameraConsoleViewfinder is inert (see that box's own construction comment), and this
		 *  widget used to hardcode a fixed 400.f here regardless, which is the second, more direct
		 *  reason it never matched the pill. */
		SLATE_ATTRIBUTE(FOptionalSize, DesiredWidth)
		/** Drag distance (px) that sweeps the field's whole range; 0 = the console's default (640).
		 *  The VCam phone HUD's copy uses a longer one -- less sensitive under a finger. */
		SLATE_ARGUMENT(float, DragPxPerFullRange)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FCameraConsoleState> InState);

	/** Re-binds to a different (or the same, freshly reselected) camera's state; also closes the
	 *  bar, matching SCameraConsoleSheetHost::SetState's "don't carry a stale open sheet/field
	 *  across a camera switch" behavior. */
	void SetState(TSharedRef<FCameraConsoleState> InState);

	/** Opens Field, or closes the bar if Field is already the one showing -- same toggle semantics
	 *  as SCameraConsoleSheetHost::ToggleSheet. Called from SCameraConsoleViewfinder in response to
	 *  SCameraLensPill's OnOpenScrubRequested. */
	void ToggleField(EConsoleLensField Field);
	void CloseField();
	/** Shows Field (None closes) -- no toggle; used to mirror the phone HUD's bar and the console's. */
	void OpenField(EConsoleLensField Field)
	{
		if (Field == EConsoleLensField::None)
			CloseField();
		else if (Field != ActiveField)
			ToggleField(Field);
	}
	EConsoleLensField GetActiveField() const { return ActiveField; }

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

private:
	FText GetFieldLabel() const;
	FText GetValueText() const;
	float GetValue() const;
	void SetValue(float NewValue);
	void GetRange(float& OutMin, float& OutMax) const;
	float GetStepSize() const;
	float GetStepperMultiplier() const;

	void CommitValue(float NewValue);
	FReply OnDecrementClicked();
	FReply OnIncrementClicked();
	FReply OnRevertClicked();
	FReply OnCloseClicked();

	EVisibility GetBarVisibility() const;

	TSharedPtr<FCameraConsoleState> State;
	TAttribute<FOptionalSize> DesiredWidth;
	EConsoleLensField ActiveField = EConsoleLensField::None;

	/** Raw, unclamped drag accumulation feeding SCameraScrubRuler's tick phase -- see that class'
	 *  own header comment for why this is tracked separately from the actual committed value. */
	float RulerScrollOffsetPx = 0.f;
	/** The field's value the moment ActiveField was last opened; what the revert button restores. */
	TOptional<float> OpenSnapshot;

	bool bDragging = false;
	float DragPxPerFullRange = 640.f;
	/** Drag state: last pointer position, and the unrounded value being dragged (see OnMouseMove). */
	FVector2D LastDragScreenPos = FVector2D::ZeroVector;
	float DragValue = 0.f;
};
