// Copyright Mihira Visual Labs Pvt Ltd.

// Structural/authored mutation ops (migration step 4, ADR-07 / R5): FTheatreUsdStageVm::
// RequestDefinePrim / RequestDelete / RequestDuplicate / RequestRename and their
// sync-engine internals.
//
// Also: RequestSetTransform / RequestSetCameraIntrinsics — property-value pass-throughs
// added for the camera console (reviewed override of that feature's own proposal to call
// UTheatreStatics::TheatreExecutePythonCmd directly from UI-adjacent code; CLAUDE.md flags
// that shape as the legacy toolbar bridge, technical debt being converged AWAY from, not a
// template to extend). Same notice-confirmed-not-optimistic shape as the four structural
// ops; carry no new tracked VM state (no snapshot diffing/reconciliation — a transform/lens
// value is not tree-shape or session state, so there is nothing to track).
//
// Contract (ADR-07, normative):
//   - Route through UTheatreStatics::TheatreExecutePythonCmd (TheatreStatics.h:213) to
//     the EXISTING theatre_py primlib atomics. The VM module adds no new Python and never
//     authors structural USD edits in C++.
//   - Notice-confirmed, not optimistic (R5): Request* fires the dispatch and returns; the
//     tree changes ONLY via the notice→collector→reconcile path — the reconciled batch is
//     the confirmation. FOnVmOpCompleted reports dispatch success/failure only and makes
//     no ordering promise relative to the confirming batch.
//   - A failed dispatch (bOk == false) mutates nothing — there is nothing to roll back.
//   - Reentrancy (ADR-03 M1): calls from inside a broadcast fire ensureAlwaysMsgf and
//     defer; the deferred dispatch fires when the round runs, and its confirmation still
//     arrives via the normal notice path — never in the follow-up batch.
//
// Atomic inventory (RISK-4, verified against C:\dev\python\theatre_py 2026-07-22):
//   define_prim(layer_path, prim_path, prim_type)   — primlib/define_prim.py    PRESENT
//   delete_prim(src_stage, asset_prim_path)         — primlib/delete_prim.py    PRESENT
//   duplicate_prim(src_stage, asset_prim_path)      — primlib/duplicate_prim.py PRESENT
//   rename_prim                                     — MISSING (no such module in any lib)
// RequestRename therefore ships DISABLED (fail-fast bOk=false; bind-time warning in
// FTheatreUsdStageSync::Initialize). Filling the gap is a scoped python-engineer ticket.
//
// Atomic inventory, property-value pass-throughs (verified against
// C:\dev\python\theatre_py 2026-08-07):
//   set_prim_transform(stage_path, prim_path, translate, rotate, scale) — PRESENT
//     (primlib/set_prim_transform.py). translate/rotate/scale are each optional (None =
//     leave authored). This op always passes translate+rotate, never scale.
//   set_camera_intrinsics(stage_path, prim_path, focal_mm, horizontal_aperture_mm,
//     vertical_aperture_mm, f_stop, focus_distance_cm, clipping_near_cm, clipping_far_cm,
//     projection) — PRESENT (primlib/set_camera_intrinsics.py). All kwargs optional (None =
//     not authored). NOTE a second, deliberately NOT used, sibling atomic exists:
//     set_camera_intrinsics_on_layer (primlib/set_camera_intrinsics_on_layer.py) — an
//     Sdf-layer-direct variant for clip-resident take/override layers that forces a real
//     time sample at a given frame and takes a different calling convention (layer_path +
//     an already-open stage-for-units object + frame, not stage_path alone). This VM op is
//     a one-shot edit-target commit analogous to RequestRename, not a clip-layer authoring
//     op, so it uses set_camera_intrinsics (the plain, current-edit-target atomic) — the
//     same calling shape (stage_path, prim_path, **kwargs) as every other op in this file.
//
// Colour tags (ADR 65, verified against C:\dev\Test\theatre_py 2026-10-12):
//   set_tag_color(stage_path, prim_path, key) — PRESENT (primlib/set_tag_color.py). Unlike
//     the pass-throughs above, the result IS tracked: FNodeSnapshot::TagColor.

#include "TheatreUsdStageSync.h"

#include "TheatreSceneCamera.h"
#include "TheatreStatics.h"
#include "TheatreUsdStageVm.h"
#include "TheatreVmReconciler.h"	// TheatreVmPaths, LogTheatreVm
#include "TheatreVmTypes.h"

#include "USDStageActor.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/SdfPrimSpec.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"

namespace TheatreVmStructuralOpsImpl
{
	/** USD prim-name rule: [A-Za-z_][A-Za-z0-9_]* — checked here so an invalid name fails fast without a dispatch. */
	static bool IsValidPrimName(const FString& Name)
	{
		// Explicit ASCII ranges: FChar::IsAlpha/IsAlnum accept non-ASCII letters on TCHAR,
		// which would pass 'café' here only to fail downstream in the Python handler.
		const auto IsAsciiAlpha = [](TCHAR Ch) { return (Ch >= TCHAR('A') && Ch <= TCHAR('Z')) || (Ch >= TCHAR('a') && Ch <= TCHAR('z')); };
		const auto IsAsciiAlnum = [&IsAsciiAlpha](TCHAR Ch) { return IsAsciiAlpha(Ch) || (Ch >= TCHAR('0') && Ch <= TCHAR('9')); };
		if (Name.IsEmpty())
		{
			return false;
		}
		if (!IsAsciiAlpha(Name[0]) && Name[0] != TCHAR('_'))
		{
			return false;
		}
		for (const TCHAR Ch : Name)
		{
			if (!IsAsciiAlnum(Ch) && Ch != TCHAR('_'))
			{
				return false;
			}
		}
		return true;
	}

	static void CompleteWithError(const FOnVmOpCompleted& OnCompleted, FString&& Error)
	{
		UE_LOG(LogTheatreVm, Warning, TEXT("Structural op failed: %s"), *Error);
		FVmOpResult Result;
		Result.bOk = false;
		Result.Error = MoveTemp(Error);
		OnCompleted.ExecuteIfBound(Result);
	}

	/**
	 * Map a raw TheatreExecutePythonCmd return to FVmOpResult.
	 *   ""            → the Python statement raised / plugin missing (ExecPythonCommandEx
	 *                   failed; TheatreStatics logs the payload) — dispatch failure.
	 *   "false"       → the handler itself reported failure (e.g. delete_prim on a missing
	 *                   prim returns False → json "false").
	 *   anything else → success; the handler's JSON/string result rides in PayloadJson.
	 * EvaluateStatement can hand the handler's string back quoted — existing callers strip
	 * quotes the same way (TheatreStatics.cpp:271); one surrounding quote layer is removed
	 * before interpreting.
	 */
	static FVmOpResult InterpretDispatchResult(const TCHAR* OpName, const FString& RawResult)
	{
		FString Value = RawResult.TrimStartAndEnd();
		if (Value.Len() >= 2
			&& ((Value[0] == TCHAR('\'') && Value[Value.Len() - 1] == TCHAR('\''))
				|| (Value[0] == TCHAR('"') && Value[Value.Len() - 1] == TCHAR('"'))))
		{
			Value.MidInline(1, Value.Len() - 2);
			Value.TrimStartAndEndInline();
		}

		FVmOpResult Result;
		if (Value.IsEmpty())
		{
			Result.bOk = false;
			Result.Error = FString::Printf(TEXT("%s: theatre_dispatch failed or returned nothing (see the Python log)"), OpName);
		}
		else if (Value == TEXT("false"))	// case-insensitive on purpose: json "false" or Python "False"
		{
			Result.bOk = false;
			Result.Error = FString::Printf(TEXT("%s: handler reported failure (prim missing on the stage?)"), OpName);
		}
		else
		{
			Result.bOk = true;
			Result.PayloadJson = MoveTemp(Value);
		}
		return Result;
	}

	/**
	 * Resolve live snapshot paths for a batch op's IDs. Any stale ID fails the whole op
	 * loudly (fail-fast beats a silent partial batch); panels pass live IDs, and a row
	 * that died a frame earlier is exactly the case the caller must hear about.
	 */
	static bool ResolveLivePaths(
		const FTheatreVmTree& Tree, const TArray<TheatreVm::FNodeId>& Ids, TArray<FString>& OutPaths, FString& OutError)
	{
		OutPaths.Reset();
		if (Ids.IsEmpty())
		{
			OutError = TEXT("no target nodes given");
			return false;
		}
		for (const TheatreVm::FNodeId Id : Ids)
		{
			const TheatreVm::FNodeSnapshot* Snapshot = Tree.Nodes.Find(Id);
			if (!Snapshot || Snapshot->bIsPseudoRoot)
			{
				OutError = FString::Printf(TEXT("node %llu no longer resolves (or is the pseudo-root)"), Id);
				return false;
			}
			// The scene camera (cam_<scope>) and its cameras scope are baked by Theatre alone: refuse the
			// whole batch before anything dispatches (delete / duplicate both resolve through here).
			if (TheatreSceneCamera::IsProtectedPrimPath(Snapshot->Path))
			{
				OutError = FString::Printf(
					TEXT("refused: %s is the scene camera (cam_<scope>) or its cameras scope, which Theatre bakes itself and is never deleted or duplicated by hand. Nothing was changed."),
					*Snapshot->Path);
				return false;
			}
			// Case-SENSITIVE dedupe: TArray::AddUnique compares via FString::operator==,
			// which is case-insensitive and would merge legal sibling prims /world/Foo and
			// /world/foo — one of them silently never dispatched, bOk=true regardless.
			const FString& Path = Snapshot->Path;
			const bool bAlreadyQueued = OutPaths.ContainsByPredicate(
				[&Path](const FString& Existing) { return Existing.Equals(Path, ESearchCase::CaseSensitive); });
			if (!bAlreadyQueued)
			{
				OutPaths.Add(Path);
			}
		}
		return true;
	}
}	 // namespace TheatreVmStructuralOpsImpl

// =====================================================================================
// Sync-engine internals
// =====================================================================================

FString FTheatreUsdStageSync::ResolveStageRootLayerPath(FString& OutError) const
{
	check(IsInGameThread());

#if WITH_DEV_AUTOMATION_TESTS
	if (TestStagePathOverride.IsSet())
	{
		return TestStagePathOverride.GetValue();
	}
#endif	  // WITH_DEV_AUTOMATION_TESTS

	AUsdStageActor* Actor = StageActorPtr.Get();
	if (!Actor)
	{
		OutError = TEXT("no stage actor attached");
		return FString();
	}
	UE::FUsdStage Stage = Actor->GetUsdStage();
	if (!Stage)
	{
		OutError = TEXT("stage actor has no stage");
		return FString();
	}
	// Same resolution the existing dispatch callers use (TheatreStatics.cpp:69): the
	// atomics open the stage/layer by on-disk path, and the in-process Sdf layer registry
	// makes their edits land on the very layer objects the editor stage composes — which
	// is what produces the confirming notice.
	const FString StagePath = Stage.GetRootLayer().GetRealPath();
	if (StagePath.IsEmpty())
	{
		OutError = TEXT("stage root layer has no on-disk path (unsaved in-memory stage?)");
	}
	return StagePath;
}

FString FTheatreUsdStageSync::RunStructuralDispatch(const FString& Cmd, const TArray<FString>& StringArgs)
{
	check(IsInGameThread());

#if WITH_DEV_AUTOMATION_TESTS
	if (TestDispatchOverride)
	{
		return TestDispatchOverride(Cmd, StringArgs);
	}
#endif	  // WITH_DEV_AUTOMATION_TESTS

	TArray<FPythonArg> Args;
	Args.Reserve(StringArgs.Num());
	for (const FString& Arg : StringArgs)
	{
		Args.Add(FPythonArg::From(Arg));
	}
	return UTheatreStatics::TheatreExecutePythonCmd(Cmd, Args, TMap<FString, FPythonArg>());
}

FString FTheatreUsdStageSync::RunStructuralDispatchKw(
	const FString& Cmd, const TArray<FPythonArg>& PosArgs, const TMap<FString, FPythonArg>& KeyArgs)
{
	check(IsInGameThread());

	// No WITH_DEV_AUTOMATION_TESTS override here (see the header doc-comment): the property-
	// value pass-throughs are not exercised by TheatreVmReconcilerTests.cpp's string-args-only
	// TestDispatchOverride seam. Direct call to the same entry point RunStructuralDispatch uses.
	return UTheatreStatics::TheatreExecutePythonCmd(Cmd, PosArgs, KeyArgs);
}

void FTheatreUsdStageSync::RequestDefinePrimInternal(
	TheatreVm::FNodeId ParentId, const FString& Name, const FString& TypeName, FOnVmOpCompleted OnCompleted)
{
	using namespace TheatreVmStructuralOpsImpl;
	check(IsInGameThread());

	if (bTornDown.load(std::memory_order_relaxed) || AttachState.load() != ETheatreVmAttachState::Live)
	{
		CompleteWithError(OnCompleted, TEXT("RequestDefinePrim: store is not Live (stage transition in flight or torn down)"));
		return;
	}

	if (!IsValidPrimName(Name))
	{
		CompleteWithError(OnCompleted,
			FString::Printf(TEXT("RequestDefinePrim: '%s' is not a valid prim name ([A-Za-z_][A-Za-z0-9_]*)"), *Name));
		return;
	}
	const TheatreVm::FNodeSnapshot* Parent = Tree.Nodes.Find(ParentId);
	if (!Parent)
	{
		CompleteWithError(OnCompleted,
			FString::Printf(TEXT("RequestDefinePrim: parent node %llu no longer resolves"), ParentId));
		return;
	}
	FString StageError;
	const FString StagePath = ResolveStageRootLayerPath(StageError);
	if (StagePath.IsEmpty())
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestDefinePrim: %s"), *StageError));
		return;
	}

	const FString PrimPath = (Parent->bIsPseudoRoot ? FString() : Parent->Path) + TEXT("/") + Name;

	// define_prim REDEFINES whatever is at PrimPath, so a new prim named cam_<scope> under cameras (or
	// anything under the scene camera) would overwrite it. A sibling shot camera is a different path.
	if (TheatreSceneCamera::IsProtectedPrimPath(PrimPath))
	{
		CompleteWithError(OnCompleted, FString::Printf(
			TEXT("RequestDefinePrim: refused: %s is the scene camera (cam_<scope>) or its cameras scope, which Theatre bakes itself. Nothing was changed."),
			*PrimPath));
		return;
	}

	// define_prim(layer_path, prim_path, prim_type). TypeName passes through verbatim —
	// empty means a typeless def (the atomic's own semantics); the C++ side invents no
	// default. The atomic does NOT save the layer (saving is a separate, explicit op).
	const FString Raw = RunStructuralDispatch(TEXT("define_prim"), {StagePath, PrimPath, TypeName});
	const FVmOpResult Result = InterpretDispatchResult(TEXT("RequestDefinePrim"), Raw);
	if (!Result.bOk)
	{
		UE_LOG(LogTheatreVm, Warning, TEXT("%s"), *Result.Error);
	}
	OnCompleted.ExecuteIfBound(Result);
}

void FTheatreUsdStageSync::RequestDeleteInternal(const TArray<TheatreVm::FNodeId>& Ids, FOnVmOpCompleted OnCompleted)
{
	using namespace TheatreVmStructuralOpsImpl;
	check(IsInGameThread());

	if (bTornDown.load(std::memory_order_relaxed) || AttachState.load() != ETheatreVmAttachState::Live)
	{
		CompleteWithError(OnCompleted, TEXT("RequestDelete: store is not Live (stage transition in flight or torn down)"));
		return;
	}

	TArray<FString> Paths;
	FString Error;
	if (!ResolveLivePaths(Tree, Ids, Paths, Error))
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestDelete: %s"), *Error));
		return;
	}
	FString StageError;
	const FString StagePath = ResolveStageRootLayerPath(StageError);
	if (StagePath.IsEmpty())
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestDelete: %s"), *StageError));
		return;
	}

	// Drop paths covered by an ancestor that is also being deleted: deleting the ancestor
	// removes the whole subtree, and dispatching the descendant afterwards would spuriously
	// fail (delete_prim returns False for a missing prim).
	TArray<FString> Roots;
	for (const FString& Candidate : Paths)
	{
		const bool bCovered = Paths.ContainsByPredicate(
			[&Candidate](const FString& Other)
			{
				return TheatreVmPaths::IsProperDescendant(Candidate, Other);
			});
		if (!bCovered)
		{
			Roots.Add(Candidate);
		}
	}

	FVmOpResult Aggregate;
	Aggregate.bOk = true;
	for (const FString& Path : Roots)
	{
		// delete_prim(src_stage, asset_prim_path) — one dispatch per subtree root, same
		// per-prim loop shape as the legacy DeleteSelected (TheatreStatics.cpp:189-216).
		const FString Raw = RunStructuralDispatch(TEXT("delete_prim"), {StagePath, Path});
		const FVmOpResult Single = InterpretDispatchResult(TEXT("RequestDelete"), Raw);
		if (!Single.bOk)
		{
			Aggregate.bOk = false;
			if (!Aggregate.Error.IsEmpty())
			{
				Aggregate.Error += TEXT("; ");
			}
			Aggregate.Error += FString::Printf(TEXT("%s: %s"), *Path, *Single.Error);
		}
		else
		{
			Aggregate.PayloadJson = Single.PayloadJson;
		}
	}
	if (!Aggregate.bOk)
	{
		UE_LOG(LogTheatreVm, Warning, TEXT("%s"), *Aggregate.Error);
	}
	OnCompleted.ExecuteIfBound(Aggregate);
}

void FTheatreUsdStageSync::RequestDuplicateInternal(const TArray<TheatreVm::FNodeId>& Ids, FOnVmOpCompleted OnCompleted)
{
	using namespace TheatreVmStructuralOpsImpl;
	check(IsInGameThread());

	if (bTornDown.load(std::memory_order_relaxed) || AttachState.load() != ETheatreVmAttachState::Live)
	{
		CompleteWithError(OnCompleted, TEXT("RequestDuplicate: store is not Live (stage transition in flight or torn down)"));
		return;
	}

	TArray<FString> Paths;
	FString Error;
	if (!ResolveLivePaths(Tree, Ids, Paths, Error))
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestDuplicate: %s"), *Error));
		return;
	}
	FString StageError;
	const FString StagePath = ResolveStageRootLayerPath(StageError);
	if (StagePath.IsEmpty())
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestDuplicate: %s"), *StageError));
		return;
	}

	FVmOpResult Aggregate;
	Aggregate.bOk = true;
	for (const FString& Path : Paths)
	{
		// duplicate_prim(stage_path, asset_prim_path) — the atomic generates the unique duplicate name
		// itself (gen_unique_asset_name) and resolves the target LAYER itself via find_master_layer,
		// so this passes the STAGE path like every other dispatch here. (It briefly passed a per-prim
		// resolved layer from C++ instead; that duplicated a rule the Python already owns, so the fix
		// moved into the atomic.)
		const FString Raw = RunStructuralDispatch(TEXT("duplicate_prim"), {StagePath, Path});
		const FVmOpResult Single = InterpretDispatchResult(TEXT("RequestDuplicate"), Raw);
		if (!Single.bOk)
		{
			Aggregate.bOk = false;
			if (!Aggregate.Error.IsEmpty())
			{
				Aggregate.Error += TEXT("; ");
			}
			Aggregate.Error += FString::Printf(TEXT("%s: %s"), *Path, *Single.Error);
		}
		else
		{
			Aggregate.PayloadJson = Single.PayloadJson;
		}
	}
	if (!Aggregate.bOk)
	{
		UE_LOG(LogTheatreVm, Warning, TEXT("%s"), *Aggregate.Error);
	}
	OnCompleted.ExecuteIfBound(Aggregate);
}

void FTheatreUsdStageSync::RequestRenameInternal(
	TheatreVm::FNodeId Id, const FString& /*NewName*/, FOnVmOpCompleted OnCompleted)
{
	check(IsInGameThread());

	// Checked first so the refusal reads the same whether or not rename ever ships enabled.
	if (const TheatreVm::FNodeSnapshot* Node = Tree.Nodes.Find(Id))
	{
		if (TheatreSceneCamera::IsProtectedPrimPath(Node->Path))
		{
			FVmOpResult Refused;
			Refused.bOk = false;
			Refused.Error = FString::Printf(
				TEXT("RequestRename: refused: %s is the scene camera (cam_<scope>) or its cameras scope, which Theatre bakes itself. Nothing was changed."),
				*Node->Path);
			UE_LOG(LogTheatreVm, Warning, TEXT("%s"), *Refused.Error);
			OnCompleted.ExecuteIfBound(Refused);
			return;
		}
	}

	// RISK-4: disabled, CanExecute-style — no ensure (this is an expected, inventoried
	// condition, warned once at bind time in Initialize), just a clear fail-fast result.
	FVmOpResult Result;
	Result.bOk = false;
	Result.Error = TEXT(
		"RequestRename: atomic not available — theatre_py has no 'rename_prim' (RISK-4). "
		"The op ships disabled; filling the gap is a scoped python-engineer ticket, not C++ USD authoring (ADR-07).");
	OnCompleted.ExecuteIfBound(Result);
}

void FTheatreUsdStageSync::RequestSetTransformInternal(
	TheatreVm::FNodeId Id, const FVector& Location, const FQuat& Rotation, FOnVmOpCompleted OnCompleted)
{
	using namespace TheatreVmStructuralOpsImpl;
	check(IsInGameThread());

	if (bTornDown.load(std::memory_order_relaxed) || AttachState.load() != ETheatreVmAttachState::Live)
	{
		CompleteWithError(OnCompleted, TEXT("RequestSetTransform: store is not Live (stage transition in flight or torn down)"));
		return;
	}

	const TheatreVm::FNodeSnapshot* Node = Tree.Nodes.Find(Id);
	if (!Node || Node->bIsPseudoRoot)
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestSetTransform: node %llu no longer resolves (or is the pseudo-root)"), Id));
		return;
	}
	if (TheatreSceneCamera::IsProtectedPrimPath(Node->Path))
	{
		CompleteWithError(OnCompleted, FString::Printf(
			TEXT("RequestSetTransform: refused: %s is the scene camera (cam_<scope>) or its cameras scope, which Theatre bakes itself. Nothing was changed."),
			*Node->Path));
		return;
	}
	FString StageError;
	const FString StagePath = ResolveStageRootLayerPath(StageError);
	if (StagePath.IsEmpty())
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestSetTransform: %s"), *StageError));
		return;
	}

	// set_prim_transform(stage_path, prim_path, translate=[x,y,z], rotate=Gf.Quatf). translate
	// is sent as a plain JSON list of 3 doubles, matching the existing precedent in
	// TheatreRecomposeHarness.cpp::RunSetTransform: set_prim_transform.py declares
	// `translate: list | None` and only ever indexes it (ue_loc_to_usd(translate, stage) does
	// location[0]/[1]/[2]), so a plain list is the documented-deliberate encoding there.
	// rotate MUST use the quatf __type__ form (-> Gf.Quatf) — unlike translate, the rotation
	// path (ue_rot_to_usd_cam / ue_rot_to_usd_world) does real quaternion math (the sandwich
	// product, GetInverse()) that only a genuine Gf.Quatf supports; a plain list would fail
	// there. Camera-vs-world conversion is picked by set_prim_transform itself
	// (prim.IsA(UsdGeom.Camera)) — this call forwards Rotation verbatim, no branching here.
	const TArray<double> Translate{Location.X, Location.Y, Location.Z};

	TArray<FPythonArg> PosArgs;
	PosArgs.Add(FPythonArg::From(StagePath));
	PosArgs.Add(FPythonArg::From(Node->Path));

	TMap<FString, FPythonArg> KeyArgs;
	KeyArgs.Add(TEXT("translate"), FPythonArg::From(Translate));
	KeyArgs.Add(TEXT("rotate"), FPythonArg::From(Rotation));

	const FString Raw = RunStructuralDispatchKw(TEXT("set_prim_transform"), PosArgs, KeyArgs);
	const FVmOpResult Result = InterpretDispatchResult(TEXT("RequestSetTransform"), Raw);
	if (!Result.bOk)
	{
		UE_LOG(LogTheatreVm, Warning, TEXT("%s"), *Result.Error);
	}
	OnCompleted.ExecuteIfBound(Result);
}

void FTheatreUsdStageSync::RequestSetCameraIntrinsicsInternal(
	TheatreVm::FNodeId Id, const TMap<FString, float>& Intrinsics, FOnVmOpCompleted OnCompleted)
{
	using namespace TheatreVmStructuralOpsImpl;
	check(IsInGameThread());

	if (bTornDown.load(std::memory_order_relaxed) || AttachState.load() != ETheatreVmAttachState::Live)
	{
		CompleteWithError(OnCompleted, TEXT("RequestSetCameraIntrinsics: store is not Live (stage transition in flight or torn down)"));
		return;
	}

	const TheatreVm::FNodeSnapshot* Node = Tree.Nodes.Find(Id);
	if (!Node || Node->bIsPseudoRoot)
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestSetCameraIntrinsics: node %llu no longer resolves (or is the pseudo-root)"), Id));
		return;
	}
	if (TheatreSceneCamera::IsProtectedPrimPath(Node->Path))
	{
		CompleteWithError(OnCompleted, FString::Printf(
			TEXT("RequestSetCameraIntrinsics: refused: %s is the scene camera (cam_<scope>) or its cameras scope, which Theatre bakes itself. Nothing was changed."),
			*Node->Path));
		return;
	}
	if (Intrinsics.IsEmpty())
	{
		CompleteWithError(OnCompleted, TEXT("RequestSetCameraIntrinsics: no intrinsics given"));
		return;
	}

	// Whitelist against primlib.set_camera_intrinsics's actual float kwargs (verified against
	// theatre_py/python/primlib/set_camera_intrinsics.py 2026-08-07) so an unknown/mistyped
	// key fails fast here, before any dispatch, with a clear message — the same fail-fast-
	// before-dispatch intent as IsValidPrimName above, just for kwarg names instead of a prim
	// name. "projection" is deliberately excluded: it is a string kwarg on the Python side and
	// this method's contract (TMap<FString, float>) is float-only by design (see the header).
	static const TSet<FString> KnownIntrinsicKeys = {
		TEXT("focal_mm"), TEXT("horizontal_aperture_mm"), TEXT("vertical_aperture_mm"),
		TEXT("f_stop"), TEXT("focus_distance_cm"), TEXT("clipping_near_cm"), TEXT("clipping_far_cm"),
	};
	for (const auto& Pair : Intrinsics)
	{
		if (!KnownIntrinsicKeys.Contains(Pair.Key))
		{
			CompleteWithError(OnCompleted, FString::Printf(
				TEXT("RequestSetCameraIntrinsics: unknown intrinsic key '%s' (expected one of focal_mm, "
					 "horizontal_aperture_mm, vertical_aperture_mm, f_stop, focus_distance_cm, "
					 "clipping_near_cm, clipping_far_cm)"),
				*Pair.Key));
			return;
		}
	}

	FString StageError;
	const FString StagePath = ResolveStageRootLayerPath(StageError);
	if (StagePath.IsEmpty())
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestSetCameraIntrinsics: %s"), *StageError));
		return;
	}

	// set_camera_intrinsics(stage_path, prim_path, **kwargs) — every kwarg forwarded verbatim
	// by name; the atomic itself raises (RuntimeError -> dispatch "" -> failure, per
	// InterpretDispatchResult) if Node->Path isn't a UsdGeom.Camera, or if both clipping
	// bounds are given with near >= far. Neither check is duplicated here — the atomic is the
	// single source of truth for its own validation, per ADR-07 (no new C++ USD authoring).
	TArray<FPythonArg> PosArgs;
	PosArgs.Add(FPythonArg::From(StagePath));
	PosArgs.Add(FPythonArg::From(Node->Path));

	TMap<FString, FPythonArg> KeyArgs;
	for (const auto& Pair : Intrinsics)
	{
		KeyArgs.Add(Pair.Key, FPythonArg::From(Pair.Value));
	}

	const FString Raw = RunStructuralDispatchKw(TEXT("set_camera_intrinsics"), PosArgs, KeyArgs);
	const FVmOpResult Result = InterpretDispatchResult(TEXT("RequestSetCameraIntrinsics"), Raw);
	if (!Result.bOk)
	{
		UE_LOG(LogTheatreVm, Warning, TEXT("%s"), *Result.Error);
	}
	OnCompleted.ExecuteIfBound(Result);
}

void FTheatreUsdStageSync::RequestSetTagColorInternal(TheatreVm::FNodeId Id, const FString& Key, FOnVmOpCompleted OnCompleted)
{
	using namespace TheatreVmStructuralOpsImpl;
	check(IsInGameThread());

	if (bTornDown.load(std::memory_order_relaxed) || AttachState.load() != ETheatreVmAttachState::Live)
	{
		CompleteWithError(OnCompleted, TEXT("RequestSetTagColor: store is not Live (stage transition in flight or torn down)"));
		return;
	}

	const TheatreVm::FNodeSnapshot* Node = Tree.Nodes.Find(Id);
	if (!Node || Node->bIsPseudoRoot)
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestSetTagColor: node %llu no longer resolves (or is the pseudo-root)"), Id));
		return;
	}
	FString StageError;
	const FString StagePath = ResolveStageRootLayerPath(StageError);
	if (StagePath.IsEmpty())
	{
		CompleteWithError(OnCompleted, FString::Printf(TEXT("RequestSetTagColor: %s"), *StageError));
		return;
	}

	// set_tag_color(stage_path, prim_path, key) — primlib/set_tag_color.py. Writes the master
	// layer, does not save. Slot/kind validation lives in the handler (one rule, shared with
	// the agents); a refusal raises there and arrives here as an empty result -> bOk false.
	const FString Raw = RunStructuralDispatch(TEXT("set_tag_color"), {StagePath, Node->Path, Key});
	const FVmOpResult Result = InterpretDispatchResult(TEXT("RequestSetTagColor"), Raw);
	if (!Result.bOk)
	{
		UE_LOG(LogTheatreVm, Warning, TEXT("%s"), *Result.Error);
	}
	OnCompleted.ExecuteIfBound(Result);
}

// =====================================================================================
// FTheatreUsdStageVm — public structural-op surface (game-thread-only)
// =====================================================================================

void FTheatreUsdStageVm::RequestDefinePrim(
	TheatreVm::FNodeId Parent, const FString& Name, const FString& TypeName, FOnVmOpCompleted OnCompleted)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		// ADR-03 M1: mutation from inside a broadcast — ensure (visible), defer FIFO
		// (survivable). The deferred DISPATCH fires when the round runs; confirmation still
		// arrives via the notice path, never in the follow-up batch (ADR-07).
		ensureAlwaysMsgf(false, TEXT("RequestDefinePrim called from inside a VM broadcast — deferring dispatch (ADR-03 reentrancy rule)"));
		SyncRef.DeferredMutations.Add(
			[this, Parent, Name, TypeName, OnCompleted]()
			{
				Sync->RequestDefinePrimInternal(Parent, Name, TypeName, OnCompleted);
			});
		return;
	}

	SyncRef.RequestDefinePrimInternal(Parent, Name, TypeName, OnCompleted);
}

void FTheatreUsdStageVm::RequestDelete(TConstArrayView<TheatreVm::FNodeId> Ids, FOnVmOpCompleted OnCompleted)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		ensureAlwaysMsgf(false, TEXT("RequestDelete called from inside a VM broadcast — deferring dispatch (ADR-03 reentrancy rule)"));
		SyncRef.DeferredMutations.Add(
			[this, DeferredIds = TArray<TheatreVm::FNodeId>(Ids), OnCompleted]()
			{
				Sync->RequestDeleteInternal(DeferredIds, OnCompleted);
			});
		return;
	}

	SyncRef.RequestDeleteInternal(TArray<TheatreVm::FNodeId>(Ids), OnCompleted);
}

void FTheatreUsdStageVm::RequestDuplicate(TConstArrayView<TheatreVm::FNodeId> Ids, FOnVmOpCompleted OnCompleted)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		ensureAlwaysMsgf(false, TEXT("RequestDuplicate called from inside a VM broadcast — deferring dispatch (ADR-03 reentrancy rule)"));
		SyncRef.DeferredMutations.Add(
			[this, DeferredIds = TArray<TheatreVm::FNodeId>(Ids), OnCompleted]()
			{
				Sync->RequestDuplicateInternal(DeferredIds, OnCompleted);
			});
		return;
	}

	SyncRef.RequestDuplicateInternal(TArray<TheatreVm::FNodeId>(Ids), OnCompleted);
}

void FTheatreUsdStageVm::RequestRename(TheatreVm::FNodeId Id, const FString& NewName, FOnVmOpCompleted OnCompleted)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	// Disabled op (RISK-4): fail fast even during a broadcast — the result callback is not
	// a store mutation, and deferring a guaranteed failure would only delay the news.
	SyncRef.RequestRenameInternal(Id, NewName, OnCompleted);
}

void FTheatreUsdStageVm::RequestSetTransform(
	TheatreVm::FNodeId Node, const FVector& Location, const FQuat& Rotation, FOnVmOpCompleted Callback)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		ensureAlwaysMsgf(false, TEXT("RequestSetTransform called from inside a VM broadcast — deferring dispatch (ADR-03 reentrancy rule)"));
		SyncRef.DeferredMutations.Add(
			[this, Node, Location, Rotation, Callback]()
			{
				Sync->RequestSetTransformInternal(Node, Location, Rotation, Callback);
			});
		return;
	}

	SyncRef.RequestSetTransformInternal(Node, Location, Rotation, Callback);
}

void FTheatreUsdStageVm::RequestSetCameraIntrinsics(
	TheatreVm::FNodeId Node, const TMap<FString, float>& Intrinsics, FOnVmOpCompleted Callback)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		ensureAlwaysMsgf(false, TEXT("RequestSetCameraIntrinsics called from inside a VM broadcast — deferring dispatch (ADR-03 reentrancy rule)"));
		SyncRef.DeferredMutations.Add(
			[this, Node, Intrinsics, Callback]()
			{
				Sync->RequestSetCameraIntrinsicsInternal(Node, Intrinsics, Callback);
			});
		return;
	}

	SyncRef.RequestSetCameraIntrinsicsInternal(Node, Intrinsics, Callback);
}

void FTheatreUsdStageVm::RequestSetTagColor(TheatreVm::FNodeId Node, const FString& Key, FOnVmOpCompleted Callback)
{
	FTheatreUsdStageSync& SyncRef = GetSyncChecked();

	if (SyncRef.bBroadcasting)
	{
		ensureAlwaysMsgf(false, TEXT("RequestSetTagColor called from inside a VM broadcast — deferring dispatch (ADR-03 reentrancy rule)"));
		SyncRef.DeferredMutations.Add(
			[this, Node, Key, Callback]()
			{
				Sync->RequestSetTagColorInternal(Node, Key, Callback);
			});
		return;
	}

	SyncRef.RequestSetTagColorInternal(Node, Key, Callback);
}
