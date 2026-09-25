// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 02/02/2026


#include "TimelineObjects/TheatreCameraTake.h"

#include "Containers/Ticker.h"
#include "Widgets/STheatreToast.h"
#include "FTheatreAppStyle.h"
#include "CineCameraComponent.h"
#include "SLevelViewport.h"
#include "USDClassesModule.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"
#include "Widgets/SViewportStatusMessage.h"
#include "Modules/ModuleManager.h"
#include "TheatreStatics.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/SdfLayer.h"

class FCameraCaptureWorker
{
public:

	FCameraCaptureWorker(UTheatreCameraTake* InTake, const FGuid& InSectionId);
	virtual ~FCameraCaptureWorker();
	void TimelineTick(FFrameNumber PreviousFrame, FFrameNumber CurrentFrame);

	bool IsForSection(const TInstancedStruct<FTheatreCameraSection>& InSection) const;

	/** True once the worker found its camera and started capturing; checked by AddSection. */
	bool IsValid() const { return bValid; }

	/** Per explicit user request ("I want the timeline to play the animations when I hit
	 *  recording"): lets UTheatreTimeline::Tick shield THIS specific actor from its own stage
	 *  resync (see that function's own comment) while still letting SetTime() run during
	 *  recording, instead of skipping it -- and freezing every other USD-driven actor -- entirely. */
	AActor* GetCameraActor() const { return CameraActor; }

	void FinishWorking(bool bWasAccepted);

protected:

	TMap<FFrameNumber, FTransformInfo> RecordedData;
	float CaptureStartTime = 0;

	// WARNING: CameraActor and Take are raw pointers to UObjects held by this non-UObject
	// worker, so the garbage collector does not see them. If the take or camera is destroyed
	// mid-recording (delete / undo / stage reload) these dangle and the next tick or the
	// destructor will use freed memory. Accepted as an extreme outlier for now; the fix is to
	// hold them via TStrongObjectPtr. See project memory: theatre-camera-take-gc-pointer.
	AActor* CameraActor = nullptr;
	UTheatreCameraTake* Take = nullptr;

	/** Stable id of the section being recorded; re-resolved on demand (no cached FStructView). */
	FGuid SectionId;
	bool bValid = false;
	bool WorkCompleted = false;
};

bool FCameraCaptureWorker::IsForSection(const TInstancedStruct<FTheatreCameraSection>& InSection) const
{
	return SectionId.IsValid() && InSection.Get().SectionId == SectionId;
}

TSharedPtr<FCameraCaptureWorker> CameraCaptureWorker;

namespace CamTakeCountdown
{
	FTSTicker::FDelegateHandle CountdownHandle;
	float CountdownRemaining = -1.f;
	int32 CountdownLastInt   = -1;
}

FCameraCaptureWorker::FCameraCaptureWorker(UTheatreCameraTake* InTake, const FGuid& InSectionId)
{
	Take = InTake;
	SectionId = InSectionId;

	// Resolve the camera for this prim up front. If there's no camera, leave bValid false
	// and bail. AddSection checks IsValid() and rolls the section back, so a camera-less
	// worker never goes live. (The old in-ctor CameraCaptureWorker.Reset() was a no-op here:
	// the global isn't assigned this instance until MakeShared returns, so it couldn't cancel
	// the worker being constructed.)
	IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
	AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
	USceneComponent* CameraSceneComp = UsdStageActor.GetGeneratedComponent(Take->GetParentPrimPath());
	if (!CameraSceneComp)
	{
		return;
	}
	CameraActor = CameraSceneComp->GetOwner();

	const int32 SectionIdx = Take->GetSectionIndexById(SectionId);
	if (SectionIdx != INDEX_NONE && Take->GetParentShot())
	{
		Take->GetSectionMutable(SectionIdx).Get<FTheatreCameraSection>().StartFrame = Take->GetParentShot()->ShotStartFrame;
	}

	SViewportStatusMessage::CreateStatusMessageWidget(this, FText::FromString("Recording"));

	CaptureStartTime = CameraSceneComp->GetWorld()->GetTimeSeconds();

	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	TSS->OnTheatreTimeChanged.AddRaw(this, &FCameraCaptureWorker::TimelineTick);

	TSS->SetCurrentTime(TSS->GetStartFrame());
	TSS->Play();

	bValid = true;
}

FCameraCaptureWorker::~FCameraCaptureWorker()
{
	SViewportStatusMessage::RemoveStatusMessageWidget(this);

	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (TSS)
		TSS->OnTheatreTimeChanged.RemoveAll(this);

	// A worker that never became valid (no camera) didn't play, subscribe, or record;
	// AddSection already rolled its section back, so there's nothing to stop or finalize.
	if (!bValid)
		return;

	if (TSS)
		TSS->Stop();

	if (!TSS || !Take || !Take->GetParentShot())
		return;

	// Re-resolve the section by its stable id every time — never cache a raw FStructView,
	// since Add/RemoveSection can reallocate the Sections array and invalidate it.
	const int32 SectionIdx = Take->GetSectionIndexById(SectionId);
	if (SectionIdx == INDEX_NONE)
		return; // section was removed out from under us

	//Translate tick records to frame number and store in section
	TArray<FFrameNumber> Keys;
	RecordedData.GetKeys(Keys);
	Keys.Sort();

	// Nothing recorded (immediate cancel / zero ticks) or interrupted:
	// drop the half-created section rather than persisting an empty/partial take.
	if (Keys.Num() == 0 || !WorkCompleted)
	{
		Take->RemoveSection(SectionIdx);
		Take->GetParentShot()->SaveShot();
		return;
	}

	FTheatreCameraSection& CameraSection = Take->GetSectionMutable(SectionIdx).Get<FTheatreCameraSection>();
	CameraSection.Transforms = RecordedData;
	CameraSection.StartFrame = Keys[0];
	CameraSection.SectionLength = (Keys.Last() - Keys[0]).Value / TSS->GetTargetFrameRate();
	CameraSection.EndFrame = Keys.Last();

	Take->GetParentShot()->SaveShot();

	// Persist the recorded motion to USD as an activatable take (parity with UTheatreVCamTake).
	// Build location/rotation key maps; the Python/USD side handles coordinate correction.
	TMap<int32, FVector> LocationKeys;
	TMap<int32, FQuat> RotationKeys;
	TMap<int32, float> FocusKeys;
	for (const FFrameNumber& Key : Keys)
	{
		LocationKeys.Add(Key.Value, RecordedData[Key].Location);
		RotationKeys.Add(Key.Value, RecordedData[Key].Rotation.Quaternion());
		FocusKeys.Add(Key.Value, RecordedData[Key].FocusDistance);
	}

	if (AUsdStageActor* StageActor = Take->GetParentShot()->GetUsdStageActor())
	{
		UE::FUsdStage Stage = StageActor->GetUsdStage();
		if (Stage)
		{
			const FString LayoutLayerPath = Take->GetParentShot()->GetShotLayoutLayerPath();
			const FString TakePath = UTheatreStatics::SaveAnimationForPrim(
				Stage.GetRootLayer().GetRealPath(), LayoutLayerPath, Take->GetParentPrimPath(),
				LocationKeys, RotationKeys, FocusKeys, FString("controller"),
				UTheatreStatics::BuildCameraIntrinsicTracks(RecordedData, Keys));

			if (!TakePath.IsEmpty())
			{
				Take->SetTakeFilePath(TakePath);
				Take->GetParentShot()->SaveShot();

				// BUG FIX: UTheatreShots::AddTakeForPrim activates a brand-new take the instant it's
				// created (ActivateTakeForPrim), while its TakeFilePath is still empty --
				// UTheatreCameraTake::SetTakeActiveState correctly no-ops the actual
				// UTheatreStatics::ActivateTake USD dispatch in that case, since there's nothing to
				// activate yet. SetTakeFilePath above is a plain setter with no side effect, so nothing
				// ever re-ran that dispatch once a real file existed: IsTakeActive() read true, but the
				// take's sublayer was never inserted into the shot's active composition, so nothing
				// recorded ever actually showed up on scrub/playback/take-switch. Re-running
				// SetTakeActiveState now (with the real path in place) is what actually calls
				// ActivateTake. Guarded on IsTakeActive() so this can't steal activation back if the
				// take was somehow deactivated while this recording was in flight.
				if (Take->IsTakeActive())
				{
					Take->SetTakeActiveState(true);
				}
			}
		}
	}

	Take->GetParentShot()->OnTakesMapUpdated.Broadcast();
}

void FCameraCaptureWorker::FinishWorking(bool bWasAccepted)
{
	WorkCompleted = bWasAccepted;
	CameraCaptureWorker.Reset();
}

void FCameraCaptureWorker::TimelineTick(FFrameNumber PreviousFrame, FFrameNumber CurrentFrame)
{
	if (CameraActor)
	{
		//Record
		FTransformInfo Info;
		const UCineCameraComponent* Cine = CameraActor->FindComponentByClass<UCineCameraComponent>();

		// Per explicit user report ("camera shake movement is not recorded while recording"):
		// FCameraLiveOperationContext::ApplyCameraShake SETS the CineCameraComponent's own RELATIVE
		// transform, never the actor's -- GetActorLocation()/GetActorRotation() reads only the ROOT,
		// so shake was silently dropped from every take ever recorded regardless of whether it was on.
		// GetComponentLocation()/GetComponentRotation() compose the actor's root transform WITH the
		// component's relative offset (parent * child) -- identical to the root's own transform
		// whenever that offset is zero/identity (shake off, or no CineCameraComponent found), so this
		// is a strict superset of the previous behavior, not a change for anyone not using shake.
		Info.Location = Cine ? Cine->GetComponentLocation() : CameraActor->GetActorLocation();
		Info.Rotation = Cine ? Cine->GetComponentRotation() : CameraActor->GetActorRotation();
		if (Cine)
		{
			// NOT CurrentFocusDistance -- that field is documented "Read-only. Control this value via
			// FocusSettings" and is only ever computed inside UpdateCameraLens(), which only runs when
			// something calls GetCameraView() on this component. The console's pilot mechanism never
			// does (it only sets location/rotation/FOV directly -- the same gap that required the DOF
			// PostProcessVolume workaround elsewhere in this plugin), so CurrentFocusDistance sits
			// stale at 0 for the camera's ENTIRE time under console control, regardless of what the
			// operator actually dials. Every take ever recorded through this path was baking
			// FocusDistance=0 into every frame -- a persistent, time-sampled, strongly-composed
			// focusDistance=0 USD opinion that then fights any later attempt to set a real value,
			// exactly matching the "something keeps resetting focus distance to 0" reports. Record the
			// value the operator is actually editing instead.
			Info.FocusDistance = Cine->FocusSettings.ManualFocusDistance;
		}
		RecordedData.Add(CurrentFrame, Info);
	}
}

UTheatreCameraTake::UTheatreCameraTake()
{
	TakeType = ETheatreTakeType::CameraControllerTake;
}

int32 UTheatreCameraTake::GetNumSections()
{
	return Sections.Num();
}

int32 UTheatreCameraTake::AddSection()
{
	if (!GetParentShot() || CamTakeCountdown::CountdownHandle.IsValid())
		return -1;

	CamTakeCountdown::CountdownRemaining = 5.f;
	CamTakeCountdown::CountdownLastInt   = 5;
	STheatreToast::Show(FText::FromString(TEXT("Recording in 5")), 6.5f, 16);

	TWeakObjectPtr<UTheatreCameraTake> WeakThis(this);
	CamTakeCountdown::CountdownHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([WeakThis](float DeltaTime) -> bool
		{
			CamTakeCountdown::CountdownRemaining -= DeltaTime;
			const int32 CountInt = FMath::Max(0, FMath::CeilToInt(CamTakeCountdown::CountdownRemaining));
			if (CountInt != CamTakeCountdown::CountdownLastInt)
			{
				CamTakeCountdown::CountdownLastInt = CountInt;
				STheatreToast::UpdateMessage(CountInt > 0
					? FText::FromString(FString::Printf(TEXT("Recording in %d"), CountInt))
					: FText::FromString(TEXT("● REC")));
			}
			if (CamTakeCountdown::CountdownRemaining <= 0.f)
			{
				CamTakeCountdown::CountdownHandle.Reset();
				if (WeakThis.IsValid())
					WeakThis->StartRecording();
				return false;
			}
			return true;
		})
	);
	return -1;
}

int32 UTheatreCameraTake::StartRecording()
{
	if (!GetParentShot())
		return -1;

	GetParentShot()->Modify();
	int Index = Sections.Add(TInstancedStruct<FTheatreCameraSection>::Make());
	TInstancedStruct<FTheatreCameraSection>& Section = Sections[Index];
	Section.GetMutablePtr()->SectionId = FGuid::NewGuid();
	Section.GetMutablePtr()->StartFrame = GetParentShot()->StartFrame;
	Section.GetMutablePtr()->SectionLength = GetParentShot()->ShotDuration;
	Section.GetMutablePtr()->Name = TEXT("Camera");
	const FGuid SectionId = Section.GetMutablePtr()->SectionId;

	SetCurrentSectionId(Index);
	GetParentShot()->SaveShot();

	// Start the capture worker. If it can't find a camera for the prim it stays invalid;
	// roll the section back so a dead worker never goes live.
	TSharedRef<FCameraCaptureWorker> Worker = MakeShared<FCameraCaptureWorker>(this, SectionId);
	if (!Worker->IsValid())
	{
		RemoveSection(Index);
		SetCurrentSectionId(INDEX_NONE);
		GetParentShot()->SaveShot();
		return -1;
	}

	CameraCaptureWorker = Worker;
	return Index;
}

int32 UTheatreCameraTake::GetTakeLength()
{
	return Super::GetTakeLength();
}

bool UTheatreCameraTake::IsTakeEmpty()
{
	return Sections.Num() == 0;
}

void UTheatreCameraTake::RemoveSection(int Index)
{
	Sections.RemoveAt(Index);
}

void UTheatreCameraTake::BakeTake()
{
	
}

void UTheatreCameraTake::SetCurrentSectionId(int32 NewSectionId)
{
	CurrentSectionId = NewSectionId;
}

void UTheatreCameraTake::ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const
{
	for (const TInstancedStruct<FTheatreCameraSection>& S : Sections)
	{
		Fn(S.Get());
	}
}

int UTheatreCameraTake::GetSectionIndex(FStructView Section) const
{
	for (int i=0; i < Sections.Num(); i++)
	{
		if (Sections[i].GetMemory() == Section.GetMemory())
		{
			return i;
		}
	}

	return INDEX_NONE;
}

int32 UTheatreCameraTake::GetSectionIndexById(const FGuid& Id) const
{
	if (!Id.IsValid())
		return INDEX_NONE;

	for (int32 i = 0; i < Sections.Num(); i++)
	{
		if (Sections[i].Get().SectionId == Id)
		{
			return i;
		}
	}

	return INDEX_NONE;
}

FConstStructView UTheatreCameraTake::GetSection(int32 Index) const
{
	if (Sections.IsValidIndex(Index))
	{
		return FConstStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMemory());
	}
	
	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning null."));
	return nullptr;
}

FStructView UTheatreCameraTake::GetSectionMutable(int32 Index)
{
	if (Sections.IsValidIndex(Index))
	{
		return FStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMutableMemory());
	}
	
	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning null."));
	return nullptr;
}

void UTheatreCameraTake::Evaluate(FFrameNumber CurrentFrame) const
{
	// Playback is driven by the persisted USD take (value clips), matching UTheatreVCamTake.
	// The recorded motion is written to USD in ~FCameraCaptureWorker; no manual interpolation here.
}

const FSlateBrush* UTheatreCameraTake::GetIcon() const
{
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.CameraTake");
}

FSlateColor UTheatreCameraTake::GetIconColor() const
{
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TakeCamera"));
}

void UTheatreCameraTake::RemoveAnimationPayload()
{
	if (GetTakeFilePath().IsEmpty())
		return;

	// Reset to the start frame before removing so UE doesn't get confused
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (Timeline)
		Timeline->SetCurrentTime(Timeline->GetStartFrame());

	if (UTheatreShots* Shot = GetParentShot())
		UTheatreStatics::DeactivateTake(Shot->GetShotLayoutLayerPath(), GetTakeFilePath());
}

void UTheatreCameraTake::SetTakeActiveState(bool bNewActive)
{
	Super::SetTakeActiveState(bNewActive);

	if (GetTakeFilePath().IsEmpty())
		return;

	if (UTheatreShots* Shot = GetParentShot())
	{
		const FString LayoutLayerPath = Shot->GetShotLayoutLayerPath();
		if (bNewActive)
			UTheatreStatics::ActivateTake(LayoutLayerPath, GetTakeFilePath());
		else
			UTheatreStatics::DeactivateTake(LayoutLayerPath, GetTakeFilePath());
	}
}

bool UTheatreCameraTake::bIsRecording()
{
	return CameraCaptureWorker.IsValid();
}

AActor* UTheatreCameraTake::GetRecordingCameraActor()
{
	return CameraCaptureWorker.IsValid() ? CameraCaptureWorker->GetCameraActor() : nullptr;
}

void UTheatreCameraTake::StopRecording(bool bWasAccepted)
{
	if (CameraCaptureWorker.IsValid())
	{
		CameraCaptureWorker->FinishWorking(bWasAccepted);
	}
}

bool UTheatreCameraTake::bIsCountingDown()
{
	return CamTakeCountdown::CountdownHandle.IsValid();
}

void UTheatreCameraTake::CancelCountdown()
{
	if (!CamTakeCountdown::CountdownHandle.IsValid())
		return;

	FTSTicker::GetCoreTicker().RemoveTicker(CamTakeCountdown::CountdownHandle);
	CamTakeCountdown::CountdownHandle.Reset();
	STheatreToast::UpdateMessage(FText::FromString(TEXT("Recording cancelled.")));
}