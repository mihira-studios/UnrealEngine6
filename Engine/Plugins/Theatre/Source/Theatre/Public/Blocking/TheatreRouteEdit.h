// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// Manual Route editor, C++ service half (Blocking mode actor tab; doc 66 section 9A.3 / 9A.4, build plan C5 / C6 / D2).
//
// The lead's ruling (2026-10-12): "i do need a manual way of adding and tweaking these beats and stacks". Manual edits
// APPLY IMMEDIATELY - written straight to the take's route file, no proposal, no Accept - with normal Ctrl+Z / Ctrl+Y.
//
// This service is the PROJECTION + write path the Slate actor tab (TheatreEditor: STheatreBlockingActorTab) reads:
//   - the selected character's Route take as data (querylib.get_route_take, or the view an edit returns), merged with the
//     BA1 solve prediction (querylib.preview_route_take_solve: arrive times, per-beat status / offset / length);
//   - REAL-mark handles in the viewport (ATheatreGhostActor copies of the character, draggable) and the predicted path
//     line (ULineBatchComponent), exactly BA3b's technique (TheatreBlockingProposal.cpp);
//   - every edit: ONE call to animlib.apply_manual_route_edit (a thin wrapper that runs the existing animlib atomic with
//     save=True and returns the before/after BLOCK snapshots of the files it changed), ONE FCommandChange, restored through
//     animlib.restore_blocking_layers - the BA3 mechanism (Accept -> Ctrl+Z -> Ctrl+Y), verbatim.
//   - traversal marks (doc 89 lead ruling 2026-10-13): CheckTraversal / ComputeTraversalPin run TheatreRouteCrossing for the
//     tray's "Pass by" / "Arrive by" control against the obstacle's live bounds and the stage ground.
//     RE-PIN: a pin depends only on the obstacle mark O and the mark BEFORE it, P. A handle drag of a mark (or deleting one)
//     therefore re-pins at most two events - the moved mark's own and the next mark's - and sends the move + the re-pins as ONE
//     apply_manual_route_edit `steps` batch: one write, all-or-nothing, ONE undo step (one Ctrl+Z restores mark and pin).
//
// Every Python call made from this file goes through TheatreGenAnim::Edit::RunOutsideTransaction (doc 55 F-1/F-2).
// USD stays the source of truth: nothing here is held that the route file does not hold.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"

#include "TheatreRouteEdit.generated.h"

class ATheatreGhostActor;
class AActor;
class AUsdStageActor;
class FJsonObject;
class FJsonValue;
class UTheatreShots;
class ULineBatchComponent;

/** One beat of a mark. Authored fields come from get_route_take / an edit's returned view; the preview fields are merged in
 *  from querylib.preview_route_take_solve and are ABSENT until it has run (and after an edit, until it re-runs). UE conventions. */
struct THEATRE_API FTheatreRouteBeatView
{
	FString Name;
	FString Kind;
	TOptional<double> DurationSeconds;
	bool bElastic = false;
	bool bUntilShotEnd = false;
	TOptional<double> TurnDegrees;
	TOptional<FVector> FaceDirection;
	FString Target;
	FString PlaceRef;
	TOptional<int32> PlaceSlot;
	FString MomentRef;
	FString Provider;
	FString Variant;
	/** Non-empty = the planner will not bake this kind yet (lookAt until spike S4). */
	FString DisabledReason;

	// ---- preview (marks[].beats[] of the solve preview) ----
	/** modeled | partial | ignored. Empty = no preview has covered this beat. */
	FString Status;
	/** The preview's reason text for a partial / ignored beat, e.g. "duration unknown until baked". */
	FString StatusReason;
	/** Seconds from the mark's arrival to this beat's start, and its length. Set only when the preview reports them. */
	TOptional<double> OffsetSeconds;
	TOptional<double> PreviewDurationSeconds;
};

/** One leg event (vault / hurdle / mantle) on the leg INTO a mark (the route schema stores it on the destination mark). Authored
 *  fields only, from the take view's marks[].events[].
 *  Lead ruling 2026-10-13 (doc 89, AUTHORING CHANGE, storage option 1): a traversal is a MARK ON THE OBSTACLE - "Pass by: vault /
 *  hurdle" on a pass-through mark, "Arrive by: mantle" (a tall mantle is a climb) on a mark on top - stored as this event on the
 *  leg into that mark, ALWAYS pinned (cross_point = the mark's location, cross_direction = TheatreRouteCrossing's square-on
 *  direction). An unpinned event was written by the earlier "+ Event" menu; the tray shows it read-only ("re-pick to pin"). */
struct THEATRE_API FTheatreRouteEventView
{
	FString Name;
	FString Kind;
	FString ObstaclePath;
	FString Provider;
	FString Variant;
	/** cross_point + cross_direction are stored (UE world cm / UE horizontal direction). */
	bool bPinned = false;
	TOptional<FVector> CrossPoint;
	TOptional<FVector> CrossDirection;
};

/** What TheatreRouteCrossing says about a mark's traversal right now (the tray card's verdict; never stored). */
struct THEATRE_API FTheatreRouteTraversalCheck
{
	/** The crossing ran (an event with a known kind, an obstacle on the stage, a previous mark). False = Reason says why not. */
	bool bEvaluated = false;
	/** Rules 1-6 all passed with a playable clip. */
	bool bValid = false;
	/** TheatreRouteCrossing::Codes::*, or the tray's own CLIP / NOT_EVALUATED. Empty when valid. */
	FString Code;
	/** One plain sentence (the crossing's own). */
	FString Reason;
	/** What actually plays: vault | hurdle | mantle | climb; empty until the height is known. */
	FString ClassName;
	/** Set once rule 4 ran. */
	TOptional<double> HeightCm;
	/** The geometry rules (1-5) passed; Reason may still be a clip refusal. */
	bool bGeometryValid = false;
	/** Guideline breaches (lead 2026-10-13: obstacle sizes are "a guideline and not a rule") and other things worth knowing - plain
	 *  sentences from the crossing (FCrossingResult::Warnings) and the clip choice; shown in amber, never a refusal. */
	TArray<FString> Warnings;
};

/** One mark's slice of the solve preview's marks[].traversal (doc 89, lead rulings 2026-10-13 "DETECT AND SUGGEST" / "CLIMB IS AUTOMATIC").
 *  Absent (bPresent false) until the preview has run, and after a preview that failed. A suggestion is NOT carried across an edit (it
 *  would offer an already-accepted vault again); the rest is carried, marked stale, like the arrive times. */
struct THEATRE_API FTheatreRouteTraversalPreview
{
	bool bPresent = false;
	/** auto (the detector's climb / mantle, nothing stored) | stored (the leg event) | none. */
	FString Source;
	/** The event kind (vault | hurdle | mantle) and what plays (vault | hurdle | mantle | climb, empty until the height is known). */
	FString Kind;
	FString ClassName;
	FString ObstaclePath;
	/** Surface minus the nearest walkable point (the detector's, whenever it found both). */
	TOptional<double> RiseCm;
	/** The planner plays it. When false (and Source is not none) IgnoredReason says why, in one plain sentence. */
	bool bUsed = false;
	FString IgnoredCode;
	FString IgnoredReason;
	/** The detector would play a mantle / climb at this mark by itself: a stored event here is an override of it ("back to auto"). */
	bool bDetectedClimb = false;
	/** The detector's guideline notes (e.g. a climb over 275 cm). */
	TArray<FString> Warnings;
	/** A vault is available on the leg INTO this mark (the straight line is blocked by a vault-sized obstacle; the take walks around
	 *  until it is accepted). */
	bool bSuggested = false;
	FString SuggestionObstaclePath;
	/** What walking around costs over the straight line, cm (unset = not known). */
	TOptional<double> SuggestionDetourCm;

	// ---- doc 91: a jump / drop on the leg INTO this mark (marks[].traversal.jump; Kind "jump") ----
	/** The leg into this mark is a jump (planned or INVALID): the card of the mark BEFORE shows "Leave by: jump / drop". */
	bool bJump = false;
	/** "jump" | "drop" once planned; empty when the jump could not be planned (IgnoredCode / IgnoredReason say why). */
	FString JumpClass;
	TOptional<double> JumpGapCm;
	TOptional<double> JumpDropCm;
	TOptional<double> JumpApexCm;
	/** The feet every 1/24 s from the take-off, then the landing (the viewport draws it instead of the straight segment). */
	TArray<FVector> JumpArc;
	TOptional<FVector> JumpTakeOff;
	TOptional<FVector> JumpLanding;
	/** The jump's amber lines ("this gap needs a run ..."). */
	TArray<FString> JumpWarnings;
	/** The leg into this mark is a straight walk on a small top with no navmesh left. */
	bool bStraightOnTop = false;
};

/** One leg-event kind of the direction registry (querylib.list_direction_kinds "events"), for the tray's Pass by / Arrive by menu. */
struct THEATRE_API FTheatreRouteEventKind
{
	FString Kind;
	/** The registry allows authoring it. False = DisabledReason says why. */
	bool bAvailable = true;
	FString DisabledReason;
	/** The Route character bake can play it today. False = BakeNote says why; the event is still stored ("won't bake yet"). */
	bool bBakeable = false;
	FString BakeNote;
};

struct THEATRE_API FTheatreRouteMarkView
{
	FString Name;
	int32 Index = 0;
	/** START | PASS | STOP | GOAL | GOAL_PASS (derived by Python). */
	FString Kind;
	bool bHasLocation = false;
	FVector Location = FVector::ZeroVector;

	// Leg INTO this mark (none applies to START). Empty / unset = unauthored.
	FString Gait;
	TOptional<double> TravelSeconds;
	FString LegPath;
	FString EndBehavior;
	TOptional<double> HoldSeconds;
	FString PlaceRef;
	int32 NumEvents = 0;
	/** The leg INTO this mark's events, in order along the leg (NumEvents == Events.Num()). The tray authors at most ONE (the mark's
	 *  traversal); more than one can only come from the earlier "+ Event" menu or outside the tray. */
	TArray<FTheatreRouteEventView> Events;

	TArray<FTheatreRouteBeatView> Beats;

	// ---- preview ----
	TOptional<double> ArriveSeconds;
	TOptional<double> LeaveSeconds;
	TArray<FString> ArriveCaveats;
	/** Preview's leg into this mark: resolved gait and travel seconds, and where the number came from. */
	FString LegResolvedGait;
	TOptional<double> LegSeconds;
	FString LegSource;
	bool bLegInfeasible = false;
	/** The detector's verdict for the leg into this mark: an automatic climb / mantle, a stored override, a vault suggestion. */
	FTheatreRouteTraversalPreview Traversal;
};

struct THEATRE_API FTheatreRouteTakeView
{
	bool bValid = false;
	FString TakePath;
	FString DisplayName;
	FString PrimPath;
	FString Body;
	TArray<FTheatreRouteMarkView> Marks;
	/** The take breaks an ordering / posture rule (theatre_py `invalid_reason`; lead 2026-10-13 "validity, not edit blocks"): the
	 *  edit that made it was accepted, the take is state INVALID and will not bake until fixed. Empty = no rule broken. */
	FString InvalidReason;
	/** The take's serial counter (get_route_take "next_serial"): the next mark / beat / event is named from it (m%03d), so a batch can
	 *  refer to a mark it adds. 0 = not reported. */
	int32 NextSerial = 0;

	// ---- preview ----
	/** True while the merged prediction predates the last edit (it is re-run after the debounce). */
	bool bPreviewStale = false;
	bool bHasPreview = false;
	bool bPreviewOk = false;
	/** Why there is no prediction: a skipped body, < 2 marks, or the solve's failed_stage + message. */
	FString PreviewMessage;
	double PredictedTotalSeconds = 0.0;
	TArray<FVector> Polyline;

	const FTheatreRouteMarkView* FindMark(const FString& MarkName) const
	{
		return Marks.FindByPredicate([&MarkName](const FTheatreRouteMarkView& M) { return M.Name == MarkName; });
	}
};

/** One atomic of a multi-step manual edit (apply_manual_route_edit `steps`). */
struct THEATRE_API FTheatreRouteEditStep
{
	FString Cmd;
	TSharedPtr<FJsonObject> Kwargs;
};

/** One Route take of the observed prim, for the take selector. */
struct THEATRE_API FTheatreRouteTakeChoice
{
	FString TakePath;
	FString Label;
	FString State;
	bool bCharacter = false;
	/** State INVALID from a rule (readable, editable): Reason is the rule's plain sentence. */
	bool bReadableInvalid = false;
	FString Reason;
};

/**
 * Which Route take a prim's tray tab, bar row, Play and Record target (doc 92). Pure, so it is tested
 * (Theatre.Route.Buttons.ChoiceStableAcrossPreview).
 */
namespace TheatreRouteChoice
{
	/** One Route take of the prim, as the projection reads it. */
	struct FCandidate
	{
		FString TakePath;
		/** UTheatreRouteTake::IsActiveDerived - Python's is_active, read from the composed leaf. */
		bool bActive = false;
		bool bHard = false;
	};

	/** Remembered while it still exists; else the active readable take; else the first readable; else the first; else empty. */
	THEATRE_API FString Pick(const TArray<FCandidate>& Takes, const FString* Remembered);

	/**
	 * Pick, then PIN the answer in Pins[Prim] (nothing is pinned for an empty answer). Once pinned, only the pinned take vanishing or
	 * the user selecting another (the caller writing Pins) changes the choice. Why pin: a Play preview payloads the character from the
	 * session layer, so Python reads the RECORDED take as not active while the preview shows - without the pin the fallback would
	 * move to another take mid-session, and the rows, Play and Record would silently target a take the user never chose.
	 */
	THEATRE_API FString ResolvePinned(TMap<FString, FString>& Pins, const FString& Prim, const TArray<FCandidate>& Takes);

	/**
	 * Review fix 3 - THE CHOICE the tray, the bar's rows, Play and Record share, with NO side effect: a take PINNED for Prim (pinned
	 * when Play / Record starts) wins only while it still exists AND HasShownPreview(it) - a kept / shown preview, the one window in
	 * which Python reads the recorded take as not active; otherwise the tray's normal rule, Pick(Takes, UserPicks[Prim]) (the user's
	 * tray pick while it exists, else the active readable take, ...). So with no preview shown the choice follows an activation.
	 */
	THEATRE_API FString ResolveChoice(const TMap<FString, FString>& UserPicks, const TMap<FString, FString>& PreviewPins, const FString& Prim,
		const TArray<FCandidate>& Takes, TFunctionRef<bool(const FString& TakePath)> HasShownPreview);
}

/**
 * Owns the editor-side projection and the write path of the SELECTED character's Route take. Game thread only. Observing is
 * a stack keyed by prim: the actor tab of the Blocking tray begins observing its prim while it exists; handles and the path
 * line exist only while observed, and nothing is read from Python until a tab observes.
 */
UCLASS()
class THEATRE_API UTheatreRouteEditService : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UTheatreRouteEditService* Get();

	/** The view's STRUCTURE changed (take selected / edited / reloaded, selection, refusal, busy): rebuild the tab. */
	FSimpleMulticastDelegate OnViewChanged;
	/** Only the preview-derived fields changed (arrive times, beat offsets): the tab's bound texts re-read; no rebuild. */
	FSimpleMulticastDelegate OnPreviewChanged;

	// ---- observing ----
	void BeginObserving(const FString& PrimPath);
	void EndObserving(const FString& PrimPath);
	/** The prim whose take the view shows (the most recent observer). Empty = nothing observed. */
	const FString& GetObservedPrim() const { return ObservedPrim; }

	// ---- read ----
	/** The shot's projected Route takes for the observed prim (TheatreRoute::RefreshProjection's holder). */
	TArray<FTheatreRouteTakeChoice> GetTakeChoices() const;
	const FString& GetSelectedTakePath() const { return SelectedTakePath; }
	void SelectTake(const FString& TakePath);
	/**
	 * The Route take the take selector shows (or would show) for ANY prim of Shot, observed or not (doc 92: one bar row and one
	 * Play take per cast member): the tray's last selection for the prim while it still exists, else its active readable take,
	 * else its first readable take, else its first take. Empty = the prim has no Route take. Reads the projection only; changes nothing
	 * (review fix 3: called per paint). A take pinned by PinTakeForPreview wins only while its preview is kept / shown
	 * (TheatreRouteChoice::ResolveChoice), so a Play preview never moves the choice and an activation without one is followed.
	 */
	FString GetChosenTakeForPrim(const UTheatreShots* Shot, const FString& PrimPath) const;
	/** Review fix 3: Play / Record is starting for TakePath, the take chosen for PrimPath - hold that choice while its preview is shown. */
	void PinTakeForPreview(const FString& PrimPath, const FString& TakePath);

	const FTheatreRouteTakeView& GetView() const { return View; }
	const FString& GetSelectedMark() const { return SelectedMark; }
	void SelectMark(const FString& MarkName);

	/** The last edit's refusal / failure message (verbatim from Python, traceback stripped). Empty = none. Cleared by the next edit. */
	const FString& GetLastRefusal() const { return LastRefusal; }
	void ClearRefusal();
	/** Show a message the UI itself found (an unparsable number in a field) the way a Python refusal is shown. Nothing is written. */
	void ReportInputError(const FString& Message);
	/** An edit / restore / read is queued or running. */
	bool IsBusy() const { return NumInFlight > 0; }
	/** A manual edit landed while a Blocking agent proposal was open on this shot: it may now be refused at Accept. */
	bool ProposalMayBeRefused() const { return bProposalMayBeRefused; }

	/**
	 * The leg-event kinds of the direction registry, read at run time (querylib.list_direction_kinds) once per observing session
	 * - when a tab first observes after none did. Empty until read; see AreEventKindsLoaded / GetEventKindsError.
	 */
	const TArray<FTheatreRouteEventKind>& GetEventKinds() const { return EventKinds; }
	bool AreEventKindsLoaded() const { return bEventKindsLoaded; }
	/** Why the kinds could not be read (verbatim Python message). Empty = no failure. */
	const FString& GetEventKindsError() const { return EventKindsError; }

	/** The prim exists (and is active) on the current shot's stage. A cheap wrapper lookup; safe to call from a bound lambda. */
	bool IsPrimOnStage(const FString& PrimPath) const;

	// ---- traversal marks (Pass by / Arrive by; doc 89 lead ruling 2026-10-13) ----
	/**
	 * Run TheatreRouteCrossing for the single traversal event of MarkName as the view holds it (marks, stored pin), against the
	 * obstacle's CURRENT bounds on the stage and the stage ground, then the traversal clip choice (TheatreBeatClips) and, when a
	 * clip is chosen, the take-off / landing placement. Game thread; a few line traces + one clip-list read (+ a clip asset load
	 * once a clip is listed). Not cached: the obstacle can move without the route file changing.
	 */
	FTheatreRouteTraversalCheck CheckTraversal(const FString& MarkName) const;

	/**
	 * The pin to store for a traversal of Kind over ObstaclePath at MarkName, from the view's marks: OutPoint = the mark's location,
	 * OutDirection = the crossing's square-on direction INTO the obstacle. When the crossing fails before it can say which face the
	 * approach enters (rules 1-3), OutDirection = the horizontal approach direction (previous mark -> this mark) and OutCheck says
	 * why; the crossing then reads that pin as INVALID (PIN_STALE or the earlier rule) until the marks are fixed and the option is
	 * chosen again - never silently right. False (+ OutError) only when no pin can be formed at all (no previous mark, the two marks
	 * in the same place, no location).
	 */
	bool ComputeTraversalPin(const FString& MarkName, const FString& Kind, const FString& ObstaclePath, FVector& OutPoint,
		FVector& OutDirection, FTheatreRouteTraversalCheck& OutCheck, FString& OutError) const;

	/**
	 * False (+ OutWhyNot, a plain sentence naming the prim) when ObstaclePath is GROUND / BUILDING scale - not something a character
	 * vaults or climbs onto: its top is not above the stage ground in front of it (toward the mark before MarkName), or the SMALLER
	 * of its two horizontal sides is longer than a character could cross (constants in the .cpp: RteMinObstacleRiseCm,
	 * RteMaxObstacleFootprintCm). True when it is an obstacle, and also when its bounds cannot be measured at all (the crossing
	 * check reports that itself). Both the auto-find and the click pick refuse through this. Game thread; a few line traces.
	 */
	bool CheckObstacleScale(const FString& MarkName, const FString& ObstaclePath, FString& OutWhyNot) const;

	/**
	 * The obstacle MarkName stands on, found without a click (Pass by / Arrive by): stage-ground hits of a trace straight down from
	 * just above the mark, then of a short horizontal probe along the legs through the mark (knee height), nearest first; each hit's
	 * prim resolved by ResolveObstacle (the click pick's own rule - prop -> slot prim, environment -> the piece; empty = not an
	 * obstacle) and kept only if CheckObstacleScale passes with measurable bounds. True + OutObstaclePath + OutHow (which probe, what
	 * was hit) for the first that qualifies; OutRejected: "<prim>: <why>" for every resolved prim refused on the way. Logs the result.
	 */
	bool FindObstacleAtMark(const FString& MarkName, const TFunctionRef<FString(const FString& /*AnyPrimPath*/)>& ResolveObstacle,
		FString& OutObstaclePath, FString& OutHow, TArray<FString>& OutRejected) const;

	/**
	 * Accept the preview's vault suggestion for the leg INTO MarkName as Kind (vault | hurdle), ONE undo step. The crossing needs a mark
	 * ON the obstacle (TheatreRouteCrossing rule 2) and the suggestion's two marks are both off it, so the edit is one
	 * apply_manual_route_edit `steps` batch: add a pass-through mark on the obstacle (the midpoint of where the straight leg crosses its
	 * footprint, at its top), order it before MarkName, store the traversal on it pinned with ComputeTraversalPin's pair, and re-pin
	 * MarkName's own pinned traversal if it has one (its previous mark changed). Nothing is written without a suggestion in the view;
	 * a refusal is shown the way a Python refusal is.
	 */
	void SubmitSuggestedTraversal(const FString& MarkName, const FString& Kind);

	// ---- write: ONE animlib atomic, applied now, ONE undo step ----
	/**
	 * Run Cmd (one of the animlib route atomics, e.g. "animlib.set_route_mark") with Kwargs (its arguments minus stage_path /
	 * shot / save; take_path is filled with the selected take when absent). Returns immediately; the edit runs through the
	 * open-transaction gate. Refused while a bake runs. Label names the undo step.
	 */
	void SubmitEdit(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, const FText& Label);
	/** Several atomics as ONE edit (apply_manual_route_edit `steps`: one capture, all-or-nothing, ONE undo step). One step is sent
	 *  exactly as SubmitEdit always sent it (cmd / kwargs). take_path is filled per step when absent. */
	void SubmitSteps(const TArray<FTheatreRouteEditStep>& Steps, const FText& Label);
	/** Delete a mark and, in the same edit, re-pin the traversal of the mark after it (its previous mark changes). */
	void SubmitRemoveMark(const FString& MarkName, const FText& Label);

	/** Re-read the selected take (one get_route_take) and schedule the path preview. */
	void RequestReload();

	// ---- called by the undo step (internal) ----
	void HandleRestored(const FString& ShotKeyAtRecord);

private:
	struct FHandle
	{
		TWeakObjectPtr<ATheatreGhostActor> Actor;
		FString MarkName;
		FVector Expected = FVector::ZeroVector;
		bool bCommitInFlight = false;
	};

	bool ResolveContext(UTheatreShots*& OutShot, FString& OutStagePath, FString& OutShotId) const;
	void ObservedChanged();
	void ChooseTakeForObservedPrim();

	/** Parse a take view (get_route_take, or an atomic's return) into View, carrying the old preview over by name. */
	bool ApplyTakeView(const TSharedPtr<FJsonObject>& Root);
	void ClearView();
	/** TheatreRoute::RefreshProjection finished (ours or anyone's): refresh the take selector, re-read if someone else edited. */
	void HandleProjectionChanged();
	/** Remember the projection's input hash of the selected take: a later DIFFERENT hash means an outside edit. */
	void RecordBaselineHash();
	void ReloadNow();
	void SchedulePreview();
	void RunPreview();
	void MergePreview(const TSharedPtr<FJsonObject>& Root);
	bool TickWork(float DeltaTime);

	/** Place a handle per mark of the view. ForceMark (a mark name) is moved to USD's location even if the user dragged it. */
	void SyncHandles(const FString& ForceMark);
	void DestroyHandles();
	void DrawLines();
	void PollSelection();
	void CommitHandleDrag(const FString& MarkName, const FVector& NewLocation);
	/** set_route_event steps that re-pin, against the hypothetical view After, the single pinned traversal of each named mark whose
	 *  stored pin no longer matches. Marks without one, unpinned (legacy) or several events are left alone. */
	void AppendRepinSteps(const FTheatreRouteTakeView& After, const TArray<FString>& MarkNames, TArray<FTheatreRouteEditStep>& InOutSteps) const;

	void SetRefusal(const FString& Message);
	/** One querylib.list_direction_kinds; fills EventKinds. Runs from the tick through the open-transaction gate. */
	void LoadEventKindsNow();

	FString ObservedPrim;
	TArray<FString> Observers;
	TMap<FString, FString> SelectedTakeByPrim;
	/** Review fix 3: the take Play / Record started for, per prim - honoured only while that take's preview is kept / shown. */
	TMap<FString, FString> PreviewPinByPrim;
	FString SelectedTakePath;
	FString SelectedMark;
	FTheatreRouteTakeView View;
	FString LastRefusal;
	int32 NumInFlight = 0;
	bool bProposalMayBeRefused = false;
	bool bReloadQueued = false;
	/** The tab must rebuild (set by anything that changed the view's structure; broadcast from the tick, never mid-callback). */
	bool bViewDirty = false;
	/** "path=state;" of the observed prim's takes, to tell when the selector needs a rebuild. */
	FString TakeChoicesSig;
	/** UTheatreRouteTake::GetInputHash of the selected take when View was last in step with USD. */
	FString ViewInputHash;

	TWeakObjectPtr<UTheatreShots> BoundShot;
	/** The timeline's current shot the last time the tick looked (a pointer compare detects a shot change without Python). */
	TWeakObjectPtr<UTheatreShots> LastSeenShot;
	FDelegateHandle RouteTakesChangedHandle;

	TArray<FHandle> Handles;
	TWeakObjectPtr<AActor> LineHolder;
	TWeakObjectPtr<ULineBatchComponent> Lines;

	TArray<FTheatreRouteEventKind> EventKinds;
	bool bEventKindsLoaded = false;
	bool bEventKindsQueued = false;
	FString EventKindsError;

	FTSTicker::FDelegateHandle TickHandle;
	bool bPreviewPending = false;
	double PreviewDueTime = 0.0;
	FString LastSelectionSig;
};
