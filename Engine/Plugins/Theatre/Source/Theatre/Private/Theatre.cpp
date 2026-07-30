// Copyright Epic Games, Inc. All Rights Reserved.

#include "Theatre.h"
#include "HAL/IConsoleManager.h"
#include "TheatreRecomposeHarness.h"	// measurement-only console commands
#include "TheatreStatics.h"
#include "IPythonScriptPlugin.h"
#include "Interfaces/IPluginManager.h"
#include "HAL/FileManager.h"
#include "UnrealUSDWrapper.h"
#include "USDClassesModule.h"
#include "USDConversionUtils.h"
#include "USDErrorUtils.h"
#include "USDStageActor.h"
#include "USDStageModule.h"
#include "USDTypesConversion.h"
#include "UsdWrappers/SdfLayer.h"
#include "UsdWrappers/UsdPrim.h"
#include "UsdWrappers/UsdStage.h"
#include "Actions/TheatreOpenUsdStage.h"
#include "Engine/Blueprint.h"
#include "Editor.h"
#include "Engine/World.h"

// JSON + base64 support
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Misc/Base64.h"

#define LOCTEXT_NAMESPACE "FTheatreModule"

void FTheatreModule::StartupModule()
{
	TheatreExecutePythonConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.TheatreExecutePythonCmd"),
			TEXT("Execute a python command via ExecutePythonCmd(PythonCmd, Args, KeyArgs). "
				"Usage: Theatre.ExecutePython python_cmd arg1 arg2 key1=value1"),
			FConsoleCommandWithArgsDelegate::CreateRaw(
				this,
				&FTheatreModule::HandleTheatreExecutePythonCmd
			)
		)
	);

	// --- MEASUREMENT ONLY: stage re-composition cost harness -----------------------------
	// Same registration pattern as above. These only sequence existing UTheatreStatics calls
	// and mark the log; the timings themselves are gated behind Theatre.Recompose.LogTimings.
	MeasureRecomposeConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.MeasureRecompose"),
			TEXT("Measurement only. Enter/Exit Shot Design N times, one op per tick, for a repeatable capture. "
				"Usage: Theatre.MeasureRecompose [StagePath] [Iterations] [SettleSeconds]. "
				"StagePath defaults to the loaded USD stage actor's root layer. "
				"Requires Theatre.Recompose.LogTimings 1 to emit numbers."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreRecomposeHarness::RunMeasureRecompose)
		)
	);

	MeasureRecomposeDispatchConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.MeasureRecompose.Dispatch"),
			TEXT("Measurement only. One theatre_dispatch call on the same timer+transaction scaffold as "
				"Enter/ExitShotDesign, for a controlled fast-vs-slow comparison. "
				"Usage: Theatre.MeasureRecompose.Dispatch [-notransaction] <cmd> <arg|key=value>... "
				"All args are sent as strings."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreRecomposeHarness::RunInstrumentedDispatch)
		)
	);

	MeasureRecomposeSetTransformConsoleCmd = MakeShareable(
		new FAutoConsoleCommand(
			TEXT("Theatre.MeasureRecompose.SetTransform"),
			TEXT("Measurement only. The known-FAST case (set_prim_transform, typed translate list) on the "
				"same instrument as Enter/ExitShotDesign. "
				"Usage: Theatre.MeasureRecompose.SetTransform [-notransaction] <PrimPath> <X> <Y> <Z> [StagePath]"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&TheatreRecomposeHarness::RunSetTransform)
		)
	);

	ImportTheatrePythonModules();
}

void FTheatreModule::ShutdownModule()
{
	TheatreRecomposeHarness::CancelActiveRun();

	TheatreExecutePythonConsoleCmd.Reset();
	MeasureRecomposeConsoleCmd.Reset();
	MeasureRecomposeDispatchConsoleCmd.Reset();
	MeasureRecomposeSetTransformConsoleCmd.Reset();
}

void FTheatreModule::HandleTheatreExecutePythonCmd(const TArray<FString>& Args)
{
	if (Args.Num() == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("Usage: Theatre.ExecutePython python_cmd arg1 arg2 key1=value1"));
		return;
	}

	// First arg: function / command string
	const FString PythonCmd = Args[0];

	TArray<FPythonArg> PosArgs;
	TMap<FString, FPythonArg> KeyArgs;

	for (int32 i=1; i<Args.Num(); i++)
	{
		const FString& Token = Args[i];

		FString key, value;
		if (Token.Split(TEXT("="), &key, &value))
		{
			FPythonArg arg;
			arg.JsonValue = TheatreJson::Val(value);
			KeyArgs.Add(key, arg);
		}
		else
		{
			FPythonArg arg;
			arg.JsonValue = TheatreJson::Val(Token);
			PosArgs.Add(arg);
		}
	}

	const FString Result = UTheatreStatics::TheatreExecutePythonCmd(PythonCmd, PosArgs, KeyArgs);
	if (Result == FString::Printf(TEXT("")))
	{
		UE_LOG(LogTemp, Error, TEXT("Execute Python Cmd failed for: %s"), *PythonCmd);
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("%s"), *Result);
}

void FTheatreModule::ImportTheatrePythonModules()
{
	if (!IPythonScriptPlugin::Get())
	{
		UE_LOG(LogTemp, Log, TEXT("PythonScriptPlugin not loaded. Skipping loading Theatre Python Modules."));
		return;
	}

	// Find Theatre's Content/Python folder
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));

	const FString PluginContentDir = Plugin->GetContentDir();
	const FString PythonDir = FPaths::Combine(PluginContentDir, TEXT("Python"));

	if (!FPaths::DirectoryExists(PythonDir))
	{
		UE_LOG(LogTemp, Error, TEXT("Couldn't find the Theatre python directory."));
		return;
	}

	// Make sure that the Content/python directory is in sys.path
	IFileManager& FileManager = IFileManager::Get();
	FileManager.IterateDirectory(*FPaths::Combine(PythonDir, TEXT("scripts")),
		[this](const TCHAR* FileNameOrDir, bool bIsDir)->bool
		{
			if (bIsDir)
			{
				return true;
			}

			const FString FullPath(FileNameOrDir);
			if (FPaths::GetExtension(FullPath) != TEXT("py"))
			{
				return true;
			}

			const FString ModuleName = FPaths::GetBaseFilename(FullPath);

			// Python identifiers can't have spaces, dashes etc.
			if (!FChar::IsAlpha(ModuleName[0]))
			{
				UE_LOG(LogTemp, Warning, TEXT("Skipping python file with non-standard naming %s"), *ModuleName);
				return true;
			}

			const FString ImportCmd = FString::Printf(
				TEXT("from scripts.%s import %s"),
				*ModuleName,
				*ModuleName
			);

			FPythonCommandEx LdMdlCmdEx;
			LdMdlCmdEx.Command = ImportCmd;
			LdMdlCmdEx.ExecutionMode = EPythonCommandExecutionMode::ExecuteStatement;

			const bool bOk = IPythonScriptPlugin::Get()->ExecPythonCommandEx(LdMdlCmdEx);
			if (!bOk)
			{
				UE_LOG(LogTemp, Error, TEXT("Failed to import python command %s"), *ModuleName);
			}
			else
			{
				UE_LOG(LogTemp, Log, TEXT("Imported Python command %s"), *ModuleName);
			}

			return true;
		}
	);
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FTheatreModule, Theatre)