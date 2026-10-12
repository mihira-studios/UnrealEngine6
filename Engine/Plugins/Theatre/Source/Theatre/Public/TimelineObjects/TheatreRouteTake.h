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
	/** The hard-state reason (ORPHANED / BODY_CHANGED / ...), empty for a healthy take. */
	FString GetReason() const { return Reason; }
	const TArray<FString>& GetStaleReasons() const { return StaleReasons; }
	const TArray<FString>& GetProblems() const { return Problems; }
	FString GetInputHash() const { return InputHash; }
	FString GetIslandId() const { return IslandId; }
	int32 GetIslandSize() const { return IslandSize; }
	/** is_active as derived by Python (the composed artifact resolves to bake:artifact). Not IsTakeActive(). */
	bool IsActiveDerived() const { return bActiveDerived; }
	FString GetActiveArtifact() const { return ActiveArtifact; }
	bool IsBakeable() const { return bBakeable; }
	/** ORPHANED / SHADOWED / UNREFERENCED / BODY_CHANGED / DUPLICATE_SLOT / INVALID. */
	bool IsHardState() const;
	FString GetDisplayName() const { return GetTakeName().IsNone() ? FString() : GetTakeName().ToString(); }

	bool HasBakeRange() const { return bHasBakeRange; }
	/** get_route_take bake.artifact (absolute, anchored by Python); empty = no bake record. Slice C2a (activation). */
	FString GetBakeArtifactPath() const { return BakeArtifactPath; }
	/** The shot's start frame as get_shot_direction reported it when this take was projected. */
	double GetTakeShotStartFrame() const { return TakeShotStartFrame; }
	const FTheatreRouteSection& GetBarSection() const { return BarSection; }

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
	FString InputHash;
	FString IslandId;
	int32 IslandSize = 0;
	bool bActiveDerived = false;
	FString ActiveArtifact;
	bool bBakeable = false;

	double TakeShotStartFrame = 0.0;
	double TakeFps = 24.0;

	bool bHasBakeRange = false;
	FString BakeArtifactPath;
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

	THEATRE_API UTheatreRouteTake* FindTakeByPath(const UTheatreShots* Shot, const FString& TakePath);

	/**
	 * D8 activation of a Route take's baked artifact onto its character (doc 81 section 2.1, slice C2a). Thin caller of
	 * TheatreCharacterActivation::ActivateArtifact: refuses while a bake runs (except the baker activating the take it
	 * just baked), refreshes the projection, then requires a Character body, a FRESH state, a bake record whose
	 * artifact exists, and a shot-start-frame that agrees with the shot. UTheatreGenAnimBaker::StartRouteBake calls it after
	 * recording a bake (the carve-out above lets the baker activate its own take). Game thread. Console:
	 * Theatre.Route.Take.Activate <take_path>.
	 */
	THEATRE_API bool ActivateTake(UTheatreShots* Shot, const FString& TakePath, FString& OutError);
}
