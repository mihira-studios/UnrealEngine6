// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

/**
 * Playback transport strip — rewind, play/pause, stop, a live timestamp, and the target FPS.
 * Wires directly to UTheatreTimeline.
 *
 * Moved here from TheatreEditor (was TheatreEditor/Private/Widgets/STheatreMediaPanel) so
 * STheatreTimeline can embed it directly in its own header, matching
 * "Theatre - Camera Console.dc.html"'s bottom-bar transport cluster (rewind/play/record + timecode
 * + fps grouped together at the head of the timeline) instead of floating as a separate viewport
 * overlay. FTheatreEditorModule::MountMediaPanelOverlay's standalone copy is TEMPORARILY still
 * mounted but hidden (not removed) pending testing of this embedded one -- see that function's own
 * comment. Only engine + TheatreSlateStyle dependencies (already satisfied by both TheatreTimeline
 * and TheatreEditor), so the move needed no new Build.cs dependency.
 */
class THEATRETIMELINE_API STheatreMediaPanel : public SCompoundWidget
{
public:
	/**
	 * Rendered height of this panel, in Slate units - 40px play button + the 6px vertical border
	 * padding either side. DECLARED and self-enforced (Construct applies it as a HeightOverride) so
	 * the chrome that positions this panel can do exact arithmetic against it instead of guessing:
	 * FTheatreEditorModule uses it both to offset the Media Panel overlay off the Timeline drawer and
	 * to compute the Timeline descriptor's ExtraOverflow, which is what keeps the Outliner column
	 * clear of this band. If the panel's contents grow taller than this, raise it here - one place.
	 */
	static constexpr float PanelHeight = 52.f;

	SLATE_BEGIN_ARGS(STheatreMediaPanel)
		: _Width(0.f)
		{
		}
		/** Fixed panel width in Slate units; 0 = size to content. */
		SLATE_ARGUMENT(float, Width)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// TEMPORARY diagnostics (click-through investigation): prove whether hover/mouse events reach
	// this widget at all, and where Slate thinks it is on screen. Remove once resolved.
	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	double LastDiagLogTime = 0.0;

	FReply OnPlayPauseClicked();
	FReply OnRewindClicked();
	FReply OnStopClicked();

	/** UI-only for now: no recording backend is wired to this strip yet (distinct from the Camera
	 *  Console's own per-camera Arm Take / UTheatreCameraTake recording, which this deliberately
	 *  does not reach into -- unclear which camera a Timeline-level record button should target).
	 *  Tracks bRecordArmed purely so the button has a visible pressed state; wire the real
	 *  behaviour once decided. Matches STheatreIconToggleButton::FOnTheatreToggled's void(bool)
	 *  signature, not STheatreIconButton's FReply()-returning OnClicked used by the other buttons. */
	void OnRecordClicked(bool bToggled);

	const FSlateBrush* GetPlayPauseIcon() const;
	FText GetTimestampText() const;
	FText GetFPSText() const;

	FButtonStyle PlayPauseButtonStyle;
	FButtonStyle RecordButtonStyle;
	bool bRecordArmed = false;
};
