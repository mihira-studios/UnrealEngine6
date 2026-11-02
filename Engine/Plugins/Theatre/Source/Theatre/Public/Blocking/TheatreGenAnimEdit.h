// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreGenAnim::Edit - the Phase F mark-edit + undo service (doc 55 section 3.2 / section 6, PF6/PF7).
//
// Every GenAnim mark verb (AddMark/SetMark/RemoveMark/ReorderMarks/SetDisplayName) and take verb
// (CreateTake/DeleteTake) routes through here rather than calling TheatreGenAnim::CallPython directly -
// this is the ONLY place that:
//   (a) refuses while the baker owns the clock (IsLocked, "the whole editor is on fake time"),
//   (b) defers a write to a later tick whenever a transaction is open (GUndo != nullptr || GIsTransacting),
//       because a Python write recorded INSIDE an open transaction would let the USD transactor replay it
//       into the wrong edit target on undo and corrupt the take (doc 55 F-1/F-2 - read those findings before
//       touching this file's deferral logic),
//   (c) records mark edits as a snapshot-based FCommandChange so Ctrl+Z/Ctrl+Y restore the take's marks
//       without ever running a Python write while GIsTransacting.
//
// CreateTake/DeleteTake are NOT undoable in v1 (PF6) - the in-memory edits arc CreateTake authors runs
// outside any transaction (F-1) and Delete's cache-keeping/lay-unload side effects are not a simple
// snapshot restore.
// =====================================================================================

#include "CoreMinimal.h"
#include "EditorSubsystem.h"

#include "TheatreGenAnimEdit.generated.h"

class UTheatreShots;

/** One mark edit. Unset = unchanged. UE conventions: cm, degrees (+ = right), seconds. */
struct THEATRE_API FTheatreGenAnimMarkEdit
{
	TOptional<FVector> LocationUE;
	TOptional<double> HoldSeconds;      // >= 0
	TOptional<double> TravelSeconds;    // > 0; not combinable with bClearTravel
	bool bClearTravel = false;          // blank Travel = natural pace for the gait
	TOptional<FString> Gait;            // "auto" | "walk" | "run" | "sprint"
	TOptional<double> TurnDegrees;      // [-180, 180]

	/** True when every field above is unset/false - nothing for SetMark to change. */
	bool IsEmpty() const;
};

struct THEATRE_API FTheatreGenAnimEditResult
{
	bool bOk = false;
	FString Error;          // non-empty iff !bOk; Python's exception text verbatim when it came from Python
	FString TakePath;       // always the take edited; CreateTake: the new composed take path
	FString MarkName;       // AddMark: the new mark ("m004")
	bool bUndoable = false; // an undo step was recorded (false for no-op edits and for Create/Delete)
	bool bDeferred = false; // ran on a later tick because a transaction was open when submitted
};

DECLARE_DELEGATE_OneParam(FOnTheatreGenAnimEditDone, const FTheatreGenAnimEditResult&);

/** Owns the deferral queue and is the UObject every FTheatreGenAnimSnapshotChange is stored against. */
UCLASS()
class THEATRE_API UTheatreGenAnimEditService : public UEditorSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// queue + ticker are private (.cpp)
};

namespace TheatreGenAnim::Edit
{
	// Game thread only. OnDone fires exactly once, synchronously when the edit can run now, else on a later tick.
	THEATRE_API void CreateTake(UTheatreShots* Shot, const FString& CharacterPrimPath, const FString& DisplayName, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void DeleteTake(UTheatreShots* Shot, const FString& TakePath, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void AddMark(UTheatreShots* Shot, const FString& TakePath, const FVector& LocationUE, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void SetMark(UTheatreShots* Shot, const FString& TakePath, const FString& MarkName, const FTheatreGenAnimMarkEdit& Edit, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void RemoveMark(UTheatreShots* Shot, const FString& TakePath, const FString& MarkName, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void ReorderMarks(UTheatreShots* Shot, const FString& TakePath, const TArray<FString>& NewOrder, FOnTheatreGenAnimEditDone OnDone = {});
	THEATRE_API void SetDisplayName(UTheatreShots* Shot, const FString& TakePath, const FString& DisplayName, FOnTheatreGenAnimEditDone OnDone = {});

	/**
	 * The ONE open-transaction gate for Python writes, exported for the Blocking proposal layer (BA3b). Runs
	 * Work(bWasDeferred) now when no transaction is open (GUndo == nullptr && !GIsTransacting), no bake runs and nothing is
	 * queued ahead of it; otherwise queues it, FIFO with every GenAnim edit, for the core ticker. Same queue as the
	 * GenAnim verbs, so a later submission never overtakes an earlier one. Game thread only. It does NOT refuse during a
	 * bake - callers that must refuse (not wait) check IsLocked() first.
	 */
	THEATRE_API void RunOutsideTransaction(TFunction<void(bool /*bWasDeferred*/)> Work);

	/** True while every GenAnim write must be refused: a bake is running (the whole editor is on fake time). */
	THEATRE_API bool IsLocked(FString* OutWhy = nullptr);
	/** Edits + undo restores waiting for a tick with no open transaction. The card shows "busy" while > 0. */
	THEATRE_API int32 NumPending();
}
