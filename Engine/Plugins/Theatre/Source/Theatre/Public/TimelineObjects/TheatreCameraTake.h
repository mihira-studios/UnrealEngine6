// Copyright Mihira Visual Labs Pvt Ltd
// Created by: Srinath Sourirajan
// Created on: 02/02/2026

#pragma once

#include "CoreMinimal.h"
#include "TheatreTakeBase.h"
#include "TheatreCameraTake.generated.h"

UCLASS()
class THEATRE_API UTheatreCameraTake : public UTheatreTakeBase
{
	GENERATED_BODY()
	
	UTheatreCameraTake();
	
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
	/** Resolve a section's array index by its stable SectionId (INDEX_NONE if not found). */
	int32 GetSectionIndexById(const FGuid& Id) const;
	virtual FConstStructView GetSection(int32 Index) const override;
	virtual FStructView GetSectionMutable(int32 Index) override;
	
	virtual void Evaluate(FFrameNumber CurrentFrame) const override;
	
	virtual const FSlateBrush* GetIcon() const override;
	virtual FSlateColor GetIconColor() const override;

	void RemoveAnimationPayload() override;
	virtual void SetTakeActiveState(bool bNewActive) override;
	/** Cancels this take's countdown / recording if it is deleted mid-way. */
	virtual void OnRemovedFromShot() override;
	// ~End UTheatreTakeBase
	
protected:
	virtual void RestoreSceneDataSections(const FTheatreSceneDataTake& Record, float FrameRate) override;

public:
	
	static bool bIsRecording();
	static void StopRecording(bool bWasAccepted);
	/** The actor the active FCameraCaptureWorker is currently capturing, or nullptr if
	 *  !bIsRecording(). See UTheatreTimeline::Tick's own comment for why this exists. */
	static AActor* GetRecordingCameraActor();

	/** True while the 5-second pre-recording countdown is active. */
	static bool bIsCountingDown();
	/** Cancel an active countdown without starting recording. No-op if inactive. */
	static void CancelCountdown();

	/**
	 * Finalize a section whose motion is already in a USD take file: set its frame span, point the
	 * take at the file, re-run activation if the take is active (so the file's sublayer is actually
	 * inserted -- see the BUG FIX note at the call in ~FCameraCaptureWorker), save the shot and
	 * broadcast OnTakesMapUpdated. The ONE commit path shared by a live controller recording and an
	 * adopted agent-authored move. An empty TakeFilePath (the USD write failed) still persists the
	 * span. Returns false if no section has SectionId.
	 */
	bool CommitSection(const FGuid& SectionId, FFrameNumber Start, FFrameNumber End, const FString& InTakeFilePath);

	/**
	 * Register a take whose USD file was authored outside the capture worker (animlib.
	 * author_camera_move_take): add one section named SectionName spanning Start..End, then
	 * CommitSection. No keys are copied in -- FTheatreCameraSection::Transforms is never read for
	 * camera takes; playback comes from the USD take via the shot clip. Returns false on a take
	 * with no parent shot.
	 */
	bool AdoptSection(FName SectionName, FFrameNumber Start, FFrameNumber End, const FString& InTakeFilePath);

private:
	/** The actual section-creation and worker-start logic, fired by the countdown ticker. */
	int32 StartRecording();
};
