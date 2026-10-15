// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteButtons.h"

namespace TheatreRouteButtons
{
	FTakeFacts FactsOf(const UTheatreRouteTake& Take)
	{
		FTakeFacts Facts;
		Facts.State = Take.GetRouteState();
		Facts.StateString = Take.GetStateString();
		Facts.Reason = Take.GetReason();
		Facts.bBakeable = Take.IsBakeable();
		Facts.Body = Take.GetBody();
		return Facts;
	}

	bool IsDirty(ETheatreRouteTakeState State)
	{
		return State == ETheatreRouteTakeState::NeverBaked || State == ETheatreRouteTakeState::MissingArtifact
			|| State == ETheatreRouteTakeState::Stale || State == ETheatreRouteTakeState::SolverDrift;
	}

	EAction Classify(const FTakeFacts& Take, ETheatreRouteBatchMode Mode, FString& OutReason)
	{
		OutReason.Reset();
		if (Take.State == ETheatreRouteTakeState::Fresh)
		{
			return Mode == ETheatreRouteBatchMode::Play ? EAction::PlayRecording : EAction::Nothing;
		}
		if (IsDirty(Take.State))
		{
			if (Take.Body != ETheatreRouteBody::Character)
			{
				OutReason = TEXT("only character takes are simulated (props and cameras are later work)");
				return EAction::Skip;
			}
			if (!Take.bBakeable)
			{
				OutReason = !Take.Reason.IsEmpty() && Take.State != ETheatreRouteTakeState::SolverDrift ? Take.Reason
					: FString::Printf(TEXT("it is %s but cannot be simulated yet (its island has a problem the tray shows)"), *Take.StateString);
				return EAction::Skip;
			}
			return Mode == ETheatreRouteBatchMode::Play ? EAction::Simulate : EAction::Write;
		}
		// INVALID (the rule's sentence), UNVERIFIED, the hard states, Unknown: the take's own reason, else its state.
		OutReason = !Take.Reason.IsEmpty() ? Take.Reason : FString::Printf(TEXT("its state is %s"), Take.StateString.IsEmpty() ? TEXT("unknown") : *Take.StateString);
		return EAction::Skip;
	}

	TArray<FString> OrderCast(const TArray<FString>& Cast, const FString& SelectedTab)
	{
		TArray<FString> Out;
		if (!SelectedTab.IsEmpty() && Cast.Contains(SelectedTab))
		{
			Out.Add(SelectedTab);
		}
		for (const FString& Prim : Cast)
		{
			if (!Prim.IsEmpty())
			{
				Out.AddUnique(Prim);
			}
		}
		return Out;
	}
}
