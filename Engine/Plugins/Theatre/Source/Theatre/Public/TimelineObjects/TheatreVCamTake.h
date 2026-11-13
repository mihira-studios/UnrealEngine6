// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreTakeBase.h"
#include "TheatreVCamTake.generated.h"

class SWidget;

/** Fired right after a VCam session spawns its MvlVCamActor -- before the VCam initializes its
 *  modifiers (that happens a frame later), so listeners can seed modifier settings. Used by the
 *  Camera Console to push its delivery aspect and guides. Params: VCam actor, camera prim path. */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnVCamSessionStarted, AActor* /*VCamActor*/, const FString& /*CameraPrimPath*/);

/** What moves the VCam: the phone's on-screen joysticks, or the phone's own motion (AR tracking). */
enum class EVCamControlMode : uint8
{
	Joysticks,
	PhoneMotion
};

/** What a record request from the phone asks for. */
enum class EVCamRecordRequest : uint8
{
	Toggle,
	Start,
	Stop
};

/**
 *
 */
UCLASS()
class THEATRE_API UTheatreVCamTake : public UTheatreTakeBase
{
	GENERATED_BODY()
	
	UTheatreVCamTake();
	
protected:
	/* Array of sections in this take */
	UPROPERTY(EditAnywhere, Category="Takes|Camera")
	TArray<TInstancedStruct<FTheatreCameraSection>> Sections;
	
public:
	// ~UTheatreTakeBase 
	virtual int32 GetNumSections() override;
	virtual int32 AddSection() override;
	virtual int32 GetTakeLength() override;
	
	virtual bool IsTakeEmpty() override;
	
	virtual void RemoveSection(int Index) override;
	virtual void BakeTake() override;
	virtual void SetCurrentSectionId(int32 NewSectionId) override;
	virtual void ForEachSection(TFunctionRef<void(const FTheatreSectionBase&)> Fn) const override;
	
	int GetSectionIndex(FStructView Section) const;
	/** Overwrite on re-record: remove every section except Keep (the one just recorded). */
	void KeepOnlySection(FStructView Keep);
	virtual FConstStructView GetSection(int32 Index) const override;
	virtual FStructView GetSectionMutable(int32 Index) override;
	
	virtual void Evaluate(FFrameNumber CurrentFrame) const override;
	
	virtual const FSlateBrush* GetIcon() const override;
	virtual FSlateColor GetIconColor() const override;

	virtual void RemoveAnimationPayload() override;
	virtual void SetTakeActiveState(bool bNewActive) override;
	virtual void OnRemovedFromShot() override;
	// ~End UTheatreTakeBase

protected:
	virtual void RestoreSceneDataSections(const FTheatreSceneDataTake& Record, float FrameRate) override;

public:
	
	/** Record: starts the session if needed, prepares a section, runs the 5s countdown, then records.
	 *  @return false (and logs why) if recording could not start. */
	bool StartCapture();

	/** Stop and keep the recording. The session (VCam actor + phone stream) stays up. */
	void StopCapture();

	/** Bring the VCam up for this take: spawn MvlVCamActor on the camera, copy its lens, start the
	 *  Pixel Streaming output (phone connection) and show the IP. Replaces another take's session.
	 *  No-op if this take already has it. */
	bool StartSession();

	// Global VCam state. One SESSION (VCam actor + stream, lives across recordings) and at most one
	// CAPTURE (a recording) at a time -- mirrors UTheatreCameraTake's static bIsRecording()/
	// bIsCountingDown() so the Camera Console's Record button can drive both take types.

	/** End the session: discards any capture in progress, gives the viewport back, removes the VCam
	 *  actor and so stops the stream. */
	static void EndSession(const TCHAR* Reason);
	/** True while a VCam session holds the viewport and stream. */
	static bool IsSessionActive();
	/** The take the session belongs to, or null. */
	static UTheatreVCamTake* GetSessionTake();
	/** The session's spawned MvlVCamActor, or null. */
	static AActor* GetSessionVCamActor();
	/** True while a section is prepared or being recorded. */
	static bool IsCaptureArmed();
	/** True while the timeline is playing and VCam frames are being sampled. */
	static bool IsRecording();
	/** True during the 5-second pre-record countdown. */
	static bool IsCountingDown();
	/** Seconds left in the pre-record countdown, or < 0 when not counting down. */
	static float GetCountdownRemaining();
	/** Seconds since this recording started sampling, or < 0 when not recording. */
	static double GetRecordingElapsedSeconds();
	/** Cancel the pre-record countdown; the session stays up so Record can be pressed again. */
	static void CancelCountdown();
	/** Stop the active recording. bAccepted=false discards it (no section, no USD). The session stays up. */
	static void StopActiveRecording(bool bAccepted);
	/** The session holds the viewport pilot; when it ends it gives it back to whatever was piloted
	 *  before it started. Overrides that with Actor (e.g. a Camera Console opened meanwhile). */
	static void SetPilotAfterSession(AActor* Actor);

	/** Record/stop requested from the phone -- via the HUD record button's input action (bound in C++
	 *  on the session's VCam) or via VCamTheatreBridgeFunctionLibrary. Both paths can fire for one
	 *  press, so requests within a short window of the previous one are ignored.
	 *  @return true if the request was acted on. */
	static bool HandleDeviceRecordRequest(EVCamRecordRequest Request, const TCHAR* Source);

	/** See FOnVCamSessionStarted. */
	static FOnVCamSessionStarted& OnSessionStarted();

	/** Switch what moves the VCam. Joysticks: joysticks only, phone tracking ignored.
	 *  PhoneMotion: phone tracking applied AND joysticks on. The camera continues from where it is either way.
	 *  PhoneMotion is the default and the only mode in use (no UI switches it); kept across sessions. */
	static void SetVCamControlMode(EVCamControlMode Mode);
	static EVCamControlMode GetVCamControlMode();
	/** True once tracking frames from the phone have actually arrived this session. */
	static bool HasPhoneTrackingData();

	/** Set a numeric (float/double) Blueprint variable on one of the VCam's modifiers, by the names
	 *  the modifier stack and the Blueprint use (e.g. "SubMask", "CustomAspectRatio"). Logs and returns
	 *  false if the modifier or variable doesn't exist -- Epic may rename them between versions. */
	static bool SetVCamModifierNumber(AActor* VCamActor, FName ModifierName, FName PropertyName, double Value);
	static bool SetVCamModifierBool(AActor* VCamActor, FName ModifierName, FName PropertyName, bool bValue);
	static bool SetVCamModifierString(AActor* VCamActor, FName ModifierName, FName PropertyName, const FString& Value);
	/** Set a modifier's "Filmback" (FCameraFilmbackSettings) variable -- e.g. CameraBody's. */
	static bool SetVCamModifierFilmback(AActor* VCamActor, FName ModifierName, const struct FCameraFilmbackSettings& Filmback);

	/** A widget drawn over the VCam image (e.g. Theatre's lens controls on the phone HUD): taps on it
	 *  don't also trigger tap-to-focus. Held weakly; dead widgets drop out on their own. */
	static void AddTapFocusExclusion(TSharedRef<SWidget> Widget);

private:
	/** Prepare the section the next recording fills (reuses a pending one). Requires a session. */
	int32 AddPendingSection();
};
