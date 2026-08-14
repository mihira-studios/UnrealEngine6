// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

// Mirrors Doc 18 §2's JSON shape 1:1. Field names differ from the JSON's camelCase per normal C++
// convention; kept consistent within this file. Plain C++ structs -- never exposed to Blueprint or
// serialized back out, so no USTRUCT/reflection is needed (Doc 18 §4).
//
// aspectRatio / recordingWidthPx / recordingHeightPx are TOptional<> because the source JSON can
// carry `null` for exactly these three fields (Doc 18 §1.3) -- a sentinel meaning "not documented
// upstream," not zero/empty. Defaulting a null to 0/"" here would reintroduce the silent
// data-corruption Doc 18's extraction-side fix exists to prevent, so the "unknown" state is
// propagated all the way to the UI, which renders it as "-" (Doc 18 §3).

#include "CoreMinimal.h"

struct FCameraModeEntry
{
	FString Name;
	float GateWidthMm = 0.f;
	float GateHeightMm = 0.f;
	TOptional<FString> AspectRatio;
	TOptional<int32> RecordingWidthPx;
	TOptional<int32> RecordingHeightPx;
	TArray<FString> Codecs;
	FString Provenance; // open string (Doc 18 §1.2) -- "official"/"derived"/"mixed" observed, but
	                     // any other value must render as plain text, never default/error.
};

struct FCameraBodyEntry
{
	FString Id;
	FString Manufacturer;
	FString Model;
	FString SensorName;
	float MaxSensorWidthMm = 0.f;
	float MaxSensorHeightMm = 0.f;
	FString NativeAspectRatio;
	TArray<FCameraModeEntry> Modes;
};

/**
 * Loads Content/Resources/CameraSensorDB.json once at module StartupModule() and caches it. The
 * file is produced by a parallel task (Task D) -- if it doesn't exist yet when this loader runs
 * (parallel-task load order isn't guaranteed), that is expected: log a warning and leave the
 * catalog empty rather than crashing or asserting.
 */
class FCameraSensorDB
{
public:
	/** Attempts to load Content/Resources/CameraSensorDB.json relative to the Theatre plugin's
	 *  base dir. Logs a warning and leaves Bodies empty on any failure (missing file, malformed
	 *  JSON, schemaVersion mismatch) -- never crashes. */
	void Load();

	const TArray<FCameraBodyEntry>& GetBodies() const { return Bodies; }

private:
	TArray<FCameraBodyEntry> Bodies;
};
