// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreClipWindows.h"

#include "Misc/Paths.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/gf/vec2d.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/vt/array.h"
#include "pxr/base/vt/dictionary.h"
#include "pxr/base/vt/value.h"
#include "pxr/usd/sdf/assetPath.h"
#include "pxr/usd/sdf/layer.h"
#include "pxr/usd/sdf/path.h"
#include "pxr/usd/sdf/primSpec.h"
#include "USDIncludesEnd.h"
#endif	  // USE_USD_SDK

namespace
{
	FString NormalizeAbsolute(const FString& BaseDir, const FString& Path)
	{
		FString Full = FPaths::IsRelative(Path) ? FPaths::ConvertRelativePathToFull(BaseDir, Path) : FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Full);
		FPaths::CollapseRelativeDirectories(Full);
		return Full;
	}

	/** {shot} from .../{shot}/clip/{seq}_{shot}_clip.usda. */
	FString ShotNameFromClipPath(const FString& AssetPath)
	{
		const FString ClipDir = FPaths::GetPath(AssetPath);           // ./sh001/clip
		return FPaths::GetCleanFilename(FPaths::GetPath(ClipDir));    // sh001
	}

	FString DescribeWindow(const FTheatreClipWindow& Window)
	{
		return FString::Printf(TEXT("%s [%d, %d]"), *Window.ShotName, Window.StageRange.First, Window.StageRange.Last);
	}

	bool IsIntegral(double Value)
	{
		return FMath::IsFinite(Value) && Value == FMath::FloorToDouble(Value)
			&& Value >= static_cast<double>(MIN_int32) && Value <= static_cast<double>(MAX_int32);
	}
}

#if USE_USD_SDK

namespace
{
	std::string ToStd(const FString& Value)
	{
		return std::string(TCHAR_TO_UTF8(*Value));
	}

	template <typename T>
	bool GetDictValue(const pxr::VtDictionary& Dict, const char* Key, T& Out)
	{
		const pxr::VtDictionary::const_iterator It = Dict.find(Key);
		if (It == Dict.end() || !It->second.IsHolding<T>())
		{
			return false;
		}
		Out = It->second.UncheckedGet<T>();
		return true;
	}
}

bool TheatreRender::ReadClipWindows(const FString& ClipsLayerPath, const FString& ClipPrimPath, const FString& ClipSet,
	TArray<FTheatreClipWindow>& OutWindows, TArray<FString>& OutErrors)
{
	OutWindows.Reset();
	const int32 ErrorsBefore = OutErrors.Num();
	auto Fail = [&OutErrors, &ClipsLayerPath](const FString& Message)
	{
		OutErrors.Add(FString::Printf(TEXT("%s: %s"), *ClipsLayerPath, *Message));
	};

	// Saved state only. An in-process dirty copy means what is on disk is not what the user sees.
	if (const pxr::SdfLayerHandle Live = pxr::SdfLayer::Find(ToStd(ClipsLayerPath)))
	{
		if (Live->IsDirty())
		{
			Fail(TEXT("the layer has unsaved edits in this process; save it before rendering (preflight V4)"));
			return false;
		}
	}

	if (!FPaths::FileExists(ClipsLayerPath))
	{
		Fail(TEXT("the clips layer does not exist"));
		return false;
	}
	const pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::OpenAsAnonymous(ToStd(ClipsLayerPath));
	if (!Layer)
	{
		Fail(TEXT("cannot open the clips layer"));
		return false;
	}
	if (!pxr::SdfPath::IsValidPathString(ToStd(ClipPrimPath)))
	{
		Fail(FString::Printf(TEXT("'%s' is not a valid prim path"), *ClipPrimPath));
		return false;
	}
	const pxr::SdfPrimSpecHandle Prim = Layer->GetPrimAtPath(pxr::SdfPath(ToStd(ClipPrimPath)));
	if (!Prim)
	{
		Fail(FString::Printf(TEXT("no prim spec at '%s'"), *ClipPrimPath));
		return false;
	}

	const pxr::TfToken ClipsKey("clips");   // UsdTokens->clips; spelled out to keep this file Sdf-only
	const pxr::VtValue ClipsValue = Prim->HasInfo(ClipsKey) ? Prim->GetInfo(ClipsKey) : pxr::VtValue();
	if (!ClipsValue.IsHolding<pxr::VtDictionary>())
	{
		Fail(FString::Printf(TEXT("'%s' authors no clips metadata"), *ClipPrimPath));
		return false;
	}
	pxr::VtDictionary Set;
	if (!GetDictValue(ClipsValue.UncheckedGet<pxr::VtDictionary>(), TCHAR_TO_UTF8(*ClipSet), Set))
	{
		Fail(FString::Printf(TEXT("'%s' has no clip set '%s'"), *ClipPrimPath, *ClipSet));
		return false;
	}

	// Usd.ClipsAPI info keys (UsdClipsAPIInfoKeys).
	pxr::VtArray<pxr::GfVec2d> Active;
	pxr::VtArray<pxr::SdfAssetPath> AssetPaths;
	pxr::VtArray<pxr::GfVec2d> Times;
	if (!GetDictValue(Set, "active", Active))
	{
		Fail(FString::Printf(TEXT("clip set '%s' has no double2[] active"), *ClipSet));
	}
	if (!GetDictValue(Set, "assetPaths", AssetPaths))
	{
		Fail(FString::Printf(TEXT("clip set '%s' has no asset[] assetPaths"), *ClipSet));
	}
	if (!GetDictValue(Set, "times", Times))
	{
		Fail(FString::Printf(TEXT("clip set '%s' has no double2[] times"), *ClipSet));
	}
	if (OutErrors.Num() != ErrorsBefore)
	{
		return false;
	}

	const FString LayerDir = FPaths::GetPath(ClipsLayerPath);
	const int32 NumAssets = static_cast<int32>(AssetPaths.size());

	// active: integral, strictly increasing stage times; each assetPaths index exactly once.
	TArray<bool> IndexSeen;
	IndexSeen.Init(false, NumAssets);
	for (size_t J = 0; J < Active.size(); ++J)
	{
		const double Stage = Active[J][0];
		const double Clip = Active[J][1];
		if (!IsIntegral(Stage) || !IsIntegral(Clip))
		{
			Fail(FString::Printf(TEXT("active[%d] = (%g, %g) is not integral"), (int32)J, Stage, Clip));
			continue;
		}
		if (J > 0 && Stage <= Active[J - 1][0])
		{
			Fail(FString::Printf(TEXT("active[%d] stage time %g does not increase"), (int32)J, Stage));
		}
		const int32 Index = static_cast<int32>(Clip);
		if (Index < 0 || Index >= NumAssets)
		{
			Fail(FString::Printf(TEXT("active[%d] index %d is outside assetPaths (%d entries)"), (int32)J, Index, NumAssets));
			continue;
		}
		if (IndexSeen[Index])
		{
			Fail(FString::Printf(TEXT("assetPaths[%d] is active more than once"), Index));
		}
		IndexSeen[Index] = true;
	}
	for (int32 Index = 0; Index < NumAssets; ++Index)
	{
		if (!IndexSeen[Index])
		{
			Fail(FString::Printf(TEXT("assetPaths[%d] '%s' is never active"), Index, UTF8_TO_TCHAR(AssetPaths[Index].GetAssetPath().c_str())));
		}
	}

	// times: integral pairs, strictly increasing stage times (a repeated boundary is not a valid layout).
	for (size_t T = 0; T < Times.size(); ++T)
	{
		if (!IsIntegral(Times[T][0]) || !IsIntegral(Times[T][1]))
		{
			Fail(FString::Printf(TEXT("times[%d] = (%g, %g) is not integral (a fractional shot end is refused, not rounded)"),
				(int32)T, Times[T][0], Times[T][1]));
		}
		if (T > 0 && Times[T][0] <= Times[T - 1][0])
		{
			Fail(FString::Printf(TEXT("times[%d] stage time %g does not increase"), (int32)T, Times[T][0]));
		}
	}
	if (OutErrors.Num() != ErrorsBefore)
	{
		return false;
	}

	// Windows: [active_j, active_{j+1}) holds exactly the two pairs (start, localStart), (end, localEnd).
	int32 TimesConsumed = 0;
	for (size_t J = 0; J < Active.size(); ++J)
	{
		const int32 Index = static_cast<int32>(Active[J][1]);
		const double Start = Active[J][0];
		const bool bHasNext = J + 1 < Active.size();
		const double Next = bHasNext ? Active[J + 1][0] : 0.0;

		FTheatreClipWindow Window;
		Window.Index = Index;
		Window.AssetPath = UTF8_TO_TCHAR(AssetPaths[Index].GetAssetPath().c_str());
		Window.ResolvedAssetPath = NormalizeAbsolute(LayerDir, Window.AssetPath);
		Window.ShotName = ShotNameFromClipPath(Window.AssetPath);
		const FString Who = FString::Printf(TEXT("clip '%s'"), *Window.AssetPath);

		TArray<pxr::GfVec2d> Pairs;
		for (const pxr::GfVec2d& Pair : Times)
		{
			if (Pair[0] >= Start && (!bHasNext || Pair[0] < Next))
			{
				Pairs.Add(Pair);
			}
		}
		TimesConsumed += Pairs.Num();

		if (Pairs.Num() != 2)
		{
			Fail(FString::Printf(TEXT("%s: its window holds %d times pairs; v1 needs exactly 2 (start and end)"), *Who, Pairs.Num()));
			continue;
		}
		if (Pairs[0][0] != Start)
		{
			Fail(FString::Printf(TEXT("%s: first times pair is at stage %g, not at its active time %g"), *Who, Pairs[0][0], Start));
			continue;
		}
		const double End = Pairs[1][0];
		if (Pairs[1][1] - Pairs[0][1] != End - Start)
		{
			Fail(FString::Printf(TEXT("%s: slope is not 1 (stage %g..%g maps to local %g..%g)"), *Who, Start, End, Pairs[0][1], Pairs[1][1]));
			continue;
		}
		if (bHasNext && End + 1.0 != Next)
		{
			Fail(FString::Printf(TEXT("%s: ends at stage %g but the next clip starts at %g; windows must be contiguous (next = end + 1)"),
				*Who, End, Next));
			continue;
		}

		Window.StageRange.First = static_cast<int32>(Start);
		Window.StageRange.Last = static_cast<int32>(End);
		Window.LocalRange.First = static_cast<int32>(Pairs[0][1]);
		Window.LocalRange.Last = static_cast<int32>(Pairs[1][1]);
		OutWindows.Add(MoveTemp(Window));
	}
	if (TimesConsumed != static_cast<int32>(Times.size()))
	{
		Fail(FString::Printf(TEXT("%d times pair(s) fall before the first active time"), static_cast<int32>(Times.size()) - TimesConsumed));
	}

	if (OutErrors.Num() != ErrorsBefore)
	{
		OutWindows.Reset();
		return false;
	}
	return true;
}

bool TheatreRender::ReadLayerTimeRates(const FString& LayerPath, double& OutTimeCodesPerSecond, double& OutFramesPerSecond, FString& OutError)
{
	if (!FPaths::FileExists(LayerPath))
	{
		OutError = FString::Printf(TEXT("%s: the layer does not exist"), *LayerPath);
		return false;
	}
	const pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::OpenAsAnonymous(ToStd(LayerPath), /*metadataOnly*/ true);
	if (!Layer)
	{
		OutError = FString::Printf(TEXT("%s: cannot open the layer"), *LayerPath);
		return false;
	}
	OutTimeCodesPerSecond = Layer->GetTimeCodesPerSecond();
	OutFramesPerSecond = Layer->GetFramesPerSecond();
	return true;
}

#else	  // USE_USD_SDK

bool TheatreRender::ReadClipWindows(const FString& ClipsLayerPath, const FString&, const FString&, TArray<FTheatreClipWindow>& OutWindows,
	TArray<FString>& OutErrors)
{
	OutWindows.Reset();
	OutErrors.Add(FString::Printf(TEXT("%s: built without the USD SDK"), *ClipsLayerPath));
	return false;
}

bool TheatreRender::ReadLayerTimeRates(const FString& LayerPath, double&, double&, FString& OutError)
{
	OutError = FString::Printf(TEXT("%s: built without the USD SDK"), *LayerPath);
	return false;
}

#endif	  // USE_USD_SDK

const FTheatreClipWindow* TheatreRender::FindClipWindowByResolvedPath(const TArray<FTheatreClipWindow>& Windows, const FString& AbsoluteClipPath)
{
	const FString Wanted = NormalizeAbsolute(FString(), AbsoluteClipPath);
	return Windows.FindByPredicate([&Wanted](const FTheatreClipWindow& Window)
	{
		return Window.ResolvedAssetPath.Equals(Wanted, ESearchCase::IgnoreCase);
	});
}

bool TheatreRender::ValidateShotWindowRange(const TArray<FTheatreClipWindow>& Windows, const FTheatreRenderFrameRange& Requested, FString& OutError)
{
	if (Windows.ContainsByPredicate([&Requested](const FTheatreClipWindow& Window) { return Window.StageRange == Requested; }))
	{
		return true;
	}

	FString Touched;
	for (const FTheatreClipWindow& Window : Windows)
	{
		if (Window.StageRange.First <= Requested.Last && Requested.First <= Window.StageRange.Last)
		{
			Touched += Touched.IsEmpty() ? DescribeWindow(Window) : TEXT(", ") + DescribeWindow(Window);
		}
	}
	OutError = FString::Printf(TEXT("range [%d, %d] is not exactly one shot's clip window (renders are shot-wise only); it touches %s"),
		Requested.First, Requested.Last, Touched.IsEmpty() ? TEXT("no shot") : *Touched);
	return false;
}

bool TheatreRender::CheckShotAgainstWindows(const FTheatreRenderManifestShot& Shot, const TArray<FTheatreClipWindow>& Windows, FString& OutError)
{
	const FTheatreClipWindow* Window = Windows.FindByPredicate([&Shot](const FTheatreClipWindow& Candidate)
	{
		return Candidate.AssetPath == Shot.Clip.AssetPath;
	});
	if (!Window)
	{
		OutError = FString::Printf(TEXT("shot '%s': clip '%s' is not in the clip set"), *Shot.Name, *Shot.Clip.AssetPath);
		return false;
	}
	if (Window->Index != Shot.Clip.Index || !(Window->StageRange == Shot.StageRange) || !(Window->LocalRange == Shot.LocalRange))
	{
		OutError = FString::Printf(
			TEXT("shot '%s': manifest says index %d stage [%d, %d] local [%d, %d], the clips layer says index %d stage [%d, %d] local [%d, %d]"),
			*Shot.Name, Shot.Clip.Index, Shot.StageRange.First, Shot.StageRange.Last, Shot.LocalRange.First, Shot.LocalRange.Last,
			Window->Index, Window->StageRange.First, Window->StageRange.Last, Window->LocalRange.First, Window->LocalRange.Last);
		return false;
	}
	return ValidateShotWindowRange(Windows, Shot.StageRange, OutError);
}
