// Copyright 2026 Mihira Visual Labs

#pragma once

// =====================================================================================
// TheatreGenAnimTake cache writer (doc 53 section 12 step 7). Turns a recorded proxy pose stream into a
// UsdSkelAnimation cache layer for one USD character, using UE's own exporter
// (UnrealToUsd::ConvertAnimSequence) for the joint-local conversion.
//
// pxr-FREE HEADER. Every pxr include lives in TheatreGenAnimCacheWriter.cpp between USDIncludesStart/End,
// the same way TheatreWaypointTake.cpp already does in this (non-RTTI) module. UE's own USDExporter
// module calls ConvertAnimSequence without bUseRTTI, which is the precedent that this compiles.
//
// FRAMES. Three transform spaces appear below; the naming is fixed:
//   * SOURCE = the proxy's skeletal mesh (SKM_Manny / UEFN mannequin, driven by the locomotion ABP).
//   * TARGET = the stage actor's GENERATED USkeletalMeshComponent for the USD character's Skeleton prim
//              (FUsdSkelSkeletonTranslator owns it - the Skeleton prim, not the SkelRoot).
//   * UE FTransform composition: (A * B) applies A FIRST, then B. Every formula here is written that way.
//
// THE ONE MEASURED UNKNOWN (why Calibrate exists). The design (doc 53 section 12) says "child bones keep
// their local transforms". That holds only if the TARGET skeleton's UE bone-local frames equal the
// SOURCE's. The USD importer converts every joint with the COMPOSED stage's up-axis and metersPerUnit
// (UsdToUnreal::ConvertMatrix, USDTypesConversion.cpp:317-331: ConvertAxes + translation x mpu/0.01),
// while this stage's skeleton data is authored Z-up cm under a SkelRoot rotateX(-90) scale(0.01) on a
// Y-up metres stage. If so, the target's locals are the source's rotated 90 deg about X and x100 - and
// copying locals verbatim would produce a character that is silently rotated and x100 in its limbs.
// Calibrate does not assume either way: it tests both hypotheses against the two REST poses and picks
// the one the data supports, or refuses.
// =====================================================================================

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UsdWrappers/UsdStage.h"

class USkeletalMesh;
class USkeletalMeshComponent;

namespace TheatreGenAnim
{
	/** How TARGET bone-local frames relate to SOURCE bone-local frames. Measured by Calibrate, never assumed. */
	enum class EBoneConvention : uint8
	{
		Unknown,
		/** Target local == source local (the design's literal "children keep their locals"). */
		Identity,
		/** Target local == Import(composed stage){ Export(Z-up, 0.01 mpu){ source local } }: the skeleton data is Z-up cm. */
		SkelSpaceZUpCm,
	};

	const TCHAR* LexToString(EBoneConvention Convention);

	/** One recorded proxy pose, per STAGE frame. Arrays are in the SOURCE mesh's ref-skeleton order. */
	struct FSourceFrame
	{
		FTransform MeshToWorld;              // W_p(t): the proxy SkeletalMeshComponent's world transform
		TArray<FTransform> ComponentSpace;   // B_p(t): component-space bone transforms (what renders)
		TArray<FTransform> BoneSpace;        // parent-local as the component reports them (diagnostic only)
	};

	struct FCalibration
	{
		EBoneConvention Convention = EBoneConvention::Unknown;

		/**
		 * T: the SOURCE-component -> TARGET-component basis map (point map p -> L p, L linear incl. scale).
		 * Convention is Phi(X) = T^-1 * X * T for any source-space transform X. Identity for EBoneConvention::Identity.
		 */
		FTransform BasisT = FTransform::Identity;

		/** W_c: the target component's world transform at calibration. Static - the slot does not move. */
		FTransform TargetToWorld = FTransform::Identity;

		/** Proxy MESH world transform that puts its rest pose on the target's rest pose (the slot placement + facing). */
		FTransform StartMeshToWorld = FTransform::Identity;

		/** Composed stage metadata the conversion ran against. */
		double StageMetersPerUnit = 0.0;
		bool bStageZUp = false;

		// Per TARGET bone (target mesh ref-skeleton order == USD Skeleton joint order, asserted in Calibrate).
		TArray<FName> TargetBoneNames;
		TArray<int32> TargetParents;
		/** The generated mesh's REFERENCE pose - built by the importer from the Skeleton's bindTransforms. */
		TArray<FTransform> TargetRefLocal;
		/**
		 * The Skeleton's restTransforms, converted exactly as the importer converts an animation sample
		 * (UsdToUnreal::ConvertMatrix on the composed stage). NOT the same as the reference pose on the kit
		 * Manny: its bind root is rotated 90 deg (lying down, compensated by geomBindTransform) while rest
		 * stands. Rest is the character's standing pose, so placement, the convention test and unmapped-bone
		 * fallbacks use it. Falls back to TargetRefLocal (logged) if restTransforms is not authored.
		 */
		TArray<FTransform> TargetRestLocal;
		TArray<int32> SourceIndex;      // INDEX_NONE if the source has no bone of that name
		TArray<bool> bMapped;           // source has it AND every target ancestor is mapped

		int32 NumMapped = 0;
		TArray<FName> TargetOnly;       // in the USD skeleton, not the proxy
		TArray<FName> SourceOnly;       // in the proxy, not the USD skeleton

		TWeakObjectPtr<const USkeletalMesh> SourceMesh;
		TWeakObjectPtr<const USkeletalMesh> TargetMesh;
	};

	/** The USD side of one character, resolved from the composed stage and asserted consistent. */
	struct FBindingInfo
	{
		FString SlotPath;
		FString SkeletonPath;   // slot + theatre:skelRootSuffix (kit Manny); the Skeleton under that SkelRoot (B5 converted character)
		FString AnimationPath;  // slot + theatre:skelRootSuffix + "/Animation"
		TArray<FString> Joints; // the bound Skeleton's `joints`, in order
		bool bMasterAuthorsScales = false;
	};

	/**
	 * Resolves slot -> Skeleton -> Animation on the composed stage and asserts: the Skeleton's
	 * skel:animationSource targets the Animation leaf; composed Animation.joints == Skeleton.joints
	 * token-for-token IN ORDER (master's local opinion outranks the payload, so a mismatch there would
	 * silently re-map every joint); no layer in the stage's local layer stack authors translations or
	 * rotations on the leaf (a stronger default would outrank the cache's time samples).
	 */
	bool ValidateBinding(const UE::FUsdStage& Stage, const FString& SlotPath, FBindingInfo& Out, TArray<FString>& OutLog);

	/** Measures EBoneConvention from the two rest poses, derives T, W_c and the start placement. Refuses on ambiguity. */
	bool Calibrate(const USkeletalMeshComponent& Target, const USkeletalMesh& SourceMesh, const UE::FUsdStage& Stage,
		const FString& SkeletonPath, FCalibration& Out, TArray<FString>& OutLog);

	/** Target-bone WORLD transform the read-back must show for this source frame: T^-1 * (B_p * W_p). Mapped bones only. */
	FTransform ExpectedTargetWorld(const FCalibration& Calibration, const FSourceFrame& Frame, int32 TargetBone);

	struct FWriteParams
	{
		FString CacheFilePath;          // must not exist
		double StartTimeCode = 0.0;     // sample n is authored at StartTimeCode + n
		double TimeCodesPerSecond = 0.0;
		double FramesPerSecond = 0.0;
		TArray<FSourceFrame> Frames;    // one per stage frame
		/**
		 * B5 (2026-12-14): a converted DCC character's retargeted pose (TheatreRouteRig::Retarget), one row per frame, each the WORLD
		 * transform of every target bone in target ref order (the representation ExpectedTargetWorld returns). When set, the locals are
		 * taken from it (root = World * W_c^-1, every other bone relative to its parent) instead of the proxy's; Frames still sets the
		 * frame count. Null = the kit Manny path, unchanged.
		 */
		const TArray<TArray<FTransform>>* TargetWorld = nullptr;
	};

	/**
	 * Converts Frames with UnrealToUsd::ConvertAnimSequence (raw-data evaluation forced), corrects the one
	 * unit asymmetry between that exporter and the importer (see the .cpp), re-orders every array into
	 * Binding.Joints order, verifies the result by running the IMPORTER's own conversion back over it, and
	 * writes the layer. Nothing is written if any check fails.
	 */
	bool WriteCache(const USkeletalMeshComponent& Target, const UE::FUsdStage& Stage, const FBindingInfo& Binding,
		const FCalibration& Calibration, const FWriteParams& Params, TArray<FString>& OutLog);

	/** Stringifies a transform for logs / state files: "loc(x,y,z) rot(p,y,r) quat(x,y,z,w) scale(x,y,z)". */
	FString Describe(const FTransform& Transform);
}
