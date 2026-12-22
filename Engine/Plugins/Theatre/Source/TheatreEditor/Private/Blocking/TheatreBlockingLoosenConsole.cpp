// Copyright Mihira Visual Labs Pvt Ltd.

// =====================================================================================
// Doc 129 "Loosen a group": the console twins of the Cast view's Loosen / more / less / clear / Show all and of the tray's Pace and
// "leaves +x s" fields. Same calls the UI makes (FTheatreBlockingMode::LoosenGroup, SetCastShowAll, one animlib.set_route_loose through
// UTheatreRouteEditService::SubmitSteps = one Ctrl+Z), so a run can be driven without clicking. choreoGRAPH must be open.
//   Theatre.Blocking.Group.Loosen [more|less|clear]      plain = Loosen (fills blanks, never the leader, switches the sync to stops)
//   Theatre.Blocking.Group.ShowAll 0|1                   the Cast view lists the whole cast (1) or only the characters together (0)
//   Theatre.Blocking.Loose.Pace <name> <percent|off>     the character's chosen take: pace % (off / 0 removes it)
//   Theatre.Blocking.Loose.Delay <name> <mark> <seconds|off>   "leaves +x s" on a START / STOP mark (off / 0 removes it)
// Every press logs one `LOOSEN` line (the group service's: action, members, result - or the refusal's reason).
// =====================================================================================

#include "CoreMinimal.h"
#include "Blocking/TheatreBlockingMode.h"
#include "Blocking/TheatreRouteEdit.h"
#include "Blocking/TheatreRouteGroup.h"
#include "Systems/TheatreTimeline.h"
#include "TimelineObjects/TheatreShots.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"

#define LOCTEXT_NAMESPACE "TheatreBlockingLoosenConsole"

namespace
{
	/** A prim from a console word: a full prim path as given, else the cast member whose display name matches (case-insensitive). */
	FString LooseConsolePrim(const FString& Word)
	{
		if (Word.StartsWith(TEXT("/")))
		{
			return Word;
		}
		if (const FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get())
		{
			for (const FString& Prim : Mode->GetCast())
			{
				if (FTheatreBlockingMode::GetPrimDisplayName(Prim).Equals(Word, ESearchCase::IgnoreCase))
				{
					return Prim;
				}
			}
		}
		return FString();
	}

	/** The prim's chosen Route take (its tab's, as Play / Record use), or empty with a warning logged. */
	FString LooseConsoleTake(const FString& Word, const TCHAR* Usage, FString& OutPrim)
	{
		const UTheatreTimeline* Timeline = GEditor ? GEditor->GetEditorSubsystem<UTheatreTimeline>() : nullptr;
		const UTheatreShots* Shot = Timeline ? Timeline->GetCurrentShot() : nullptr;
		const UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
		OutPrim = LooseConsolePrim(Word);
		const FString Take = (Shot && Edit && !OutPrim.IsEmpty()) ? Edit->GetChosenTakeForPrim(Shot, OutPrim) : FString();
		if (Take.IsEmpty())
		{
			UE_LOG(LogTemp, Warning, TEXT("[blocking] loose: %s is not in the cast or has no Route take - nothing changed (%s)"), *Word, Usage);
		}
		return Take;
	}

	/** "off" / "none" = remove (0); else a number. False = not a number. */
	bool LooseConsoleValue(const FString& Text, double& Out)
	{
		const FString T = Text.TrimStartAndEnd();
		if (T.Equals(TEXT("off"), ESearchCase::IgnoreCase) || T.Equals(TEXT("none"), ESearchCase::IgnoreCase))
		{
			Out = 0.0;
			return true;
		}
		if (T.IsEmpty() || !T.IsNumeric())
		{
			return false;
		}
		Out = FCString::Atod(*T);
		return true;
	}

	const TCHAR* GLoosenUsage = TEXT("usage: Theatre.Blocking.Group.Loosen [more|less|clear] (choreoGRAPH open, two or more characters together)");
	const TCHAR* GShowAllUsage = TEXT("usage: Theatre.Blocking.Group.ShowAll 0|1 (choreoGRAPH open)");
	const TCHAR* GLoosePaceUsage = TEXT("usage: Theatre.Blocking.Loose.Pace <name> <percent|off> (choreoGRAPH open)");
	const TCHAR* GLooseDelayUsage = TEXT("usage: Theatre.Blocking.Loose.Delay <name> <mark> <seconds|off> (choreoGRAPH open)");

	FAutoConsoleCommand GTheatreBlockingGroupLoosenCmd(
		TEXT("Theatre.Blocking.Group.Loosen"),
		TEXT("choreoGRAPH (must be open, two or more characters together): what the Cast view's Loosen buttons do: Theatre.Blocking.Group.Loosen [more|less|clear]. ")
		TEXT("Plain = Loosen: fills only blanks at the base level, never the leader, and switches the sync to stops and goal. One undo step; logs a LOOSEN line."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			TheatreRouteGroup::ELoosenAction Action = TheatreRouteGroup::ELoosenAction::Loosen;
			FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
			if (!Mode || !FTheatreBlockingMode::IsActive() || Args.Num() > 1 || (Args.Num() == 1 && !TheatreRouteGroup::TryParseLoosenAction(Args[0], Action)))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] loosen: %s"), GLoosenUsage);
				return;
			}
			Mode->LoosenGroup(Action); // the group service logs the one LOOSEN line (submitted, or why it was refused)
		}));

	FAutoConsoleCommand GTheatreBlockingGroupShowAllCmd(
		TEXT("Theatre.Blocking.Group.ShowAll"),
		TEXT("choreoGRAPH (must be open): the Cast view's Show all toggle: Theatre.Blocking.Group.ShowAll 0|1. 1 = the whole cast; 0 (default) = only the characters together. UI only, not saved."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FTheatreBlockingMode* Mode = FTheatreBlockingMode::Get();
			if (!Mode || !FTheatreBlockingMode::IsActive() || Args.Num() != 1 || (Args[0] != TEXT("0") && Args[0] != TEXT("1")))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] loosen: %s"), GShowAllUsage);
				return;
			}
			Mode->SetCastShowAll(Args[0] == TEXT("1"));
			UE_LOG(LogTemp, Display, TEXT("[blocking] loosen: Show all %s"), Mode->GetState().bCastShowAll ? TEXT("ON (the whole cast)") : TEXT("off (only the characters together)"));
		}));

	FAutoConsoleCommand GTheatreBlockingLoosePaceCmd(
		TEXT("Theatre.Blocking.Loose.Pace"),
		TEXT("choreoGRAPH (must be open): what the tray's Pace field does, on the character's chosen take: Theatre.Blocking.Loose.Pace <name> <percent|off>. ")
		TEXT("+ = faster than natural, - = slower (+3 walks 3 % faster, -3 walks 3 % slower); off (or 0) removes it. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			double Percent = 0.0;
			if (!FTheatreBlockingMode::IsActive() || !Edit || Args.Num() != 2 || !LooseConsoleValue(Args[1], Percent))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] loose: %s"), GLoosePaceUsage);
				return;
			}
			FString Prim;
			const FString Take = LooseConsoleTake(Args[0], GLoosePaceUsage, Prim);
			if (Take.IsEmpty())
			{
				return;
			}
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("take_path"), Take);
			Kw->SetNumberField(TEXT("pace_percent"), Percent); // python: 0 = remove
			FTheatreRouteEditStep Step;
			Step.Cmd = TEXT("animlib.set_route_loose");
			Step.Kwargs = Kw;
			UE_LOG(LogTemp, Display, TEXT("[blocking] loose: %s pace %s"), *Prim, FMath::IsNearlyZero(Percent) ? TEXT("removed") : *FString::Printf(TEXT("%+.1f %%"), Percent));
			Edit->SubmitSteps({ Step }, FText::Format(LOCTEXT("ConsolePace", "{0} pace (console)"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Prim))));
		}));

	FAutoConsoleCommand GTheatreBlockingLooseDelayCmd(
		TEXT("Theatre.Blocking.Loose.Delay"),
		TEXT("choreoGRAPH (must be open): what the tray's \"leaves +x s\" field does, on the character's chosen take: Theatre.Blocking.Loose.Delay <name> <mark> <seconds|off>. ")
		TEXT("Only a START or STOP mark takes one (python refuses the rest, shown as usual); off (or 0) removes it. One undo step."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			UTheatreRouteEditService* Edit = UTheatreRouteEditService::Get();
			double Seconds = 0.0;
			if (!FTheatreBlockingMode::IsActive() || !Edit || Args.Num() != 3 || !LooseConsoleValue(Args[2], Seconds))
			{
				UE_LOG(LogTemp, Warning, TEXT("[blocking] loose: %s"), GLooseDelayUsage);
				return;
			}
			FString Prim;
			const FString Take = LooseConsoleTake(Args[0], GLooseDelayUsage, Prim);
			if (Take.IsEmpty())
			{
				return;
			}
			const TSharedRef<FJsonObject> Delays = MakeShared<FJsonObject>();
			Delays->SetNumberField(Args[1], Seconds); // python: 0 = remove
			const TSharedRef<FJsonObject> Kw = MakeShared<FJsonObject>();
			Kw->SetStringField(TEXT("take_path"), Take);
			Kw->SetObjectField(TEXT("depart_delays"), Delays);
			FTheatreRouteEditStep Step;
			Step.Cmd = TEXT("animlib.set_route_loose");
			Step.Kwargs = Kw;
			UE_LOG(LogTemp, Display, TEXT("[blocking] loose: %s %s leaves %s"), *Prim, *Args[1], FMath::IsNearlyZero(Seconds) ? TEXT("with the clock (removed)") : *FString::Printf(TEXT("+%.2f s"), Seconds));
			Edit->SubmitSteps({ Step }, FText::Format(LOCTEXT("ConsoleDelay", "{0} {1} leaves (console)"), FText::FromString(FTheatreBlockingMode::GetPrimDisplayName(Prim)), FText::FromString(Args[1])));
		}));
}

#undef LOCTEXT_NAMESPACE
