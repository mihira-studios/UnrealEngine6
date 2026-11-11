// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMocapUtils.h"

#include "TheatreStatics.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <dxgi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace TheatreMocap
{
	FGpuInfo QueryGpu()
	{
		FGpuInfo Best;
#if PLATFORM_WINDOWS
		IDXGIFactory1* Factory = nullptr;
		if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&Factory))) || !Factory)
		{
			return Best;
		}
		IDXGIAdapter1* Adapter = nullptr;
		for (UINT Index = 0; Factory->EnumAdapters1(Index, &Adapter) != DXGI_ERROR_NOT_FOUND; ++Index)
		{
			DXGI_ADAPTER_DESC1 Desc;
			if (SUCCEEDED(Adapter->GetDesc1(&Desc)))
			{
				const bool bSoftware = (Desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
				const bool bIntel = Desc.VendorId == 0x8086;
				const double GB = static_cast<double>(Desc.DedicatedVideoMemory) / (1024.0 * 1024.0 * 1024.0);
				if (!bSoftware && !bIntel && GB > Best.DedicatedGB)
				{
					Best.bFound = true;
					Best.Name = FString(Desc.Description).TrimStartAndEnd();
					Best.DedicatedGB = GB;
				}
			}
			Adapter->Release();
		}
		Factory->Release();
#endif
		return Best;
	}

	bool IsGpuBigEnough(const FGpuInfo& Gpu)
	{
		// A 12 GB card reports ~11.99 GiB dedicated (RTX 4080 Laptop); 11.5 keeps it in and keeps 8-10 GB cards out.
		return Gpu.bFound && Gpu.DedicatedGB >= MinGpuGB - 0.5;
	}

	double QueryFreeMemoryGB(double* OutLimitGB)
	{
#if PLATFORM_WINDOWS
		MEMORYSTATUSEX Status;
		Status.dwLength = sizeof(Status);
		if (GlobalMemoryStatusEx(&Status))
		{
			if (OutLimitGB)
			{
				*OutLimitGB = static_cast<double>(Status.ullTotalPageFile) / (1024.0 * 1024.0 * 1024.0);
			}
			return static_cast<double>(Status.ullAvailPageFile) / (1024.0 * 1024.0 * 1024.0);
		}
#endif
		const FPlatformMemoryStats Stats = FPlatformMemory::GetStats();
		if (OutLimitGB)
		{
			*OutLimitGB = static_cast<double>(Stats.TotalPhysical) / (1024.0 * 1024.0 * 1024.0);
		}
		return static_cast<double>(Stats.AvailablePhysical) / (1024.0 * 1024.0 * 1024.0);
	}

	FString ShotRootFromLayout(const FString& LayoutLayerPath)
	{
		// <shot_root>/lay/layout/<ver>/<file>: the shot root is the file's 4th ancestor (as theatre_py's _layout_path_parts).
		FString Dir = FPaths::GetPath(FPaths::ConvertRelativePathToFull(LayoutLayerPath));
		for (int32 Up = 0; Up < 3; ++Up)
		{
			Dir = FPaths::GetPath(Dir);
		}
		return Dir;
	}

	FString FilePrefixFromLayout(const FString& LayoutLayerPath)
	{
		const FString Base = FPaths::GetBaseFilename(LayoutLayerPath);
		const int32 Lay = Base.Find(TEXT("_lay_"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
		return Lay != INDEX_NONE ? Base.Left(Lay) : Base;
	}

	FString PredictNextTakeName(const FString& LayoutLayerPath)
	{
		const FString TakesDir = FPaths::Combine(ShotRootFromLayout(LayoutLayerPath), TEXT("takes"), TEXT("mocap"));
		TArray<FString> Dirs;
		IFileManager::Get().FindFiles(Dirs, *FPaths::Combine(TakesDir, TEXT("*")), /*Files*/ false, /*Directories*/ true);
		int32 Highest = 0;
		static const FRegexPattern Pattern(TEXT("^mocap_v(\\d+)$"));
		for (const FString& Dir : Dirs)
		{
			FRegexMatcher Matcher(Pattern, Dir.ToLower());
			if (Matcher.FindNext())
			{
				Highest = FMath::Max(Highest, FCString::Atoi(*Matcher.GetCaptureGroup(1)));
			}
		}
		return FString::Printf(TEXT("mocap_v%03d"), Highest + 1);
	}

	FString DisplayTakeName(const FString& TakeName)
	{
		FString Out = TakeName;
		Out.ReplaceInline(TEXT("mocap_"), TEXT("Mocap "));
		return Out;
	}

	FString FormatDurationLong(double Seconds)
	{
		const int32 Whole = FMath::Max(0, FMath::RoundToInt32(Seconds));
		if (Whole < 60)
		{
			return FString::Printf(TEXT("%d s"), Whole);
		}
		return Whole % 60 == 0
			? FString::Printf(TEXT("%d min"), Whole / 60)
			: FString::Printf(TEXT("%d min %d s"), Whole / 60, Whole % 60);
	}

	FString FormatClock(double Seconds)
	{
		const int32 Whole = FMath::Max(0, FMath::FloorToInt32(Seconds));
		return FString::Printf(TEXT("%d:%02d"), Whole / 60, Whole % 60);
	}

	bool CallPython(const FString& Cmd, const TSharedRef<FJsonObject>& Kwargs, TSharedPtr<FJsonValue>& OutResult, FString& OutError)
	{
		const FString ResultPath = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("TheatreMocap"),
			FString::Printf(TEXT("%s_%s.json"), *Cmd.Replace(TEXT("."), TEXT("_")), *FGuid::NewGuid().ToString(EGuidFormats::Short)));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(ResultPath), true);
		Kwargs->SetStringField(TEXT("result_json"), FPaths::ConvertRelativePathToFull(ResultPath));

		FString Wire;
		if (!UTheatreStatics::TheatreExecutePythonCmdJson(Cmd, Kwargs, Wire))
		{
			OutError = Wire.Left(600);
			return false;
		}
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *ResultPath))
		{
			OutError = FString::Printf(TEXT("%s left no result"), *Cmd);
			return false;
		}
		IFileManager::Get().Delete(*ResultPath, false, true, true);
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, OutResult) || !OutResult.IsValid())
		{
			OutError = FString::Printf(TEXT("%s wrote a result that is not JSON"), *Cmd);
			return false;
		}
		return true;
	}

	void OpenPath(const FString& Path)
	{
		if (IFileManager::Get().DirectoryExists(*Path))
		{
			FPlatformProcess::ExploreFolder(*Path);
		}
		else
		{
			FPlatformProcess::LaunchFileInDefaultExternalApplication(*Path);
		}
	}
}
