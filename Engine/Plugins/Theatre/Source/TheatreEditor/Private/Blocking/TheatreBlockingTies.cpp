// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreBlockingTies.h"

namespace TheatreBlockingTies
{
	namespace
	{
		/** Cast index for ordering; a prim outside the cast sorts after every cast member, by name. */
		struct FOrder
		{
			const TArray<FString>& Cast;
			int32 IndexOf(const FString& Prim) const
			{
				const int32 I = Cast.IndexOfByKey(Prim);
				return I == INDEX_NONE ? MAX_int32 : I;
			}
			bool Less(const FString& A, const FString& B) const
			{
				const int32 IA = IndexOf(A);
				const int32 IB = IndexOf(B);
				if (IA != IB)
				{
					return IA < IB;
				}
				return NameOf(A) < NameOf(B) || (NameOf(A) == NameOf(B) && A < B);
			}
		};

		bool SameLink(const FTieLink& A, const FTieLink& B)
		{
			return A.Kind == B.Kind && A.FollowerPrim == B.FollowerPrim && A.FollowerTake == B.FollowerTake && A.FollowerMark == B.FollowerMark
				&& A.LeaderPrim == B.LeaderPrim && A.LeaderTake == B.LeaderTake && A.LeaderMark == B.LeaderMark;
		}

		/** "a", "a and b", "a, b and c". */
		FString JoinAnd(const TArray<FString>& Names)
		{
			if (Names.Num() <= 1)
			{
				return Names.Num() == 1 ? Names[0] : FString();
			}
			TArray<FString> Head = Names;
			const FString Last = Head.Pop();
			return FString::Join(Head, TEXT(", ")) + TEXT(" and ") + Last;
		}

		FString Marks(int32 N)
		{
			return N == 1 ? FString(TEXT("1 mark")) : FString::Printf(TEXT("%d marks"), N);
		}

		/** The arrive-with half of a lane label: "arrives with X", "leads A, B" (empty when none). */
		TArray<FString> ArriveParts(const FTieGraph& Graph, const FString& Prim, const TArray<FString>& MemberOrder)
		{
			TArray<FString> Leaders;
			TArray<FString> Followers;
			for (const FTieLink& L : Graph.Links)
			{
				if (L.Kind != ETieKind::ArriveWith)
				{
					continue;
				}
				if (L.FollowerPrim == Prim && L.LeaderPrim != Prim)
				{
					Leaders.AddUnique(L.LeaderPrim);
				}
				if (L.LeaderPrim == Prim && L.FollowerPrim != Prim)
				{
					Followers.AddUnique(L.FollowerPrim);
				}
			}
			auto ByMemberOrder = [&MemberOrder](const FString& A, const FString& B)
			{
				const int32 IA = MemberOrder.IndexOfByKey(A);
				const int32 IB = MemberOrder.IndexOfByKey(B);
				return (IA == INDEX_NONE ? MAX_int32 : IA) < (IB == INDEX_NONE ? MAX_int32 : IB);
			};
			Leaders.StableSort(ByMemberOrder);
			Followers.StableSort(ByMemberOrder);
			TArray<FString> Parts;
			if (Leaders.Num() > 0)
			{
				Parts.Add(TEXT("arrives with ") + FString::JoinBy(Leaders, TEXT(", "), [](const FString& P) { return NameOf(P); }));
			}
			if (Followers.Num() > 0)
			{
				Parts.Add(TEXT("leads ") + FString::JoinBy(Followers, TEXT(", "), [](const FString& P) { return NameOf(P); }));
			}
			return Parts;
		}

		const TArray<FString>& MembersOf(const FTieGraph& Graph, const FString& Prim)
		{
			static const TArray<FString> None;
			const int32 G = Graph.GroupIndexOf(Prim);
			return Graph.Groups.IsValidIndex(G) ? Graph.Groups[G].Members : None;
		}
	}

	bool FTieGraph::GroupHasKind(int32 GroupIndex, ETieKind Kind) const
	{
		if (!Groups.IsValidIndex(GroupIndex))
		{
			return false;
		}
		for (const int32 L : Groups[GroupIndex].Links)
		{
			if (Links.IsValidIndex(L) && Links[L].Kind == Kind)
			{
				return true;
			}
		}
		return false;
	}

	FString NameOf(const FString& Prim)
	{
		int32 Slash = INDEX_NONE;
		return Prim.FindLastChar(TEXT('/'), Slash) ? Prim.Mid(Slash + 1) : Prim;
	}

	bool IsCharacterPrim(const FString& Prim)
	{
		return Prim.Contains(TEXT("/chr/"));
	}

	FTieGraph ComputeGraph(const TArray<FString>& CastCharacters, const TArray<FTieLink>& InLinks)
	{
		FTieGraph Graph;
		const FOrder Order{ CastCharacters };

		// De-duplicated links; a link from a character to itself is not a tie between two characters (theatre_py refuses it as
		// SYNC_SAME_CHARACTER / PAIR_SAME_CHARACTER; it is left out here rather than drawn as a loop).
		for (const FTieLink& L : InLinks)
		{
			if (L.FollowerPrim.IsEmpty() || L.LeaderPrim.IsEmpty() || L.FollowerPrim == L.LeaderPrim)
			{
				continue;
			}
			if (!Graph.Links.ContainsByPredicate([&L](const FTieLink& E) { return SameLink(E, L); }))
			{
				Graph.Links.Add(L);
			}
		}

		// Union-find over prims.
		TMap<FString, FString> Parent;
		TFunction<FString(const FString&)> Find = [&Parent, &Find](const FString& X) -> FString
		{
			// By value: the recursion may add to Parent and move its storage.
			const FString Up = Parent.FindOrAdd(X, X);
			if (Up == X)
			{
				return X;
			}
			const FString Root = Find(Up);
			Parent[X] = Root;
			return Root;
		};
		for (const FTieLink& L : Graph.Links)
		{
			const FString A = Find(L.FollowerPrim);
			const FString B = Find(L.LeaderPrim);
			if (A != B)
			{
				// Keep the earlier (cast order) prim as the representative: deterministic.
				if (Order.Less(A, B))
				{
					Parent[B] = A;
				}
				else
				{
					Parent[A] = B;
				}
			}
		}

		// Components, each with its links.
		TMap<FString, TArray<FString>> MembersByRoot;
		TMap<FString, TArray<int32>> LinksByRoot;
		for (int32 I = 0; I < Graph.Links.Num(); ++I)
		{
			const FTieLink& L = Graph.Links[I];
			const FString R = Find(L.FollowerPrim);
			MembersByRoot.FindOrAdd(R).AddUnique(L.FollowerPrim);
			MembersByRoot.FindOrAdd(R).AddUnique(L.LeaderPrim);
			LinksByRoot.FindOrAdd(R).Add(I);
		}

		for (TPair<FString, TArray<FString>>& Pair : MembersByRoot)
		{
			TArray<FString> Members = Pair.Value;
			Members.Sort([&Order](const FString& A, const FString& B) { return Order.Less(A, B); });
			const TArray<int32>& GroupLinks = LinksByRoot.FindChecked(Pair.Key);

			// Who follows whom (follower -> leaders) and who leads whom (leader -> followers), within the group.
			TMap<FString, TArray<FString>> LeadersOf;
			TMap<FString, TArray<FString>> FollowersOf;
			for (const int32 LI : GroupLinks)
			{
				const FTieLink& L = Graph.Links[LI];
				LeadersOf.FindOrAdd(L.FollowerPrim).AddUnique(L.LeaderPrim);
				FollowersOf.FindOrAdd(L.LeaderPrim).AddUnique(L.FollowerPrim);
			}
			auto CountWaiting = [&FollowersOf](const FString& Prim)
			{
				TSet<FString> Seen;
				TArray<FString> Stack = { Prim };
				while (Stack.Num() > 0)
				{
					const FString P = Stack.Pop();
					if (const TArray<FString>* F = FollowersOf.Find(P))
					{
						for (const FString& X : *F)
						{
							if (X != Prim && !Seen.Contains(X))
							{
								Seen.Add(X);
								Stack.Add(X);
							}
						}
					}
				}
				return Seen.Num();
			};

			// Root: follows nobody; several -> most waiting on it, then cast order; none (a loop) -> first in cast order.
			TArray<FString> Roots;
			for (const FString& M : Members)
			{
				if (!LeadersOf.Contains(M))
				{
					Roots.Add(M);
				}
			}
			Roots.StableSort([&CountWaiting](const FString& A, const FString& B) { return CountWaiting(A) > CountWaiting(B); });
			FTieGroup Group;
			Group.RootLeader = Roots.Num() > 0 ? Roots[0] : Members[0];
			Group.Links = GroupLinks;

			// Member order: from the roots (the chosen root first), leaders before their followers (breadth first), followers in cast
			// order; anything not reached (a loop) appended in cast order.
			TArray<FString> Queue;
			Queue.Add(Group.RootLeader);
			for (const FString& R : Roots)
			{
				Queue.AddUnique(R);
			}
			for (int32 Q = 0; Q < Queue.Num(); ++Q)
			{
				Group.Members.AddUnique(Queue[Q]);
				if (const TArray<FString>* F = FollowersOf.Find(Queue[Q]))
				{
					TArray<FString> Next = *F;
					Next.Sort([&Order](const FString& A, const FString& B) { return Order.Less(A, B); });
					for (const FString& X : Next)
					{
						if (!Group.Members.Contains(X) && !Queue.Contains(X))
						{
							Queue.Add(X);
						}
					}
				}
			}
			for (const FString& M : Members)
			{
				Group.Members.AddUnique(M);
			}
			Graph.Groups.Add(MoveTemp(Group));
		}

		// Groups by their earliest member in cast order.
		Graph.Groups.Sort([&Order](const FTieGroup& A, const FTieGroup& B)
		{
			FString MinA = A.Members[0];
			for (const FString& M : A.Members) { if (Order.Less(M, MinA)) { MinA = M; } }
			FString MinB = B.Members[0];
			for (const FString& M : B.Members) { if (Order.Less(M, MinB)) { MinB = M; } }
			return Order.Less(MinA, MinB);
		});
		for (int32 G = 0; G < Graph.Groups.Num(); ++G)
		{
			for (const FString& M : Graph.Groups[G].Members)
			{
				Graph.GroupOf.Add(M, G);
			}
		}
		for (const FString& C : CastCharacters)
		{
			if (!Graph.GroupOf.Contains(C))
			{
				Graph.Untied.AddUnique(C);
			}
		}
		return Graph;
	}

	// ---- colours ----

	int32 PaletteSize()
	{
		return 8;
	}

	FLinearColor PaletteColour(int32 Index)
	{
		// MY call: eight hues far from the mark styles' grey / amber / red (warnings) and from each other; sRGB-authored.
		static const FColor Palette[] = {
			FColor(0x2E, 0xC4, 0xB6), // teal
			FColor(0xE8, 0x5D, 0xC8), // magenta
			FColor(0x6F, 0xA8, 0xFF), // sky blue
			FColor(0x9B, 0xE5, 0x4A), // lime
			FColor(0xB3, 0x8C, 0xFF), // violet
			FColor(0xFF, 0x8A, 0x65), // coral
			FColor(0x4D, 0xD0, 0xE1), // cyan
			FColor(0xF0, 0xD0, 0x5A), // pale gold
		};
		const int32 N = UE_ARRAY_COUNT(Palette);
		const int32 I = ((Index % N) + N) % N;
		return FLinearColor(Palette[I]);
	}

	void AssignColours(FTieGraph& Graph, TMap<FString, int32>& InOutColourOf)
	{
		TSet<int32> Used;
		// First pass: groups that can keep a colour (root's, else a member's) that no earlier group took.
		for (FTieGroup& G : Graph.Groups)
		{
			G.Colour = INDEX_NONE;
			TArray<FString> Candidates = { G.RootLeader };
			Candidates.Append(G.Members);
			for (const FString& P : Candidates)
			{
				if (const int32* Old = InOutColourOf.Find(P); Old && !Used.Contains(*Old))
				{
					G.Colour = *Old;
					Used.Add(*Old);
					break;
				}
			}
		}
		// Second pass: the lowest free index (past the palette, indices keep counting and the colour cycles).
		for (FTieGroup& G : Graph.Groups)
		{
			if (G.Colour != INDEX_NONE)
			{
				continue;
			}
			int32 Index = 0;
			while (Used.Contains(Index))
			{
				++Index;
			}
			G.Colour = Index;
			Used.Add(Index);
		}
		InOutColourOf.Reset();
		for (const FTieGroup& G : Graph.Groups)
		{
			for (const FString& M : G.Members)
			{
				InOutColourOf.Add(M, G.Colour);
			}
		}
	}

	// ---- words ----

	FString GroupName(const FTieGraph& Graph, int32 GroupIndex)
	{
		if (!Graph.Groups.IsValidIndex(GroupIndex))
		{
			return FString();
		}
		return FString::JoinBy(Graph.Groups[GroupIndex].Members, TEXT(" + "), [](const FString& P) { return NameOf(P); });
	}

	FString TiesRowText(const FTieGraph& Graph, int32 GroupIndex)
	{
		if (!Graph.Groups.IsValidIndex(GroupIndex))
		{
			return FString();
		}
		const FTieGroup& G = Graph.Groups[GroupIndex];
		TArray<FString> Clauses;

		// "Arrive with": one clause per leader, in member order.
		for (const FString& Leader : G.Members)
		{
			TArray<FString> Followers;
			TMap<FString, TSet<FString>> MarksOf;
			TSet<FString> OtherTake;
			for (const int32 LI : G.Links)
			{
				const FTieLink& L = Graph.Links[LI];
				if (L.Kind == ETieKind::ArriveWith && L.LeaderPrim == Leader)
				{
					Followers.AddUnique(L.FollowerPrim);
					MarksOf.FindOrAdd(L.FollowerPrim).Add(L.FollowerMark);
					if (!L.bLeaderTakeIsChosen)
					{
						OtherTake.Add(L.FollowerPrim);
					}
				}
			}
			if (Followers.Num() == 0)
			{
				continue;
			}
			Followers.StableSort([&G](const FString& A, const FString& B) { return G.Members.IndexOfByKey(A) < G.Members.IndexOfByKey(B); });
			bool bSame = true;
			const int32 First = MarksOf[Followers[0]].Num();
			for (const FString& F : Followers)
			{
				bSame &= MarksOf[F].Num() == First;
			}
			FString Counts;
			if (Followers.Num() == 1)
			{
				Counts = Marks(First);
			}
			else if (bSame)
			{
				Counts = Marks(First) + TEXT(" each");
			}
			else
			{
				Counts = FString::JoinBy(Followers, TEXT(", "), [&MarksOf](const FString& F) { return NameOf(F) + TEXT(" ") + Marks(MarksOf[F].Num()); });
			}
			FString Clause = FString::Printf(TEXT("%s leads %s - arrive with (%s)"), *NameOf(Leader),
				*FString::JoinBy(Followers, TEXT(", "), [](const FString& P) { return NameOf(P); }), *Counts);
			if (OtherTake.Num() > 0)
			{
				Clause += FString::Printf(TEXT(" (names %s's other take)"), *NameOf(Leader));
			}
			Clauses.Add(Clause);
		}

		// Takedowns: one clause per attacker -> victim.
		TArray<FString> Seen;
		for (const int32 LI : G.Links)
		{
			const FTieLink& L = Graph.Links[LI];
			if (L.Kind != ETieKind::Takedown)
			{
				continue;
			}
			FString Clause = FString::Printf(TEXT("%s attacks %s - takedown"), *NameOf(L.FollowerPrim), *NameOf(L.LeaderPrim));
			if (!L.TakedownLabel.IsEmpty())
			{
				Clause += FString::Printf(TEXT(" (%s)"), *L.TakedownLabel);
			}
			if (!L.bLeaderTakeIsChosen)
			{
				Clause += FString::Printf(TEXT(" (names %s's other take)"), *NameOf(L.LeaderPrim));
			}
			if (!Seen.Contains(Clause))
			{
				Seen.Add(Clause);
				Clauses.Add(Clause);
			}
		}
		return FString::Join(Clauses, TEXT("; "));
	}

	FString LaneLabel(const FTieGraph& Graph, const FString& Prim)
	{
		const TArray<FString>& Order = MembersOf(Graph, Prim);
		TArray<FString> Parts = ArriveParts(Graph, Prim, Order);
		TArray<FString> Victims;
		TArray<FString> Attackers;
		for (const FTieLink& L : Graph.Links)
		{
			if (L.Kind != ETieKind::Takedown)
			{
				continue;
			}
			if (L.FollowerPrim == Prim)
			{
				Victims.AddUnique(L.LeaderPrim);
			}
			if (L.LeaderPrim == Prim)
			{
				Attackers.AddUnique(L.FollowerPrim);
			}
		}
		if (Victims.Num() > 0)
		{
			Parts.Add(TEXT("attacks ") + FString::JoinBy(Victims, TEXT(", "), [](const FString& P) { return NameOf(P); }));
		}
		if (Attackers.Num() > 0)
		{
			Parts.Add(TEXT("taken down by ") + FString::JoinBy(Attackers, TEXT(", "), [](const FString& P) { return NameOf(P); }));
		}
		return FString::Join(Parts, TEXT(", "));
	}

	FString UntiedLine(const FTieGraph& Graph)
	{
		if (Graph.Untied.Num() == 0)
		{
			return FString();
		}
		return TEXT("No ties: ") + FString::JoinBy(Graph.Untied, TEXT(", "), [](const FString& P) { return NameOf(P); });
	}

	TArray<FTogetherLine> TogetherNote(const FTieGraph& Graph, const TArray<FString>& Selected, const FString& Leader)
	{
		TArray<FString> Lines;
		bool bFirstIsWarning = false;
		if (Selected.Num() < 2 || Leader.IsEmpty())
		{
			return {};
		}
		const int32 LeaderGroup = Graph.GroupIndexOf(Leader);
		TArray<FString> NotTied;
		for (const FString& M : Selected)
		{
			if (M != Leader && (LeaderGroup == INDEX_NONE || Graph.GroupIndexOf(M) != LeaderGroup))
			{
				NotTied.Add(M);
			}
		}
		TArray<FString> Names;
		for (const FString& M : NotTied)
		{
			Names.Add(NameOf(M));
		}
		bFirstIsWarning = NotTied.Num() > 0;
		if (NotTied.Num() == 1)
		{
			Lines.Add(FString::Printf(TEXT("%s and %s are not tied: + Row will tie them (%s leads)"), *Names[0], *NameOf(Leader), *NameOf(Leader)));
		}
		else if (NotTied.Num() > 1)
		{
			Lines.Add(FString::Printf(TEXT("%s are not tied to %s: + Row will tie them (%s leads)"), *JoinAnd(Names), *NameOf(Leader), *NameOf(Leader)));
		}
		// A member not tied to the leader but tied by "Arrive with" to someone else.
		for (const FString& M : NotTied)
		{
			const TArray<FString> Parts = ArriveParts(Graph, M, MembersOf(Graph, M));
			if (Parts.Num() > 0)
			{
				Lines.Add(FString::Printf(TEXT("%s already %s"), *NameOf(M), *FString::Join(Parts, TEXT(", "))));
			}
		}
		// Members in a takedown.
		for (const FString& M : Selected)
		{
			for (const FTieLink& L : Graph.Links)
			{
				if (L.Kind != ETieKind::Takedown)
				{
					continue;
				}
				FString Line;
				if (L.LeaderPrim == M)
				{
					Line = FString::Printf(TEXT("%s is already in %s's takedown - rows can still be added"), *NameOf(M), *NameOf(L.FollowerPrim));
				}
				else if (L.FollowerPrim == M)
				{
					Line = FString::Printf(TEXT("%s already attacks %s - rows can still be added"), *NameOf(M), *NameOf(L.LeaderPrim));
				}
				if (!Line.IsEmpty())
				{
					Lines.AddUnique(Line);
				}
			}
		}
		if (NotTied.Num() == 0 && LeaderGroup != INDEX_NONE)
		{
			Lines.Insert(TEXT("Already tied: ") + TiesRowText(Graph, LeaderGroup), 0);
		}
		TArray<FTogetherLine> Out;
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			Out.Add({ Lines[I], I == 0 && bFirstIsWarning });
		}
		return Out;
	}

	TArray<FTieChip> TieChips(const FTieGraph& Graph, int32 GroupIndex)
	{
		TArray<FTieChip> Chips;
		if (!Graph.Groups.IsValidIndex(GroupIndex))
		{
			return Chips;
		}
		const FTieGroup& G = Graph.Groups[GroupIndex];
		// U+2192 RIGHTWARDS ARROW (in the engine's default Roboto face; the kind word tells "with" from "takedown", MY call: one arrow glyph,
		// not a solid / dashed pair whose second glyph may not be in the font).
		const FString Arrow = TEXT(" → ");
		const FString Dot = TEXT(" · ");
		auto OtherTip = [](const FString& LeaderPrim)
		{
			return FString::Printf(TEXT("\nThe tie names a take the tray does not show for %s (not the one that plays here): pick that take, or tie again."), *NameOf(LeaderPrim));
		};

		// The long clauses, for the arrive-with tooltips (TiesRowText lists one per leader with followers first, in this same member loop).
		TArray<FString> Clauses;
		TiesRowText(Graph, GroupIndex).ParseIntoArray(Clauses, TEXT("; "));
		int32 ClauseIndex = 0;

		for (const FString& Leader : G.Members)
		{
			TArray<FString> Followers;
			bool bOther = false;
			for (const int32 LI : G.Links)
			{
				const FTieLink& L = Graph.Links[LI];
				if (L.Kind == ETieKind::ArriveWith && L.LeaderPrim == Leader)
				{
					Followers.AddUnique(L.FollowerPrim);
					bOther |= !L.bLeaderTakeIsChosen;
				}
			}
			if (Followers.Num() == 0)
			{
				continue;
			}
			Followers.StableSort([&G](const FString& A, const FString& B) { return G.Members.IndexOfByKey(A) < G.Members.IndexOfByKey(B); });
			FTieChip Chip;
			Chip.Kind = ETieKind::ArriveWith;
			Chip.bOtherTake = bOther;
			Chip.Text = NameOf(Leader) + Arrow + FString::JoinBy(Followers, TEXT(", "), [](const FString& P) { return NameOf(P); }) + Dot + TEXT("with");
			Chip.Tooltip = Clauses.IsValidIndex(ClauseIndex) ? Clauses[ClauseIndex] : Chip.Text;
			if (bOther)
			{
				// The clause already ends "(names X's other take)": the chip's glyph needs the sentence that explains it.
				Chip.Tooltip += OtherTip(Leader);
			}
			++ClauseIndex;
			Chips.Add(MoveTemp(Chip));
		}

		TArray<FString> Seen;
		for (const int32 LI : G.Links)
		{
			const FTieLink& L = Graph.Links[LI];
			if (L.Kind != ETieKind::Takedown)
			{
				continue;
			}
			FTieChip Chip;
			Chip.Kind = ETieKind::Takedown;
			Chip.bOtherTake = !L.bLeaderTakeIsChosen;
			Chip.Text = NameOf(L.FollowerPrim) + Arrow + NameOf(L.LeaderPrim) + Dot + TEXT("takedown");
			const FString Key = Chip.Text + (Chip.bOtherTake ? TEXT("!") : TEXT(""));
			if (Seen.Contains(Key))
			{
				continue;
			}
			Seen.Add(Key);
			// TiesRowText's takedown clause, built the same way.
			Chip.Tooltip = FString::Printf(TEXT("%s attacks %s - takedown"), *NameOf(L.FollowerPrim), *NameOf(L.LeaderPrim));
			if (!L.TakedownLabel.IsEmpty())
			{
				Chip.Tooltip += FString::Printf(TEXT(" (%s)"), *L.TakedownLabel);
			}
			if (Chip.bOtherTake)
			{
				Chip.Tooltip += OtherTip(L.LeaderPrim);
			}
			Chips.Add(MoveTemp(Chip));
		}
		return Chips;
	}

	FTogetherSummary TogetherSummary(const FTieGraph& Graph, const TArray<FString>& Selected, const FString& Leader)
	{
		FTogetherSummary Out;
		const TArray<FTogetherLine> Lines = TogetherNote(Graph, Selected, Leader);
		if (Lines.Num() == 0)
		{
			return Out;
		}
		Out.Tooltip = FString::JoinBy(Lines, TEXT("\n"), [](const FTogetherLine& L) { return L.Text; });
		const int32 LeaderGroup = Graph.GroupIndexOf(Leader);
		TArray<FString> NotTied;
		for (const FString& M : Selected)
		{
			if (M != Leader && (LeaderGroup == INDEX_NONE || Graph.GroupIndexOf(M) != LeaderGroup))
			{
				NotTied.Add(NameOf(M));
			}
		}
		bool bTakedown = false;
		for (const FString& M : Selected)
		{
			for (const FTieLink& L : Graph.Links)
			{
				bTakedown |= L.Kind == ETieKind::Takedown && (L.LeaderPrim == M || L.FollowerPrim == M);
			}
		}
		if (NotTied.Num() > 0)
		{
			Out.Text = FString::Printf(TEXT("+ Row will tie %s to %s"), *FString::Join(NotTied, TEXT(", ")), *NameOf(Leader));
			Out.bWarning = true;
		}
		else
		{
			Out.Text = bTakedown ? FString(TEXT("already tied - rows can still be added")) : FString(TEXT("already tied"));
		}
		return Out;
	}

	FTogetherSummary RowMismatchLine(const TArray<FString>& NamesAndCounts)
	{
		FTogetherSummary Out;
		Out.Text = TEXT("rows: marks don't line up");
		Out.Tooltip = FString::Printf(TEXT("These pass-through marks are no longer a row - the characters have different numbers of them (%s); they move alone."),
			*FString::Join(NamesAndCounts, TEXT(", ")));
		Out.bWarning = true;
		return Out;
	}

	ERowAction RowAction(const FTieGraph& Graph, int32 GroupIndex, FString& OutFocus)
	{
		OutFocus.Reset();
		if (!Graph.Groups.IsValidIndex(GroupIndex))
		{
			return ERowAction::FocusPair;
		}
		if (Graph.GroupHasKind(GroupIndex, ETieKind::ArriveWith))
		{
			OutFocus = Graph.Groups[GroupIndex].RootLeader;
			return ERowAction::SelectTogether;
		}
		for (const int32 LI : Graph.Groups[GroupIndex].Links)
		{
			if (Graph.Links[LI].Kind == ETieKind::Takedown)
			{
				OutFocus = Graph.Links[LI].FollowerPrim;
				break;
			}
		}
		return ERowAction::FocusPair;
	}

	// ---- cast on Enter ----

	FCastSeed SeedCast(const FCastSeedInput& Input)
	{
		FCastSeed Out;
		TSet<FString> WithTakes;
		for (const FString& P : Input.WithTakes)
		{
			if (!P.IsEmpty() && IsCharacterPrim(P))
			{
				WithTakes.Add(P);
			}
		}
		TSet<FString> KinematicWithTakes;
		for (const FString& P : Input.KinematicWithTakes)
		{
			if (!P.IsEmpty() && !IsCharacterPrim(P))
			{
				KinematicWithTakes.Add(P);
			}
		}
		auto Reason = [&Input, &WithTakes, &KinematicWithTakes](const FString& P)
		{
			TArray<FString> Why;
			if (WithTakes.Contains(P) || KinematicWithTakes.Contains(P)) { Why.Add(TEXT("take")); }
			if (Input.Persisted.Contains(P)) { Why.Add(TEXT("remembered")); }
			if (Input.Selection.Contains(P)) { Why.Add(TEXT("selected")); }
			return FString::Join(Why, TEXT(", "));
		};
		auto Add = [&Out, &Reason](const FString& P)
		{
			if (!P.IsEmpty() && !Out.Cast.Contains(P))
			{
				Out.Cast.Add(P);
				Out.Why.Add(Reason(P));
			}
		};

		// 1. Characters with takes, then 1b. props / cameras with takes; each in the remembered cast's order, then the ones the remembered
		//    cast does not have, by name (stable whatever order the projection lists them in).
		auto AddWithTakes = [&Input, &Out, &Add](const TSet<FString>& Set)
		{
			for (const FString& P : Input.Persisted)
			{
				if (Set.Contains(P))
				{
					Add(P);
				}
			}
			TArray<FString> NewOnes;
			for (const FString& P : Set)
			{
				if (!Out.Cast.Contains(P))
				{
					NewOnes.Add(P);
				}
			}
			NewOnes.Sort([](const FString& A, const FString& B) { return NameOf(A) < NameOf(B) || (NameOf(A) == NameOf(B) && A < B); });
			for (const FString& P : NewOnes)
			{
				Add(P);
			}
		};
		AddWithTakes(WithTakes);
		AddWithTakes(KinematicWithTakes);
		// 2. Everything else: remembered, then selected.
		for (const FString& P : Input.Persisted)
		{
			Add(P);
		}
		for (const FString& P : Input.Selection)
		{
			Add(P);
		}

		for (const FString& P : Input.Selection)
		{
			if (IsCharacterPrim(P) && Out.Cast.Contains(P))
			{
				Out.Focus = P;
				Out.bFocusFromSelection = true;
				break;
			}
		}
		if (Out.Focus.IsEmpty())
		{
			for (const FString& P : Out.Cast)
			{
				if (WithTakes.Contains(P))
				{
					Out.Focus = P;
					break;
				}
			}
		}
		return Out;
	}
}
