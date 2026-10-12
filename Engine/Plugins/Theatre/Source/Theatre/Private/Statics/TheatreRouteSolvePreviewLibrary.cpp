// Copyright 2026 Mihira Visual Labs

#include "Statics/TheatreRouteSolvePreviewLibrary.h"

#include "Blocking/TheatreRouteSolvePreview.h"

bool UTheatreRouteSolvePreviewLibrary::PreviewRouteSolve(const FString& InputJson, FString& OutResultJson, FString& OutMessage)
{
	return TheatreRouteSolvePreview::Run(InputJson, OutResultJson, OutMessage);
}
