// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// UTheatreRouteClearanceService - doc 94 slice S7: "two characters came too close", read from what PLAYS.
//
// Owns the close-approach warnings of the current shot's cast (the rule is TheatreRouteClearance, pure). The tracks are the root paths of
// the take each cast member's tray shows (UTheatreRouteEditService::GetChosenTakeForPrim - ONE take per cast member, as Play / Record):
//  - a kept Play simulation (UTheatreGenAnimBaker::GetRoutePreviewRootTrack, in memory), else
//  - the recorded take's baked artifact while it is the active one (querylib.get_route_trajectory, read once per artifact path and
//    cached by it; a re-record is a new path).
// A take that plays neither (never baked and not simulated, not active, a prop / camera) has no track and is not checked.
//
// Warning only: nothing here refuses a recording. The editor feeds the cast (SetCast) and the service refreshes on the next tick when the
// cast, the shot's Route takes or a batch change; OnChanged fires only when the warnings actually differ. The tray's mark cards, the
// viewport alert lines and the Play / Record summary read from here. Game thread only.
// =====================================================================================

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EditorSubsystem.h"

#include "TheatreRouteClearanceService.generated.h"

class UTheatreShots;
struct FTheatreRouteTakeView;

/** One close stretch as one character's card says it (UTheatreRouteClearanceService::BuildRows). */
struct THEATRE_API FTheatreRouteClearanceRow
{
	/** "comes within 52 cm of Manny2 at 3.4 s (m004 -> m005)". */
	FString Text;
	/** The mark whose card carries the row (the mark the character is heading to, or standing on); empty = the span is unknown. */
	FString MarkName;
	FString OtherPrimPath;
	double ClosestCm = 0.0;
	double TimeSeconds = 0.0;
};

/** One close stretch of the shot, for the viewport line and the batch summary. */
struct THEATRE_API FTheatreRouteClearanceAlert
{
	FString PrimA;
	FString PrimB;
	double ClosestCm = 0.0;
	double TimeSeconds = 0.0;
	/** Both characters at the closest frame (UE cm, world): the viewport line joins them. */
	FVector LocationA = FVector::ZeroVector;
	FVector LocationB = FVector::ZeroVector;
};

UCLASS()
class THEATRE_API UTheatreRouteClearanceService : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UTheatreRouteClearanceService* Get();

	/** The warnings changed (new, gone, or different numbers). */
	FSimpleMulticastDelegate OnChanged;

	/** The cast whose takes are checked (slot prims). Refreshes on the next tick. An empty cast clears the warnings. */
	void SetCast(const TArray<FString>& CastPrims);
	/** Re-read on the next tick (a batch finished, a take was recorded). Cheap when nothing changed: recorded tracks are cached by artifact. */
	void RequestRefresh();
	/** Re-read NOW (a batch just ended and its summary needs the answer). Falls back to the next tick when a transaction is open or a bake holds
	 *  the editor (the same gate as every Python read here). */
	void RefreshImmediately();
	/** Leaving choreoGRAPH: forget the cast, the warnings and the cache. */
	void Clear();

	const TArray<FTheatreRouteClearanceAlert>& GetAlerts() const { return Alerts; }

	/**
	 * The rows for PrimPath's cards: every warning it is part of, said from its side. View (the route edit service's view of that prim's
	 * take, or null) supplies the marks' predicted times so the row can name the leg; without them MarkName is empty.
	 */
	TArray<FTheatreRouteClearanceRow> BuildRows(const FString& PrimPath, const FTheatreRouteTakeView* View) const;

	/** One line per warning for the Play / Record summary: "Manny1 and Manny2 come within 52 cm at 3.4 s". Empty = none. */
	TArray<FString> BuildSummaryLines() const;

private:
	struct FTrackEntry
	{
		bool bValid = false;
		int32 FirstFrame = 0;
		TArray<FVector> Locations;
	};

	void QueueRefresh();
	void RefreshNow();
	void BindShot(UTheatreShots* Shot);
	/** The recorded take's track, from the cache or one querylib.get_route_trajectory; null when unreadable (logged once). */
	const FTrackEntry* GetRecordedTrack(UTheatreShots* Shot, const FString& TakePath, const FString& ArtifactPath);
	static FString DisplayName(const FString& PrimPath);

	TArray<FString> Cast;
	TArray<FTheatreRouteClearanceAlert> Alerts;
	/** The alerts as a string: OnChanged fires only when it differs. */
	FString Signature;

	TMap<FString, FTrackEntry> RecordedTracks;
	TWeakObjectPtr<UTheatreShots> BoundShot;
	FDelegateHandle RouteTakesChangedHandle;
	bool bRefreshQueued = false;
};
