// Copyright 2026 Mihira Visual Labs

// =====================================================================================
// UTheatreRouteTake + TheatreRoute:: projection (doc 75 C1). See the header for the holder / lifecycle rules.
//
// Python is reached through TheatreGenAnim::CallPython (-> UTheatreStatics::TheatreExecutePythonCmdJson), not the
// plain UTheatreStatics::TheatreExecutePythonCmd: the plain variant returns Python's repr() of the result and turns a
// Python exception into an empty string with the exception text dropped (TheatreStatics.h, TheatreExecutePythonCmdJson
// comment). The JSON variant is the same theatre_dispatch path, with the exception text kept and the result decoded
// as JSON. CallPython is generic (cmd + kwargs) despite its namespace.
// =====================================================================================

#include "TimelineObjects/TheatreRouteTake.h"

#include "Blocking/TheatreCharacterActivation.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreRouteKinematic.h"
#include "Blocking/TheatreRouteSit.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Blocking/TheatreUpperBody.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"
#include "Sync/TheatreSyncAccess.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreRouteTake, Log, All);

// =====================================================================================
// UTheatreRouteTake
// =====================================================================================

bool UTheatreRouteTake::IsTakeEmpty()
{
	// "Empty" = nothing to play: no recorded bake range. The marks live in USD (Blocking / atomics), not here.
	return !bHasBakeRange;
}

int32 UTheatreRouteTake::GetTakeLength()
{
	return bHasBakeRange ? (BarSection.EndFrame - BarSection.StartFrame).Value : 0;
}

int32 UTheatreRouteTake::AddSection()
{
	// The one section is the baked range, derived from USD; never created through the base-class mechanism.
	return INDEX_NONE;
}

void UTheatreRouteTake::RemoveSection(int Index)
{
	// Derived, not authored here. No-op.
}

int32 UTheatreRouteTake::GetNumSections()
{
	return bHasBakeRange ? 1 : 0;
}

void UTheatreRouteTake::SetCurrentSectionId(int32 NewSectionId)
{
	// At most one derived section. No-op.
}

FConstStructView UTheatreRouteTake::GetSection(int32 Index) const
{
	if (Index != 0 || !bHasBakeRange)
	{
		return FConstStructView();
	}
	return FConstStructView(FTheatreRouteSection::StaticStruct(), reinterpret_cast<const uint8*>(&BarSection));
}

FStructView UTheatreRouteTake::GetSectionMutable(int32 Index)
{
	if (Index != 0 || !bHasBakeRange)
	{
		return FStructView();
	}
	return FStructView(FTheatreRouteSection::StaticStruct(), reinterpret_cast<uint8*>(&BarSection));
}

void UTheatreRouteTake::BakeTake()
{
	UE_LOG(LogTheatreRouteTake, Warning, TEXT("UTheatreRouteTake::BakeTake() called on %s -- the Route bake is slice C2 (the shot-sim session), not this method; nothing was baked"), *TakePath);
}

void UTheatreRouteTake::Evaluate(FFrameNumber CurrentFrame) const
{
	// As UTheatreAnimTake / UTheatreGenAnimTake: playback is the composed stage's own time.
}

void UTheatreRouteTake::ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const
{
	// C1 acceptance: an unbaked Route take yields NO section (an empty clip lane); a baked one yields its baked range.
	if (bHasBakeRange)
	{
		Fn(BarSection);
	}
}

void UTheatreRouteTake::OnTakeFrameUpdated(FFrameNumber OldFrame, FFrameNumber NewFrame)
{
	if (UTheatreShots* Shot = GetParentShot())
	{
		if (AUsdStageActor* StageActor = Shot->GetUsdStageActor())
		{
			StageActor->SetTime(NewFrame.Value);
		}
	}
}

void UTheatreRouteTake::RemoveAnimationPayload()
{
	// Deleting / evicting a Route take is Blocking's (Q16) and goes through the route atomics; this generic path is
	// never reached (the take is in no ActorTakes / CameraTakes list). Refuse loudly rather than unload something.
	UE_LOG(LogTheatreRouteTake, Warning, TEXT("UTheatreRouteTake::RemoveAnimationPayload() called on %s -- Route takes are Blocking-owned; nothing was unloaded"), *TakePath);
}

const FSlateBrush* UTheatreRouteTake::GetIcon() const
{
	// The Waypoint take's brush: doc 75 X1 keeps it (key renamed) as the Route take's icon once Waypoint is deleted.
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.WaypointTake");
}

FSlateColor UTheatreRouteTake::GetIconColor() const
{
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TakeAnim"));
}

void UTheatreRouteTake::SetTakeActiveState(bool bNewActive)
{
	// Activation is slice C2 (per body, doc 66 section 6.5). Until then an activating call performs no USD write;
	// a deactivating call is bookkeeping only. Python's derived is_active (IsActiveDerived) is the truth either way.
	if (bNewActive)
	{
		UE_LOG(LogTheatreRouteTake, Warning, TEXT("UTheatreRouteTake::SetTakeActiveState(true) called on %s -- Route take activation is slice C2; nothing was activated"), *TakePath);
		return;
	}
	Super::SetTakeActiveState(bNewActive);
}

bool UTheatreRouteTake::IsHardState() const
{
	switch (State)
	{
	case ETheatreRouteTakeState::Orphaned:
	case ETheatreRouteTakeState::Shadowed:
	case ETheatreRouteTakeState::Unreferenced:
	case ETheatreRouteTakeState::BodyChanged:
	case ETheatreRouteTakeState::DuplicateSlot:
		return true;
	case ETheatreRouteTakeState::Invalid:
		return !bReadable; // a rule-broken take is readable and editable; only a malformed one is hard
	default:
		return false;
	}
}

ETheatreRouteTakeState UTheatreRouteTake::DecodeState(const FString& InState, const FString& ContextTakePath)
{
	if (InState == TEXT("NEVER_BAKED")) return ETheatreRouteTakeState::NeverBaked;
	if (InState == TEXT("MISSING_ARTIFACT")) return ETheatreRouteTakeState::MissingArtifact;
	if (InState == TEXT("UNVERIFIED")) return ETheatreRouteTakeState::Unverified;
	if (InState == TEXT("STALE")) return ETheatreRouteTakeState::Stale;
	if (InState == TEXT("FRESH")) return ETheatreRouteTakeState::Fresh;
	if (InState == TEXT("INVALID")) return ETheatreRouteTakeState::Invalid;
	if (InState == TEXT("ORPHANED")) return ETheatreRouteTakeState::Orphaned;
	if (InState == TEXT("SHADOWED")) return ETheatreRouteTakeState::Shadowed;
	if (InState == TEXT("UNREFERENCED")) return ETheatreRouteTakeState::Unreferenced;
	if (InState == TEXT("BODY_CHANGED")) return ETheatreRouteTakeState::BodyChanged;
	if (InState == TEXT("DUPLICATE_SLOT")) return ETheatreRouteTakeState::DuplicateSlot;
	UE_LOG(LogTheatreRouteTake, Error, TEXT("%s: unrecognised Route take state string '%s' -- projecting Unknown"), *ContextTakePath, *InState);
	return ETheatreRouteTakeState::Unknown;
}

ETheatreRouteBody UTheatreRouteTake::DecodeBody(const FString& InBody, const FString& ContextTakePath)
{
	if (InBody == TEXT("character")) return ETheatreRouteBody::Character;
	if (InBody == TEXT("prop")) return ETheatreRouteBody::Prop;
	if (InBody == TEXT("camera")) return ETheatreRouteBody::Camera;
	if (InBody.IsEmpty())
	{
		// A hard-state take (UNREFERENCED, ORPHANED, ...) has no derivable body; the refresh's hard-state warning names it.
		return ETheatreRouteBody::Unknown;
	}
	UE_LOG(LogTheatreRouteTake, Error, TEXT("%s: unrecognised Route take body '%s' -- projecting Unknown"), *ContextTakePath, *InBody);
	return ETheatreRouteBody::Unknown;
}

namespace TheatreRoutePrivate
{
	static void ReadStringArray(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, TArray<FString>& Out)
	{
		Out.Reset();
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Object->TryGetArrayField(Field, Values) && Values)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Values)
			{
				if (!Value.IsValid())
				{
					continue;
				}
				// Problems may be strings or small objects; keep a readable string either way.
				FString AsString;
				if (Value->TryGetString(AsString))
				{
					Out.Add(AsString);
				}
				else if (const TSharedPtr<FJsonObject>* AsObject = nullptr; Value->TryGetObject(AsObject) && AsObject)
				{
					// "text" when the object has one; else theatre_py's problem shape {code, detail, ...} as "CODE: detail" (doc 95: the
					// Play / Record skip sentence names it - TheatreRouteButtons::NotBakeableReason).
					FString Text, Code, Detail;
					(*AsObject)->TryGetStringField(TEXT("code"), Code);
					(*AsObject)->TryGetStringField(TEXT("detail"), Detail);
					if ((*AsObject)->TryGetStringField(TEXT("text"), Text))
					{
						Out.Add(Text);
					}
					else if (!Code.IsEmpty() || !Detail.IsEmpty())
					{
						Out.Add(Code.IsEmpty() ? Detail : Detail.IsEmpty() ? Code : FString::Printf(TEXT("%s: %s"), *Code, *Detail));
					}
					else
					{
						Out.Add(FString(TEXT("<object>")));
					}
				}
			}
		}
	}

	static FString ReadStringOrEmpty(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		FString Value;
		// A JSON null (e.g. input_hash None) reads as empty.
		Object->TryGetStringField(Field, Value);
		return Value;
	}
}

void UTheatreRouteTake::ApplySummary(const TSharedPtr<FJsonObject>& Summary, double ShotStartFrame, double Fps)
{
	using namespace TheatreRoutePrivate;

	TakePath = ReadStringOrEmpty(Summary, TEXT("take_path"));
	TakeId = ReadStringOrEmpty(Summary, TEXT("take_id"));
	if (TakeId.IsEmpty() || !FGuid::Parse(TakeId, TakeGuid))
	{
		TakeGuid.Invalidate();
	}
	SlotKey = ReadStringOrEmpty(Summary, TEXT("slot_key"));
	BodyString = ReadStringOrEmpty(Summary, TEXT("body"));
	Body = DecodeBody(BodyString, TakePath);
	StateString = ReadStringOrEmpty(Summary, TEXT("state"));
	State = DecodeState(StateString, TakePath);
	bSolverDriftBakeCodeChanged = false; // SolverDrift is re-derived after every summary (RefreshProjection)
	Reason = ReadStringOrEmpty(Summary, TEXT("reason"));
	ReadStringArray(Summary, TEXT("stale_reasons"), StaleReasons);
	ReadStringArray(Summary, TEXT("problems"), Problems);
	// Doc 94 S6 / 6.3 rule 1: what this take waits for, as prims (get_shot_direction's per-take depends_on, DepEdge.as_dict).
	DependsOnPrims.Reset();
	{
		const TArray<TSharedPtr<FJsonValue>>* Edges = nullptr;
		if (Summary->TryGetArrayField(TEXT("depends_on"), Edges) && Edges)
		{
			const FString OwnPrim = ReadStringOrEmpty(Summary, TEXT("prim_path"));
			for (const TSharedPtr<FJsonValue>& Edge : *Edges)
			{
				const TSharedPtr<FJsonObject>* EdgeObj = nullptr;
				FString ToPrim;
				if (Edge.IsValid() && Edge->TryGetObject(EdgeObj) && EdgeObj && (*EdgeObj)->TryGetStringField(TEXT("to_prim"), ToPrim)
					&& !ToPrim.IsEmpty() && ToPrim != OwnPrim)
				{
					DependsOnPrims.AddUnique(ToPrim);
				}
			}
		}
	}
	// Doc 99 H6: a held prop take's holds (take_summary `held_by`); absent (an older summary) = not held.
	HeldBy.Reset();
	{
		const TArray<TSharedPtr<FJsonValue>>* Holds = nullptr;
		if (Summary->TryGetArrayField(TEXT("held_by"), Holds) && Holds)
		{
			for (const TSharedPtr<FJsonValue>& HoldValue : *Holds)
			{
				const TSharedPtr<FJsonObject>* HoldObj = nullptr;
				if (HoldValue.IsValid() && HoldValue->TryGetObject(HoldObj) && HoldObj && HoldObj->IsValid())
				{
					FTheatreRouteTakeHeldBy& Entry = HeldBy.AddDefaulted_GetRef();
					Entry.Hold = ReadStringOrEmpty(*HoldObj, TEXT("hold"));
					Entry.Holder = ReadStringOrEmpty(*HoldObj, TEXT("holder"));
					Entry.Joint = ReadStringOrEmpty(*HoldObj, TEXT("joint"));
				}
			}
		}
	}
	InputHash = ReadStringOrEmpty(Summary, TEXT("input_hash"));
	IslandId = ReadStringOrEmpty(Summary, TEXT("island_id"));
	double IslandSizeNumber = 0.0;
	IslandSize = Summary->TryGetNumberField(TEXT("island_size"), IslandSizeNumber) ? static_cast<int32>(IslandSizeNumber) : 0;
	bActiveDerived = false;
	Summary->TryGetBoolField(TEXT("is_active"), bActiveDerived);
	ActiveArtifact = ReadStringOrEmpty(Summary, TEXT("active_artifact"));
	bBakeable = false;
	Summary->TryGetBoolField(TEXT("bakeable"), bBakeable);
	// Absent (an older summary) = unreadable: the old meaning of INVALID, never a guess that a take is editable.
	bReadable = false;
	Summary->TryGetBoolField(TEXT("readable"), bReadable);
	// The take-choice fallback (TheatreRouteChoice::Pick): the newest unrecorded take. Both absent (an older summary): every take reads
	// unrecorded with no order, and Pick's fallback is the first readable take exactly as before.
	bRecordedSummary = false;
	Summary->TryGetBoolField(TEXT("recorded"), bRecordedSummary);
	{
		double OrderNumber = 0.0;
		AuthoredOrder = Summary->TryGetNumberField(TEXT("authored_order"), OrderNumber) && OrderNumber >= 0.0
			? static_cast<int32>(OrderNumber) : INDEX_NONE;
	}

	SetTakeName(FName(*ReadStringOrEmpty(Summary, TEXT("display_name"))));
	SetParentPrimPath(ReadStringOrEmpty(Summary, TEXT("prim_path")));
	SetIsCamera(Body == ETheatreRouteBody::Camera);
	SetTakeType(ETheatreTakeType::RouteTake);
	// Bookkeeping mirror of Python's derived is_active (no USD write; SetTakeActiveState(true) is refused until C2).
	bIsTakeActive = bActiveDerived;

	TakeShotStartFrame = ShotStartFrame;
	TakeFps = Fps > 0.0 ? Fps : 24.0;

	// Cleared on every summary; ApplyBakeRecord sets it again for a take that has a record.
	bHasBakeRange = false;
	BakeArtifactPath.Reset();
	SetBaked(false);
	FillBarSection();
}

void UTheatreRouteTake::ApplyBakeRecord(const TSharedPtr<FJsonObject>& Bake)
{
	bHasBakeRange = false;
	BakeArtifactPath.Reset();
	BakeSolverFingerprint.Reset();
	if (Bake.IsValid())
	{
		BakeArtifactPath = TheatreRoutePrivate::ReadStringOrEmpty(Bake, TEXT("artifact"));
		BakeSolverFingerprint = TheatreRoutePrivate::ReadStringOrEmpty(Bake, TEXT("solver_fingerprint"));
		double Start = 0.0, End = 0.0;
		if (Bake->TryGetNumberField(TEXT("start_frame"), Start) && Bake->TryGetNumberField(TEXT("end_frame"), End) && End >= Start)
		{
			BarSection.StartFrame = FFrameNumber(FMath::RoundToInt32(Start));
			BarSection.EndFrame = FFrameNumber(FMath::RoundToInt32(End));
			bHasBakeRange = true;
		}
		else
		{
			UE_LOG(LogTheatreRouteTake, Warning, TEXT("%s: the bake record carries no usable start_frame / end_frame -- no clip shown"), *TakePath);
		}
	}
	SetBaked(bHasBakeRange);
	FillBarSection();
}

void UTheatreRouteTake::ApplySolverDrift(bool bDrift, bool bBakeCodeChanged, const FString& DriftReason)
{
	if (!bDrift || State != ETheatreRouteTakeState::Fresh)
	{
		return;
	}
	State = ETheatreRouteTakeState::SolverDrift;
	StateString = TEXT("SOLVER_DRIFT");
	Reason = DriftReason;
	bSolverDriftBakeCodeChanged = bBakeCodeChanged;
	FillBarSection();
}

FString UTheatreRouteTake::GetBadgeText() const
{
	if (State == ETheatreRouteTakeState::SolverDrift)
	{
		return bSolverDriftBakeCodeChanged ? TEXT("BAKE CODE CHANGED") : TEXT("SOLVER CHANGED");
	}
	return StateString;
}

void UTheatreRouteTake::FillBarSection()
{
	BarSection.SectionId = TakeGuid;
	BarSection.Name = GetTakeName();
	BarSection.State = State;
	BarSection.bActive = bActiveDerived;
	BarSection.SlotKey = SlotKey;
	if (bHasBakeRange)
	{
		// Inclusive end frame, as FTheatreGenAnimSection.
		BarSection.SectionLength = static_cast<float>((BarSection.EndFrame.Value - BarSection.StartFrame.Value + 1) / TakeFps);
	}
	else
	{
		BarSection.StartFrame = FFrameNumber(0);
		BarSection.EndFrame = FFrameNumber(0);
		BarSection.SectionLength = 0.0f;
	}
}

// =====================================================================================
// TheatreRoute:: projection
// =====================================================================================

namespace TheatreRoute
{
	/** Per-shot notice subscription / coalesced refresh. Same shape and lifetime rule as GenAnim's FShotGenAnimRuntime. */
	struct FShotRouteRuntime
	{
		FDelegateHandle PrimChangedHandle;
		TWeakObjectPtr<AUsdStageActor> BoundStageActor;
		FTSTicker::FDelegateHandle CoalesceTickHandle;
		bool bRefreshPending = false;
		/** DeferRefresh: a Record batch owes this shot ONE refresh (FlushDeferredRefreshes); notice-driven refreshes wait for it. */
		bool bRefreshDeferred = false;
	};
	static TMap<UTheatreShots*, FShotRouteRuntime> GRouteShotRuntime;

	/** Bumped by every successful RefreshProjection. A coalesced notice-driven refresh that was scheduled BEFORE another
	 *  refresh completed reads nothing that refresh did not (it reads USD, which only moved earlier), so it is skipped:
	 *  an explicit refresh right after a write (the manual Route editor) no longer costs a second get_shot_direction. */
	static uint32 GRouteRefreshSerial = 0;

	/** `.../sequences/{seq}/{seq}_scene.usda` -> {seq}: /world/{scope} IS /world/{seq} (the GenAnim invariant). */
	static FString RouteScopeFromStagePath(const FString& StagePath)
	{
		return FPaths::GetCleanFilename(FPaths::GetPath(StagePath));
	}

	/** States whose take may carry a per-take bake record (anything but NEVER_BAKED and the hard states). */
	static bool MayHaveBakeRecord(const UTheatreRouteTake& Take)
	{
		const ETheatreRouteTakeState State = Take.GetRouteState();
		return State == ETheatreRouteTakeState::MissingArtifact || State == ETheatreRouteTakeState::Unverified
			|| State == ETheatreRouteTakeState::Stale || State == ETheatreRouteTakeState::Fresh;
	}

	/** True when a get_route_take `bake` record has a timings row naming the clip a beat played (doc 84). */
	static bool RecordNamesAClip(const TSharedPtr<FJsonObject>& Bake)
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Bake.IsValid() || !Bake->TryGetArrayField(TEXT("timings"), Rows) || !Rows)
		{
			return false;
		}
		for (const TSharedPtr<FJsonValue>& Row : *Rows)
		{
			const TSharedPtr<FJsonObject>* RowObj = nullptr;
			FString Clip;
			if (Row.IsValid() && Row->TryGetObject(RowObj) && RowObj && (*RowObj)->TryGetStringField(TEXT("clip"), Clip) && !Clip.IsEmpty())
			{
				return true;
			}
		}
		return false;
	}

	bool RefreshProjection(UTheatreShots* Shot)
	{
		if (!Shot)
		{
			return false;
		}
		FString StagePath, ShotId, ContextError;
		if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, ContextError))
		{
			UE_LOG(LogTheatreRouteTake, Error, TEXT("route refresh: %s"), *ContextError);
			return false;
		}

		// ONE read of the shot's direction (doc 66 section 5 step 3). sitOn S1 (2026-11-11): a take that sits needs its seat heights
		// (R67-1, `probed`) or it reads UNVERIFIED. The read carries the heights remembered for the shot; after it, every seat a take is
		// MISSING or was given is probed afresh (TheatreRouteSit::ProbePlaces, against each anchor only - traces, no Python) and the
		// direction is read ONCE more only when the fresh heights differ (a moved / swept bench). The fresh heights are remembered, so every
		// other route read (the tray, the bake's snapshot, Play / Record) hashes the same ones. A shot without sits: one read, as before.
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		const TSharedPtr<FJsonObject> Remembered = TheatreRouteSit::RememberedProbed(StagePath, ShotId);
		TheatreRouteSit::AddProbedKwarg(*Kwargs, StagePath, ShotId);
		TSharedPtr<FJsonValue> Result;
		const TSharedPtr<FJsonObject>* View = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		auto ReadDirection = [&]() -> bool
		{
			FString Error;
			if (!TheatreGenAnim::CallPython(TEXT("querylib.get_shot_direction"), Kwargs, Result, Error))
			{
				UE_LOG(LogTheatreRouteTake, Error, TEXT("route refresh: querylib.get_shot_direction failed: %s -- projection left as it was"), *Error);
				return false;
			}
			View = nullptr;
			if (!Result.IsValid() || !Result->TryGetObject(View) || !View)
			{
				UE_LOG(LogTheatreRouteTake, Error, TEXT("route refresh: querylib.get_shot_direction did not return an object -- projection left as it was"));
				return false;
			}
			Entries = nullptr;
			if (!(*View)->TryGetArrayField(TEXT("takes"), Entries) || !Entries)
			{
				UE_LOG(LogTheatreRouteTake, Error, TEXT("route refresh: get_shot_direction returned no 'takes' array -- projection left as it was"));
				return false;
			}
			return true;
		};
		if (!ReadDirection())
		{
			return false;
		}
		{
			// The seats to (re)probe: what a take is missing + what was remembered (a remembered seat may have moved since).
			TMap<FString, TSet<int32>> Wanted;
			for (const TSharedPtr<FJsonValue>& Entry : *Entries)
			{
				const TSharedPtr<FJsonObject>* Summary = nullptr;
				const TArray<TSharedPtr<FJsonValue>>* Missing = nullptr;
				if (Entry.IsValid() && Entry->TryGetObject(Summary) && Summary && (*Summary)->TryGetArrayField(TEXT("missing_probes"), Missing) && Missing)
				{
					TheatreRouteSit::CollectMissingProbes(*Missing, Wanted);
				}
			}
			if (Remembered.IsValid())
			{
				for (const TPair<FString, TSharedPtr<FJsonValue>>& Place : Remembered->Values)
				{
					const TSharedPtr<FJsonObject> Row = Place.Value.IsValid() ? Place.Value->AsObject() : nullptr;
					if (!Row.IsValid())
					{
						continue;
					}
					for (const TPair<FString, TSharedPtr<FJsonValue>>& Slot : Row->Values)
					{
						Wanted.FindOrAdd(Place.Key).Add(FCString::Atoi(*Slot.Key));
					}
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Places = nullptr;
			if (Wanted.Num() == 0)
			{
				TheatreRouteSit::RememberProbed(StagePath, ShotId, nullptr); // nothing sits here: nothing to add to other reads
			}
			else if ((*View)->TryGetArrayField(TEXT("places"), Places) && Places)
			{
				TArray<TheatreRouteSit::FSeatProbe> Probes;
				const TSharedRef<FJsonObject> Probed = TheatreRouteSit::ProbePlaces(Shot->GetUsdStageActor(), *Places, Wanted, Probes);
				for (const TheatreRouteSit::FSeatProbe& P : Probes)
				{
					UE_LOG(LogTheatreRouteTake, Log, TEXT("route refresh: seat probe place %s slot %d (anchor %s): %s"), *P.PlaceName, P.Slot, *P.AnchorPath,
						P.bHit ? *FString::Printf(TEXT("seat top Z %.2f"), P.SeatZ) : *P.Why);
				}
				if (!TheatreRouteSit::SameProbed(Remembered, Probed))
				{
					if (Probed->Values.Num() > 0)
					{
						Kwargs->SetObjectField(TEXT("probed"), Probed);
					}
					else
					{
						Kwargs->RemoveField(TEXT("probed"));
					}
					if (!ReadDirection())
					{
						return false;
					}
				}
				TheatreRouteSit::RememberProbed(StagePath, ShotId, Probed);
			}
		}

		// Arc repair (2026-10-12). create_route_take / create_place author the edits-layer arcs IN MEMORY and never save
		// them; Python's contract is that the shot loader re-adds them (stagelib.ensure_route_arcs / ensure_direction_arc,
		// both idempotent, in memory, never saving). Nothing called them, so after a relaunch every Route take read
		// UNREFERENCED. Same shape as the GenAnim projection's ensure_gen_anim_arcs repair: one attempt per refresh, then
		// ONE re-read. A take still UNREFERENCED after it (a conflicting arc) stays a hard state; the repair adds nothing
		// then, so it raises no notice and cannot loop.
		bool bAnyUnreferenced = false;
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject>* Summary = nullptr;
			FString State;
			if (Entry.IsValid() && Entry->TryGetObject(Summary) && Summary && (*Summary)->TryGetStringField(TEXT("state"), State)
				&& State == TEXT("UNREFERENCED"))
			{
				bAnyUnreferenced = true;
				break;
			}
		}
		if (bAnyUnreferenced)
		{
			for (const TCHAR* RepairCmd : { TEXT("stagelib.ensure_direction_arc"), TEXT("stagelib.ensure_route_arcs") })
			{
				TSharedPtr<FJsonValue> RepairResult;
				FString RepairError;
				if (!TheatreGenAnim::CallPython(RepairCmd, Kwargs, RepairResult, RepairError))
				{
					UE_LOG(LogTheatreRouteTake, Error, TEXT("route refresh: %s failed: %s"), RepairCmd, *RepairError);
					continue;
				}
				// ensure_route_arcs: "added" = [slotKey]; ensure_direction_arc: "added" = bool (+ "status").
				const TSharedPtr<FJsonObject>* RepairObj = nullptr;
				if (!RepairResult.IsValid() || !RepairResult->TryGetObject(RepairObj) || !RepairObj)
				{
					continue;
				}
				const TArray<TSharedPtr<FJsonValue>>* Added = nullptr;
				bool bAdded = false;
				if ((*RepairObj)->TryGetArrayField(TEXT("added"), Added) && Added)
				{
					for (const TSharedPtr<FJsonValue>& A : *Added)
					{
						UE_LOG(LogTheatreRouteTake, Warning, TEXT("route refresh: repaired missing take arc for slot '%s' (%s)"), *A->AsString(), RepairCmd);
					}
				}
				else if ((*RepairObj)->TryGetBoolField(TEXT("added"), bAdded) && bAdded)
				{
					UE_LOG(LogTheatreRouteTake, Warning, TEXT("route refresh: repaired the missing _direction arc (%s)"), RepairCmd);
				}
			}
			if (!ReadDirection())
			{
				return false;
			}
		}
		double ShotStartFrame = Shot->ShotStartFrame.Value;
		(*View)->TryGetNumberField(TEXT("shot_start_frame"), ShotStartFrame);
		double Fps = 24.0;
		(*View)->TryGetNumberField(TEXT("fps"), Fps);

		TMap<FGuid, TObjectPtr<UTheatreRouteTake>> Rebuilt;
		int32 NumHard = 0, NumBaked = 0, NumSkipped = 0, NumDrifted = 0;
		// Computed at most once per refresh, lazily (it walks every Theatre.Nav.* / Theatre.GenAnim.* CVar) - the GenAnim projection's rule.
		FString CurrentFingerprint;
		bool bHaveCurrentFingerprint = false;
		FString CurrentFingerprintWithClips; // the same + the beat clip list part, for takes that baked a clip
		bool bHaveCurrentFingerprintWithClips = false;
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject>* Summary = nullptr;
			if (!Entry.IsValid() || !Entry->TryGetObject(Summary) || !Summary)
			{
				++NumSkipped;
				continue;
			}
			FString TakeIdString;
			(*Summary)->TryGetStringField(TEXT("take_id"), TakeIdString);
			FGuid Guid;
			if (!FGuid::Parse(TakeIdString, Guid))
			{
				FString EntryPath;
				(*Summary)->TryGetStringField(TEXT("take_path"), EntryPath);
				UE_LOG(LogTheatreRouteTake, Error, TEXT("route refresh: take %s has takeId '%s', not a GUID -- not projected"), *EntryPath, *TakeIdString);
				++NumSkipped;
				continue;
			}
			if (Rebuilt.Contains(Guid))
			{
				UE_LOG(LogTheatreRouteTake, Error, TEXT("route refresh: takeId %s appears twice in get_shot_direction's takes -- keeping the first"), *TakeIdString);
				++NumSkipped;
				continue;
			}
			// Reuse the UObject for a GUID already held (identity survives a refresh; the bar section stays address-stable).
			TObjectPtr<UTheatreRouteTake> Take = Shot->RouteTakes.FindRef(Guid);
			if (!Take)
			{
				Take = NewObject<UTheatreRouteTake>(Shot, NAME_None, RF_Transient);
			}
			Take->SetParentShot(Shot);
			Take->ApplySummary(*Summary, ShotStartFrame, Fps);
			if (Take->IsHardState())
			{
				++NumHard;
				UE_LOG(LogTheatreRouteTake, Warning, TEXT("route refresh: %s (prim %s) is %s: %s"),
					*Take->GetTakePath(), *Take->GetRoutePrimPath(), *Take->GetStateString(), *Take->GetReason());
			}
			else if (MayHaveBakeRecord(*Take))
			{
				// get_shot_direction's take summary carries no per-take bake frame range; get_route_take does
				// (bake.start_frame / end_frame). Only for takes that can have a record, so an unbaked shot stays ONE call.
				const TSharedRef<FJsonObject> GetKwargs = MakeShared<FJsonObject>();
				GetKwargs->SetStringField(TEXT("stage_path"), StagePath);
				GetKwargs->SetStringField(TEXT("shot"), ShotId);
				GetKwargs->SetStringField(TEXT("take_path"), Take->GetTakePath());
				TheatreRouteSit::AddProbedKwarg(*GetKwargs, StagePath, ShotId); // sitOn S1: the heights just probed (nothing without sits)
				TSharedPtr<FJsonValue> TakeResult;
				FString TakeError;
				const TSharedPtr<FJsonObject>* TakeView = nullptr;
				if (TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), GetKwargs, TakeResult, TakeError)
					&& TakeResult.IsValid() && TakeResult->TryGetObject(TakeView) && TakeView)
				{
					const TSharedPtr<FJsonObject>* Bake = nullptr;
					Take->ApplyBakeRecord(((*TakeView)->TryGetObjectField(TEXT("bake"), Bake) && Bake) ? *Bake : TSharedPtr<FJsonObject>());
					// Out of date when the bake code or settings changed: the GenAnim projection's rule (TheatreGenAnim::CompareSolverFingerprints)
					// against the fingerprint a Route bake would record now. Python's FRESH only means "the inputs did not change".
					FString KinematicFingerprint;
					if (Take->GetRouteState() == ETheatreRouteTakeState::Fresh && !Take->GetBakeSolverFingerprint().IsEmpty()
						&& (Take->GetBody() == ETheatreRouteBody::Prop || Take->GetBody() == ETheatreRouteBody::Camera))
					{
						// Doc 93 K6: a prop / camera take is recorded KINEMATICALLY (theatre_py _route_kinematic), so it is out of date
						// against the kinematic fingerprint get_route_take reports - the same one rule, never the character Route one
						// (which would read every such take "BAKE CODE CHANGED").
						(*TakeView)->TryGetStringField(TEXT("kinematic_fingerprint"), KinematicFingerprint);
						const TheatreGenAnim::FSolverDrift Drift = TheatreGenAnim::CompareSolverFingerprints(Take->GetBakeSolverFingerprint(),
							KinematicFingerprint.IsEmpty() ? FString(TEXT("code=(kinematic fingerprint missing from get_route_take)")) : KinematicFingerprint);
						Take->ApplySolverDrift(Drift.bDrift, Drift.bBakeCodeChanged, Drift.Reason);
						NumDrifted += Drift.bDrift ? 1 : 0;
					}
					else if (Take->GetRouteState() == ETheatreRouteTakeState::Fresh && !Take->GetBakeSolverFingerprint().IsEmpty())
					{
						// 2026-10-13: a take that baked a clip is compared against the fingerprint WITH the beat clip list, so editing
						// Content/Direction/beat_clips.json reads it out of date (reason "beat_clips.json"). "Baked a clip" = its record's
						// fingerprint carries the list (bakes from this build on) OR a timings row names a clip (a look-around baked
						// before this build: no list hash was recorded, so it reads out of date ONCE, until re-baked).
						const bool bWithClipList = TheatreGenAnim::RouteFingerprintHasBeatClipList(Take->GetBakeSolverFingerprint())
							|| RecordNamesAClip(Bake ? *Bake : TSharedPtr<FJsonObject>());
						FString& Current = bWithClipList ? CurrentFingerprintWithClips : CurrentFingerprint;
						bool& bHave = bWithClipList ? bHaveCurrentFingerprintWithClips : bHaveCurrentFingerprint;
						if (!bHave)
						{
							Current = TheatreGenAnim::ComputeRouteSolverFingerprint(bWithClipList);
							bHave = true;
						}
						// Slice X5: a take that played a traversal also carries the traversal clip list's hash (an edit of the list's
						// "events" reads it out of date) and its per-mark traversal decisions. A decision cannot be re-derived here without a
						// navmesh solve, so the recorded ones are compared against themselves: a FLIP (e.g. the obstacle moved) is caught by
						// the next planner run - the bake's BEGIN line - not by this badge. A take without either part takes the branch above.
						const bool bWithTraversalClips = TheatreGenAnim::RouteFingerprintHasTraversalClips(Take->GetBakeSolverFingerprint());
						const TArray<FString> RecordedDecisions = TheatreGenAnim::RouteFingerprintTraversalDecisions(Take->GetBakeSolverFingerprint());
						const FString CurrentWithTraversals = (bWithTraversalClips || RecordedDecisions.Num() > 0)
							? TheatreGenAnim::ComputeRouteSolverFingerprintWithTraversals(bWithClipList, bWithTraversalClips, RecordedDecisions) : Current;
						// Doc 94 6.2: a take that baked an "Arrive with" mark carries ";sync=" (a CODE key): compare against the current sync
						// version, so bumping GRouteSyncCodeVersion reads exactly those takes "BAKE CODE CHANGED". Unsynced: unchanged.
						// Doc 95 C4: a take that baked a paired beat carries ";pair=...;pairs=<md5>" (pair = CODE key, pairs = the catalogue,
						// a settings key) - compared against the current code version and catalogue hash. Unpaired: unchanged.
						// Doc 95 "As built (get-up)": a victim that baked its get-up carries ";getup=" (a CODE key), last. Stays down: unchanged.
						// Doc 103: a take that baked a pre-shot start / turn on arrival carries ";stride=" (a CODE key), last. Others: unchanged.
						FString CurrentFull = TheatreGenAnim::WithRouteStridePart(TheatreGenAnim::WithRouteGetUpPart(TheatreGenAnim::WithRoutePairsPart(TheatreGenAnim::WithRouteSyncPart(CurrentWithTraversals,
							TheatreGenAnim::RouteFingerprintHasSync(Take->GetBakeSolverFingerprint())),
							TheatreGenAnim::RouteFingerprintHasPairs(Take->GetBakeSolverFingerprint())),
							TheatreGenAnim::RouteFingerprintHasGetUp(Take->GetBakeSolverFingerprint())),
							TheatreGenAnim::RouteFingerprintHasStride(Take->GetBakeSolverFingerprint()));
						// Doc 108 stream C: ";upper=...;upperclips=<md5>" is appended when the TAKE has upper-body items or a perform beat
						// (not only when the record carries it), so a record made by a build that ignored them (no "upper" code key) reads
						// BAKE CODE CHANGED, and an edit of the clips it resolves reads SOLVER CHANGED (upperclips). Others: unchanged.
						{
							const TArray<TSharedPtr<FJsonValue>>* UpperValues = nullptr;
							const TArray<TSharedPtr<FJsonValue>>* WeaponValues = nullptr;
							const TArray<TSharedPtr<FJsonValue>>* MarkValues = nullptr;
							(*TakeView)->TryGetArrayField(TEXT("upper"), UpperValues);
							(*TakeView)->TryGetArrayField(TEXT("upper_weapon"), WeaponValues);
							static const TArray<TSharedPtr<FJsonValue>> NoMarks;
							TheatreUpperBody::FClipRefs UpperRefs;
							FString UpperError;
							if (!TheatreUpperBody::CollectClipRefs(UpperValues, (*TakeView)->TryGetArrayField(TEXT("marks"), MarkValues) && MarkValues ? *MarkValues : NoMarks,
								WeaponValues, UpperRefs, UpperError))
							{
								UE_LOG(LogTheatreRouteTake, Warning, TEXT("route refresh: %s: the upper-body items cannot be read for the out-of-date check (%s)"), *Take->GetTakePath(), *UpperError);
								CurrentFull = TheatreGenAnim::WithRouteUpperPart(CurrentFull, true, TEXT("unreadable"));
							}
							else if (UpperRefs.HasAny())
							{
								CurrentFull = TheatreGenAnim::WithRouteUpperPart(CurrentFull, true, TheatreUpperBody::UpperClipsHash(UpperRefs));
							}
						}
						// Fall v1 (2026-11-11): a take that baked a fall carries ";fall=" (a CODE key), LAST - after the upper part, the
						// baker's order. Every other take: unchanged.
						CurrentFull = TheatreGenAnim::WithRouteFallPart(CurrentFull, TheatreGenAnim::RouteFingerprintHasFall(Take->GetBakeSolverFingerprint()));
						// 2026-11-11: a take that baked a vault / hurdle over a lower far side carries ";vaultdrop=" (a CODE key), LAST - after
						// the fall part, the baker's order. Every other take: unchanged.
						CurrentFull = TheatreGenAnim::WithRouteVaultDropPart(CurrentFull, TheatreGenAnim::RouteFingerprintHasVaultDrop(Take->GetBakeSolverFingerprint()));
						// sitOn S3 (2026-11-11): a take that baked a sit carries ";sit=<code>|pw=<engine edit>|clips=<bench catalogue md5>" (a CODE
						// key), LAST - after the vault-then-drop part, the baker's order; recomputed from the CURRENT catalogue, so editing the
						// bench clips reads the take out of date. Every other take: unchanged.
						const bool bSat = TheatreGenAnim::RouteFingerprintHasSit(Take->GetBakeSolverFingerprint());
						CurrentFull = TheatreGenAnim::WithRouteSitPart(CurrentFull, bSat, bSat ? TheatreRouteSit::CurrentSitFingerprintValue() : FString());
						// Doc 129 ("Loosen a group"): a take that CARRIES a Loose value (its view's "loose" object, omitted when it has none)
						// carries ";loose=" (a CODE key), OUTERMOST - after the sit part, the baker's order. Read from the TAKE, as the upper
						// part: a recorded take that gains its first value shows the code key appearing (beside its INPUT_CHANGED). Others:
						// unchanged.
						CurrentFull = TheatreGenAnim::WithRouteLoosePart(CurrentFull, TheatreRouteTiming::TakeCarriesLoose(*TakeView));
						// B5 (2026-12-14): a converted character's take carries ";rig=" (a CODE key), OUTERMOST - after the loose part, the
						// baker's order. Read from the RECORD, as the fall part: a converted take could not be recorded before the key
						// existed. Kit-Manny takes: unchanged.
						CurrentFull = TheatreGenAnim::WithRouteRigPart(CurrentFull, TheatreGenAnim::RouteFingerprintHasRig(Take->GetBakeSolverFingerprint()));
						const TheatreGenAnim::FSolverDrift Drift = TheatreGenAnim::CompareSolverFingerprints(Take->GetBakeSolverFingerprint(), CurrentFull);
						Take->ApplySolverDrift(Drift.bDrift, Drift.bBakeCodeChanged, Drift.Reason);
						NumDrifted += Drift.bDrift ? 1 : 0;
					}
				}
				else
				{
					UE_LOG(LogTheatreRouteTake, Warning, TEXT("route refresh: get_route_take for %s failed (%s) -- no clip shown"), *Take->GetTakePath(), *TakeError);
				}
			}
			NumBaked += Take->HasBakeRange() ? 1 : 0;
			Rebuilt.Add(Guid, Take);
		}

		Shot->RouteTakes = MoveTemp(Rebuilt);
		UE_LOG(LogTheatreRouteTake, Log, TEXT("route refresh: %d takes, %d hard-state, %d baked, %d skipped, %d out of date (SOLVER_DRIFT), shot=%s"),
			Shot->RouteTakes.Num(), NumHard, NumBaked, NumSkipped, NumDrifted, *ShotId);
		++GRouteRefreshSerial;
		Shot->OnRouteTakesChanged.Broadcast();
		return true;
	}

	static void HandleRoutePrimChangedNotice(TWeakObjectPtr<UTheatreShots> WeakShot, const FString& PrimPath)
	{
		UTheatreShots* Shot = WeakShot.Get();
		if (!Shot)
		{
			return;
		}
		FString StagePath, ShotId, ContextError;
		if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, ContextError))
		{
			return;
		}
		if (!PrimPath.StartsWith(FString::Printf(TEXT("/world/%s/takes"), *RouteScopeFromStagePath(StagePath))))
		{
			return;
		}
		FShotRouteRuntime* RT = GRouteShotRuntime.Find(Shot);
		if (!RT || RT->bRefreshPending || RT->bRefreshDeferred)
		{
			return; // a deferred shot is refreshed once by FlushDeferredRefreshes, which reads every change made before it
		}
		RT->bRefreshPending = true;
		const uint32 SerialAtNotice = GRouteRefreshSerial;
		RT->CoalesceTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[WeakShot, SerialAtNotice](float) -> bool
			{
				if (UTheatreShots* TickShot = WeakShot.Get())
				{
					bool bDeferred = false;
					if (FShotRouteRuntime* TickRT = GRouteShotRuntime.Find(TickShot))
					{
						TickRT->bRefreshPending = false;
						bDeferred = TickRT->bRefreshDeferred;
					}
					if (GRouteRefreshSerial == SerialAtNotice && !bDeferred)
					{
						RefreshProjection(TickShot);
					}
				}
				return false; // one-shot
			}), 0.0f);
	}

	void OnShotLoaded(UTheatreShots* Shot)
	{
		if (!Shot)
		{
			return;
		}
		// USD wins: nothing authors RouteTake entries into the serialized lists, but drop any a stray save left there.
		int32 Dropped = 0;
		Dropped += Shot->ActorTakes.RemoveAll([](const TObjectPtr<UTheatreTakeBase>& T) { return T && T->GetTakeType() == ETheatreTakeType::RouteTake; });
		Dropped += Shot->CameraTakes.RemoveAll([](const TObjectPtr<UTheatreTakeBase>& T) { return T && T->GetTakeType() == ETheatreTakeType::RouteTake; });
		if (Dropped > 0)
		{
			UE_LOG(LogTheatreRouteTake, Warning, TEXT("OnShotLoaded: dropped %d stray RouteTake entr%s from ActorTakes/CameraTakes (USD wins)"),
				Dropped, Dropped == 1 ? TEXT("y") : TEXT("ies"));
		}

		Shot->RouteTakes.Reset();

		FShotRouteRuntime& RT = GRouteShotRuntime.FindOrAdd(Shot);
		RT.bRefreshPending = false;
		RT.bRefreshDeferred = false; // the load's own refresh below pays it
		if (RT.PrimChangedHandle.IsValid())
		{
			if (AUsdStageActor* PriorStageActor = RT.BoundStageActor.Get())
			{
				PriorStageActor->OnPrimChanged.Remove(RT.PrimChangedHandle);
			}
			RT.PrimChangedHandle.Reset();
			RT.BoundStageActor.Reset();
		}
		if (AUsdStageActor* StageActor = Shot->GetUsdStageActor())
		{
			TWeakObjectPtr<UTheatreShots> WeakShot(Shot);
			RT.PrimChangedHandle = StageActor->OnPrimChanged.AddLambda(
				[WeakShot](const FString& PrimPath, bool /*bResync*/) { HandleRoutePrimChangedNotice(WeakShot, PrimPath); });
			RT.BoundStageActor = StageActor;
		}
		else
		{
			UE_LOG(LogTheatreRouteTake, Warning, TEXT("OnShotLoaded: %s has no stage actor yet -- Route take notice-driven refresh will not fire until one exists"), *Shot->ShotName.ToString());
		}

		RefreshProjection(Shot);
	}

	void OnShotUnloaded(UTheatreShots* Shot)
	{
		if (!Shot)
		{
			return;
		}
		if (FShotRouteRuntime* RT = GRouteShotRuntime.Find(Shot))
		{
			if (RT->PrimChangedHandle.IsValid())
			{
				if (AUsdStageActor* StageActor = RT->BoundStageActor.Get())
				{
					StageActor->OnPrimChanged.Remove(RT->PrimChangedHandle);
				}
			}
			if (RT->CoalesceTickHandle.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(RT->CoalesceTickHandle);
			}
		}
		GRouteShotRuntime.Remove(Shot);
		Shot->RouteTakes.Reset();
	}

	bool DeferRefresh(UTheatreShots* Shot)
	{
		FShotRouteRuntime* RT = Shot ? GRouteShotRuntime.Find(Shot) : nullptr;
		if (!RT)
		{
			return false; // not a loaded shot: the caller refreshes now, as before
		}
		RT->bRefreshDeferred = true;
		return true;
	}

	void FlushDeferredRefreshes()
	{
		TArray<UTheatreShots*> Owed;
		for (TPair<UTheatreShots*, FShotRouteRuntime>& Pair : GRouteShotRuntime)
		{
			if (Pair.Value.bRefreshDeferred)
			{
				Pair.Value.bRefreshDeferred = false; // cleared first: the refresh reads every write made before it
				Owed.Add(Pair.Key);
			}
		}
		for (UTheatreShots* Shot : Owed)
		{
			UE_LOG(LogTheatreRouteTake, Log, TEXT("route refresh: the deferred batch refresh runs now"));
			RefreshProjection(Shot);
		}
	}

	void DiscardDeferredRefreshes()
	{
		for (TPair<UTheatreShots*, FShotRouteRuntime>& Pair : GRouteShotRuntime)
		{
			Pair.Value.bRefreshDeferred = false;
		}
	}

	UTheatreRouteTake* FindTakeByPath(const UTheatreShots* Shot, const FString& TakePath)
	{
		if (!Shot)
		{
			return nullptr;
		}
		for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
		{
			if (Pair.Value && Pair.Value->GetTakePath() == TakePath)
			{
				return Pair.Value;
			}
		}
		return nullptr;
	}

	/** Doc 93 K6: a prop / camera take's recording is an ordinary take file (a save_animation prop take / a registered camera
	 *  take), so activation is theatre_py's animlib.activate_route_kinematic_take - no D8 path. Its Play preview (session layer)
	 *  is dropped first, by Python and in TheatreRouteKinematic's bookkeeping. Confirmed by the refreshed projection. */
	static bool ActivateKinematicTake(UTheatreShots* Shot, const FString& TakePath, FString& OutError)
	{
		FString StagePath, ShotId;
		if (!TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, OutError))
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s"), *OutError);
			return false;
		}
		TheatreRouteKinematic::ForgetPreview(TakePath);
		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePath);
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		bool bOk = false;
		{
			// The Python edit is session / lay layer work: the baker's kept character previews must not read it as "an obstacle moved".
			TheatreRouteKinematic::FScopedQuietPreviewWatch Quiet;
			bOk = TheatreGenAnim::CallPython(TEXT("animlib.activate_route_kinematic_take"), Kwargs, Result, PyError);
		}
		RefreshProjection(Shot);
		if (!bOk)
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s"), *PyError);
			return false;
		}
		const UTheatreRouteTake* Refreshed = FindTakeByPath(Shot, TakePath);
		if (!Refreshed || !Refreshed->IsActiveDerived())
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s was activated but does not report active after RefreshProjection"), *TakePath);
			return false;
		}
		return true;
	}

	bool ActivateTake(UTheatreShots* Shot, const FString& TakePath, FString& OutError)
	{
		OutError.Reset();
		if (!Shot)
		{
			OutError = TEXT("ActivateTake: null shot");
			return false;
		}
		// A read-only scene: refused before anything changes (activation writes lay), one notice + this error.
		OutError = TheatreSync::RefuseTakeSwitchIfReadOnly(Shot->GetUsdStageActor().Get(), Shot->GetShotLayoutLayerPath(),
			FString::Printf(TEXT("switching to Route take %s in shot %s"), *TakePath, *Shot->ShotName.ToString()));
		if (!OutError.IsEmpty())
		{
			return false;
		}

		// Same rule as the GenAnim gate (TheatreGenAnimTake.cpp): refused while a bake runs, EXCEPT for the baker
		// activating the take it just baked -- a click mid-bake would otherwise write and save the lay under a
		// recording on fake time. Works for Route because Route bakes run on the one baker (doc 81 LD-6).
		{
			FString LockedWhy;
			if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
			{
				const UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
				if (!Baker || Baker->GetActiveTakePath() != TakePath)
				{
					OutError = FString::Printf(TEXT("ActivateTake: refused: %s"), *LockedWhy);
					return false;
				}
			}
		}
		// Refresh BEFORE gating: the bake record may have just changed USD in this tick (the GenAnim lesson).
		if (!RefreshProjection(Shot))
		{
			OutError = FString::Printf(TEXT("ActivateTake: could not refresh the Route take projection before activating %s (see LogTheatreRouteTake)"), *TakePath);
			return false;
		}
		const UTheatreRouteTake* Take = FindTakeByPath(Shot, TakePath);
		if (!Take)
		{
			OutError = FString::Printf(TEXT("ActivateTake: no projected RouteTake at %s"), *TakePath);
			return false;
		}
		const bool bKinematic = Take->GetBody() == ETheatreRouteBody::Prop || Take->GetBody() == ETheatreRouteBody::Camera;
		if (Take->GetBody() != ETheatreRouteBody::Character && !bKinematic)
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s has body '%s'; it cannot be activated"), *TakePath, *Take->GetBodyString());
			return false;
		}
		// FRESH or SOLVER_DRIFT, as GenAnim's gate: an out-of-date bake still plays (a soft badge; doc 81 finding F10, closed 2026-10-13).
		if (Take->GetRouteState() != ETheatreRouteTakeState::Fresh && Take->GetRouteState() != ETheatreRouteTakeState::SolverDrift)
		{
			OutError = FString::Printf(TEXT("ActivateTake: refusing to activate %s in state %s (must be FRESH or SOLVER_DRIFT)"), *TakePath, *Take->GetStateString());
			return false;
		}
		const FString ArtifactPath = Take->GetBakeArtifactPath();
		if (ArtifactPath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s has no bake record (nothing baked yet)"), *TakePath);
			return false;
		}
		if (bKinematic)
		{
			return ActivateKinematicTake(Shot, TakePath, OutError);
		}
		const FString CharacterPrimPath = Take->GetRoutePrimPath();
		if (CharacterPrimPath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s has no character prim path"), *TakePath);
			return false;
		}
		if (!FMath::IsNearlyEqual(Take->GetTakeShotStartFrame(), static_cast<double>(Shot->ShotStartFrame.Value), 0.5))
		{
			OutError = FString::Printf(
				TEXT("ActivateTake: %s's shot_start_frame (%.3f) disagrees with %s's ShotStartFrame (%d) -- refusing rather than silently picking one (doc 53 S11.4)"),
				*TakePath, Take->GetTakeShotStartFrame(), *Shot->ShotName.ToString(), Shot->ShotStartFrame.Value);
			return false;
		}

		// Doc 92 P2: a Play preview of this character is an EXPLICIT payload in the stage's session layer, which outranks the lay this
		// writes - left in place, the character would keep playing the preview over the take just activated (and Python's is_active,
		// read from the used layers, would not see the recording). Dropped first (at once - the bake's commit and the console run with no
		// transaction open; inside one it is deferred until it closes).
		if (UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr)
		{
			Baker->DiscardRoutePreviewsForPrim(CharacterPrimPath, FString::Printf(TEXT("a recorded take (%s) is being activated on the character"), *TakePath));
		}

		return TheatreCharacterActivation::ActivateArtifact(Shot, TakePath, CharacterPrimPath, ArtifactPath,
			[Shot, &TakePath](FString& OutFailure) -> bool
			{
				if (!RefreshProjection(Shot))
				{
					OutFailure = TEXT("the post-activation refresh failed, so the result cannot be confirmed");
					return false;
				}
				const UTheatreRouteTake* Refreshed = FindTakeByPath(Shot, TakePath);
				// NOTE (doc 81 F4, slice C2b): Python derives is_active from stage.GetUsedLayers(); until C2b moves it to
				// the leaf composition query this can report a false negative and roll the activation back.
				if (!Refreshed || !Refreshed->IsActiveDerived())
				{
					OutFailure = TEXT("it does not report active after RefreshProjection");
					return false;
				}
				return true;
			},
			[Shot]() { RefreshProjection(Shot); },
			OutError);
	}

	// ---- console: verification surface for C1 (no authoring here; create takes with the route atomics) -----------

	static UTheatreShots* CurrentShotForConsole()
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (!Shot)
		{
			UE_LOG(LogTheatreRouteTake, Warning, TEXT("no current shot -- enter a shot first"));
		}
		return Shot;
	}

	static void ListCommand(const TArray<FString>& /*Args*/)
	{
		UTheatreShots* Shot = CurrentShotForConsole();
		if (!Shot)
		{
			return;
		}
		UE_LOG(LogTheatreRouteTake, Log, TEXT("=== Route takes in %s: %d ==="), *Shot->ShotName.ToString(), Shot->RouteTakes.Num());
		for (const TPair<FGuid, TObjectPtr<UTheatreRouteTake>>& Pair : Shot->RouteTakes)
		{
			const UTheatreRouteTake* Take = Pair.Value;
			if (!Take)
			{
				continue;
			}
			int32 NumSections = 0;
			Take->ForEachSection([&NumSections](const FTheatreSectionBase&) { ++NumSections; });
			UE_LOG(LogTheatreRouteTake, Log, TEXT("  %s | '%s' | prim %s | body %s | slot %s | state %s%s | active %d | bakeable %d | sections %d%s | blockingOwned %d"),
				*Take->GetTakePath(), *Take->GetDisplayName(), *Take->GetRoutePrimPath(), *Take->GetBodyString(), *Take->GetSlotKey(),
				*Take->GetStateString(), Take->GetReason().IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s)"), *Take->GetReason()),
				Take->IsActiveDerived() ? 1 : 0, Take->IsBakeable() ? 1 : 0, NumSections,
				Take->HasBakeRange() ? *FString::Printf(TEXT(" [%d..%d]"), Take->GetBarSection().StartFrame.Value, Take->GetBarSection().EndFrame.Value) : TEXT(""),
				Take->IsBlockingOwned() ? 1 : 0);
			for (const FString& Problem : Take->GetProblems())
			{
				UE_LOG(LogTheatreRouteTake, Log, TEXT("      problem: %s"), *Problem);
			}
		}
	}

	static void RefreshCommand(const TArray<FString>& /*Args*/)
	{
		if (UTheatreShots* Shot = CurrentShotForConsole())
		{
			RefreshProjection(Shot);
		}
	}

	static void ActivateCommand(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShotForConsole();
		if (!Shot)
		{
			return;
		}
		if (Args.Num() < 1)
		{
			UE_LOG(LogTheatreRouteTake, Warning, TEXT("usage: Theatre.Route.Take.Activate <take_path>"));
			return;
		}
		FString Error;
		if (ActivateTake(Shot, Args[0], Error))
		{
			UE_LOG(LogTheatreRouteTake, Log, TEXT("Route take %s activated (D8)"), *Args[0]);
		}
		else
		{
			UE_LOG(LogTheatreRouteTake, Warning, TEXT("REFUSED: %s"), *Error);
		}
	}

	static FAutoConsoleCommand GRouteListCmd(TEXT("Theatre.Route.Take.List"),
		TEXT("Lists the current shot's projected Route takes (state, body, slot, sections, choreoGRAPH-owned)."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ListCommand));
	static FAutoConsoleCommand GRouteActivateCmd(TEXT("Theatre.Route.Take.Activate"),
		TEXT("Theatre.Route.Take.Activate <take_path>: D8-activates a baked Character Route take (refused with a reason if never baked / not FRESH or SOLVER_DRIFT)."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ActivateCommand));
	static FAutoConsoleCommand GRouteRefreshCmd(TEXT("Theatre.Route.Take.Refresh"),
		TEXT("Re-reads querylib.get_shot_direction and rebuilds the current shot's Route take projection."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RefreshCommand));
}
