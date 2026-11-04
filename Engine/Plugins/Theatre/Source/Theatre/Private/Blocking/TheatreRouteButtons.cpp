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
		Facts.Problems = Take.GetProblems();
		Facts.IslandSize = Take.GetIslandSize();
		return Facts;
	}

	FString NotBakeableReason(const FTakeFacts& Take)
	{
		// The take's own problem first, in theatre_py's words (doc 95: a lone victim's PAIR_NOT_LAST once read "its island has a problem",
		// though it was in no island). "Island" only when it is in one with other takes.
		for (int32 I = 0; I < Take.Problems.Num(); ++I)
		{
			if (!Take.Problems[I].IsEmpty() && Take.Problems[I] != TEXT("<object>"))
			{
				const int32 More = Take.Problems.Num() - 1;
				return More > 0 ? FString::Printf(TEXT("%s (and %d more)"), *Take.Problems[I], More) : Take.Problems[I];
			}
		}
		return Take.IslandSize > 1 ? FString(TEXT("its island has a problem the tray shows")) : FString(TEXT("the tray shows why"));
	}

	EKeptOnProjection KeptOnProjection(const FString& ProjectionHash, const FString& KeptInputHash, const FString& KeptProjectedHash, bool bHasBasis,
		const TOptional<FString>& WouldBeNow)
	{
		if (ProjectionHash == KeptInputHash || (!KeptProjectedHash.IsEmpty() && ProjectionHash == KeptProjectedHash))
		{
			return EKeptOnProjection::Keep;
		}
		if (!bHasBasis)
		{
			return EKeptOnProjection::Drop; // the pre-fix rule: a take without kept leaders hashes only its own inputs
		}
		if (!WouldBeNow.IsSet())
		{
			return EKeptOnProjection::AskWouldBe;
		}
		return (!WouldBeNow->IsEmpty() && *WouldBeNow == KeptInputHash) ? EKeptOnProjection::Keep : EKeptOnProjection::Drop;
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
			// Doc 93 K8: prop and camera takes join the batch too (the baker's batch hands them to TheatreRouteKinematic - a
			// kinematic evaluation, no simulation); a body that could not be derived (Unknown) is never one of them.
			if (Take.Body == ETheatreRouteBody::Unknown)
			{
				OutReason = TEXT("its body (character / prop / camera) could not be read");
				return EAction::Skip;
			}
			if (!Take.bBakeable)
			{
				OutReason = !Take.Reason.IsEmpty() && Take.State != ETheatreRouteTakeState::SolverDrift ? Take.Reason
					: FString::Printf(TEXT("it is %s but cannot be simulated yet: %s"), *Take.StateString, *NotBakeableReason(Take));
				return EAction::Skip;
			}
			return Mode == ETheatreRouteBatchMode::Play ? EAction::Simulate : EAction::Write;
		}
		// INVALID (the rule's sentence), UNVERIFIED, the hard states, Unknown: the take's own reason, else its state.
		OutReason = !Take.Reason.IsEmpty() ? Take.Reason : FString::Printf(TEXT("its state is %s"), Take.StateString.IsEmpty() ? TEXT("unknown") : *Take.StateString);
		return EAction::Skip;
	}

	TArray<FString> OrderCast(const TArray<FString>& Cast, const FString& SelectedTab, const TMap<FString, TArray<FString>>& LeadersOf,
		const TArray<FString>& Group)
	{
		// The tie rule alone: selected tab, then group members (cast order), then the rest of the cast.
		TArray<FString> Preferred;
		if (!SelectedTab.IsEmpty() && Cast.Contains(SelectedTab))
		{
			Preferred.Add(SelectedTab);
		}
		for (const FString& Prim : Cast)
		{
			if (!Prim.IsEmpty() && Group.Contains(Prim))
			{
				Preferred.AddUnique(Prim);
			}
		}
		for (const FString& Prim : Cast)
		{
			if (!Prim.IsEmpty())
			{
				Preferred.AddUnique(Prim);
			}
		}

		// Depth-first in preference order: each prim's leaders (in preference order) are placed before it. Visiting marks a prim on entry,
		// so a cycle ends at the prim already being visited instead of looping.
		TArray<FString> Out;
		TSet<FString> Visited;
		TFunction<void(const FString&)> Visit = [&](const FString& Prim)
		{
			if (Visited.Contains(Prim))
			{
				return;
			}
			Visited.Add(Prim);
			if (const TArray<FString>* Leaders = LeadersOf.Find(Prim))
			{
				for (const FString& Candidate : Preferred)
				{
					if (Leaders->Contains(Candidate))
					{
						Visit(Candidate);
					}
				}
			}
			Out.Add(Prim);
		};
		for (const FString& Prim : Preferred)
		{
			Visit(Prim);
		}
		return Out;
	}

	TArray<FString> FollowersToRecheck(const TArray<FString>& Ordered, const TSet<FString>& Queued, const TSet<FString>& Pullable,
		const TMap<FString, TArray<FString>>& LeadersOf)
	{
		// Fixed point over the whole cast: a pulled prim pulls its own followers in turn (a chain c -> b -> a with only a dirty), whatever
		// order the cast lists them in. Bounded: each pass adds at least one prim or stops.
		TSet<FString> InBatch = Queued;
		TSet<FString> Pulled;
		bool bChanged = true;
		while (bChanged)
		{
			bChanged = false;
			for (const FString& Prim : Ordered)
			{
				if (Prim.IsEmpty() || InBatch.Contains(Prim) || !Pullable.Contains(Prim))
				{
					continue;
				}
				const TArray<FString>* Leaders = LeadersOf.Find(Prim);
				if (Leaders && Leaders->ContainsByPredicate([&InBatch](const FString& L) { return InBatch.Contains(L); }))
				{
					InBatch.Add(Prim);
					Pulled.Add(Prim);
					bChanged = true;
				}
			}
		}
		TArray<FString> Out;
		for (const FString& Prim : Ordered)
		{
			if (Pulled.Contains(Prim))
			{
				Out.AddUnique(Prim);
			}
		}
		return Out;
	}

	bool IsPullableForRecheck(EAction Action, ETheatreRouteBody Body)
	{
		return (Action == EAction::PlayRecording || Action == EAction::Nothing) && Body != ETheatreRouteBody::Unknown;
	}

	EKinematicRecheck KinematicRecheck(const TArray<FString>& LeaderPrims, const TArray<FTheatreRouteBatchItem>& Items,
		const TMap<FString, FString>& PrimOfTake, ETheatreRouteBatchMode Mode)
	{
		const bool bPlay = Mode == ETheatreRouteBatchMode::Play;
		for (const FTheatreRouteBatchItem& Item : Items)
		{
			const FString* Prim = PrimOfTake.Find(Item.TakePath);
			if (!Prim || Prim->IsEmpty() || !LeaderPrims.Contains(*Prim))
			{
				continue;
			}
			const bool bNewMotion = bPlay
				? (Item.State == ETheatreRouteBatchItemState::Simulated || Item.State == ETheatreRouteBatchItemState::Reused)
				: Item.State == ETheatreRouteBatchItemState::Written;
			if (bNewMotion)
			{
				return EKinematicRecheck::Run;
			}
		}
		return EKinematicRecheck::UpToDate;
	}

	FString BlockedByLeader(const TArray<FLeaderRef>& Leaders, const TArray<FTheatreRouteBatchItem>& Items, ETheatreRouteBatchMode Mode)
	{
		const bool bPlay = Mode == ETheatreRouteBatchMode::Play;
		for (const FLeaderRef& Leader : Leaders)
		{
			const FTheatreRouteBatchItem* Item = Items.FindByPredicate([&Leader](const FTheatreRouteBatchItem& I) { return I.TakePath == Leader.TakePath; });
			if (!Item || Leader.TakePath.IsEmpty())
			{
				continue; // not in this batch: its recording is what the bake reads (and refuses, in its own words, when it cannot)
			}
			switch (Item->State)
			{
			case ETheatreRouteBatchItemState::Simulated:
			case ETheatreRouteBatchItemState::Reused:
				if (bPlay)
				{
					continue;
				}
				break; // (a Record batch never leaves these - belt and braces: not recorded)
			case ETheatreRouteBatchItemState::Written:
			case ETheatreRouteBatchItemState::UpToDate:
				continue;
			default:
				break;
			}
			const FString Name = Leader.Name.IsEmpty() ? Leader.TakePath : Leader.Name;
			// MY call: the brief's sentence for Play; Record says "recorded", since a Record batch's leader may have simulated and then failed
			// to write.
			const TCHAR* What = Item->State == ETheatreRouteBatchItemState::NotActivated ? TEXT("was recorded but not activated")
				: bPlay ? TEXT("was not simulated") : TEXT("was not recorded");
			return FString::Printf(TEXT("waits for %s, which %s"), *Name, What);
		}
		return FString();
	}
}
