// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 02/02/2026


#include "TimelineObjects/TheatreCameraTake.h"

#include "Containers/Ticker.h"
#include "Misc/CoreDelegates.h"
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

	/** Bound to FCoreDelegates::OnEndFrame -- samples the camera once per RENDER frame. See the
	 *  definition's comment for why this replaced sampling on OnTheatreTimeChanged. */
	void SampleCamera();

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

	/** One per-render-frame camera sample, stamped with the exact (fractional) timeline time code
	 *  the stage was posed at when that frame was shown. */
	struct FCameraSample
	{
		double TimeCode = 0.0;
		FVector Location = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		float FocusDistance = 0.f;
	};
	TArray<FCameraSample> Samples;
	FDelegateHandle EndFrameHandle;

	/** Resamples Samples onto whole timeline frames into RecordedData -- called once, in the destructor. */
	void ResampleOntoFrames();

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

namespace CamTakeRecording
{
	/** The live camera actor generated for this take's prim, or nullptr. */
	AActor* ResolveCameraActor(UTheatreCameraTake* Take)
	{
		IUsdStageModule& UsdStageModule = FModuleManager::GetModuleChecked<IUsdStageModule>(TEXT("USDStage"));
		AUsdStageActor& UsdStageActor = UsdStageModule.GetUsdStageActor(IUsdClassesModule::GetCurrentWorld());
		USceneComponent* CameraSceneComp = UsdStageActor.GetGeneratedComponent(Take->GetParentPrimPath());
		return CameraSceneComp ? CameraSceneComp->GetOwner() : nullptr;
	}

	/** Per explicit user request (start-of-take jump): rewinds the timeline to its start frame
	 *  WITHOUT letting the stage re-evaluation stomp the camera being recorded. UTheatreTimeline::
	 *  SetCurrentTime calls CurrentUsdStage->SetTime() with no shield (unlike Tick's own
	 *  RefreshStageTime, which protects UTheatreCameraTake::GetRecordingCameraActor() -- and that is
	 *  null anyway until StartRecording has assigned the worker), so a camera prim with its own
	 *  authored transform snapped back to it, and Follow then eased away from that snapped pose
	 *  over the take's first frames. Same cache/SetTime/restore shape as RefreshStageTime.
	 *  SetCurrentTime is a no-op while Playing, so pause first. */
	void RewindPreservingCamera(UTheatreTimeline* TSS, AActor* Camera)
	{
		if (!TSS)
		{
			return;
		}
		if (TSS->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
		{
			TSS->Pause();
		}

		const FVector CachedLocation = Camera ? Camera->GetActorLocation() : FVector::ZeroVector;
		const FRotator CachedRotation = Camera ? Camera->GetActorRotation() : FRotator::ZeroRotator;

		TSS->SetCurrentTime(TSS->GetStartFrame());

		if (Camera)
		{
			Camera->SetActorLocation(CachedLocation);
			Camera->SetActorRotation(CachedRotation);
		}
	}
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
	CameraActor = CamTakeRecording::ResolveCameraActor(Take);
	if (!CameraActor)
	{
		return;
	}

	const int32 SectionIdx = Take->GetSectionIndexById(SectionId);
	if (SectionIdx != INDEX_NONE && Take->GetParentShot())
	{
		Take->GetSectionMutable(SectionIdx).Get<FTheatreCameraSection>().StartFrame = Take->GetParentShot()->ShotStartFrame;
	}

	SViewportStatusMessage::CreateStatusMessageWidget(this, FText::FromString("Recording"));

	CaptureStartTime = CameraActor->GetWorld()->GetTimeSeconds();

	// Normally already a no-op: AddSection rewound (camera-preserving) at arm time, before the
	// countdown. Still needed if the operator moved the playhead during the countdown -- and
	// camera-preserving here too, for the same reason.
	UTheatreTimeline* TSS = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	CamTakeRecording::RewindPreservingCamera(TSS, CameraActor);
	TSS->Play();

	// Subscribed AFTER the rewind above, so the rewind's own OnTheatreTimeChanged broadcast can no
	// longer record a stale pre-rewind pose as the take's first key (the old OnTheatreTimeChanged-
	// bound sampler did exactly that).
	EndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FCameraCaptureWorker::SampleCamera);

	bValid = true;
}

FCameraCaptureWorker::~FCameraCaptureWorker()
{
	SViewportStatusMessage::RemoveStatusMessageWidget(this);

	// Unsubscribe BEFORE TSS->Stop() below rewinds the stage, so that rewind is never sampled.
	FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);

	UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;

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

	//Translate per-render-frame samples to whole frame numbers and store in section
	ResampleOntoFrames();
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

	FString TakePath;
	if (AUsdStageActor* StageActor = Take->GetParentShot()->GetUsdStageActor())
	{
		UE::FUsdStage Stage = StageActor->GetUsdStage();
		if (Stage)
		{
			const FString LayoutLayerPath = Take->GetParentShot()->GetShotLayoutLayerPath();
			TakePath = UTheatreStatics::SaveAnimationForPrim(
				Stage.GetRootLayer().GetRealPath(), LayoutLayerPath, Take->GetParentPrimPath(),
				LocationKeys, RotationKeys, FocusKeys, FString("controller"),
				UTheatreStatics::BuildCameraIntrinsicTracks(RecordedData, Keys));
		}
	}

	// Span, file path, activation, save, broadcast -- shared with adopted (agent-authored) takes.
	Take->CommitSection(SectionId, Keys[0], Keys.Last(), TakePath);
}

void FCameraCaptureWorker::FinishWorking(bool bWasAccepted)
{
	WorkCompleted = bWasAccepted;
	CameraCaptureWorker.Reset();
}

void FCameraCaptureWorker::SampleCamera()
{
	// Per explicit user request (uneven sample timing with Follow on an animating target): this used
	// to record on OnTheatreTimeChanged, i.e. only on the render frame where UTheatreTimeline::Tick
	// crossed a whole-frame boundary -- capturing a camera pose the console contexts had solved
	// EARLIER that same frame (Slate input tick, before the timeline ticks) against the target's pose
	// from the PREVIOUS render frame's fractional time. So key k really held "camera at some time
	// between k-1 and k", a phase that wobbled from key to key with the render rate (e.g. 0.2/0.4
	// frames alternating at 60fps) -- invisible live, but on playback against the character's exact
	// USD pose at k it read as fine jitter. Below 24fps several keys were written in ONE render frame
	// with the camera not moving in between (stair-steps). Look Lock's rotation (ACineCameraActor::
	// Tick, in the world tick) also landed after the sample, one render frame stale.
	//
	// Now: sample once per RENDER frame at OnEndFrame -- after the console input tick, the timeline/
	// stage update and the world tick have all run -- stamped with the time code the stage was
	// actually posed at (UTheatreTimeline::GetLastEvaluatedTimeCode). That (time, pose) pair is
	// exactly what the operator saw on screen that frame; ResampleOntoFrames() then interpolates it
	// onto whole frames.
	if (!CameraActor)
	{
		return;
	}
	const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!TSS)
	{
		return;
	}

	// Only while time actually advances: a paused timeline (EndFrame reached) or a backwards scrub
	// would otherwise add duplicate/out-of-order samples.
	const double TimeCode = TSS->GetLastEvaluatedTimeCode();
	if (Samples.Num() > 0 && TimeCode <= Samples.Last().TimeCode + UE_KINDA_SMALL_NUMBER)
	{
		return;
	}

	FCameraSample& Sample = Samples.AddDefaulted_GetRef();
	Sample.TimeCode = TimeCode;
	const UCineCameraComponent* Cine = CameraActor->FindComponentByClass<UCineCameraComponent>();

	// Per explicit user report ("camera shake movement is not recorded while recording"):
	// FCameraLiveOperationContext::ApplyCameraShake SETS the CineCameraComponent's own RELATIVE
	// transform, never the actor's -- GetActorLocation()/GetActorRotation() reads only the ROOT,
	// so shake was silently dropped from every take ever recorded regardless of whether it was on.
	// GetComponentLocation()/GetComponentQuat() compose the actor's root transform WITH the
	// component's relative offset (parent * child) -- identical to the root's own transform
	// whenever that offset is zero/identity (shake off, or no CineCameraComponent found).
	Sample.Location = Cine ? Cine->GetComponentLocation() : CameraActor->GetActorLocation();
	Sample.Rotation = Cine ? Cine->GetComponentQuat() : CameraActor->GetActorQuat();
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
		Sample.FocusDistance = Cine->FocusSettings.ManualFocusDistance;
	}
}

void FCameraCaptureWorker::ResampleOntoFrames()
{
	RecordedData.Reset();
	if (Samples.Num() == 0)
	{
		return;
	}

	// Every whole frame the samples span. A frame just outside the span (e.g. the start frame when
	// the first sample landed a hair after it) clamps to the nearest sample rather than extrapolating.
	const int32 FirstFrame = FMath::RoundToInt32(Samples[0].TimeCode);
	const int32 LastFrame = FMath::Max(FirstFrame, FMath::FloorToInt32(Samples.Last().TimeCode + UE_KINDA_SMALL_NUMBER));

	int32 Index = 0;
	for (int32 Frame = FirstFrame; Frame <= LastFrame; ++Frame)
	{
		while (Index + 1 < Samples.Num() && Samples[Index + 1].TimeCode <= Frame)
		{
			++Index;
		}
		const FCameraSample& A = Samples[Index];
		const FCameraSample& B = Samples[FMath::Min(Index + 1, Samples.Num() - 1)];
		const double Span = B.TimeCode - A.TimeCode;
		const float Alpha = Span > UE_KINDA_SMALL_NUMBER ? (float)FMath::Clamp((Frame - A.TimeCode) / Span, 0.0, 1.0) : 0.f;

		FTransformInfo Info;
		Info.Location = FMath::Lerp(A.Location, B.Location, Alpha);
		Info.Rotation = FQuat::Slerp(A.Rotation, B.Rotation, Alpha).GetNormalized().Rotator();
		Info.FocusDistance = FMath::Lerp(A.FocusDistance, B.FocusDistance, Alpha);
		RecordedData.Add(FFrameNumber(Frame), Info);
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

	// Per explicit user request (start-of-take jump): rewind NOW, at arm time, rather than only when
	// the countdown ends (FCameraCaptureWorker's ctor). The character jumps to its start pose here,
	// so the operator frames against the pose the take actually starts from for the whole
	// countdown, and Follow has 5s to settle on it -- instead of both happening inside the first
	// recorded frames and being baked into the take as a catch-up move.
	CamTakeRecording::RewindPreservingCamera(
		GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr,
		CamTakeRecording::ResolveCameraActor(this));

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

bool UTheatreCameraTake::CommitSection(const FGuid& SectionId, FFrameNumber Start, FFrameNumber End, const FString& InTakeFilePath)
{
	UTheatreShots* Shot = GetParentShot();
	const int32 SectionIdx = GetSectionIndexById(SectionId);
	if (!Shot || SectionIdx == INDEX_NONE)
	{
		return false;
	}

	const UTheatreTimeline* TSS = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	const float Rate = TSS && TSS->GetTargetFrameRate() > 0.f ? TSS->GetTargetFrameRate() : 24.f;

	FTheatreCameraSection& CameraSection = GetSectionMutable(SectionIdx).Get<FTheatreCameraSection>();
	CameraSection.StartFrame = Start;
	CameraSection.EndFrame = End;
	CameraSection.SectionLength = (End - Start).Value / Rate;

	if (!InTakeFilePath.IsEmpty())
	{
		SetTakeFilePath(InTakeFilePath);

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
		if (IsTakeActive())
		{
			SetTakeActiveState(true);
		}
	}

	Shot->SaveShot();
	Shot->OnTakesMapUpdated.Broadcast();
	return true;
}

bool UTheatreCameraTake::AdoptSection(FName SectionName, FFrameNumber Start, FFrameNumber End, const FString& InTakeFilePath)
{
	if (!GetParentShot())
	{
		return false;
	}

	Modify();
	const int32 Index = Sections.Add(TInstancedStruct<FTheatreCameraSection>::Make());
	FTheatreCameraSection* Section = Sections[Index].GetMutablePtr();
	const FGuid SectionId = FGuid::NewGuid();
	Section->SectionId = SectionId;
	Section->Name = SectionName;
	SetCurrentSectionId(Index);

	return CommitSection(SectionId, Start, End, InTakeFilePath);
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