// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 14/01/2026

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Styling/SlateTypes.h"

class UTheatreShots;
class STimelineOutliner;
class SMenuAnchor;
enum class ETheatreRenderImageFormat : uint8;
struct FTheatreRenderRequest;
class IMenu;


/*
 *The timeline bar drawn on top of the track area that provides a reference for frame numbers in the timeline
 */
class THEATRETIMELINE_API STheatreTimeline : public SCompoundWidget
{
public:

	// NOTE: the Media Panel (playback controls) is NOT part of this widget. It used to be passed in as
	// a MediaControls named slot and drawn as an overlay above this widget's top edge, which meant
	// collapsing the Timeline drawer unmounted the controls along with it. It is now a sibling viewport
	// overlay owned by FTheatreEditorModule (see MountMediaPanelOverlay), anchored one chrome gap above
	// whichever bottom-edge occupant is showing. The band it needs above this panel is derived from
	// STheatreMediaPanel::PanelHeight, so there is no size contract to keep in sync here.

	SLATE_BEGIN_ARGS(STheatreTimeline)
	{}
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
	virtual ~STheatreTimeline() override;

	/** Mounts the scene-draft notice over the viewport once the viewport service exists (Theatre.exe only). */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	/** Leaves the current shot for scene view. False (nothing changed) when the timeline refuses to leave the
	 *  shot - UTheatreTimeline::CanLeaveCurrentShot, e.g. during a GenAnim bake. */
	bool ExitToSceneView();
	
protected:
	
	FText GetTimeText() const;
	TOptional<int> GetPlaybackStartFrameNumber() const;
	TOptional<int> GetPlaybackEndFrameNumber() const;
	
	FReply FilterCameras();
	FReply FilterActors();
	
	FReply OnSceneButtonClicked();
	FReply OnRewindButtonClicked();
	FReply OnStopButtonClicked();
	FReply OnPlayButtonClicked();
	FReply OnSaveButtonClicked();
	FReply OnRefreshButtonClicked();

	/**
	 * The header's right-hand button, repurposed from Save to Render (lead, 2026-10-01). Opens the render menu
	 * (STheatreRenderMenu, 2026-12-04: format, passes, folder, Render). From the scene view Render renders every shot
	 * of the scene; inside a shot it renders just that shot, after re-flattening its clip
	 * (UTheatreTimeline::RefreshCurrentShotClip) so the render sees the shot as it is now. Save stays on the
	 * viewport toolbar and autosave.
	 */
	FReply OnRenderButtonClicked();
	/** Pushes the render menu at RenderMenuPosition (also used to re-open it after the folder dialog). */
	void OpenRenderMenu();
	/** The menu's Browse...: a folder dialog, then the menu again. */
	void BrowseRenderFolder();
	/** Renders with the menu's settings: every shot from the scene view, the open shot from inside one. */
	void StartRender();
	/** The menu's choices, loaded from / saved to the per-project editor ini. */
	TSharedPtr<FTheatreRenderRequest> GetRenderSettings();
	void SaveRenderSettings() const;
	TSharedPtr<FTheatreRenderRequest> RenderSettings;
	TWeakPtr<IMenu> RenderMenu;
	FVector2D RenderMenuPosition = FVector2D::ZeroVector;
	/** True when a render can start now; otherwise false with the reason the tooltip shows. */
	bool CanRenderNow(FText& OutReason) const;
	FText GetRenderButtonToolTip() const;

	/** Solve Mocap (TTR-670), just before Render: opens the mocap flow for the current shot via ITheatreMocapLauncher. */
	FReply OnSolveMocapButtonClicked();
	/** True when a mocap solve can start now (shot view, launcher registered, none running); else false with the reason. */
	bool CanSolveMocapNow(FText& OutReason) const;
	FText GetSolveMocapButtonToolTip() const;

	/**
	 * Import Previz (scene view, doc 120): lists the DCC previz exports in {Root Path}/{project}/interim_packs (this
	 * scene's first, newest first; other scenes' in a submenu; Browse... for a folder elsewhere), asks, then runs
	 * TheatrePrevizImport. A scene with no shots is BUILT from the export; a scene with shots gets its animation as new
	 * takes (cameras and shots are Theatre's after the first import).
	 */
	FReply OnImportPrevizClicked();
	/** The menu card, styled like the main toolbar's settings menu (rounded toast card, flat pill rows, icon gutter). */
	TSharedRef<SWidget> MakePrevizMenuContent();
	/** One row: icon gutter, label, muted detail on the right. A disabled row is muted and does nothing. */
	TSharedRef<SWidget> MakePrevizMenuRow(FName Icon, const FText& Label, const FText& Detail, const FText& ToolTip, bool bEnabled,
		TFunction<void()> OnClicked, bool bDestructive = false);
	TSharedPtr<SMenuAnchor> PrevizMenuAnchor;
	/** SButton keeps its style by pointer: one member for every row. */
	FButtonStyle PrevizMenuRowStyle;
	bool CanImportPrevizNow(FText& OutReason) const;
	FText GetImportPrevizToolTip() const;
	/** Confirm, then import PackDir with the kind the scene calls for. */
	void ImportPrevizPack(FString PackDir);
	void BrowsePrevizPack();
	/** Scene-view header group: "N unapplied edits", Discard and Apply; collapsed while there is no scene draft. */
	TSharedRef<SWidget> MakeSceneDraftControls();
	FReply OnApplySceneDraftClicked();
	FReply OnDiscardSceneDraftClicked();

	/**
	 * Collapses the chip-dock drawer panel this widget is registered as, via the
	 * ITheatreViewportService bus. Bound to the header's "Hide" button in BOTH the scene-view and
	 * shot-view layouts, and it is the only pointer-driven way back to the collapsed state while the
	 * panel is open (its drawer tab is hidden then - see FTheatreDockPanelDesc::bHideChipWhenOpen).
	 * The panel Id is hardcoded rather than referencing FTheatreEditorModule's descriptor to avoid a
	 * TheatreTimeline -> TheatreEditor module dependency (TheatreEditor already depends on
	 * TheatreTimeline, so the reverse would be circular).
	 */
	FReply OnHideClicked();

	TSharedRef<SWidget> MakePlaybackControlsWidget();

	/** Icon for the header's own Play/Pause button (leftmost, next to the "Timeline" label) --
	 *  shown only while the Camera Console is open, since the standalone Media Panel overlay is
	 *  hidden for that duration (FTheatreEditorModule's own console-open panel coordination) and
	 *  would otherwise leave no way to control playback from here. Shares
	 *  TheatreTimelineTransportHelpers (Theatre module) with STheatreMediaPanel rather than
	 *  re-deriving the icon choice a third time. */
	const FSlateBrush* GetHeaderPlayPauseIcon() const;

	/** The active take's name for whichever camera the Camera Console is currently bound to (e.g.
	 *  "Take01"), or a placeholder if none is active -- shown as a third breadcrumb segment after
	 *  "Shots / sh001", clickable to open MakeTakesSheetContent. Empty features (no console open,
	 *  no active take) are handled by GetActiveTakeLabel/the segment's own Visibility, not by the
	 *  breadcrumb hiding partially. */
	FText GetActiveTakeLabel() const;
	FReply OnTakeBreadcrumbClicked();
	/** Popup content for TakeBreadcrumbAnchor -- reuses STimelineOutliner::CreateTakeRowWidgets
	 *  directly (select/activate + delete per take already built into SOutlinerTakeRow) rather than
	 *  re-deriving the take list here. */
	TSharedRef<SWidget> MakeTakesSheetContent();

	FSlateColor GetActorFilterBackgroundColour() const;
	FSlateColor GetCameraFilterBackgroundColour() const;
	
	void BuildWidget();
	
	void OpenShot(UTheatreShots* Shot);
	
	void PrimSelectionChanged(const FString& NewPrimSelection);
	
protected:
	
	bool bIsInShotMode = false;
	TSharedPtr<STimelineOutliner> Outliner;
	FString CurrentPrim;

	/** Owned by the header's Take breadcrumb (MakeTakesSheetContent/OnTakeBreadcrumbClicked). */
	TSharedPtr<SMenuAnchor> TakeBreadcrumbAnchor;

	/** Over the viewport for this panel's lifetime; shows itself only while a scene frame can't be shown. */
	TSharedPtr<SWidget> SceneDraftNotice;

};
