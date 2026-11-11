// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorViewportClient.h"
#include "SEditorViewport.h"

class AUsdStageActor;

/**
 * Review's "Theatre view" (canvas A5): a second live view of Theatre's own world inside the Review panel, showing the
 * preview Manny(s) in step with the footage. Perspective = free (orbit / fly like any editor viewport); a shot camera =
 * locked to that camera's position and lens every frame.
 */
class FTheatreMocapPreviewViewportClient : public FEditorViewportClient
{
public:
	explicit FTheatreMocapPreviewViewportClient(const TSharedRef<SEditorViewport>& InWidget);

	/** "" = Perspective (free); else the USD prim path of a shot camera to look through. */
	void SetCameraPrim(const FString& InPrimPath, AUsdStageActor* InStage);
	const FString& GetCameraPrim() const { return CameraPrim; }

	/** Frames the view on a world point (UE cm) from the side, a little above. */
	void FramePoint(const FVector& Target, float Distance);

	/** Perspective only: turns the view around the framed point by Degrees (yaw), keeping distance and height. */
	void Orbit(float Degrees);

	virtual void Tick(float DeltaSeconds) override;

private:
	FString CameraPrim;
	FVector FocusAim = FVector(0.f, 0.f, 95.f);
	TWeakObjectPtr<AUsdStageActor> Stage;
};

class STheatreMocapPreviewViewport : public SEditorViewport
{
public:
	SLATE_BEGIN_ARGS(STheatreMocapPreviewViewport) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	TSharedPtr<FTheatreMocapPreviewViewportClient> GetPreviewClient() const { return Client; }

protected:
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;

private:
	TSharedPtr<FTheatreMocapPreviewViewportClient> Client;
};
