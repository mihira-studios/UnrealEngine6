// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "TheatreTakeBase.h"
#include "TheatreVCamTake.generated.h"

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
	virtual FConstStructView GetSection(int32 Index) const override;
	virtual FStructView GetSectionMutable(int32 Index) override;
	
	virtual void Evaluate(FFrameNumber CurrentFrame) const override;
	
	virtual const FSlateBrush* GetIcon() const override;
	virtual FSlateColor GetIconColor() const override;

	virtual void RemoveAnimationPayload() override;
	virtual void SetTakeActiveState(bool bNewActive) override;
	// ~End UTheatreTakeBase
	
	void StartCapture();
	
	void StopCapture();
};
