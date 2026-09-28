// Copyright 2026 Mihira Visual Labs

#include "TimelineObjects/TheatreGenAnimTake.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Blocking/TheatreGenAnimBaker.h"
#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreGenAnimEdit.h"
#include "Blocking/TheatreGenAnimSolver.h"
#include "Blocking/TheatreNavCornerRounding.h"
#include "Components/TheatreNavDriverComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "FTheatreAppStyle.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Systems/TheatreTimeline.h"
#include "TheatreStageSettings.h"
#include "TheatreStatics.h"
#include "TimelineObjects/TheatreShots.h"
#include "USDStageActor.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimTake, Log, All);

namespace
{
	FString GenAnimStateToString(ETheatreGenAnimTakeState State)
	{
		const UEnum* Enum = StaticEnum<ETheatreGenAnimTakeState>();
		return Enum ? Enum->GetNameStringByValue(static_cast<int64>(State)) : TEXT("<no enum>");
	}
}

// =====================================================================================
// UTheatreGenAnimTake
// =====================================================================================

bool UTheatreGenAnimTake::IsTakeEmpty()
{
	return Marks.Num() == 0;
}

int32 UTheatreGenAnimTake::GetTakeLength()
{
	// Phase F (doc 55 3.3): the take's single bar's own [StartFrame, EndFrame], which FillBarSection
	// keeps current every ApplyFullView/ApplyPartialView.
	return (BarSection.EndFrame - BarSection.StartFrame).Value;
}

int32 UTheatreGenAnimTake::AddSection()
{
	// GenAnimTake's ONE section (doc 55 PF2) is a fixed MEMBER, not a growable array -- USD authoring
	// (marks) goes through animlib.add_gen_anim_mark via the console commands / the Phase F card, never
	// through this base-class section-creation mechanism. Always refused.
	return INDEX_NONE;
}

void UTheatreGenAnimTake::RemoveSection(int Index)
{
	// No section to remove -- BarSection is the take's fixed, single bar (doc 55 PF2). No-op.
}

int32 UTheatreGenAnimTake::GetNumSections()
{
	// Phase F (doc 55 PF2): exactly one section, the take's own timeline bar.
	return 1;
}

void UTheatreGenAnimTake::SetCurrentSectionId(int32 NewSectionId)
{
	// One fixed section (doc 55 PF2) -- nothing to switch between. No-op.
}

FConstStructView UTheatreGenAnimTake::GetSection(int32 Index) const
{
	// Phase F (doc 55 PF2): the take's one section is BarSection, a MEMBER (F-6: address-stable for
	// the take's lifetime) -- any index other than 0 is invalid.
	if (Index != 0)
	{
		return FConstStructView();
	}
	return FConstStructView(FTheatreGenAnimSection::StaticStruct(), reinterpret_cast<const uint8*>(&BarSection));
}

FStructView UTheatreGenAnimTake::GetSectionMutable(int32 Index)
{
	if (Index != 0)
	{
		return FStructView();
	}
	return FStructView(FTheatreGenAnimSection::StaticStruct(), reinterpret_cast<uint8*>(&BarSection));
}

void UTheatreGenAnimTake::BakeTake()
{
	// The real bake is Phase E's UTheatreGenAnimBaker (a dedicated console-command-driven path over
	// TheatreGenAnimSolver + the cache writer), not this generic per-take virtual -- nothing calls
	// Take->BakeTake() on a GenAnimTake today (it is never in ActorTakes/CameraTakes, the only arrays
	// any such generic caller iterates).
	UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("UTheatreGenAnimTake::BakeTake() called on %s -- baking is Phase E's UTheatreGenAnimBaker, not this method; nothing was baked"), *TakePath);
}

void UTheatreGenAnimTake::Evaluate(FFrameNumber CurrentFrame) const
{
	// Mirrors UTheatreAnimTake::Evaluate exactly: empty. Playback is the stage actor's own time --
	// there is no per-frame pose to compute here, the composed USD stage already reflects whichever
	// take is active.
}

void UTheatreGenAnimTake::ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const
{
	// Phase F (doc 55 PF2): exactly one section -- the take's own timeline bar.
	Fn(BarSection);
}

void UTheatreGenAnimTake::OnTakeFrameUpdated(FFrameNumber OldFrame, FFrameNumber NewFrame)
{
	if (UTheatreShots* Shot = GetParentShot())
	{
		if (AUsdStageActor* StageActor = Shot->GetUsdStageActor())
		{
			StageActor->SetTime(NewFrame.Value);
		}
	}
}

void UTheatreGenAnimTake::RemoveAnimationPayload()
{
	// The Delete console command's target, animlib.delete_gen_anim_take, ALREADY calls
	// unload_skel_anim_from_layer itself when the take is active (theatre_py's own
	// delete_gen_anim_take.py). This override exists only to satisfy UTheatreTakeBase's pure-virtual
	// contract for any future generic caller -- GenAnimTake is never in ActorTakes/CameraTakes, so
	// nothing in this plugin's existing RemoveTake/OnRemovedFromShot path reaches it today.
	if (UTheatreShots* Shot = GetParentShot())
	{
		const FString LayoutLayerPath = Shot->GetShotLayoutLayerPath();
		UTheatreStatics::UnloadAnimationFromLayer(LayoutLayerPath, GetParentPrimPath());
	}
}

const FSlateBrush* UTheatreGenAnimTake::GetIcon() const
{
	// TODO(Phase F): its own icon. Reusing AnimationTake's for now -- cosmetic only, and nothing
	// renders a GenAnimTake row yet (that is exactly what Phase F builds).
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.AnimationTake");
}

FSlateColor UTheatreGenAnimTake::GetIconColor() const
{
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TakeAnim"));
}

void UTheatreGenAnimTake::SetTakeActiveState(bool bNewActive)
{
	// Deliberately NOT the activation path (OD1). Activation must go through
	// TheatreGenAnim::ActivateTake, which validates state (FRESH/SolverDrift only), resolves the
	// absolute cache path, asserts shot_start_frame against the shot, and deactivates a conflicting
	// take on the same prim first. UTheatreTakeBase declares this non-pure (a default body exists), so
	// something IS allowed to call it generically on a UTheatreTakeBase* without knowing the concrete
	// type -- this override only WARNS on an activating call (and performs no USD write) and forwards
	// bookkeeping-only for a deactivating call. bIsTakeActive is not this class's source of truth in
	// any case: is_active as re-derived from USD on the next RefreshProjection is.
	if (bNewActive)
	{
		UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("UTheatreGenAnimTake::SetTakeActiveState(true) called directly on %s -- use TheatreGenAnim::ActivateTake instead; this call performed no USD activation"), *TakePath);
		return;
	}
	Super::SetTakeActiveState(bNewActive);
}

ETheatreGenAnimTakeState UTheatreGenAnimTake::DecodeState(const FString& StateString, const FString& ContextTakePath)
{
	if (StateString == TEXT("ORPHANED")) return ETheatreGenAnimTakeState::Orphaned;
	if (StateString == TEXT("SHADOWED")) return ETheatreGenAnimTakeState::Shadowed;
	if (StateString == TEXT("NEVER_BAKED")) return ETheatreGenAnimTakeState::NeverBaked;
	if (StateString == TEXT("MISSING_CACHE")) return ETheatreGenAnimTakeState::MissingCache;
	if (StateString == TEXT("STALE")) return ETheatreGenAnimTakeState::Stale;
	if (StateString == TEXT("FRESH")) return ETheatreGenAnimTakeState::Fresh;
	if (StateString == TEXT("UNREFERENCED")) return ETheatreGenAnimTakeState::Unreferenced;
	UE_LOG(LogTheatreGenAnimTake, Error, TEXT("%s: unrecognised GenAnimTake state string '%s' -- projecting Unknown"), *ContextTakePath, *StateString);
	return ETheatreGenAnimTakeState::Unknown;
}

void UTheatreGenAnimTake::ApplyCommonFields(const TSharedPtr<FJsonObject>& View, const FString& CharacterPrimPathOverride)
{
	FString TakePathField, TakeIdField, DisplayName, GenAnimFileField, StateField;
	View->TryGetStringField(TEXT("take_path"), TakePathField);
	View->TryGetStringField(TEXT("take_id"), TakeIdField);
	View->TryGetStringField(TEXT("display_name"), DisplayName);
	View->TryGetStringField(TEXT("genanim_file"), GenAnimFileField);
	View->TryGetStringField(TEXT("state"), StateField);

	TakePath = TakePathField;
	TakeId = TakeIdField;
	if (!TakeId.IsEmpty() && !FGuid::Parse(TakeId, TakeGuid))
	{
		UE_LOG(LogTheatreGenAnimTake, Error, TEXT("%s: take_id '%s' does not parse as a GUID"), *TakePath, *TakeId);
		TakeGuid.Invalidate();
	}
	else if (TakeId.IsEmpty())
	{
		TakeGuid.Invalidate();
	}
	GenAnimFile = GenAnimFileField;
	SetTakeName(FName(*DisplayName));
	SetParentPrimPath(CharacterPrimPathOverride);
	SetTakeFilePath(GenAnimFile); // base class's "take's own wrapper file" slot
	State = DecodeState(StateField, TakePathField.IsEmpty() ? GenAnimFileField : TakePathField);
	SetTakeType(ETheatreTakeType::GenAnimTake);

	Reasons.Reset();
	const TArray<TSharedPtr<FJsonValue>>* ReasonsArray = nullptr;
	if (View->TryGetArrayField(TEXT("reasons"), ReasonsArray) && ReasonsArray)
	{
		for (const TSharedPtr<FJsonValue>& R : *ReasonsArray)
		{
			Reasons.Add(R->AsString());
		}
	}
}

void UTheatreGenAnimTake::ApplyFullView(const TSharedPtr<FJsonObject>& View)
{
	if (!View.IsValid())
	{
		UE_LOG(LogTheatreGenAnimTake, Error, TEXT("ApplyFullView: null view"));
		return;
	}

	FString CharacterPrimPath;
	const TSharedPtr<FJsonObject>* CharacterObj = nullptr;
	if (View->TryGetObjectField(TEXT("character"), CharacterObj) && CharacterObj && CharacterObj->IsValid())
	{
		(*CharacterObj)->TryGetStringField(TEXT("prim_path"), CharacterPrimPath);
		const TArray<TSharedPtr<FJsonValue>>* Loc = nullptr;
		if ((*CharacterObj)->TryGetArrayField(TEXT("location"), Loc) && Loc && Loc->Num() == 3)
		{
			CharacterLocation = FVector((*Loc)[0]->AsNumber(), (*Loc)[1]->AsNumber(), (*Loc)[2]->AsNumber());
		}
		double Yaw = 0.0;
		(*CharacterObj)->TryGetNumberField(TEXT("yaw_degrees"), Yaw);
		CharacterYawDegrees = static_cast<float>(Yaw);
	}
	ApplyCommonFields(View, CharacterPrimPath);

	Marks.Reset();
	const TArray<TSharedPtr<FJsonValue>>* MarksArray = nullptr;
	if (View->TryGetArrayField(TEXT("marks"), MarksArray) && MarksArray)
	{
		for (const TSharedPtr<FJsonValue>& MarkVal : *MarksArray)
		{
			const TSharedPtr<FJsonObject>* MarkObj;
			if (!MarkVal.IsValid() || !MarkVal->TryGetObject(MarkObj) || !MarkObj || !MarkObj->IsValid())
			{
				continue;
			}
			FTheatreGenAnimMark Mark;
			(*MarkObj)->TryGetStringField(TEXT("name"), Mark.Name);
			int32 IndexVal = 0;
			(*MarkObj)->TryGetNumberField(TEXT("index"), IndexVal);
			Mark.Index = IndexVal;

			FString KindStr;
			(*MarkObj)->TryGetStringField(TEXT("kind"), KindStr);
			if (KindStr == TEXT("START")) Mark.Kind = ETheatreGenAnimMarkKind::Start;
			else if (KindStr == TEXT("PASS")) Mark.Kind = ETheatreGenAnimMarkKind::Pass;
			else if (KindStr == TEXT("STOP")) Mark.Kind = ETheatreGenAnimMarkKind::Stop;
			else if (KindStr == TEXT("GOAL")) Mark.Kind = ETheatreGenAnimMarkKind::Goal;
			else
			{
				Mark.Kind = ETheatreGenAnimMarkKind::Unknown;
				UE_LOG(LogTheatreGenAnimTake, Error, TEXT("%s: mark %s has unrecognised kind '%s'"), *TakePath, *Mark.Name, *KindStr);
			}

			const TArray<TSharedPtr<FJsonValue>>* LocArr = nullptr;
			if ((*MarkObj)->TryGetArrayField(TEXT("location"), LocArr) && LocArr && LocArr->Num() == 3)
			{
				Mark.Location = FVector((*LocArr)[0]->AsNumber(), (*LocArr)[1]->AsNumber(), (*LocArr)[2]->AsNumber());
			}
			double Hold = 0.0;
			(*MarkObj)->TryGetNumberField(TEXT("hold_seconds"), Hold);
			Mark.HoldSeconds = static_cast<float>(Hold);

			double Travel = 0.0;
			Mark.bHasTravelSeconds = (*MarkObj)->TryGetNumberField(TEXT("travel_seconds"), Travel);
			Mark.TravelSeconds = static_cast<float>(Travel);

			(*MarkObj)->TryGetStringField(TEXT("gait"), Mark.Gait);

			double Turn = 0.0;
			(*MarkObj)->TryGetNumberField(TEXT("turn_degrees"), Turn);
			Mark.TurnDegrees = static_cast<float>(Turn);

			const TSharedPtr<FJsonObject>* BakedObj = nullptr;
			if ((*MarkObj)->TryGetObjectField(TEXT("baked"), BakedObj) && BakedObj && BakedObj->IsValid())
			{
				Mark.bHasBakeResult = true;
				double Arrive = 0.0, Leave = 0.0;
				(*BakedObj)->TryGetNumberField(TEXT("arrive_seconds"), Arrive);
				(*BakedObj)->TryGetNumberField(TEXT("leave_seconds"), Leave);
				Mark.BakeArriveSeconds = static_cast<float>(Arrive);
				Mark.BakeLeaveSeconds = static_cast<float>(Leave);

				// PF13: optional pair, present only for a mark baked after record_gen_anim_bake gained
				// predicted_*_seconds. A JSON null (Python's "no prediction on this bake") decodes as
				// TryGetNumberField returning false, same as bHasTravelSeconds's nullable pattern above --
				// never a silent 0.0 mistaken for "predicted this arrived at t=0".
				double PredArrive = 0.0, PredLeave = 0.0;
				const bool bHasPredArrive = (*BakedObj)->TryGetNumberField(TEXT("predicted_arrive_seconds"), PredArrive);
				const bool bHasPredLeave = (*BakedObj)->TryGetNumberField(TEXT("predicted_leave_seconds"), PredLeave);
				Mark.bHasPredictedBake = bHasPredArrive && bHasPredLeave;
				Mark.BakePredictedArriveSeconds = Mark.bHasPredictedBake ? static_cast<float>(PredArrive) : 0.0f;
				Mark.BakePredictedLeaveSeconds = Mark.bHasPredictedBake ? static_cast<float>(PredLeave) : 0.0f;
			}
			Marks.Add(MoveTemp(Mark));
		}
	}

	int32 NextSerial = 0;
	View->TryGetNumberField(TEXT("next_mark_serial"), NextSerial);
	NextMarkSerial = NextSerial;
	View->TryGetStringField(TEXT("input_hash"), CurrentInputHash);

	bool bIsActiveField = false;
	View->TryGetBoolField(TEXT("is_active"), bIsActiveField);
	bIsTakeActive = bIsActiveField; // protected base field; this class's projection IS the source

	SetBaked(State != ETheatreGenAnimTakeState::NeverBaked);

	const TSharedPtr<FJsonObject>* BakeObj = nullptr;
	bHasBakeRecord = View->TryGetObjectField(TEXT("bake"), BakeObj) && BakeObj && BakeObj->IsValid();
	BakeCachePath.Reset();
	BakeInputHash.Reset();
	BakeSolverFingerprint.Reset();
	BakeLayoutVersion.Reset();
	BakeWarnings.Reset();
	bHasBakeFrameRange = false;
	BakeStartFrame = 0;
	BakeEndFrame = 0;
	if (bHasBakeRecord)
	{
		(*BakeObj)->TryGetStringField(TEXT("cache"), BakeCachePath);
		(*BakeObj)->TryGetStringField(TEXT("input_hash"), BakeInputHash);
		(*BakeObj)->TryGetStringField(TEXT("solver_fingerprint"), BakeSolverFingerprint);
		(*BakeObj)->TryGetStringField(TEXT("layout_version"), BakeLayoutVersion);
		const TArray<TSharedPtr<FJsonValue>>* WarningsArr = nullptr;
		if ((*BakeObj)->TryGetArrayField(TEXT("warnings"), WarningsArr) && WarningsArr)
		{
			for (const TSharedPtr<FJsonValue>& W : *WarningsArr)
			{
				BakeWarnings.Add(W->AsString());
			}
		}
		SetTakeUsdPath(BakeCachePath); // base class's "source animation file to load" slot

		// doc 55 3.3: the timeline bar's recorded range (PF17). Both fields are required together --
		// a bake record missing either one has nothing this projection can trust as a frame range, so
		// FillBarSection falls through to the prediction/stub tiers exactly as if there were no bake.
		double StartFrameField = 0.0, EndFrameField = 0.0;
		const bool bHasStart = (*BakeObj)->TryGetNumberField(TEXT("start_frame"), StartFrameField);
		const bool bHasEnd = (*BakeObj)->TryGetNumberField(TEXT("end_frame"), EndFrameField);
		bHasBakeFrameRange = bHasStart && bHasEnd;
		BakeStartFrame = bHasBakeFrameRange ? FMath::RoundToInt32(StartFrameField) : 0;
		BakeEndFrame = bHasBakeFrameRange ? FMath::RoundToInt32(EndFrameField) : 0;
	}
	else
	{
		SetTakeUsdPath(FString());
	}

	bLayoutVersionMismatch = false;
	bool bOtherVersionField = false;
	if (View->TryGetBoolField(TEXT("baked_in_other_layout_version"), bOtherVersionField))
	{
		bLayoutVersionMismatch = bOtherVersionField;
	}

	double ShotStart = 0.0;
	View->TryGetNumberField(TEXT("shot_start_frame"), ShotStart);
	TakeShotStartFrame = ShotStart;
	double Fps = 24.0;
	View->TryGetNumberField(TEXT("fps"), Fps);
	TakeFps = Fps;

	ComputePrediction();
	FillBarSection(/*bIsFullView=*/true);
}

void UTheatreGenAnimTake::ApplyPartialView(const TSharedPtr<FJsonObject>& ListEntry)
{
	if (!ListEntry.IsValid())
	{
		UE_LOG(LogTheatreGenAnimTake, Error, TEXT("ApplyPartialView: null entry"));
		return;
	}

	FString CharacterPrimPath;
	ListEntry->TryGetStringField(TEXT("character"), CharacterPrimPath);
	ApplyCommonFields(ListEntry, CharacterPrimPath);

	// Unknown/inaccessible in ORPHANED/SHADOWED/UNREFERENCED -- cleared rather than left stale from a
	// prior healthy refresh (D2: the projection is rebuilt wholesale, never partially stale).
	Marks.Reset();
	NextMarkSerial = 0;
	CurrentInputHash.Reset();
	bHasBakeRecord = false;
	BakeCachePath.Reset();
	BakeInputHash.Reset();
	BakeSolverFingerprint.Reset();
	BakeLayoutVersion.Reset();
	BakeWarnings.Reset();
	bLayoutVersionMismatch = false;
	bHasBakeFrameRange = false;
	BakeStartFrame = 0;
	BakeEndFrame = 0;
	CharacterLocation = FVector::ZeroVector;
	CharacterYawDegrees = 0.0f;
	TakeShotStartFrame = 0.0;
	TakeFps = 24.0;
	SetTakeUsdPath(FString());

	bool bIsActiveField = false;
	ListEntry->TryGetBoolField(TEXT("is_active"), bIsActiveField);
	bIsTakeActive = bIsActiveField; // realistically always false in these states
	SetBaked(State != ETheatreGenAnimTakeState::NeverBaked);

	// No marks in a partial view (ORPHANED/SHADOWED/UNREFERENCED) -- nothing to solve, so the
	// prediction is simply invalidated rather than left holding a stale healthy-refresh result.
	Prediction = FTheatreGenAnimPrediction();
	FillBarSection(/*bIsFullView=*/false);
}

void UTheatreGenAnimTake::SetSolverDriftDetected(bool bInDrift)
{
	if (bInDrift)
	{
		if (State == ETheatreGenAnimTakeState::Fresh)
		{
			State = ETheatreGenAnimTakeState::SolverDrift;
		}
		else
		{
			UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("%s: SetSolverDriftDetected(true) called while state is %s, not Fresh -- ignored"), *TakePath, *GenAnimStateToString(State));
		}
	}
	else if (State == ETheatreGenAnimTakeState::SolverDrift)
	{
		State = ETheatreGenAnimTakeState::Fresh;
	}
}

FString UTheatreGenAnimTake::GetSlotName() const
{
	const FString ParentPath = GetParentPrimPath();
	int32 SlashIndex = INDEX_NONE;
	if (ParentPath.FindLastChar(TEXT('/'), SlashIndex))
	{
		return ParentPath.Mid(SlashIndex + 1);
	}
	return ParentPath;
}

void UTheatreGenAnimTake::ComputePrediction()
{
	// doc 55 3.3 "Prediction inputs". Reset first: a take with < 2 marks or a failed Solve() leaves
	// Prediction invalid (bValid = false) rather than holding a stale prior result.
	Prediction = FTheatreGenAnimPrediction();
	if (Marks.Num() < 2)
	{
		return;
	}

	TArray<TheatreGenAnimSolver::FMarkInput> SolverMarks;
	TArray<FVector> PathedPoints;
	TArray<int32> MarkWaypointIndex;
	SolverMarks.Reserve(Marks.Num());
	PathedPoints.Reserve(Marks.Num());
	MarkWaypointIndex.Reserve(Marks.Num());
	for (int32 Index = 0; Index < Marks.Num(); ++Index)
	{
		const FTheatreGenAnimMark& Mark = Marks[Index];
		TheatreGenAnimSolver::FMarkInput In;
		In.LocationUE = Mark.Location;
		In.HoldSeconds = Mark.HoldSeconds;
		In.TravelSeconds = Mark.bHasTravelSeconds ? Mark.TravelSeconds : -1.0;
		In.GaitName = Mark.Gait;
		In.TurnDeltaDeg = Mark.TurnDegrees;
		SolverMarks.Add(In);
		PathedPoints.Add(Mark.Location);
		MarkWaypointIndex.Add(Index);
	}

	// ---- The measured gait table, read exactly as TheatreGenAnimSolveWorld.cpp:198-209 does (copied,
	// not shared, per that file's own comment that this is the one hardcoded copy the wrapper owns --
	// the bar's prediction must work with no navmesh solve having ever run).
	const int32 StyleIndex = UTheatreNavDriverComponent::GetGaitStyleIndex();
	TheatreGenAnimSolver::FGaitTable GaitTable;
	static const TCHAR* GaitNames[3] = { TEXT("walk"), TEXT("run"), TEXT("sprint") };
	for (int32 G = 0; G < 3; ++G)
	{
		const UTheatreNavDriverComponent::FGaitProfileRow Row = UTheatreNavDriverComponent::GetMeasuredGaitRow(G, StyleIndex);
		GaitTable.Rows[G].Name = GaitNames[G];
		GaitTable.Rows[G].NominalCruiseCmS = Row.NominalCruiseCmS;
		GaitTable.Rows[G].StartAccelCmS2 = Row.StartAccelCmS2;
		GaitTable.Rows[G].StopDecelCmS2 = Row.StopDecelCmS2;
	}
	UTheatreNavDriverComponent::GetGaitBandEdgesCmS(StyleIndex, GaitTable.RunFromCmS, GaitTable.SprintFromCmS);

	// ---- Proxy/driver tunables, resolved exactly as TheatreGenAnimBaker.cpp:456-460 does (the solver
	// fingerprint's own proxy resolution) -- only StandingTurnRateDegS is needed here.
	const UTheatreStageSettings& StageSettings = UTheatreStageSettings::Get();
	UClass* ProxyClass = StageSettings.SimulationProxyClass.Get() ? StageSettings.SimulationProxyClass.Get() : ATheatreCharacterProxy::StaticClass();
	const ATheatreCharacterProxy* Cdo = ProxyClass ? ProxyClass->GetDefaultObject<ATheatreCharacterProxy>() : nullptr;
	const UTheatreNavDriverComponent* CdoDriver = Cdo ? Cdo->GetNavDriver() : nullptr;

	TheatreGenAnimSolver::FSolveParams Params;
	Params.StartYawDeg = CharacterYawDegrees;
	Params.TurnRateDegS = CdoDriver ? CdoDriver->StandingTurnRateDegS : 120.0;
	Params.Gaits = GaitTable;
	Params.CornerSettings = TheatreNavCornerRounding::ReadSettings();

	const TheatreGenAnimSolver::FSolveResult Result = TheatreGenAnimSolver::Solve(
		SolverMarks, PathedPoints, MarkWaypointIndex, TConstArrayView<float>(), Params);

	Prediction.bValid = Result.bOk;
	if (!Result.bOk)
	{
		return;
	}

	Prediction.ArriveSeconds.Init(0.0, Marks.Num());
	Prediction.LeaveSeconds.Init(0.0, Marks.Num());
	Prediction.LegGaitIndex.Init(INDEX_NONE, Marks.Num());
	for (int32 Index = 0; Index < Result.Marks.Num() && Index < Marks.Num(); ++Index)
	{
		Prediction.ArriveSeconds[Index] = Result.Marks[Index].ArrivalTimeSec;
		Prediction.LeaveSeconds[Index] = Result.Marks[Index].DepartureTimeSec;
	}
	// Legs[i] is the leg INTO mark i -- Solve()'s own indexing (TheatreGenAnimSolver.h: "Leg i runs
	// from mark i-1's DEPARTURE to mark i's ARRIVAL"; TheatreGenAnimSolver.cpp sizes Legs to NumMarks
	// with "index 0 unused"). F2 integration fix: W-TL mapped Legs[i] to mark i+1, which shifted every
	// Auto (<gait>) label one row down and put the unused Legs[0]'s default Walk on mark 1.
	for (int32 MarkIndex = 1; MarkIndex < Result.Legs.Num() && MarkIndex < Prediction.LegGaitIndex.Num(); ++MarkIndex)
	{
		Prediction.LegGaitIndex[MarkIndex] = Result.Legs[MarkIndex].GaitIndex;
	}
	Prediction.TotalSeconds = Prediction.LeaveSeconds.Num() > 0 ? Prediction.LeaveSeconds.Last() : 0.0;

	Prediction.Warnings.Reset();
	Prediction.Warnings.Reserve(Result.Warnings.Num());
	for (const FString& W : Result.Warnings)
	{
		// Every corner-rounding diagnostic line begins with the literal word "corner" (verified against
		// source: TheatreNavCornerRounding.cpp's OutLog.Add call sites and TheatreGenAnimSolver.cpp's own
		// fixed-point-non-convergence warning). Filtered here per doc 55 PF17 -- these are diagnostic
		// noise for a prediction the card shows before any bake, not warnings a director acts on.
		if (W.StartsWith(TEXT("corner"), ESearchCase::CaseSensitive))
		{
			continue;
		}
		Prediction.Warnings.Add(FString::Printf(TEXT("(predicted) %s"), *W));
	}
}

void UTheatreGenAnimTake::FillBarSection(bool bIsFullView)
{
	BarSection.SectionId = TakeGuid;
	const FString DisplayName = GetDisplayName();
	const FString BarNameStr = FString::Printf(TEXT("%s · %s"), DisplayName.IsEmpty() ? TEXT("GenAnimTake") : *DisplayName, *GetSlotName());
	BarSection.Name = FName(*BarNameStr);
	BarSection.State = State;
	BarSection.bActive = IsTakeActive();
	BarSection.SlotName = GetSlotName();

	// doc 55 3.3 "Bar fill" / PF17: recorded range beats prediction beats a 1-second stub.
	const int32 ShotStartFrameValue = bIsFullView
		? FMath::RoundToInt32(TakeShotStartFrame)
		: (GetParentShot() ? GetParentShot()->ShotStartFrame.Value : 0);
	const double Fps = TakeFps > 0.0 ? TakeFps : 24.0;

	if (bHasBakeRecord && bHasBakeFrameRange)
	{
		BarSection.StartFrame = FFrameNumber(BakeStartFrame);
		BarSection.EndFrame = FFrameNumber(BakeEndFrame);
		BarSection.bRangeIsPredicted = false;
		BarSection.BakedFrameCount = FMath::Max(0, BakeEndFrame - BakeStartFrame + 1);
	}
	else if (Prediction.bValid)
	{
		// int32 variants explicitly: FMath::CeilToInt/RoundToInt(double) return int64 in UE 5.x, and
		// FFrameNumber's constructor takes int32 (F2 integration fix for the lead's C2440 at this site).
		// Clamped to one hour of frames so a pathological prediction can never overflow the frame math.
		const int32 PredictedFrames = FMath::Clamp(FMath::CeilToInt32(Prediction.TotalSeconds * Fps), 1, FMath::CeilToInt32(3600.0 * Fps));
		BarSection.StartFrame = FFrameNumber(ShotStartFrameValue);
		BarSection.EndFrame = FFrameNumber(ShotStartFrameValue + PredictedFrames);
		BarSection.bRangeIsPredicted = true;
		BarSection.BakedFrameCount = 0;
	}
	else
	{
		BarSection.StartFrame = FFrameNumber(ShotStartFrameValue);
		BarSection.EndFrame = FFrameNumber(ShotStartFrameValue + FMath::Max(1, FMath::RoundToInt32(Fps)));
		BarSection.bRangeIsPredicted = true;
		BarSection.BakedFrameCount = 0;
	}

	BarSection.SectionLength = static_cast<float>((BarSection.EndFrame - BarSection.StartFrame).Value / Fps);
}

// =====================================================================================
// TheatreGenAnim:: free functions + shot-runtime bookkeeping
// =====================================================================================

namespace TheatreGenAnim
{
	// ---------------------------------------------------------------------------------------------
	// Per-shot runtime state for the notice subscription / coalesced refresh (doc 53 S10.2). Kept OUT
	// of UTheatreShots itself (which only gets the Transient GenAnimTakes holder + OnGenAnimTakesChanged
	// delegate) to avoid widening that widely-depended-on header's include surface with ticker/delegate
	// handle types. Keyed by the shot object itself; entries are created in OnShotLoaded and erased in
	// OnShotUnloaded, so a shot's lifetime always brackets its own entry's lifetime.
	// ---------------------------------------------------------------------------------------------
	struct FShotGenAnimRuntime
	{
		FDelegateHandle PrimChangedHandle;
		/** The actor PrimChangedHandle is bound on - unbound from THIS one, never from whatever
		 *  Shot->GetUsdStageActor() happens to return later (it can be re-resolved to another actor). */
		TWeakObjectPtr<AUsdStageActor> BoundStageActor;
		FTSTicker::FDelegateHandle CoalesceTickHandle;
		bool bRefreshPending = false;
		/** genanim_file absolute paths that stayed UNREFERENCED after ONE repair attempt this shot
		 *  load -- OD4's loop guard. Cleared in OnShotLoaded (a fresh shot load resets the budget). */
		TSet<FString> UnreferencedRepairFailed;
	};
	// Keyed by a RAW pointer, not TWeakObjectPtr -- avoids relying on TMap::Find's implicit-conversion
	// behaviour for a differently-typed lookup key (a real, if probably-fine, compile-risk this session
	// could not verify by building). Lifetime is managed explicitly by OnShotLoaded/OnShotUnloaded, which
	// pair since 2026-09-28: UTheatreTimeline::UnloadShot and LoadShot (switching away from a shot) now
	// call UTheatreShots::OnShotUnload - before that it had no caller. Nothing iterates this map in a way
	// that would read through a dangling key.
	static TMap<UTheatreShots*, FShotGenAnimRuntime> GShotRuntime;

	static FString ComputeScope(const FString& StagePath)
	{
		// `.../sequences/{seq}/{seq}_scene.usda` -- the directory name IS the scope (`_gen_anim.py`'s
		// own invariant: `/world/{scope}` IS `/world/{seq}`, scope == the sequence directory name).
		return FPaths::GetCleanFilename(FPaths::GetPath(StagePath));
	}

	// doc 55 PF4: const Shot* so TheatreGenAnim::FindTakeByPath (a public export for W-TL/W-UI, which
	// only ever have a const shot to hand) can call this directly -- iterating the map never mutates it.
	static UTheatreGenAnimTake* FindGenAnimTakeByPath(const UTheatreShots* Shot, const FString& TakePathToFind)
	{
		if (!Shot)
		{
			return nullptr;
		}
		for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
		{
			if (Pair.Value && Pair.Value->GetTakePath() == TakePathToFind)
			{
				return Pair.Value;
			}
		}
		return nullptr;
	}

	bool GetDispatchContext(const UTheatreShots* Shot, FString& OutStagePath, FString& OutShotId, FString& OutError)
	{
		OutStagePath.Reset();
		OutShotId.Reset();
		OutError.Reset();
		if (!Shot)
		{
			OutError = TEXT("GetDispatchContext: null shot");
			return false;
		}

		FString LiveStagePath;
		if (const AUsdStageActor* StageActor = Shot->GetUsdStageActor())
		{
			LiveStagePath = StageActor->RootLayer.FilePath;
		}
		// The live stage actor's root layer path is the ground truth of what is actually open.
		// UTheatreShots::UsdStagePath is set once at shot creation from the SCENE's own UsdStagePath
		// (TheatreScene.cpp) and is expected to equal it for the shot's whole life -- the only code that
		// ever overwrote it to something else (the per-shot layer path), LoadOrCreateShotLayer, is dead
		// (declared, defined, never called -- OnShotLoad's own comment says so explicitly). Prefer the
		// live value when both are available; fall back to the cached field only when there is no stage
		// actor yet (e.g. a shot asset inspected before any level is open).
		if (!LiveStagePath.IsEmpty() && !Shot->UsdStagePath.IsEmpty() && LiveStagePath != Shot->UsdStagePath)
		{
			UE_LOG(LogTheatreGenAnimTake, Warning,
				TEXT("GetDispatchContext: live stage actor root '%s' disagrees with %s's cached UsdStagePath '%s' -- using the live value"),
				*LiveStagePath, *Shot->ShotName.ToString(), *Shot->UsdStagePath);
		}
		OutStagePath = !LiveStagePath.IsEmpty() ? LiveStagePath : Shot->UsdStagePath;
		OutShotId = Shot->ShotName.ToString();

		if (OutStagePath.IsEmpty() || OutShotId.IsEmpty())
		{
			OutError = FString::Printf(TEXT("GetDispatchContext: missing stage path ('%s') or shot id ('%s')"), *OutStagePath, *OutShotId);
			return false;
		}
		return true;
	}

	/** False (projection left as it was, nothing broadcast) when the context lookup or the census failed -
	 *  callers that gate on the projection (ActivateTake) must not act on stale data after a false. */
	static bool RefreshProjectionInternal(UTheatreShots* Shot, const TCHAR* Source)
	{
		if (!Shot)
		{
			return false;
		}
		FString StagePath, ShotId, ContextError;
		if (!GetDispatchContext(Shot, StagePath, ShotId, ContextError))
		{
			UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: %s"), *ContextError);
			return false;
		}

		FShotGenAnimRuntime& RT = GShotRuntime.FindOrAdd(Shot);

		TSharedRef<FJsonObject> ListKwargs = MakeShared<FJsonObject>();
		ListKwargs->SetStringField(TEXT("stage_path"), StagePath);
		ListKwargs->SetStringField(TEXT("shot"), ShotId);

		TSharedPtr<FJsonValue> ListResult;
		FString ListError;
		if (!CallPython(TEXT("querylib.list_gen_anim_takes"), ListKwargs, ListResult, ListError))
		{
			UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: list_gen_anim_takes failed: %s"), *ListError);
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
		if (!ListResult.IsValid() || !ListResult->TryGetArray(Entries) || !Entries)
		{
			UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: list_gen_anim_takes did not return an array"));
			return false;
		}

		// ---- D19/OD4 arc repair: at most one repair attempt per slot (keyed by genanim_file) per
		// refresh; a slot that is STILL UNREFERENCED after the repair is added to the failed set and not
		// retried again until the next shot load (OnShotLoaded clears the set).
		int32 RepairedCount = 0;
		bool bNeedsRepair = false;
		for (const TSharedPtr<FJsonValue>& EntryVal : *Entries)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!EntryVal.IsValid() || !EntryVal->TryGetObject(Obj) || !Obj || !Obj->IsValid())
			{
				continue;
			}
			FString StateField, GenAnimFileField;
			(*Obj)->TryGetStringField(TEXT("state"), StateField);
			(*Obj)->TryGetStringField(TEXT("genanim_file"), GenAnimFileField);
			if (StateField == TEXT("UNREFERENCED") && !RT.UnreferencedRepairFailed.Contains(GenAnimFileField))
			{
				bNeedsRepair = true;
			}
		}
		if (bNeedsRepair)
		{
			TSharedRef<FJsonObject> RepairKwargs = MakeShared<FJsonObject>();
			RepairKwargs->SetStringField(TEXT("stage_path"), StagePath);
			RepairKwargs->SetStringField(TEXT("shot"), ShotId);
			TSharedPtr<FJsonValue> RepairResult;
			FString RepairError;
			if (CallPython(TEXT("stagelib.ensure_gen_anim_arcs"), RepairKwargs, RepairResult, RepairError))
			{
				const TSharedPtr<FJsonObject>* RepairObj = nullptr;
				if (RepairResult.IsValid() && RepairResult->TryGetObject(RepairObj) && RepairObj && RepairObj->IsValid())
				{
					const TArray<TSharedPtr<FJsonValue>>* Added = nullptr;
					if ((*RepairObj)->TryGetArrayField(TEXT("added"), Added) && Added)
					{
						RepairedCount = Added->Num();
						for (const TSharedPtr<FJsonValue>& A : *Added)
						{
							UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("RefreshProjection: repaired missing take arc for slot '%s'"), *A->AsString());
						}
					}
				}
			}
			else
			{
				UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: stagelib.ensure_gen_anim_arcs failed: %s"), *RepairError);
			}

			// Re-list ONCE after the repair attempt.
			if (!CallPython(TEXT("querylib.list_gen_anim_takes"), ListKwargs, ListResult, ListError))
			{
				UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: re-list after repair failed: %s"), *ListError);
				return false;
			}
			if (!ListResult.IsValid() || !ListResult->TryGetArray(Entries) || !Entries)
			{
				UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: re-list after repair did not return an array"));
				return false;
			}
			// Anything STILL UNREFERENCED now enters the failed set (loop guard).
			for (const TSharedPtr<FJsonValue>& EntryVal : *Entries)
			{
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				if (!EntryVal.IsValid() || !EntryVal->TryGetObject(Obj) || !Obj || !Obj->IsValid())
				{
					continue;
				}
				FString StateField, GenAnimFileField;
				(*Obj)->TryGetStringField(TEXT("state"), StateField);
				(*Obj)->TryGetStringField(TEXT("genanim_file"), GenAnimFileField);
				if (StateField == TEXT("UNREFERENCED") && !RT.UnreferencedRepairFailed.Contains(GenAnimFileField))
				{
					RT.UnreferencedRepairFailed.Add(GenAnimFileField);
					UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: %s is still UNREFERENCED after a repair attempt -- not retrying until the next shot load"), *GenAnimFileField);
				}
			}
		}

		// ---- reconcile the holder against Entries, diffed by GUID.
		TSet<FGuid> SeenGuids;
		int32 NumChanged = 0;
		int32 NumDrifted = 0;
		// D8/OD5/D16(6): computed at most ONCE per refresh, lazily, on first take that needs it (Fresh +
		// a recorded bake fingerprint) -- never per-take, since it walks every Theatre.Nav.*/GenAnim.* CVar.
		FString CurrentSolverFingerprint;
		bool bHaveCurrentSolverFingerprint = false;
		for (const TSharedPtr<FJsonValue>& EntryVal : *Entries)
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (!EntryVal.IsValid() || !EntryVal->TryGetObject(Obj) || !Obj || !Obj->IsValid())
			{
				continue;
			}
			FString TakePathField;
			(*Obj)->TryGetStringField(TEXT("take_path"), TakePathField);
			if (TakePathField.IsEmpty())
			{
				// Arc-level failure (no take_spec at all) -- nothing to key a projection by. Logged,
				// never silently dropped, but not materialised as a UObject (D19/list_gen_anim_takes'
				// own doc: "never skipped, never silently dropped" means the CENSUS reports it, not
				// that every row becomes an object with no identity to survive a refresh by).
				FString StateField, CharacterField, GenAnimFileField;
				(*Obj)->TryGetStringField(TEXT("state"), StateField);
				(*Obj)->TryGetStringField(TEXT("character"), CharacterField);
				(*Obj)->TryGetStringField(TEXT("genanim_file"), GenAnimFileField);
				UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("RefreshProjection: arc-level %s for character '%s' (%s) -- no take to project"),
					*StateField, *CharacterField, *GenAnimFileField);
				continue;
			}

			FString TakeIdField;
			(*Obj)->TryGetStringField(TEXT("take_id"), TakeIdField);
			FGuid Guid;
			if (TakeIdField.IsEmpty() || !FGuid::Parse(TakeIdField, Guid))
			{
				UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: %s has no parseable take_id -- cannot project (not keyable by GUID)"), *TakePathField);
				continue;
			}
			SeenGuids.Add(Guid);

			FString StateField;
			(*Obj)->TryGetStringField(TEXT("state"), StateField);
			const bool bHydrateFull = (StateField != TEXT("ORPHANED") && StateField != TEXT("SHADOWED") && StateField != TEXT("UNREFERENCED"));

			TObjectPtr<UTheatreGenAnimTake>* Existing = Shot->GenAnimTakes.Find(Guid);
			UTheatreGenAnimTake* TakeObj = Existing ? Existing->Get() : nullptr;
			const bool bIsNew = (TakeObj == nullptr);
			if (bIsNew)
			{
				TakeObj = NewObject<UTheatreGenAnimTake>(Shot, NAME_None, RF_Transient);
				TakeObj->SetParentShot(Shot);
				Shot->GenAnimTakes.Add(Guid, TakeObj);
			}

			const ETheatreGenAnimTakeState OldState = TakeObj->GetGenAnimState();
			const bool bOldActive = TakeObj->IsTakeActive();
			const int32 OldMarkCount = TakeObj->GetMarks().Num();

			if (bHydrateFull)
			{
				TSharedRef<FJsonObject> GetKwargs = MakeShared<FJsonObject>();
				GetKwargs->SetStringField(TEXT("stage_path"), StagePath);
				GetKwargs->SetStringField(TEXT("shot"), ShotId);
				GetKwargs->SetStringField(TEXT("take_path"), TakePathField);
				TSharedPtr<FJsonValue> FullResult;
				FString FullError;
				if (CallPython(TEXT("querylib.get_gen_anim_take"), GetKwargs, FullResult, FullError))
				{
					const TSharedPtr<FJsonObject>* FullObj = nullptr;
					if (FullResult.IsValid() && FullResult->TryGetObject(FullObj) && FullObj && FullObj->IsValid())
					{
						TakeObj->ApplyFullView(*FullObj);
					}
					else
					{
						UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: get_gen_anim_take(%s) did not return an object"), *TakePathField);
						TakeObj->ApplyPartialView(*Obj);
					}
				}
				else
				{
					UE_LOG(LogTheatreGenAnimTake, Error, TEXT("RefreshProjection: get_gen_anim_take(%s) failed: %s -- projecting the summary only"), *TakePathField, *FullError);
					TakeObj->ApplyPartialView(*Obj);
				}
			}
			else
			{
				TakeObj->ApplyPartialView(*Obj);
				if (TakeObj->GetReasons().Num() > 0)
				{
					FString ReasonsJoined;
					for (const FString& R : TakeObj->GetReasons())
					{
						ReasonsJoined += (ReasonsJoined.IsEmpty() ? FString() : FString(TEXT("; "))) + R;
					}
					UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("RefreshProjection: %s is %s: %s"), *TakePathField, *StateField, *ReasonsJoined);
				}
			}

			// ---- D8/OD5/D16(6) solver-drift detection. RefreshProjection resets State from Python's own
			// string alone (ApplyFullView/ApplyPartialView), so this is the ONLY place that re-applies the
			// C++-only SolverDrift override after a refresh -- nothing else calls SetSolverDriftDetected.
			// Only meaningful for a take Python reports FRESH with a recorded bake fingerprint; anything
			// else (never baked, missing cache, stale, orphaned/shadowed/unreferenced) has nothing to
			// compare against.
			if (bHydrateFull && TakeObj->GetGenAnimState() == ETheatreGenAnimTakeState::Fresh
				&& TakeObj->HasBakeRecord() && !TakeObj->GetBakeSolverFingerprint().IsEmpty())
			{
				if (!bHaveCurrentSolverFingerprint)
				{
					CurrentSolverFingerprint = TheatreGenAnim::ComputeSolverFingerprint();
					bHaveCurrentSolverFingerprint = true;
				}
				const bool bDrift = TakeObj->GetBakeSolverFingerprint() != CurrentSolverFingerprint;
				TakeObj->SetSolverDriftDetected(bDrift);
				if (bDrift)
				{
					++NumDrifted;
				}
			}

			if (bIsNew || TakeObj->GetGenAnimState() != OldState || TakeObj->IsTakeActive() != bOldActive || TakeObj->GetMarks().Num() != OldMarkCount)
			{
				++NumChanged;
			}
		}

		// Drop anything no longer composed.
		for (auto It = Shot->GenAnimTakes.CreateIterator(); It; ++It)
		{
			if (!SeenGuids.Contains(It->Key))
			{
				It.RemoveCurrent();
				++NumChanged;
			}
		}

		UE_LOG(LogTheatreGenAnimTake, Log, TEXT("refresh: %d takes, %d changed, %d repaired, solver drift on %d take(s), source=%s"),
			Shot->GenAnimTakes.Num(), NumChanged, RepairedCount, NumDrifted, Source);

		Shot->OnGenAnimTakesChanged.Broadcast();
		return true;
	}

	void RefreshProjection(UTheatreShots* Shot)
	{
		RefreshProjectionInternal(Shot, TEXT("explicit"));
	}

	bool ActivateTake(UTheatreShots* Shot, const FString& TakePrimPath, FString& OutError)
	{
		OutError.Reset();
		if (!Shot)
		{
			OutError = TEXT("ActivateTake: null shot");
			return false;
		}

		// Refresh BEFORE gating, not just when the lookup misses. Gating on a stale pre-refresh projection
		// meant a caller that had just recorded a bake (e.g. the baker, which calls RefreshProjection then
		// ActivateTake back to back) could still see the take's PREVIOUS cached state here and be refused,
		// or activate against a stale cache version, even though FindGenAnimTakeByPath would have
		// succeeded on the old object. "explicit" -- the doc's three canonical refresh sources are
		// load|notice|explicit; every deliberate (non-load, non-notice) call, including this one, is
		// "explicit".
		//
		// Refused while a bake runs, EXCEPT for the baker activating the take it just baked: a card/row click
		// mid-bake would otherwise write and save the lay under a recording on fake time.
		{
			FString LockedWhy;
			if (TheatreGenAnim::Edit::IsLocked(&LockedWhy))
			{
				const UTheatreGenAnimBaker* Baker = GEditor ? GEditor->GetEditorSubsystem<UTheatreGenAnimBaker>() : nullptr;
				if (!Baker || Baker->GetActiveTakePath() != TakePrimPath)
				{
					OutError = FString::Printf(TEXT("ActivateTake: refused: %s"), *LockedWhy);
					return false;
				}
			}
		}
		// A failed refresh leaves the OLD projection in place - gating on it could activate the previous cache
		// version, the exact case this pre-refresh exists to prevent.
		if (!RefreshProjectionInternal(Shot, TEXT("explicit")))
		{
			OutError = FString::Printf(TEXT("ActivateTake: could not refresh the take projection before activating %s (see LogTheatreGenAnimTake)"), *TakePrimPath);
			return false;
		}
		UTheatreGenAnimTake* Take = FindGenAnimTakeByPath(Shot, TakePrimPath);
		if (!Take)
		{
			OutError = FString::Printf(TEXT("ActivateTake: no projected GenAnimTake at %s"), *TakePrimPath);
			return false;
		}

		const ETheatreGenAnimTakeState State = Take->GetGenAnimState();
		if (State != ETheatreGenAnimTakeState::Fresh && State != ETheatreGenAnimTakeState::SolverDrift)
		{
			OutError = FString::Printf(TEXT("ActivateTake: refusing to activate %s in state %s (must be FRESH or SOLVER_DRIFT)"),
				*TakePrimPath, *GenAnimStateToString(State));
			return false;
		}
		const FString CachePath = Take->GetBakeCachePath();
		if (CachePath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s has no bake cache path"), *TakePrimPath);
			return false;
		}
		const FString CharacterPrimPath = Take->GetParentPrimPath();
		if (CharacterPrimPath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s has no character prim path"), *TakePrimPath);
			return false;
		}
		if (!FMath::IsNearlyEqual(Take->GetTakeShotStartFrame(), static_cast<double>(Shot->ShotStartFrame.Value), 0.5))
		{
			OutError = FString::Printf(
				TEXT("ActivateTake: %s's shot_start_frame (%.3f) disagrees with %s's ShotStartFrame (%d) -- refusing rather than silently picking one (doc 53 S11.4)"),
				*TakePrimPath, Take->GetTakeShotStartFrame(), *Shot->ShotName.ToString(), Shot->ShotStartFrame.Value);
			return false;
		}

		// ---- Every check BEFORE anything is unloaded: the OD8 deactivation below really unloads the previous
		// take from USD, so a refusal after it left the character with no animation at all.
		// The take view reports the cache anchored to the genanim file (absolute). A relative path here would be
		// resolved against the editor's CWD (Engine/Binaries/Win64) and authored as a broken lay payload - which is
		// exactly what the first real bake did (2026-09-26). Refuse instead of guessing an anchor.
		if (FPaths::IsRelative(CachePath))
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s's bake cache path is relative (%s) - refusing to resolve it against the working directory"),
				*TakePrimPath, *CachePath);
			return false;
		}
		if (!FPaths::FileExists(CachePath))
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s's bake cache %s does not exist"), *TakePrimPath, *CachePath);
			return false;
		}
		const FString LayoutLayerPath = Shot->GetShotLayoutLayerPath();
		if (LayoutLayerPath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("ActivateTake: %s has no layout (lay) layer to author the payload into"), *Shot->ShotName.ToString());
			return false;
		}

		// OD8: deactivate a conflicting active take on the same character prim. Structurally this can only ever be
		// a non-GenAnim take (GetActiveTakeForPrim only ever sees ActorTakesMap/CameraTakesMap, which GenAnimTakes
		// are never added to). Remembered so a failure below can put it back.
		UTheatreTakeBase* DeactivatedPrior = nullptr;
		if (UTheatreTakeBase* ActivePrior = Shot->GetActiveTakeForPrim(CharacterPrimPath))
		{
			if (ActivePrior->IsTakeActive())
			{
				ActivePrior->SetTakeActiveState(false);
				Shot->MarkPackageDirty();
				DeactivatedPrior = ActivePrior;
			}
		}

		const FString LoadResult = UTheatreStatics::AddAnimationToLayer(LayoutLayerPath, CharacterPrimPath, CachePath, static_cast<float>(Shot->ShotStartFrame.Value));
		FString Failure;
		if (!LoadResult.Equals(TEXT("true"), ESearchCase::IgnoreCase))
		{
			// load_skel_anim_to_layer returns True or raises; theatre_dispatch json.dumps a bool, so it arrives as
			// "true" (repr-unwrapped by AddAnimationToLayer) - compared case-insensitively to be safe either way.
			Failure = FString::Printf(TEXT("load_skel_anim_to_layer did not succeed (returned '%s')"), *LoadResult);
		}
		else if (!RefreshProjectionInternal(Shot, TEXT("explicit")))
		{
			Failure = TEXT("the post-activation refresh failed, so the result cannot be confirmed");
		}
		else
		{
			UTheatreGenAnimTake* Refreshed = FindGenAnimTakeByPath(Shot, TakePrimPath);
			if (!Refreshed || !Refreshed->IsTakeActive())
			{
				Failure = TEXT("it does not report active after RefreshProjection");
			}
		}

		if (!Failure.IsEmpty())
		{
			// Put the character back the way it was: drop whatever this call authored, then re-activate the take
			// OD8 unloaded, rather than leave it with no animation behind an error message.
			UTheatreStatics::UnloadAnimationFromLayer(LayoutLayerPath, CharacterPrimPath);
			if (DeactivatedPrior)
			{
				DeactivatedPrior->SetTakeActiveState(true);
				Shot->MarkPackageDirty();
			}
			RefreshProjectionInternal(Shot, TEXT("explicit"));
			OutError = FString::Printf(TEXT("ActivateTake: activating %s failed: %s%s"), *TakePrimPath, *Failure,
				DeactivatedPrior ? TEXT(" - the previously active take was restored") : TEXT(""));
			return false;
		}
		return true;
	}


	static void HandlePrimChangedNotice(TWeakObjectPtr<UTheatreShots> WeakShot, const FString& PrimPath, bool bResync)
	{
		UTheatreShots* Shot = WeakShot.Get();
		if (!Shot)
		{
			return;
		}
		FString StagePath, ShotId, ContextError;
		if (!GetDispatchContext(Shot, StagePath, ShotId, ContextError))
		{
			return;
		}
		const FString Prefix = FString::Printf(TEXT("/world/%s/takes"), *ComputeScope(StagePath));
		if (!PrimPath.StartsWith(Prefix))
		{
			return;
		}

		FShotGenAnimRuntime* RT = GShotRuntime.Find(Shot);
		if (!RT || RT->bRefreshPending)
		{
			return;
		}
		RT->bRefreshPending = true;
		RT->CoalesceTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[WeakShot](float) -> bool
			{
				if (UTheatreShots* TickShot = WeakShot.Get())
				{
					if (FShotGenAnimRuntime* TickRT = GShotRuntime.Find(TickShot))
					{
						TickRT->bRefreshPending = false;
					}
					RefreshProjectionInternal(TickShot, TEXT("notice"));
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

		// D16(14): USD wins. Drop any legacy GenAnimTake entries a stray save left in ActorTakes/
		// CameraTakes -- nothing authors them there going forward, but a shot saved during an earlier,
		// experimental version of this feature could still carry one.
		int32 Dropped = 0;
		Dropped += Shot->ActorTakes.RemoveAll([](const TObjectPtr<UTheatreTakeBase>& T) { return T && T->GetTakeType() == ETheatreTakeType::GenAnimTake; });
		Dropped += Shot->CameraTakes.RemoveAll([](const TObjectPtr<UTheatreTakeBase>& T) { return T && T->GetTakeType() == ETheatreTakeType::GenAnimTake; });
		if (Dropped > 0)
		{
			UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("OnShotLoaded: dropped %d legacy GenAnimTake entr%s from ActorTakes/CameraTakes (D16(14): USD wins)"),
				Dropped, Dropped == 1 ? TEXT("y") : TEXT("ies"));
		}

		Shot->GenAnimTakes.Reset();

		FShotGenAnimRuntime& RT = GShotRuntime.FindOrAdd(Shot);
		RT.UnreferencedRepairFailed.Reset();
		RT.bRefreshPending = false;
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
				[WeakShot](const FString& PrimPath, bool bResync) { HandlePrimChangedNotice(WeakShot, PrimPath, bResync); });
			RT.BoundStageActor = StageActor;
		}
		else
		{
			UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("OnShotLoaded: %s has no stage actor yet -- GenAnimTake notice-driven refresh will not fire until one exists"), *Shot->ShotName.ToString());
		}

		RefreshProjectionInternal(Shot, TEXT("load"));
	}

	void OnShotUnloaded(UTheatreShots* Shot)
	{
		if (!Shot)
		{
			return;
		}
		FShotGenAnimRuntime* RT = GShotRuntime.Find(Shot);
		if (RT)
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
		GShotRuntime.Remove(Shot);
		Shot->GenAnimTakes.Reset();
	}

	UTheatreGenAnimTake* FindTakeByPath(const UTheatreShots* Shot, const FString& TakePath)
	{
		return FindGenAnimTakeByPath(Shot, TakePath);
	}

	UTheatreGenAnimTake* FindTakeBySectionView(const UTheatreShots* Shot, const FStructView& View)
	{
		if (!Shot || !View.IsValid())
		{
			return nullptr;
		}
		const uint8* ViewMemory = View.GetMemory();
		for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
		{
			UTheatreGenAnimTake* Take = Pair.Value;
			if (!Take)
			{
				continue;
			}
			// Pointer match against the take's OWN &BarSection (F-6: address-stable for the take's
			// lifetime) first -- a view whose memory does not correspond to any live take's bar is never
			// dereferenced any further. The SectionId == GUID check afterward guards against the
			// theoretical case of a freed-and-reused allocation landing at the same address as some
			// OTHER take's bar used to (never actually possible for a UObject member field, but the
			// check costs nothing and doc 55 PF4 asks for both).
			if (reinterpret_cast<const uint8*>(&Take->GetBarSectionMutable()) == ViewMemory
				&& Take->GetBarSection().SectionId == Take->GetTakeGuid())
			{
				return Take;
			}
		}
		return nullptr;
	}
}

// =====================================================================================
// Console commands (Theatre.GenAnim.Take.*). All operate on the CURRENTLY LOADED shot
// (GEditor->GetEditorSubsystem<UTheatreTimeline>()->GetCurrentShot()). All log to LogTheatreGenAnimTake.
// =====================================================================================

namespace TheatreGenAnimTakeConsole
{
	static UTheatreShots* CurrentShot()
	{
		if (!GEditor)
		{
			UE_LOG(LogTheatreGenAnimTake, Error, TEXT("No GEditor."));
			return nullptr;
		}
		UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
		UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		if (!Shot)
		{
			UE_LOG(LogTheatreGenAnimTake, Error, TEXT("No shot is currently loaded."));
		}
		return Shot;
	}

	static void List(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		int32 LegacyCount = 0;
		for (const TObjectPtr<UTheatreTakeBase>& T : Shot->ActorTakes) { if (T && T->GetTakeType() == ETheatreTakeType::GenAnimTake) ++LegacyCount; }
		for (const TObjectPtr<UTheatreTakeBase>& T : Shot->CameraTakes) { if (T && T->GetTakeType() == ETheatreTakeType::GenAnimTake) ++LegacyCount; }

		UE_LOG(LogTheatreGenAnimTake, Log, TEXT("=== GenAnim takes on shot '%s': %d, GenAnimTake entries in ActorTakes/CameraTakes: %d (must be 0) ==="),
			*Shot->ShotName.ToString(), Shot->GenAnimTakes.Num(), LegacyCount);
		for (const TPair<FGuid, TObjectPtr<UTheatreGenAnimTake>>& Pair : Shot->GenAnimTakes)
		{
			const UTheatreGenAnimTake* T = Pair.Value;
			if (!T)
			{
				continue;
			}
			UE_LOG(LogTheatreGenAnimTake, Log, TEXT("  %s  guid=%s  character=%s  marks=%d  state=%s  active=%d  bakeCache='%s'  fingerprint='%s'  layoutBadge=%d"),
				*T->GetTakePath(), *Pair.Key.ToString(), *T->GetParentPrimPath(), T->GetMarks().Num(),
				*GenAnimStateToString(T->GetGenAnimState()), T->IsTakeActive() ? 1 : 0,
				*T->GetBakeCachePath(), *T->GetBakeSolverFingerprint(), T->IsLayoutVersionMismatch() ? 1 : 0);
		}
	}

	// Every writing command goes through TheatreGenAnim::Edit - the same lock refusal, transaction deferral and
	// undo step the card gets. Calling Python directly bypassed all three (a console edit during a bake wrote
	// marks on fake time, and every console edit desynced that take's undo history).
	static FOnTheatreGenAnimEditDone LogEditDone(const TCHAR* Verb)
	{
		const FString VerbStr = Verb;
		return FOnTheatreGenAnimEditDone::CreateLambda([VerbStr](const FTheatreGenAnimEditResult& Result)
		{
			if (Result.bOk)
			{
				UE_LOG(LogTheatreGenAnimTake, Log, TEXT("%s: OK %s%s%s%s"), *VerbStr, *Result.TakePath,
					Result.MarkName.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" mark %s"), *Result.MarkName),
					Result.bUndoable ? TEXT(" (undoable)") : TEXT(""), Result.bDeferred ? TEXT(" (deferred)") : TEXT(""));
			}
			else
			{
				UE_LOG(LogTheatreGenAnimTake, Error, TEXT("%s: %s"), *VerbStr, *Result.Error);
			}
		});
	}

	static void Create(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		if (Args.Num() < 1)
		{
			UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("Usage: Theatre.GenAnim.Take.Create <character_prim_path> [display_name]"));
			return;
		}
		TheatreGenAnim::Edit::CreateTake(Shot, Args[0], Args.Num() >= 2 ? Args[1] : FString(), LogEditDone(TEXT("Create")));
	}

	static void AddMark(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		if (Args.Num() != 4)
		{
			UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("Usage: Theatre.GenAnim.Take.AddMark <take_prim_path> <x> <y> <z>  (UE cm)"));
			return;
		}
		const FVector Location(FCString::Atod(*Args[1]), FCString::Atod(*Args[2]), FCString::Atod(*Args[3]));
		TheatreGenAnim::Edit::AddMark(Shot, Args[0], Location, LogEditDone(TEXT("AddMark")));
	}

	static void SetMark(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		if (Args.Num() < 3)
		{
			UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("Usage: Theatre.GenAnim.Take.SetMark <take_prim_path> <mark_name> <key>=<value>...  (keys: hold, travel, clear_travel, gait, turn, x, y, z)"));
			return;
		}

		bool bHasX = false, bHasY = false, bHasZ = false;
		double X = 0.0, Y = 0.0, Z = 0.0;
		FTheatreGenAnimMarkEdit Edit;
		for (int32 A = 2; A < Args.Num(); ++A)
		{
			FString Key, Value;
			if (!Args[A].Split(TEXT("="), &Key, &Value))
			{
				Key = Args[A];
				Value.Reset();
			}
			Key = Key.ToLower();
			if (Key == TEXT("hold")) Edit.HoldSeconds = FCString::Atod(*Value);
			else if (Key == TEXT("travel")) Edit.TravelSeconds = FCString::Atod(*Value);
			else if (Key == TEXT("clear_travel")) Edit.bClearTravel = Value.IsEmpty() || Value.ToBool();
			else if (Key == TEXT("gait")) Edit.Gait = Value;
			else if (Key == TEXT("turn")) Edit.TurnDegrees = FCString::Atod(*Value);
			else if (Key == TEXT("x")) { X = FCString::Atod(*Value); bHasX = true; }
			else if (Key == TEXT("y")) { Y = FCString::Atod(*Value); bHasY = true; }
			else if (Key == TEXT("z")) { Z = FCString::Atod(*Value); bHasZ = true; }
			else
			{
				UE_LOG(LogTheatreGenAnimTake, Error, TEXT("SetMark: unrecognised key '%s' in '%s'"), *Key, *Args[A]);
				return;
			}
		}
		if (bHasX || bHasY || bHasZ)
		{
			if (!(bHasX && bHasY && bHasZ))
			{
				UE_LOG(LogTheatreGenAnimTake, Error, TEXT("SetMark: x/y/z must be given all together or not at all"));
				return;
			}
			Edit.LocationUE = FVector(X, Y, Z);
		}
		TheatreGenAnim::Edit::SetMark(Shot, Args[0], Args[1], Edit, LogEditDone(TEXT("SetMark")));
	}


	static void Reconcile(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		TheatreGenAnim::RefreshProjection(Shot);
	}

	static void Activate(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		if (Args.Num() != 1)
		{
			UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("Usage: Theatre.GenAnim.Take.Activate <take_prim_path>"));
			return;
		}
		FString CallError;
		if (!TheatreGenAnim::ActivateTake(Shot, Args[0], CallError))
		{
			UE_LOG(LogTheatreGenAnimTake, Error, TEXT("Activate: %s"), *CallError);
			return;
		}
		UE_LOG(LogTheatreGenAnimTake, Log, TEXT("Activate: %s is now active."), *Args[0]);
	}

	static void Delete(const TArray<FString>& Args)
	{
		UTheatreShots* Shot = CurrentShot();
		if (!Shot)
		{
			return;
		}
		if (Args.Num() != 1)
		{
			UE_LOG(LogTheatreGenAnimTake, Warning, TEXT("Usage: Theatre.GenAnim.Take.Delete <take_prim_path>"));
			return;
		}
		TheatreGenAnim::Edit::DeleteTake(Shot, Args[0], LogEditDone(TEXT("Delete")));
	}


	static FAutoConsoleCommand GListCmd(TEXT("Theatre.GenAnim.Take.List"),
		TEXT("Dump every projected GenAnimTake on the current shot."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&List));

	static FAutoConsoleCommand GCreateCmd(TEXT("Theatre.GenAnim.Take.Create"),
		TEXT("Theatre.GenAnim.Take.Create <character_prim_path> [display_name]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Create));

	static FAutoConsoleCommand GAddMarkCmd(TEXT("Theatre.GenAnim.Take.AddMark"),
		TEXT("Theatre.GenAnim.Take.AddMark <take_prim_path> <x> <y> <z>"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&AddMark));

	static FAutoConsoleCommand GSetMarkCmd(TEXT("Theatre.GenAnim.Take.SetMark"),
		TEXT("Theatre.GenAnim.Take.SetMark <take_prim_path> <mark_name> <key>=<value>... (hold,travel,clear_travel,gait,turn,x,y,z)"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&SetMark));

	static FAutoConsoleCommand GReconcileCmd(TEXT("Theatre.GenAnim.Take.Reconcile"),
		TEXT("Re-run RefreshProjection (incl. the arc repair) on the current shot."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Reconcile));

	static FAutoConsoleCommand GActivateCmd(TEXT("Theatre.GenAnim.Take.Activate"),
		TEXT("Theatre.GenAnim.Take.Activate <take_prim_path>"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Activate));

	static FAutoConsoleCommand GDeleteCmd(TEXT("Theatre.GenAnim.Take.Delete"),
		TEXT("Theatre.GenAnim.Take.Delete <take_prim_path>"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Delete));
}
