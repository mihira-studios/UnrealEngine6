// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// UTheatreGenAnimTake — doc 53 S10 Phase C projection of a GenAnimTake (doc 51/53) onto a UObject.
//
// D2 (doc 51): USD is the source of truth. This class is a PROJECTION rebuilt wholesale from USD on
// every refresh -- it holds nothing USD doesn't, and nothing here is ever authored back except through
// the dedicated TheatreGenAnim:: free functions below, which round-trip through theatre_dispatch.
//
// D16(14) / doc 54 Option C (unreal-engineer's feasibility read, ratified by orchestrator decision OD7):
// GenAnimTakes are NEVER added to UTheatreShots::ActorTakes/CameraTakes. Doing so would serialise bake
// state into the shot .uasset (SaveShot), which D2/D16(14) forbid. Instead they live in their OWN
// small, Transient, GUID-keyed holder on UTheatreShots (UTheatreShots::GenAnimTakes) that is rebuilt
// every time a shot is (re)loaded and cleared on PostLoad/PostDuplicate/shot exit. A UTheatreGenAnimTake
// still derives from UTheatreTakeBase (doc 53 S10.1: shares the base's icon/active-state/evaluate
// surface for a future timeline card, doc 53 Phase F) but is never discovered by
// BuildTakesMap/GetActiveTakeForPrim/DispatchEvaluations/SaveShot, all of which only ever walk
// ActorTakes/CameraTakes.
// =====================================================================================

#include "CoreMinimal.h"

#include "TimelineObjects/TheatreTakeBase.h"

#include "TheatreGenAnimTake.generated.h"

class UTheatreShots;
class FJsonObject;

/**
 * doc 53 S8.4 / D19 / Phase A states, mirrored from querylib.list_gen_anim_takes /
 * querylib.get_gen_anim_take's "state" string EXACTLY as theatre_py/python/animlib/_gen_anim.py spells
 * them (ORPHANED, SHADOWED, NEVER_BAKED, MISSING_CACHE, STALE, FRESH, UNREFERENCED) -- first match wins,
 * in that order, on the Python side. Unknown is this projection's own fallback for a string Python
 * returns that this enum does not recognise (never a silent default -- see
 * UTheatreGenAnimTake::ApplyFullView / ApplyPartialView, which log an error whenever they hit it).
 *
 * SolverDrift is C++-ONLY and Python never reports it: comparing the take's recorded bake solver
 * fingerprint (GetBakeSolverFingerprint) against the CURRENT solver's fingerprint is the BAKER's job
 * (Phase E), not this projection's. RefreshProjection always sets State from the Python string alone
 * (so a refresh silently drops any prior SolverDrift override -- documented on SetSolverDriftDetected);
 * the baker re-applies the override immediately after each refresh if it is still relevant.
 */
UENUM(BlueprintType)
enum class ETheatreGenAnimTakeState : uint8
{
	Orphaned,
	Shadowed,
	NeverBaked,
	MissingCache,
	Stale,
	/** C++-only override of Fresh. See the enum's own top comment. Never set directly by a Python read. */
	SolverDrift,
	Fresh,
	Unreferenced,
	/** An unrecognised Python state string. Always logged as an error where it is set -- never a
	 *  silent default for a genuinely new state Python started returning. */
	Unknown
};

/** doc 53 S9's mark "kind", derived server-side (never authored) from index/hold/turn. Mirrors
 *  TheatreGenAnimSolver::EMarkKind's four values one-for-one, kept as its own enum here because this
 *  header must stay pxr/solver-free (it lives in Public/ and TheatreGenAnimSolver.h lives in Private/). */
UENUM(BlueprintType)
enum class ETheatreGenAnimMarkKind : uint8
{
	Start,
	Pass,
	Stop,
	Goal,
	/** get_gen_anim_take returned a "kind" string this projection does not recognise. */
	Unknown
};

/** One projected mark (doc 53 S9's per-mark dict), UE conventions throughout (cm, degrees). */
USTRUCT(BlueprintType)
struct THEATRE_API FTheatreGenAnimMark
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	FString Name;

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	int32 Index = 0;

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	ETheatreGenAnimMarkKind Kind = ETheatreGenAnimMarkKind::Unknown;

	/** UE world cm, Z-up. */
	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	FVector Location = FVector::ZeroVector;

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	float HoldSeconds = 0.0f;

	/** Whether travel_seconds is authored at all -- None (blank / natural pace) is a real, distinct
	 *  state from 0, so this is not folded into TravelSeconds via a sentinel. */
	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	bool bHasTravelSeconds = false;

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	float TravelSeconds = 0.0f;

	/** "auto" | "walk" | "run" | "sprint". */
	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	FString Gait = TEXT("auto");

	/** Signed degrees, + = the character's right. */
	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	float TurnDegrees = 0.0f;

	/** Whether this mark has a recorded bake result (arrive/leave seconds) -- OD5: MEASURED from the
	 *  bake, not the solver's prediction (the solver's numbers are logged separately by the baker). */
	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	bool bHasBakeResult = false;

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	float BakeArriveSeconds = 0.0f;

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	float BakeLeaveSeconds = 0.0f;

	/** Phase F / PF13: the solver's OWN prediction for this mark's bake, persisted alongside the
	 *  measured result by animlib.record_gen_anim_bake so the card can show predicted-vs-measured for
	 *  every bake, not only ones a bake warning already flagged (F-9). Independent of bHasBakeResult --
	 *  an older bake recorded before PF13 has a bake result with no predicted pair. */
	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	bool bHasPredictedBake = false;

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	float BakePredictedArriveSeconds = 0.0f;

	UPROPERTY(VisibleAnywhere, Category = "GenAnim")
	float BakePredictedLeaveSeconds = 0.0f;
};

/**
 * doc 55 PF2: the single transient timeline bar for a GenAnimTake, a MEMBER of its
 * UTheatreGenAnimTake (F-6: address-stable for the take's lifetime, since RefreshProjectionInternal
 * reuses the existing UObject for a GUID it already holds). THEATRE_API is required here even though
 * the base FTheatreSectionBase does not carry it -- StaticStruct() must be callable from
 * TheatreTimeline/TheatreGenAnimEditor, across the module boundary (doc 55 S11 compile-risk note).
 */
USTRUCT()
struct THEATRE_API FTheatreGenAnimSection : public FTheatreSectionBase
{
	GENERATED_BODY()

	// Inherited from FTheatreSectionBase: SectionId (= take GUID), Name, SectionLength (seconds),
	// StartFrame, EndFrame (stage frames, inclusive end).

	UPROPERTY()
	ETheatreGenAnimTakeState State = ETheatreGenAnimTakeState::Unknown;

	/** PF17: true when [StartFrame, EndFrame] came from the pure-solver straight-line prediction
	 *  rather than a recorded bake (NEVER_BAKED only -- STALE/MISSING_CACHE span the recorded range,
	 *  the old cache being what still plays, D16(4)). */
	UPROPERTY()
	bool bRangeIsPredicted = false;

	UPROPERTY()
	bool bActive = false;

	/** EndFrame - StartFrame + 1 when a bake record exists, else 0. */
	UPROPERTY()
	int32 BakedFrameCount = 0;

	/** "hero1_1" -- the last component of the character prim path. */
	UPROPERTY()
	FString SlotName;

	virtual FLinearColor GetSectionColour() const override { return FColor::FromHex("#8B5CF6"); }
};

/**
 * doc 55 PF17: the pure-solver straight-line-leg prediction for a GenAnimTake that has never been
 * baked (or whose marks changed since its last bake). Recomputed on every ApplyFullView -- never
 * authored anywhere, never an input to a bake; the real bake always re-solves against whatever
 * navmesh exists at bake time. See TheatreGenAnimTake.cpp's UTheatreGenAnimTake::ComputePrediction
 * for the exact inputs (mirrors TheatreGenAnimBaker.cpp's solver-fingerprint proxy/driver resolution
 * and TheatreGenAnimSolveWorld.cpp's gait-table read, cited there).
 */
struct THEATRE_API FTheatreGenAnimPrediction
{
	/** True iff there were >= 2 marks and the pure solver's own Solve() returned bOk. */
	bool bValid = false;

	/** Parallel to UTheatreGenAnimTake::GetMarks(): seconds from shot start. */
	TArray<double> ArriveSeconds;
	TArray<double> LeaveSeconds;

	/** Parallel to GetMarks(): the gait (0 Walk / 1 Run / 2 Sprint) of the LEG INTO that mark.
	 *  INDEX_NONE for index 0 (START -- no leg travels into it). */
	TArray<int32> LegGaitIndex;

	/** The GOAL mark's predicted leave time -- the predicted take length in seconds. */
	double TotalSeconds = 0.0;

	/** The solver's own warnings, minus corner-rounding diagnostic lines (which all start with the
	 *  literal word "corner" -- TheatreNavCornerRounding.cpp's OutLog.Add call sites and
	 *  TheatreGenAnimSolver.cpp's own fixed-point-non-convergence warning all begin that way; verified
	 *  against source, not guessed), each prefixed "(predicted) " so the card's footer can never
	 *  confuse a prediction warning with a measured bake warning. */
	TArray<FString> Warnings;
};

/**
 * The Phase C projection of one GenAnimTake. See this file's top-of-file comment for the holder/
 * lifecycle design (doc 54 Option C / OD7). Deriving from UTheatreTakeBase costs a set of pure-virtual
 * overrides this class does not have a natural use for today (no Sections array -- marks are not
 * FTheatreSectionBase-shaped, and USD is authoritative for them regardless); each override's .cpp
 * comment explains why its body is a stub, a forward, or a real implementation.
 */
UCLASS()
class THEATRE_API UTheatreGenAnimTake : public UTheatreTakeBase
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
	// ~End UTheatreTakeBase

	/** Overwrite every projected field from get_gen_anim_take's full JSON object. Never a partial
	 *  update -- every call replaces the take's whole projected state, per D2. */
	void ApplyFullView(const TSharedPtr<FJsonObject>& View);

	/** Overwrite from list_gen_anim_takes' summary shape only, for a take this refresh could not (or
	 *  must not, per get_gen_anim_take's own doc) fully hydrate -- ORPHANED, SHADOWED or UNREFERENCED.
	 *  Clears Marks/bake fields (unknown/inaccessible in that state) rather than leaving stale data. */
	void ApplyPartialView(const TSharedPtr<FJsonObject>& ListEntry);

	FGuid GetTakeGuid() const { return TakeGuid; }
	FString GetTakeId() const { return TakeId; }
	FString GetTakePath() const { return TakePath; }
	FString GetGenAnimFile() const { return GenAnimFile; }
	ETheatreGenAnimTakeState GetGenAnimState() const { return State; }
	const TArray<FTheatreGenAnimMark>& GetMarks() const { return Marks; }
	int32 GetNextMarkSerial() const { return NextMarkSerial; }
	FString GetCurrentInputHash() const { return CurrentInputHash; }
	bool HasBakeRecord() const { return bHasBakeRecord; }
	FString GetBakeCachePath() const { return BakeCachePath; }
	FString GetBakeInputHash() const { return BakeInputHash; }
	FString GetBakeSolverFingerprint() const { return BakeSolverFingerprint; }
	FString GetBakeLayoutVersion() const { return BakeLayoutVersion; }
	const TArray<FString>& GetBakeWarnings() const { return BakeWarnings; }
	bool IsLayoutVersionMismatch() const { return bLayoutVersionMismatch; }
	double GetTakeShotStartFrame() const { return TakeShotStartFrame; }
	double GetTakeFps() const { return TakeFps; }
	const TArray<FString>& GetReasons() const { return Reasons; }

	/** doc 55 PF2/3.3: the take's single timeline bar. GetBarSectionMutable() exists only so a caller
	 *  can build an FStructView key over it for timeline selection (PF4) -- nothing else should mutate
	 *  it directly; ApplyFullView/ApplyPartialView are the only writers. */
	const FTheatreGenAnimSection& GetBarSection() const { return BarSection; }
	FTheatreGenAnimSection& GetBarSectionMutable() { return BarSection; }

	bool HasBakeFrameRange() const { return bHasBakeFrameRange; }
	int32 GetBakeStartFrame() const { return BakeStartFrame; }
	int32 GetBakeEndFrame() const { return BakeEndFrame; }

	const FTheatreGenAnimPrediction& GetPrediction() const { return Prediction; }

	/** TakeName as a string, "" when unset (TakeName is NAME_None). */
	FString GetDisplayName() const { return GetTakeName().IsNone() ? FString() : GetTakeName().ToString(); }

	/** Last path component of the character prim path (e.g. "hero1_1"). */
	FString GetSlotName() const;

	FVector GetCharacterLocation() const { return CharacterLocation; }
	float GetCharacterYawDegrees() const { return CharacterYawDegrees; }

	/** doc 55 3.3: the view's own "bakeable" rule -- at least a START and a GOAL. */
	bool IsBakeable() const { return Marks.Num() >= 2; }

	/**
	 * D8 / OD5: the baker calls this after RefreshProjection with its OWN current solver fingerprint.
	 * When State == Fresh and the fingerprints disagree, flips State to SolverDrift (bInDrift = true);
	 * when State == SolverDrift and bInDrift is false (fingerprints now agree, or a re-bake landed),
	 * reverts to Fresh. A no-op with a warning log in any other state -- SolverDrift only ever overrides
	 * Fresh. The NEXT RefreshProjection call resets State to whatever Python reports and DROPS this
	 * override; the baker must re-apply it after every refresh for as long as it is still relevant.
	 */
	void SetSolverDriftDetected(bool bInDrift);

	/** RefreshProjection, right beside SetSolverDriftDetected: TheatreGenAnim::CompareSolverFingerprints' reason (empty = not drifted). */
	void SetSolverDriftReason(const FString& InReason, bool bInBakeCodeChanged);
	/** Why the take is SolverDrift, in plain words ("out of date: the bake code changed ..."); empty otherwise. */
	FString GetSolverDriftReason() const { return SolverDriftReason; }
	/** SolverDrift because the bake CODE changed (badge "BAKE CODE CHANGED"), not only a setting ("SOLVER CHANGED"). */
	bool IsSolverDriftFromBakeCode() const { return State == ETheatreGenAnimTakeState::SolverDrift && bSolverDriftBakeCodeChanged; }

private:
	FGuid TakeGuid;
	FString TakeId;
	FString TakePath;
	FString GenAnimFile;
	ETheatreGenAnimTakeState State = ETheatreGenAnimTakeState::Unknown;
	TArray<FTheatreGenAnimMark> Marks;
	int32 NextMarkSerial = 0;
	FString CurrentInputHash;

	bool bHasBakeRecord = false;
	FString BakeCachePath;
	FString BakeInputHash;
	FString BakeSolverFingerprint;
	FString SolverDriftReason;
	bool bSolverDriftBakeCodeChanged = false;
	FString BakeLayoutVersion;
	TArray<FString> BakeWarnings;
	bool bLayoutVersionMismatch = false;

	/** bake.start_frame / bake.end_frame -- doc 55 3.3. Only meaningful when bHasBakeRecord. */
	bool bHasBakeFrameRange = false;
	int32 BakeStartFrame = 0;
	int32 BakeEndFrame = 0;

	/** doc 55 PF2's single timeline bar, and its PF17 pure-solver prediction. Filled at the end of
	 *  ApplyFullView/ApplyPartialView by FillBarSection(); Prediction is only ever computed in
	 *  ApplyFullView (ApplyPartialView has no marks to solve from). */
	FTheatreGenAnimSection BarSection;
	FTheatreGenAnimPrediction Prediction;

	FVector CharacterLocation = FVector::ZeroVector;
	float CharacterYawDegrees = 0.0f;

	double TakeShotStartFrame = 0.0;
	double TakeFps = 24.0;

	/** ORPHANED/SHADOWED/UNREFERENCED reasons from the last list/get call, for List's dump and for the
	 *  warning logged wherever this projection was built partial. Empty for a healthy take. */
	TArray<FString> Reasons;

	/** Shared field-decode helper for ApplyFullView/ApplyPartialView -- the fields both shapes carry
	 *  in common (take_path, take_id, display_name, character/ParentPrimPath, genanim_file, state). */
	void ApplyCommonFields(const TSharedPtr<FJsonObject>& View, const FString& CharacterPrimPathOverride);

	/** Decode a Python state string into ETheatreGenAnimTakeState. Unrecognised -> Unknown + an error
	 *  log naming the take and the unrecognised string (never a silent default). */
	static ETheatreGenAnimTakeState DecodeState(const FString& StateString, const FString& ContextTakePath);

	/** doc 55 3.3 "Bar fill": fills BarSection from the take's current projected state. Called at the
	 *  end of both ApplyFullView and ApplyPartialView. Range precedence: a recorded bake frame range
	 *  (bHasBakeRecord && bHasBakeFrameRange) beats the PF17 prediction, which beats a fixed one-second
	 *  stub when even the prediction has nothing to show (< 2 marks or Solve() failed). ShotStart is
	 *  TakeShotStartFrame in the full view; ApplyPartialView never receives shot_start_frame, so it
	 *  falls back to GetParentShot()->ShotStartFrame there -- bIsFullView says which caller this is,
	 *  rather than guessing from TakeShotStartFrame's value (0.0 is itself a value a real
	 *  shot_start_frame could theoretically hold, so a value-based heuristic could silently mispick). */
	void FillBarSection(bool bIsFullView);

	/** doc 55 3.3 "Prediction inputs": pure straight-line-leg solve over the current Marks, CVar-reading
	 *  only via TheatreNavCornerRounding::ReadSettings -- no navmesh, never authored, never a bake input.
	 *  Resets Prediction to invalid first; only ApplyFullView calls this (ApplyPartialView clears Marks,
	 *  so there is nothing to solve). */
	void ComputePrediction();
};

namespace TheatreGenAnim
{
	/** Scene-root stage path + shot id, exactly the (stage_path, shot) pair every doc 53 S9 handler
	 *  takes. Prefers the LIVE stage actor's RootLayer.FilePath (the ground truth of what is actually
	 *  open) over UTheatreShots::UsdStagePath's cached value, logging a warning if they ever disagree
	 *  rather than silently picking one -- see TheatreGenAnimTake.cpp for why the two are expected to
	 *  always agree today (UTheatreShots::LoadOrCreateShotLayer, the only code that ever overwrote
	 *  UsdStagePath to something other than the scene root, is dead -- never called). */
	THEATRE_API bool GetDispatchContext(const UTheatreShots* Shot, FString& OutStagePath, FString& OutShotId, FString& OutError);

	/**
	 * D8 activation of a baked take (OD1: a dedicated path, NOT UTheatreShots::ActivateTakeForPrim,
	 * which is ActorTakes/CameraTakes-map-scoped and force-saves the shot). Refuses a take that is not
	 * currently projected as FRESH or SolverDrift. OD8: deactivates a conflicting active take on the
	 * same character prim first (SetTakeActiveState(false) + MarkPackageDirty, no force save). Asserts
	 * the take's own shot_start_frame agrees with Shot->ShotStartFrame (doc 53 S11.4: disagreement is an
	 * error, not a silent pick). Refreshes the projection before returning and verifies the take now
	 * reports active; returns false with the discrepancy named if it does not. Game thread.
	 */
	THEATRE_API bool ActivateTake(UTheatreShots* Shot, const FString& TakePrimPath, FString& OutError);

	/**
	 * Synchronous re-query of USD + projection rebuild (also runs the D19/OD4 arc repair whenever any
	 * take/file reports UNREFERENCED, loop-guarded to one repair attempt per slot per refresh -- see
	 * the .cpp). Diffs by GUID against the previous holder contents and broadcasts
	 * UTheatreShots::OnGenAnimTakesChanged once. Logs one summary line
	 * ("refresh: N takes, M changed, K repaired, source=...") the lead validates Phase C from. Game
	 * thread; safe to call at any time a shot is loaded (shot load, a coalesced USD notice, or an
	 * explicit console command all funnel through this one function).
	 */
	THEATRE_API void RefreshProjection(UTheatreShots* Shot);

	/** Shot-load hookup (call from UTheatreShots::OnShotLoad): drops any legacy ETheatreTakeType::
	 *  GenAnimTake entries found in ActorTakes/CameraTakes (D16(14) -- USD wins, logged), clears the
	 *  holder and the per-slot UNREFERENCED-repair-failed budget, subscribes to the stage actor's
	 *  OnPrimChanged (coalesced to one re-query per tick, filtered to "/world/{scope}/takes"), and runs
	 *  an immediate synchronous refresh (source="load"). Not part of the Phase E shared contract --
	 *  additive wiring only Phase C needs. */
	THEATRE_API void OnShotLoaded(UTheatreShots* Shot);

	/** Shot-exit/destroy hookup (call from UTheatreShots::OnShotUnload): unsubscribes the notice,
	 *  cancels any pending coalesced tick, and clears the holder. Not part of the Phase E shared
	 *  contract. */
	THEATRE_API void OnShotUnloaded(UTheatreShots* Shot);

	/**
	 * doc 55 PF4: resolves a timeline selection view back to its owning take by POINTER MATCH against
	 * each live take's own &BarSection address (F-6: address-stable for the take's lifetime), then
	 * confirms View's SectionId equals that take's GUID. A view that matches no live take's address is
	 * NEVER dereferenced -- returns nullptr instead (a stale selection surviving past a take's removal
	 * or a shot swap must be inert, not a dangling read). Game thread.
	 */
	THEATRE_API UTheatreGenAnimTake* FindTakeBySectionView(const UTheatreShots* Shot, const FStructView& View);

	/** Export of the take_path lookup RefreshProjection/ActivateTake already use internally. */
	THEATRE_API UTheatreGenAnimTake* FindTakeByPath(const UTheatreShots* Shot, const FString& TakePath);
}
