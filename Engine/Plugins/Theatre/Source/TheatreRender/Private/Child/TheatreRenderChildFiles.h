// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FTheatreRenderManifest;

/** The child's file channel inside each claimed v### (ADR 59; doc 57 §9, §10). */
namespace TheatreRender::Child
{
	/** File names inside a v### (ADR 59 layout). */
	inline const TCHAR* ResultFileName = TEXT("render_result.json");
	inline const TCHAR* StatusFileName = TEXT("render_status.json");
	inline const TCHAR* ProvenanceFileName = TEXT("render_provenance.json");
	inline const TCHAR* ManifestFileName = TEXT("render_manifest.json");
	inline const TCHAR* CancelFileName = TEXT("cancel.request");
	inline const TCHAR* LogFileName = TEXT("render.log");
	inline const TCHAR* ExrDirName = TEXT("exr");

	/** Pretty JSON to InPath via a sibling temp file + move, so a reader never sees a half-written file. */
	bool WriteJsonFileAtomic(const FString& InPath, const TSharedRef<FJsonObject>& InObject, FString& OutError);

	/** Lower-case hex SHA-256 of a file's bytes, streamed. */
	bool Sha256File(const FString& InPath, FString& OutHex, FString& OutError);

	/** One layer USD opened for the render (doc 57 §9 provenance). */
	struct FProvenanceLayer
	{
		FString Identifier;
		FString RealPath;
		bool bDirtyInMemory = false;
	};

	/**
	 * render_provenance.json: every layer the composed stage used (root, sublayers, clip assets, clip manifest, payload and
	 * reference targets) with the SHA-256 of its file ON DISK, plus engine build, plugin version, GPU and driver. The root
	 * layer's in-memory clips insert is listed under inMemoryEdits, because its hash is of the file on disk, which does not
	 * contain it. Hashing runs in parallel across files.
	 */
	TSharedRef<FJsonObject> BuildProvenance(const FTheatreRenderManifest& InManifest, const TArray<FProvenanceLayer>& InLayers,
		const TArray<FString>& InInMemoryEdits, TArray<FString>& OutErrors);
}
