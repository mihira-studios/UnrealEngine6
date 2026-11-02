// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRoutePreviewLayer.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"

#if USE_USD_SDK && WITH_EDITOR
#include "USDMemory.h"
#include "UsdWrappers/UsdStage.h"

#include "USDIncludesStart.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/changeBlock.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/listOp.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/payload.h"
#include "pxr/usd/sdf/primSpec.h"
#include "pxr/usd/sdf/propertySpec.h"
#include "pxr/usd/sdf/schema.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "USDIncludesEnd.h"
#endif // USE_USD_SDK && WITH_EDITOR

namespace TheatreRoutePreview
{
	namespace
	{
		/** Absolute, forward slashes, no trailing slash, `..` collapsed. */
		FString CleanPath(const FString& In)
		{
			FString Out = FPaths::ConvertRelativePathToFull(In);
			FPaths::NormalizeFilename(Out);
			FPaths::CollapseRelativeDirectories(Out);
			while (Out.Len() > 1 && Out.EndsWith(TEXT("/")))
			{
				Out.LeftChopInline(1);
			}
			return Out;
		}

		/** One path segment from free text: anything a file name cannot hold becomes '_'. */
		FString Segment(const FString& In)
		{
			FString Out = FPaths::MakeValidFileName(In, TEXT('_'));
			Out.ReplaceInline(TEXT("/"), TEXT("_"));
			Out.ReplaceInline(TEXT("\\"), TEXT("_"));
			Out.ReplaceInline(TEXT(" "), TEXT("_"));
			Out.ReplaceInline(TEXT("."), TEXT("_"));
			return Out;
		}
	}

	FString GetScratchRoot()
	{
		return CleanPath(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Theatre"), TEXT("RoutePreview")));
	}

	bool MakeScratchPath(const FString& ScratchRoot, const FString& ProjectRootPath, const FString& StagePath, const FString& ShotId,
		const FString& TakePath, int32 Serial, FString& OutPath, FString& OutError)
	{
		OutPath.Reset();
		OutError.Reset();
		if (ScratchRoot.IsEmpty() || FPaths::IsRelative(ScratchRoot))
		{
			OutError = FString::Printf(TEXT("the scratch root '%s' is not an absolute path."), *ScratchRoot);
			return false;
		}
		if (StagePath.IsEmpty() || ShotId.IsEmpty() || TakePath.IsEmpty())
		{
			OutError = FString::Printf(TEXT("a scratch path needs a stage, a shot and a take (got '%s', '%s', '%s')."), *StagePath, *ShotId, *TakePath);
			return false;
		}
		if (Serial < 0)
		{
			OutError = FString::Printf(TEXT("scratch serial %d is negative."), Serial);
			return false;
		}
		// /world/{scope}/takes/{slotKey}/rt_<8hex> -> "{slotKey}_rt_<8hex>": the take id alone is unique, the slot keeps the folder readable.
		TArray<FString> Parts;
		TakePath.ParseIntoArray(Parts, TEXT("/"), /*CullEmpty*/ true);
		const FString TakeStem = Parts.Num() >= 2 ? Parts[Parts.Num() - 2] + TEXT("_") + Parts.Last() : (Parts.Num() == 1 ? Parts[0] : FString());
		if (TakeStem.IsEmpty())
		{
			OutError = FString::Printf(TEXT("the take path '%s' has no name."), *TakePath);
			return false;
		}
		const FString Root = CleanPath(ScratchRoot);
		const FString ShotFolder = Segment(FPaths::GetBaseFilename(StagePath) + TEXT("_") + ShotId);
		const FString Path = CleanPath(FPaths::Combine(Root, ShotFolder, FString::Printf(TEXT("%s_%03d.usdc"), *Segment(TakeStem), Serial)));
		if (!FPaths::IsUnderDirectory(Path, Root))
		{
			OutError = FString::Printf(TEXT("internal: the scratch path %s is not under %s."), *Path, *Root);
			return false;
		}
		if (!ProjectRootPath.IsEmpty() && FPaths::IsUnderDirectory(Path, CleanPath(ProjectRootPath)))
		{
			OutError = FString::Printf(TEXT("the scratch path %s is inside the project's USD tree %s (UTheatreStageSettings::RootPath) - a preview never writes there."),
				*Path, *CleanPath(ProjectRootPath));
			return false;
		}
		OutPath = Path;
		return true;
	}

	bool EvaluateReuse(const FReuseKey& Kept, const FReuseKey& Now, FString& OutWhyNot)
	{
		OutWhyNot.Reset();
		if (Kept.bDiscarded || Now.bDiscarded)
		{
			OutWhyNot = TEXT("the simulation was dropped");
			return false;
		}
		if (Now.InputHash.IsEmpty() || Now.InputHash != Kept.InputHash)
		{
			OutWhyNot = Now.InputHash.IsEmpty() ? TEXT("the take's input hash could not be read") : TEXT("the take was edited since it was simulated (input hash)");
			return false;
		}
		if (Now.IslandHash.IsEmpty() || Now.IslandHash != Kept.IslandHash)
		{
			OutWhyNot = Now.IslandHash.IsEmpty() ? TEXT("the take's island hash could not be read") : TEXT("the take's island changed since it was simulated (island hash)");
			return false;
		}
		if (Now.Fingerprint.IsEmpty() || Now.Fingerprint != Kept.Fingerprint)
		{
			OutWhyNot = TEXT("the bake code or its settings changed since it was simulated (fingerprint)");
			return false;
		}
		if (Now.StagePath.IsEmpty() || Now.ShotId.IsEmpty() || !FPaths::IsSamePath(Now.StagePath, Kept.StagePath) || Now.ShotId != Kept.ShotId)
		{
			OutWhyNot = TEXT("it was simulated in another shot");
			return false;
		}
		if (Now.ShotEndFrame != Kept.ShotEndFrame)
		{
			OutWhyNot = FString::Printf(TEXT("the shot's last frame changed (%d -> %d)"), Kept.ShotEndFrame, Now.ShotEndFrame);
			return false;
		}
		if (!Now.bHasTargetToWorld || !Kept.bHasTargetToWorld || !Now.TargetToWorld.Equals(Kept.TargetToWorld, 1e-3))
		{
			OutWhyNot = TEXT("the character's mesh moved since it was simulated (W_c)");
			return false;
		}
		if (Kept.SessionPayload.IsEmpty() || !FPaths::IsSamePath(Now.SessionPayload, Kept.SessionPayload))
		{
			OutWhyNot = TEXT("the stage no longer points the character at the simulation");
			return false;
		}
		return true;
	}

	bool PrimChangeCoversLeaf(const FString& ChangedPath, const FString& LeafPath)
	{
		if (ChangedPath.IsEmpty() || LeafPath.IsEmpty())
		{
			return false;
		}
		FString Changed = ChangedPath;
		int32 Dot = INDEX_NONE;
		if (Changed.FindChar(TEXT('.'), Dot))
		{
			Changed.LeftInline(Dot); // a property path counts as its prim
		}
		if (Changed == TEXT("/") || Changed == LeafPath)
		{
			return true;
		}
		return LeafPath.StartsWith(Changed + TEXT("/"), ESearchCase::CaseSensitive) || Changed.StartsWith(LeafPath + TEXT("/"), ESearchCase::CaseSensitive);
	}

	bool ShouldDiscardOnPrimChange(const FString& ChangedPath, const TArray<FString>& KeptLeafPaths)
	{
		FString Changed = ChangedPath;
		int32 Dot = INDEX_NONE;
		if (Changed.FindChar(TEXT('.'), Dot))
		{
			Changed.LeftInline(Dot);
		}
		if (Changed.IsEmpty())
		{
			return false;
		}
		// Review fix 10: a resync reported at a STRICT ANCESTOR of a kept leaf's scope (/, /world) covers that scope's obstacles too (USD
		// collapses a big resync upward) - the navmesh the kept simulation ran on may be gone: drop. (Checked before the own-edit rule
		// below, which would otherwise read it as "a resync collapsed onto an ancestor of our own leaf".)
		for (const FString& Leaf : KeptLeafPaths)
		{
			TArray<FString> Parts;
			Leaf.ParseIntoArray(Parts, TEXT("/"), /*CullEmpty*/ true);
			if (Parts.Num() < 2)
			{
				continue;
			}
			const FString ScopeRoot = FString::Printf(TEXT("/%s/%s"), *Parts[0], *Parts[1]);
			if (Changed == TEXT("/") || ScopeRoot.StartsWith(Changed + TEXT("/"), ESearchCase::CaseSensitive))
			{
				return true;
			}
		}
		for (const FString& Leaf : KeptLeafPaths)
		{
			if (PrimChangeCoversLeaf(Changed, Leaf))
			{
				return false; // the previews' own edits, or a resync collapsed onto an ancestor of one
			}
		}
		for (const FString& Leaf : KeptLeafPaths)
		{
			// The leaf's scope root: /world/{scope}.
			TArray<FString> Parts;
			Leaf.ParseIntoArray(Parts, TEXT("/"), /*CullEmpty*/ true);
			if (Parts.Num() < 2)
			{
				continue;
			}
			const FString ScopeRoot = FString::Printf(TEXT("/%s/%s"), *Parts[0], *Parts[1]);
			for (const TCHAR* Obstacles : { TEXT("prp"), TEXT("fol"), TEXT("env") })
			{
				const FString Root = ScopeRoot + TEXT("/") + Obstacles;
				if (Changed == Root || Changed.StartsWith(Root + TEXT("/"), ESearchCase::CaseSensitive))
				{
					return true;
				}
			}
		}
		return false;
	}

	void SweepScratchRoot(FString& OutResult)
	{
		const FString Root = GetScratchRoot();
		FString Saved = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
		FPaths::NormalizeFilename(Saved);
		if (!Root.EndsWith(TEXT("/Theatre/RoutePreview")) || !FPaths::IsUnderDirectory(Root, Saved))
		{
			OutResult = FString::Printf(TEXT("refused: %s is not <Saved>/Theatre/RoutePreview"), *Root);
			return;
		}
		if (!IFileManager::Get().DirectoryExists(*Root))
		{
			OutResult = FString::Printf(TEXT("%s is empty"), *Root);
			return;
		}
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), /*Files*/ true, /*Directories*/ false);
		const bool bDeleted = IFileManager::Get().DeleteDirectory(*Root, /*RequireExists*/ false, /*Tree*/ true);
		OutResult = FString::Printf(TEXT("%s %d leftover scratch file(s) under %s"), bDeleted ? TEXT("deleted") : TEXT("could NOT delete"), Files.Num(), *Root);
	}

#if USE_USD_SDK && WITH_EDITOR

	bool AuthorSessionPayload(const UE::FUsdStage& Stage, const FString& LeafPath, const FString& ScratchPath, FString& OutSessionLayerId, FString& OutError)
	{
		check(IsInGameThread());
		OutSessionLayerId.Reset();
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr PxrStage{Stage};
		if (!PxrStage)
		{
			OutError = TEXT("no stage.");
			return false;
		}
		const pxr::SdfLayerHandle Session = PxrStage->GetSessionLayer();
		if (!Session)
		{
			OutError = TEXT("the stage has no session layer.");
			return false;
		}
		const pxr::SdfPath Leaf(TCHAR_TO_UTF8(*LeafPath));
		if (Leaf.IsEmpty() || !Leaf.IsAbsolutePath() || !Leaf.IsPrimPath())
		{
			OutError = FString::Printf(TEXT("'%s' is not an absolute prim path."), *LeafPath);
			return false;
		}
		{
			pxr::SdfChangeBlock Block;
			const pxr::SdfPrimSpecHandle Spec = pxr::SdfCreatePrimInLayer(Session, Leaf); // `over`s for the leaf and every missing ancestor
			if (!Spec)
			{
				OutError = FString::Printf(TEXT("SdfCreatePrimInLayer(%s) failed in the session layer."), *LeafPath);
				return false;
			}
			// EXPLICIT, not prepend: an explicit list op in the strongest layer replaces the lay's `prepend payload` (the recorded take).
			const pxr::SdfPayloadListOp Op = pxr::SdfPayloadListOp::CreateExplicit({ pxr::SdfPayload(std::string(TCHAR_TO_UTF8(*ScratchPath)), pxr::SdfPath("/Animation")) });
			Spec->SetInfo(pxr::SdfFieldKeys->Payload, pxr::VtValue(Op));
		}
		OutSessionLayerId = UTF8_TO_TCHAR(Session->GetIdentifier().c_str());
		return true;
	}

	namespace
	{
		/** The leaf's session payload list op (false when there is no spec / no payload field). */
		bool GetSessionPayloadOp(const pxr::UsdStageRefPtr& PxrStage, const pxr::SdfPath& Leaf, pxr::SdfPrimSpecHandle& OutSpec, pxr::SdfPayloadListOp& OutOp)
		{
			const pxr::SdfLayerHandle Session = PxrStage ? PxrStage->GetSessionLayer() : pxr::SdfLayerHandle();
			OutSpec = Session ? Session->GetPrimAtPath(Leaf) : pxr::SdfPrimSpecHandle();
			if (!OutSpec)
			{
				return false;
			}
			const pxr::VtValue Value = OutSpec->GetInfo(pxr::SdfFieldKeys->Payload);
			if (!Value.IsHolding<pxr::SdfPayloadListOp>())
			{
				return false;
			}
			OutOp = Value.UncheckedGet<pxr::SdfPayloadListOp>();
			return true;
		}

		FString SinglePayloadAsset(const pxr::SdfPayloadListOp& Op)
		{
			if (!Op.IsExplicit() || Op.GetExplicitItems().size() != 1)
			{
				return FString();
			}
			return UTF8_TO_TCHAR(Op.GetExplicitItems()[0].GetAssetPath().c_str());
		}
	}

	FString ReadSessionPayload(const UE::FUsdStage& Stage, const FString& LeafPath)
	{
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr PxrStage{Stage};
		pxr::SdfPrimSpecHandle Spec;
		pxr::SdfPayloadListOp Op;
		if (!GetSessionPayloadOp(PxrStage, pxr::SdfPath(TCHAR_TO_UTF8(*LeafPath)), Spec, Op))
		{
			return FString();
		}
		return SinglePayloadAsset(Op);
	}

	bool RemoveSessionPayload(const UE::FUsdStage& Stage, const FString& LeafPath, const FString& ScratchPath, FString& OutResult)
	{
		check(IsInGameThread());
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr PxrStage{Stage};
		if (!PxrStage)
		{
			OutResult = TEXT("no stage - nothing to remove");
			return true;
		}
		const pxr::SdfLayerHandle Session = PxrStage->GetSessionLayer();
		const pxr::SdfPath Leaf(TCHAR_TO_UTF8(*LeafPath));
		pxr::SdfPrimSpecHandle Spec;
		pxr::SdfPayloadListOp Op;
		if (!Session || !GetSessionPayloadOp(PxrStage, Leaf, Spec, Op))
		{
			OutResult = TEXT("no session-layer payload on the leaf - nothing to remove");
			return true;
		}
		const FString Named = SinglePayloadAsset(Op);
		if (!FPaths::IsSamePath(Named, ScratchPath))
		{
			OutResult = FString::Printf(TEXT("left alone: the leaf's session payload now names '%s', not this preview's %s"), *Named, *ScratchPath);
			return false;
		}
		{
			pxr::SdfChangeBlock Block;
			Spec->ClearInfo(pxr::SdfFieldKeys->Payload);
			// The `over`s AuthorSessionPayload created: SdfLayer::RemovePrimIfInert removes the leaf when it is now inert and prunes
			// each inert `over` parent up to the layer root, so a spec that still says something (a visibility opinion, another child)
			// and everything above it stay.
			Session->RemovePrimIfInert(Spec);
		}
		OutResult = FString::Printf(TEXT("removed the explicit payload @%s@ (leaf spec %s)"), *ScratchPath,
			Session->GetPrimAtPath(Leaf) ? TEXT("kept: it carries other opinions") : TEXT("pruned with its inert overs"));
		return true;
	}

	bool GetComposedSourceLayer(const UE::FUsdStage& Stage, const FString& LeafPath, double TimeCode, FString& OutLayerRealPath, FString& OutError)
	{
		OutLayerRealPath.Reset();
		FScopedUsdAllocs UsdAllocs;
		pxr::UsdStageRefPtr PxrStage{Stage};
		const pxr::UsdPrim Prim = PxrStage ? PxrStage->GetPrimAtPath(pxr::SdfPath(TCHAR_TO_UTF8(*LeafPath))) : pxr::UsdPrim();
		if (!Prim)
		{
			OutError = FString::Printf(TEXT("%s is not on the composed stage"), *LeafPath);
			return false;
		}
		// `rotations`: the cache authors it and master does not (master owns joints / scales), so its strongest opinion is the payload's.
		const pxr::UsdAttribute Attr = Prim.GetAttribute(pxr::TfToken("rotations"));
		if (!Attr)
		{
			OutError = FString::Printf(TEXT("%s has no composed 'rotations' (the payload did not load?)"), *LeafPath);
			return false;
		}
		const pxr::SdfPropertySpecHandleVector Stack = Attr.GetPropertyStack(pxr::UsdTimeCode(TimeCode));
		if (Stack.empty() || !Stack[0] || !Stack[0]->GetLayer())
		{
			OutError = FString::Printf(TEXT("%s.rotations has no opinion at frame %.0f"), *LeafPath, TimeCode);
			return false;
		}
		const std::string Real = Stack[0]->GetLayer()->GetRealPath();
		OutLayerRealPath = UTF8_TO_TCHAR((Real.empty() ? Stack[0]->GetLayer()->GetIdentifier() : Real).c_str());
		return true;
	}

#else

	bool AuthorSessionPayload(const UE::FUsdStage&, const FString&, const FString&, FString&, FString& OutError)
	{
		OutError = TEXT("the Route preview needs USE_USD_SDK && WITH_EDITOR.");
		return false;
	}
	FString ReadSessionPayload(const UE::FUsdStage&, const FString&)
	{
		return FString();
	}
	bool RemoveSessionPayload(const UE::FUsdStage&, const FString&, const FString&, FString& OutResult)
	{
		OutResult = TEXT("no USD SDK - nothing to remove");
		return true;
	}
	bool GetComposedSourceLayer(const UE::FUsdStage&, const FString&, double, FString&, FString& OutError)
	{
		OutError = TEXT("the Route preview needs USE_USD_SDK && WITH_EDITOR.");
		return false;
	}

#endif // USE_USD_SDK && WITH_EDITOR
}
