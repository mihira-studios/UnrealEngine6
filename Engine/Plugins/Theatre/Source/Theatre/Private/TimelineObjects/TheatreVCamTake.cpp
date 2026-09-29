// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreVCamTake.h"

#include "Containers/Ticker.h"
#include "Widgets/STheatreToast.h"
#include "TimelineObjects/TheatreShots.h"
#include "FTheatreAppStyle.h"
#include "TheatreStatics.h"
#include "UsdWrappers/UsdStage.h"
#include "UsdWrappers/SdfLayer.h"
#include "VCamComponent.h"
#include "Camera/CameraComponent.h"
#include "CineCameraComponent.h"
#include "USDStageActor.h"
#include "Subsystems/EditorActorSubsystem.h"

namespace CineCamSettings
{
	/** Copy the source shot camera's lens/focus/aperture settings onto the spawned VCam,
	 *  so the VCam starts out matching the camera the user was looking through.
	 *  Order matters: filmback + lens settings define the valid ranges that the
	 *  focal-length / aperture setters clamp against, so apply them first. */
	void TransferCineCameraSettings(const UCineCameraComponent* Src, UCineCameraComponent* Dst)
	{
		if (!Src || !Dst)
			return;

		Dst->SetFilmback(Src->Filmback);
		Dst->SetLensSettings(Src->LensSettings);
		Dst->SetFocusSettings(Src->FocusSettings);
		Dst->SetCurrentFocalLength(Src->CurrentFocalLength);
		Dst->SetCurrentAperture(Src->CurrentAperture);
	}
}


class FVCamCaptureWorker
{
public:
	
	FVCamCaptureWorker(UTheatreVCamTake* InTake, FStructView InSection, AActor* InVCam);
	~FVCamCaptureWorker();
	
	bool IsForSection(const TInstancedStruct<FTheatreCameraSection>& InSection) const;
	
	void TimelineTick(FFrameNumber PrevFrame, FFrameNumber NextFrame);
	void EndCapture(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState);
	
	void SetWorkCompleted(bool bInWorkCompleted) {bWorkCompleted = bInWorkCompleted;}
	
protected:
	
	TMap<FFrameNumber, FTransformInfo> VCamTransforms;
	UTheatreVCamTake* Take = nullptr;
	AActor* VCamActor = nullptr;
	UCameraComponent* CameraComponent;
	FStructView Section;
	bool bWorkCompleted = false;
	
private:
	UTheatreTimeline* TheatreTimeline;
};

TSharedPtr<FVCamCaptureWorker> VCamCaptureWorker;

namespace VCamCountdown
{
	FTSTicker::FDelegateHandle CountdownHandle;
	float CountdownRemaining = -1.f;
	int32 CountdownLastInt   = -1;
}

FVCamCaptureWorker::FVCamCaptureWorker(UTheatreVCamTake* InTake, FStructView InSection, AActor* InVCam)
{
	Take = InTake;
	Section = InSection;
	VCamActor = InVCam;
	if (!VCamActor)
	{
		VCamCaptureWorker.Reset();
		return;
	}
	CameraComponent = VCamActor->GetComponentByClass<UCameraComponent>();
	if (!CameraComponent)
	{
		UE_LOG(LogTemp, Warning, TEXT("Unable to locate a camera component!"));
		VCamCaptureWorker.Reset();
		return;
	}
	
	Section.Get<FTheatreCameraSection>().StartFrame = Take->GetParentShot()->ShotStartFrame;
	TheatreTimeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	TheatreTimeline->OnTheatreTimeChanged.AddRaw(this, &FVCamCaptureWorker::TimelineTick);
}

FVCamCaptureWorker::~FVCamCaptureWorker()
{
	TheatreTimeline->OnTheatreTimeChanged.RemoveAll(this);
}

void FVCamCaptureWorker::TimelineTick(FFrameNumber PrevFrame, FFrameNumber NextFrame)
{
	if (VCamActor && CameraComponent)
	{
		// Focus distance, focal length, aperture and filmback all live on the
		// cine component; captured alongside the transform so each can be
		// authored as an animated intrinsic track. CaptureCineIntrinsics is
		// null-safe and is shared with FCameraCaptureWorker so the two capture
		// paths cannot drift.
		const UCineCameraComponent* Cine = Cast<UCineCameraComponent>(CameraComponent);

		// Record - handle condition where the first frame doesn't get recorded
		// NOT Cine->CurrentFocusDistance -- see FCameraCaptureWorker::SampleCamera's comment
		// (TheatreCameraTake.cpp) for why: it's only computed inside UpdateCameraLens(), which never
		// runs for a console-piloted (not view-targeted) camera, so it sits stale at 0 regardless of
		// what the operator dials. FocusSettings.ManualFocusDistance is the value actually being edited.
		if (PrevFrame == Take->GetParentShot()->ShotStartFrame)
		{
			FTransformInfo Info;
			Info.Location = CameraComponent->GetComponentLocation();
			Info.Rotation = CameraComponent->GetComponentRotation();
			if (Cine)
				Info.FocusDistance = Cine->FocusSettings.ManualFocusDistance;
			UTheatreStatics::CaptureCineIntrinsics(Info, Cine);
			VCamTransforms.Add(PrevFrame, Info);
		}

		FTransformInfo Info;
		Info.Location = CameraComponent->GetComponentLocation();
		Info.Rotation = CameraComponent->GetComponentRotation();
		if (Cine)
			Info.FocusDistance = Cine->FocusSettings.ManualFocusDistance;
		UTheatreStatics::CaptureCineIntrinsics(Info, Cine);
		VCamTransforms.Add(NextFrame, Info);
	}
}

void FVCamCaptureWorker::EndCapture(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState)
{
	if (VCamActor)
	{
		TArray<FFrameNumber> Keys;
		VCamTransforms.GetKeys(Keys);
		Keys.Sort();

		FTheatreCameraSection& CameraSection = Section.Get<FTheatreCameraSection>();
		CameraSection.Transforms = VCamTransforms;
		CameraSection.StartFrame = Keys[0];
		CameraSection.SectionLength = (Keys.Last() - Keys[0]).Value / TheatreTimeline->GetTargetFrameRate();
		CameraSection.EndFrame = Keys.Last();

		if (!bWorkCompleted)
		{
			//We were interrupted before we could finish work. Cancel the created section
			Take->RemoveSection(Take->GetSectionIndex(Section));
		}

		Take->GetParentShot()->SaveShot();
		
		// Time to write to USD. Build out two maps:
		// one for locations over time and one for rotations over time
		TMap<int32, FVector> LocationKeys;
		TMap<int32, FQuat> RotationKeys;
		TMap<int32, float> FocusKeys;

		for (const FFrameNumber& Key : Keys)
		{
			LocationKeys.Add(Key.Value, VCamTransforms[Key].Location);

			// Try and convert rotations to a corrected, camera relative quaternion here
			FQuat Q = VCamTransforms[Key].Rotation.Quaternion();
			//FQuat ResultQ = UTheatreStatics::GetUSDOrientation(Q, true);
			RotationKeys.Add(Key.Value, Q);

			FocusKeys.Add(Key.Value, VCamTransforms[Key].FocusDistance);
		}

		UE::FUsdStage Stage = Take->GetParentShot()->GetUsdStageActor()->GetUsdStage();
		if (Stage)
		{
			const FString LayoutLayerPath = Take->GetParentShot()->GetShotLayoutLayerPath();
			const FString TakePath = UTheatreStatics::SaveAnimationForPrim(
				Stage.GetRootLayer().GetRealPath(), LayoutLayerPath, Take->GetParentPrimPath(),
				LocationKeys, RotationKeys, FocusKeys, FString("vcam"),
				UTheatreStatics::BuildCameraIntrinsicTracks(VCamTransforms, Keys));

			if (!TakePath.IsEmpty())
			{
				Take->SetTakeFilePath(TakePath);
				Take->GetParentShot()->SaveShot();
			}
		}
		
		if (UVCamComponent* CamComponent = VCamActor->GetComponentByClass<UVCamComponent>())
		{
			TWeakObjectPtr<AActor> MvlCamActor = VCamActor;
			TWeakObjectPtr<UTheatreVCamTake> WeakTake = Take;
							
			FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda([MvlCamActor, WeakTake](float)
				{
						if (UTheatreVCamTake* Take = WeakTake.Get())
						{
							Take->GetParentShot()->SetUsdStageActor();
						}
						if (MvlCamActor.IsValid())
						{
							if (UEditorActorSubsystem* EAS = GEditor->GetEditorSubsystem<UEditorActorSubsystem>())
							{
								EAS->DestroyActor(MvlCamActor.Get());
							}
						}
						return false; // one-shot
				})	
			);
		}
		VCamCaptureWorker.Reset();
	}
}

bool FVCamCaptureWorker::IsForSection(const TInstancedStruct<FTheatreCameraSection>& InSection) const
{
	return Section.GetMemory() == InSection.GetMemory();
}

UTheatreVCamTake::UTheatreVCamTake()
{
	TakeType = ETheatreTakeType::CameraVCamTake;
}

int32 UTheatreVCamTake::GetNumSections()
{
	return Sections.Num();
}

int32 UTheatreVCamTake::AddSection()
{
	if (!GetParentShot())
		return -1;
	
	GetParentShot()->Modify();
	int Index = Sections.Add(TInstancedStruct<FTheatreCameraSection>::Make());
	TInstancedStruct<FTheatreCameraSection>& Section = Sections[Index];
	Section.GetMutablePtr()->StartFrame = GetParentShot()->StartFrame;
	Section.GetMutablePtr()->SectionLength = GetParentShot()->ShotDuration;
	Section.GetMutablePtr()->Name = TEXT("VCam");
	
	SetCurrentSectionId(Index);
	AActor* MvlVCam = UTheatreStatics::SpawnActorFromBlueprint(GetParentShot()->GetUsdStageActor(), ParentPrimPath, TEXT("/Theatre/MvlVCamActor"));

	// Carry the existing shot camera's settings (focus, aperture, focal length, filmback, lens)
	// over to the freshly spawned VCam so it matches what the user was framing.
	if (MvlVCam)
	{
		if (AUsdStageActor* StageActor = GetParentShot()->GetUsdStageActor())
		{
			const UCineCameraComponent* SrcCine = Cast<UCineCameraComponent>(StageActor->GetGeneratedComponent(ParentPrimPath));
			UCineCameraComponent* DstCine = MvlVCam->GetComponentByClass<UCineCameraComponent>();
			CineCamSettings::TransferCineCameraSettings(SrcCine, DstCine);
		}
	}

	GetParentShot()->SaveShot();
	
	VCamCaptureWorker = MakeShared<FVCamCaptureWorker>(this, FStructView(Section.GetScriptStruct(), Section.GetMutableMemory()), MvlVCam);
	
	return Index;
}

int32 UTheatreVCamTake::GetTakeLength()
{
	return Super::GetTakeLength();
}

bool UTheatreVCamTake::IsTakeEmpty()
{
	return Super::IsTakeEmpty();
}

void UTheatreVCamTake::RemoveSection(int Index)
{
	Sections.RemoveAt(Index);
}

void UTheatreVCamTake::BakeTake()
{
	// Do nothing
}

void UTheatreVCamTake::SetCurrentSectionId(int32 NewSectionId)
{
	CurrentSectionId = NewSectionId;
}

void UTheatreVCamTake::ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const
{
	for (const TInstancedStruct<FTheatreCameraSection>& S : Sections)
	{
		Fn(S.Get());
	}
}

int UTheatreVCamTake::GetSectionIndex(FStructView Section) const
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

FConstStructView UTheatreVCamTake::GetSection(int32 Index) const
{
	if (Sections.IsValidIndex(Index))
	{
		return FConstStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMemory());
	}
	
	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning null."));
	return nullptr;
}

FStructView UTheatreVCamTake::GetSectionMutable(int32 Index)
{
	if (Sections.IsValidIndex(Index))
	{
		return FStructView(Sections[Index].GetScriptStruct(), Sections[Index].GetMutableMemory());
	}
	
	UE_LOG(LogTemp, Warning, TEXT("Invalid Index provided; returning null."));
	return nullptr;
}

void UTheatreVCamTake::Evaluate(FFrameNumber CurrentFrame) const
{
	// Do nothing for now
}

const FSlateBrush* UTheatreVCamTake::GetIcon() const
{
	return FTheatreAppStyle::Get().GetBrush("Theatre.Icons.VCamTake");
}

FSlateColor UTheatreVCamTake::GetIconColor() const
{
	return FSlateColor(FTheatreAppStyle::Get().GetColor("Theatre.Colours.TakeVCam"));
}

void UTheatreVCamTake::RemoveAnimationPayload()
{
	if (GetTakeFilePath().IsEmpty())
		return;

	// Reset to the start frame before removing so UE doesn't get confused
	UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (Timeline)
		Timeline->SetCurrentTime(Timeline->GetStartFrame());

	UTheatreStatics::DeactivateTake(GetParentShot()->GetShotLayoutLayerPath(), GetTakeFilePath());
}

void UTheatreVCamTake::SetTakeActiveState(bool bNewActive)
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

void UTheatreVCamTake::StartCapture()
{
	UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	if (!Timeline || VCamCountdown::CountdownHandle.IsValid())
		return;

	if (Timeline->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
		return;

	VCamCountdown::CountdownRemaining = 5.f;
	VCamCountdown::CountdownLastInt   = 5;
	STheatreToast::Show(FText::FromString(TEXT("Recording in 5")), 6.5f, 16);

	VCamCountdown::CountdownHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([](float DeltaTime) -> bool
		{
			VCamCountdown::CountdownRemaining -= DeltaTime;
			const int32 CountInt = FMath::Max(0, FMath::CeilToInt(VCamCountdown::CountdownRemaining));
			if (CountInt != VCamCountdown::CountdownLastInt)
			{
				VCamCountdown::CountdownLastInt = CountInt;
				STheatreToast::UpdateMessage(CountInt > 0
					? FText::FromString(FString::Printf(TEXT("Recording in %d"), CountInt))
					: FText::FromString(TEXT("● REC")));
			}
			if (VCamCountdown::CountdownRemaining <= 0.f)
			{
				VCamCountdown::CountdownHandle.Reset();
				if (UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>())
				{
					Timeline->SetCurrentTime(Timeline->GetStartFrame());
					Timeline->Play();
				}
				return false;
			}
			return true;
		})
	);
}


void UTheatreVCamTake::StopCapture()
{
	if (VCamCaptureWorker)
	{
		VCamCaptureWorker->SetWorkCompleted(true);
		VCamCaptureWorker->EndCapture(ETheatrePlaybackState::Playing, ETheatrePlaybackState::Stopped);
	}
}
