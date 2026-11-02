// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreTakeOffsetWriteBack.h"

#if USE_USD_SDK

#include "Components/SceneComponent.h"
#include "Framework/Notifications/NotificationManager.h"
#include "USDMemory.h"
#include "USDStageActor.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/UsdPrim.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "USDIncludesStart.h"
#include "pxr/base/gf/matrix4d.h"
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

		bool HandleTransformWriteBack(AUsdStageActor& StageActor, USceneComponent& Component, const UE::FUsdPrim& InPrim, const FTransform& RelativeTransform)
		{
			FScopedUsdAllocs UsdAllocs;

			const pxr::UsdPrim Prim{InPrim};
			const pxr::UsdGeomXformable Xformable{Prim};
			if (!Xformable || !Xformable.TransformMightBeTimeVarying())
			{
				return false;	 // static prim: the stock write-back is correct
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
