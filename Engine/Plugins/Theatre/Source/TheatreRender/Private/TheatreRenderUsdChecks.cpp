// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreRenderUsdChecks.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "UsdWrappers/UsdStage.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/gf/interval.h"
#include "pxr/usd/sdf/attributeSpec.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/primSpec.h"
#include "pxr/usd/usd/attribute.h"
#include "pxr/usd/usd/prim.h"
#include "pxr/usd/usd/stage.h"
#include "pxr/usd/usd/timeCode.h"
#include "pxr/usd/usdGeom/camera.h"
#include "USDIncludesEnd.h"
#endif	  // USE_USD_SDK

#if USE_USD_SDK

namespace
{
	std::string ToUtf8(const FString& Value)
	{
		return std::string(TCHAR_TO_UTF8(*Value));
	}

	/** True when Attr takes more than one distinct value at its time samples inside [First, Last] (or vs the value at First). */
	bool VariesInWindow(const pxr::UsdAttribute& Attr, double First, double Last, double ValueAtFirst)
	{
		std::vector<double> Times;
		if (!Attr.GetTimeSamplesInInterval(pxr::GfInterval(First, Last), &Times))
		{
			return false;
		}
		for (const double Time : Times)
		{
			float Value = 0.f;
			if (Attr.Get(&Value, pxr::UsdTimeCode(Time)) && static_cast<double>(Value) != ValueAtFirst)
			{
				return true;
			}
		}
		return false;
	}
}

bool TheatreRender::ReadCameraFilmback(const UE::FUsdStage& InStage, const FString& InCameraPrimPath,
	const FTheatreRenderFrameRange& InStageRange, FCameraFilmback& OutFilmback, FString& OutError)
{
	OutFilmback = FCameraFilmback();
	// Explicit: copy-initialization is ambiguous between the wrapper's two conversion operators (UsdStage.h:63, :65).
	const pxr::UsdStageRefPtr& Stage = static_cast<const pxr::UsdStageRefPtr&>(InStage);
	if (!Stage)
	{
		OutError = TEXT("no open stage");
		return false;
	}
	if (!pxr::SdfPath::IsValidPathString(ToUtf8(InCameraPrimPath)))
	{
		OutError = FString::Printf(TEXT("'%s' is not a valid prim path"), *InCameraPrimPath);
		return false;
	}
	const pxr::UsdGeomCamera Camera(Stage->GetPrimAtPath(pxr::SdfPath(ToUtf8(InCameraPrimPath))));
	if (!Camera)
	{
		OutError = FString::Printf(TEXT("'%s' is not a UsdGeomCamera on the scene stage"), *InCameraPrimPath);
		return false;
	}

	const pxr::UsdAttribute Horizontal = Camera.GetHorizontalApertureAttr();
	const pxr::UsdAttribute Vertical = Camera.GetVerticalApertureAttr();
	OutFilmback.bAuthored = Horizontal.HasAuthoredValue() || Vertical.HasAuthoredValue();

	const pxr::UsdTimeCode First(static_cast<double>(InStageRange.First));
	float H = 0.f;
	float V = 0.f;
	Horizontal.Get(&H, First);
	Vertical.Get(&V, First);
	OutFilmback.HorizontalAperture = H;
	OutFilmback.VerticalAperture = V;
	OutFilmback.bTimeVarying = VariesInWindow(Horizontal, InStageRange.First, InStageRange.Last, H)
		|| VariesInWindow(Vertical, InStageRange.First, InStageRange.Last, V);
	return true;
}

bool TheatreRender::IsCameraOnStage(const FString& InRootLayerPath, const FString& InPrimPath, FString& OutError)
{
	if (!FPaths::FileExists(InRootLayerPath))
	{
		OutError = FString::Printf(TEXT("'%s' does not exist"), *InRootLayerPath);
		return false;
	}
	if (!pxr::SdfPath::IsValidPathString(ToUtf8(InPrimPath)))
	{
		OutError = FString::Printf(TEXT("'%s' is not a valid prim path"), *InPrimPath);
		return false;
	}
	// LoadNone: compose the layer stack only; no payloads, so no assets load.
	const pxr::UsdStageRefPtr Stage = pxr::UsdStage::Open(ToUtf8(InRootLayerPath), pxr::UsdStage::LoadNone);
	if (!Stage)
	{
		OutError = FString::Printf(TEXT("cannot open '%s'"), *InRootLayerPath);
		return false;
	}
	if (!pxr::UsdGeomCamera(Stage->GetPrimAtPath(pxr::SdfPath(ToUtf8(InPrimPath)))))
	{
		OutError = FString::Printf(TEXT("'%s' is not a UsdGeomCamera on '%s'"), *InPrimPath, *InRootLayerPath);
		return false;
	}
	return true;
}

bool TheatreRender::LayerHasTimeSamplesOnPrim(const FString& InLayerPath, const FString& InPrimPath, FString& OutError)
{
	if (!FPaths::FileExists(InLayerPath))
	{
		OutError = FString::Printf(TEXT("'%s' does not exist"), *InLayerPath);
		return false;
	}
	// FindOrOpen: clip layers are already open in the lead's session (scene mode composes them), so this is free there.
	const pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::FindOrOpen(ToUtf8(InLayerPath));
	if (!Layer)
	{
		OutError = FString::Printf(TEXT("cannot open '%s'"), *InLayerPath);
		return false;
	}
	const pxr::SdfPrimSpecHandle Prim = pxr::SdfPath::IsValidPathString(ToUtf8(InPrimPath))
		? Layer->GetPrimAtPath(pxr::SdfPath(ToUtf8(InPrimPath))) : pxr::SdfPrimSpecHandle();
	if (!Prim)
	{
		OutError = FString::Printf(TEXT("'%s' authors nothing at '%s'"), *InLayerPath, *InPrimPath);
		return false;
	}
	for (const pxr::SdfAttributeSpecHandle& Attribute : Prim->GetAttributes())
	{
		if (Layer->GetNumTimeSamplesForPath(Attribute->GetPath()) > 0)
		{
			return true;
		}
	}
	OutError = FString::Printf(TEXT("'%s' authors no time samples on '%s' (the active-camera bake did not happen)"), *InLayerPath, *InPrimPath);
	return false;
}

bool TheatreRender::LiveLayerDiffersFromDiskBeyondSubLayers(const FString& InLayerIdentifier, bool& bOutDiffers, FString& OutError)
{
	bOutDiffers = false;
	const pxr::SdfLayerHandle Live = pxr::SdfLayer::Find(ToUtf8(InLayerIdentifier));
	if (!Live || !Live->IsDirty())
	{
		return true;   // not open, or nothing unsaved
	}
	const std::string RealPath = Live->GetRealPath();
	const pxr::SdfLayerRefPtr Disk = RealPath.empty() ? pxr::SdfLayerRefPtr() : pxr::SdfLayer::OpenAsAnonymous(RealPath);
	if (!Disk)
	{
		OutError = FString::Printf(TEXT("cannot read '%s' from disk to compare"), *InLayerIdentifier);
		return false;
	}

	// A copy of the live content with the DISK's sublayer list, serialized the same way as the disk copy.
	const pxr::SdfLayerRefPtr Copy = pxr::SdfLayer::CreateAnonymous(".usda");
	Copy->TransferContent(Live);
	Copy->SetSubLayerPaths(Disk->GetSubLayerPaths());
	for (size_t Index = 0; Index < Disk->GetNumSubLayerPaths(); ++Index)
	{
		Copy->SetSubLayerOffset(Disk->GetSubLayerOffset(static_cast<int>(Index)), static_cast<int>(Index));
	}
	std::string LiveText;
	std::string DiskText;
	if (!Copy->ExportToString(&LiveText) || !Disk->ExportToString(&DiskText))
	{
		OutError = FString::Printf(TEXT("cannot serialize '%s' to compare"), *InLayerIdentifier);
		return false;
	}
	bOutDiffers = LiveText != DiskText;
	return true;
}

bool TheatreRender::CountColourTags(const UE::FUsdStage& InStage, FColourTagCensus& OutCensus, FString& OutError)
{
	OutCensus = FColourTagCensus();
	const pxr::UsdStageRefPtr Stage{InStage};
	if (!Stage)
	{
		OutError = TEXT("no stage");
		return false;
	}
	const pxr::UsdPrim World = Stage->GetPrimAtPath(pxr::SdfPath("/world"));
	if (!World)
	{
		return true;
	}
	const pxr::TfToken TagAttr("theatre:tagColor");
	for (const pxr::UsdPrim& Scope : World.GetChildren())
	{
		for (const pxr::UsdPrim& Folder : Scope.GetChildren())
		{
			const std::string& Kind = Folder.GetName().GetString();
			if (Kind != "chr" && Kind != "prp" && Kind != "env")
			{
				continue;
			}
			for (const pxr::UsdPrim& Slot : Folder.GetChildren())
			{
				++OutCensus.NumSlots;
				std::string Key;
				const pxr::UsdAttribute Attr = Slot.GetAttribute(TagAttr);
				if (!Attr || !Attr.Get(&Key) || Key.empty())
				{
					OutCensus.Untagged.Add(UTF8_TO_TCHAR(Slot.GetPath().GetString().c_str()));
				}
				else
				{
					OutCensus.Tagged.Emplace(UTF8_TO_TCHAR(Slot.GetPath().GetString().c_str()), UTF8_TO_TCHAR(Key.c_str()));
				}
			}
		}
	}
	return true;
}

#else	  // USE_USD_SDK

bool TheatreRender::CountColourTags(const UE::FUsdStage&, FColourTagCensus&, FString& OutError)
{
	OutError = TEXT("built without the USD SDK");
	return false;
}

bool TheatreRender::ReadCameraFilmback(const UE::FUsdStage&, const FString&, const FTheatreRenderFrameRange&, FCameraFilmback&, FString& OutError)
{
	OutError = TEXT("built without the USD SDK");
	return false;
}

bool TheatreRender::IsCameraOnStage(const FString&, const FString&, FString& OutError)
{
	OutError = TEXT("built without the USD SDK");
	return false;
}

bool TheatreRender::LayerHasTimeSamplesOnPrim(const FString&, const FString&, FString& OutError)
{
	OutError = TEXT("built without the USD SDK");
	return false;
}

bool TheatreRender::LiveLayerDiffersFromDiskBeyondSubLayers(const FString&, bool&, FString& OutError)
{
	OutError = TEXT("built without the USD SDK");
	return false;
}

#endif	  // USE_USD_SDK

bool TheatreRender::ClaimVersionDir(const FString& InRenderDir, const FString& InRenderId, FString& OutVersionDir, FString& OutError)
{
	IFileManager& Files = IFileManager::Get();
	if (!Files.MakeDirectory(*InRenderDir, /*Tree*/ true))
	{
		OutError = FString::Printf(TEXT("cannot create '%s'"), *InRenderDir);
		return false;
	}

	// 1. N = 1 + max(existing ^v\d{3,}$). Anything else (including .claim-*) is ignored.
	int32 MaxVersion = 0;
	Files.IterateDirectory(*InRenderDir, [&MaxVersion](const TCHAR* Path, bool bIsDirectory)
	{
		const FString Name = FPaths::GetCleanFilename(Path);
		if (bIsDirectory && Name.Len() >= 4 && Name[0] == TEXT('v'))
		{
			const FString Digits = Name.RightChop(1);
			bool bAllDigits = true;
			for (const TCHAR Char : Digits)
			{
				bAllDigits &= FChar::IsDigit(Char);
			}
			if (bAllDigits)
			{
				MaxVersion = FMath::Max(MaxVersion, FCString::Atoi(*Digits));
			}
		}
		return true;
	});

	// 2. A staging dir that is ours alone.
	const FString Claim = FPaths::Combine(InRenderDir, FString::Printf(TEXT(".claim-%s"), *InRenderId));
	if (!Files.MakeDirectory(*Claim, /*Tree*/ false))
	{
		OutError = FString::Printf(TEXT("cannot create claim dir '%s'"), *Claim);
		return false;
	}

	// 3. Rename onto v{N}; MoveFileW refuses an existing target (ADR 59, proven by S1b), so a collision means "taken".
	IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
	for (int32 Attempt = 0, Version = MaxVersion + 1; Attempt < 100; ++Attempt, ++Version)
	{
		const FString Target = FPaths::Combine(InRenderDir, FString::Printf(TEXT("v%03d"), Version));
		if (!Platform.DirectoryExists(*Target) && Platform.MoveFile(*Target, *Claim))
		{
			OutVersionDir = Target;
			return true;
		}
	}
	Files.DeleteDirectory(*Claim, /*RequireExists*/ false, /*Tree*/ false);   // our own empty staging dir
	OutError = FString::Printf(TEXT("could not claim a version in '%s' after 100 attempts"), *InRenderDir);
	return false;
}
