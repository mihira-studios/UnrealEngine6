// Copyright 2026 Mihira Visual Labs

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "TheatreRouteSolvePreviewLibrary.generated.h"

/**
 * Solve-preview entry point for theatre_py (`utils/ue_bridge.py`), used by `querylib.preview_route_solve` and
 * `querylib.preview_route_take_solve` (BA1 of the Blocking-agent brief, .crew/design/80a-BA1-solve-preview-research.md).
 *
 * READ-ONLY: runs the navmesh solve the GenAnim baker runs before it simulates and returns its prediction. It spawns no
 * proxy, owns no fixed-step clock, changes no FApp state, writes no file and opens no undo transaction.
 *
 * Game thread only (every /exec call is already hopped there).
 */
UCLASS()
class THEATRE_API UTheatreRouteSolvePreviewLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * InputJson: {"stage_path": "...", "marks": [Route marks as get_route_take returns them, UE world cm]}.
	 * Returns true when OutResultJson was produced, INCLUDING a solve that failed (OutResultJson.ok == false carries
	 * failed_stage + message). Returns false only for malformed input or no editor, with OutMessage saying why.
	 */
	UFUNCTION(BlueprintCallable, Category = "Theatre|Route", meta = (CallInEditor = "true"))
	static bool PreviewRouteSolve(const FString& InputJson, FString& OutResultJson, FString& OutMessage);
};
