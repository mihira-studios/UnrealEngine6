// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"

class USkeletalMeshComponent;

/**
 * Keeps a played-back character's skeletal mesh BOUNDS around its animated pose.
 *
 * Root cause (UE 5.8 source): a character Theatre plays back is a USkeletalMeshComponent the USD stage actor
 * generates (FUsdSkelSkeletonTranslator), posed by SetPosition + RefreshBoneTransforms on every stage-time change.
 * Theatre turns USD.GeneratePhysicsAssets off (Theatre.cpp, stage-load cost), so that component has NO physics
 * asset, and USkinnedMeshComponent::CalcMeshBound falls to its last branch: the mesh asset's bounds (the
 * bind-pose box) moved by the root bone's translation (USkeletalMeshComponent::CalcBounds passes
 * RootBoneTranslation). Nothing in that box follows the pose: a body that folds, lies down, falls or ragdolls away
 * from its root bone leaves it, and the renderer culls the character while part of it is still on screen.
 * Measured: a takedown victim's pelvis outside the component's Bounds on 6 frames (read-back verify,
 * "bounds-out 6").
 *
 * The fix, with no physics asset and no engine edit: before every end-of-frame render update of a world
 * (FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates, which also runs right before every render of the world -
 * editor viewport and shot render alike), each generated CHARACTER component's BoundsScale is set to the smallest
 * value at which the engine's own box (bind-pose box + root translation, scaled about its centre) holds every bone
 * of the CURRENT pose plus a skin margin (SkinReach, from the mesh's own vertices). BoundsScale is the one knob
 * CalcMeshBound applies to that branch.
 *
 * Bounds only: nothing here touches a pose, a transform, an animation or anything recorded. Characters only
 * (prim path category chr): a prop's bounds feed the traversal obstacle box (TheatreRouteTraversal::ReadObstacleBox),
 * which is a simulation input and must not move.
 *
 * Off switch for an A/B: Theatre.PlaybackBounds 0 (restores BoundsScale 1 on every component it raised).
 */
namespace TheatrePlaybackBounds
{
	void Register();
	void Unregister();

	/**
	 * PURE. How far the skin reaches from the skeleton, in the bind pose: the largest distance from any vertex to its
	 * NEAREST joint (same units as the inputs; 0 if either is empty). Every vertex is within this distance of some
	 * joint, every joint is inside the box, so the joint box grown by it on every side holds the skin - in any pose, as
	 * long as skinning keeps a vertex near its own joint. Deliberately NOT read off the mesh asset's bounds: the USD
	 * importer inflates those (USDSkeletalDataConversion.cpp, ~2x), which made the first version's margin ~1 m.
	 */
	double SkinReach(TConstArrayView<FVector3f> Vertices, TConstArrayView<FVector> Joints);

	/**
	 * PURE. The smallest BoundsScale (>= 1) at which UnscaledBox, scaled about its own centre, contains BoneBox grown
	 * by Margin on every side. Both boxes and the margin in the component's local space (component units are not
	 * necessarily cm; the ratio does not care). An invalid box needs nothing (1).
	 */
	double RequiredBoundsScale(const FBox& UnscaledBox, const FBox& BoneBox, double Margin);

	/**
	 * PURE. The BoundsScale to apply given the current one: grows at once to Required (coverage is never late),
	 * shrinks only when Required has fallen clearly below Current, so a pose hovering near a threshold does not
	 * re-bound the component every frame.
	 */
	double NextBoundsScale(double Current, double Required);

	/** One line for logs (the read-back verify): whether C is covered, its margin, current and required scale. */
	FString Describe(const USkeletalMeshComponent* C);
}
