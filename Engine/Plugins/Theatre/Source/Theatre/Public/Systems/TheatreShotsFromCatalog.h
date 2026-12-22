// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class UTheatreTimeline;

/**
 * Doc 136 section 5: create the scene's shots from the warehouse catalog.
 *
 * Entering Shot Design on a scene with NO shots, with MVL_SEQUENCE_ID set: theatre_py's stagelib.plan_shots_from_catalog
 * (read-only) is asked for the plan - on a theatre_py background thread (plan_shots_from_catalog_begin, polled on the core
 * ticker by plan_shots_from_catalog_poll; the game thread never waits for the warehouse) - and, when it lands with shots
 * and the user is still in Shot Design on that scene with no shots, the user is asked once per scene per session "The script has
 * N shots for this scene (about S s). Create them?" (Yes / Not now). Yes adds every planned shot to a scene draft with
 * UTheatreTimeline::DraftAddCatalogShot - the timeline's own Add Shot - in plan order, then applies the draft ONCE
 * (UTheatreTimeline::ApplySceneDraft -> ApplySceneDraftToSceneData at scene format 3): one all-or-nothing apply, not a
 * Ctrl+Z step (Add Shot has none). Each shot's record stores its catalog uuid as theatre:shot:catalogId.
 * Never silent, never when any shot exists; a failure shows a message and creates nothing.
 *
 * Pure parts first (tested by Theatre.Shots.FromCatalog.*), then the editor side (game thread).
 */
namespace TheatreShotsFromCatalog
{
	/** The launcher's variable naming the launched sequence (the DSQL sequences.id), doc 136 section 2. */
	inline constexpr const TCHAR* SequenceIdVariable = TEXT("MVL_SEQUENCE_ID");

	struct FPlannedShot
	{
		/** "sh010", "sh020", ... in plan order. */
		FString Name;
		/** The catalog's shot uuid, lower-case 8-4-4-4-12. */
		FString Uuid;
		/** Frames the shot plays, both ends included (UTheatreShots::GetFrameCount). */
		int32 Frames = 0;
		double Seconds = 0.0;
		/** "estimate" | "default" (the 3 s default for a shot with no duration). */
		FString SecondsSource;
	};

	struct FPlan
	{
		FString SequenceId;
		FString Location;
		/** The rate theatre_py used for Frames (24 when the plan does not say). */
		double Fps = 24.0;
		TArray<FPlannedShot> Shots;

		/** Sum of the shots' frames at Fps, in seconds. */
		double TotalSeconds() const;
	};

	/**
	 * Parse plan_shots_from_catalog's JSON (doc 136 section 4). False with OutError when it is not that shape or a shot
	 * cannot be created exactly as planned: a name that is not a valid shot name (UTheatreTimeline::GetShotNameFormatProblem),
	 * a repeated name or uuid, a uuid that is not one, or fewer than 2 frames (refused, never stretched). An empty "shots"
	 * list parses (the caller says "no shots"). Pure.
	 */
	THEATRE_API bool ParsePlan(const FString& Json, FPlan& Out, FString& OutError);

	/** The seconds UTheatreTimeline::DraftAddShot needs to store exactly Frames frames (it stores round(s x fps) + 1):
	 *  (Frames - 1) / Fps, Fps <= 0 read as 24. Pure. */
	THEATRE_API float DraftSecondsForFrames(int32 Frames, float Fps);

	/** The frames DraftAddShot stores for Seconds at Fps (its own rule, mirrored for the tests). Pure. */
	THEATRE_API int32 DraftFramesForSeconds(float Seconds, float Fps);

	enum class EPollState : uint8 { Idle, Running, Done, Error };

	/** One plan_shots_from_catalog_poll answer. Plan only on Done, Error only on Error. */
	struct FPollResult
	{
		EPollState State = EPollState::Idle;
		FPlan Plan;
		FString Error;
		/** Elapsed while running, the plan's duration on Done / Error (theatre_py's clock). */
		double Seconds = 0.0;
	};

	/**
	 * Parse plan_shots_from_catalog_poll's JSON {"state", "plan", "error", "seconds"}. A Done answer's plan goes through
	 * ParsePlan (so every ParsePlan refusal is a false here with its OutError). False on malformed JSON, an unknown state, or
	 * Done without a plan object. Pure.
	 */
	THEATRE_API bool ParsePollText(const FString& Json, FPollResult& Out, FString& OutError);

	/** "The script has N shots for this scene (about S s). Create them?" Pure. */
	THEATRE_API FText PromptText(const FPlan& Plan);

	/** The once-per-scene-per-session key of a scene root path: its folder (the sequence directory), normalised, lower
	 *  case. Pure. */
	THEATRE_API FString SceneKey(const FString& SceneRootPath);

	// --- editor side (game thread) -----------------------------------------------------------------------------------

	/** MVL_SEQUENCE_ID, trimmed; empty when the launch has no sequence. */
	THEATRE_API FString GetSequenceId();

	/** stagelib.plan_shots_from_catalog(stage_path=SceneRootPath), parsed. False + OutError when it raised or the JSON is
	 *  not usable. BLOCKS the game thread: one warehouse request (theatre_py: connect 5 s / read 20 s). Used by the
	 *  console command Theatre.Shots.CreateFromCatalog and as the fallback when theatre_py has no begin / poll pair; the
	 *  Shot Design offer does not use it otherwise. */
	THEATRE_API bool FetchPlan(const FString& SceneRootPath, FPlan& Out, FString& OutError);

	/**
	 * Create Plan's shots on Timeline's open scene through the timeline's own Add Shot path, as ONE draft apply. Refused
	 * (false, OutError, nothing done) when: no scene, inside a shot, the scene has ANY shot, other scene edits are
	 * unapplied, the scene is not stored in USD (format 3), the plan is empty, or a planned name is taken (e.g. by the
	 * folder of a deleted shot). If the apply fails before its commit point the draft is discarded: nothing created.
	 * If it committed with problems (e.g. the uasset copy for older builds) the shots exist: true, OutError says what.
	 */
	THEATRE_API bool CreateShots(UTheatreTimeline& Timeline, const FPlan& Plan, FString& OutError);

	/** Called on entering Shot Design (FTheatreEditorModule::BuildModeSwitch): on the next tick, when the open scene has
	 *  no shots and MVL_SEQUENCE_ID is set, start the plan on theatre_py's background thread and poll it from the core
	 *  ticker (every 0.25 s, 60 s watchdog); when it lands, ask - but only if the editor is STILL in Shot Design on that
	 *  scene with no shots, no pending scene edit and no open shot (re-checked at delivery; otherwise dropped, logged).
	 *  Once per scene per session (any outcome counts: asked, no shots, or failed). One plan in flight at a time; an enter
	 *  while one is in flight does not start another and is not counted. Theatre.Shots.CreateFromCatalog stays synchronous. */
	THEATRE_API void OfferOnShotDesignEnter(const FString& SceneRootPath);
}
