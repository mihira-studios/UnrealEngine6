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
	// ~End UTheatreTakeBase
	
	static bool bIsRecording();
	static void StopRecording(bool bWasAccepted);
	/** The actor the active FCameraCaptureWorker is currently capturing, or nullptr if
	 *  !bIsRecording(). See UTheatreTimeline::Tick's own comment for why this exists. */
	static AActor* GetRecordingCameraActor();

	/** True while the 5-second pre-recording countdown is active. */
	static bool bIsCountingDown();
	/** Cancel an active countdown without starting recording. No-op if inactive. */
	static void CancelCountdown();

private:
	/** The actual section-creation and worker-start logic, fired by the countdown ticker. */
	int32 StartRecording();
};
