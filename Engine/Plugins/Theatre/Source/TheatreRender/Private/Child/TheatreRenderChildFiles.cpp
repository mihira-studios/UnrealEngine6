// Copyright Epic Games, Inc. All Rights Reserved.

#include "Child/TheatreRenderChildFiles.h"

#include "TheatreRenderManifest.h"

#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "RHIGlobals.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#endif
THIRD_PARTY_INCLUDES_START
// OpenSSL's ossl_typ.h declares `typedef struct ui_st UI`, which collides with a UE `namespace UI` once Slate headers are in
// the same (unity) translation unit. Rename it for the duration of the include; nothing here uses OpenSSL's UI.
#define UI UI_ST
#include <openssl/evp.h>
#undef UI
THIRD_PARTY_INCLUDES_END
#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformTypes.h"
#endif

bool TheatreRender::Child::WriteJsonFileAtomic(const FString& InPath, const TSharedRef<FJsonObject>& InObject, FString& OutError)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
	if (!FJsonSerializer::Serialize(InObject, Writer))
	{
		OutError = FString::Printf(TEXT("could not serialize %s"), *InPath);
		return false;
	}
	const FString TempPath = InPath + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(Text, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("could not write %s"), *TempPath);
		return false;
	}
	if (!IFileManager::Get().Move(*InPath, *TempPath, /*bReplace*/ true, /*bEvenIfReadOnly*/ true))
	{
		IFileManager::Get().Delete(*TempPath, false, true);
		OutError = FString::Printf(TEXT("could not move %s into place"), *InPath);
		return false;
	}
	return true;
}

bool TheatreRender::Child::Sha256File(const FString& InPath, FString& OutHex, FString& OutError)
{
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*InPath));
	if (!Reader)
	{
		OutError = FString::Printf(TEXT("cannot open %s"), *InPath);
		return false;
	}

	EVP_MD_CTX* Context = EVP_MD_CTX_new();
	if (!Context || EVP_DigestInit_ex(Context, EVP_sha256(), nullptr) != 1)
	{
		EVP_MD_CTX_free(Context);
		OutError = TEXT("OpenSSL SHA-256 init failed");
		return false;
	}

	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(4 * 1024 * 1024);
	int64 Remaining = Reader->TotalSize();
	bool bOk = true;
	while (Remaining > 0 && bOk)
	{
		const int64 Chunk = FMath::Min<int64>(Remaining, Buffer.Num());
		Reader->Serialize(Buffer.GetData(), Chunk);
		bOk = !Reader->IsError() && EVP_DigestUpdate(Context, Buffer.GetData(), static_cast<size_t>(Chunk)) == 1;
		Remaining -= Chunk;
	}

	uint8 Digest[EVP_MAX_MD_SIZE];
	unsigned int DigestLength = 0;
	bOk = bOk && EVP_DigestFinal_ex(Context, Digest, &DigestLength) == 1 && DigestLength == 32;
	EVP_MD_CTX_free(Context);
	if (!bOk)
	{
		OutError = FString::Printf(TEXT("SHA-256 of %s failed"), *InPath);
		return false;
	}
	OutHex = BytesToHex(Digest, DigestLength).ToLower();
	return true;
}

TSharedRef<FJsonObject> TheatreRender::Child::BuildProvenance(const FTheatreRenderManifest& InManifest, const TArray<FProvenanceLayer>& InLayers,
	const TArray<FString>& InInMemoryEdits, TArray<FString>& OutErrors)
{
	TArray<FString> Hashes;
	Hashes.SetNum(InLayers.Num());
	FCriticalSection ErrorLock;
	ParallelFor(InLayers.Num(), [&](int32 Index)
	{
		const FString& Path = InLayers[Index].RealPath;
		if (Path.IsEmpty() || !FPaths::FileExists(Path))
		{
			return;   // anonymous / in-memory only: recorded with an empty hash
		}
		FString Error;
		if (!Sha256File(Path, Hashes[Index], Error))
		{
			FScopeLock Lock(&ErrorLock);
			OutErrors.Add(Error);
		}
	});

	TArray<TSharedPtr<FJsonValue>> Layers;
	for (int32 Index = 0; Index < InLayers.Num(); ++Index)
	{
		TSharedRef<FJsonObject> Layer = MakeShared<FJsonObject>();
		Layer->SetStringField(TEXT("identifier"), InLayers[Index].Identifier);
		Layer->SetStringField(TEXT("realPath"), InLayers[Index].RealPath);
		Layer->SetStringField(TEXT("sha256"), Hashes[Index]);
		Layer->SetBoolField(TEXT("dirtyInMemory"), InLayers[Index].bDirtyInMemory);
		Layers.Add(MakeShared<FJsonValueObject>(Layer));
	}

	TArray<TSharedPtr<FJsonValue>> Edits;
	for (const FString& Edit : InInMemoryEdits)
	{
		Edits.Add(MakeShared<FJsonValueString>(Edit));
	}

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));

	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("renderId"), InManifest.RenderId);
	Root->SetStringField(TEXT("writtenUtc"), FDateTime::UtcNow().ToIso8601());
	Root->SetStringField(TEXT("engineBuild"), FEngineVersion::Current().ToString());
	Root->SetStringField(TEXT("pluginVersion"), Plugin ? Plugin->GetDescriptor().VersionName : FString());
	Root->SetStringField(TEXT("gpu"), GRHIAdapterName);
	Root->SetStringField(TEXT("gpuDriver"), GRHIAdapterUserDriverVersion);
	Root->SetStringField(TEXT("gpuDriverInternal"), GRHIAdapterInternalDriverVersion);
	Root->SetArrayField(TEXT("inMemoryEdits"), Edits);
	Root->SetArrayField(TEXT("layers"), Layers);
	return Root;
}
