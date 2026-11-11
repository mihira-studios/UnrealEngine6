// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/GCObject.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class UFileMediaSource;
class UMediaPlayer;
class UMediaTexture;

/**
 * A video file drawn in Slate (Media Framework: a media player + media texture, WMF on Windows). The Video step's
 * preview and Review's footage. Paused unless told to play; Seek works paused (the frame follows).
 */
class STheatreMocapVideoView : public SCompoundWidget, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(STheatreMocapVideoView) {}
		SLATE_ARGUMENT(FString, VideoPath)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreMocapVideoView() override;

	/** Opens another file (the previous one closes). */
	void Open(const FString& InPath);

	bool IsReady() const { return bReady; }
	bool IsPlaying() const;
	void Play();
	void Pause();
	void Seek(double Seconds);
	double GetTime() const;
	double GetDuration() const { return Duration; }
	double GetFrameRate() const { return FrameRate; }
	FIntPoint GetDimensions() const { return Dimensions; }
	const FString& GetPath() const { return Path; }
	/** Text shown while nothing can be shown ("Opening...", "Could not open this video"). */
	FText GetStatusText() const;

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	//~ FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("STheatreMocapVideoView"); }

private:
	TObjectPtr<UMediaPlayer> Player = nullptr;
	TObjectPtr<UMediaTexture> Texture = nullptr;
	TObjectPtr<UFileMediaSource> Source = nullptr;
	FSlateBrush Brush;

	FString Path;
	bool bReady = false;
	bool bFailed = false;
	double Duration = 0.0;
	double FrameRate = 0.0;
	FIntPoint Dimensions = FIntPoint::ZeroValue;
	/** A seek asked for before the file was ready. */
	double PendingSeek = -1.0;
};
