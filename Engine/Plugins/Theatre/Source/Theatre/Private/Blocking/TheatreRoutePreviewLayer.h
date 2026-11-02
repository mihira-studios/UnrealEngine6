// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreRoutePreview - the timeline bar's Play of an unrecorded Route take (doc 92 slice P2).
//
// A simulate-only run of UTheatreGenAnimBaker writes its cache with the normal writer to a SCRATCH file under Saved/ (never the
// take's artifact folder, nothing reserved / recorded / activated) and points the character at it from the live stage's SESSION
// layer: `over` specs down to the character's Animation leaf with an EXPLICIT payload @scratch@</Animation>. The session layer is
// the strongest layer of the root stack, and an explicit list op there replaces the lay's `prepend payload` (the recorded take),
// so the character shows the simulation and nothing else; removing the spec brings the recording back. The session layer is never
// saved (Save Scene skips it; the render launcher refuses it, TheatreRenderLauncher.cpp V11).
//
// The leaf is the cache writer's own FBindingInfo::AnimationPath (TheatreGenAnim::ValidateBinding): the composed
// theatre:skelRootSuffix that load_skel_anim_to_layer reads too, asserted there to be the leaf the Skeleton's skel:animationSource
// targets. So no Python leaf query exists for this (doc 92 section 3 proposed one; ValidateBinding already is that rule, and it
// refuses where Python would fall back to a naming guess).
//
// UNPROVEN until the lead's build (doc 92 P2 is the go / no-go): that AUsdStageActor resyncs and plays a payload arc authored in
// the session layer the way it does for lay edits. The baker logs ONE "Route.Preview PLAYBACK GO / NO-GO" line per preview.
// TODO(doc 92 P2 fallback, NOT BUILT): if the verdict is NO-GO, author the same explicit payload into an anonymous in-memory
// sublayer inserted at index 0 of the stage's root layer (never saved) instead of the session layer.
//
// Pure functions (scratch path, reuse key, notice filter) carry the automation tests (Tests/TheatreRoutePreviewTest.cpp). The
// USD functions are game thread only and must run with no transaction open (the stage actor's transactor would otherwise record
// the edit into the undo stack).
// =====================================================================================

#include "CoreMinimal.h"
#include "UsdWrappers/ForwardDeclarations.h" // UE::FUsdStage is a template alias, not a forward-declarable class

namespace TheatreRoutePreview
{
	/** Absolute <Project>/Saved/Theatre/RoutePreview - every scratch file lives below it. */
	FString GetScratchRoot();

	/**
	 * The scratch file of one preview: <ScratchRoot>/<stage file name>_<shot>/<slotKey>_<take id>_<Serial>.usdc. Deterministic in its
	 * inputs (the same take in the same shot always lands in the same folder, under the same name stem); Serial makes each preview
	 * a NEW file, because a crate already opened in this process stays in Sdf's layer registry (and memory-mapped) under its path.
	 * Refuses (false + OutError): an empty / relative ScratchRoot, an empty stage / shot / take path, a negative serial, or a result
	 * that lands under ProjectRootPath (UTheatreStageSettings::RootPath - the project's USD tree, which a preview never writes into).
	 * An empty ProjectRootPath skips that check.
	 */
	bool MakeScratchPath(const FString& ScratchRoot, const FString& ProjectRootPath, const FString& StagePath, const FString& ShotId,
		const FString& TakePath, int32 Serial, FString& OutPath, FString& OutError);

	/** What decides whether a kept simulation can be played (and later recorded) as it is, instead of simulating again (doc 92 section 3). */
	struct FReuseKey
	{
		/** (1) Dropped (an edit, a shot change, leaving the mode). */
		bool bDiscarded = false;
		/** (2) querylib.get_route_take's input_hash and island.island_hash. */
		FString InputHash;
		FString IslandHash;
		/** (3) The Route fingerprint, recomputed with the kept traversal decisions. */
		FString Fingerprint;
		/** (4) The shot: dispatch stage path + shot id, and its last frame. */
		FString StagePath;
		FString ShotId;
		int32 ShotEndFrame = 0;
		/** (5) W_c: the character's generated skeletal mesh component, where calibration saw it. */
		bool bHasTargetToWorld = false;
		FTransform TargetToWorld = FTransform::Identity;
		/** The stage's session layer still points the character at the kept scratch file (what Play would show). Kept side: the
		 *  scratch path; current side: what the session payload names now (empty = none). */
		FString SessionPayload;
	};

	/**
	 * True when Now still matches Kept on every check above; false + OutWhyNot (one plain sentence naming the first check that failed)
	 * otherwise. Fails closed: an empty current hash / fingerprint / shot (an unreadable query) never matches. W_c uses the bake's own
	 * tolerance (FTransform::Equals, 1e-3).
	 */
	bool EvaluateReuse(const FReuseKey& Kept, const FReuseKey& Now, FString& OutWhyNot);

	/** True when an AUsdStageActor::OnPrimChanged path covers LeafPath: the leaf itself, one of its ancestors (a resync collapses
	 *  upward) or a prim below it. A property path counts as its prim. */
	bool PrimChangeCoversLeaf(const FString& ChangedPath, const FString& LeafPath);

	/**
	 * Doc 92 P5: whether an AUsdStageActor::OnPrimChanged path must drop the kept simulations. True only for an OBSTACLE: a prim at or
	 * below /world/{scope}/prp, /fol or /env of a kept leaf's scope (it can change the navmesh, and obstacles are not in the input
	 * hash). False for the previews' own edits (any path covering a kept leaf - the leaf, its ancestors, below it), and for
	 * characters, cameras, lights and /takes: a Record writes takes and lay payloads there, and an edit of a take is caught by its
	 * input hash instead. (Doc 92 section 5 said "any other prim path"; that would drop every kept result on the first commit of a
	 * Record batch, turning reuse into re-simulation.)
	 */
	bool ShouldDiscardOnPrimChange(const FString& ChangedPath, const TArray<FString>& KeptLeafPaths);

	/** Doc 92 P5: delete everything under GetScratchRoot() (start-up: nothing holds a crate open). Refuses a root that is not
	 *  <Saved>/Theatre/RoutePreview. OutResult = one line for the log. */
	void SweepScratchRoot(FString& OutResult);

	/**
	 * Author `over` specs down to LeafPath in Stage's SESSION layer and set the leaf's payload list to EXPLICIT [@ScratchPath@</Animation>]
	 * (one SdfChangeBlock: one notice). OutSessionLayerId = the session layer's identifier. Game thread, no transaction open.
	 */
	bool AuthorSessionPayload(const UE::FUsdStage& Stage, const FString& LeafPath, const FString& ScratchPath, FString& OutSessionLayerId,
		FString& OutError);

	/** The asset path of the leaf's session-layer payload when it is an explicit single payload; empty otherwise (no spec, no payload). */
	FString ReadSessionPayload(const UE::FUsdStage& Stage, const FString& LeafPath);

	/**
	 * Remove a payload AuthorSessionPayload wrote - ONLY when the leaf's session payload is still exactly explicit [@ScratchPath@...]
	 * (a later preview of the same character must never be removed by an older one's deferred discard). Then removes the `over` specs
	 * it left inert, leaf upward, stopping at the first spec that still carries an opinion (e.g. outliner visibility). True = removed
	 * or nothing to remove; OutResult says which. Game thread, no transaction open.
	 */
	bool RemoveSessionPayload(const UE::FUsdStage& Stage, const FString& LeafPath, const FString& ScratchPath, FString& OutResult);

	/**
	 * The real path of the layer the composed `rotations` of LeafPath resolves from at TimeCode (its strongest property spec):
	 * the scratch file when the session payload won. False + OutError when the leaf / attribute / any opinion is missing.
	 */
	bool GetComposedSourceLayer(const UE::FUsdStage& Stage, const FString& LeafPath, double TimeCode, FString& OutLayerRealPath, FString& OutError);
}
