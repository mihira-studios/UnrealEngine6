// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// UTheatreRouteTake - slice C1 (doc 75): the C++ PROJECTION of a Route take (doc 66 section 4, ADRs 69 / 70 + R70-1).
//
// D2: USD is the source of truth. A UTheatreRouteTake holds nothing USD does not; it is rebuilt from ONE call to
// querylib.get_shot_direction (doc 66 section 5 step 3) on shot load, on a coalesced USD notice under
// /world/{scope}/takes, or on Theatre.Route.Take.Refresh. Nothing here authors USD.
//
// Holder: UTheatreShots::RouteTakes - Transient, NonTransactional, GUID-keyed (the take's own takeId), exactly the
// GenAnimTakes pattern (doc 54 Option C / OD7). Route takes are NEVER added to ActorTakes / CameraTakes: that would
// serialize projected bake state into the shot .uasset (SaveShot). So BuildTakesMap / GetActiveTakeForPrim /
// SaveShot never see them, and ETheatreTakeType::RouteTake is never written to a package.
//
// Blocking-owned (doc 66 Q16, RULED 2026-10-07): IsBlockingOwned() is true, so the Camera-mode take sheet shows a
// Route take switch-only - no Delete, no edit. Authoring is Blocking's (C5) and the agent atomics'.
//
// Out of scope here (later slices): bake / activation (C2), prop sim (C3), tray UI (C5), the ORPHANED "re-point to
// prim..." repair (needs a theatre_py re-point atomic that does not exist yet - see RUN-STATE "C1 WRITTEN").
// =====================================================================================

#include "CoreMinimal.h"

#include "TimelineObjects/TheatreTakeBase.h"

#include "TheatreRouteTake.generated.h"

class UTheatreShots;
class FJsonObject;

/**
 * The take's derived state, mirrored from querylib.get_shot_direction's take summary "state" string EXACTLY as
 * theatre_py spells it (animlib/_route_shot.py: INVALID, NEVER_BAKED, MISSING_ARTIFACT, UNVERIFIED, STALE, FRESH;
 * animlib/_route_take.py hard states: ORPHANED, SHADOWED, UNREFERENCED, BODY_CHANGED, DUPLICATE_SLOT). Unknown is
 * this projection's fallback for a string it does not recognise - always logged as an error, never a silent default.
 * The raw string is kept too (UTheatreRouteTake::GetStateString).
 *
 * SolverDrift (2026-10-13) is C++-ONLY, as on the GenAnim projection: Python reports FRESH from the input hash alone; RefreshProjection
 * then compares the take's recorded bake:solverFingerprint with TheatreGenAnim::ComputeRouteSolverFingerprint through
 * TheatreGenAnim::CompareSolverFingerprints (the one rule both projections use) and projects SOLVER_DRIFT, with the reason in GetReason().
 * A soft state: the take still plays and can still be activated.
 */
UENUM(BlueprintType)
enum class ETheatreRouteTakeState : uint8
{
	NeverBaked,
	MissingArtifact,
	Unverified,
	Stale,
	Fresh,
	Invalid,
	Orphaned,
	Shadowed,
	Unreferenced,
	BodyChanged,
	DuplicateSlot,
	/** C++-only override of Fresh: baked under older bake code / other settings (see the enum comment). */
	SolverDrift,
	Unknown
};

/** ADR 70: the body is derived from the prim and asserted at creation, never chosen. */
UENUM(BlueprintType)
enum class ETheatreRouteBody : uint8
{
	Character,
	Prop,
	Camera,
	/** A body string this projection does not recognise (logged). */
	Unknown
};

/** Doc 99 H6: one hold of a PROP take, as the shot summary reports it (`held_by`: {hold, holder, joint}). Plain data. */
struct THEATRE_API FTheatreRouteTakeHeldBy
{
	FString Hold;
	/** The character's prim path. */
	FString Holder;
	/** The joint's leaf name (unauthored reads hand_r). */
	FString Joint;
};

/**
 * The take's ONE timeline section: the baked frame range. Present only when the take has a recorded bake with a
 * frame range; an unbaked Route take has NO section (empty clip lane). Member of its take (address-stable for the
 * take's lifetime, the GenAnim F-6 rule). THEATRE_API so other modules can name StaticStruct().
 */
USTRUCT()
struct THEATRE_API FTheatreRouteSection : public FTheatreSectionBase
{
	GENERATED_BODY()

	// Inherited: SectionId (= take GUID), Name, SectionLength (seconds), StartFrame, EndFrame (stage frames, inclusive).

	UPROPERTY()
	ETheatreRouteTakeState State = ETheatreRouteTakeState::Unknown;

	UPROPERTY()
	bool bActive = false;

	UPROPERTY()
	FString SlotKey;

	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#F59E0B"); }
};

UCLASS()
class THEATRE_API UTheatreRouteTake : public UTheatreTakeBase
{
	GENERATED_BODY()

public:
	// ~UTheatreTakeBase
	virtual bool IsTakeEmpty() override;
	virtual int32 GetTakeLength() override;
	virtual int32 AddSection() override;
	virtual void RemoveSection(int Index) override;
	virtual int32 GetNumSections() override;
	virtual void SetCurrentSectionId(int32 NewSectionId) override;
	virtual FConstStructView GetSection(int32 Index) const override;
	virtual FStructView GetSectionMutable(int32 Index) override;
	virtual void BakeTake() override;
	virtual void Evaluate(FFrameNumber CurrentFrame) const override;
	virtual void ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const override;
	virtual void OnTakeFrameUpdated(FFrameNumber OldFrame, FFrameNumber NewFrame) override;
	virtual void RemoveAnimationPayload() override;
	virtual const FSlateBrush* GetIcon() const override;
	virtual FSlateColor GetIconColor() const override;
	virtual void SetTakeActiveState(bool bNewActive) override;
	/** Q16: Camera mode shows Route takes switch-only (no Delete, no edit); Blocking owns them. */
	virtual bool IsBlockingOwned() const override { return true; }
	// ~End UTheatreTakeBase

	/**
	 * Overwrite every projected field from one get_shot_direction "takes" entry (the take summary shape,
	 * querylib.list_route_takes). Never a partial update. Clears the bake range: ApplyBakeRecord sets it again.
	 */
	void ApplySummary(const TSharedPtr<FJsonObject>& Summary, double ShotStartFrame, double Fps);

	/** get_route_take's "bake" object (null = no record): the baked frame range that becomes the take's section. */
	void ApplyBakeRecord(const TSharedPtr<FJsonObject>& Bake);

	FGuid GetTakeGuid() const { return TakeGuid; }
	FString GetTakeId() const { return TakeId; }
	FString GetTakePath() const { return TakePath; }
	FString GetSlotKey() const { return SlotKey; }
	/** theatre:route:primPath - the single source of truth for the driven prim (R70-1). Same as GetParentPrimPath(). */
	FString GetRoutePrimPath() const { return GetParentPrimPath(); }
	ETheatreRouteBody GetBody() const { return Body; }
	FString GetBodyString() const { return BodyString; }
	ETheatreRouteTakeState GetRouteState() const { return State; }
	FString GetStateString() const { return StateString; }
	/** The hard-state reason (ORPHANED / BODY_CHANGED / ...), or SOLVER_DRIFT's reason ("out of date: the bake code changed ..."),
	 *  empty for a healthy take. */
	FString GetReason() const { return Reason; }
	/** The bake record's bake:solverFingerprint (get_route_take bake.solver_fingerprint); empty = no record, or none recorded. */
	FString GetBakeSolverFingerprint() const { return BakeSolverFingerprint; }
	/** SolverDrift caused by the bake CODE (badge "BAKE CODE CHANGED"), not only a setting ("SOLVER CHANGED"). */
	bool IsSolverDriftFromBakeCode() const { return State == ETheatreRouteTakeState::SolverDrift && bSolverDriftBakeCodeChanged; }
	/** The take selector's badge: "BAKE CODE CHANGED" / "SOLVER CHANGED" for SolverDrift, else the state string. */
	FString GetBadgeText() const;
	/**
	 * RefreshProjection only, after ApplyBakeRecord: flips a FRESH take to SOLVER_DRIFT (StateString "SOLVER_DRIFT", Reason = the drift
	 * reason) when bDrift. Any other state, or no drift: no change.
	 */
	void ApplySolverDrift(bool bDrift, bool bBakeCodeChanged, const FString& DriftReason);
	const TArray<FString>& GetStaleReasons() const { return StaleReasons; }
	const TArray<FString>& GetProblems() const { return Problems; }
	FString GetInputHash() const { return InputHash; }
	/** Doc 94 6.3 rule 1: the prims this take WAITS FOR - the `to_prim` of every get_shot_direction depends_on edge ("Arrive with"
	 *  leaders, look-at / aim targets on another island), unique, in edge order, never its own prim. The Play / Record batch orders
	 *  leaders first from it (TheatreRouteButtons::OrderCast). */
	const TArray<FString>& GetDependsOnPrims() const { return DependsOnPrims; }
	/** Doc 99 H6: who holds this prop take's prim (a prop take's `held_by`; empty for every other take). The character tab's
	 *  "Holds:" line and the prop tab's "Copy grip from" read it, so neither needs a Python call per paint. */
	const TArray<FTheatreRouteTakeHeldBy>& GetHeldBy() const { return HeldBy; }
	FString GetIslandId() const { return IslandId; }
	int32 GetIslandSize() const { return IslandSize; }
	/** is_active as derived by Python (the composed artifact resolves to bake:artifact). Not IsTakeActive(). */
	bool IsActiveDerived() const { return bActiveDerived; }
	FString GetActiveArtifact() const { return ActiveArtifact; }
	bool IsBakeable() const { return bBakeable; }
	/** ORPHANED / SHADOWED / UNREFERENCED / BODY_CHANGED / DUPLICATE_SLOT / an UNREADABLE (malformed) INVALID. A READABLE INVALID
	 *  take (it breaks an ordering / posture rule - lead 2026-10-13, "validity, not edit blocks") is NOT hard: it is read and edited
	 *  like any take; it only refuses to bake (Reason says why). */
	bool IsHardState() const;
	/** The summary's `readable` (theatre_py: the take's file reads; only a malformed INVALID take is unreadable). Absent = false. */
	bool IsReadable() const { return bReadable; }
	/** State INVALID from a validity rule, readable: GetReason() is the rule's plain sentence. */
	bool IsReadableInvalid() const { return State == ETheatreRouteTakeState::Invalid && bReadable; }
	FString GetDisplayName() const { return GetTakeName().IsNone() ? FString() : GetTakeName().ToString(); }
	/** The summary's `recorded` (theatre_py: the take has a bake record, whatever its state - so a STALE / MISSING_ARTIFACT take is
	 *  recorded and a NEVER_BAKED one is not). Absent (an older summary) = false. */
	bool HasBakeRecordSummary() const { return bRecordedSummary; }
	/**
	 * The summary's `authored_order`: this take's position among its slot's takes in the route file, 0 = authored first. A take spec is
	 * appended to its slot when created (create_route_take -> _route_take.new_take_spec) and every later rewrite of a route file is a
	 * whole-text round trip, so a larger number = created later - the only creation-order signal a take has (takeId is a random uuid4,
	 * there is no timestamp). INDEX_NONE = not reported (an older summary). Compared within ONE prim's takes only (one route file).
	 */
	int32 GetAuthoredOrder() const { return AuthoredOrder; }

	bool HasBakeRange() const { return bHasBakeRange; }
	/** get_route_take bake.artifact (absolute, anchored by Python); empty = no bake record. Slice C2a (activation). */
	FString GetBakeArtifactPath() const { return BakeArtifactPath; }
	/** The shot's start frame as get_shot_direction reported it when this take was projected. */
	double GetTakeShotStartFrame() const { return TakeShotStartFrame; }
	/** The fps get_shot_direction reported when this take was projected (24 when it reported none). */
	double GetTakeFps() const { return TakeFps; }
	const FTheatreRouteSection& GetBarSection() const { return BarSection; }
	/** As UTheatreGenAnimTake::GetBarSectionMutable: ONLY so the main timeline can build an FStructView selection key over the bar
	 *  (address-stable for the take's lifetime - RefreshProjection reuses the UObject per GUID). ApplySummary / ApplyBakeRecord /
	 *  ApplySolverDrift stay the only writers. Valid for an unrecorded take too (its section then has no frame range). */
	FTheatreRouteSection& GetBarSectionMutable() { return BarSection; }

private:
	FGuid TakeGuid;
	FString TakeId;
	FString TakePath;
	FString SlotKey;
	ETheatreRouteBody Body = ETheatreRouteBody::Unknown;
	FString BodyString;
	ETheatreRouteTakeState State = ETheatreRouteTakeState::Unknown;
	FString StateString;
	FString Reason;
	TArray<FString> StaleReasons;
	TArray<FString> Problems;
	TArray<FString> DependsOnPrims;
	TArray<FTheatreRouteTakeHeldBy> HeldBy;
	FString InputHash;
	FString IslandId;
	int32 IslandSize = 0;
	bool bActiveDerived = false;
	FString ActiveArtifact;
	bool bBakeable = false;
	bool bReadable = false;
	bool bRecordedSummary = false;
	int32 AuthoredOrder = INDEX_NONE;

	double TakeShotStartFrame = 0.0;
	double TakeFps = 24.0;

	bool bHasBakeRange = false;
	FString BakeArtifactPath;
	FString BakeSolverFingerprint;
	bool bSolverDriftBakeCodeChanged = false;
	FTheatreRouteSection BarSection;

	static ETheatreRouteTakeState DecodeState(const FString& InState, const FString& ContextTakePath);
	static ETheatreRouteBody DecodeBody(const FString& InBody, const FString& ContextTakePath);
	void FillBarSection();
};

namespace TheatreRoute
{
	/**
	 * Synchronous re-query (querylib.get_shot_direction, plus querylib.get_route_take for each take whose state can
	 * carry a bake record) and projection rebuild into Shot->RouteTakes, diffed by GUID (an existing UObject is
	 * reused). Broadcasts Shot->OnRouteTakesChanged once and logs one summary line
	 * ("route refresh: N takes, M hard-state, B baked, S skipped, shot=..."). On a failed query the holder is left as it was
	 * and false is returned. Game thread.
	 */
	THEATRE_API bool RefreshProjection(UTheatreShots* Shot);

	/** Shot-load hookup (UTheatreShots::OnShotLoad): drops any stray ETheatreTakeType::RouteTake entries from
	 *  ActorTakes / CameraTakes (USD wins, logged), clears the holder, subscribes to the stage actor's OnPrimChanged
	 *  (coalesced to one refresh per tick, filtered to /world/{scope}/takes) and refreshes once (source="load"). */
	THEATRE_API void OnShotLoaded(UTheatreShots* Shot);

	/** Shot-exit hookup (UTheatreShots::OnShotUnload): unsubscribes, cancels a pending refresh, clears the holder. */
	THEATRE_API void OnShotUnloaded(UTheatreShots* Shot);

	/**
	 * A Record batch's prop / camera takes owe the shot ONE refresh instead of one per take (c15 profile 2026-11-04: each
	 * refresh is one get_route_take per baked take, so per-take refreshes made a batch quadratic - 15 vehicles spent ~117 of
	 * 183 s refreshing). DeferRefresh marks the shot (false = not a loaded shot: refresh now instead); notice-driven
	 * refreshes of a marked shot are skipped. FlushDeferredRefreshes runs the owed refresh of every marked shot - the batch
	 * calls it before a character take and at its end (every end: done, cancelled, failed). DiscardDeferredRefreshes drops
	 * the marks without querying (editor shutdown only). A shot load / unload clears its mark. Game thread.
	 */
	THEATRE_API bool DeferRefresh(UTheatreShots* Shot);
	THEATRE_API void FlushDeferredRefreshes();
	THEATRE_API void DiscardDeferredRefreshes();

	THEATRE_API UTheatreRouteTake* FindTakeByPath(const UTheatreShots* Shot, const FString& TakePath);

	/**
	 * D8 activation of a Route take's baked artifact onto its character (doc 81 section 2.1, slice C2a). Thin caller of
	 * TheatreCharacterActivation::ActivateArtifact: refuses while a bake runs (except the baker activating the take it
	 * just baked), refreshes the projection, then requires a Character body, a FRESH or SOLVER_DRIFT state, a bake record whose
	 * artifact exists, and a shot-start-frame that agrees with the shot. UTheatreGenAnimBaker::StartRouteBake calls it after
	 * recording a bake (the carve-out above lets the baker activate its own take). Game thread. Console:
	 * Theatre.Route.Take.Activate <take_path>.
	 */
	THEATRE_API bool ActivateTake(UTheatreShots* Shot, const FString& TakePath, FString& OutError);
}
