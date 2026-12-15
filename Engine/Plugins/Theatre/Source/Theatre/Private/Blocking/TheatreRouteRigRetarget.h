// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// B5 (2026-12-14, lead: "go with the C++ retarget in the bake"): the Route bake's OWN retarget for a CONVERTED DCC character
// (theatre_py `_route_take.rig_verdict` == "converted": the kit Manny's joints first, then x_* extras). Proven first in numpy by
// .crew/scripts/b5_retarget_probe.py (run 10 / 11, `OwnRetarget`); this is that code, frame for frame, with ONE deliberate change:
// the contact IK fades in / out over GRampSeconds (0.25 s) instead of 4 frames.
//
// Why not copy the proxy's locals (what WriteCache does for the kit Manny): a converted character has its own bone LENGTHS, so the
// proxy's translations would stretch its mesh, and its x_* joints (appended after joint 161) are not Manny's. Why not UE's IK
// Retargeter: FRetargetSkeleton's end-of-branch logic assumes depth-first joint order, so x_* joints appended at 161+ never update
// and are left behind in world space (measured in run 9).
//
// THE RETARGET (every rotation a WORLD rotation in the TARGET's bone axes, every position world cm):
//   1. Reference: the character's bind pose (UE's reference pose) with its ROOT from rest (UE's reference root lies on its back for
//      a Z-up-cm skeleton, the kit Manny's too), placed by the target component (W_c); the proxy's reference pose placed so its root
//      lands on the character's reference root.
//   2. Aligned pose: the character's reference pose with each DRIVEN bone swung (minimal rotation) so its aim child points where
//      the proxy reference's does. Driven = a target bone the proxy also has, not ik_*, x_* or *twist*.
//   3. FK, per frame: driven bone rotation = R_src(t) * R_src_ref^-1 * R_aligned (the proxy's world delta from its reference);
//      every other bone = parent world * its reference local. Root position = the proxy root's; pelvis = the proxy pelvis, its
//      height above the root scaled by the characters' root->pelvis length ratio; every other bone at its reference offset.
//   4. Contacts: two-bone IK (thigh / calf / foot -> ball, upperarm / lowerarm / hand -> hand) toward the proxy's ball / hand world
//      position on frames the proxy plants it (ball < 10 cm/s, hand < 20 cm/s), faded over GRampSeconds either side; the pole is
//      the FK knee / elbow; the effector keeps its FK world rotation.
//   5. Rebuild (= 3's "every other bone") once more with the IK rotations: x_*, twists, ik_* follow their parents.
//
// PURE: no world, no USD, no UObject. FTransform composition is UE's: (A * B) applies A first.
// =====================================================================================

#include "CoreMinimal.h"

namespace TheatreGenAnim
{
	struct FCalibration;
	struct FSourceFrame;
}

namespace TheatreRouteRig
{
	/** The contact IK's fade, either side of a planted run (the probe used 4 frames; the lead was told 0.25 s). */
	inline constexpr double GRampSeconds = 0.25;
	/** Planted = the proxy's contact bone moves slower than this (cm/s), the probe's thresholds. */
	inline constexpr double GBallPlantedCmS = 10.0;
	inline constexpr double GHandPlantedCmS = 20.0;

	/** One skeleton's reference: names, parents (parent-before-child), reference locals. */
	struct FSkeletonRef
	{
		TArray<FName> Names;
		TArray<int32> Parents;
		TArray<FTransform> RefLocal;
	};

	/** Everything the per-frame retarget needs, derived once per bake from the two reference poses. */
	struct FSetup
	{
		// ---- target (the character)
		TArray<FName> Names;
		TArray<int32> Parents;
		TArray<FTransform> RefLocal;
		/** Target reference pose in world (RefCS * W_c): target bone axes, world cm, W_c's scale. */
		TArray<FTransform> RefWorld;
		FTransform TargetToWorld = FTransform::Identity;   // W_c
		FTransform BasisTInv = FTransform::Identity;       // T^-1 (TheatreGenAnim::FCalibration::BasisT)
		int32 RootIndex = 0;
		int32 PelvisIndex = INDEX_NONE;

		// ---- per target bone
		TArray<int32> SourceIndex;      // the proxy bone of the same name, else INDEX_NONE
		TArray<bool> bDriven;
		TArray<int32> AimChild;         // the target bone this one aims at (INDEX_NONE = no swing)
		TArray<FQuat> AlignedRot;       // R_aligned (world, target axes)
		TArray<FQuat> SourceRefRotInv;  // R_src_ref^-1 (world, target axes)
		TArray<double> SwingDeg;        // the aim swing applied (diagnostic)

		double PelvisScale = 1.0;

		struct FLimb
		{
			int32 Upper = INDEX_NONE, Mid = INDEX_NONE, End = INDEX_NONE, Contact = INDEX_NONE; // target indices
			int32 SourceContact = INDEX_NONE;
			double PlantedCmS = 0.0;
			FName ContactName;
		};
		TArray<FLimb> Limbs;

		int32 NumDriven() const;
	};

	/**
	 * Builds the setup. Refuses (false, OutError) when: the skeletons are not parent-before-child, the target has no root / pelvis the
	 * proxy also has, or the character's reference pose is not standing (its head is not above its root in world). OutLog gets the
	 * driven / rebuilt counts, the pelvis scale and the largest aim swings.
	 */
	bool BuildSetup(const FSkeletonRef& Target, const FSkeletonRef& Source, const FTransform& TargetToWorld, const FTransform& BasisT,
		FSetup& Out, FString& OutError, TArray<FString>& OutLog);

	/** One proxy frame: component-space bones (proxy ref order) and the proxy component's world transform. */
	struct FSourcePose
	{
		const TArray<FTransform>* ComponentSpace = nullptr;
		FTransform MeshToWorld = FTransform::Identity;
	};

	struct FStats
	{
		int32 IkFrames[4] = { 0, 0, 0, 0 }; // frames with any IK weight, per limb (Limbs order)
		double MaxContactErrCm = 0.0;       // after IK, on fully planted frames (reachable goals read ~0)
	};

	/**
	 * Retargets every frame. OutWorld[n][b] = target bone b's WORLD transform (target bone axes, world cm, W_c's scale) - exactly the
	 * representation TheatreGenAnim::ExpectedTargetWorld returns, so WriteCache's locals and the read-back's expectation come from it.
	 */
	bool Retarget(const FSetup& Setup, const TArray<FSourcePose>& Frames, double Fps, TArray<TArray<FTransform>>& OutWorld,
		FStats& OutStats, FString& OutError);

	/** Locals for WriteCache from OutWorld's one frame: root = World[root] * W_c^-1, every other bone relative to its parent. */
	void WorldToLocals(const FSetup& Setup, const TArray<FTransform>& World, TArray<FTransform>& OutLocal);

	/**
	 * The bake's one entry: BuildSetup from the calibration (target = the generated mesh's reference pose, W_c, T; source = the
	 * calibrated proxy mesh's reference skeleton) then Retarget over the recorded frames. Deterministic, so the cache writer's input and
	 * the read-back's expectation are computed from the same frames by the same call. OutLog = setup + stats lines.
	 */
	bool RetargetCalibrated(const TheatreGenAnim::FCalibration& Cal, const TArray<TheatreGenAnim::FSourceFrame>& Frames, double Fps,
		TArray<TArray<FTransform>>& OutWorld, FString& OutError, TArray<FString>& OutLog);
}
