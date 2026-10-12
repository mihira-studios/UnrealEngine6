// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// SPIKE S1 (doc 71 section S1, Revision 3) - the motion-warping adapter seam for a pawn with NO movement component.
//
// UMotionWarpingComponent never pulls root motion itself. It only warps what an owner pushes through
// UMotionWarpingBaseAdapter::WarpLocalRootMotionDelegate, which UMotionWarpingComponent::CreateOwnerAdapter binds to
// its protected ProcessRootMotionPreConvertToWorld (MotionWarpingComponent.cpp:317-322). The engine ships two
// pushers: the CMC (UMotionWarpingCharacterAdapter, via CharacterMovement's ProcessRootMotionPreConvertToWorld hook,
// MotionWarpingCharacterAdapter.cpp:115-122 / 167-209) and Mover (UMotionWarpingMoverAdapter). ATheatreCharacterProxy
// has neither, and UMotionWarpingComponent::InitializeComponent only auto-creates an adapter for an ACharacter
// owner (MotionWarpingComponent.cpp:302-315) - so on the proxy the delegate is unbound and no modifier ever runs.
//
// This adapter is the third pusher: it answers the geometry questions the modifiers ask (actor, mesh, visual root,
// mesh rotation offset - the same answers UMotionWarpingMoverAdapter gives, MotionWarpingMoverAdapter.cpp:35-72) and
// exposes one call, Warp(), that the spike's root-motion consumer invokes once per fixed step with a context it
// builds exactly as the CMC adapter (live) or Mover's layered move (kinematic) build theirs.
//
// Throwaway with the spike. If S1 passes, the production consumer keeps this shape (doc 66 section 7).
// =====================================================================================

#include "CoreMinimal.h"
#include "MotionWarpingAdapter.h"
#include "TheatreMontageSpike.generated.h"

class ATheatreCharacterProxy;
class USkeletalMeshComponent;

UCLASS(Transient)
class UTheatreMontageSpikeWarpAdapter : public UMotionWarpingBaseAdapter
{
	GENERATED_BODY()

public:
	void SetProxy(ATheatreCharacterProxy* InProxy);

	virtual AActor* GetActor() const override;
	virtual USkeletalMeshComponent* GetMesh() const override;

	/** The mesh component's world location = the root bone's origin = the feet (Mover adapter's rule, :35-40). */
	virtual FVector GetVisualRootLocation() const override;

	/** The mesh's offset from the actor. On the proxy: (0,0,-half height) and a -90 yaw (TheatreCharacterProxy.cpp:62-68). */
	virtual FVector GetBaseVisualTranslationOffset() const override;
	virtual FQuat GetBaseVisualRotationOffset() const override;

	/**
	 * Pushes one step of COMPONENT-LOCAL root motion through the bound UMotionWarpingComponent (window discovery,
	 * modifier update, modifier ProcessRootMotion). Returns the input unchanged when nothing is bound.
	 */
	FTransform Warp(const FTransform& LocalRootMotion, float DeltaSeconds, const FMotionWarpingUpdateContext& Context) const;

	bool IsBound() const { return WarpLocalRootMotionDelegate.IsBound(); }

private:
	/** Weak: the adapter is outered to the proxy's MotionWarping component and dies with it. */
	TWeakObjectPtr<ATheatreCharacterProxy> Proxy;
};
