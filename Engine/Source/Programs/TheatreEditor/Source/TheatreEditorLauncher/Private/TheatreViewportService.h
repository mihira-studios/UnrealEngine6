// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ITheatreViewportService.h"

class STheatreViewport;
class STheatreChipDock;

/**
 * Launcher-side implementation of the viewport-handle bus (see ITheatreViewportService).
 *
 * Owned by FTheatreMainWindow for the whole session. Registered with IModularFeatures so the
 * dynamically loaded Theatre plugin can reach the launcher's viewport (STheatreViewport /
 * FTheatreViewportClient) without any static link between the two, then unregistered on
 * shutdown. Holds only a weak pointer to the viewport so it never keeps it alive.
 */
class FTheatreViewportService : public ITheatreViewportService
{
public:
	FTheatreViewportService(const TSharedRef<STheatreViewport>& InViewport, const TSharedRef<STheatreChipDock>& InChipDock);

	/** Register/unregister this instance as the TheatreViewportService modular feature. */
	void Register();
	void Unregister();

	//~ Begin ITheatreViewportService interface
	virtual void AddViewportOverlay(const TSharedRef<SWidget>& InWidget, int32 ZOrder) override;
	virtual void RemoveViewportOverlay(const TSharedRef<SWidget>& InWidget) override;
	virtual void RegisterDockPanel(const FTheatreDockPanelDesc& Desc, const TSharedRef<SWidget>& PanelContent) override;
	virtual void UnregisterDockPanel(FName Id) override;
	virtual void SetDockPanelOpen(FName Id, bool bOpen) override;
	virtual bool IsDockPanelOpen(FName Id) const override;
	virtual float GetDockPanelEdgeExtent(FName Id) const override;
	virtual float GetDockChromeGap() const override;
	virtual float GetDockEdgeChromeExtent(ETheatreDockEdge Edge) const override;
	virtual void SetDockBlockingOverlay(const TSharedPtr<SWidget>& InWidget) override;
	virtual TSharedPtr<SWidget> GetDockBlockingOverlay() const override;
	virtual void AddTopmostOverlay(const TSharedRef<SWidget>& InWidget) override;
	virtual void RemoveTopmostOverlay(const TSharedRef<SWidget>& InWidget) override;
	virtual void RegisterActionChip(FName Id, const FText& Label, const FSlateBrush* Icon, ETheatreDockEdge ChipEdge,
		int32 ChipOrder, float ChipWidth, float ChipHeight, FSimpleDelegate OnClicked) override;
	virtual int32 GetGizmoMode() const override;
	virtual void SetGizmoMode(int32 InMode) override;
	virtual int32 GetGizmoCoordSpace() const override;
	virtual void SetGizmoCoordSpace(int32 InSpace) override;
	virtual bool GetViewTransform(FVector& OutLocation, FRotator& OutRotation) const override;
	virtual void SetPilotActor(AActor* InActor) override;
	virtual void ClearPilotActor() override;
	virtual AActor* GetPilotActor() const override;
	virtual void FrameActor(AActor* InActor) override;
	virtual void SetGameView(bool bEnable) override;
	virtual bool IsInGameView() const override;
	virtual void SetCameraBodiesVisible(bool bVisible) override;
	virtual void SetHelpersVisible(bool bVisible) override;
	virtual bool AreHelpersVisible() const override;
	virtual void FocusViewportOnSelection() override;
	virtual void RegisterGlobalShortcut(FName Id, FName KeyName, bool bCtrl, bool bShift, bool bAlt,
		FSimpleDelegate OnPressed) override;
	virtual bool GetDropWorldLocation(const FVector2D& ScreenSpacePosition, FVector& OutWorldLocation) const override;
	virtual void SetDockPanelSize(FName Id, float PanelSize) override;
	virtual bool PickSurface(const FVector2D& ScreenSpacePosition, FHitResult& OutHit) const override;
	//~ End ITheatreViewportService interface

private:
	TWeakPtr<STheatreViewport> Viewport;
	TWeakPtr<STheatreChipDock> ChipDock;
	bool bRegistered = false;
};
