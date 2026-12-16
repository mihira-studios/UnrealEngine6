// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreGenAnimCacheWriter.h"
#include "Usd/TheatreSceneFormat.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/Paths.h"


#if USE_USD_SDK && WITH_EDITOR

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ReferenceSkeleton.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/Package.h"
#include "USDMemory.h"
#include "USDSkeletalDataConversion.h"
#include "USDTypesConversion.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/quatf.h"
#include "pxr/base/gf/vec3f.h"
#include "pxr/base/gf/vec3h.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/types.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/propertySpec.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/relationship.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/metrics.h"
#include "pxr/usd/usdSkel/animation.h"
#include "pxr/usd/usdSkel/root.h"
#include "pxr/usd/usdSkel/bindingAPI.h"
#include "pxr/usd/usdSkel/skeleton.h"
#include "pxr/usd/usdSkel/utils.h"
#include "USDIncludesEnd.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreGenAnimCache, Log, All);

#endif // USE_USD_SDK && WITH_EDITOR

namespace TheatreGenAnim
{
	const TCHAR* LexToString(EBoneConvention Convention)
	{
		switch (Convention)
		{
		case EBoneConvention::Identity:       return TEXT("Identity (target local == source local)");
		case EBoneConvention::SkelSpaceZUpCm: return TEXT("SkelSpaceZUpCm (skeleton data is Z-up cm, re-read by the importer on the composed stage)");
		default:                              return TEXT("Unknown");
		}
	}

	FString Describe(const FTransform& Transform)
	{
		const FVector L = Transform.GetLocation();
		const FRotator R = Transform.Rotator();
		const FQuat Q = Transform.GetRotation();
		const FVector S = Transform.GetScale3D();
		return FString::Printf(TEXT("loc(%.4f,%.4f,%.4f) rot(p%.4f,y%.4f,r%.4f) quat(%.6f,%.6f,%.6f,%.6f) scale(%.6f,%.6f,%.6f)"),
			L.X, L.Y, L.Z, R.Pitch, R.Yaw, R.Roll, Q.X, Q.Y, Q.Z, Q.W, S.X, S.Y, S.Z);
	}

	FTransform ExpectedTargetWorld(const FCalibration& Calibration, const FSourceFrame& Frame, int32 TargetBone)
	{
		// Target bone world = T^-1 * B_p,world  (derivation in WriteCache). Positions are exactly the proxy's
		// (T is linear, T^-1 leaves the origin fixed); the T^-1 only re-expresses the bone's FRAME in target axes.
		const int32 S = Calibration.SourceIndex[TargetBone];
		return Calibration.BasisT.Inverse() * (Frame.ComponentSpace[S] * Frame.MeshToWorld);
	}
}

#if USE_USD_SDK && WITH_EDITOR

namespace TheatreGenAnim
{
	namespace
	{
		void Say(TArray<FString>& OutLog, ELogVerbosity::Type Verbosity, const FString& Line)
		{
			FScopedUnrealAllocs UnrealAllocs; // OutLog outlives any USD-alloc scope the caller is in
			OutLog.Add(Line);
			switch (Verbosity)
			{
			case ELogVerbosity::Error:   UE_LOG(LogTheatreGenAnimCache, Error, TEXT("%s"), *Line); break;
			case ELogVerbosity::Warning: UE_LOG(LogTheatreGenAnimCache, Warning, TEXT("%s"), *Line); break;
			default:                     UE_LOG(LogTheatreGenAnimCache, Log, TEXT("%s"), *Line); break;
			}
		}
#define THEATRE_SAY(Verb, Fmt, ...) Say(OutLog, ELogVerbosity::Verb, FString::Printf(Fmt, ##__VA_ARGS__))

		std::string ToUtf8(const FString& S)
		{
			return std::string(TCHAR_TO_UTF8(*S));
		}

		FString FromUtf8(const std::string& S)
		{
			return FString(UTF8_TO_TCHAR(S.c_str()));
		}

		FString LeafOf(const FString& JointPath)
		{
			int32 Slash = INDEX_NONE;
			return JointPath.FindLastChar(TEXT('/'), Slash) ? JointPath.Mid(Slash + 1) : JointPath;
		}

		double AngleDeg(const FQuat& A, const FQuat& B)
		{
			return FMath::RadiansToDegrees(A.GetNormalized().AngularDistance(B.GetNormalized()));
		}

		/** The skeleton space the kit's Manny is authored in (stage facts: SkelRoot rotateX(-90) + scale 0.01 on a Y-up m stage). */
		FUsdStageInfo MakeSkelSpaceInfo(const FUsdStageInfo& Composed)
		{
			FUsdStageInfo SkelSpace = Composed;
			SkelSpace.UpAxis = EUsdUpAxis::ZAxis;
			SkelSpace.MetersPerUnit = 0.01;
			return SkelSpace;
		}

		/**
		 * Phi: source-local -> target-local. Built ONLY from UE's own exported conversions, never hand-rolled axes:
		 *   SkelSpaceZUpCm: ConvertTransformToUsdSpace(Z-up, 0.01) is exactly what UE's exporter writes for a UE
		 *   transform on a Z-up cm stage; ConvertTransformToUESpace(composed) is exactly what the importer does with
		 *   a joint on this stage (USDTypesConversion.cpp:98-120; the importer's per-joint call is the equivalent
		 *   UsdToUnreal::ConvertMatrix(StageInfo, M), :317-331). Both are homomorphisms (axis conjugation + uniform
		 *   translation scale), so Phi(A * B) == Phi(A) * Phi(B) and a whole chain converts consistently.
		 */
		FTransform ApplyConvention(EBoneConvention C, const FTransform& SourceLocal, const FUsdStageInfo& Composed)
		{
			if (C != EBoneConvention::SkelSpaceZUpCm)
			{
				return SourceLocal;
			}
			return UsdUtils::ConvertTransformToUESpace(Composed, UsdUtils::ConvertTransformToUsdSpace(MakeSkelSpaceInfo(Composed), SourceLocal));
		}

		FTransform InvertConvention(EBoneConvention C, const FTransform& TargetLocal, const FUsdStageInfo& Composed)
		{
			if (C != EBoneConvention::SkelSpaceZUpCm)
			{
				return TargetLocal;
			}
			return UsdUtils::ConvertTransformToUESpace(MakeSkelSpaceInfo(Composed), UsdUtils::ConvertTransformToUsdSpace(Composed, TargetLocal));
		}

		/** CS[i] = Local[i] * CS[parent]. UE ref skeletons are parent-before-child, which is checked. */
		bool LocalsToComponent(const TArray<FTransform>& Local, const TArray<int32>& Parents, TArray<FTransform>& OutCS)
		{
			OutCS.SetNum(Local.Num());
			for (int32 I = 0; I < Local.Num(); ++I)
			{
				const int32 P = Parents[I];
				if (P >= I)
				{
					return false;
				}
				OutCS[I] = (P == INDEX_NONE) ? Local[I] : Local[I] * OutCS[P];
			}
			return true;
		}

		void ReadRef(const FReferenceSkeleton& Ref, TArray<FName>& Names, TArray<int32>& Parents, TArray<FTransform>& Local)
		{
			const int32 N = Ref.GetNum();
			Names.SetNum(N);
			Parents.SetNum(N);
			Local = Ref.GetRefBonePose();
			for (int32 I = 0; I < N; ++I)
			{
				Names[I] = Ref.GetBoneName(I);
				Parents[I] = Ref.GetParentIndex(I);
			}
		}

		struct FHypothesisScore
		{
			EBoneConvention Convention = EBoneConvention::Unknown;
			int32 Tested = 0;
			int32 RotWithin1Deg = 0;
			double MaxRotDeg = 0.0;
			double MaxTransCm = 0.0;
			double MedianTransCm = 0.0;
			double MedianRelTrans = 0.0;
			FName WorstRotBone;
			FName WorstTransBone;
			TArray<FString> RotOutliers;
			double Fraction() const { return Tested > 0 ? double(RotWithin1Deg) / double(Tested) : 0.0; }
		};
	}

	bool ValidateBinding(const UE::FUsdStage& Stage, const FString& SlotPath, FBindingInfo& Out, TArray<FString>& OutLog)
	{
		FScopedUsdAllocs UsdAllocs;

		pxr::UsdStageRefPtr PxrStage{Stage};
		if (!PxrStage)
		{
			THEATRE_SAY(Error, TEXT("ValidateBinding: no stage."));
			return false;
		}
		Out = FBindingInfo();
		Out.SlotPath = SlotPath;

		const pxr::UsdPrim Slot = PxrStage->GetPrimAtPath(pxr::SdfPath(ToUtf8(SlotPath)));
		if (!Slot)
		{
			THEATRE_SAY(Error, TEXT("ValidateBinding: slot prim %s not on the composed stage."), *SlotPath);
			return false;
		}

		// The SAME attribute load_skel_anim_to_layer resolves the leaf from (animlib, SKEL_ROOT_SUFFIX_KEY). Its
		// naming-convention fallback is NOT mirrored here: if the attr is missing, the Python side and this side
		// could land on different prims, which is exactly the silent failure this check exists to exclude.
		std::string Suffix;
		const pxr::UsdAttribute SuffixAttr = Slot.GetAttribute(pxr::TfToken("theatre:skelRootSuffix"));
		if (!SuffixAttr || !SuffixAttr.Get(&Suffix) || Suffix.empty())
		{
			THEATRE_SAY(Error, TEXT("ValidateBinding: %s has no composed theatre:skelRootSuffix - refusing rather than guessing the leaf."), *SlotPath);
			return false;
		}
		// The LEAF (slot + suffix) carries the master binding (skel:animationSource + the Animation child), as Python resolves it.
		// Kit Manny: the leaf IS the Skeleton (/manny/root). B5 converted DCC character: the leaf is the SkelRoot (/root) and the
		// Skeleton its child (/root/skel, the SkelRoot's skel:skeleton) - UsdSkel inherits the animationSource down to it.
		const FString LeafPath = SlotPath + FromUtf8(Suffix);
		Out.AnimationPath = LeafPath + TEXT("/Animation");
		const pxr::UsdPrim LeafPrim = PxrStage->GetPrimAtPath(pxr::SdfPath(ToUtf8(LeafPath)));
		Out.SkeletonPath = LeafPath;
		if (LeafPrim && LeafPrim.IsA<pxr::UsdSkelRoot>())
		{
			pxr::SdfPathVector SkelTargets;
			pxr::UsdSkelBindingAPI(LeafPrim).GetSkeletonRel().GetForwardedTargets(&SkelTargets);
			TArray<FString> Children;
			for (const pxr::UsdPrim& Child : LeafPrim.GetChildren())
			{
				if (Child.IsA<pxr::UsdSkelSkeleton>())
				{
					Children.Add(FromUtf8(Child.GetPath().GetString()));
				}
			}
			if (SkelTargets.size() == 1)
			{
				Out.SkeletonPath = FromUtf8(SkelTargets[0].GetString());
			}
			else if (SkelTargets.empty() && Children.Num() == 1)
			{
				Out.SkeletonPath = Children[0];
			}
			else
			{
				THEATRE_SAY(Error, TEXT("ValidateBinding: SkelRoot %s binds %d skeleton(s) and has %d Skeleton child(ren) - cannot tell which one plays."),
					*LeafPath, static_cast<int32>(SkelTargets.size()), Children.Num());
				return false;
			}
			THEATRE_SAY(Log, TEXT("  %s is a SkelRoot (a converted DCC character): its Skeleton is %s, its Animation %s."), *LeafPath, *Out.SkeletonPath, *Out.AnimationPath);
		}

		const pxr::UsdSkelSkeleton Skeleton(PxrStage->GetPrimAtPath(pxr::SdfPath(ToUtf8(Out.SkeletonPath))));
		if (!Skeleton)
		{
			THEATRE_SAY(Error, TEXT("ValidateBinding: %s is not a composed UsdSkelSkeleton (nor a SkelRoot holding one)."), *Out.SkeletonPath);
			return false;
		}
		pxr::VtTokenArray SkelJoints;
		if (!Skeleton.GetJointsAttr().Get(&SkelJoints) || SkelJoints.empty())
		{
			THEATRE_SAY(Error, TEXT("ValidateBinding: %s has no joints."), *Out.SkeletonPath);
			return false;
		}
		for (const pxr::TfToken& Token : SkelJoints)
		{
			Out.Joints.Add(FromUtf8(Token.GetString()));
		}

		const pxr::UsdSkelAnimation Animation(PxrStage->GetPrimAtPath(pxr::SdfPath(ToUtf8(Out.AnimationPath))));
		if (!Animation)
		{
			THEATRE_SAY(Error, TEXT("ValidateBinding: %s is not a composed UsdSkelAnimation (master binding missing?)."), *Out.AnimationPath);
			return false;
		}
		pxr::VtTokenArray AnimJoints;
		Animation.GetJointsAttr().Get(&AnimJoints);
		if (AnimJoints.size() != SkelJoints.size())
		{
			THEATRE_SAY(Error, TEXT("JOINT ORDER ASSERTION FAILED: composed Animation.joints has %d entries, Skeleton.joints %d."),
				static_cast<int32>(AnimJoints.size()), static_cast<int32>(SkelJoints.size()));
			return false;
		}
		for (size_t J = 0; J < SkelJoints.size(); ++J)
		{
			if (AnimJoints[J] != SkelJoints[J])
			{
				THEATRE_SAY(Error, TEXT("JOINT ORDER ASSERTION FAILED at index %d: Animation '%s' vs Skeleton '%s'."),
					static_cast<int32>(J), *FromUtf8(AnimJoints[J].GetString()), *FromUtf8(SkelJoints[J].GetString()));
				return false;
			}
		}
		THEATRE_SAY(Log, TEXT("  JOINT ORDER ASSERTION 1 PASS: composed %s.joints == %s.joints, %d joints in identical order (first '%s', last '%s')."),
			*Out.AnimationPath, *Out.SkeletonPath, Out.Joints.Num(), *Out.Joints[0], *Out.Joints.Last());

		pxr::SdfPathVector Targets;
		pxr::UsdSkelBindingAPI(LeafPrim).GetAnimationSourceRel().GetTargets(&Targets); // on the leaf (== the Skeleton for the kit Manny)
		if (Targets.size() != 1 || FromUtf8(Targets[0].GetString()) != Out.AnimationPath)
		{
			THEATRE_SAY(Error, TEXT("ValidateBinding: %s skel:animationSource does not target exactly %s (%d target(s)%s)."),
				*LeafPath, *Out.AnimationPath, static_cast<int32>(Targets.size()),
				Targets.empty() ? TEXT("") : *FString::Printf(TEXT(", first %s"), *FromUtf8(Targets[0].GetString())));
			return false;
		}

		// A default (or samples) on translations/rotations in any LOCAL layer (root / master / lay / edits /
		// session) outranks the payload's time samples, so the cache would compose but never be seen.
		const pxr::SdfLayerHandleVector LocalStack = PxrStage->GetLayerStack(/*includeSessionLayers=*/true);
		auto IsLocal = [&LocalStack](const pxr::SdfLayerHandle& Layer)
		{
			for (const pxr::SdfLayerHandle& L : LocalStack)
			{
				if (L == Layer)
				{
					return true;
				}
			}
			return false;
		};
		auto AuthorsValue = [](const pxr::SdfPropertySpecHandle& Spec)
		{
			return Spec && (Spec->HasDefaultValue() || Spec->GetLayer()->GetNumTimeSamplesForPath(Spec->GetPath()) > 0);
		};
		const pxr::UsdAttribute Guarded[] = { Animation.GetTranslationsAttr(), Animation.GetRotationsAttr() };
		for (const pxr::UsdAttribute& Attr : Guarded)
		{
			for (const pxr::SdfPropertySpecHandle& Spec : Attr.GetPropertyStack(pxr::UsdTimeCode::Default()))
			{
				if (!AuthorsValue(Spec))
				{
					continue;
				}
				const FString LayerId = FromUtf8(Spec->GetLayer()->GetIdentifier());
				if (IsLocal(Spec->GetLayer()))
				{
					THEATRE_SAY(Error, TEXT("ValidateBinding: LOCAL layer %s authors %s - it would outrank any payloaded cache. Refusing."),
						*LayerId, *FromUtf8(Attr.GetName().GetString()));
					return false;
				}
				// e.g. the kit Manny's own manny_arg.usd rest defaults (arriving through the slot's ANCESTRAL payload), or a
				// prior take's cache. A DIRECT payload on the leaf from the lay outranks an ancestral arc (measured on sq02
				// 2026-09-25 with a session-layer payload: stack [cache, manny_arg.usd], value resolved from TimeSamples).
				THEATRE_SAY(Log, TEXT("  existing opinion on %s from non-local layer %s (%s) - outranked by the direct payload the activation authors; "
					"Verify re-checks the strongest layer."),
					*FromUtf8(Attr.GetName().GetString()), *LayerId, Spec->HasDefaultValue() ? TEXT("default") : TEXT("time samples"));
			}
		}
		for (const pxr::SdfPropertySpecHandle& Spec : Animation.GetScalesAttr().GetPropertyStack(pxr::UsdTimeCode::Default()))
		{
			if (AuthorsValue(Spec) && IsLocal(Spec->GetLayer()))
			{
				Out.bMasterAuthorsScales = true;
				THEATRE_SAY(Log, TEXT("  scales on the Animation leaf are authored in LOCAL layer %s - it outranks the cache's scales (compared in WriteCache)."),
					*FromUtf8(Spec->GetLayer()->GetIdentifier()));
			}
		}
		return true;
	}

	bool Calibrate(const USkeletalMeshComponent& Target, const USkeletalMesh& SourceMesh, const UE::FUsdStage& Stage,
		const FString& SkeletonPath, FCalibration& Out, TArray<FString>& OutLog)
	{
		Out = FCalibration();
		const USkeletalMesh* TargetMesh = Target.GetSkeletalMeshAsset();
		if (!TargetMesh)
		{
			THEATRE_SAY(Error, TEXT("Calibrate: target component %s has no skeletal mesh."), *Target.GetPathName());
			return false;
		}
		Out.TargetMesh = TargetMesh;
		Out.SourceMesh = &SourceMesh;

		pxr::UsdStageRefPtr PxrStage;
		{
			FScopedUsdAllocs UsdAllocs;
			PxrStage = pxr::UsdStageRefPtr{Stage};
		}
		const FUsdStageInfo Composed(PxrStage);
		Out.StageMetersPerUnit = Composed.MetersPerUnit;
		Out.bStageZUp = Composed.UpAxis == EUsdUpAxis::ZAxis;

		TArray<FName> SourceNames;
		TArray<int32> SourceParents;
		TArray<FTransform> SourceRefLocal;
		ReadRef(TargetMesh->GetRefSkeleton(), Out.TargetBoneNames, Out.TargetParents, Out.TargetRefLocal);
		ReadRef(SourceMesh.GetRefSkeleton(), SourceNames, SourceParents, SourceRefLocal);
		const int32 NumTarget = Out.TargetBoneNames.Num();

		// REST, not reference. The importer builds the reference pose from bindTransforms (ConvertSkeleton,
		// USDSkeletalDataConversion.cpp:1172-1208); the kit Manny's bind root is rotated 90 deg from its rest root
		// (lying down, compensated by geomBindTransform - measured on sq02 2026-09-25), so aligning to the reference
		// pose would place the proxy lying on its back. Rest is converted with the importer's ANIMATION-sample path
		// (ConvertMatrix on the composed stage, ConvertSkelAnim :2238), i.e. exactly how UE would pose these values.
		Out.TargetRestLocal = Out.TargetRefLocal;
		{
			FScopedUsdAllocs UsdAllocs;
			const pxr::UsdSkelSkeleton Skel(PxrStage->GetPrimAtPath(pxr::SdfPath(ToUtf8(SkeletonPath))));
			pxr::VtMatrix4dArray Rest;
			pxr::VtTokenArray Joints;
			const bool bHaveRest = Skel && Skel.GetRestTransformsAttr().Get(&Rest) && Skel.GetJointsAttr().Get(&Joints)
				&& static_cast<int32>(Rest.size()) == NumTarget && static_cast<int32>(Joints.size()) == NumTarget;
			if (!bHaveRest)
			{
				THEATRE_SAY(Warning, TEXT("  %s: restTransforms missing or not %d entries - using the generated reference (bind) pose as rest."), *SkeletonPath, NumTarget);
			}
			else
			{
				for (int32 I = 0; I < NumTarget; ++I)
				{
					if (LeafOf(FromUtf8(Joints[I].GetString())) != Out.TargetBoneNames[I].ToString())
					{
						THEATRE_SAY(Error, TEXT("Calibrate: Skeleton joint %d '%s' != generated bone %d '%s' - the generated mesh is not in Skeleton joint order."),
							I, *FromUtf8(Joints[I].GetString()), I, *Out.TargetBoneNames[I].ToString());
						return false;
					}
					Out.TargetRestLocal[I] = UsdToUnreal::ConvertMatrix(Composed, Rest[I]);
				}
				double MaxChildDiff = 0.0;
				for (int32 I = 1; I < NumTarget; ++I)
				{
					MaxChildDiff = FMath::Max(MaxChildDiff, (Out.TargetRestLocal[I].GetTranslation() - Out.TargetRefLocal[I].GetTranslation()).Size());
				}
				THEATRE_SAY(Log, TEXT("  REST vs REFERENCE(bind): root differs by %.3fdeg / %.4f units; children max translation diff %.5f units. Placement uses REST."),
					AngleDeg(Out.TargetRestLocal[0].GetRotation(), Out.TargetRefLocal[0].GetRotation()),
					(Out.TargetRestLocal[0].GetTranslation() - Out.TargetRefLocal[0].GetTranslation()).Size(), MaxChildDiff);
			}
		}

		TArray<FTransform> SourceRefCS, TargetRestCS;
		if (!LocalsToComponent(SourceRefLocal, SourceParents, SourceRefCS) || !LocalsToComponent(Out.TargetRestLocal, Out.TargetParents, TargetRestCS))
		{
			THEATRE_SAY(Error, TEXT("Calibrate: a reference skeleton is not parent-before-child."));
			return false;
		}

		// ---- Bone mapping, by name --------------------------------------------------------------------------
		Out.SourceIndex.Init(INDEX_NONE, NumTarget);
		Out.bMapped.Init(false, NumTarget);
		int32 HierarchyDiffers = 0;
		for (int32 I = 0; I < NumTarget; ++I)
		{
			Out.SourceIndex[I] = SourceMesh.GetRefSkeleton().FindBoneIndex(Out.TargetBoneNames[I]);
			const int32 P = Out.TargetParents[I];
			Out.bMapped[I] = Out.SourceIndex[I] != INDEX_NONE && (P == INDEX_NONE || Out.bMapped[P]);
			if (Out.SourceIndex[I] == INDEX_NONE)
			{
				Out.TargetOnly.Add(Out.TargetBoneNames[I]);
			}
			else if (P != INDEX_NONE && Out.bMapped[I])
			{
				const int32 SP = SourceParents[Out.SourceIndex[I]];
				if (SP == INDEX_NONE || SourceNames[SP] != Out.TargetBoneNames[P])
				{
					++HierarchyDiffers; // locals below are taken relative to the TARGET parent, so this stays correct
				}
			}
			Out.NumMapped += Out.bMapped[I] ? 1 : 0;
		}
		for (const FName& Name : SourceNames)
		{
			if (!Out.TargetBoneNames.Contains(Name))
			{
				Out.SourceOnly.Add(Name);
			}
		}
		auto JoinNames = [](const TArray<FName>& Names, int32 Max)
		{
			FString S;
			for (int32 I = 0; I < Names.Num() && I < Max; ++I)
			{
				S += (I ? TEXT(", ") : TEXT("")) + Names[I].ToString();
			}
			return Names.Num() > Max ? S + FString::Printf(TEXT(", ... (+%d)"), Names.Num() - Max) : S;
		};
		THEATRE_SAY(Log, TEXT("  BONE COVERAGE: target (USD %s) %d bones, source (proxy %s) %d bones; mapped %d; target-only %d [%s]; source-only %d [%s]; parent-name differences %d."),
			*TargetMesh->GetName(), NumTarget, *SourceMesh.GetName(), SourceNames.Num(), Out.NumMapped,
			Out.TargetOnly.Num(), *JoinNames(Out.TargetOnly, 12), Out.SourceOnly.Num(), *JoinNames(Out.SourceOnly, 12), HierarchyDiffers);
		if (NumTarget == 0 || !Out.bMapped[0])
		{
			THEATRE_SAY(Error, TEXT("Calibrate: the target root '%s' has no source bone of the same name - no root to drive."),
				NumTarget ? *Out.TargetBoneNames[0].ToString() : TEXT("<none>"));
			return false;
		}

		// ---- Convention, measured against the two REST poses ---------------------------------------------------
		// For every mapped non-root bone: undo the hypothesised convention on the TARGET's rest local and compare
		// with the SOURCE's rest local taken relative to the same (target-named) parent.
		// BOTH signals are required. Rotation alone is weak: conjugating a near-identity rest rotation (most spine
		// and finger locals) by a 90-degree basis change leaves it near identity, so the wrong hypothesis can score
		// well on rotation. Translation is the strong one: the wrong hypothesis is x100 and axis-swapped. The
		// RELATIVE translation error (per bone, |err| / max(|bone|, 1cm)) tolerates a UEFN-vs-Manny proportion
		// difference of tens of percent while rejecting x100 / swapped axes by orders of magnitude.
		FHypothesisScore Scores[2];
		const EBoneConvention Candidates[2] = { EBoneConvention::Identity, EBoneConvention::SkelSpaceZUpCm };
		for (int32 H = 0; H < 2; ++H)
		{
			FHypothesisScore& Score = Scores[H];
			Score.Convention = Candidates[H];
			TArray<double> Trans;
			TArray<double> RelTrans;
			for (int32 I = 1; I < NumTarget; ++I)
			{
				if (!Out.bMapped[I])
				{
					continue;
				}
				const FTransform SourceLocal = SourceRefCS[Out.SourceIndex[I]].GetRelativeTransform(SourceRefCS[Out.SourceIndex[Out.TargetParents[I]]]);
				const FTransform Back = InvertConvention(Candidates[H], Out.TargetRestLocal[I], Composed);
				const double Rot = AngleDeg(Back.GetRotation(), SourceLocal.GetRotation());
				const double Tr = (Back.GetTranslation() - SourceLocal.GetTranslation()).Size();
				++Score.Tested;
				Trans.Add(Tr);
				RelTrans.Add(Tr / FMath::Max(1.0, SourceLocal.GetTranslation().Size()));
				if (Rot <= 1.0)
				{
					++Score.RotWithin1Deg;
				}
				else if (Score.RotOutliers.Num() < 20)
				{
					Score.RotOutliers.Add(FString::Printf(TEXT("%s %.2fdeg"), *Out.TargetBoneNames[I].ToString(), Rot));
				}
				if (Rot > Score.MaxRotDeg)
				{
					Score.MaxRotDeg = Rot;
					Score.WorstRotBone = Out.TargetBoneNames[I];
				}
				if (Tr > Score.MaxTransCm)
				{
					Score.MaxTransCm = Tr;
					Score.WorstTransBone = Out.TargetBoneNames[I];
				}
			}
			Trans.Sort();
			RelTrans.Sort();
			Score.MedianTransCm = Trans.Num() ? Trans[Trans.Num() / 2] : 0.0;
			Score.MedianRelTrans = RelTrans.Num() ? RelTrans[RelTrans.Num() / 2] : 0.0;
			THEATRE_SAY(Log, TEXT("  CONVENTION HYPOTHESIS %s: %d/%d bones within 1deg (%.1f%%), max rot %.3fdeg (%s), max trans %.4fcm (%s), median trans %.4fcm (%.2f%% of bone length)."),
				LexToString(Candidates[H]), Score.RotWithin1Deg, Score.Tested, 100.0 * Score.Fraction(), Score.MaxRotDeg,
				*Score.WorstRotBone.ToString(), Score.MaxTransCm, *Score.WorstTransBone.ToString(), Score.MedianTransCm, 100.0 * Score.MedianRelTrans);
		}
		// 95% (not 100%) of rotations because a handful of bones (IK/virtual/helper) may legitimately rest differently
		// between a UEFN and a Manny mesh; they are listed, and Phi is a global convention so they still convert
		// correctly. 25% median relative translation: proportions may differ, units and axes may not.
		auto Passes = [](const FHypothesisScore& S) { return S.Tested > 0 && S.Fraction() >= 0.95 && S.MedianRelTrans <= 0.25; };
		const bool bPass0 = Passes(Scores[0]);
		const bool bPass1 = Passes(Scores[1]);
		if (!bPass0 && !bPass1)
		{
			THEATRE_SAY(Error, TEXT("DECISION REQUEST: neither bone-convention hypothesis fits the rest poses (Identity %.1f%% rot / %.1f%% median rel trans; "
				"SkelSpaceZUpCm %.1f%% / %.1f%%; pass = >=95%% within 1deg AND <=25%%). The target skeleton's UE bone frames relate to the proxy's in some "
				"third way; refusing to invent a transform."),
				100.0 * Scores[0].Fraction(), 100.0 * Scores[0].MedianRelTrans, 100.0 * Scores[1].Fraction(), 100.0 * Scores[1].MedianRelTrans);
			return false;
		}
		const int32 Chosen = bPass1 && (!bPass0 || Scores[1].MedianRelTrans < Scores[0].MedianRelTrans) ? 1 : 0;
		if (bPass0 && bPass1)
		{
			THEATRE_SAY(Warning, TEXT("  BOTH hypotheses pass (degenerate rest pose - every local near identity?) - chose the smaller median translation error. "
				"Treat the read-back's ROTATION numbers as the arbiter."));
		}
		Out.Convention = Candidates[Chosen];
		THEATRE_SAY(Log, TEXT("  CONVENTION SELECTED (measured): %s"), LexToString(Out.Convention));
		if (Scores[Chosen].RotOutliers.Num() > 0)
		{
			THEATRE_SAY(Warning, TEXT("  rest-rotation outliers under the selected convention: %s"), *FString::Join(Scores[Chosen].RotOutliers, TEXT("; ")));
		}
		if (Scores[Chosen].MaxTransCm > 1.0)
		{
			THEATRE_SAY(Warning, TEXT("  REST PROPORTIONS DIFFER (max %.3fcm at %s): bone POSITIONS will still follow the proxy exactly (every mapped joint is written), "
				"but the USD mesh is skinned to its own rest, so it can look stretched where the proportions differ."),
				Scores[Chosen].MaxTransCm, *Scores[Chosen].WorstTransBone.ToString());
		}

		// ---- T, numerically from Phi (never typed in) ------------------------------------------------------------
		// Phi conjugates translations by a linear map L (p -> L p); T is the FTransform whose point map is L, so
		// Phi(X) == T^-1 * X * T in UE order (apply T^-1, then X, then T == L . X . L^-1). Rows of an FMatrix are
		// the images of the basis vectors under UE's row-vector convention.
		if (Out.Convention == EBoneConvention::SkelSpaceZUpCm)
		{
			auto L = [&Composed](const FVector& V)
			{
				return ApplyConvention(EBoneConvention::SkelSpaceZUpCm, FTransform(FQuat::Identity, V, FVector::OneVector), Composed).GetTranslation();
			};
			const FMatrix M(L(FVector::XAxisVector), L(FVector::YAxisVector), L(FVector::ZAxisVector), FVector::ZeroVector);
			if (M.Determinant() <= 0.0)
			{
				THEATRE_SAY(Error, TEXT("Calibrate: the convention's basis map is a reflection (det %.3f) - an FTransform cannot represent it."), M.Determinant());
				return false;
			}
			Out.BasisT = FTransform(M);
		}
		{
			const FTransform Probe(FRotator(12.0, 34.0, 56.0), FVector(10.0, -20.0, 30.0), FVector::OneVector);
			const FTransform ViaPhi = ApplyConvention(Out.Convention, Probe, Composed);
			const FTransform ViaT = Out.BasisT.Inverse() * Probe * Out.BasisT;
			const double TrErr = (ViaPhi.GetTranslation() - ViaT.GetTranslation()).Size();
			const double RotErr = AngleDeg(ViaPhi.GetRotation(), ViaT.GetRotation());
			THEATRE_SAY(Log, TEXT("  basis T = %s ; self-check Phi(X) vs T^-1*X*T: %.6f units, %.6f deg"), *Describe(Out.BasisT), TrErr, RotErr);
			if (TrErr > 1e-3 || RotErr > 1e-3)
			{
				THEATRE_SAY(Error, TEXT("Calibrate: T does not reproduce Phi - the conjugation derivation is wrong. Refusing."));
				return false;
			}
		}

		// ---- W_c and the start placement --------------------------------------------------------------------------
		// Target world(b) = T^-1 * ProxyWorld(b) (WriteCache), so with both characters in REST, ProxyWorld(root) =
		// T * TargetRestCS(root) * W_c, and ProxyWorld(root) = SourceRefCS(root) * W_start, hence
		//     W_start = SourceRefCS(root)^-1 * T * TargetRestCS(root) * W_c
		// = "the slot's placement and facing", measured rather than read off the stage facts.
		Out.TargetToWorld = Target.GetComponentTransform();
		Out.StartMeshToWorld = SourceRefCS[Out.SourceIndex[0]].Inverse() * Out.BasisT * TargetRestCS[0] * Out.TargetToWorld;
		const FRotator StartRot = Out.StartMeshToWorld.Rotator();
		const FVector StartScale = Out.StartMeshToWorld.GetScale3D();
		THEATRE_SAY(Log, TEXT("  W_c (target component world) = %s"), *Describe(Out.TargetToWorld));
		THEATRE_SAY(Log, TEXT("  start mesh placement (proxy rest on USD rest) = %s"), *Describe(Out.StartMeshToWorld));
		if (FMath::Abs(StartRot.Pitch) > 1.0 || FMath::Abs(StartRot.Roll) > 1.0 || !StartScale.Equals(FVector::OneVector, 1e-3))
		{
			THEATRE_SAY(Error, TEXT("Calibrate: the start placement is not an upright unit-scale transform (pitch %.3f roll %.3f scale %s) - "
				"a proxy cannot stand there. The selected convention or W_c is wrong for this character. Refusing."),
				StartRot.Pitch, StartRot.Roll, *StartScale.ToString());
			return false;
		}
		return true;
	}

	bool WriteCache(const USkeletalMeshComponent& Target, const UE::FUsdStage& Stage, const FBindingInfo& Binding,
		const FCalibration& Cal, const FWriteParams& Params, TArray<FString>& OutLog)
	{
		// Read-only sequence (newer format or show sync, slice D1): this cache is a NEW layer, created after the open hook
		// locked the sequence's layers, so only this check keeps it out of a tree this session may not write.
		if (TheatreSceneFormat::IsPathInReadOnlySequence(Params.CacheFilePath))
		{
			THEATRE_SAY(Error, TEXT("WriteCache: %s is inside a sequence open READ-ONLY this session. Nothing written."), *Params.CacheFilePath);
			return false;
		}
		const int32 NumFrames = Params.Frames.Num();
		const int32 NumBones = Cal.TargetBoneNames.Num();
		const USkeletalMesh* TargetMesh = Target.GetSkeletalMeshAsset();
		const USkeletalMesh* SourceMesh = Cal.SourceMesh.Get();

		if (NumFrames < 2 || !TargetMesh || TargetMesh != Cal.TargetMesh.Get() || !SourceMesh || !TargetMesh->GetSkeleton())
		{
			THEATRE_SAY(Error, TEXT("WriteCache: need >= 2 frames and the calibrated target/source meshes (frames %d, target %s, source %s)."),
				NumFrames, *GetNameSafe(TargetMesh), *GetNameSafe(SourceMesh));
			return false;
		}
		const double TcpsRounded = FMath::RoundToDouble(Params.TimeCodesPerSecond);
		if (Params.TimeCodesPerSecond <= 0.0 || !FMath::IsNearlyEqual(Params.TimeCodesPerSecond, TcpsRounded, 1e-9))
		{
			THEATRE_SAY(Error, TEXT("WriteCache: timeCodesPerSecond %.6f is not a positive integer - the per-frame bake cannot land on stage frames."), Params.TimeCodesPerSecond);
			return false;
		}
		if (NumBones != Binding.Joints.Num())
		{
			THEATRE_SAY(Error, TEXT("WriteCache: target mesh has %d bones, bound Skeleton %d joints."), NumBones, Binding.Joints.Num());
			return false;
		}
		if (IFileManager::Get().FileExists(*Params.CacheFilePath))
		{
			THEATRE_SAY(Error, TEXT("WriteCache: %s already exists - refusing to overwrite."), *Params.CacheFilePath);
			return false;
		}
		const int32 NumSourceBones = SourceMesh->GetRefSkeleton().GetNum();
		for (const FSourceFrame& F : Params.Frames)
		{
			if (F.ComponentSpace.Num() != NumSourceBones)
			{
				THEATRE_SAY(Error, TEXT("WriteCache: a frame has %d component-space bones, the calibrated source mesh %d (LOD / mesh swap mid-run?)."),
					F.ComponentSpace.Num(), NumSourceBones);
				return false;
			}
		}

		pxr::UsdStageRefPtr PxrStage;
		{
			FScopedUsdAllocs UsdAllocs;
			PxrStage = pxr::UsdStageRefPtr{Stage};
		}
		const FUsdStageInfo Composed(PxrStage);

		// ================================================================================================
		// 1. TARGET-LOCAL TRACKS  (the OW4 root-frame conversion)
		//
		// Design (matrix notation, column vectors, rightmost first):  B_root = W_c^-1 . W_p . B_p,root.
		// UE FTransform applies the LEFT operand first, so the same thing in UE is:
		//     B_root = B_p,root * W_p * W_c^-1
		// i.e. proxy root in proxy-component space -> world (W_p) -> target-component space (W_c^-1).
		// That is exact only if target bone frames == source bone frames (EBoneConvention::Identity). In general
		// (Calibrate measured a basis map T, Phi(X) = T^-1 * X * T):
		//     root:     G_root(t)  = T^-1 * B_p,root(t) * W_p(t) * W_c^-1
		//     children: G_local(t) = Phi( B_p,cs(b,t) relative-to B_p,cs(parent,t) )
		// Proof it lands the proxy's bones: G_cs(b) = T^-1 * B_p,cs(b) * W_p * W_c^-1 by induction (Phi is a
		// homomorphism and T * T^-1 cancels between links), so target world = G_cs(b) * W_c = T^-1 * B_p,world(b),
		// whose ORIGIN is exactly the proxy bone's world position. With T = I this is the design formula verbatim.
		// Children are re-derived from component space (what rendered), relative to the TARGET parent, not read
		// from BoneSpace: that survives a hierarchy difference and any post-evaluation modification.
		// ================================================================================================
		const FTransform TInv = Cal.BasisT.Inverse();
		const FTransform WcInv = Cal.TargetToWorld.Inverse();
		TArray<TArray<FTransform>> Local;
		Local.SetNum(NumFrames);
		double MaxBoneSpaceDiscrepancy = 0.0;
		if (Params.TargetWorld)
		{
			// B5: a converted character's own retarget (TheatreRouteRig). Same identity as below with the target's world pose given:
			// G_local(b) = World(b) relative-to World(parent), G_root = World(root) * W_c^-1.
			const TArray<TArray<FTransform>>& World = *Params.TargetWorld;
			if (World.Num() != NumFrames)
			{
				THEATRE_SAY(Error, TEXT("WriteCache: the retargeted pose has %d frames, the recording %d."), World.Num(), NumFrames);
				return false;
			}
			for (int32 N = 0; N < NumFrames; ++N)
			{
				if (World[N].Num() != NumBones)
				{
					THEATRE_SAY(Error, TEXT("WriteCache: retargeted frame %d has %d bones, the target mesh %d."), N, World[N].Num(), NumBones);
					return false;
				}
				TArray<FTransform>& Row = Local[N];
				Row.SetNum(NumBones);
				for (int32 I = 0; I < NumBones; ++I)
				{
					const int32 P = Cal.TargetParents[I];
					Row[I] = P == INDEX_NONE ? World[N][I] * WcInv : World[N][I].GetRelativeTransform(World[N][P]);
				}
			}
			THEATRE_SAY(Log, TEXT("  RIG RETARGET: locals from the character's own retarget (%d frames x %d bones), not the proxy's."), NumFrames, NumBones);
		}
		for (int32 N = 0; N < NumFrames && !Params.TargetWorld; ++N)
		{
			const FSourceFrame& F = Params.Frames[N];
			TArray<FTransform>& Row = Local[N];
			Row.SetNum(NumBones);
			for (int32 I = 0; I < NumBones; ++I)
			{
				if (I == 0)
				{
					Row[0] = TInv * F.ComponentSpace[Cal.SourceIndex[0]] * F.MeshToWorld * WcInv;
				}
				else if (Cal.bMapped[I])
				{
					const FTransform& Cs = F.ComponentSpace[Cal.SourceIndex[I]];
					const FTransform& ParentCs = F.ComponentSpace[Cal.SourceIndex[Cal.TargetParents[I]]];
					Row[I] = ApplyConvention(Cal.Convention, Cs.GetRelativeTransform(ParentCs), Composed);

					// Diagnostic: does the component's BoneSpace agree with what rendered? (non-zero = post-eval edits)
					const int32 S = Cal.SourceIndex[I];
					const int32 SP = SourceMesh->GetRefSkeleton().GetParentIndex(S);
					if (F.BoneSpace.IsValidIndex(S) && SP != INDEX_NONE)
					{
						MaxBoneSpaceDiscrepancy = FMath::Max(MaxBoneSpaceDiscrepancy,
							(F.BoneSpace[S].GetTranslation() - Cs.GetRelativeTransform(F.ComponentSpace[SP]).GetTranslation()).Size());
					}
				}
				else
				{
					Row[I] = Cal.TargetRestLocal[I]; // unmapped: the USD rest local (no proxy data exists for it)
				}
			}
		}
		THEATRE_SAY(Log, TEXT("  source BoneSpace vs component-space-derived locals: max %.4fcm (non-zero = post-evaluation pose edits; CS is what was written)."),
			MaxBoneSpaceDiscrepancy);

		// ================================================================================================
		// 2. TRANSIENT UAnimSequence ON THE TARGET SKELETON
		// Target (the stage actor's generated USkeleton/USkeletalMesh for this USD Skeleton prim), not the proxy's:
		// ConvertAnimSequence evaluates the sequence on the skeleton's preview mesh and emits joints in THAT mesh's
		// ref-skeleton order and paths (USDSkeletalDataConversion.cpp:3816-3828, 3884-3887), and that mesh was built
		// from this very USD Skeleton by the importer - so its bone set/order/paths are the USD joints', and
		// unmapped bones fall back to the USD rest rather than the proxy's. Mirrors the importer's own controller
		// sequence (ConvertSkelAnim, :2270-2482).
		// ================================================================================================
		USkeleton* TargetSkeleton = const_cast<USkeletalMesh*>(TargetMesh)->GetSkeleton(); // non-const: the sequence binds to it
		UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
		FGCObjectScopeGuard SequenceGuard(Sequence);
		Sequence->SetSkeleton(TargetSkeleton);
		Sequence->SetPreviewMesh(const_cast<USkeletalMesh*>(TargetMesh), /*bMarkAsDirty=*/false);
		{
			IAnimationDataController& Controller = Sequence->GetController();
			const bool bShouldTransact = false;
			Controller.OpenBracket(FText::FromString(TEXT("Theatre GenAnim cache bake")), bShouldTransact);
			Controller.InitializeModel();
			Controller.ResetModel(bShouldTransact);
			for (int32 I = 0; I < NumBones; ++I)
			{
				TArray<FVector3f> Pos;
				TArray<FQuat4f> Rot;
				TArray<FVector3f> Scl;
				Pos.Reserve(NumFrames);
				Rot.Reserve(NumFrames);
				Scl.Reserve(NumFrames);
				for (int32 N = 0; N < NumFrames; ++N)
				{
					Pos.Add(FVector3f(Local[N][I].GetTranslation()));
					Rot.Add(FQuat4f(Local[N][I].GetRotation().GetNormalized()));
					Scl.Add(FVector3f(Local[N][I].GetScale3D()));
				}
				if (!Controller.AddBoneCurve(Cal.TargetBoneNames[I], bShouldTransact)
					|| !Controller.SetBoneTrackKeys(Cal.TargetBoneNames[I], Pos, Rot, Scl, bShouldTransact))
				{
					Controller.CloseBracket(bShouldTransact);
					THEATRE_SAY(Error, TEXT("WriteCache: could not add track for bone %s on skeleton %s."),
						*Cal.TargetBoneNames[I].ToString(), *TargetSkeleton->GetName());
					return false;
				}
			}
			Sequence->ImportFileFramerate = static_cast<float>(TcpsRounded);
			Sequence->ImportResampleFramerate = static_cast<int32>(TcpsRounded);
			const FFrameRate FrameRate(static_cast<int32>(TcpsRounded), 1);
			Controller.SetFrameRate(FrameRate, bShouldTransact);
			Controller.SetNumberOfFrames(FFrameNumber(NumFrames - 1), bShouldTransact); // N keys span N-1 frame intervals
			Controller.NotifyPopulated();
			Controller.CloseBracket(bShouldTransact);
		}

		// ================================================================================================
		// 3. EXPORT WITH UE's EXPORTER, RAW DATA FORCED
		// ConvertAnimSequence samples through a UDebugSkelMeshComponent, which reads COMPRESSED data once it exists
		// (AnimSequence.cpp:3692-3703). Compression is lossy, and a root travelling tens of metres is where it would
		// bite; a.ForceEvalRawData (AnimSequence.cpp:1488, editor-only) makes the sample exact. Set at console
		// priority so a lead-typed value cannot silently win, verified, restored.
		// ================================================================================================
		IConsoleVariable* ForceRaw = IConsoleManager::Get().FindConsoleVariable(TEXT("a.ForceEvalRawData"));
		const int32 PrevForceRaw = ForceRaw ? ForceRaw->GetInt() : 0;
		if (!ForceRaw)
		{
			THEATRE_SAY(Error, TEXT("WriteCache: a.ForceEvalRawData not found - cannot guarantee the export samples raw data. Refusing."));
			return false;
		}
		// Restore the value AND the set-by level it had: restoring at console priority alone would leave the CVar
		// permanently raised to SetByConsole, so a later ini/scalability/project setting could never change it.
		const uint32 PrevForceRawSetBy = static_cast<uint32>(ForceRaw->GetFlags()) & static_cast<uint32>(ECVF_SetByMask);
		auto RestoreForceRaw = [ForceRaw, PrevForceRaw, PrevForceRawSetBy]()
		{
			ForceRaw->Set(PrevForceRaw, ECVF_SetByConsole);
			const uint32 Others = static_cast<uint32>(ForceRaw->GetFlags()) & ~static_cast<uint32>(ECVF_SetByMask);
			ForceRaw->SetFlags(static_cast<EConsoleVariableFlags>(Others | PrevForceRawSetBy));
		};
		ForceRaw->Set(1, ECVF_SetByConsole);
		if (ForceRaw->GetInt() != 1)
		{
			RestoreForceRaw();
			THEATRE_SAY(Error, TEXT("WriteCache: could not force a.ForceEvalRawData=1. Refusing."));
			return false;
		}

		FScopedUsdAllocs UsdAllocs;

		// Scratch stage: the exporter takes the up axis (ConvertAxes branch) from the prim's OWN stage
		// (:3845 FUsdStageInfo(SkelAnimPrim.GetStage()), :3933), so it must carry the composed stage's up axis.
		// It ignores metersPerUnit entirely (below). It bakes at the stage's tcps (:3830-3833).
		pxr::UsdStageRefPtr Scratch = pxr::UsdStage::CreateInMemory();
		pxr::UsdGeomSetStageUpAxis(Scratch, pxr::UsdGeomGetStageUpAxis(PxrStage));
		pxr::UsdGeomSetStageMetersPerUnit(Scratch, pxr::UsdGeomGetStageMetersPerUnit(PxrStage));
		Scratch->SetTimeCodesPerSecond(TcpsRounded);
		pxr::UsdPrim ScratchPrim = Scratch->DefinePrim(pxr::SdfPath("/Animation"), pxr::TfToken("SkelAnimation"));
		bool bConverted = false;
		{
			FScopedUnrealAllocs UnrealAllocs; // UE object work inside the exporter runs on the UE allocator
			bConverted = UnrealToUsd::ConvertAnimSequence(Sequence, ScratchPrim);
		}
		RestoreForceRaw();
		if (!bConverted)
		{
			THEATRE_SAY(Error, TEXT("WriteCache: UnrealToUsd::ConvertAnimSequence failed."));
			return false;
		}

		const pxr::UsdSkelAnimation ScratchAnim(ScratchPrim);
		pxr::VtTokenArray Emitted;
		ScratchAnim.GetJointsAttr().Get(&Emitted);
		if (static_cast<int32>(Emitted.size()) != NumBones)
		{
			THEATRE_SAY(Error, TEXT("WriteCache: exporter emitted %d joints, target mesh has %d (preview mesh not the target?)."),
				static_cast<int32>(Emitted.size()), NumBones);
			return false;
		}
		for (int32 I = 0; I < NumBones; ++I)
		{
			if (LeafOf(FromUtf8(Emitted[I].GetString())) != Cal.TargetBoneNames[I].ToString())
			{
				THEATRE_SAY(Error, TEXT("WriteCache: exporter joint %d is '%s', target bone %d is '%s' - emission order is not the target ref order."),
					I, *FromUtf8(Emitted[I].GetString()), I, *Cal.TargetBoneNames[I].ToString());
				return false;
			}
		}

		// TIME ORIGIN. The exporter authors sample k at timeCode k = anim time k/tcps, k = 0..ceil(len*tcps)
		// (:3833 NumTimeCodes, :3905-3908, :3941-3943): origin 0, not the stage start. Measured here, then shifted.
		std::vector<double> Times;
		ScratchAnim.GetTranslationsAttr().GetTimeSamples(&Times);
		if (static_cast<int32>(Times.size()) < NumFrames)
		{
			THEATRE_SAY(Error, TEXT("WriteCache: exporter wrote %d samples for %d frames."), static_cast<int32>(Times.size()), NumFrames);
			return false;
		}
		for (int32 N = 0; N < NumFrames; ++N)
		{
			if (!FMath::IsNearlyEqual(Times[N], static_cast<double>(N), 1e-9))
			{
				THEATRE_SAY(Error, TEXT("WriteCache: exporter sample %d is at timeCode %.6f, not %d - time origin is not what the source says. Refusing."),
					N, Times[N], N);
				return false;
			}
		}
		THEATRE_SAY(Log, TEXT("  TIME ORIGIN (measured): exporter wrote %d samples at timeCodes %.1f..%.1f (%d beyond the last recorded frame, ignored); "
			"re-authoring sample n at stage timeCode %.1f + n (%.1f..%.1f)."),
			static_cast<int32>(Times.size()), Times.front(), Times.back(), static_cast<int32>(Times.size()) - NumFrames,
			Params.StartTimeCode, Params.StartTimeCode, Params.StartTimeCode + NumFrames - 1);

		// UNIT ASYMMETRY. The importer scales joint translations by mpu/0.01 (ConvertMatrix, USDTypesConversion.cpp:
		// 324-328); ConvertAnimSequence does NOT scale them back - it applies ConvertAxes + ConvertVectorFloat only
		// (USDSkeletalDataConversion.cpp:3933-3935, no StageInfo on the translation). Epic's exporter never notices
		// because it writes 0.01-mpu stages. On this stage (mpu 1.0) the raw export is x100 in every joint
		// translation. The fix is the factor UE's own ConvertTransformToUsdSpace applies (:101-105), under the same
		// condition - and the importer round-trip below is the arbiter that it (and nothing else) is needed.
		const double UnitFix = FMath::IsNearlyEqual(Composed.MetersPerUnit, 0.01) ? 1.0 : 0.01 / Composed.MetersPerUnit;

		// ORDER. Every array goes out in the bound Skeleton's `joints` order, matched by joint NAME (leaf), with the
		// full paths required to agree too (a same-named joint under a different parent is a different joint).
		TMap<FString, int32> EmittedByLeaf;
		for (int32 I = 0; I < NumBones; ++I)
		{
			const FString Leaf = LeafOf(FromUtf8(Emitted[I].GetString()));
			if (EmittedByLeaf.Contains(Leaf))
			{
				THEATRE_SAY(Error, TEXT("WriteCache: joint name '%s' is not unique - cannot reorder by name."), *Leaf);
				return false;
			}
			EmittedByLeaf.Add(Leaf, I);
		}
		TArray<int32> Perm; // Perm[j] = emitted index for skeleton joint j
		Perm.SetNum(NumBones);
		int32 Reordered = 0;
		for (int32 J = 0; J < NumBones; ++J)
		{
			const int32* Found = EmittedByLeaf.Find(LeafOf(Binding.Joints[J]));
			if (!Found)
			{
				THEATRE_SAY(Error, TEXT("JOINT SET MISMATCH: Skeleton joint '%s' has no exported counterpart. Refusing."), *Binding.Joints[J]);
				return false;
			}
			if (FromUtf8(Emitted[*Found].GetString()) != Binding.Joints[J])
			{
				THEATRE_SAY(Error, TEXT("JOINT PATH MISMATCH: Skeleton '%s' vs exported '%s'. Refusing."), *Binding.Joints[J], *FromUtf8(Emitted[*Found].GetString()));
				return false;
			}
			Perm[J] = *Found;
			Reordered += (*Found != J) ? 1 : 0;
		}
		THEATRE_SAY(Log, TEXT("  JOINT ORDER: %d joints matched by name and path; %d needed re-ordering from exporter order to Skeleton.joints order."), NumBones, Reordered);

		// Pull, unit-fix, re-order.
		TArray<pxr::VtVec3fArray> OutTranslations;
		TArray<pxr::VtQuatfArray> OutRotations;
		TArray<pxr::VtVec3hArray> OutScales;
		OutTranslations.SetNum(NumFrames);
		OutRotations.SetNum(NumFrames);
		OutScales.SetNum(NumFrames);
		pxr::VtVec3hArray StaticScales;
		double RawRatioMedian = 0.0;
		double MaxScaleDrift = 0.0;
		FString WorstScaleJoint;
		for (int32 N = 0; N < NumFrames; ++N)
		{
			pxr::VtVec3fArray T;
			pxr::VtQuatfArray R;
			pxr::VtVec3hArray S;
			const pxr::UsdTimeCode Tc(static_cast<double>(N));
			if (!ScratchAnim.GetTranslationsAttr().Get(&T, Tc) || !ScratchAnim.GetRotationsAttr().Get(&R, Tc) || !ScratchAnim.GetScalesAttr().Get(&S, Tc)
				|| static_cast<int32>(T.size()) != NumBones || static_cast<int32>(R.size()) != NumBones || static_cast<int32>(S.size()) != NumBones)
			{
				THEATRE_SAY(Error, TEXT("WriteCache: exporter frame %d is incomplete."), N);
				return false;
			}
			if (N == 0)
			{
				// Evidence for the asymmetry: importer applied to the RAW export vs what went in. Expect ~ 1/UnitFix.
				TArray<double> Ratios;
				for (int32 I = 0; I < NumBones; ++I)
				{
					pxr::GfMatrix4d M;
					pxr::UsdSkelMakeTransform(T[I], R[I], S[I], &M);
					const double In = Local[0][I].GetTranslation().Size();
					if (In > 1.0)
					{
						Ratios.Add(UsdToUnreal::ConvertMatrix(Composed, M).GetTranslation().Size() / In);
					}
				}
				Ratios.Sort();
				RawRatioMedian = Ratios.Num() ? Ratios[Ratios.Num() / 2] : 0.0;
				StaticScales.resize(NumBones);
			}
			OutTranslations[N].resize(NumBones);
			OutRotations[N].resize(NumBones);
			OutScales[N].resize(NumBones);
			for (int32 J = 0; J < NumBones; ++J)
			{
				const int32 I = Perm[J];
				OutTranslations[N][J] = pxr::GfVec3f(T[I] * static_cast<float>(UnitFix));
				OutRotations[N][J] = R[I];
				OutScales[N][J] = S[I];
				if (N == 0)
				{
					StaticScales[J] = S[I];
				}
				else
				{
					const pxr::GfVec3h D = S[I] - StaticScales[J];
					const double Drift = FMath::Max3(FMath::Abs(float(D[0])), FMath::Abs(float(D[1])), FMath::Abs(float(D[2])));
					if (Drift > MaxScaleDrift)
					{
						MaxScaleDrift = Drift;
						WorstScaleJoint = Binding.Joints[J];
					}
				}
			}
		}
		THEATRE_SAY(Log, TEXT("  UNIT ASYMMETRY (measured): importer(raw exporter output) / input translation, median over bones = %.4f; "
			"stage metersPerUnit %.4f -> translation fix x%.6f."), RawRatioMedian, Composed.MetersPerUnit, UnitFix);
		// Scales: the GASP Manny's corrective joints (e.g. thigh_fwd_l) animate their scale, so `scales` is written
		// time-sampled whenever any joint drifts; a static value would silently freeze those correctives.
		const bool bAnimatedScales = MaxScaleDrift > 1e-3;
		THEATRE_SAY(Log, TEXT("  SCALES: max drift %.5f%s -> written %s."), MaxScaleDrift,
			bAnimatedScales ? *FString::Printf(TEXT(" at %s"), *WorstScaleJoint) : TEXT(""), bAnimatedScales ? TEXT("TIME-SAMPLED") : TEXT("static"));

		// ROUND TRIP THROUGH THE IMPORTER. Exactly what FUsdSkelSkeletonTranslator will do with these values:
		// UsdSkelMakeTransform (what ComputeJointLocalTransforms builds) -> UsdToUnreal::ConvertMatrix(composed stage)
		// (ConvertSkelAnim :2238). Must reproduce the target-local input. This is the pre-write arbiter for axis, unit
		// and quaternion handling; the stage-actor read-back afterwards is the arbiter for composition and time.
		double MaxRtTrans = 0.0, MaxRtRot = 0.0;
		int32 WorstRtFrame = -1;
		FString WorstRtJoint;
		TArray<double> JointMaxRot;
		TArray<int32> JointMaxRotFrame;
		JointMaxRot.Init(0.0, NumBones);
		JointMaxRotFrame.Init(-1, NumBones);
		for (int32 N = 0; N < NumFrames; ++N)
		{
			for (int32 J = 0; J < NumBones; ++J)
			{
				pxr::GfMatrix4d M;
				pxr::UsdSkelMakeTransform(OutTranslations[N][J], OutRotations[N][J], OutScales[N][J], &M);
				const FTransform Back = UsdToUnreal::ConvertMatrix(Composed, M);
				const FTransform& In = Local[N][Perm[J]];
				const double Tr = (Back.GetTranslation() - In.GetTranslation()).Size();
				const double Rot = AngleDeg(Back.GetRotation(), In.GetRotation());
				if (Tr > MaxRtTrans)
				{
					MaxRtTrans = Tr;
					WorstRtFrame = N;
					WorstRtJoint = Binding.Joints[J];
				}
				MaxRtRot = FMath::Max(MaxRtRot, Rot);
				if (Rot > JointMaxRot[J])
				{
					JointMaxRot[J] = Rot;
					JointMaxRotFrame[J] = N;
				}
			}
		}

		// Which joints carry a non-unit scale themselves, or sit under one that does. The round-trip gate exists
		// to catch an axis / unit / quaternion-convention error, which would hit EVERY joint by degrees; a
		// sub-0.1deg residue confined to scaled chains (the GASP correctives) is a different thing, and the
		// stage-actor Verify (gate 1deg) is its arbiter. Classified here so the log says which one we have.
		TArray<double> JointScaleDev;
		JointScaleDev.Init(0.0, NumBones);
		for (int32 N = 0; N < NumFrames; ++N)
		{
			for (int32 J = 0; J < NumBones; ++J)
			{
				const pxr::GfVec3h& Sc = OutScales[N][J];
				JointScaleDev[J] = FMath::Max(JointScaleDev[J], double(FMath::Max3(FMath::Abs(float(Sc[0]) - 1.0f),
					FMath::Abs(float(Sc[1]) - 1.0f), FMath::Abs(float(Sc[2]) - 1.0f))));
			}
		}
		TArray<bool> InScaledChain;
		InScaledChain.Init(false, NumBones);
		for (int32 J = 0; J < NumBones; ++J)
		{
			for (int32 A = 0; A < NumBones && !InScaledChain[J]; ++A)
			{
				const bool bSelfOrAncestor = (A == J) || Binding.Joints[J].StartsWith(Binding.Joints[A] + TEXT("/"));
				InScaledChain[J] = bSelfOrAncestor && JointScaleDev[A] > 1e-3;
			}
		}
		TArray<int32> RotOffenders;
		int32 UnscaledOffenders = 0;
		for (int32 J = 0; J < NumBones; ++J)
		{
			if (JointMaxRot[J] > 0.01)
			{
				RotOffenders.Add(J);
				UnscaledOffenders += InScaledChain[J] ? 0 : 1;
			}
		}
		RotOffenders.Sort([&JointMaxRot](int32 L, int32 R) { return JointMaxRot[L] > JointMaxRot[R]; });
		THEATRE_SAY(Log, TEXT("  ROUND TRIP ROTATION: %d joint(s) over 0.01deg, %d of them OUTSIDE any scaled chain."), RotOffenders.Num(), UnscaledOffenders);
		TMap<FString, int32> JointIndexByPath;
		for (int32 J = 0; J < NumBones; ++J)
		{
			JointIndexByPath.Add(Binding.Joints[J], J);
		}
		for (int32 K = 0; K < FMath::Min(8, RotOffenders.Num()); ++K)
		{
			const int32 J = RotOffenders[K];
			const int32 N = JointMaxRotFrame[J];
			THEATRE_SAY(Log, TEXT("    %.5f deg at frame %d  %s  (own scale dev %.4f, in scaled chain %d)"),
				JointMaxRot[J], N, *Binding.Joints[J], JointScaleDev[J], InScaledChain[J] ? 1 : 0);
			// Detail for the first few: what went in vs what the importer rebuilds, at FULL precision - the written
			// `scales` are half (step ~0.001 near 1.0), so "scale dev 0.0000" alone cannot rule out a ~1e-3 scale.
			if (K < 3 && N >= 0)
			{
				pxr::GfMatrix4d M;
				pxr::UsdSkelMakeTransform(OutTranslations[N][J], OutRotations[N][J], OutScales[N][J], &M);
				const FTransform Back = UsdToUnreal::ConvertMatrix(Composed, M);
				const FTransform& In = Local[N][Perm[J]];
				FString ParentPath, Leaf;
				const bool bHasParent = Binding.Joints[J].Split(TEXT("/"), &ParentPath, &Leaf, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				const int32* Parent = bHasParent ? JointIndexByPath.Find(ParentPath) : nullptr;
				const pxr::GfVec3h& Sh = OutScales[N][J];
				THEATRE_SAY(Log, TEXT("      in  q=(%.7f %.7f %.7f %.7f) |q|=%.8f scale=(%.6f %.6f %.6f)  parent in scale=%s"),
					In.GetRotation().X, In.GetRotation().Y, In.GetRotation().Z, In.GetRotation().W, In.GetRotation().Size(),
					In.GetScale3D().X, In.GetScale3D().Y, In.GetScale3D().Z,
					Parent ? *Local[N][Perm[*Parent]].GetScale3D().ToString() : TEXT("<none>"));
				THEATRE_SAY(Log, TEXT("      back q=(%.7f %.7f %.7f %.7f) scale=(%.6f %.6f %.6f)  written half scale=(%.6f %.6f %.6f)"),
					Back.GetRotation().X, Back.GetRotation().Y, Back.GetRotation().Z, Back.GetRotation().W,
					Back.GetScale3D().X, Back.GetScale3D().Y, Back.GetScale3D().Z, float(Sh[0]), float(Sh[1]), float(Sh[2]));
			}
		}
		// Target-local units -> world cm: W_c's scale (the target chain itself carries unit scale).
		const double WorldPerLocal = Cal.TargetToWorld.GetMaximumAxisScale();
		THEATRE_SAY(Log, TEXT("  IMPORTER ROUND TRIP: max translation error %.6f target units (= %.6f world cm) at frame %d joint %s; max rotation error %.6f deg."),
			MaxRtTrans, MaxRtTrans * WorldPerLocal, WorstRtFrame, *WorstRtJoint, MaxRtRot);
		// Gate. A convention error (axis / unit / quaternion) moves EVERY joint by degrees, so it is caught by
		// translation, by any joint over 1deg, or by more than a handful of joints over 0.01deg. A sub-degree residue
		// on a few joints (2026-09-25: only ball_l/ball_r, 0.08deg, only while planted) is not that; it is written with
		// a warning and the stage-actor Verify (1deg) decides. Scaled-chain membership is reported, not used to gate.
		constexpr int32 MaxRotOffenders = 8;
		if (MaxRtTrans * WorldPerLocal > 0.002 || MaxRtRot > 1.0 || RotOffenders.Num() > MaxRotOffenders)
		{
			THEATRE_SAY(Error, TEXT("WriteCache: the importer does not reproduce the input (limits 0.002cm; no joint over 1deg; at most %d joints over 0.01deg) - the exporter or the unit fix is wrong for this stage. Nothing written."),
				MaxRotOffenders);
			return false;
		}
		if (MaxRtRot > 0.01)
		{
			THEATRE_SAY(Warning, TEXT("  round-trip rotation residue: %d joint(s) over 0.01deg (max %.5f deg, %d outside scaled chains) - written; the stage-actor Verify (1deg) decides."),
				RotOffenders.Num(), MaxRtRot, UnscaledOffenders);
		}

		// Master's scales, if authored locally, are what the stage will actually use.
		if (Binding.bMasterAuthorsScales)
		{
			pxr::VtVec3hArray MasterScales;
			const pxr::UsdSkelAnimation Composite(PxrStage->GetPrimAtPath(pxr::SdfPath(ToUtf8(Binding.AnimationPath))));
			if (Composite.GetScalesAttr().Get(&MasterScales) && static_cast<int32>(MasterScales.size()) == NumBones)
			{
				double MaxDiff = 0.0;
				for (int32 J = 0; J < NumBones; ++J)
				{
					const pxr::GfVec3h D = MasterScales[J] - StaticScales[J];
					MaxDiff = FMath::Max3(MaxDiff, double(FMath::Abs(float(D[0]))), double(FMath::Max(FMath::Abs(float(D[1])), FMath::Abs(float(D[2])))));
				}
				Say(OutLog, MaxDiff > 1e-3 ? ELogVerbosity::Warning : ELogVerbosity::Log,
					FString::Printf(TEXT("  master-authored scales vs baked scales (frame 0): max diff %.5f%s"),
						MaxDiff, MaxDiff > 1e-3 ? TEXT("  <-- master WINS on the composed stage; the read-back will show it") : TEXT("")));
				if (bAnimatedScales)
				{
					// A local (master) opinion beats the payload for EVERY time, so animated scales would be frozen.
					THEATRE_SAY(Error, TEXT("WriteCache: scales are animated but master authors a static `scales` on %s, which outranks the cache - the correctives would freeze. Remove master's scales first. Nothing written."),
						*Binding.AnimationPath);
					return false;
				}
			}
			else
			{
				THEATRE_SAY(Warning, TEXT("  master authors scales but they could not be read as %d entries."), NumBones);
			}
		}

		// ================================================================================================
		// 4. WRITE THE CACHE LAYER
		// ================================================================================================
		pxr::UsdStageRefPtr Cache = pxr::UsdStage::CreateNew(ToUtf8(Params.CacheFilePath));
		if (!Cache)
		{
			THEATRE_SAY(Error, TEXT("WriteCache: UsdStage::CreateNew(%s) failed (layer already registered in this process?)."), *Params.CacheFilePath);
			return false;
		}
		// Metadata copied from the composed stage. USD does not rescale across payload arcs: these must MATCH the
		// consuming stage, and the values above were produced for exactly that stage's up axis and units.
		pxr::UsdGeomSetStageUpAxis(Cache, pxr::UsdGeomGetStageUpAxis(PxrStage));
		pxr::UsdGeomSetStageMetersPerUnit(Cache, pxr::UsdGeomGetStageMetersPerUnit(PxrStage));
		Cache->SetTimeCodesPerSecond(TcpsRounded);
		Cache->SetFramesPerSecond(Params.FramesPerSecond > 0.0 ? Params.FramesPerSecond : TcpsRounded);
		Cache->SetStartTimeCode(Params.StartTimeCode);
		Cache->SetEndTimeCode(Params.StartTimeCode + NumFrames - 1);

		pxr::UsdSkelAnimation CacheAnim = pxr::UsdSkelAnimation::Define(Cache, pxr::SdfPath("/Animation"));
		Cache->SetDefaultPrim(CacheAnim.GetPrim());

		pxr::VtTokenArray JointTokens;
		JointTokens.reserve(NumBones);
		for (const FString& Joint : Binding.Joints)
		{
			JointTokens.push_back(pxr::TfToken(ToUtf8(Joint)));
		}
		CacheAnim.CreateJointsAttr().Set(JointTokens);
		pxr::UsdAttribute ScalesAttr = CacheAnim.CreateScalesAttr();
		if (!bAnimatedScales)
		{
			ScalesAttr.Set(StaticScales);
		}
		pxr::UsdAttribute TranslationsAttr = CacheAnim.CreateTranslationsAttr();
		pxr::UsdAttribute RotationsAttr = CacheAnim.CreateRotationsAttr();
		for (int32 N = 0; N < NumFrames; ++N)
		{
			const pxr::UsdTimeCode Tc(Params.StartTimeCode + N);
			TranslationsAttr.Set(OutTranslations[N], Tc);
			RotationsAttr.Set(OutRotations[N], Tc);
			if (bAnimatedScales)
			{
				ScalesAttr.Set(OutScales[N], Tc);
			}
		}

		std::vector<double> Written;
		TranslationsAttr.GetTimeSamples(&Written);
		if (static_cast<int32>(Written.size()) != NumFrames || !FMath::IsNearlyEqual(Written.front(), Params.StartTimeCode, 1e-9))
		{
			THEATRE_SAY(Error, TEXT("WriteCache: authored %d samples starting %.3f, expected %d from %.3f. Not saving."),
				static_cast<int32>(Written.size()), Written.empty() ? -1.0 : Written.front(), NumFrames, Params.StartTimeCode);
			return false;
		}
		if (!Cache->GetRootLayer()->Save())
		{
			THEATRE_SAY(Error, TEXT("WriteCache: saving %s failed."), *Params.CacheFilePath);
			return false;
		}
		THEATRE_SAY(Log, TEXT("  CACHE WRITTEN %s: defaultPrim /Animation, %d joints, %d samples @ %.1f..%.1f, tcps %.1f, upAxis %s, mpu %.4f, scales %s."),
			*Params.CacheFilePath, NumBones, NumFrames, Params.StartTimeCode, Params.StartTimeCode + NumFrames - 1, TcpsRounded,
			*FromUtf8(pxr::UsdGeomGetStageUpAxis(Cache).GetString()), pxr::UsdGeomGetStageMetersPerUnit(Cache),
			bAnimatedScales ? TEXT("time-sampled") : TEXT("static"));
		return true;
	}
#undef THEATRE_SAY
}

#else // USE_USD_SDK && WITH_EDITOR

namespace TheatreGenAnim
{
	bool ValidateBinding(const UE::FUsdStage&, const FString&, FBindingInfo&, TArray<FString>& OutLog)
	{
		OutLog.Add(TEXT("TheatreGenAnim cache writer needs USE_USD_SDK && WITH_EDITOR."));
		return false;
	}
	bool Calibrate(const USkeletalMeshComponent&, const USkeletalMesh&, const UE::FUsdStage&, const FString&, FCalibration&, TArray<FString>& OutLog)
	{
		OutLog.Add(TEXT("TheatreGenAnim cache writer needs USE_USD_SDK && WITH_EDITOR."));
		return false;
	}
	bool WriteCache(const USkeletalMeshComponent&, const UE::FUsdStage&, const FBindingInfo&, const FCalibration&, const FWriteParams&, TArray<FString>& OutLog)
	{
		OutLog.Add(TEXT("TheatreGenAnim cache writer needs USE_USD_SDK && WITH_EDITOR."));
		return false;
	}
}

#endif // USE_USD_SDK && WITH_EDITOR
