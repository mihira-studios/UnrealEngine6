// Copyright Mihira Visual Labs Pvt Ltd.

// =====================================================================================
// Console twin of the choreoGRAPH mark card's traversal pill ("Pass by: vault / hurdle", "Arrive by: climb / mantle", doc 89), 2026-11-11.
// It writes what the pill writes (STheatreBlockingActorTab::SetTraversal / WriteTraversal): the obstacle is the mark's known one, else the
// one the tray's auto-find resolves at the mark (UTheatreRouteEditService::FindObstacleAtMark), else the prim path given; the pin is
// UTheatreRouteEditService::ComputeTraversalPin's; one animlib.add_route_event / set_route_event through SubmitEdit = one Ctrl+Z.
// It acts on the SELECTED take of the tray's open tab: open the character's tab first (Theatre.Blocking.Tab <name>) and let the view load.
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreRouteEdit.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/IConsoleManager.h"

namespace
{
	const TCHAR* GTraversalUsage = TEXT("usage: Theatre.Blocking.Traversal <mark> <vault|hurdle|mantle> [obstacle prim path] (choreoGRAPH open, the character's tab selected)");

	TSharedPtr<FJsonValue> TraversalJNum(double V) { return MakeShared<FJsonValueNumber>(V); }

	FAutoConsoleCommand GTheatreBlockingTraversalCmd(
		TEXT("Theatre.Blocking.Traversal"),
		TEXT("choreoGRAPH (must be open): what a mark card's traversal pill does: Theatre.Blocking.Traversal <mark> <vault|hurdle|mantle> [obstacle prim path] - ")
		TEXT("on the open tab's selected take, store the traversal at <mark> over its known obstacle, else the obstacle found at the mark, else the path given. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* S = UTheatreRouteEditService::Get();
			if (!FTheatreBlockingMode::Get() || !S || Args.Num() < 2)
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] traversal: nothing changed (%s)"), GTraversalUsage);
				return;
			}
			const FString MarkName = Args[0];
			const FString Kind = Args[1].ToLower();
			if (Kind != TEXT("vault") && Kind != TEXT("hurdle") && Kind != TEXT("mantle"))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] traversal: unknown kind '%s' - nothing changed (%s)"), *Args[1], GTraversalUsage);
				return;
			}
			const FString TakePath = S->GetSelectedTakePath();
			const FTheatreRouteMarkView* Mark = S->GetView().FindMark(MarkName);
			if (TakePath.IsEmpty() || !Mark)
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] traversal: no mark %s on the selected take '%s' (open the tab and let it load) - nothing changed"), *MarkName, *TakePath);
				return;
			}
			if (Mark->Events.Num() > 1)
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] traversal: %s carries several traversals; remove the extras first - nothing changed"), *MarkName);
				return;
			}

			// The obstacle, the pill's order: the known one (when it is obstacle scale), the auto-find at the mark, else the path given.
			FString Obstacle;
			FString How;
			const FString Known = Mark->Events.Num() == 1 ? Mark->Events[0].ObstaclePath : FString();
			FString KnownRefusal;
			if (!Known.IsEmpty() && S->IsPrimOnStage(Known) && S->CheckObstacleScale(MarkName, Known, KnownRefusal))
			{
				Obstacle = Known;
				How = TEXT("the mark's known obstacle");
			}
			TArray<FString> Rejected;
			if (Obstacle.IsEmpty())
			{
				FString Found, FoundHow;
				if (S->FindObstacleAtMark(MarkName, [](const FString& AnyPrimPath) { return FTheatreBlockingMode::ResolveObstaclePrimPath(AnyPrimPath); },
					Found, FoundHow, Rejected))
				{
					Obstacle = Found;
					How = FoundHow;
				}
			}
			if (Obstacle.IsEmpty() && Args.Num() >= 3)
			{
				Obstacle = FTheatreBlockingMode::ResolveObstaclePrimPath(Args[2]);
				How = TEXT("named on the console");
			}
			if (Obstacle.IsEmpty())
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] traversal: no obstacle at %s (%s); name one - nothing changed (%s)"), *MarkName,
					*FString::Join(Rejected, TEXT("; ")), GTraversalUsage);
				return;
			}

			FVector Point = FVector::ZeroVector;
			FVector Direction = FVector::ZeroVector;
			FTheatreRouteTraversalCheck Check;
			FString Error;
			if (!S->ComputeTraversalPin(MarkName, Kind, Obstacle, Point, Direction, Check, Error))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] traversal: not written: %s"), *Error);
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("[blocking] traversal %s at %s: obstacle %s - %s (console)"), *Kind, *MarkName, *Obstacle, *How);
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("mark_name"), MarkName);
			Kw->SetStringField(TEXT("take_path"), TakePath);
			Kw->SetStringField(TEXT("kind"), Kind);
			Kw->SetStringField(TEXT("obstacle_path"), Obstacle);
			Kw->SetArrayField(TEXT("cross_point"), TArray<TSharedPtr<FJsonValue>>{ TraversalJNum(Point.X), TraversalJNum(Point.Y), TraversalJNum(Point.Z) });
			Kw->SetArrayField(TEXT("cross_direction"), TArray<TSharedPtr<FJsonValue>>{ TraversalJNum(Direction.X), TraversalJNum(Direction.Y), TraversalJNum(0.0) });
			const FString Sentence = FString::Printf(TEXT("%s: %s at %s (console)"), Kind == TEXT("mantle") ? TEXT("Arrive by") : TEXT("Pass by"), *Kind, *MarkName);
			if (Mark->Events.Num() == 1)
			{
				Kw->SetStringField(TEXT("event_name"), Mark->Events[0].Name);
				S->SubmitEdit(TEXT("animlib.set_route_event"), Kw, FText::FromString(Sentence));
			}
			else
			{
				S->SubmitEdit(TEXT("animlib.add_route_event"), Kw, FText::FromString(Sentence));
			}
		}));
}
