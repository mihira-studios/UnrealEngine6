// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRouteKinematic - the editor side of a PROP / CAMERA Route take's Record and Play (doc 93 slices K4 / K6 / K8).
//
// The evaluation and every USD write are theatre_py's (`animlib.record_route_kinematic_take`, `preview_route_kinematic_session`,
// `clear_route_kinematic_preview`, `activate_route_kinematic_take`): a pure kinematic evaluation, then the EXISTING take writers
// (save_animation for a prop, author_camera_move_take + AdoptCameraTakeNamed for a camera - lead ruling 2026-10-23).
// Each call is synchronous (one game-thread call), runs no simulation and owns no clock, so this is NOT a second baker
// (CLAUDE.md "never add a second baker"): it takes no bake lock. Outside the bar's batch it refuses while
// UTheatreGenAnimBaker runs; INSIDE the batch (UTheatreGenAnimBaker::TickRouteBatch hands it the prop / camera items) the
// batch is that run.
//
// PLAY (doc 93 K8 / D14): the samples are authored in the stage's SESSION layer (never saved). The PLAYBACK go / no-go line
// ("Route.Kinematic.Preview PLAYBACK GO / NO-GO") needs BOTH: Python reports USD composes the preview at a probe frame, and the
// stage actor broadcast OnPrimChanged covering the prim during the edit. NO-GO = the preview is removed again and the take is
// skipped with that reason (the fallback). A kept preview is dropped when its take is edited (projection input hash), when the
// shot changes, when it is recorded / activated, and with every UTheatreGenAnimBaker::DiscardAllRoutePreviews.
//
// Doc 93 D1 (main-agent default): prop / camera takes are routed here by BODY at the callers. UTheatreGenAnimBaker::
// StartRouteBake's non-character refusal is untouched and stays the backstop.
//
// Console: Theatre.Route.Kinematic.Record <take_path>, Theatre.Route.Kinematic.Preview <take_path>,
//          Theatre.Route.Kinematic.Preview.Clear
// =====================================================================================

#include "CoreMinimal.h"

class UTheatreShots;

namespace TheatreRouteKinematic
{
	/** What the guards look at, gathered by the caller (pure, so the refusals are unit-testable). */
	struct FRecordGuards
	{
		bool bHasShot = false;
		bool bTimelinePlaying = false;
		bool bBakeRunning = false;
		FString RunningBakeTake;
		bool bAgentTurnActive = false;
		FString AgentTurnWho;
		FString TakePath;
		/** The bar's batch is the caller: the "bake running" rule is the batch itself and does not apply. */
		bool bFromBatch = false;
		/** A transaction is open (the session layer is never written inside one: the stage actor would record it). */
		bool bTransactionOpen = false;
	};

	/** The refusal sentence for Guards, or "" when a Record / Play may run. First broken rule wins. Pure. */
	FString RecordRefusal(const FRecordGuards& Guards);

	/** The outcome of one Record / Play. */
	struct FOutcome
	{
		/** Not done because the take cannot be (Python's "won't bake" sentence, or a guard): the batch's "skipped". */
		bool bSkipped = false;
		FString Summary;
		FString Artifact;
		FString Error;
	};

	/** Guards, then animlib.record_route_kinematic_take, then a Route projection refresh. True = recorded. Game thread. */
	bool Record(UTheatreShots* Shot, const FString& TakePath, bool bFromBatch, FOutcome& Out);

	/** Guards, then animlib.preview_route_kinematic_session, the PLAYBACK go / no-go, bookkeeping. True = GO (it plays).
	 *  ArtifactOverrides: {character prim -> kept simulation cache} for a camera aimed at a character only played. Game thread. */
	bool Play(UTheatreShots* Shot, const FString& TakePath, bool bFromBatch, const TMap<FString, FString>& ArtifactOverrides, FOutcome& Out);

	/** Drop the bookkeeping of TakePath's preview (Python clears the USD side itself when it records / activates). */
	void ForgetPreview(const FString& TakePath);

	/** Remove every kept kinematic preview (USD and bookkeeping). No-op with none (no Python call). Game thread. */
	void DiscardAllPreviews(const FString& Why);

	/** True when a kinematic preview of TakePath is kept. */
	bool HasPreview(const FString& TakePath);

	/** While alive, UTheatreGenAnimBaker ignores stage prim changes for its kept CHARACTER previews' "an obstacle moved" rule
	 *  (a kinematic preview / record edits the session / lay layer, which would otherwise drop them). Counted; game thread. */
	struct FScopedQuietPreviewWatch
	{
		FScopedQuietPreviewWatch();
		~FScopedQuietPreviewWatch();
		FScopedQuietPreviewWatch(const FScopedQuietPreviewWatch&) = delete;
		FScopedQuietPreviewWatch& operator=(const FScopedQuietPreviewWatch&) = delete;
	};

	/** True while any FScopedQuietPreviewWatch is alive (read by UTheatreGenAnimBaker::HandlePreviewPrimChanged). */
	bool IsPreviewWatchQuiet();

	/** The batch order (pure): characters first (their relative order kept), then props, then cameras - a camera may aim at
	 *  what the batch records / plays before it. Bodies are given per take (unknown = 0, sorted with the characters). */
	TArray<FString> OrderForBatch(const TArray<FString>& TakePaths, const TMap<FString, int32>& BodyRank);
}
