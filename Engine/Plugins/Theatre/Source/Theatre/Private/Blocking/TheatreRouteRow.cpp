// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreRouteRow.h"

namespace TheatreRouteRow
{
	namespace
	{
		/** The horizontal unit part of V; zero when it has no horizontal length. */
		FVector RowHorizontalUnit(const FVector& V)
		{
			return FVector(V.X, V.Y, 0.0).GetSafeNormal();
		}

		FString RowMemberName(const FRowMemberInput& Member)
		{
			return Member.DisplayName.IsEmpty() ? Member.TakePath : Member.DisplayName;
		}

		/** Mark index of Name in Member's marks; INDEX_NONE when absent (the first one when a name repeats). */
		int32 RowFindMark(const FRowMemberInput& Member, const FString& Name)
		{
			return Member.Marks.IndexOfByPredicate([&Name](const FRowMarkInput& Mark) { return Mark.Name == Name; });
		}

		/** Member index per take path (the first member when a take repeats). */
		TMap<FString, int32> RowMemberOfTake(const TArray<FRowMemberInput>& Members)
		{
			TMap<FString, int32> Out;
			for (int32 M = 0; M < Members.Num(); ++M)
			{
				if (!Members[M].TakePath.IsEmpty() && !Out.Contains(Members[M].TakePath))
				{
					Out.Add(Members[M].TakePath, M);
				}
			}
			return Out;
		}

		/** "0 stays 0" (15.7): never a -0 that would print as "-0.00 s". */
		double RowCleanZero(double Seconds)
		{
			return Seconds == 0.0 ? 0.0 : Seconds;
		}

		/** Union-find over mark nodes (path halving; deterministic: the lower node id is always the root). */
		struct FRowUnionFind
		{
			TArray<int32> Parent;

			int32 Add()
			{
				return Parent.Add(Parent.Num());
			}
			int32 Find(int32 Node)
			{
				while (Parent[Node] != Node)
				{
					Parent[Node] = Parent[Parent[Node]];
					Node = Parent[Node];
				}
				return Node;
			}
			void Union(int32 A, int32 B)
			{
				A = Find(A);
				B = Find(B);
				if (A != B)
				{
					Parent[FMath::Max(A, B)] = FMath::Min(A, B);
				}
			}
		};
	}

	const TCHAR* LexToString(ESyncPolicy Policy)
	{
		return Policy == ESyncPolicy::StopsAndGoal ? TEXT("stops") : TEXT("every");
	}

	bool TryParseSyncPolicy(const FString& Text, ESyncPolicy& Out)
	{
		// Case-sensitive: FString's operator== ignores case, and the persisted words are the row-sync atomic's exact ones.
		if (Text.Equals(TEXT("every"), ESearchCase::CaseSensitive))
		{
			Out = ESyncPolicy::EveryMark;
			return true;
		}
		if (Text.Equals(TEXT("stops"), ESearchCase::CaseSensitive))
		{
			Out = ESyncPolicy::StopsAndGoal;
			return true;
		}
		return false;
	}

	// ---- 1. layout --------------------------------------------------------------------------------------------------------------

	FVector RightOf(const FVector& Direction)
	{
		const FVector H = RowHorizontalUnit(Direction);
		return FVector(-H.Y, H.X, 0.0);
	}

	FVector DirectionFromRight(const FVector& Right)
	{
		const FVector H = RowHorizontalUnit(Right);
		return FVector(H.Y, -H.X, 0.0);
	}

	TArray<int32> OrderLeftToRight(const TArray<FVector>& Locations, const FVector& Right)
	{
		const FVector R = RowHorizontalUnit(Right);
		TArray<int32> Order;
		Order.Reserve(Locations.Num());
		for (int32 I = 0; I < Locations.Num(); ++I)
		{
			Order.Add(I);
		}
		Order.StableSort([&Locations, &R](int32 A, int32 B)
		{
			return Locations[A].X * R.X + Locations[A].Y * R.Y < Locations[B].X * R.X + Locations[B].Y * R.Y;
		});
		return Order;
	}

	FVector SlotLocation(const FVector& Centre, const FVector& Right, int32 Index, int32 Count, double SpacingCm)
	{
		const double Along = (static_cast<double>(Index) - 0.5 * static_cast<double>(Count - 1)) * SpacingCm;
		return Centre + RowHorizontalUnit(Right) * Along;
	}

	FRowLayout LayoutRow(const FRowLayoutInput& Input)
	{
		FRowLayout Out;
		const int32 N = Input.AnchorLocations.Num();
		if (N == 0)
		{
			return Out;
		}
		for (const FVector& Anchor : Input.AnchorLocations)
		{
			Out.Centroid += Anchor;
		}
		Out.Centroid /= static_cast<double>(N);

		const FVector ToClick(Input.Click.X - Out.Centroid.X, Input.Click.Y - Out.Centroid.Y, 0.0);
		if (ToClick.Size2D() > GDegenerateDirectionCm)
		{
			Out.Source = EDirectionSource::Travel;
			Out.Direction = RowHorizontalUnit(ToClick);
		}
		else
		{
			// 15.5: the previous row's across axis, else the camera's right. Neither horizontal (a camera rolled 90 degrees): +X travel,
			// +Y right - MY last fallback so a row always has an axis; the dotted preview shows it before the click.
			const FVector Previous = Input.PreviousRight.IsSet() ? RowHorizontalUnit(Input.PreviousRight.GetValue()) : FVector::ZeroVector;
			const FVector Camera = RowHorizontalUnit(Input.CameraRight);
			if (!Previous.IsNearlyZero())
			{
				Out.Source = EDirectionSource::PreviousRow;
				Out.Direction = DirectionFromRight(Previous);
			}
			else if (!Camera.IsNearlyZero())
			{
				Out.Source = EDirectionSource::CameraRight;
				Out.Direction = DirectionFromRight(Camera);
			}
			else
			{
				Out.Source = EDirectionSource::WorldDefault;
				Out.Direction = FVector(1.0, 0.0, 0.0);
			}
		}
		Out.Right = RightOf(Out.Direction);

		// "As they stand" (15.5): order by where each member is NOW along the new across axis, so nobody crosses lanes on a turn.
		Out.LeftToRight = OrderLeftToRight(Input.AnchorLocations, Out.Right);
		Out.SlotOfMember.SetNum(N);
		for (int32 Slot = 0; Slot < N; ++Slot)
		{
			Out.SlotOfMember[Out.LeftToRight[Slot]] = SlotLocation(Input.Click, Out.Right, Slot, N, Input.SpacingCm);
		}
		return Out;
	}

	// ---- 2. membership ----------------------------------------------------------------------------------------------------------

	int32 FRow::NumMembersPresent() const
	{
		int32 Count = 0;
		for (const int32 Index : MarkIndexByMember)
		{
			Count += Index != INDEX_NONE ? 1 : 0;
		}
		return Count;
	}

	int32 FRowMembership::FindRow(int32 MemberIndex, int32 MarkIndex) const
	{
		for (int32 R = 0; R < Rows.Num(); ++R)
		{
			if (Rows[R].MarkIndexByMember.IsValidIndex(MemberIndex) && Rows[R].MarkIndexByMember[MemberIndex] == MarkIndex
				&& MarkIndex != INDEX_NONE)
			{
				return R;
			}
		}
		return INDEX_NONE;
	}

	FRowMembership ComputeMembership(const TArray<FRowMemberInput>& Members)
	{
		FRowMembership Out;
		const int32 N = Members.Num();
		if (N < 2)
		{
			return Out;
		}
		// Nodes: every member mark first (flat ids), then one extra node per leader mark that is not a member mark (a leader outside the
		// selection, or a name that no longer exists) so followers naming the same outside mark still meet.
		FRowUnionFind Sets;
		TMap<FString, int32> NodeOfKey;
		TArray<TPair<int32, int32>> MarkOfNode; // (member, mark); (INDEX_NONE, INDEX_NONE) for an extra node
		TArray<TArray<int32>> NodeOfMark;
		TArray<bool> bLinked;
		auto KeyOf = [](const FString& Take, const FString& Mark) { return Take + TEXT("\n") + Mark; };
		NodeOfMark.SetNum(N);
		for (int32 M = 0; M < N; ++M)
		{
			for (int32 I = 0; I < Members[M].Marks.Num(); ++I)
			{
				const int32 Node = Sets.Add();
				MarkOfNode.Add(TPair<int32, int32>(M, I));
				bLinked.Add(false);
				NodeOfMark[M].Add(Node);
				const FString Key = KeyOf(Members[M].TakePath, Members[M].Marks[I].Name);
				if (!NodeOfKey.Contains(Key))
				{
					NodeOfKey.Add(Key, Node);
				}
			}
		}
		for (int32 M = 0; M < N; ++M)
		{
			for (int32 I = 1; I < Members[M].Marks.Num(); ++I)
			{
				const FRowMarkInput& Mark = Members[M].Marks[I];
				if (!Mark.HasSync())
				{
					continue;
				}
				const int32 Follower = NodeOfMark[M][I];
				bLinked[Follower] = true;
				if (Mark.SyncLeaderTakePath == Members[M].TakePath)
				{
					continue; // SYNC_SAME_CHARACTER: synced, but joins nothing
				}
				const FString Key = KeyOf(Mark.SyncLeaderTakePath, Mark.SyncLeaderMark);
				int32 Target = INDEX_NONE;
				if (const int32* Found = NodeOfKey.Find(Key))
				{
					Target = *Found;
				}
				else
				{
					Target = Sets.Add();
					MarkOfNode.Add(TPair<int32, int32>(INDEX_NONE, INDEX_NONE));
					bLinked.Add(false);
					NodeOfKey.Add(Key, Target);
				}
				bLinked[Target] = true;
				Sets.Union(Follower, Target);
			}
		}

		// Components -> synced rows. START (index 0) never joins a row.
		TMap<int32, TArray<int32>> MarksOfRoot;
		TArray<int32> RootOrder;
		for (int32 Node = 0; Node < MarkOfNode.Num(); ++Node)
		{
			if (MarkOfNode[Node].Key == INDEX_NONE || MarkOfNode[Node].Value == 0 || !bLinked[Node])
			{
				continue;
			}
			const int32 Root = Sets.Find(Node);
			if (!MarksOfRoot.Contains(Root))
			{
				RootOrder.Add(Root);
			}
			MarksOfRoot.FindOrAdd(Root).Add(Node);
		}
		for (const int32 Root : RootOrder)
		{
			const TArray<int32>& Nodes = MarksOfRoot[Root];
			FRow Row;
			Row.Source = ERowSource::Synced;
			Row.MarkIndexByMember.Init(INDEX_NONE, N);
			bool bAmbiguous = false;
			for (const int32 Node : Nodes)
			{
				const int32 M = MarkOfNode[Node].Key;
				if (Row.MarkIndexByMember[M] != INDEX_NONE)
				{
					bAmbiguous = true;
				}
				Row.MarkIndexByMember[M] = MarkOfNode[Node].Value;
			}
			if (bAmbiguous)
			{
				for (const int32 Node : Nodes)
				{
					Out.AmbiguousMarks.Add(MarkOfNode[Node]);
				}
				continue;
			}
			if (Row.NumMembersPresent() >= 2)
			{
				Out.Rows.Add(MoveTemp(Row));
			}
		}

		// Ordinal rows between FULL rows (15.4 rule 2).
		TArray<int32> Full;
		for (int32 R = 0; R < Out.Rows.Num(); ++R)
		{
			if (Out.Rows[R].NumMembersPresent() == N)
			{
				Full.Add(R);
			}
		}
		Full.StableSort([&Out](int32 A, int32 B) { return Out.Rows[A].MarkIndexByMember[0] < Out.Rows[B].MarkIndexByMember[0]; });
		for (int32 M = 0; M < N && !Out.bFullRowsCrossed; ++M)
		{
			for (int32 K = 1; K < Full.Num(); ++K)
			{
				if (Out.Rows[Full[K]].MarkIndexByMember[M] <= Out.Rows[Full[K - 1]].MarkIndexByMember[M])
				{
					Out.bFullRowsCrossed = true;
					break;
				}
			}
		}
		if (!Out.bFullRowsCrossed)
		{
			TArray<FRow> OrdinalRows;
			for (int32 Interval = 0; Interval <= Full.Num(); ++Interval)
			{
				TArray<TArray<int32>> Unsynced;
				Unsynced.SetNum(N);
				for (int32 M = 0; M < N; ++M)
				{
					const int32 From = Interval == 0 ? 0 : Out.Rows[Full[Interval - 1]].MarkIndexByMember[M];
					const int32 To = Interval == Full.Num() ? Members[M].Marks.Num() : Out.Rows[Full[Interval]].MarkIndexByMember[M];
					for (int32 I = FMath::Max(From + 1, 1); I < To; ++I)
					{
						if (!bLinked[NodeOfMark[M][I]])
						{
							Unsynced[M].Add(I);
						}
					}
				}
				bool bSame = true;
				bool bAny = false;
				for (int32 M = 0; M < N; ++M)
				{
					bSame &= Unsynced[M].Num() == Unsynced[0].Num();
					bAny |= Unsynced[M].Num() > 0;
				}
				if (!bAny)
				{
					continue;
				}
				if (!bSame)
				{
					FOrdinalMismatch Mismatch;
					Mismatch.IntervalIndex = Interval;
					for (int32 M = 0; M < N; ++M)
					{
						Mismatch.UnsyncedCountByMember.Add(Unsynced[M].Num());
					}
					Out.Mismatches.Add(MoveTemp(Mismatch));
					continue;
				}
				for (int32 K = 0; K < Unsynced[0].Num(); ++K)
				{
					FRow Row;
					Row.Source = ERowSource::Ordinal;
					Row.MarkIndexByMember.Init(INDEX_NONE, N);
					for (int32 M = 0; M < N; ++M)
					{
						Row.MarkIndexByMember[M] = Unsynced[M][K];
					}
					OrdinalRows.Add(MoveTemp(Row));
				}
			}
			Out.Rows.Append(MoveTemp(OrdinalRows));
		}

		auto SortKey = [](const FRow& Row)
		{
			for (int32 M = 0; M < Row.MarkIndexByMember.Num(); ++M)
			{
				if (Row.MarkIndexByMember[M] != INDEX_NONE)
				{
					return TPair<int32, int32>(M, Row.MarkIndexByMember[M]);
				}
			}
			return TPair<int32, int32>(MAX_int32, MAX_int32);
		};
		Out.Rows.StableSort([&SortKey](const FRow& A, const FRow& B)
		{
			const TPair<int32, int32> KA = SortKey(A);
			const TPair<int32, int32> KB = SortKey(B);
			return KA.Key != KB.Key ? KA.Key < KB.Key : KA.Value < KB.Value;
		});
		return Out;
	}

	// ---- 3. re-leader -----------------------------------------------------------------------------------------------------------

	FReLeaderResult ReLeader(const TArray<FRowMemberInput>& Members, int32 NewLeaderIndex)
	{
		FReLeaderResult Out;
		if (!Members.IsValidIndex(NewLeaderIndex))
		{
			Out.RefusedReason = TEXT("the new leader is not one of the selected characters");
			return Out;
		}
		const TMap<FString, int32> MemberOfTake = RowMemberOfTake(Members);

		struct FLink
		{
			int32 Follower = INDEX_NONE;
			int32 Mark = INDEX_NONE;
			int32 Leader = INDEX_NONE;
		};
		TArray<FLink> Links;
		TSet<int32> Leaders;
		for (int32 M = 0; M < Members.Num(); ++M)
		{
			for (int32 I = 0; I < Members[M].Marks.Num(); ++I)
			{
				const FRowMarkInput& Mark = Members[M].Marks[I];
				const int32* Leader = Mark.HasSync() ? MemberOfTake.Find(Mark.SyncLeaderTakePath) : nullptr;
				if (!Leader)
				{
					continue; // no sync, or a leader outside the selection: untouched
				}
				if (*Leader == M)
				{
					Out.RefusedReason = FString::Printf(TEXT("%s's %s arrives with a mark of its own take - fix that mark first"),
						*RowMemberName(Members[M]), *Mark.Name);
					return Out;
				}
				Links.Add({ M, I, *Leader });
				Leaders.Add(*Leader);
			}
		}
		if (Leaders.Num() == 0)
		{
			Out.bOk = true;
			return Out;
		}
		if (Leaders.Num() > 1)
		{
			// Doc 94 15.7's sentence. A chain (B -> A, C -> B) lands here too: two different leaders.
			Out.RefusedReason = TEXT("these characters follow different leaders - change them per mark");
			return Out;
		}
		const int32 A = Leaders.Array()[0];
		Out.OldLeaderTakePath = Members[A].TakePath;
		if (A == NewLeaderIndex)
		{
			Out.bOk = true;
			return Out;
		}
		const int32 B = NewLeaderIndex;
		const FRowMemberInput& OldLeader = Members[A];
		const FRowMemberInput& NewLeader = Members[B];

		// B's own links: which of A's marks it arrives with, and from which of its marks.
		TMap<FString, int32> BMarkOfLeaderMark;
		TArray<FString> LeaderMarksInOrder;
		for (const FLink& Link : Links)
		{
			if (Link.Follower != B)
			{
				continue;
			}
			const FRowMarkInput& Mark = NewLeader.Marks[Link.Mark];
			if (BMarkOfLeaderMark.Contains(Mark.SyncLeaderMark))
			{
				Out.RefusedReason = FString::Printf(TEXT("two of %s's marks arrive with %s's %s - change them per mark"),
					*RowMemberName(NewLeader), *RowMemberName(OldLeader), *Mark.SyncLeaderMark);
				return Out;
			}
			BMarkOfLeaderMark.Add(Mark.SyncLeaderMark, Link.Mark);
			LeaderMarksInOrder.Add(Mark.SyncLeaderMark);
		}

		TArray<FSyncEdit> Clears;
		TArray<FSyncEdit> OldLeaderSets;
		TArray<FSyncEdit> FollowerSets;
		for (const FLink& Link : Links)
		{
			const FRowMarkInput& Mark = Members[Link.Follower].Marks[Link.Mark];
			if (Link.Follower == B)
			{
				FSyncEdit Clear;
				Clear.MemberIndex = B;
				Clear.MarkIndex = Link.Mark;
				Clear.MarkName = Mark.Name;
				Clears.Add(MoveTemp(Clear));
				continue;
			}
			const int32* BMark = BMarkOfLeaderMark.Find(Mark.SyncLeaderMark);
			if (!BMark)
			{
				Out.RefusedReason = FString::Printf(TEXT("%s has no mark that arrives with %s's %s, so %s's %s would have nothing to follow"),
					*RowMemberName(NewLeader), *RowMemberName(OldLeader), *Mark.SyncLeaderMark, *RowMemberName(Members[Link.Follower]), *Mark.Name);
				return Out;
			}
			const FRowMarkInput& BLink = NewLeader.Marks[*BMark];
			FSyncEdit Set;
			Set.MemberIndex = Link.Follower;
			Set.MarkIndex = Link.Mark;
			Set.MarkName = Mark.Name;
			Set.LeaderTakePath = NewLeader.TakePath;
			Set.LeaderMark = BLink.Name;
			// off(C->B) = off(C->A) - off(B->A).
			Set.OffsetSeconds = RowCleanZero(Mark.SyncOffsetSeconds - BLink.SyncOffsetSeconds);
			FollowerSets.Add(MoveTemp(Set));
		}
		for (const FString& LeaderMark : LeaderMarksInOrder)
		{
			const int32 LIndex = RowFindMark(OldLeader, LeaderMark);
			const FRowMarkInput& BLink = NewLeader.Marks[BMarkOfLeaderMark[LeaderMark]];
			if (LIndex == INDEX_NONE)
			{
				Out.RefusedReason = FString::Printf(TEXT("%s's %s arrives with %s's %s, which no longer exists - fix that mark first"),
					*RowMemberName(NewLeader), *BLink.Name, *RowMemberName(OldLeader), *LeaderMark);
				return Out;
			}
			if (LIndex == 0)
			{
				Out.RefusedReason = FString::Printf(TEXT("%s's %s is its START, which cannot arrive with another mark"),
					*RowMemberName(OldLeader), *LeaderMark);
				return Out;
			}
			const FRowMarkInput& LMark = OldLeader.Marks[LIndex];
			if (LMark.HasSync())
			{
				// Its only sync slot is taken by a link outside the selection (inside it would have made A a follower: refused above).
				Out.RefusedReason = FString::Printf(TEXT("%s's %s already arrives with another character's mark - change it per mark"),
					*RowMemberName(OldLeader), *LeaderMark);
				return Out;
			}
			FSyncEdit Set;
			Set.MemberIndex = A;
			Set.MarkIndex = LIndex;
			Set.MarkName = LMark.Name;
			Set.LeaderTakePath = NewLeader.TakePath;
			Set.LeaderMark = BLink.Name;
			// off(A->B) = off(A->A) - off(B->A) = -off(B->A).
			Set.OffsetSeconds = RowCleanZero(-BLink.SyncOffsetSeconds);
			OldLeaderSets.Add(MoveTemp(Set));
		}

		Out.Edits = MoveTemp(Clears);
		Out.Edits.Append(MoveTemp(OldLeaderSets));
		Out.Edits.Append(MoveTemp(FollowerSets));
		Out.bOk = true;
		return Out;
	}
}
