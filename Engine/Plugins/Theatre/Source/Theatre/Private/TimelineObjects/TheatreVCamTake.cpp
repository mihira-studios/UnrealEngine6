// Fill out your copyright notice in the Description page of Project Settings.


#include "TimelineObjects/TheatreVCamTake.h"

#include "Containers/Ticker.h"
#include "Misc/CoreDelegates.h"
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
#include "BuiltinProviders/VCamPixelStreamingSession.h"
#include "Modifier/VCamModifier.h"
#include "UI/VCamWidget.h"
#include "Output/VCamOutputProviderBase.h"
#include "Slate/SceneViewport.h"
#include "Blueprint/UserWidget.h"
#include "LiveLinkTypes.h"
#include "Roles/LiveLinkCameraTypes.h"
#include "IPixelStreamingModule.h"
#include "IPixelStreamingStreamer.h"
#include "IPixelStreamingInputHandler.h"
#include "Blueprint/WidgetTree.h"
#include "UObject/UObjectIterator.h"
#include "ITheatreViewportService.h"
#include "Util/VCamViewportLocker.h"
#include "Camera/CameraActor.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "EnhancedInputComponent.h"
#include "InputAction.h"
#include "HAL/PlatformTime.h"
#include "IPixelStreamingEditorModule.h"
#include "SocketSubsystem.h"
#include "IPAddress.h"
#include "SceneView.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/World.h"
#include "Async/Async.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshLODRenderData.h"

namespace VCamPilot
{
	/** Whatever the viewport was piloting before the VCam took it (typically the Camera Console's camera). */
	TWeakObjectPtr<AActor> SavedPilot;
	bool bHandedOff = false;

	/** Pixel Streaming sends the phone the VIEWPORT, and VCam refuses to lock a viewport another actor
	 *  already pilots (FViewportLockManager::WantsToLockViewportTo's "external lock" rule). With the
	 *  Camera Console open the viewport pilots the USD camera, so the phone would show a view that
	 *  never follows it. Hand the pilot to the VCam actor ourselves; VCam then sees its own actor
	 *  already locked and keeps it. */
	void HandOff(AActor* VCamActor)
	{
		ITheatreViewportService* ViewportService = GetTheatreViewportService();
		if (!ViewportService || !VCamActor)
			return;

		if (!bHandedOff)
		{
			SavedPilot = ViewportService->GetPilotActor();
			bHandedOff = true;
		}
		ViewportService->SetPilotActor(VCamActor);
	}

	/** Give the viewport back -- only if the VCam still holds it, so a pilot someone else set since wins. */
	void Restore(AActor* VCamActor)
	{
		if (!bHandedOff)
			return;
		bHandedOff = false;

		ITheatreViewportService* ViewportService = GetTheatreViewportService();
		if (ViewportService && ViewportService->GetPilotActor() == VCamActor)
		{
			if (AActor* Previous = SavedPilot.Get())
				ViewportService->SetPilotActor(Previous);
			else
				ViewportService->ClearPilotActor();
		}
		SavedPilot.Reset();
	}
}

namespace VCamStream
{
	/** How long the "VCam ready - connect to ..." toast stays up: long enough to read the IP off the
	 *  screen and type it into the phone app. */
	constexpr float ReadyToastSeconds = 30.f;

	/** Pixel Streaming's viewer port -- what the phone connects to. Falls back to the module's
	 *  documented default if PixelStreamingEditor isn't loaded in this host. */
	int32 GetViewerPort()
	{
		if (IPixelStreamingEditorModule* Module = FModuleManager::GetModulePtr<IPixelStreamingEditorModule>(TEXT("PixelStreamingEditor")))
		{
			return Module->GetViewerPort();
		}
		return 8080;
	}

	/** Every IPv4 address of this machine a phone on the LAN could reach: loopback and
	 *  link-local (169.254.x, i.e. an adapter with no DHCP lease) are dropped. */
	TArray<FString> GetLanIPv4Addresses()
	{
		TArray<FString> Result;
		ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (!Sockets)
			return Result;

		TArray<TSharedPtr<FInternetAddr>> Addresses;
		if (!Sockets->GetLocalAdapterAddresses(Addresses))
			return Result;

		for (const TSharedPtr<FInternetAddr>& Addr : Addresses)
		{
			if (!Addr.IsValid() || Addr->GetProtocolType() != FNetworkProtocolTypes::IPv4)
				continue;

			const FString Ip = Addr->ToString(false);
			if (Ip.StartsWith(TEXT("127.")) || Ip.StartsWith(TEXT("169.254.")))
				continue;

			Result.AddUnique(Ip);
		}
		return Result;
	}

	/** Turn the spawned VCam's Pixel Streaming output on, so the signalling server + discovery beacon
	 *  come up without relying on the Blueprint's saved bIsActive default. Adds a Pixel Streaming
	 *  provider if the Blueprint doesn't have one.
	 *  @return true if the stream is active; on false, OutReason says why. */
	bool ActivatePixelStreaming(AActor* VCamActor, FText& OutReason)
	{
		UVCamComponent* VCam = VCamActor ? VCamActor->GetComponentByClass<UVCamComponent>() : nullptr;
		if (!VCam)
		{
			OutReason = FText::FromString(TEXT("VCam actor has no VCam component"));
			return false;
		}

		if (!VCam->IsEnabled())
			VCam->SetEnabled(true);

		TArray<UVCamOutputProviderBase*> Providers;
		VCam->GetOutputProvidersByClass(UVCamPixelStreamingSession::StaticClass(), Providers);

		UVCamOutputProviderBase* Provider = Providers.IsEmpty() ? nullptr : Providers[0];
		if (!Provider && !VCam->AddOutputProvider(UVCamPixelStreamingSession::StaticClass(), Provider))
		{
			OutReason = FText::FromString(TEXT("could not add a Pixel Streaming output"));
			return false;
		}

		// Make sure the VCam wants the lock on the viewport it streams (the Blueprint may not ask for it).
		const EVCamTargetViewportID TargetViewport = Provider->GetTargetViewport();
		if (!VCam->GetViewportLockState().ShouldLock(TargetViewport))
		{
			FVCamViewportLocker LockState = VCam->GetViewportLockState();
			VCam->SetViewportLockState(LockState.SetLockState(TargetViewport, true));
		}

		// Keep the viewport at Theatre's own size instead of reshaping it to the phone's screen. With
		// matching on, the VCam lays its masks out for the phone's aspect while Theatre draws its frames
		// for the window, so the two letterboxes never lined up. The phone now shows the stream fitted
		// to its screen (bars if the shapes differ).
		if (UVCamPixelStreamingSession* PixelStreaming = Cast<UVCamPixelStreamingSession>(Provider))
		{
			PixelStreaming->bMatchRemoteResolution = false;
		}

		if (!Provider->IsActive())
		{
			if (!Provider->IsActivationChangeAllowedWithReason(true, OutReason))
				return false;
			Provider->SetActive(true);
		}

		if (!Provider->IsActive())
		{
			OutReason = FText::FromString(TEXT("Pixel Streaming output refused to activate (see log)"));
			return false;
		}
		return true;
	}

	/** Activate the stream and tell the operator where to point the phone. */
	void StartAndAnnounce(AActor* VCamActor)
	{
		// Before activation, so VCam's lock manager finds its own actor already piloted.
		VCamPilot::HandOff(VCamActor);

		FText Reason;
		if (!ActivatePixelStreaming(VCamActor, Reason))
		{
			UE_LOG(LogTemp, Warning, TEXT("VCam: Pixel Streaming not started: %s"), *Reason.ToString());
			STheatreToast::Show(FText::Format(FText::FromString(TEXT("VCam stream not started: {0}")), Reason), 8.f);
			return;
		}

		const int32 Port = GetViewerPort();
		const TArray<FString> Ips = GetLanIPv4Addresses();
		for (const FString& Ip : Ips)
		{
			UE_LOG(LogTemp, Log, TEXT("VCam: phone can connect to %s:%d"), *Ip, Port);
		}

		if (Ips.IsEmpty())
		{
			STheatreToast::Show(FText::FromString(FString::Printf(
				TEXT("VCam ready on port %d - no LAN address found, check the network connection"), Port)), VCamStream::ReadyToastSeconds);
			return;
		}

		// Several adapters (Wi-Fi + Ethernet + VPN...) are common; list them all -- only the operator
		// knows which network the phone is on.
		TArray<FString> Endpoints;
		for (const FString& Ip : Ips)
		{
			Endpoints.Add(FString::Printf(TEXT("%s:%d"), *Ip, Port));
		}
		STheatreToast::Show(FText::FromString(FString::Printf(
			TEXT("VCam ready - connect to %s, then press Record"), *FString::Join(Endpoints, TEXT("  or  ")))), VCamStream::ReadyToastSeconds, 14);
	}
}

/** Writing Epic's VCam modifier Blueprint variables by name (they have no C++ API). Names come from the
 *  modifier stack ("CameraBody", "SubMask", "Overlay") and the Blueprints' own variables. */
namespace VCamModifierProps
{
	UObject* FindModifier(AActor* VCamActor, FName ModifierName)
	{
		UVCamComponent* VCam = VCamActor ? VCamActor->FindComponentByClass<UVCamComponent>() : nullptr;
		UObject* Modifier = VCam ? VCam->GetModifierByName(ModifierName) : nullptr;
		if (!Modifier)
			UE_LOG(LogTemp, Warning, TEXT("VCam: modifier '%s' not found on the VCam - setting skipped."), *ModifierName.ToString());
		return Modifier;
	}

	FProperty* FindProp(UObject* Modifier, FName ModifierName, FName PropertyName)
	{
		FProperty* Prop = Modifier ? Modifier->GetClass()->FindPropertyByName(PropertyName) : nullptr;
		if (Modifier && !Prop)
			UE_LOG(LogTemp, Warning, TEXT("VCam: modifier '%s' has no variable '%s' - setting skipped."), *ModifierName.ToString(), *PropertyName.ToString());
		return Prop;
	}

	bool SetFilmback(AActor* VCamActor, FName ModifierName, const FCameraFilmbackSettings& Filmback)
	{
		UObject* Modifier = FindModifier(VCamActor, ModifierName);
		FStructProperty* Prop = CastField<FStructProperty>(FindProp(Modifier, ModifierName, TEXT("Filmback")));
		if (!Prop || Prop->Struct != FCameraFilmbackSettings::StaticStruct())
			return false;
		*Prop->ContainerPtrToValuePtr<FCameraFilmbackSettings>(Modifier) = Filmback;
		UE_LOG(LogTemp, Log, TEXT("VCam: %s.Filmback = %.2f x %.2f mm (aspect %.3f)."), *ModifierName.ToString(),
			Filmback.SensorWidth, Filmback.SensorHeight, Filmback.SensorHeight > 0.f ? Filmback.SensorWidth / Filmback.SensorHeight : 0.f);
		return true;
	}
}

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


/**
 * The VCam SESSION: the spawned MvlVCamActor plus its Pixel Streaming output (the phone's connection)
 * and the viewport hand-off. It lives across recordings -- Record/Stop only start and finish CAPTURES
 * (FVCamCaptureWorker below); the stream stays up so the operator can do take after take without
 * reconnecting. One session at a time.
 */
namespace VCamSession
{
	TWeakObjectPtr<AActor> Actor;
	TWeakObjectPtr<UTheatreVCamTake> Take;

	bool IsActive() { return Actor.IsValid() && Take.IsValid(); }

	/** The session holds the viewport (it's what the phone streams), so plain playback would show the
	 *  idle VCam instead of the shot camera replaying the take -- recordings looked empty. While the
	 *  timeline plays (and it isn't a recording), view through the shot camera; hand the viewport back
	 *  to the VCam when playback stops.
	 *  EXCEPT when the take has nothing recorded yet: then Play is a framing preview -- the operator has
	 *  positioned the VCam and wants to watch the animation from that angle -- so the viewport stays on
	 *  the live VCam. Once a take is recorded, Play always reviews it (the live phone doesn't override). */
	FDelegateHandle PlaybackHandle;
	bool bViewingPlayback = false;
	/** FPlatformTime::Seconds() of the last phone motion message (set by VCamControl's counter). */
	double LastPhoneMotionTime = 0.0;
	constexpr double PhoneLiveWindowSeconds = 2.0;

	bool IsPhoneLive() { return LastPhoneMotionTime > 0.0 && FPlatformTime::Seconds() - LastPhoneMotionTime < PhoneLiveWindowSeconds; }

	AActor* ResolveShotCamera()
	{
		UTheatreVCamTake* SessionTake = Take.Get();
		AUsdStageActor* Stage = SessionTake && SessionTake->GetParentShot() ? SessionTake->GetParentShot()->GetUsdStageActor() : nullptr;
		USceneComponent* Comp = Stage ? Stage->GetGeneratedComponent(SessionTake->GetParentPrimPath()) : nullptr;
		return Comp ? Comp->GetOwner() : nullptr;
	}

	void OnPlaybackStateChanged(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState);

	void WatchPlayback()
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (Timeline && !PlaybackHandle.IsValid())
			PlaybackHandle = Timeline->OnTheatrePlaybackStateChanged.AddStatic(&OnPlaybackStateChanged);
	}

	void UnwatchPlayback()
	{
		UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		if (Timeline && PlaybackHandle.IsValid())
			Timeline->OnTheatrePlaybackStateChanged.Remove(PlaybackHandle);
		PlaybackHandle.Reset();
		bViewingPlayback = false;
	}

	void OnPlaybackStateChanged(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState)
	{
		ITheatreViewportService* ViewportService = GetTheatreViewportService();
		AActor* VCamActor = Actor.Get();
		if (!ViewportService || !VCamActor)
			return;

		if (NewState == ETheatrePlaybackState::Playing)
		{
			// Recording plays the timeline too (StartCapture's countdown) -- that must stay on the VCam.
			if (UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown())
				return;
			// Recorded sections, not counting the empty one prepared for the next recording.
			UTheatreVCamTake* SessionTake = Take.Get();
			const int32 Recorded = SessionTake ? SessionTake->GetNumSections() - (UTheatreVCamTake::IsCaptureArmed() ? 1 : 0) : 0;
			if (Recorded <= 0)
			{
				UE_LOG(LogTemp, Log, TEXT("VCam: playback with no recorded take - staying on the live VCam (framing preview)."));
				return;
			}
			if (AActor* ShotCamera = ResolveShotCamera())
			{
				ViewportService->SetPilotActor(ShotCamera);
				bViewingPlayback = true;
				UE_LOG(LogTemp, Log, TEXT("VCam: playback - viewing through the shot camera %s."), *ShotCamera->GetName());
			}
		}
		else if (bViewingPlayback)
		{
			bViewingPlayback = false;
			ViewportService->SetPilotActor(VCamActor);
			UE_LOG(LogTemp, Log, TEXT("VCam: playback stopped - viewport back on the VCam."));
		}
	}
}


/** One recording: samples the session's VCam actor on every timeline frame between the end of the
 *  countdown and Stop, then bakes the section + USD take. Does not own the VCam actor. */
class FVCamCaptureWorker
{
public:

	FVCamCaptureWorker(UTheatreVCamTake* InTake, FStructView InSection, AActor* InVCam);
	~FVCamCaptureWorker();

	bool IsForSection(const TInstancedStruct<FTheatreCameraSection>& InSection) const;

	void TimelineTick(FFrameNumber PrevFrame, FFrameNumber NextFrame);
	void EndCapture();

	void SetWorkCompleted(bool bInWorkCompleted) {bWorkCompleted = bInWorkCompleted;}

	/** Called when the countdown ends, after the rewind and before Play: from here on every timeline
	 *  frame is sampled. Until then the worker is only pending (section created, waiting for Record)
	 *  and ignores time changes -- otherwise scrubbing while connecting the phone recorded junk keys. */
	void BeginSampling()
	{
		VCamTransforms.Reset();
		RenderSamples.Reset();
		bSampling = true;
		// Sampled once per RENDER frame at the stage time that frame showed, then resampled onto whole
		// frames at the end -- like the Controller recorder. Sampling on OnTheatreTimeChanged gave every
		// timeline frame crossed in one render tick the SAME pose (stair-steps below 24 fps renders).
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FVCamCaptureWorker::SampleRenderFrame);
		// Only the shot's frames are recorded: when playback stops on its own (the shot reached its
		// end), finish the take instead of looking like it's still recording while nothing is captured.
		if (TheatreTimeline)
			TheatreTimeline->OnTheatrePlaybackStateChanged.AddRaw(this, &FVCamCaptureWorker::OnPlaybackStateChanged);
	}
	void OnPlaybackStateChanged(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState);
	bool IsSampling() const { return bSampling; }
	bool IsValid() const { return VCamActor.IsValid() && CameraComponent && TheatreTimeline; }
	UTheatreVCamTake* GetTake() const { return Take; }

protected:

	/** Per-render-frame samples (SampleRenderFrame), resampled into VCamTransforms in EndCapture. */
	void SampleRenderFrame();
	TArray<FTheatreTimedPose> RenderSamples;
	FDelegateHandle EndFrameHandle;

	TMap<FFrameNumber, FTransformInfo> VCamTransforms;
	UTheatreVCamTake* Take = nullptr;
	TWeakObjectPtr<AActor> VCamActor;
	UCameraComponent* CameraComponent = nullptr;
	FStructView Section;
	bool bWorkCompleted = false;
	bool bSampling = false;

private:
	UTheatreTimeline* TheatreTimeline = nullptr;
};

TSharedPtr<FVCamCaptureWorker> VCamCaptureWorker;

namespace VCamSelectionWatch
{
	FDelegateHandle Handle;

	/** Selecting a different camera ends the VCam session: the operator has moved on, so the phone
	 *  stream shouldn't keep running on the old one. Ignored while counting down or recording -- a stray
	 *  click must not kill a take in progress. */
	void OnSelectionChanged(UObject* SelectionObject)
	{
		if (!GEditor || !VCamSession::IsActive() || SelectionObject != GEditor->GetSelectedActors())
			return;
		if (UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown())
			return;

		UTheatreVCamTake* Take = VCamSession::Take.Get();
		AActor* VCamActor = VCamSession::Actor.Get();
		AUsdStageActor* StageActor = Take && Take->GetParentShot() ? Take->GetParentShot()->GetUsdStageActor() : nullptr;

		for (FSelectionIterator It(*GEditor->GetSelectedActors()); It; ++It)
		{
			AActor* Actor = Cast<AActor>(*It);
			if (!Actor || Actor == VCamActor)
				continue;
			if (!Cast<ACameraActor>(Actor) && !Actor->FindComponentByClass<UCameraComponent>())
				continue;

			// Re-selecting the VCam's own camera prim keeps it running.
			const FString Prim = StageActor ? StageActor->GetSourcePrimPath(Actor) : FString();
			if (Take && !Prim.IsEmpty() && Prim == Take->GetParentPrimPath())
				continue;

			// Deferred: don't destroy actors / move the viewport pilot from inside a selection broadcast.
			// Bound to THIS session: if something starts a new one before the tick (e.g. the console
			// opening on another VCam camera), that one must survive.
			TWeakObjectPtr<UTheatreVCamTake> WeakTake = Take;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakTake](float)
			{
				if (WeakTake.IsValid() && UTheatreVCamTake::GetSessionTake() == WeakTake.Get()
					&& !UTheatreVCamTake::IsRecording() && !UTheatreVCamTake::IsCountingDown())
				{
					UTheatreVCamTake::EndSession(TEXT("another camera was selected"));
					STheatreToast::Show(FText::FromString(TEXT("VCam stopped - another camera was selected.")));
				}
				return false;
			}));
			return;
		}
	}

	void Start()
	{
		if (!Handle.IsValid())
			Handle = USelection::SelectionChangedEvent.AddStatic(&OnSelectionChanged);
	}

	void Stop()
	{
		if (Handle.IsValid())
		{
			USelection::SelectionChangedEvent.Remove(Handle);
			Handle.Reset();
		}
	}
}

/**
 * The phone's record button, handled in C++. The HUD's VCamRecordButton injects MvlTakeRecorder's
 * MvlToggleRecording input action into the VCam's input component; MvlTakeRecorderModifier's
 * Blueprint graph was meant to turn that into a bridge call, but logs show it never arrives. Binding
 * the same actions here makes the button work regardless, and logs every press for diagnosis.
 */
namespace VCamDeviceRecord
{
	const TCHAR* ToggleActionPath = TEXT("/Theatre/Modifiers/MvlTakeRecorderModifier/Inputs/MvlToggleRecording.MvlToggleRecording");
	const TCHAR* StartActionPath  = TEXT("/Theatre/Modifiers/MvlTakeRecorderModifier/Inputs/MvlStartRecording.MvlStartRecording");
	const TCHAR* StopActionPath   = TEXT("/Theatre/Modifiers/MvlTakeRecorderModifier/Inputs/MvlStopRecording.MvlStopRecording");

	/** One press can arrive twice (this binding + the Blueprint's bridge call); ignore the echo. */
	constexpr double DebounceSeconds = 0.5;
	double LastRequestTime = -1.0;

	/** A take can end on its own (shot reached its end) just as the operator presses the phone's
	 *  button to stop it; that press must not toggle a new take into existence. */
	constexpr double RestartGuardSeconds = 1.5;
	double LastStopTime = -1.0;

	TWeakObjectPtr<UEnhancedInputComponent> BoundInput;
	TArray<uint32> BindingHandles;
	FTSTicker::FDelegateHandle BindRetryHandle;

	void Unbind()
	{
		if (BindRetryHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(BindRetryHandle);
			BindRetryHandle.Reset();
		}
		if (UEnhancedInputComponent* Input = BoundInput.Get())
		{
			for (uint32 Handle : BindingHandles)
				Input->RemoveBindingByHandle(Handle);
		}
		BindingHandles.Reset();
		BoundInput.Reset();
	}

	bool TryBind(AActor* VCamActor)
	{
		UVCamComponent* VCam = VCamActor ? VCamActor->FindComponentByClass<UVCamComponent>() : nullptr;
		UEnhancedInputComponent* Input = VCam ? Cast<UEnhancedInputComponent>(VCam->GetInputComponent()) : nullptr;
		if (!Input)
			return false; // the VCam initializes its input component a frame or so after spawning

		const TPair<const TCHAR*, EVCamRecordRequest> Actions[] = {
			{ ToggleActionPath, EVCamRecordRequest::Toggle },
			{ StartActionPath,  EVCamRecordRequest::Start },
			{ StopActionPath,   EVCamRecordRequest::Stop },
		};
		for (const TPair<const TCHAR*, EVCamRecordRequest>& Entry : Actions)
		{
			const UInputAction* Action = LoadObject<UInputAction>(nullptr, Entry.Key);
			if (!Action)
			{
				UE_LOG(LogTemp, Warning, TEXT("VCam: record input action %s not found - phone record button won't reach Theatre."), Entry.Key);
				continue;
			}
			const EVCamRecordRequest Request = Entry.Value;
			const FString ActionName = Action->GetName();
			BindingHandles.Add(Input->BindActionInstanceLambda(Action, ETriggerEvent::Started,
				[Request, ActionName](const FInputActionInstance&)
				{
					UE_LOG(LogTemp, Log, TEXT("VCam: phone record action received (%s)."), *ActionName);
					UTheatreVCamTake::HandleDeviceRecordRequest(Request, *ActionName);
				}).GetHandle());
		}
		BoundInput = Input;
		UE_LOG(LogTemp, Log, TEXT("VCam: phone record button bound (%d actions)."), BindingHandles.Num());
		return true;
	}

	/** Bind now, or retry each tick for a few seconds until the VCam's input component exists. */
	void Bind(AActor* VCamActor)
	{
		Unbind();
		if (TryBind(VCamActor))
			return;

		TWeakObjectPtr<AActor> WeakActor = VCamActor;
		const double GiveUpAt = FPlatformTime::Seconds() + 5.0;
		BindRetryHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakActor, GiveUpAt](float)
		{
			if (!WeakActor.IsValid())
			{
				BindRetryHandle.Reset();
				return false;
			}
			if (TryBind(WeakActor.Get()))
			{
				BindRetryHandle.Reset();
				return false;
			}
			if (FPlatformTime::Seconds() > GiveUpAt)
			{
				UE_LOG(LogTemp, Warning, TEXT("VCam: the VCam's input component never became available - phone record button won't reach Theatre."));
				BindRetryHandle.Reset();
				return false;
			}
			return true;
		}));
	}
}

/**
 * Epic's Lens modifier answers the gesture layer's DoubleTap (line-trace autofocus -- finds nothing on
 * Theatre's collision-less characters, logs "Auto Focus failed to find a target") and DoubleTapHold
 * (its own tracking focus, with its own on-screen target). Theatre's tap focus (VCamTapFocus) owns
 * taps on the image, so those two bindings are removed from the VCam's input component; every other
 * gesture (pinch, joysticks...) is untouched. Re-checked periodically: modifiers can re-bind when they
 * re-initialize.
 */
namespace VCamGestureMute
{
	void Apply(UVCamComponent* VCam)
	{
		UEnhancedInputComponent* Input = VCam ? Cast<UEnhancedInputComponent>(VCam->GetInputComponent()) : nullptr;
		if (!Input)
			return;
		TArray<uint32> Handles;
		for (const TUniquePtr<FEnhancedInputActionEventBinding>& Binding : Input->GetActionEventBindings())
		{
			const UInputAction* Action = Binding.IsValid() ? Binding->GetAction() : nullptr;
			if (Action && (Action->GetFName() == TEXT("DoubleTap") || Action->GetFName() == TEXT("DoubleTapHold")))
				Handles.Add(Binding->GetHandle());
		}
		for (uint32 Handle : Handles)
			Input->RemoveBindingByHandle(Handle);
		if (Handles.Num() > 0)
			UE_LOG(LogTemp, Log, TEXT("VCam: removed %d stock double-tap gesture binding(s) (Lens autofocus/tracking) - Theatre's tap focus handles taps."), Handles.Num());
	}
}

/**
 * Joysticks <-> phone motion. Phone motion reaches the VCam as Live Link data on the subject Pixel
 * Streaming creates for the session; the VCam component applies it only while its LiveLinkSubject
 * names that subject. So: Joysticks mode = Joysticks modifier on + subject cleared (tracking ignored);
 * PhoneMotion = Joysticks modifier off + subject restored. Neither moves the camera on the switch --
 * it continues from where it is.
 */
namespace VCamRecordButtonFix { void FixHudsFor(UVCamComponent* VCam); void SyncRecordingState(AActor* VCamActor); }

/**
 * Tap to focus: a quick single tap on the phone image racks focus to what's under the finger,
 * characters first. Epic's Lens modifier has a double-tap autofocus, but it line-traces against
 * collision and Theatre's USD characters have none, so it finds nothing. Here the tap is read from
 * Pixel Streaming's raw touch messages (passed on unchanged, so the HUD still gets them), turned into a
 * ray from the VCam camera, and tested against skinned meshes' bounds; the world trace is the fallback
 * for sets/props with collision. Taps near the edges are ignored -- that's where the HUD's buttons and
 * joysticks are.
 */
namespace VCamTapFocus
{
	constexpr double MaxTapSeconds = 0.35;
	constexpr double MaxTapTravel = 0.03;    // normalized screen units
	constexpr double EdgeMarginX = 0.18;     // ear menus, joysticks
	constexpr double EdgeMarginY = 0.12;     // top/bottom HUD bars

	struct FTouch { FVector2D Start; double Time = 0.0; };
	TMap<uint8, FTouch> ActiveTouches;
	bool bMultiTouchGesture = false;
	TArray<TWeakPtr<IPixelStreamingInputHandler>> HookedHandlers;
	TArray<TWeakPtr<SWidget>> Exclusions; // see UTheatreVCamTake::AddTapFocusExclusion

	/** True if the tap landed on a widget registered as a tap-focus exclusion (HUD controls). */
	bool IsOnExcludedWidget(const TSharedPtr<FSceneViewport>& SceneViewport, const FVector2D& Normalized)
	{
		TSharedPtr<SViewport> ViewportWidget = SceneViewport.IsValid() ? SceneViewport->GetViewportWidget().Pin() : nullptr;
		if (!ViewportWidget.IsValid())
			return false;
		const FGeometry& ViewportGeometry = ViewportWidget->GetTickSpaceGeometry();
		const FVector2D Absolute = ViewportGeometry.LocalToAbsolute(Normalized * ViewportGeometry.GetLocalSize());
		Exclusions.RemoveAll([](const TWeakPtr<SWidget>& W) { return !W.IsValid(); });
		for (const TWeakPtr<SWidget>& Weak : Exclusions)
		{
			TSharedPtr<SWidget> Widget = Weak.Pin();
			if (Widget->GetVisibility().IsVisible() && Widget->GetTickSpaceGeometry().IsUnderLocation(Absolute))
				return true;
		}
		return false;
	}

	/** Ray entry/exit along Dir (unit) through Box; false if it misses or the box is behind. */
	bool RayBox(const FBox& Box, const FVector& Origin, const FVector& Dir, double& OutEnter, double& OutExit)
	{
		double TMin = 0.0, TMax = UE_BIG_NUMBER;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (FMath::IsNearlyZero(Dir[Axis]))
			{
				if (Origin[Axis] < Box.Min[Axis] || Origin[Axis] > Box.Max[Axis])
					return false;
				continue;
			}
			double T1 = (Box.Min[Axis] - Origin[Axis]) / Dir[Axis];
			double T2 = (Box.Max[Axis] - Origin[Axis]) / Dir[Axis];
			if (T1 > T2) Swap(T1, T2);
			TMin = FMath::Max(TMin, T1);
			TMax = FMath::Min(TMax, T2);
			if (TMin > TMax)
				return false;
		}
		OutEnter = TMin;
		OutExit = TMax;
		return true;
	}

	/**
	 * Focus lock: a tap on a character locks focus onto it, and focus follows it every frame while
	 * it animates. Follows the BONE that was tapped -- USD characters animate their skeleton, not the
	 * component, so the component's own transform wouldn't move. A tap on another character moves
	 * the lock; taps elsewhere are ignored. Held (not followed) while the character is out of frame. Released when the character goes away or focus is changed
	 * by other means (ruler / dial / console) -- a manual change means the operator took focus back.
	 */
	namespace Lock
	{
		constexpr double ManualOverrideGraceSeconds = 0.6; // Epic's own tap gestures may write focus once
		constexpr float ManualOverrideToleranceCm = 1.f;

		TWeakObjectPtr<const USkinnedMeshComponent> Mesh;
		FName Bone;
		FString What;
		double StartTime = 0.0;
		float LastSetDistance = -1.f;
		FTSTicker::FDelegateHandle Ticker;

		/** Writes the focus distance without logging (it runs every frame). */
		void SetFocusQuiet(AActor* VCamActor, UCineCameraComponent* Cine, float Distance)
		{
			Cine->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
			Cine->FocusSettings.ManualFocusDistance = Distance;
			UVCamComponent* VCam = VCamActor->FindComponentByClass<UVCamComponent>();
			UObject* Lens = VCam ? VCam->GetModifierByName(TEXT("Lens")) : nullptr;
			if (FNumericProperty* Prop = Lens ? CastField<FNumericProperty>(Lens->GetClass()->FindPropertyByName(TEXT("FocusDistance"))) : nullptr)
				Prop->SetFloatingPointPropertyValue(Prop->ContainerPtrToValuePtr<void>(Lens), Distance);
		}

		/** Focus distance to the locked bone: along the lens axis (to the focal plane). */
		float DistanceTo(const UCineCameraComponent* Cine, const USkinnedMeshComponent* Target)
		{
			const FVector Point = Bone.IsNone() ? Target->Bounds.Origin : Target->GetBoneLocation(Bone);
			return FMath::Max(1.0, FVector::DotProduct(Point - Cine->GetComponentLocation(), Cine->GetForwardVector()));
		}

		/** Is the locked bone inside the VCam's frame (sensor field of view), in front of the lens? */
		bool IsInFrame(const UCineCameraComponent* Cine, const USkinnedMeshComponent* Target)
		{
			const FVector Point = Bone.IsNone() ? Target->Bounds.Origin : Target->GetBoneLocation(Bone);
			const FVector Local = Cine->GetComponentTransform().InverseTransformPositionNoScale(Point);
			if (Local.X <= KINDA_SMALL_NUMBER)
				return false;
			const float TanH = FMath::Tan(FMath::DegreesToRadians(FMath::Clamp(Cine->FieldOfView, 1.f, 179.f) * 0.5f));
			const float TanV = TanH / FMath::Max(Cine->AspectRatio, 0.01f);
			return FMath::Abs(Local.Y) <= Local.X * TanH && FMath::Abs(Local.Z) <= Local.X * TanV;
		}

		void Stop(const TCHAR* Why, bool bAnnounce = true)
		{
			if (Ticker.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
				Ticker.Reset();
				UE_LOG(LogTemp, Log, TEXT("VCam: focus lock on %s released (%s)."), *What, Why);
				if (bAnnounce)
					STheatreToast::Show(FText::FromString(FString::Printf(TEXT("VCam focus lock released (%s)"), Why)), 2.f);
			}
			Mesh.Reset();
		}

		void Start(AActor* VCamActor, UCineCameraComponent* Cine, const USkinnedMeshComponent* Target, FName InBone, const FString& InWhat)
		{
			if (Ticker.IsValid() && Mesh.Get() == Target && Bone == InBone)
				return; // already locked there (a tap can arrive twice)
			Stop(TEXT("new lock"), /*bAnnounce*/ false);
			Mesh = Target;
			Bone = InBone;
			What = InWhat;
			StartTime = FPlatformTime::Seconds();

			// Focus right away, then every frame.
			LastSetDistance = DistanceTo(Cine, Target);
			SetFocusQuiet(VCamActor, Cine, LastSetDistance);
			UE_LOG(LogTemp, Log, TEXT("VCam: focus locked on %s (bone %s), %.2f m."), *What, *Bone.ToString(), LastSetDistance / 100.f);
			STheatreToast::Show(FText::FromString(FString::Printf(TEXT("VCam focus locked: %s"), *What)), 2.f);

			Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				AActor* SessionVCam = VCamSession::Actor.Get();
				UCineCameraComponent* SessionCine = SessionVCam ? SessionVCam->FindComponentByClass<UCineCameraComponent>() : nullptr;
				const USkinnedMeshComponent* Locked = Mesh.Get();
				if (!SessionCine || !Locked || !Locked->IsRegistered())
				{
					Ticker.Reset(); // returning false removes it
					Mesh.Reset();
					UE_LOG(LogTemp, Log, TEXT("VCam: focus lock on %s ended (session or character gone)."), *What);
					return false;
				}
				if (FPlatformTime::Seconds() - StartTime > ManualOverrideGraceSeconds
					&& !FMath::IsNearlyEqual(SessionCine->FocusSettings.ManualFocusDistance, LastSetDistance, ManualOverrideToleranceCm))
				{
					Ticker.Reset();
					Mesh.Reset();
					UE_LOG(LogTemp, Log, TEXT("VCam: focus lock on %s released (focus changed by hand)."), *What);
					STheatreToast::Show(FText::FromString(TEXT("VCam focus lock released (focus changed by hand)")), 2.f);
					return false;
				}
				// Target out of frame (or behind the lens): HOLD the last focus instead of following it, so
				// what is still in shot stays sharp; it picks the target up again when it comes back.
				if (!IsInFrame(SessionCine, Locked))
				{
					SetFocusQuiet(SessionVCam, SessionCine, LastSetDistance);
					return true;
				}
				LastSetDistance = DistanceTo(SessionCine, Locked);
				SetFocusQuiet(SessionVCam, SessionCine, LastSetDistance);
				return true;
			}));
		}
	}

	/**
	 * Which character is under the tap, precisely: the tap ray is tested against every character's
	 * SKELETON (each bone-to-parent segment, thickened to a body-part radius), not its bounding box --
	 * boxes of characters standing side by side overlap, so a box test picked whichever was nearer
	 * even when the finger was on the other one. Of the segments the ray passes through, the one
	 * nearest the camera wins (a character in front hides the one behind). A tap that misses every
	 * body picks nothing.
	 */
	struct FCharacterHit
	{
		const USkinnedMeshComponent* Mesh = nullptr;
		FName Bone;
		FVector Point = FVector::ZeroVector;
		double RayT = UE_BIG_NUMBER;
	};

	constexpr double BodyRadiusCm = 12.0;          // around each bone segment
	constexpr double BodyRadiusPerCm = 0.012;      // ...growing with distance (~0.7 deg) so far characters stay tappable
	constexpr double BoundsSlackCm = 30.0;
	constexpr double MaxBodySegmentCm = 60.0;      // fallback only: longer segments are skipped

	FCharacterHit PickCharacter(UWorld* World, const AActor* Ignore, const FVector& Origin, const FVector& Dir)
	{
		FCharacterHit Best;
		const FVector RayEnd = Origin + Dir * 1.0e7;
		for (TObjectIterator<USkinnedMeshComponent> It; It; ++It)
		{
			const USkinnedMeshComponent* Mesh = *It;
			if (Mesh->GetWorld() != World || !Mesh->IsRegistered() || !Mesh->IsVisible() || Mesh->GetOwner() == Ignore)
				continue;
#if WITH_EDITOR
			if (Mesh->GetOwner() && Mesh->GetOwner()->IsHiddenEd())
				continue;
#endif
			double Enter, Exit;
			if (!RayBox(Mesh->Bounds.GetBox().ExpandBy(BoundsSlackCm), Origin, Dir, Enter, Exit))
				continue; // nowhere near this character

			// Bone 0 is skipped: a USD root bone can stay at the origin while the body walks away, and
			// its segment to the hips would span empty space.
			for (int32 i = 1; i < Mesh->GetNumBones(); ++i)
			{
				const FName BoneName = Mesh->GetBoneName(i);
				const FName ParentName = Mesh->GetParentBone(BoneName);
				const FVector A = Mesh->GetBoneLocation(BoneName);
				const FVector B = ParentName.IsNone() || Mesh->GetBoneIndex(ParentName) == 0 ? A : Mesh->GetBoneLocation(ParentName);
				// Body segments are short; a long one is a cloth/helper bone whose parent sits elsewhere
				// (one stretched sleeve bone used to swallow taps across the screen).
				if (FVector::DistSquared(A, B) > FMath::Square(MaxBodySegmentCm))
					continue;
				FVector OnRay, OnBone;
				FMath::SegmentDistToSegmentSafe(Origin, RayEnd, B, A, OnRay, OnBone);
				const double T = FVector::DotProduct(OnRay - Origin, Dir);
				if (T <= 0.0)
					continue;
				const double Miss = FVector::Dist(OnRay, OnBone);
				if (Miss <= BodyRadiusCm + T * BodyRadiusPerCm)
				{
					if (T < Best.RayT)
						Best = { Mesh, BoneName, OnBone, T };
				}
			}
		}
		return Best;
	}

	/** Two-sided ray/triangle test (Moller-Trumbore). OutT is along Dir (in Dir's units). */
	bool RayTriangle(const FVector3f& O, const FVector3f& D, const FVector3f& V0, const FVector3f& V1, const FVector3f& V2, float& OutT)
	{
		const FVector3f E1 = V1 - V0, E2 = V2 - V0;
		const FVector3f P = FVector3f::CrossProduct(D, E2);
		const float Det = FVector3f::DotProduct(E1, P);
		if (FMath::Abs(Det) < UE_KINDA_SMALL_NUMBER)
			return false;
		const float InvDet = 1.f / Det;
		const FVector3f S = O - V0;
		const float U = FVector3f::DotProduct(S, P) * InvDet;
		if (U < 0.f || U > 1.f)
			return false;
		const FVector3f Q = FVector3f::CrossProduct(S, E1);
		const float V = FVector3f::DotProduct(D, Q) * InvDet;
		if (V < 0.f || U + V > 1.f)
			return false;
		OutT = FVector3f::DotProduct(E2, Q) * InvDet;
		return OutT > 0.f;
	}

	/**
	 * Triangle-exact: tests the tap ray against each character's actual mesh triangles in its CURRENT
	 * animated pose (CPU-skinned on the spot -- Theatre runs as an editor, which keeps skeletal mesh
	 * vertex data on the CPU). The first triangle the ray meets decides, so a character in front
	 * blocks the one behind exactly where its body is, and a visible sliver of the one behind (an
	 * ear) still selects it. bAnyTested false: no character had CPU mesh data -- caller falls back.
	 */
	FCharacterHit PickCharacterByMesh(UWorld* World, const AActor* Ignore, const FVector& Origin, const FVector& Dir, bool& bAnyTested)
	{
		bAnyTested = false;
		FCharacterHit Best;
		for (TObjectIterator<USkinnedMeshComponent> It; It; ++It)
		{
			USkinnedMeshComponent* Mesh = *It;
			if (Mesh->GetWorld() != World || !Mesh->IsRegistered() || !Mesh->IsVisible() || Mesh->GetOwner() == Ignore || !Mesh->GetSkinnedAsset())
				continue;
#if WITH_EDITOR
			if (Mesh->GetOwner() && Mesh->GetOwner()->IsHiddenEd())
				continue;
#endif
			double Enter, Exit;
			if (!RayBox(Mesh->Bounds.GetBox(), Origin, Dir, Enter, Exit) || Enter >= Best.RayT)
				continue; // ray misses its bounds, or it's entirely behind a hit already found

			FSkeletalMeshRenderData* RenderData = Mesh->GetSkeletalMeshRenderData();
			if (!RenderData || RenderData->LODRenderData.IsEmpty())
				continue;
			const int32 LOD = 0; // most detailed
			const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LOD];
			FSkinWeightVertexBuffer* Weights = Mesh->GetSkinWeightBuffer(LOD);
			if (!Weights || LODData.GetNumVertices() == 0 || !LODData.StaticVertexBuffers.PositionVertexBuffer.GetVertexData())
				continue; // no CPU copy of the mesh
			TArray<uint32> Indices;
			LODData.MultiSizeIndexContainer.GetIndexBuffer(Indices);
			if (Indices.Num() < 3)
				continue;

			TArray<FMatrix44f> RefToLocals;
			Mesh->CacheRefToLocalMatrices(RefToLocals);
			TArray<FVector3f> Positions;
			USkinnedMeshComponent::ComputeSkinnedPositions(Mesh, Positions, RefToLocals, LODData, *Weights);
			if (Positions.Num() != (int32)LODData.GetNumVertices())
				continue;
			bAnyTested = true;

			// Skinned positions are in component space: bring the ray there.
			const FTransform& ToWorld = Mesh->GetComponentTransform();
			const FVector3f LocalOrigin(ToWorld.InverseTransformPosition(Origin));
			const FVector3f LocalDir(ToWorld.InverseTransformVector(Dir));
			float BestLocalT = UE_BIG_NUMBER;
			for (int32 i = 0; i + 2 < Indices.Num(); i += 3)
			{
				float T;
				if (RayTriangle(LocalOrigin, LocalDir, Positions[Indices[i]], Positions[Indices[i + 1]], Positions[Indices[i + 2]], T) && T < BestLocalT)
					BestLocalT = T;
			}
			if (BestLocalT >= UE_BIG_NUMBER)
				continue;
			const FVector HitWorld = ToWorld.TransformPosition(FVector(LocalOrigin + LocalDir * BestLocalT));
			const double RayT = FVector::DotProduct(HitWorld - Origin, Dir);
			if (RayT >= Best.RayT)
				continue;

			// The lock follows the bone nearest the touched point (root skipped, see PickCharacter).
			FName NearestBone = NAME_None;
			double NearestDistSq = UE_BIG_NUMBER;
			for (int32 b = 1; b < Mesh->GetNumBones(); ++b)
			{
				const FName BoneName = Mesh->GetBoneName(b);
				const double DistSq = FVector::DistSquared(Mesh->GetBoneLocation(BoneName), HitWorld);
				if (DistSq < NearestDistSq)
				{
					NearestDistSq = DistSq;
					NearestBone = BoneName;
				}
			}
			Best = { Mesh, NearestBone, HitWorld, RayT };
		}
		return Best;
	}

	/** A tap on a character locks focus onto it (see Lock). Anything else is ignored. */
	void FocusAt(const FVector2D& Normalized)
	{
		AActor* VCamActor = VCamSession::Actor.Get();
		UVCamComponent* VCam = VCamActor ? VCamActor->FindComponentByClass<UVCamComponent>() : nullptr;
		UCineCameraComponent* Cine = VCamActor ? VCamActor->FindComponentByClass<UCineCameraComponent>() : nullptr;
		if (!VCam || !Cine || !VCamActor->GetWorld())
			return;

		// The phone shows the streamed viewport; touch coordinates are normalized over it.
		TSharedPtr<FSceneViewport> SceneViewport;
		for (UVCamOutputProviderBase* Provider : VCam->GetOutputProviders())
		{
			if (Provider && Provider->GetTargetSceneViewport().IsValid())
			{
				SceneViewport = Provider->GetTargetSceneViewport();
				break;
			}
		}
		const FIntPoint Size = SceneViewport.IsValid() ? SceneViewport->GetSizeXY() : FIntPoint::ZeroValue;
		if (Size.X <= 0 || Size.Y <= 0)
			return;
		if (IsOnExcludedWidget(SceneViewport, Normalized))
			return; // a HUD control (e.g. the lens chips/ruler) took this tap

		// Same projection the viewport renders the VCam camera with (aspect constraint included).
		FMinimalViewInfo View;
		Cine->GetCameraView(0.f, View);
		FSceneViewProjectionData Projection;
		Projection.ViewOrigin = View.Location;
		Projection.ViewRotationMatrix = FInverseRotationMatrix(View.Rotation) * FMatrix(
			FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
		Projection.SetViewRectangle(FIntRect(0, 0, Size.X, Size.Y));
		FMinimalViewInfo::CalculateProjectionMatrixGivenView(View, AspectRatio_MaintainXFOV, SceneViewport.Get(), Projection);
		FVector Origin, Dir;
		FSceneView::DeprojectScreenToWorld(Normalized * FVector2D(Size), Projection.GetConstrainedViewRect(),
			Projection.ComputeViewProjectionMatrix().InverseFast(), Origin, Dir);
		Dir = Dir.GetSafeNormal();
		UWorld* World = VCamActor->GetWorld();

		// Triangle-exact pick; the rougher skeleton test only if no character had CPU mesh data.
		bool bMeshTested = false;
		FCharacterHit Character = PickCharacterByMesh(World, VCamActor, Origin, Dir, bMeshTested);
		if (!bMeshTested)
		{
			Character = PickCharacter(World, VCamActor, Origin, Dir);
			UE_LOG(LogTemp, Log, TEXT("VCam: tap pick fell back to the skeleton test (no CPU mesh data)."));
		}
		// A set piece WITH collision in front of the character hides it (props without collision can't
		// be traced, so they don't block).
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(VCamTapFocus), true, VCamActor);
		if (Character.Mesh && World->LineTraceSingleByChannel(Hit, Origin, Origin + Dir * 1.0e7, ECC_Visibility, Params)
			&& Hit.GetComponent() != Character.Mesh && Hit.Distance + 1.0 < Character.RayT)
		{
			UE_LOG(LogTemp, Log, TEXT("VCam: tap on %s is hidden behind %s - ignored."), *GetNameSafe(Character.Mesh), *GetNameSafe(Hit.GetActor()));
			Character = FCharacterHit();
		}

		if (Character.Mesh)
		{
			const FString What = Character.Mesh->GetOwner() && Character.Mesh->GetOwner()->IsA<AUsdStageActor>()
				? Character.Mesh->GetName() : GetNameSafe(Character.Mesh->GetOwner());
			UE_LOG(LogTemp, Log, TEXT("VCam: tap at (%.2f, %.2f) -> character %s, bone %s (%s)."), Normalized.X, Normalized.Y, *What,
				*Character.Bone.ToString(), bMeshTested ? TEXT("mesh triangles") : TEXT("skeleton test"));
			Lock::Start(VCamActor, Cine, Character.Mesh, Character.Bone, What);
			return;
		}
		// Strictly characters (by request): a tap anywhere else -- a miss, the set, a prop, a character
		// hidden behind a wall -- changes nothing, and any lock stays.
		UE_LOG(LogTemp, Log, TEXT("VCam: tap at (%.2f, %.2f) - not on a character, ignored."), Normalized.X, Normalized.Y);
	}

	/** Pixel Streaming touch payload: uint8 count, then per touch uint16 x, uint16 y (0..65535 over the
	 *  streamed image), uint8 index, uint8 force, uint8 valid. */
	template <typename FnType>
	void ForEachTouch(FMemoryReader Message, FnType&& Fn)
	{
		uint8 Num = 0;
		Message << Num;
		for (uint8 i = 0; i < Num && !Message.AtEnd(); ++i)
		{
			uint16 X = 0, Y = 0;
			uint8 Index = 0, Force = 0, bValid = 0;
			Message << X << Y << Index << Force << bValid;
			Fn(Index, FVector2D(X / 65535.0, Y / 65535.0));
		}
	}

	void OnTouchStart(FMemoryReader Message)
	{
		const double Now = FPlatformTime::Seconds();
		ForEachTouch(Message, [Now](uint8 Index, const FVector2D& Pos) { ActiveTouches.Add(Index, { Pos, Now }); });
		bMultiTouchGesture |= ActiveTouches.Num() > 1;
	}

	void OnTouchEnd(FMemoryReader Message)
	{
		const double Now = FPlatformTime::Seconds();
		ForEachTouch(Message, [Now](uint8 Index, const FVector2D& Pos)
		{
			FTouch Touch;
			if (!ActiveTouches.RemoveAndCopyValue(Index, Touch))
				return;
			const bool bTap = !bMultiTouchGesture && Now - Touch.Time <= MaxTapSeconds
				&& FVector2D::Distance(Pos, Touch.Start) <= MaxTapTravel
				&& Pos.X > EdgeMarginX && Pos.X < 1.0 - EdgeMarginX
				&& Pos.Y > EdgeMarginY && Pos.Y < 1.0 - EdgeMarginY;
			if (bTap)
			{
				AsyncTask(ENamedThreads::GameThread, [Pos]() { FocusAt(Pos); });
			}
		});
		if (ActiveTouches.IsEmpty())
			bMultiTouchGesture = false;
	}

	/** Wrap the streamers' touch handlers (once per handler); the originals still run first. */
	void TryInstall()
	{
		IPixelStreamingModule* PixelStreaming = FModuleManager::GetModulePtr<IPixelStreamingModule>(TEXT("PixelStreaming"));
		if (!PixelStreaming)
			return;
		HookedHandlers.RemoveAll([](const TWeakPtr<IPixelStreamingInputHandler>& H) { return !H.IsValid(); });
		for (const FString& StreamerId : PixelStreaming->GetStreamerIds())
		{
			TSharedPtr<IPixelStreamingStreamer> Streamer = PixelStreaming->FindStreamer(StreamerId);
			TSharedPtr<IPixelStreamingInputHandler> Input = Streamer.IsValid() ? Streamer->GetInputHandler().Pin() : nullptr;
			if (!Input.IsValid() || HookedHandlers.ContainsByPredicate([&Input](const TWeakPtr<IPixelStreamingInputHandler>& H) { return H.Pin() == Input; }))
				continue;
			IPixelStreamingInputHandler::MessageHandlerFn ExistingStart = Input->FindMessageHandler(TEXT("TouchStart"));
			IPixelStreamingInputHandler::MessageHandlerFn ExistingEnd = Input->FindMessageHandler(TEXT("TouchEnd"));
			if (!ExistingStart || !ExistingEnd)
				continue;
			Input->RegisterMessageHandler(TEXT("TouchStart"), [ExistingStart](FString SourceId, FMemoryReader Message)
			{
				ExistingStart(SourceId, Message);
				OnTouchStart(Message);
			});
			Input->RegisterMessageHandler(TEXT("TouchEnd"), [ExistingEnd](FString SourceId, FMemoryReader Message)
			{
				ExistingEnd(SourceId, Message);
				OnTouchEnd(Message);
			});
			HookedHandlers.Add(Input);
			UE_LOG(LogTemp, Log, TEXT("VCam: tap to focus listening on streamer '%s'."), *StreamerId);
		}
	}

	void Reset()
	{
		ActiveTouches.Reset();
		bMultiTouchGesture = false;
		Lock::Stop(TEXT("new session"), /*bAnnounce*/ false);
	}
}

namespace VCamControl
{
	// Phone motion is the VCam's only mode (the Joysticks/Phone toggle was removed by request). The
	// Joysticks mode code path is kept for SetVCamControlMode callers but nothing switches to it.
	EVCamControlMode Mode = EVCamControlMode::PhoneMotion;
	FLiveLinkSubjectName SavedSubject;
	bool bTrackingSeen = false;
	FTSTicker::FDelegateHandle WatchHandle;

	/** Phone motion arrives as Pixel Streaming "ARKitTransform" messages (ARCore uses the same message).
	 *  VCam's handler logs nothing, so we wrap it with a counter to tell "the phone sends nothing" apart
	 *  from "it sends but it's lost on our side". Counted and passed on unchanged. */
	bool bMotionCounterInstalled = false;
	int32 MotionMessagesTotal = 0;
	int32 MotionMessagesSinceReport = 0;

	void TryInstallMotionCounter()
	{
		IPixelStreamingModule* PixelStreaming = FModuleManager::GetModulePtr<IPixelStreamingModule>(TEXT("PixelStreaming"));
		if (bMotionCounterInstalled || !PixelStreaming)
			return;
		for (const FString& StreamerId : PixelStreaming->GetStreamerIds())
		{
			TSharedPtr<IPixelStreamingStreamer> Streamer = PixelStreaming->FindStreamer(StreamerId);
			TSharedPtr<IPixelStreamingInputHandler> Input = Streamer.IsValid() ? Streamer->GetInputHandler().Pin() : nullptr;
			if (!Input.IsValid())
				continue;
			IPixelStreamingInputHandler::MessageHandlerFn Existing = Input->FindMessageHandler(TEXT("ARKitTransform"));
			if (!Existing)
				continue; // VCam hasn't registered its handler on this streamer (yet)
			Input->RegisterMessageHandler(TEXT("ARKitTransform"), [Existing](FString SourceId, FMemoryReader Message)
			{
				if (MotionMessagesTotal++ == 0)
				{
					UE_LOG(LogTemp, Log, TEXT("VCam: first phone motion message received (from player %s)."), *SourceId);
				}
				++MotionMessagesSinceReport;
				VCamSession::LastPhoneMotionTime = FPlatformTime::Seconds();
				Existing(SourceId, Message);
			});
			bMotionCounterInstalled = true;
			UE_LOG(LogTemp, Log, TEXT("VCam: counting phone motion messages on streamer '%s'."), *StreamerId);
		}
	}

	UVCamComponent* GetVCam()
	{
		AActor* Actor = VCamSession::Actor.Get();
		return Actor ? Actor->FindComponentByClass<UVCamComponent>() : nullptr;
	}

	void Apply()
	{
		UVCamComponent* VCam = GetVCam();
		if (!VCam)
			return;

		// Pixel Streaming auto-sets the subject when its output activates; remember it whenever present.
		if (!VCam->GetLiveLinkSubobject().Name.IsNone())
			SavedSubject = VCam->GetLiveLinkSubobject();

		const bool bPhone = Mode == EVCamControlMode::PhoneMotion;
		// Joysticks stay on alongside phone motion (by request): the phone frames the shot, the
		// joysticks travel/crane/pan on top of it -- Epic's default VCam behaviour.
		if (UVCamModifier* Joysticks = VCam->GetModifierByName(TEXT("Joysticks")))
			Joysticks->SetEnabled(true);
		VCam->SetLiveLinkSubobject(bPhone ? SavedSubject : FLiveLinkSubjectName());

		UE_LOG(LogTemp, Log, TEXT("VCam: control mode %s (tracking subject '%s')."),
			bPhone ? TEXT("PHONE MOTION") : TEXT("JOYSTICKS"), *SavedSubject.Name.ToString());
	}

	/** While the session lives: apply the mode once the subject exists, and report when tracking frames
	 *  actually arrive -- the VCam only reads them on its own subject, so probe that directly. */
	void StartWatching()
	{
		bTrackingSeen = false;
		SavedSubject = FLiveLinkSubjectName();
		VCamTapFocus::Reset();
		bMotionCounterInstalled = false;
		MotionMessagesTotal = 0;
		MotionMessagesSinceReport = 0;
		TSharedRef<double> LastReport = MakeShared<double>(FPlatformTime::Seconds());
		if (WatchHandle.IsValid())
			FTSTicker::GetCoreTicker().RemoveTicker(WatchHandle);

		const double StartTime = FPlatformTime::Seconds();
		TSharedRef<bool> bWarned = MakeShared<bool>(false);
		TSharedRef<bool> bApplied = MakeShared<bool>(false);
		WatchHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([StartTime, bWarned, bApplied, LastReport](float)
		{
			UVCamComponent* VCam = GetVCam();
			if (!VCam)
			{
				WatchHandle.Reset();
				return false; // session over
			}
			TryInstallMotionCounter();
			VCamTapFocus::TryInstall();
			VCamGestureMute::Apply(VCam);
			VCamRecordButtonFix::FixHudsFor(VCam);
			if (!*bApplied && !VCam->GetLiveLinkSubobject().Name.IsNone())
			{
				Apply(); // first moment the auto-set subject is known
				*bApplied = true;
			}
			if (!bTrackingSeen && !SavedSubject.Name.IsNone())
			{
				// Probe with the subject set even in Joysticks mode (restored straight after).
				const FLiveLinkSubjectName Current = VCam->GetLiveLinkSubobject();
				VCam->SetLiveLinkSubobject(SavedSubject);
				FLiveLinkCameraBlueprintData Data;
				bTrackingSeen = VCam->GetLiveLinkDataForCurrentFrame(Data);
				VCam->SetLiveLinkSubobject(Current);
				if (bTrackingSeen)
				{
					UE_LOG(LogTemp, Log, TEXT("VCam: phone tracking data is arriving (subject '%s')."), *SavedSubject.Name.ToString());
				}
			}
			if (!bTrackingSeen && !*bWarned && FPlatformTime::Seconds() - StartTime > 20.0)
			{
				*bWarned = true;
				UE_LOG(LogTemp, Warning, TEXT("VCam: no phone tracking data after 20s - phone motion won't move the camera. Check the phone supports ARCore/ARKit, Google Play Services for AR is installed (Android), the app has camera permission and AR tracking on."));
			}
			return true;
		}), 0.5f);
	}

	void StopWatching()
	{
		if (WatchHandle.IsValid())
			FTSTicker::GetCoreTicker().RemoveTicker(WatchHandle);
		WatchHandle.Reset();
	}
}

/**
 * HUD record button: red dot, not a white box. Epic's VCamRecordButton (and its inner VCamButton /
 * VCamTimeScaleRecord) target modifier "TakeRecorder" with the STOCK point names -- ToggleRecording etc.
 * MvlVCamActor's recorder answers those names as input aliases (so recording works), but its
 * GetVCamButtonStyleSettings only returns the button image -- the animated M_CountDown red dot -- for
 * its own Mvl* names; for the alias it returns no style and the button draws a blank white box.
 * Epic's widgets must not be edited, so each session's live HUD is repointed to the Mvl names.
 */
namespace VCamRecordButtonFix
{
	TSet<TWeakObjectPtr<UUserWidget>> FixedHuds;

	FName MvlPointFor(FName StockPoint)
	{
		static const TMap<FName, FName> Map = {
			{ TEXT("ToggleRecording"), TEXT("MvlToggleRecording") },
			{ TEXT("StartRecording"),  TEXT("MvlStartRecording") },
			{ TEXT("StopRecording"),   TEXT("MvlStopRecording") },
			{ TEXT("RecordingSpeed"),  TEXT("MvlRecordingSpeed") },
		};
		const FName* Found = Map.Find(StockPoint);
		return Found ? *Found : NAME_None;
	}

	/** Repoint this widget's recorder connections, then recurse into every nested user widget. */
	int32 FixWidget(UUserWidget* Widget)
	{
		if (!Widget)
			return 0;
		int32 Fixed = 0;
		if (UVCamWidget* VCamWidget = Cast<UVCamWidget>(Widget))
		{
			TMap<FName, FVCamConnectionTargetSettings> NewTargets;
			for (const TPair<FName, FVCamConnection>& Pair : VCamWidget->Connections)
			{
				const FVCamConnectionTargetSettings& Target = Pair.Value.ConnectionTargetSettings;
				const FName MvlPoint = MvlPointFor(Target.TargetConnectionPoint);
				if (Target.TargetModifierName == TEXT("TakeRecorder") && !MvlPoint.IsNone())
				{
					FVCamConnectionTargetSettings NewTarget = Target;
					NewTarget.TargetConnectionPoint = MvlPoint;
					NewTargets.Add(Pair.Key, NewTarget);
				}
			}
			if (NewTargets.Num() > 0)
			{
				EConnectionUpdateResult Result;
				VCamWidget->UpdateConnectionTargets(NewTargets, /*bReinitializeOnSuccessfulUpdate*/ true, Result);
				Fixed += NewTargets.Num();
				UE_LOG(LogTemp, Log, TEXT("VCam: HUD widget %s - %d recorder connection(s) repointed to the Mvl names (record button style)."),
					*VCamWidget->GetName(), NewTargets.Num());
			}
		}
		if (Widget->WidgetTree)
		{
			Widget->WidgetTree->ForEachWidget([&Fixed](UWidget* Child)
			{
				Fixed += FixWidget(Cast<UUserWidget>(Child));
			});
		}
		return Fixed;
	}

	/**
	 * Keep the record button's look honest. MvlTakeRecorderModifier animates the button (red dot vs
	 * blinking) from its OWN bIsRecording, which only flips when the Blueprint sees a record press --
	 * so whenever Theatre starts/stops on its own (countdown cancelled, gamepad B, shot end, a press
	 * ignored right after a stop, Record from the console) the button showed the wrong state.
	 * Theatre owns recording, so push its state into the flag. The countdown counts as recording, the
	 * same as the bridge's IsRecording().
	 */
	void SyncRecordingState(AActor* VCamActor)
	{
		UVCamComponent* VCam = VCamActor ? VCamActor->FindComponentByClass<UVCamComponent>() : nullptr;
		UObject* Recorder = VCam ? VCam->GetModifierByName(TEXT("TakeRecorder")) : nullptr; // quiet lookup: runs 10x/s
		FBoolProperty* Flag = Recorder ? CastField<FBoolProperty>(Recorder->GetClass()->FindPropertyByName(TEXT("bIsRecording"))) : nullptr;
		if (!Flag)
			return;
		const bool bTheatreRecording = UTheatreVCamTake::IsRecording() || UTheatreVCamTake::IsCountingDown();
		if (Flag->GetPropertyValue_InContainer(Recorder) != bTheatreRecording)
		{
			Flag->SetPropertyValue_InContainer(Recorder, bTheatreRecording);
			UE_LOG(LogTemp, Log, TEXT("VCam: record button state -> %s (matched to Theatre)."), bTheatreRecording ? TEXT("recording") : TEXT("idle"));
		}
	}

	/** Called from the session watcher: fix each new HUD instance the session's VCam shows, once. */
	void FixHudsFor(UVCamComponent* VCam)
	{
		for (TObjectIterator<UUserWidget> It; It; ++It)
		{
			UUserWidget* Hud = *It;
			if (!Hud || Hud->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || Hud->GetClass()->GetName() != TEXT("MvlVCamHUD_C"))
				continue;
			const UVCamWidget* HudVCamWidget = Cast<UVCamWidget>(Hud);
			if ((HudVCamWidget && HudVCamWidget->GetVCamComponent() != VCam) || FixedHuds.Contains(Hud))
				continue;
			FixedHuds.Add(Hud);
			FixWidget(Hud);
		}
	}
}

namespace VCamCountdown
{
	FTSTicker::FDelegateHandle CountdownHandle;
	float CountdownRemaining = -1.f;
	int32 CountdownLastInt   = -1;
	/** FPlatformTime::Seconds() when sampling began (for the phone HUD's REC timer). */
	double RecordStartSeconds = 0.0;
}

FVCamCaptureWorker::FVCamCaptureWorker(UTheatreVCamTake* InTake, FStructView InSection, AActor* InVCam)
{
	Take = InTake;
	Section = InSection;
	VCamActor = InVCam;
	if (!InVCam)
	{
		return;
	}
	CameraComponent = InVCam->GetComponentByClass<UCameraComponent>();
	if (!CameraComponent)
	{
		UE_LOG(LogTemp, Warning, TEXT("Unable to locate a camera component!"));
		return;
	}

	Section.Get<FTheatreCameraSection>().StartFrame = Take->GetParentShot()->ShotStartFrame;
	TheatreTimeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
	TheatreTimeline->OnTheatreTimeChanged.AddRaw(this, &FVCamCaptureWorker::TimelineTick);
}

FVCamCaptureWorker::~FVCamCaptureWorker()
{
	FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
	if (TheatreTimeline)
	{
		TheatreTimeline->OnTheatreTimeChanged.RemoveAll(this);
		TheatreTimeline->OnTheatrePlaybackStateChanged.RemoveAll(this);
	}
}

void FVCamCaptureWorker::OnPlaybackStateChanged(ETheatrePlaybackState OldState, ETheatrePlaybackState NewState)
{
	if (!bSampling || NewState != ETheatrePlaybackState::Stopped)
		return;

	// Deferred: finishing the take saves the shot, writes USD and broadcasts, which must not run inside
	// the timeline's own state-change broadcast.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		if (UTheatreVCamTake::IsRecording())
		{
				const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
				const bool bAtEnd = !Timeline || Timeline->GetCurrentFrame() >= Timeline->GetEndFrame();
				UE_LOG(LogTemp, Log, TEXT("VCam: playback stopped (%s) - finishing the take."), bAtEnd ? TEXT("shot end") : TEXT("paused"));
				UTheatreVCamTake::StopActiveRecording(true);
				STheatreToast::Show(FText::FromString(bAtEnd ? TEXT("Shot ended - VCam take saved.") : TEXT("Playback paused - VCam take saved.")));
		}
		return false;
	}));
}

void FVCamCaptureWorker::TimelineTick(FFrameNumber PrevFrame, FFrameNumber NextFrame)
{
	// Sampling moved to SampleRenderFrame (per render frame, exact stage time); kept as a no-op hook.
}

void FVCamCaptureWorker::SampleRenderFrame()
{
	if (!bSampling || !VCamActor.IsValid() || !CameraComponent || !TheatreTimeline)
		return;

	// Same guards as FCameraCaptureWorker::SampleCamera: advancing times only, inside the shot, and the
	// first sample at the shot's start (a stale stage time right after Play must not become the first key).
	const double TimeCode = TheatreTimeline->GetLastEvaluatedTimeCode();
	if (RenderSamples.Num() > 0 && TimeCode <= RenderSamples.Last().TimeCode + UE_KINDA_SMALL_NUMBER)
		return;
	const double ShotStart = TheatreTimeline->GetStartFrame().Value;
	const double ShotEnd = TheatreTimeline->GetEndFrame().Value;
	if (TimeCode < ShotStart - 0.5 || TimeCode > ShotEnd + 0.5)
		return;
	if (RenderSamples.Num() == 0 && TimeCode > ShotStart + 2.0)
		return;

	FTheatreTimedPose& Sample = RenderSamples.AddDefaulted_GetRef();
	Sample.TimeCode = TimeCode;
	// Component transform, the operator's manual focus (not the stale CurrentFocusDistance) and the lens.
	UTheatreStatics::CaptureTimedPose(Sample, CameraComponent, Cast<UCineCameraComponent>(CameraComponent));
}

void FVCamCaptureWorker::EndCapture()
{
	// Stop sampling and unsubscribe BEFORE stopping the timeline: Stop() rewinds, and that rewind's
	// time-changed broadcast must not land in the take as a bogus last key.
	const bool bWasSampling = bSampling;
	bSampling = false;
	FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
	EndFrameHandle.Reset();
	UTheatreStatics::ResampleTimedPoses(RenderSamples, VCamTransforms, TheatreTimeline ? TheatreTimeline->GetStartFrame().Value : INDEX_NONE);
	if (TheatreTimeline)
	{
		TheatreTimeline->OnTheatreTimeChanged.RemoveAll(this);
		TheatreTimeline->OnTheatrePlaybackStateChanged.RemoveAll(this);
		if (bWasSampling && TheatreTimeline->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
			TheatreTimeline->Stop();
	}

	// The VCam actor and stream belong to the session and stay up -- only this recording ends here.

	if (Take && Take->GetParentShot())
	{
		TArray<FFrameNumber> Keys;
		VCamTransforms.GetKeys(Keys);
		Keys.Sort();

		// Nothing recorded (stopped before the first frame / never started) or discarded: drop the
		// section rather than persisting an empty take. Keys[0] below would otherwise crash.
		if (Keys.Num() == 0 || !bWorkCompleted)
		{
			const int32 SectionIdx = Take->GetSectionIndex(Section);
			if (SectionIdx != INDEX_NONE)
				Take->RemoveSection(SectionIdx);
			Take->GetParentShot()->SaveShot();
			Take->GetParentShot()->OnTakesMapUpdated.Broadcast();
			VCamCaptureWorker.Reset(); // destroys this -- must be last
			return;
		}

		FTheatreCameraSection& CameraSection = Section.Get<FTheatreCameraSection>();
		CameraSection.Transforms = VCamTransforms;
		CameraSection.StartFrame = Keys[0];
		CameraSection.SectionLength = (Keys.Last() - Keys[0]).Value / TheatreTimeline->GetTargetFrameRate();
		CameraSection.EndFrame = Keys.Last();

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
				// Now that the session survives Stop, recording again in the same take is the normal
				// flow. The newest recording replaces the previous one: deactivate the old file so the
				// two don't both compose onto the camera.
				const FString PreviousPath = Take->GetTakeFilePath();
				if (!PreviousPath.IsEmpty() && PreviousPath != TakePath)
				{
					UTheatreStatics::DeactivateTake(LayoutLayerPath, PreviousPath);
				}

				// OVERWRITE (by request): the new recording replaces the old one -- also drop the older
				// sections, which otherwise piled up as overlapping full-shot bars with no way to delete them.
				// Only on success: a cancelled / failed recording never gets here and leaves the old intact.
				Take->KeepOnlySection(Section);

				Take->SetTakeFilePath(TakePath);
				Take->GetParentShot()->SaveShot();

				// Same fix as FCameraCaptureWorker (TheatreCameraTake.cpp): the take was activated at
				// creation while its file path was still empty, so SetTakeActiveState no-oped the USD
				// activation. Re-run it now that a real file exists, or the recording never composes.
				if (Take->IsTakeActive())
				{
					Take->SetTakeActiveState(true);
				}
			}
		}

		Take->GetParentShot()->OnTakesMapUpdated.Broadcast();
	}

	VCamCaptureWorker.Reset(); // destroys this -- must be last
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

void UTheatreVCamTake::AddTapFocusExclusion(TSharedRef<SWidget> Widget)
{
	VCamTapFocus::Exclusions.Add(Widget);
}

bool UTheatreVCamTake::StartSession()
{
	if (!GetParentShot())
		return false;

	if (VCamSession::IsActive())
	{
		if (VCamSession::Take.Get() == this)
			return true; // already streaming for this take
		EndSession(TEXT("replaced by a VCam session on another camera"));    // one session at a time
	}

	AActor* MvlVCam = UTheatreStatics::SpawnActorFromBlueprint(GetParentShot()->GetUsdStageActor(), ParentPrimPath, TEXT("/Theatre/MvlVCamActor"));
	if (!MvlVCam)
	{
		STheatreToast::Show(FText::FromString(TEXT("VCam actor failed to spawn - is /Theatre/MvlVCamActor present?")), 8.f);
		return false;
	}

	// Level the VCam's base. It spawns with the shot camera's full rotation, but the phone's tracked
	// rotation (gravity-levelled, absolute) is applied on top of the actor's -- so any pitch/roll the shot
	// camera had tilts the phone's whole frame of reference: held level in landscape the image came out
	// rolled ~30 deg, and turning made it worse. Keep only position and heading; the phone alone decides
	// tilt and roll.
	{
		const FRotator SpawnRotation = MvlVCam->GetActorRotation();
		MvlVCam->SetActorRotation(FRotator(0.0, SpawnRotation.Yaw, 0.0));
		UE_LOG(LogTemp, Log, TEXT("VCam: base levelled (shot camera pitch %.1f / roll %.1f dropped, heading %.1f kept)."),
			SpawnRotation.Pitch, SpawnRotation.Roll, SpawnRotation.Yaw);
	}

	// Carry the existing shot camera's settings (focus, aperture, focal length, filmback, lens)
	// over to the freshly spawned VCam so it matches what the user was framing.
	if (AUsdStageActor* StageActor = GetParentShot()->GetUsdStageActor())
	{
		// The prim's generated component is not necessarily the cine component itself (it can be the
		// camera actor's root), so a bare Cast silently failed and NOTHING was ever transferred -- the
		// VCam came up with its own 16:9 sensor and 1000 m focus. Fall back to the owner's cine component.
		USceneComponent* Generated = StageActor->GetGeneratedComponent(ParentPrimPath);
		const UCineCameraComponent* SrcCine = Cast<UCineCameraComponent>(Generated);
		if (!SrcCine && Generated && Generated->GetOwner())
		{
			SrcCine = Generated->GetOwner()->FindComponentByClass<UCineCameraComponent>();
		}
		UCineCameraComponent* DstCine = MvlVCam->GetComponentByClass<UCineCameraComponent>();
		CineCamSettings::TransferCineCameraSettings(SrcCine, DstCine);

		if (SrcCine)
		{
			UE_LOG(LogTemp, Log, TEXT("VCam: copying %s: sensor %.2f x %.2f mm, %.1f mm, f/%.1f, focus %.1f cm."),
				*SrcCine->GetOwner()->GetName(), SrcCine->Filmback.SensorWidth, SrcCine->Filmback.SensorHeight,
				SrcCine->CurrentFocalLength, SrcCine->CurrentAperture, SrcCine->FocusSettings.ManualFocusDistance);

			// The CameraBody modifier re-applies its OWN Filmback to the camera every frame (the actor
			// ships 24 x 13.5 mm, a 16:9 sensor), overwriting the copy above. Seed it -- and let it read
			// the camera on init as a backstop -- with the shot camera's sensor, i.e. the Body & Sensor
			// chosen in the Camera Console. The console sets the preset name (FilmbackName).
			VCamModifierProps::SetFilmback(MvlVCam, TEXT("CameraBody"), SrcCine->Filmback);
			SetVCamModifierBool(MvlVCam, TEXT("CameraBody"), TEXT("InitializeFilmbackFromCamera"), true);

			// SensorCorrection oversizes the filmback to compensate for the phone's own camera/display,
			// so the VCam renders a wider view than the shot camera and draws every mask ~13% smaller
			// than the Camera Console's frames. Theatre has no such correction; off, the VCam's view
			// and framing match the shot camera exactly.
			if (UVCamComponent* VCam = MvlVCam->FindComponentByClass<UVCamComponent>())
			{
				if (UVCamModifier* SensorCorrection = VCam->GetModifierByName(TEXT("SensorCorrection")))
				{
					SensorCorrection->SetEnabled(false);
					UE_LOG(LogTemp, Log, TEXT("VCam: SensorCorrection modifier disabled (keeps the VCam's view and masks matching Theatre)."));
				}

				// Teleport: the HUD maps a two-finger press-and-hold (easily triggered by using both
				// joysticks at once) to "aim and teleport" -- it ray-traces into the scene and jumps the
				// camera to the hit point, so the camera flew off to odd places mid-move.
				if (UVCamModifier* Teleport = VCam->GetModifierByName(TEXT("Teleport")))
				{
					Teleport->SetEnabled(false);
					UE_LOG(LogTemp, Log, TEXT("VCam: Teleport modifier disabled (two-finger hold no longer jumps the camera)."));
				}
			}

			// The Lens modifier keeps its own focal length / iris / focus (its HUD dials read these); seed
			// them so the first dial nudge continues from the shot camera instead of jumping to defaults.
			SetVCamModifierNumber(MvlVCam, TEXT("Lens"), TEXT("FocalLength"), SrcCine->CurrentFocalLength);
			SetVCamModifierNumber(MvlVCam, TEXT("Lens"), TEXT("Iris"), SrcCine->CurrentAperture);
			SetVCamModifierNumber(MvlVCam, TEXT("Lens"), TEXT("FocusDistance"), SrcCine->FocusSettings.ManualFocusDistance);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("VCam: no cine camera found for %s - sensor, lens and focus NOT copied to the VCam."), *ParentPrimPath);
		}
	}

	VCamSession::Actor = MvlVCam;
	VCamSession::Take = this;
	UE_LOG(LogTemp, Log, TEXT("VCam: session started for %s (actor %s)."), *ParentPrimPath, *MvlVCam->GetName());

	// Listeners (the Camera Console) seed aspect ratio / guides now, while the modifiers are still
	// uninitialized -- they initialize next frame with these values.
	OnSessionStarted().Broadcast(MvlVCam, ParentPrimPath);

	// Starting tilt offset: 0 for now (by request; a -12 deg down tilt was tried and will be tuned later).
	// Epic's TiltOffset modifier adds this on top of the phone's own pitch; seeded before the modifiers
	// initialize. Roll has no offset -- it is the phone's own roll.
	constexpr double StartTiltOffsetDegrees = 0.0;
	SetVCamModifierBool(MvlVCam, TEXT("TiltOffset"), TEXT("EnableTiltOffset"), StartTiltOffsetDegrees != 0.0);
	SetVCamModifierNumber(MvlVCam, TEXT("TiltOffset"), TEXT("TiltOffsetDialValue"), StartTiltOffsetDegrees);

	VCamStream::StartAndAnnounce(MvlVCam);
	VCamSelectionWatch::Start();
	VCamDeviceRecord::Bind(MvlVCam);
	VCamSession::WatchPlayback();
	VCamControl::StartWatching();
	// Default phone-movement scale: real movement x5 in the scene (by request), so the operator doesn't
	// have to dial it on the phone every session. The AxisScaling modifier picks its scale per axis by
	// INDEX into its "Location Scaling Values" list, so pick the entry nearest the target. Run once the
	// modifier has initialized (the list is filled at runtime), well before anyone starts moving.
	{
		constexpr double DefaultMovementScale = 5.0;
		TWeakObjectPtr<AActor> WeakVCam = MvlVCam;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakVCam, DefaultMovementScale](float)
		{
			AActor* VCamActor = WeakVCam.Get();
			UVCamComponent* VCam = VCamActor ? VCamActor->FindComponentByClass<UVCamComponent>() : nullptr;
			UObject* Scaling = VCam ? VCam->GetModifierByName(TEXT("AxisScaling")) : nullptr;
			FArrayProperty* ValuesProp = Scaling ? CastField<FArrayProperty>(Scaling->GetClass()->FindPropertyByName(TEXT("Location Scaling Values"))) : nullptr;
			FNumericProperty* ValueInner = ValuesProp ? CastField<FNumericProperty>(ValuesProp->Inner) : nullptr;
			if (!ValueInner)
			{
				UE_LOG(LogTemp, Warning, TEXT("VCam: AxisScaling modifier or its 'Location Scaling Values' list not found - default movement scale not set."));
				return false;
			}
			FScriptArrayHelper Values(ValuesProp, ValuesProp->ContainerPtrToValuePtr<void>(Scaling));
			int32 BestIndex = INDEX_NONE;
			double BestValue = 0.0;
			FString List;
			for (int32 i = 0; i < Values.Num(); ++i)
			{
				const double V = ValueInner->GetFloatingPointPropertyValue(Values.GetRawPtr(i));
				List += FString::Printf(TEXT("%s[%d]=%g"), i ? TEXT(" ") : TEXT(""), i, V);
				if (BestIndex == INDEX_NONE || FMath::Abs(V - DefaultMovementScale) < FMath::Abs(BestValue - DefaultMovementScale))
				{
					BestIndex = i;
					BestValue = V;
				}
			}
			if (BestIndex == INDEX_NONE)
			{
				UE_LOG(LogTemp, Warning, TEXT("VCam: AxisScaling has an empty scale list - default movement scale not set."));
				return false;
			}
			for (const TCHAR* AxisIndex : { TEXT("Location X Scaling Index"), TEXT("Location Y Scaling Index"), TEXT("Location Z Scaling Index") })
			{
				if (FNumericProperty* IndexProp = CastField<FNumericProperty>(Scaling->GetClass()->FindPropertyByName(AxisIndex)))
					IndexProp->SetIntPropertyValue(IndexProp->ContainerPtrToValuePtr<void>(Scaling), (int64)BestIndex);
			}
			UE_LOG(LogTemp, Log, TEXT("VCam: phone movement scale set to x%g on all axes (index %d of: %s)."), BestValue, BestIndex, *List);
			return false; // one-shot
		}), 1.5f);
	}

	// Record button look follows Theatre's real recording state (see VCamRecordButtonFix::SyncRecordingState).
	{
		TWeakObjectPtr<AActor> WeakVCam = MvlVCam;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakVCam](float)
		{
			AActor* VCamActor = WeakVCam.Get();
			if (!VCamActor || UTheatreVCamTake::GetSessionVCamActor() != VCamActor)
				return false; // session over
			VCamRecordButtonFix::SyncRecordingState(VCamActor);
			return true;
		}), 0.1f);
	}
	return true;
}

void UTheatreVCamTake::EndSession(const TCHAR* Reason)
{
	// A recording can't outlive its VCam: discard it (callers that must not lose a take -- selection,
	// console close -- already wait until recording ends before getting here).
	if (VCamCaptureWorker.IsValid())
	{
		StopActiveRecording(false);
	}

	AActor* SessionActor = VCamSession::Actor.Get();
	TWeakObjectPtr<UTheatreVCamTake> WeakTake = VCamSession::Take;
	UE_LOG(LogTemp, Log, TEXT("VCam: session ended for %s (%s)."),
		WeakTake.IsValid() ? *WeakTake->GetParentPrimPath() : TEXT("<no take>"), Reason ? Reason : TEXT("no reason given"));
	VCamSession::Actor.Reset();
	VCamSession::Take.Reset();

	// Give the viewport back before the VCam actor goes away.
	VCamPilot::Restore(SessionActor);
	VCamSelectionWatch::Stop();
	VCamDeviceRecord::Unbind();
	VCamSession::UnwatchPlayback();
	VCamControl::StopWatching();

	// Destroying the actor shuts its Pixel Streaming output (and, if it was the last session, the
	// signalling server). Next tick: not from inside whatever callback brought us here.
	if (SessionActor)
	{
		TWeakObjectPtr<AActor> WeakActor = SessionActor;
		FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([WeakActor, WeakTake](float)
			{
				if (UTheatreVCamTake* Take = WeakTake.Get())
				{
					if (UTheatreShots* Shot = Take->GetParentShot())
						Shot->SetUsdStageActor();
				}
				if (WeakActor.IsValid())
				{
					if (UEditorActorSubsystem* EAS = GEditor->GetEditorSubsystem<UEditorActorSubsystem>())
					{
						EAS->DestroyActor(WeakActor.Get());
					}
				}
				return false; // one-shot
			})
		);
	}
}

int32 UTheatreVCamTake::AddPendingSection()
{
	// Reuse a pending (not yet recording) section this take already has -- adding another would also
	// reallocate Sections under the pending worker's section view.
	if (VCamCaptureWorker.IsValid() && VCamCaptureWorker->GetTake() == this && !VCamCaptureWorker->IsSampling())
	{
		return GetCurrentSectionId();
	}
	// Never while a recording runs or counts down: the code below would discard it (StopActiveRecording(false))
	// -- the take row's "+" mid-recording silently threw the live take away.
	if (IsRecording() || IsCountingDown())
	{
		STheatreToast::Show(FText::FromString(TEXT("A recording is in progress - stop it first.")));
		return INDEX_NONE;
	}
	// A pending capture on another take is dropped (its empty section removed) before this one starts.
	if (VCamCaptureWorker.IsValid())
	{
		StopActiveRecording(false);
	}

	GetParentShot()->Modify();
	int Index = Sections.Add(TInstancedStruct<FTheatreCameraSection>::Make());
	TInstancedStruct<FTheatreCameraSection>& Section = Sections[Index];
	Section.GetMutablePtr()->StartFrame = GetParentShot()->StartFrame;
	Section.GetMutablePtr()->SectionLength = GetParentShot()->ShotDuration;
	Section.GetMutablePtr()->Name = TEXT("VCam");
	SetCurrentSectionId(Index);
	// Not saved until the recording commits (EndCapture): an empty pending section saved here stayed on
	// disk after a crash/exit and counted as a recording.

	VCamCaptureWorker = MakeShared<FVCamCaptureWorker>(this, FStructView(Section.GetScriptStruct(), Section.GetMutableMemory()), VCamSession::Actor.Get());
	return Index;
}

int32 UTheatreVCamTake::AddSection()
{
	// The take row's "+" : bring the VCam up for connection and prepare a section for the next Record.
	if (!GetParentShot() || !StartSession())
		return -1;

	return AddPendingSection();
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

void UTheatreVCamTake::KeepOnlySection(FStructView Keep)
{
	for (int32 i = Sections.Num() - 1; i >= 0; --i)
	{
		if (Sections[i].GetMemory() != Keep.GetMemory())
		{
			Sections.RemoveAt(i); // TInstancedStruct memory is heap-allocated: Keep stays valid
		}
	}
	SetCurrentSectionId(GetSectionIndex(Keep));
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

void UTheatreVCamTake::OnRemovedFromShot()
{
	// A deleted take must not keep its VCam session: the phone would go on recording into a take that
	// is no longer on the timeline (no row, no bar) and whose USD layer was just deactivated.
	if (GetSessionTake() == this)
	{
		EndSession(TEXT("its VCam take was deleted"));
		STheatreToast::Show(FText::FromString(TEXT("VCam stopped - its take was deleted.")));
	}
	Super::OnRemovedFromShot();
}

bool UTheatreVCamTake::StartCapture()
{
	UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
	if (!Timeline)
	{
		UE_LOG(LogTemp, Warning, TEXT("VCam: Record ignored - no Theatre timeline."));
		return false;
	}
	if (VCamCountdown::CountdownHandle.IsValid() || IsRecording())
	{
		UE_LOG(LogTemp, Log, TEXT("VCam: Record ignored - already counting down / recording."));
		return false;
	}
	if (Timeline->GetCurrentPlaybackState() == ETheatrePlaybackState::Playing)
	{
		UE_LOG(LogTemp, Warning, TEXT("VCam: Record ignored - the timeline is playing; stop it first."));
		STheatreToast::Show(FText::FromString(TEXT("Stop the timeline before recording.")));
		return false;
	}

	// Record works from cold too: bring the VCam up and prepare a section if that hasn't happened.
	if (!StartSession())
	{
		UE_LOG(LogTemp, Warning, TEXT("VCam: Record ignored - the VCam session could not start."));
		return false;
	}
	const bool bHadPendingSection = IsCaptureArmed() && VCamCaptureWorker->GetTake() == this;
	AddPendingSection();
	if (!bHadPendingSection && GetParentShot())
	{
		// The section was created here, not through the take row's "+" (which adds its own bar), so
		// the timeline doesn't know about it yet -- rebuild the take rows so the bar appears now
		// rather than only after Stop.
		GetParentShot()->OnTakesMapUpdated.Broadcast();
	}
	if (!IsCaptureArmed())
	{
		UE_LOG(LogTemp, Warning, TEXT("VCam: Record ignored - the VCam actor has no camera component."));
		return false;
	}

	UE_LOG(LogTemp, Log, TEXT("VCam: recording %s - countdown started."), *GetParentPrimPath());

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
				UTheatreTimeline* Timeline = GEditor->GetEditorSubsystem<UTheatreTimeline>();
				// The capture may have been discarded during the countdown; nothing to record then.
				if (Timeline && VCamCaptureWorker.IsValid())
				{
					Timeline->SetCurrentTime(Timeline->GetStartFrame());
					// After the rewind, so its time-changed broadcast isn't sampled.
					VCamCaptureWorker->BeginSampling();
					VCamCountdown::RecordStartSeconds = FPlatformTime::Seconds();
					Timeline->Play();
				}
				return false;
			}
			return true;
		})
	);
	return true;
}


void UTheatreVCamTake::StopCapture()
{
	StopActiveRecording(true);
}

bool UTheatreVCamTake::IsSessionActive()
{
	return VCamSession::IsActive();
}

UTheatreVCamTake* UTheatreVCamTake::GetSessionTake()
{
	return VCamSession::IsActive() ? VCamSession::Take.Get() : nullptr;
}

AActor* UTheatreVCamTake::GetSessionVCamActor()
{
	return VCamSession::IsActive() ? VCamSession::Actor.Get() : nullptr;
}

bool UTheatreVCamTake::IsCaptureArmed()
{
	return VCamCaptureWorker.IsValid() && VCamCaptureWorker->IsValid();
}

bool UTheatreVCamTake::IsRecording()
{
	return VCamCaptureWorker.IsValid() && VCamCaptureWorker->IsSampling();
}

bool UTheatreVCamTake::IsCountingDown()
{
	return VCamCountdown::CountdownHandle.IsValid();
}

float UTheatreVCamTake::GetCountdownRemaining()
{
	return IsCountingDown() ? FMath::Max(0.f, VCamCountdown::CountdownRemaining) : -1.f;
}

double UTheatreVCamTake::GetRecordingElapsedSeconds()
{
	return IsRecording() ? FPlatformTime::Seconds() - VCamCountdown::RecordStartSeconds : -1.0;
}

void UTheatreVCamTake::CancelCountdown()
{
	if (!VCamCountdown::CountdownHandle.IsValid())
		return;

	FTSTicker::GetCoreTicker().RemoveTicker(VCamCountdown::CountdownHandle);
	VCamCountdown::CountdownHandle.Reset();
	STheatreToast::UpdateMessage(FText::FromString(TEXT("Recording cancelled.")));
}

void UTheatreVCamTake::StopActiveRecording(bool bAccepted)
{
	CancelCountdown();

	// Hold a ref: EndCapture resets the global, which would otherwise delete the worker mid-call.
	if (TSharedPtr<FVCamCaptureWorker> Worker = VCamCaptureWorker)
	{
		if (Worker->IsSampling())
			VCamDeviceRecord::LastStopTime = FPlatformTime::Seconds();
		Worker->SetWorkCompleted(bAccepted);
		Worker->EndCapture();
	}
}

bool UTheatreVCamTake::HandleDeviceRecordRequest(EVCamRecordRequest Request, const TCHAR* Source)
{
	const double Now = FPlatformTime::Seconds();
	if (VCamDeviceRecord::LastRequestTime >= 0.0 && Now - VCamDeviceRecord::LastRequestTime < VCamDeviceRecord::DebounceSeconds)
	{
		UE_LOG(LogTemp, Log, TEXT("VCam: record request from %s ignored (duplicate of the previous press)."), Source);
		return false;
	}
	VCamDeviceRecord::LastRequestTime = Now;

	const bool bBusy = IsRecording() || IsCountingDown();
	const bool bWantStop = Request == EVCamRecordRequest::Stop || (Request == EVCamRecordRequest::Toggle && bBusy);
	if (bWantStop)
	{
		if (!bBusy)
		{
			UE_LOG(LogTemp, Log, TEXT("VCam: stop from %s ignored - nothing is recording."), Source);
			return false;
		}
		UE_LOG(LogTemp, Log, TEXT("VCam: stop requested from %s."), Source);
		StopActiveRecording(true); // during the countdown this cancels it
		return true;
	}

	if (bBusy)
	{
		UE_LOG(LogTemp, Log, TEXT("VCam: start from %s ignored - already recording."), Source);
		return false;
	}
	if (Request == EVCamRecordRequest::Toggle && VCamDeviceRecord::LastStopTime >= 0.0
		&& Now - VCamDeviceRecord::LastStopTime < VCamDeviceRecord::RestartGuardSeconds)
	{
		UE_LOG(LogTemp, Log, TEXT("VCam: toggle from %s ignored - the take just ended (treated as the stop press)."), Source);
		return false;
	}
	UTheatreVCamTake* Take = GetSessionTake();
	if (!Take)
	{
		UE_LOG(LogTemp, Warning, TEXT("VCam: start from %s ignored - no VCam session."), Source);
		return false;
	}
	UE_LOG(LogTemp, Log, TEXT("VCam: start requested from %s."), Source);
	return Take->StartCapture();
}

void UTheatreVCamTake::SetVCamControlMode(EVCamControlMode Mode)
{
	VCamControl::Mode = Mode;
	VCamControl::Apply();
}

EVCamControlMode UTheatreVCamTake::GetVCamControlMode()
{
	return VCamControl::Mode;
}

bool UTheatreVCamTake::HasPhoneTrackingData()
{
	return VCamControl::bTrackingSeen;
}

FOnVCamSessionStarted& UTheatreVCamTake::OnSessionStarted()
{
	static FOnVCamSessionStarted Delegate;
	return Delegate;
}

bool UTheatreVCamTake::SetVCamModifierNumber(AActor* VCamActor, FName ModifierName, FName PropertyName, double Value)
{
	UObject* Modifier = VCamModifierProps::FindModifier(VCamActor, ModifierName);
	FNumericProperty* Prop = CastField<FNumericProperty>(VCamModifierProps::FindProp(Modifier, ModifierName, PropertyName));
	if (!Prop || !Prop->IsFloatingPoint())
		return false;
	Prop->SetFloatingPointPropertyValue(Prop->ContainerPtrToValuePtr<void>(Modifier), Value);
	UE_LOG(LogTemp, Log, TEXT("VCam: %s.%s = %.4f"), *ModifierName.ToString(), *PropertyName.ToString(), Value);
	return true;
}

bool UTheatreVCamTake::SetVCamModifierBool(AActor* VCamActor, FName ModifierName, FName PropertyName, bool bValue)
{
	UObject* Modifier = VCamModifierProps::FindModifier(VCamActor, ModifierName);
	FBoolProperty* Prop = CastField<FBoolProperty>(VCamModifierProps::FindProp(Modifier, ModifierName, PropertyName));
	if (!Prop)
		return false;
	Prop->SetPropertyValue_InContainer(Modifier, bValue);
	UE_LOG(LogTemp, Log, TEXT("VCam: %s.%s = %s"), *ModifierName.ToString(), *PropertyName.ToString(), bValue ? TEXT("true") : TEXT("false"));
	return true;
}

bool UTheatreVCamTake::SetVCamModifierFilmback(AActor* VCamActor, FName ModifierName, const FCameraFilmbackSettings& Filmback)
{
	return VCamModifierProps::SetFilmback(VCamActor, ModifierName, Filmback);
}

bool UTheatreVCamTake::SetVCamModifierString(AActor* VCamActor, FName ModifierName, FName PropertyName, const FString& Value)
{
	UObject* Modifier = VCamModifierProps::FindModifier(VCamActor, ModifierName);
	FStrProperty* Prop = CastField<FStrProperty>(VCamModifierProps::FindProp(Modifier, ModifierName, PropertyName));
	if (!Prop)
		return false;
	Prop->SetPropertyValue_InContainer(Modifier, Value);
	UE_LOG(LogTemp, Log, TEXT("VCam: %s.%s = \"%s\""), *ModifierName.ToString(), *PropertyName.ToString(), *Value);
	return true;
}

void UTheatreVCamTake::SetPilotAfterSession(AActor* Actor)
{
	if (VCamPilot::bHandedOff)
	{
		VCamPilot::SavedPilot = Actor;
	}
}

void UTheatreVCamTake::RestoreSceneDataSections(const FTheatreSceneDataTake& Record, float FrameRate)
{
	Sections.Reset();
	for (const FTheatreSceneDataSection& In : Record.Sections)
	{
		FTheatreCameraSection Section;
		FillSceneDataSection(Section, In, FrameRate);
		Sections.Add(TInstancedStruct<FTheatreCameraSection>::Make(Section));
	}
}
