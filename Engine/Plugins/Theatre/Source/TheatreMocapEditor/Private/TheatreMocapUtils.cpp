// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreMocapUtils.h"

#include "TheatreMocapSettings.h"
#include "TheatreStatics.h"

#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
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

	namespace
	{
		/** components.<Name> of current.json: its "path" (relative to the root, forward slashes) and "version". */
		bool ReadComponent(const TSharedPtr<FJsonObject>& Current, const TCHAR* Name, FString& OutPath, FString& OutVersion)
		{
			const TSharedPtr<FJsonObject>* Components = nullptr;
			const TSharedPtr<FJsonObject>* Component = nullptr;
			if (!Current->TryGetObjectField(TEXT("components"), Components) || !(*Components)->TryGetObjectField(Name, Component))
			{
				return false;
			}
			(*Component)->TryGetStringField(TEXT("path"), OutPath);
			(*Component)->TryGetStringField(TEXT("version"), OutVersion);
			return !OutPath.IsEmpty() && !OutVersion.IsEmpty();
		}
	}

	bool ResolveMocapInstall(FMocapInstall& Out, FString& OutError)
	{
		Out = FMocapInstall();
		const FString Override = GetDefault<UTheatreMocapSettings>()->MocapCommand.FilePath;

		// The install root: two folders above an overriding mocap.cmd (the wrapper's own rule), else the nearest
		// current.json above the running engine (an install runs Theatre from <root>/engine/<ver>/).
		if (!Override.IsEmpty())
		{
			Out.MocapCmd = FPaths::ConvertRelativePathToFull(Override);
			if (!FPaths::FileExists(Out.MocapCmd))
			{
				OutError = FString::Printf(TEXT("the mocap command set in Editor Preferences > Plugins > Theatre Mocap is not on disk: %s"), *Out.MocapCmd);
				return false;
			}
			Out.Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::GetPath(Out.MocapCmd), TEXT(".."), TEXT("..")));
			FPaths::CollapseRelativeDirectories(Out.Root);
		}
		else
		{
			FString Dir = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
			FPaths::NormalizeDirectoryName(Dir);
			for (int32 Up = 0; Up < 4 && !Dir.IsEmpty(); ++Up)
			{
				if (FPaths::FileExists(FPaths::Combine(Dir, TEXT("current.json"))))
				{
					Out.Root = Dir;
					break;
				}
				const FString Parent = FPaths::GetPath(Dir);
				if (Parent == Dir)
				{
					break;
				}
				Dir = Parent;
			}
			if (Out.Root.IsEmpty())
			{
				OutError = TEXT("Solve Mocap runs on a Theatre install, and this Theatre is not running from one (no current.json above the engine). "
					"For a development build, set Editor Preferences > Plugins > Theatre Mocap > Mocap Command to an installed mocap.cmd.");
				return false;
			}
		}

		const FString CurrentPath = FPaths::Combine(Out.Root, TEXT("current.json"));
		FString Text;
		TSharedPtr<FJsonObject> Current;
		if (!FFileHelper::LoadFileToString(Text, *CurrentPath)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Current) || !Current.IsValid())
		{
			OutError = FString::Printf(TEXT("could not read the install's %s"), *CurrentPath);
			return false;
		}

		// The same three the wrapper resolves, checked here so a missing component is named before Theatre pauses.
		static const TCHAR* const Needed[] = { TEXT("mocap-solver"), TEXT("mocap-models"), TEXT("mocap-to-metahuman") };
		for (const TCHAR* Name : Needed)
		{
			FString RelPath, Version;
			if (!ReadComponent(Current, Name, RelPath, Version))
			{
				OutError = FString::Printf(TEXT("mocap is not installed on this computer (%s is not active in %s). Install the mocap components from the Theatre launcher."), Name, *CurrentPath);
				return false;
			}
			const FString Dir = FPaths::Combine(Out.Root, RelPath);
			if (!FPaths::DirectoryExists(Dir))
			{
				OutError = FString::Printf(TEXT("%s %s is recorded as installed but is not on disk (%s). Repair the install from the Theatre launcher."), Name, *Version, *Dir);
				return false;
			}
			if (FCString::Strcmp(Name, TEXT("mocap-solver")) == 0)
			{
				Out.SolverVersion = Version;
				if (Override.IsEmpty())
				{
					Out.MocapCmd = FPaths::Combine(Dir, TEXT("mocap.cmd"));
				}
			}
		}
		if (!FPaths::FileExists(Out.MocapCmd))
		{
			OutError = FString::Printf(TEXT("mocap.cmd is missing: %s. Repair the install from the Theatre launcher."), *Out.MocapCmd);
			return false;
		}
		// The wrapper's working copy (mocap.ps1: <root>\projects\MocapSolver\<active mocap-solver version>).
		Out.WorkProjectDir = FPaths::Combine(Out.Root, TEXT("projects"), TEXT("MocapSolver"), Out.SolverVersion);
		return true;
	}

	namespace
	{
		struct FDeleteCount
		{
			int32 Files = 0;
			int32 Links = 0;
			int32 Failures = 0;
			FString FirstFailure;

			void Fail(const FString& Path)
			{
				if (Failures++ == 0)
				{
					FirstFailure = Path;
				}
			}
		};

#if PLATFORM_WINDOWS
		bool IsLink(const FString& Path)
		{
			const DWORD Attributes = ::GetFileAttributesW(*Path);
			return Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
		}

		/** Removes Dir and everything under it, never descending into a junction / symlink (removed as a link). */
		void DeleteTreeNoFollow(const FString& Dir, FDeleteCount& Count)
		{
			if (IsLink(Dir))
			{
				if (::RemoveDirectoryW(*Dir)) { ++Count.Links; } else { Count.Fail(Dir); }
				return;
			}
			TArray<TPair<FString, bool>> Children;
			FPlatformFileManager::Get().GetPlatformFile().IterateDirectory(*Dir, [&Children](const TCHAR* Path, bool bIsDirectory)
			{
				Children.Emplace(Path, bIsDirectory);
				return true;
			});
			for (const TPair<FString, bool>& Child : Children)
			{
				const FString Native = FPaths::ConvertRelativePathToFull(Child.Key).Replace(TEXT("/"), TEXT("\\"));
				if (Child.Value)
				{
					DeleteTreeNoFollow(Native, Count);   // a linked directory is removed as a link, inside
				}
				else if (IsLink(Native))
				{
					if (::DeleteFileW(*Native)) { ++Count.Links; } else { Count.Fail(Native); }
				}
				else
				{
					::SetFileAttributesW(*Native, FILE_ATTRIBUTE_NORMAL);   // read-only files (copied seeds) too
					if (::DeleteFileW(*Native)) { ++Count.Files; } else { Count.Fail(Native); }
				}
			}
			if (!::RemoveDirectoryW(*Dir))
			{
				Count.Fail(Dir);
			}
		}
#endif

		void DeleteInBackground(const FString& Retired, const FString& What)
		{
			Async(EAsyncExecution::ThreadPool, [Retired, What]()
			{
				FDeleteCount Count;
#if PLATFORM_WINDOWS
				DeleteTreeNoFollow(FPaths::ConvertRelativePathToFull(Retired).Replace(TEXT("/"), TEXT("\\")), Count);
#else
				// No junctions to protect off Windows (the mocap install is Windows-only); the stock delete is enough.
				if (!IFileManager::Get().DeleteDirectory(*Retired, /*RequireExists*/ false, /*Tree*/ true))
				{
					Count.Fail(Retired);
				}
#endif
				if (Count.Failures == 0)
				{
					UE_LOG(LogTemp, Display, TEXT("Mocap clean-up: deleted %s (%d files, %d links removed as links)."), *What, Count.Files, Count.Links);
				}
				else
				{
					UE_LOG(LogTemp, Warning, TEXT("Mocap clean-up: %s: %d item(s) could not be deleted (first: %s); the rest is retried at the next start."),
						*What, Count.Failures, *Count.FirstFailure);
				}
			});
		}
	}

	bool RetireAndDeleteAsync(const FString& Dir, const TCHAR* What)
	{
		FString Full = FPaths::ConvertRelativePathToFull(Dir);
		FPaths::NormalizeDirectoryName(Full);
		if (Full.IsEmpty() || !FPaths::DirectoryExists(Full))
		{
			return true;
		}
		const FString Retired = FString::Printf(TEXT("%s.deleting-%s"), *Full, *FGuid::NewGuid().ToString(EGuidFormats::Short));
		const FString Description = FString::Printf(TEXT("%s (%s)"), What, *Full);
#if PLATFORM_WINDOWS
		const bool bMoved = ::MoveFileExW(*Full.Replace(TEXT("/"), TEXT("\\")), *Retired.Replace(TEXT("/"), TEXT("\\")), 0) != 0;
#else
		const bool bMoved = IFileManager::Get().Move(*Retired, *Full, /*Replace*/ false);
#endif
		if (!bMoved)
		{
			UE_LOG(LogTemp, Warning, TEXT("Mocap clean-up: %s is in use and was left alone; it is retried at the next start."), *Description);
			return false;
		}
		DeleteInBackground(Retired, Description);
		return true;
	}

	void DeleteRetiredLeftovers(const FString& Parent)
	{
		if (!FPaths::DirectoryExists(Parent))
		{
			return;
		}
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *FPaths::Combine(Parent, TEXT("*")), /*Files*/ false, /*Directories*/ true);
		for (const FString& Name : Names)
		{
			if (Name.Contains(TEXT(".deleting-")))
			{
				DeleteInBackground(FPaths::Combine(Parent, Name), FString::Printf(TEXT("an earlier, interrupted delete (%s)"), *FPaths::Combine(Parent, Name)));
			}
		}
	}
}
