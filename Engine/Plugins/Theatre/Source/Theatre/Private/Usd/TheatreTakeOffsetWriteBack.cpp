// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreTakeOffsetWriteBack.h"
#include "Usd/TheatreSceneFormat.h"	// FindSequenceMasterIndex: a manifest-listed drag keeps a matrix only when master serves one

#if USE_USD_SDK

#include "Components/SceneComponent.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "USDMemory.h"
#include "USDPrimConversion.h"
#include "USDStageActor.h"
#include "USDStageOptions.h"
#include "USDTypesConversion.h"
#include "UnrealUSDWrapper.h"	// UnrealIdentifiers::Invisible / Inherited: the stock write-back's visibility tag rule
#include "UsdWrappers/UsdPrim.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/matrix3d.h"
#include "pxr/base/gf/matrix4d.h"
#include "pxr/base/gf/quatd.h"
#include "pxr/base/gf/quatf.h"
#include "pxr/base/gf/vec3d.h"
#include "pxr/base/gf/vec3f.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/attributeSpec.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/primSpec.h"
#include "pxr/usd/sdf/types.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/resolveInfo.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usdGeom/camera.h"
#include "pxr/usd/usdGeom/gprim.h"
#include "pxr/usd/usdLux/lightAPI.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "pxr/usd/usdGeom/xformOp.h"
#include "USDIncludesEnd.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreTakeOffset, Log, All);

namespace TheatreTakeOffsetWriteBack
{
	namespace
	{
		// Must match theatre_py primlib/_xform_offset.OFFSET_OP_NAME and
		// stagelib/_manifest_utils.MANIFEST_OVERRIDE_MARKER.
		const pxr::TfToken& OffsetOpName()
		{
			static const pxr::TfToken Token("xformOp:transform:theatreOffset");
			return Token;
		}
		const char* ManifestOverrideMarker = "theatre_manifestOverride";

		// Absolute tolerance on matrix entries (stage units): below it, an edit that did not move the prim
		// (a material or visibility edit also runs the write-back) authors nothing.
		constexpr double UnchangedTolerance = 1e-6;

		void Refuse(const pxr::UsdPrim& Prim, const FString& Why)
		{
			const FString PrimPath = UsdToUnreal::ConvertPath(Prim.GetPath());
			UE_LOG(LogTheatreTakeOffset, Warning, TEXT("Transform edit of %s not written: %s"), *PrimPath, *Why);

			FNotificationInfo Info(FText::Format(
				NSLOCTEXT("TheatreTakeOffset", "Refused", "{0}: transform edit not saved. {1}"),
				FText::FromString(PrimPath), FText::FromString(Why)));
			Info.ExpireDuration = 8.0f;
			Info.bUseSuccessFailIcons = true;
			if (TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
			{
				Item->SetCompletionState(SNotificationItem::CS_Fail);
			}
		}

		bool AnyOpFromValueClips(const pxr::UsdGeomXformable& Xformable, const pxr::UsdTimeCode& Time)
		{
			bool bResetsXformStack = false;
			for (const pxr::UsdGeomXformOp& Op : Xformable.GetOrderedXformOps(&bResetsXformStack))
			{
				if (Op.GetAttr().GetResolveInfo(Time).GetSource() == pxr::UsdResolveInfoSourceValueClips)
				{
					return true;
				}
			}
			return false;
		}

		/**
		 * A take recorded before the offset op existed does not list it, and the take's order outranks `edits`,
		 * so an offset there would do nothing. Lead ruling 2026-10-08: migrate THAT take on first drag - prepend
		 * the op to the order spec in the layer that owns it, declare the op valueless beside it (an order entry
		 * with no attribute is skipped with a warning on every evaluation), mark it for the clip manifest, save.
		 * Samples are untouched. Returns false (with Why) if the order cannot be migrated.
		 */
		bool EnsureOffsetInOrder(const pxr::UsdGeomXformable& Xformable, const pxr::SdfLayerHandle& EditLayer, FString& Why)
		{
			pxr::VtTokenArray Order;
			Xformable.GetXformOpOrderAttr().Get(&Order);
			for (const pxr::TfToken& Name : Order)
			{
				if (Name == OffsetOpName())
				{
					return true;
				}
			}

			const pxr::SdfPropertySpecHandleVector Stack = Xformable.GetXformOpOrderAttr().GetPropertyStack();
			if (Stack.empty())
			{
				Why = TEXT("its animated transform has no authored xformOpOrder to extend.");
				return false;
			}
			// Looked up by path rather than TfDynamic_cast: this module builds without RTTI.
			const pxr::SdfLayerHandle OrderLayer = Stack.front()->GetLayer();
			const pxr::SdfAttributeSpecHandle OrderSpec = OrderLayer ? OrderLayer->GetAttributeAtPath(Stack.front()->GetPath()) : pxr::SdfAttributeSpecHandle();
			if (!OrderSpec || !OrderLayer || OrderLayer->IsAnonymous())
			{
				Why = TEXT("the layer that owns its xformOpOrder cannot be edited (anonymous or missing).");
				return false;
			}
			if (OrderLayer == EditLayer)
			{
				// Its animation lives in the edit target itself - most likely an earlier stock bake.
				Why = FString::Printf(
					TEXT("its animation is authored in %s itself (likely an earlier bake). Remove that prim's ")
					TEXT("xformOp:transform and xformOpOrder from it, then try again."),
					*UsdToUnreal::ConvertString(OrderLayer->GetDisplayName()));
				return false;
			}

			pxr::VtTokenArray NewOrder;
			NewOrder.reserve(Order.size() + 1);
			NewOrder.push_back(OffsetOpName());
			NewOrder.insert(NewOrder.end(), Order.begin(), Order.end());
			OrderSpec->SetDefaultValue(pxr::VtValue(NewOrder));	   // keeps the spec's own metadata (manifest marker)

			const pxr::SdfPath PrimSpecPath = OrderSpec->GetPath().GetPrimPath();
			pxr::SdfAttributeSpecHandle OffsetSpec = OrderLayer->GetAttributeAtPath(PrimSpecPath.AppendProperty(OffsetOpName()));
			if (!OffsetSpec)
			{
				if (const pxr::SdfPrimSpecHandle PrimSpec = OrderLayer->GetPrimAtPath(PrimSpecPath))
				{
					OffsetSpec = pxr::SdfAttributeSpec::New(PrimSpec, OffsetOpName(), pxr::SdfValueTypeNames->Matrix4d);
				}
			}
			if (OffsetSpec)
			{
				// The valueless declaration has no samples; without the marker the clip manifest drops it.
				OffsetSpec->SetCustomData(ManifestOverrideMarker, pxr::VtValue(true));
			}

			const bool bSaved = OrderLayer->Save();
			UE_LOG(LogTheatreTakeOffset, Log, TEXT("Migrated %s to the offset op in %s (saved=%d)"),
				*UsdToUnreal::ConvertPath(Xformable.GetPath()), *UsdToUnreal::ConvertString(OrderLayer->GetIdentifier()), bSaved ? 1 : 0);
			return true;
		}

		/**
		 * Lead 2026-11-04 ("do all three"): a static prim's drag is authored as translate / orient / scale, like every other
		 * Theatre writer (add_asset, add_camera, set_prim_transform, takes), never the stock single matrix op. The stock
		 * write-back has just run (it also authors visibility); this rewrites the matrix it put on the edit target. The pose
		 * comes from the component's own FTransform (scale known, not factored out of the matrix); the TRS is accepted only if
		 * it recomposes to the stock matrix, else the matrix stays (today's behaviour) and a warning names the prim.
		 * Ops are authored at the default time, on the edit target, in each attribute's existing type.
		 */
		/**
		 * Whether the sequence's scene manifest (the value-clip manifest: everything a take / clip animates in some shot) lists
		 * any attribute of Prim. Such a prim keeps the stock matrix: the scene view composes it from MASTER's op order over the
		 * per-shot clip values, so re-listing its ops would drop a matrix animation, or revive stale translate / orient values a
		 * shot left in its clip (seen on cor sc_02 block_211 and sc_01 cam_01_establish). Found by walking up from the edit layer
		 * (master: one level; a shot's edits: five) - the same rule as convert_matrix_to_trs.py.
		 */
		bool IsInSceneManifest(const pxr::UsdPrim& Prim, const pxr::SdfLayerHandle& EditLayer)
		{
			if (!EditLayer)
			{
				return false;
			}
			FString Dir = FPaths::GetPath(UsdToUnreal::ConvertString(EditLayer->GetRealPath()));
			for (int32 Level = 0; Level < 6 && !Dir.IsEmpty(); ++Level)
			{
				TArray<FString> Found;
				IFileManager::Get().FindFiles(Found, *(Dir / TEXT("*_scene_manifest.usda")), /*Files*/ true, /*Directories*/ false);
				if (Found.Num() > 0)
				{
					const pxr::SdfLayerRefPtr Manifest = pxr::SdfLayer::FindOrOpen(UnrealToUsd::ConvertString(*(Dir / Found[0])).Get());
					const pxr::SdfPrimSpecHandle Spec = Manifest ? Manifest->GetPrimAtPath(Prim.GetPath()) : pxr::SdfPrimSpecHandle();
					return Spec && Spec->GetProperties().size() > 0;
				}
				Dir = FPaths::GetPath(Dir);
			}
			return false;
		}

		/**
		 * 2026-11-05: whether MASTER's own xformOpOrder for Prim names a matrix op (the per-shot offset excepted) - the same
		 * rule as theatre_py utils/xform_trs.lists_matrix on master (primlib/_take_trs_upgrade `master_was_matrix`). The
		 * scene view takes its op ORDER from master only, so only a master that serves a matrix needs the drag to stay a
		 * matrix; a master already serving translate / orient / scale is served correctly by a translate / orient / scale
		 * drag (no order changes, nothing dropped, nothing revived). Keeping a matrix there was harmful: master's T/O/S hid
		 * the drag from the scene view, and every Record then had to upgrade it (sc_05 sh002, three Records to read fresh).
		 * No master in the layer stack (not a Theatre sequence): true, i.e. the old manifest-only behaviour.
		 */
		bool MasterListsMatrix(const pxr::UsdPrim& Prim)
		{
			const pxr::SdfLayerHandleVector Layers = Prim.GetStage()->GetLayerStack(/*includeSessionLayers*/ false);
			TArray<FString> RealPaths;
			RealPaths.Reserve(static_cast<int32>(Layers.size()));
			for (const pxr::SdfLayerHandle& Layer : Layers)
			{
				RealPaths.Add(Layer ? FString(UTF8_TO_TCHAR(Layer->GetRealPath().c_str())) : FString());
			}
			const int32 MasterIndex = TheatreSceneFormat::FindSequenceMasterIndex(RealPaths);
			if (MasterIndex == INDEX_NONE)
			{
				return true;
			}
			const pxr::SdfPrimSpecHandle Spec = Layers[MasterIndex]->GetPrimAtPath(Prim.GetPath());
			const pxr::SdfAttributeSpecHandle Order = Spec ? Spec->GetAttributeAtPath(Prim.GetPath().AppendProperty(pxr::UsdGeomTokens->xformOpOrder)) : pxr::SdfAttributeSpecHandle();
			if (!Order || !Order->HasDefaultValue())
			{
				return false;
			}
			const pxr::VtValue Value = Order->GetDefaultValue();
			if (!Value.IsHolding<pxr::VtArray<pxr::TfToken>>())
			{
				return false;
			}
			static const std::string MatrixOp = "xformOp:transform";
			for (const pxr::TfToken& Op : Value.UncheckedGet<pxr::VtArray<pxr::TfToken>>())
			{
				if (Op != OffsetOpName() && Op.GetString().rfind(MatrixOp, 0) == 0)
				{
					return true;
				}
			}
			return false;
		}

		void RewriteStockMatrixAsTrs(const pxr::UsdPrim& Prim, const FTransform& RelativeTransform)
		{
			const pxr::UsdStageRefPtr Stage = Prim.GetStage();
			const FUsdStageInfo StageInfo(Stage);
			const pxr::GfMatrix4d M = UnrealToUsd::ConvertTransform(StageInfo, RelativeTransform);
			const FString PrimPath = UsdToUnreal::ConvertPath(Prim.GetPath());
			if (IsInSceneManifest(Prim, Stage->GetEditTarget().GetLayer()) && MasterListsMatrix(Prim))
			{
				UE_LOG(LogTheatreTakeOffset, Log, TEXT("Drag of %s kept as a matrix: a take / clip animates it in some shot (scene manifest)."), *PrimPath);
				return;
			}

			// UE scale indexed in the stage basis (Y-up swaps y / z; Z-up keeps the axes - the handedness flip is a reflection the
			// basis change cancels, so per-axis magnitudes and signs carry over).
			const FVector S3 = RelativeTransform.GetScale3D();
			const pxr::GfVec3d Scale = StageInfo.UpAxis == EUsdUpAxis::YAxis ? pxr::GfVec3d(S3.X, S3.Z, S3.Y) : pxr::GfVec3d(S3.X, S3.Y, S3.Z);
			if (FMath::Abs(Scale[0]) < 1e-12 || FMath::Abs(Scale[1]) < 1e-12 || FMath::Abs(Scale[2]) < 1e-12)
			{
				UE_LOG(LogTheatreTakeOffset, Warning, TEXT("Drag of %s kept as a matrix: a zero scale axis has no rotation to write."), *PrimPath);
				return;
			}

			// Row-vector convention: order [translate, orient, scale] composes local = S * R * T, so row i of M = s_i * R_i.
			pxr::GfMatrix4d R4(1.0);
			for (int32 Row = 0; Row < 3; ++Row)
			{
				for (int32 Col = 0; Col < 3; ++Col)
				{
					R4[Row][Col] = M[Row][Col] / Scale[Row];
				}
			}
			const pxr::GfQuatd Qd = R4.ExtractRotationQuat().GetNormalized();
			const pxr::GfQuatf Qf(static_cast<float>(Qd.GetReal()), pxr::GfVec3f(Qd.GetImaginary()));
			const pxr::GfVec3d T = M.ExtractTranslation();

			pxr::GfMatrix4d ScaleM(1.0), RotM(1.0);
			ScaleM.SetScale(Scale);
			RotM.SetRotate(pxr::GfQuatd(Qf.GetReal(), pxr::GfVec3d(Qf.GetImaginary())));
			pxr::GfMatrix4d Rebuilt = ScaleM * RotM;
			Rebuilt.SetTranslateOnly(T);
			double Worst = 0.0;
			for (int32 Row = 0; Row < 4; ++Row)
			{
				for (int32 Col = 0; Col < 4; ++Col)
				{
					Worst = FMath::Max(Worst, FMath::Abs(Rebuilt[Row][Col] - M[Row][Col]));
				}
			}
			// The rotation is a quatf (as every take writes it): ~1e-7 per entry, times the axis scale.
			const double MaxScale = FMath::Max3(FMath::Abs(Scale[0]), FMath::Abs(Scale[1]), FMath::Abs(Scale[2]));
			if (Worst > 1e-5 * FMath::Max(1.0, MaxScale))
			{
				UE_LOG(LogTheatreTakeOffset, Warning, TEXT("Drag of %s kept as a matrix: translate / orient / scale rebuild it only to %.3g."), *PrimPath, Worst);
				return;
			}

			const pxr::TfToken TranslateName("xformOp:translate");
			const pxr::TfToken OrientName("xformOp:orient");
			const pxr::TfToken ScaleName("xformOp:scale");
			auto SetVec3 = [&Prim](const pxr::TfToken& Name, const pxr::GfVec3d& V, const pxr::SdfValueTypeName& DefaultType) -> bool
			{
				pxr::UsdAttribute Attr = Prim.GetAttribute(Name);
				if (!Attr)
				{
					Attr = Prim.CreateAttribute(Name, DefaultType, /*custom*/ false);
				}
				if (Attr.GetTypeName() == pxr::SdfValueTypeNames->Float3)
				{
					return Attr.Set(pxr::GfVec3f(V));
				}
				return Attr.Set(V);
			};
			pxr::UsdAttribute OrientAttr = Prim.GetAttribute(OrientName);
			if (!OrientAttr)
			{
				OrientAttr = Prim.CreateAttribute(OrientName, pxr::SdfValueTypeNames->Quatf, /*custom*/ false);
			}
			const bool bOrient = OrientAttr.GetTypeName() == pxr::SdfValueTypeNames->Quatd ? OrientAttr.Set(Qd) : OrientAttr.Set(Qf);
			const bool bTranslate = SetVec3(TranslateName, T, pxr::SdfValueTypeNames->Double3);
			const bool bScale = SetVec3(ScaleName, Scale, pxr::SdfValueTypeNames->Float3);
			if (!bOrient || !bTranslate || !bScale)
			{
				UE_LOG(LogTheatreTakeOffset, Warning, TEXT("Drag of %s: translate / orient / scale could not be authored - kept as a matrix."), *PrimPath);
				return;
			}
			const pxr::UsdGeomXformable Xformable{Prim};
			pxr::VtTokenArray Order;
			Order.push_back(TranslateName);
			Order.push_back(OrientName);
			Order.push_back(ScaleName);
			Xformable.GetXformOpOrderAttr().Set(Order);

			// The stock matrix on the edit target is out of the order now: remove its spec so it cannot come back to life.
			const pxr::UsdEditTarget& Target = Stage->GetEditTarget();
			const pxr::SdfLayerHandle Layer = Target.GetLayer();
			const pxr::SdfPath SpecPath = Target.MapToSpecPath(Prim.GetPath());
			if (Layer)
			{
				const pxr::SdfPrimSpecHandle PrimSpec = Layer->GetPrimAtPath(SpecPath);
				const pxr::SdfAttributeSpecHandle MatrixSpec = Layer->GetAttributeAtPath(SpecPath.AppendProperty(pxr::TfToken("xformOp:transform")));
				if (PrimSpec && MatrixSpec)
				{
					PrimSpec->RemoveProperty(MatrixSpec);
				}
			}
		}

		bool HandleTransformWriteBack(AUsdStageActor& StageActor, USceneComponent& Component, const UE::FUsdPrim& InPrim, const FTransform& RelativeTransform)
		{
			FScopedUsdAllocs UsdAllocs;

			const pxr::UsdPrim Prim{InPrim};
			const pxr::UsdGeomXformable Xformable{Prim};
			if (!Xformable)
			{
				return false;
			}
			if (!Xformable.TransformMightBeTimeVarying())
			{
				// A gprim (Cube, Sphere, ...) folds its size attributes into the stock matrix, and the stock path then resets them
				// (AuthorIdentityTransformGprimAttributes runs only when this returns false): leave those to the stock path.
				if (Prim.IsA<pxr::UsdGeomGprim>())
				{
					return false;
				}
				// Cameras and lights stay on the stock path too (main agent 2026-11-04): selecting / previewing a camera fires
				// property-change events on its components, so this ran on CLICKS, not just drags - authoring ops into a shot layer
				// that had no spec for the camera re-created its prim (USD "addition of prim .../cameras/camera1") and every camera
				// actor was rebuilt, losing the preview CineCameras. Cameras are already translate / orient (add_camera); the
				// consistency fix is for placed assets (prp / chr / fol / env slots).
				if (Prim.IsA<pxr::UsdGeomCamera>() || Prim.HasAPI<pxr::UsdLuxLightAPI>())
				{
					return false;
				}
				// UNCHANGED -> AUTHOR NOTHING (2026-11-17), as the take branch below already does. The stock path re-authors the full
				// transform + visibility on ANY property event: an undo of a drag (PostEditUndo -> OnObjectPropertyChanged), a cancelled
				// drag, a details-panel commit of the same value. cor sc_05 sh001's edits gained the manny asset root's own transform
				// (rotateXYZ -90 / scale 0.01 re-expressed as translate / orient / scale + visibility) with nothing moved, and that stray
				// per-shot opinion is what leaked into the scene manifest.
				const pxr::UsdTimeCode StaticTime = pxr::UsdTimeCode::Default();
				pxr::GfMatrix4d CurrentLocal(1.0);
				bool bResetsStack = false;
				Xformable.GetLocalTransformation(&CurrentLocal, &bResetsStack, StaticTime);
				const pxr::GfMatrix4d Desired = UnrealToUsd::ConvertTransform(FUsdStageInfo(Prim.GetStage()), RelativeTransform);
				bool bTransformUnchanged = true;
				for (int32 Row = 0; Row < 4 && bTransformUnchanged; ++Row)
				{
					for (int32 Col = 0; Col < 4 && bTransformUnchanged; ++Col)
					{
						// Relative: entries span a 0.01 asset scale to km translations; a quatf orient rebuilds to ~1e-7.
						const double Tolerance = 1e-5 * FMath::Max(1.0, FMath::Abs(CurrentLocal[Row][Col]));
						bTransformUnchanged = FMath::Abs(Desired[Row][Col] - CurrentLocal[Row][Col]) <= Tolerance;
					}
				}

				// The token the stock path would write (USDPrimConversion.cpp ConvertSceneComponent, same tag rule).
				pxr::TfToken WantVisibility = pxr::UsdGeomTokens->inherited;
				if (Component.ComponentTags.Contains(UnrealIdentifiers::Invisible))
				{
					WantVisibility = pxr::UsdGeomTokens->invisible;
				}
				else if (!Component.ComponentTags.Contains(UnrealIdentifiers::Inherited) && Component.bHiddenInGame)
				{
					WantVisibility = pxr::UsdGeomTokens->invisible;
				}
				pxr::TfToken HaveVisibility = pxr::UsdGeomTokens->inherited;	 // the schema fallback when unauthored
				if (const pxr::UsdAttribute VisAttr = Xformable.GetVisibilityAttr())
				{
					VisAttr.Get(&HaveVisibility, StaticTime);
				}

				if (bTransformUnchanged)
				{
					if (WantVisibility != HaveVisibility)
					{
						Xformable.CreateVisibilityAttr().Set(WantVisibility);	 // a real visibility change: that, and nothing else
					}
					return true;	// no movement: no transform opinion, and the stock path must not run either
				}

				pxr::UsdPrim MutablePrim = Prim;
				UnrealToUsd::ConvertSceneComponent(Prim.GetStage(), &Component, MutablePrim);	 // stock: the matrix + visibility
				RewriteStockMatrixAsTrs(Prim, RelativeTransform);
				return true;
			}

			const pxr::UsdStageRefPtr Stage = Prim.GetStage();
			const pxr::UsdTimeCode Time(StageActor.GetTime());

			// From here on the stock path must NOT run (it would bake the take), so every exit returns true.
			if (AnyOpFromValueClips(Xformable, Time))
			{
				Refuse(Prim, TEXT("its animation plays from value clips (Shot Design). Enter the shot to nudge it."));
				return true;
			}

			const pxr::SdfLayerHandle EditLayer = Stage->GetEditTarget().GetLayer();
			FString Why;
			if (!EnsureOffsetInOrder(Xformable, EditLayer, Why))
			{
				Refuse(Prim, Why);
				return true;
			}

			// local = take * offset (offset outermost). Solve for the offset that puts the prim where it was
			// dragged at the current time, keeping the take's motion underneath.
			pxr::GfMatrix4d CurrentLocal(1.0);
			bool bResetsXformStack = false;
			Xformable.GetLocalTransformation(&CurrentLocal, &bResetsXformStack, Time);

			pxr::UsdAttribute OffsetAttr = Prim.GetAttribute(OffsetOpName());
			pxr::GfMatrix4d CurrentOffset(1.0);
			if (OffsetAttr)
			{
				OffsetAttr.Get(&CurrentOffset, Time);
			}

			const pxr::GfMatrix4d TakeLocal = CurrentLocal * CurrentOffset.GetInverse();
			const pxr::GfMatrix4d Desired = UnrealToUsd::ConvertTransform(FUsdStageInfo(Stage), RelativeTransform);
			const pxr::GfMatrix4d NewOffset = TakeLocal.GetInverse() * Desired;

			bool bUnchanged = true;
			for (int32 Row = 0; Row < 4 && bUnchanged; ++Row)
			{
				for (int32 Col = 0; Col < 4 && bUnchanged; ++Col)
				{
					bUnchanged = FMath::Abs(NewOffset[Row][Col] - CurrentOffset[Row][Col]) <= UnchangedTolerance;
				}
			}
			if (bUnchanged)
			{
				return true;	// a non-transform edit, or no movement: nothing to author, and no bake
			}

			// ONE time sample in the edit target, never a default (see the header). Clear first so a nudge
			// replaces the previous one instead of adding a second sample.
			if (!OffsetAttr)
			{
				OffsetAttr = Prim.CreateAttribute(OffsetOpName(), pxr::SdfValueTypeNames->Matrix4d, /*custom*/ false);
			}
			OffsetAttr.Clear();
			OffsetAttr.Set(NewOffset, Time);
			return true;
		}
	}	 // namespace

	void Register()
	{
		AUsdStageActor::TransformWriteBackOverride.BindStatic(&HandleTransformWriteBack);
	}

	void Unregister()
	{
		AUsdStageActor::TransformWriteBackOverride.Unbind();
	}
}	 // namespace TheatreTakeOffsetWriteBack

#else	 // USE_USD_SDK

namespace TheatreTakeOffsetWriteBack
{
	void Register()
	{
	}

	void Unregister()
	{
	}
}

#endif	  // USE_USD_SDK
