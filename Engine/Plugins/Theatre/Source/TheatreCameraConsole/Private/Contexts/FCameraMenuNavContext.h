// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// D-pad list-browse overlay context (Doc 16 §3.1-3.2). Two sub-levels: Body list, then that
// body's Sensor-Mode list. Pushed when the console panel's Body or Sensor-Mode picker is focused
// while a controller is present; popped on panel confirm/cancel/close.

#include "CoreMinimal.h"
#include "TheatreCameraContextStack.h"
#include "TheatreVmTypes.h"

struct FCameraBodyEntry;

enum class ECameraMenuNavLevel : uint8
{
	Body,
	SensorMode
};

class FCameraMenuNavContext : public ITheatreCameraInputContext
{
public:
	/** Catalog pointer is owned by the module (FCameraSensorDB lives for the module's lifetime) --
	 *  this context never owns or copies it. CameraNode must already be a valid, resolved
	 *  TheatreVm::FNodeId for the camera prim (Doc 16 §3.1's ResolveByPath pattern). */
	FCameraMenuNavContext(AActor* InActor, TSharedRef<FCameraConsoleState> InState,
		TheatreVm::FNodeId InCameraNode, const TArray<FCameraBodyEntry>* InCatalog);

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override;
	virtual const TCHAR* GetDebugName() const override { return TEXT("FCameraMenuNavContext"); }
	
	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;

	ECameraMenuNavLevel GetLevel() const { return Level; }
	int32 GetBodyIndex() const { return BodyIndex; }
	int32 GetModeIndex() const { return ModeIndex; }

	/** Fired whenever the cursor position or level changes, so the console panel's SListView can
	 *  keep its own selection visually in sync with D-pad browsing. */
	FSimpleDelegate OnCursorChanged;
	/** Fired when this context pops itself (confirm-at-leaf or cancel-at-root) -- lets the panel
	 *  know to stop treating itself as "controller-driven" for this picker. */
	FSimpleDelegate OnClosed;

private:
	void MoveCursor(int32 Delta);
	void Confirm();
	void Back();

	const TArray<FCameraBodyEntry>* Catalog = nullptr;
	ECameraMenuNavLevel Level = ECameraMenuNavLevel::Body;
	int32 BodyIndex = 0;
	int32 ModeIndex = 0;
	TheatreVm::FNodeId CameraNode = TheatreVm::InvalidNodeId;
};
