// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteTakeReader.h"

#include "Blocking/TheatreGenAnimDispatch.h"
#include "Blocking/TheatreRouteSit.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreGenAnimTake.h"
#include "TimelineObjects/TheatreShots.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"

namespace TheatreRouteTakeReader
{
	bool ReadTakeView(const FString& TakePath, FTheatreRouteTakeView& OutView, FString& OutError)
	{
		OutView = FTheatreRouteTakeView();
		OutError.Reset();
		if (TakePath.IsEmpty())
		{
			OutError = TEXT("no take to read");
			return false;
		}
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		FString StagePath, ShotId, ContextError;
		if (!Shot || !TheatreGenAnim::GetDispatchContext(Shot, StagePath, ShotId, ContextError))
		{
			OutError = ContextError.IsEmpty() ? FString(TEXT("no shot is open")) : ContextError;
			return false;
		}
		if (GUndo != nullptr || GIsTransacting)
		{
			// A read cannot corrupt a take, but keep the house rule every Python call in this module follows (doc 55 F-1/F-2).
			OutError = TEXT("a transaction is open; try again");
			return false;
		}

		const TSharedRef<FJsonObject> Kwargs = MakeShared<FJsonObject>();
		Kwargs->SetStringField(TEXT("stage_path"), StagePath);
		Kwargs->SetStringField(TEXT("shot"), ShotId);
		Kwargs->SetStringField(TEXT("take_path"), TakePath);
		TheatreRouteSit::AddProbedKwarg(*Kwargs, StagePath, ShotId); // sitOn S1: the projection's seat heights (nothing on a shot without sits)
		TSharedPtr<FJsonValue> Result;
		FString PyError;
		if (!TheatreGenAnim::CallPython(TEXT("querylib.get_route_take"), Kwargs, Result, PyError))
		{
			// Keep the refusal sentence, not the traceback above it.
			TArray<FString> Lines;
			PyError.ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
			OutError = Lines.Num() > 0 ? Lines.Last().TrimStartAndEnd() : FString(TEXT("the take could not be read"));
			return false;
		}
		const TSharedPtr<FJsonObject>* Root = nullptr;
		if (!Result.IsValid() || !Result->TryGetObject(Root) || !Root || !UTheatreRouteEditService::ParseTakeView(*Root, OutView))
		{
			OutView = FTheatreRouteTakeView();
			OutError = TEXT("the take did not read back");
			return false;
		}
		return true;
	}
}
