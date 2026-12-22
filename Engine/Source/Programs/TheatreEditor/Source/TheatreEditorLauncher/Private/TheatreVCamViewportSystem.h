// Copyright Mihira Visual Labs Pvt Ltd

#pragma once

#include "CoreMinimal.h"
#include "Util/Viewport/VCamViewportSystemRegistry.h"

class STheatreViewport;

/**
 * Supplies VCam with this shell's viewport.
 *
 * VCam's built-in FEditorViewportSystem resolves viewports via GEditor->GetLevelViewportClients() and a
 * Level Editor config key ("Viewport 1"), and hard-casts the widget to SLevelViewport. This shell has
 * STheatreViewport (an SEditorViewport) driven by FTheatreViewportClient (an FEditorViewportClient) and
 * deliberately does NOT derive from the Level Editor types - so VCam finds nothing and reports
 * "Missing target viewport: Viewport 1", leaving the output provider with nowhere to render.
 *
 * Registering this via UE::VCamCore::RegisterExternalViewportSystem substitutes it for the Level Editor
 * system in non-game worlds. See VCamViewportSystemRegistry.h.
 *
 * The shell has exactly ONE viewport, so EVCamTargetViewportID is ignored throughout - every ID maps to
 * the same viewport. That mirrors how FGameViewportSystem treats the single player viewport.
 */
class FTheatreVCamViewportSystem : public UE::VCamCore::IVCamViewportSystem
{
public:

	explicit FTheatreVCamViewportSystem(const TSharedRef<STheatreViewport>& InViewport);

	/** Publishes this as the IVCamViewportSystem modular feature. Registration is by raw `this`, so the owner must Unregister before destruction. */
	void Register();
	void Unregister();

	//~ Begin IViewportLocker Interface
	virtual TWeakObjectPtr<AActor> GetActorLock(EVCamTargetViewportID ViewportID) const override;
	/** The shell has no cinematic-lock concept (that is a Sequencer/Level Editor construct), so always null. */
	virtual TWeakObjectPtr<AActor> GetCinematicActorLock(EVCamTargetViewportID ViewportID) const override;
	virtual bool IsViewportLocked(EVCamTargetViewportID ViewportID) const override;
	virtual void SetActorLock(EVCamTargetViewportID ViewportID, const UE::VCamCore::FActorLockContext& LockInfo) override;
	//~ End IViewportLocker Interface

	//~ Begin IViewportResolutionChanger Interface
	virtual void ApplyOverrideResolutionForViewport(EVCamTargetViewportID ViewportID, uint32 NewViewportSizeX, uint32 NewViewportSizeY) override;
	virtual void RestoreOverrideResolutionForViewport(EVCamTargetViewportID ViewportID) override;
	//~ End IViewportResolutionChanger Interface

	//~ Begin IViewportGetter Interface
	virtual TSharedPtr<FSceneViewport> GetSceneViewport(EVCamTargetViewportID ViewportID) const override;
	virtual TWeakPtr<SWindow> GetInputWindow(EVCamTargetViewportID ViewportID) const override;
	virtual FEditorViewportClient* GetEditorViewportClient(EVCamTargetViewportID ViewportID) const override;
	//~ End IViewportGetter Interface

private:

	/**
	 * Weak: FTheatreMainWindow owns the viewport and tears it down on Shutdown. Every accessor re-pins,
	 * so a stale registration degrades to "no viewport" (VCam's own not-found path) rather than a dangling
	 * pointer. Shutdown still unregisters explicitly.
	 */
	TWeakPtr<STheatreViewport> Viewport;

	/** @return The typed client, or nullptr if the viewport has gone away. */
	class FTheatreViewportClient* GetTheatreClient() const;
};
