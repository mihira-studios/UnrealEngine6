// Copyright Mihira Visual Labs Pvt Ltd.

#include "Contexts/FCameraTargetPickContext.h"

#include "TheatreCameraConsoleModule.h"

#include "CineCameraActor.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Selection.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TheatreStatics.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "Modules/ModuleManager.h"

namespace
{
	// Same resolution idiom as FTheatreUsdStageSync::ResolveStageRootLayerPath and
	// UTheatreInputSubsystem::OnActorSelectionChanged: the atomics open the stage by its on-disk
	// root-layer path.
	FString ResolveCurrentStagePath()
	{
		IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
		AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
		UE::FUsdStage Stage = UsdStageActor.GetUsdStage();
		return Stage ? Stage.GetRootLayer().GetRealPath() : FString();
	}

	// do_raycast's origin/direction (like set_prim_transform's translate, per Task E's documented
	// precedent) are typed `list` in Python, not the vec3-typed __type__ form -- send a plain
	// 3-double JSON array rather than the FVector Val() overload's {__type__:"vec3"} object, to
	// match the one encoding convention this codebase already deliberately chose for this exact
	// "plain coordinate list" shape.
	FPythonArg VecToListArg(const FVector& V)
	{
		TArray<double> Components = { V.X, V.Y, V.Z };
		return FPythonArg::From(Components);
	}
}

FCameraTargetPickContext::FCameraTargetPickContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState, ETargetPickMode InMode)
	: ITheatreCameraInputContext(InActor, InState)
	, Mode(InMode)
{
}

bool FCameraTargetPickContext::HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.IsRepeat())
	{
		return false;
	}

	const FKey Key = InKeyEvent.GetKey();

	// Track Prim: A confirms, B cancels (Doc 15 §3a). The other two sub-modes are panel-button
	// driven (no gamepad chord to enter or confirm them), but B still cancels out of any of them.
	if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		if (Mode == ETargetPickMode::TrackPrim)
		{
			ConfirmTrackPrim();
			return true;
		}
		return false;
	}
	if (Key == EKeys::Gamepad_FaceButton_Right)
	{
		Cancel();
		return true;
	}

	return false;
}

void FCameraTargetPickContext::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
}

void FCameraTargetPickContext::ConfirmTrackPrim()
{
	if (!GEditor)
	{
		return;
	}

	USelection* SelectedActors = GEditor->GetSelectedActors();
	if (!SelectedActors)
	{
		return;
	}

	TArray<UObject*> SelectedObjects;
	SelectedActors->GetSelectedObjects(AActor::StaticClass(), SelectedObjects);

	AActor* TrackTarget = nullptr;
	for (UObject* Obj : SelectedObjects)
	{
		AActor* CandidateActor = Cast<AActor>(Obj);
		if (CandidateActor && CandidateActor != Actor.Get())
		{
			TrackTarget = CandidateActor;
			break;
		}
	}

	if (!TrackTarget)
	{
		return; // nothing (else) selected -- leave the pick mode open so the operator can try again.
	}

	FString Description = TrackTarget->GetActorLabel();
	if (IUsdStageModule* UsdStageModule = FModuleManager::GetModulePtr<IUsdStageModule>(TEXT("USDStage")))
	{
		AUsdStageActor& UsdStageActor = UsdStageModule->GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
		const FString PrimPath = UsdStageActor.GetSourcePrimPath(TrackTarget);
		if (!PrimPath.IsEmpty())
		{
			Description = PrimPath;
		}
	}

	ApplyTrackingAndClose(TrackTarget, FVector::ZeroVector, Description);
}

void FCameraTargetPickContext::ConfirmMedianOfCharacters(const TArray<FString>& SelectedPrimPaths)
{
	if (SelectedPrimPaths.Num() == 0)
	{
		return;
	}

	const FString StagePath = ResolveCurrentStagePath();
	if (StagePath.IsEmpty())
	{
		return;
	}

	// querylib.get_bounds_centroid(stage_path, prim_paths) -- skel-aware mean-of-AABB-centers
	// (Doc 15 §3b). Known gap, disclosed not silently accepted: this is the AABB centroid, not a
	// head/eyeline joint average -- deferred follow-up per Doc 15 §3b / Doc 19 judgment call #6.
	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(FPythonArg::From(SelectedPrimPaths));

	const FString RawResult = UTheatreStatics::TheatreExecutePythonCmd(TEXT("get_bounds_centroid"), Args, {});

	TSharedPtr<FJsonObject> ResultObj;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(RawResult);
	if (!FJsonSerializer::Deserialize(Reader, ResultObj) || !ResultObj.IsValid())
	{
		return;
	}

	const TArray<TSharedPtr<FJsonValue>>* CentroidArray = nullptr;
	if (!ResultObj->TryGetArrayField(TEXT("centroid"), CentroidArray) || !CentroidArray || CentroidArray->Num() != 3)
	{
		return; // every prim missing/empty -- get_bounds_centroid returns centroid=null; nothing to set.
	}

	const FVector Centroid(
		(*CentroidArray)[0]->AsNumber(),
		(*CentroidArray)[1]->AsNumber(),
		(*CentroidArray)[2]->AsNumber());

	ApplyTrackingAndClose(nullptr, Centroid, TEXT("Median of Characters"));
}

void FCameraTargetPickContext::ConfirmFixedPointFromRaycast()
{
	if (!Actor.IsValid())
	{
		return;
	}

	const FString StagePath = ResolveCurrentStagePath();
	if (StagePath.IsEmpty())
	{
		return;
	}

	const FVector Origin = Actor->GetActorLocation();
	const FVector Direction = Actor->GetActorForwardVector();

	TArray<FPythonArg> Args;
	Args.Add(FPythonArg::From(StagePath));
	Args.Add(VecToListArg(Origin));
	Args.Add(VecToListArg(Direction));

	const FString RawResult = UTheatreStatics::TheatreExecutePythonCmd(TEXT("do_raycast"), Args, {});

	TSharedPtr<FJsonObject> ResultObj;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(RawResult);
	if (!FJsonSerializer::Deserialize(Reader, ResultObj) || !ResultObj.IsValid())
	{
		return; // do_raycast returns None (empty result) on no hit.
	}

	const TArray<TSharedPtr<FJsonValue>>* PositionArray = nullptr;
	if (!ResultObj->TryGetArrayField(TEXT("position"), PositionArray) || !PositionArray || PositionArray->Num() != 3)
	{
		return;
	}

	const FVector HitPoint(
		(*PositionArray)[0]->AsNumber(),
		(*PositionArray)[1]->AsNumber(),
		(*PositionArray)[2]->AsNumber());

	ApplyTrackingAndClose(nullptr, HitPoint, TEXT("Fixed Point"));
}

void FCameraTargetPickContext::ConfirmFixedPointFromWorldPoint(const FVector& WorldPoint)
{
	// "Drop point here" -- captures the point directly, no dispatch call, no persistent marker
	// prim authored (Doc 15 §3c).
	ApplyTrackingAndClose(nullptr, WorldPoint, TEXT("Fixed Point"));
}

void FCameraTargetPickContext::Cancel()
{
	Close();
}

void FCameraTargetPickContext::ApplyTrackingAndClose(AActor* ActorToTrack, const FVector& FixedWorldPoint, const FString& Description)
{
	if (ACineCameraActor* CineCameraActor = Cast<ACineCameraActor>(Actor.Get()))
	{
		CineCameraActor->LookatTrackingSettings.bEnableLookAtTracking = true;
		CineCameraActor->LookatTrackingSettings.ActorToTrack = ActorToTrack;
		CineCameraActor->LookatTrackingSettings.RelativeOffset = ActorToTrack ? FVector::ZeroVector : FixedWorldPoint;
		// bAllowRoll is left as whatever the operator last set in the panel -- this path does not
		// touch it (Doc 15 §1: "operator can flip this in the panel").
	}

	State->bEnableLookAtTracking = true;
	State->TrackingTargetDescription = Description;

	Close();
}

void FCameraTargetPickContext::Close()
{
	FTheatreCameraConsoleModule::Get().PopOverlayContext(Actor.Get());
}
