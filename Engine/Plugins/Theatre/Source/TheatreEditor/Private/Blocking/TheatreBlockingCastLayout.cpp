// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreBlockingCastLayout.h"

namespace TheatreBlockingCast
{
	namespace
	{
		/** The member order the layout breaks ties in: the leader first, then the others as given. */
		TArray<int32> CastPriorityOrder(int32 NumMembers, int32 LeaderIndex)
		{
			TArray<int32> Order;
			if (LeaderIndex >= 0 && LeaderIndex < NumMembers)
			{
				Order.Add(LeaderIndex);
			}
			for (int32 M = 0; M < NumMembers; ++M)
			{
				if (M != LeaderIndex)
				{
					Order.Add(M);
				}
			}
			return Order;
		}

		/** The membership row holding member M's mark I, or INDEX_NONE. A scan, not FRowMembership::FindRow: that member is not exported
		 *  from the Theatre module (the struct carries no THEATRE_API), so calling it from here would not link in a modular build. */
		int32 CastRowOf(const TheatreRouteRow::FRowMembership& Membership, int32 M, int32 I)
		{
			for (int32 Row = 0; Row < Membership.Rows.Num(); ++Row)
			{
				const TArray<int32>& ByMember = Membership.Rows[Row].MarkIndexByMember;
				if (ByMember.IsValidIndex(M) && ByMember[M] == I)
				{
					return Row;
				}
			}
			return INDEX_NONE;
		}
	}

	TArray<FCastColumn> ComputeColumns(const TArray<int32>& MarkCounts, const TheatreRouteRow::FRowMembership& Membership, int32 LeaderIndex)
	{
		const int32 N = MarkCounts.Num();
		TArray<FCastColumn> Columns;

		TArray<int32> Next;
		Next.Init(1, N); // START is column 0; every member continues at its first mark after START
		TArray<TArray<bool>> Placed;
		Placed.SetNum(N);
		bool bAnyStart = false;
		for (int32 M = 0; M < N; ++M)
		{
			Placed[M].Init(false, FMath::Max(0, MarkCounts[M]));
			bAnyStart |= MarkCounts[M] > 0;
		}
		if (!bAnyStart)
		{
			return Columns;
		}

		FCastColumn Start;
		Start.Kind = EColumnKind::Start;
		Start.MarkIndexByMember.Init(INDEX_NONE, N);
		for (int32 M = 0; M < N; ++M)
		{
			if (MarkCounts[M] > 0)
			{
				Start.MarkIndexByMember[M] = 0;
				Placed[M][0] = true;
			}
		}
		Columns.Add(MoveTemp(Start));

		const TArray<int32> Priority = CastPriorityOrder(N, LeaderIndex);
		auto Advance = [&](int32 M)
		{
			while (Next[M] < MarkCounts[M] && Placed[M][Next[M]])
			{
				++Next[M];
			}
		};
		auto HasRemaining = [&](int32 M) { return Next[M] < MarkCounts[M]; };

		// A row is ready when, for every member present whose mark in it is not laid out yet, that mark is the member's next one.
		auto RowReady = [&](int32 Row) -> bool
		{
			const TArray<int32>& ByMember = Membership.Rows[Row].MarkIndexByMember;
			for (int32 M = 0; M < N && M < ByMember.Num(); ++M)
			{
				const int32 I = ByMember[M];
				if (I == INDEX_NONE || I < 0 || I >= MarkCounts[M] || Placed[M][I])
				{
					continue;
				}
				if (Next[M] != I)
				{
					return false;
				}
			}
			return true;
		};
		auto PlaceRow = [&](int32 Row)
		{
			FCastColumn Column;
			Column.Kind = EColumnKind::Row;
			Column.RowIndex = Row;
			Column.MarkIndexByMember.Init(INDEX_NONE, N);
			const TArray<int32>& ByMember = Membership.Rows[Row].MarkIndexByMember;
			for (int32 M = 0; M < N && M < ByMember.Num(); ++M)
			{
				const int32 I = ByMember[M];
				if (I != INDEX_NONE && I >= 0 && I < MarkCounts[M] && !Placed[M][I])
				{
					Column.MarkIndexByMember[M] = I;
					Placed[M][I] = true;
				}
			}
			Columns.Add(MoveTemp(Column));
		};
		auto PlaceSingle = [&](int32 M, int32 Row, bool bOutOfOrder)
		{
			FCastColumn Column;
			Column.Kind = EColumnKind::Single;
			Column.RowIndex = bOutOfOrder ? Row : INDEX_NONE;
			Column.bOutOfOrder = bOutOfOrder;
			Column.MarkIndexByMember.Init(INDEX_NONE, N);
			Column.MarkIndexByMember[M] = Next[M];
			Placed[M][Next[M]] = true;
			Columns.Add(MoveTemp(Column));
		};

		// Every pass lays out at least one mark, so this ends after at most (total marks) passes.
		for (;;)
		{
			for (int32 M = 0; M < N; ++M)
			{
				Advance(M);
			}
			bool bAnyLeft = false;
			for (int32 M = 0; M < N; ++M)
			{
				bAnyLeft |= HasRemaining(M);
			}
			if (!bAnyLeft)
			{
				break;
			}

			// 1. A mark in no row, as soon as it is its member's next mark (leader first).
			bool bPlaced = false;
			for (const int32 M : Priority)
			{
				if (HasRemaining(M) && CastRowOf(Membership, M, Next[M]) == INDEX_NONE)
				{
					PlaceSingle(M, INDEX_NONE, false);
					bPlaced = true;
					break;
				}
			}
			if (bPlaced)
			{
				continue;
			}

			// 2. A row every present member has reached (the leader's next row first).
			for (const int32 M : Priority)
			{
				if (!HasRemaining(M))
				{
					continue;
				}
				const int32 Row = CastRowOf(Membership, M, Next[M]);
				if (Row != INDEX_NONE && RowReady(Row))
				{
					PlaceRow(Row);
					bPlaced = true;
					break;
				}
			}
			if (bPlaced)
			{
				continue;
			}

			// 3. The rows cross: lay the first member's next mark out on its own, apart from its row.
			for (const int32 M : Priority)
			{
				if (HasRemaining(M))
				{
					PlaceSingle(M, CastRowOf(Membership, M, Next[M]), true);
					break;
				}
			}
		}
		return Columns;
	}

	FString FormatSeconds(double Seconds)
	{
		// Two decimals, then trim: 0.5 -> "0.5", 1.25 -> "1.25", 2 -> "2".
		FString Text = FString::Printf(TEXT("%.2f"), Seconds);
		if (Text.Contains(TEXT(".")))
		{
			while (Text.EndsWith(TEXT("0")))
			{
				Text.LeftChopInline(1);
			}
			if (Text.EndsWith(TEXT(".")))
			{
				Text.LeftChopInline(1);
			}
		}
		return Text == TEXT("-0") ? FString(TEXT("0")) : Text;
	}

	FString SyncPillLabel(const FTheatreRouteSyncView& Sync)
	{
		if (!Sync.bSet)
		{
			return TEXT("Arrive with: (on its own)");
		}
		const FString Where = Sync.LeaderCharacter.IsEmpty()
			? Sync.LeaderMark
			: FString::Printf(TEXT("%s at %s"), *Sync.LeaderCharacter, *Sync.LeaderMark);
		// The pill shows what is stored; a sub-millisecond offset is "together" (0 is never authored, doc 94 section 12 point 6).
		if (FMath::Abs(Sync.OffsetSeconds) < 0.0005)
		{
			return FString::Printf(TEXT("Arrive with %s"), *Where);
		}
		return FString::Printf(TEXT("Arrive %s s %s %s"), *FormatSeconds(FMath::Abs(Sync.OffsetSeconds)),
			Sync.OffsetSeconds > 0.0 ? TEXT("after") : TEXT("before"), *Where);
	}

	FSyncStatusLine SyncStatusLine(const FTheatreRouteSyncView& Sync)
	{
		FSyncStatusLine Out;
		if (!Sync.bSet)
		{
			return Out;
		}
		if (Sync.Problems.Num() > 0)
		{
			Out.Text = Sync.Problems[0];
			Out.Tone = ESyncTone::Problem;
			return Out;
		}
		if (!Sync.bHasPreview)
		{
			Out.Text = TEXT("predicting...");
			return Out;
		}
		const FString Leader = Sync.LeaderCharacter.IsEmpty() ? FString(TEXT("the other character")) : Sync.LeaderCharacter;
		Out.Text = Sync.Message;
		if (Sync.Status == TEXT("late") || Sync.Status == TEXT("early"))
		{
			Out.Tone = ESyncTone::Warning;
			if (Out.Text.IsEmpty())
			{
				const bool bLate = Sync.Status == TEXT("late");
				Out.Text = FString::Printf(TEXT("%s s %s at this mark"), *FormatSeconds(bLate ? Sync.LateSeconds : Sync.EarlySeconds), bLate ? TEXT("late") : TEXT("early"));
			}
		}
		else if (Sync.Status == TEXT("not_playing"))
		{
			Out.Tone = ESyncTone::Warning;
			if (Out.Text.IsEmpty())
			{
				Out.Text = FString::Printf(TEXT("follows a take of %s that is not the one playing"), *Leader);
			}
		}
		else if (Sync.Status == TEXT("refused") || Sync.Status == TEXT("broken"))
		{
			Out.Tone = ESyncTone::Problem;
			if (Out.Text.IsEmpty())
			{
				Out.Text = FString::Printf(TEXT("can't keep up with %s: the timing could not be worked out"), *Leader);
			}
		}
		else if (Out.Text.IsEmpty())
		{
			Out.Text = FString::Printf(TEXT("keeps up with %s"), *Leader); // met
		}
		return Out;
	}

	FString SyncBasisLine(const FTheatreRouteSyncView& Sync)
	{
		if (!Sync.bSet || Sync.Basis.IsEmpty())
		{
			return FString();
		}
		const FString Leader = Sync.LeaderCharacter.IsEmpty() ? FString(TEXT("the other character")) : Sync.LeaderCharacter;
		if (Sync.Basis == TEXT("recorded"))
		{
			return FString::Printf(TEXT("predicted from %s's recording"), *Leader);
		}
		return FString::Printf(TEXT("predicted from %s's plan (not recorded yet)"), *Leader);
	}

	FString FollowedByNote(const TArray<FTheatreRouteFollowerView>& FollowedBy)
	{
		TArray<FString> Names;
		for (const FTheatreRouteFollowerView& F : FollowedBy)
		{
			const FString Name = F.Character.IsEmpty() ? F.DisplayName : F.Character;
			if (!Name.IsEmpty())
			{
				Names.AddUnique(Name);
			}
		}
		if (Names.Num() == 0)
		{
			return FString();
		}
		if (Names.Num() == 1)
		{
			return FString::Printf(TEXT("%s arrives with this mark"), *Names[0]);
		}
		const FString Last = Names.Pop();
		return FString::Printf(TEXT("%s and %s arrive with this mark"), *FString::Join(Names, TEXT(", ")), *Last);
	}

	FSyncStatusLine SyncCellBadge(const FTheatreRouteSyncView& Sync)
	{
		FSyncStatusLine Out;
		if (!Sync.bSet)
		{
			return Out;
		}
		if (Sync.Problems.Num() > 0 || (Sync.bHasPreview && (Sync.Status == TEXT("broken") || Sync.Status == TEXT("refused"))))
		{
			Out.Text = TEXT("broken");
			Out.Tone = ESyncTone::Problem;
			return Out;
		}
		if (Sync.bHasPreview && Sync.Status == TEXT("late") && Sync.LateSeconds > 0.0)
		{
			Out.Text = FString::Printf(TEXT("%s s late"), *FormatSeconds(Sync.LateSeconds));
			Out.Tone = ESyncTone::Warning;
			return Out;
		}
		if (Sync.bHasPreview && Sync.Status == TEXT("early") && Sync.EarlySeconds > 0.0)
		{
			Out.Text = FString::Printf(TEXT("%s s early"), *FormatSeconds(Sync.EarlySeconds));
			Out.Tone = ESyncTone::Warning;
			return Out;
		}
		const FString Leader = Sync.LeaderCharacter.IsEmpty() ? Sync.LeaderMark : Sync.LeaderCharacter;
		Out.Text = FString::Printf(TEXT("with %s"), *Leader);
		if (FMath::Abs(Sync.OffsetSeconds) >= 0.0005)
		{
			Out.Text += FString::Printf(TEXT(" %s%s s"), Sync.OffsetSeconds > 0.0 ? TEXT("+") : TEXT("-"), *FormatSeconds(FMath::Abs(Sync.OffsetSeconds)));
		}
		if (Sync.bHasPreview && Sync.Status == TEXT("not_playing"))
		{
			Out.Tone = ESyncTone::Warning;
		}
		return Out;
	}

	bool ParseOffsetSeconds(const FString& Text, bool bBefore, double& OutSeconds)
	{
		const FString T = Text.TrimStartAndEnd();
		if (T.IsEmpty())
		{
			OutSeconds = 0.0;
			return true;
		}
		if (!T.IsNumeric())
		{
			return false;
		}
		const double Value = FCString::Atod(*T);
		if (!FMath::IsFinite(Value) || Value < 0.0)
		{
			return false; // "after" / "before" carries the sign
		}
		OutSeconds = (bBefore && Value != 0.0) ? -Value : Value;
		return true;
	}

	// ---- short card wording ----

	FString Shorten(const FString& Sentence, int32 MaxChars)
	{
		FString Text = Sentence.TrimStartAndEnd();
		MaxChars = FMath::Max(MaxChars, 8);
		// The first clause, when it is a real clause (not a 2-letter lead-in like "m3: ").
		static const TCHAR* Breaks[] = { TEXT(". "), TEXT(": "), TEXT(" - "), TEXT("; "), TEXT(" (") };
		int32 Cut = INDEX_NONE;
		for (const TCHAR* Break : Breaks)
		{
			const int32 At = Text.Find(Break, ESearchCase::CaseSensitive);
			if (At >= 6 && (Cut == INDEX_NONE || At < Cut))
			{
				Cut = At;
			}
		}
		if (Cut != INDEX_NONE && Text.Len() > MaxChars)
		{
			Text.LeftInline(Cut);
		}
		if (Text.EndsWith(TEXT(".")))
		{
			Text.LeftChopInline(1);
		}
		if (Text.Len() <= MaxChars)
		{
			return Text;
		}
		// Word boundary at or before MaxChars - 3 (room for "..."); one overlong word is cut where it must be.
		const int32 Budget = MaxChars - 3;
		int32 Space = INDEX_NONE;
		for (int32 I = FMath::Min(Budget, Text.Len() - 1); I > 0; --I)
		{
			if (Text[I] == TEXT(' '))
			{
				Space = I;
				break;
			}
		}
		return (Space > 0 ? Text.Left(Space) : Text.Left(Budget)).TrimEnd() + TEXT("...");
	}

	FSyncStatusLine ShortSyncStatus(const FTheatreRouteSyncView& Sync)
	{
		FSyncStatusLine Out;
		if (!Sync.bSet)
		{
			return Out;
		}
		const FString Leader = Sync.LeaderCharacter.IsEmpty() ? Sync.LeaderMark : Sync.LeaderCharacter;
		if (Sync.Problems.Num() > 0)
		{
			Out.Text = TEXT("problem: ") + Shorten(Sync.Problems[0], 28);
			Out.Tone = ESyncTone::Problem;
			return Out;
		}
		if (!Sync.bHasPreview)
		{
			Out.Text = TEXT("predicting...");
			return Out;
		}
		if (Sync.Status == TEXT("late"))
		{
			Out.Text = Sync.LateSeconds > 0.0 ? FString::Printf(TEXT("late %s s"), *FormatSeconds(Sync.LateSeconds)) : FString(TEXT("late"));
			Out.Tone = ESyncTone::Warning;
		}
		else if (Sync.Status == TEXT("early"))
		{
			Out.Text = Sync.EarlySeconds > 0.0 ? FString::Printf(TEXT("early %s s"), *FormatSeconds(Sync.EarlySeconds)) : FString(TEXT("early"));
			Out.Tone = ESyncTone::Warning;
		}
		else if (Sync.Status == TEXT("not_playing"))
		{
			Out.Text = FString::Printf(TEXT("%s not playing"), *Leader);
			Out.Tone = ESyncTone::Warning;
		}
		else if (Sync.Status == TEXT("refused") || Sync.Status == TEXT("broken"))
		{
			Out.Text = Sync.Status;
			Out.Tone = ESyncTone::Problem;
		}
		else
		{
			Out.Text = FString::Printf(TEXT("with %s"), *Leader); // met
			if (Sync.bLoose)
			{
				Out.Text += Sync.bLooseCapped ? TEXT(" (loose, capped)") : TEXT(" (loose)"); // doc 129: the full sentence is the tooltip
			}
		}
		return Out;
	}

	FString ShortFollowedByNote(const TArray<FTheatreRouteFollowerView>& FollowedBy)
	{
		TArray<FString> Names;
		for (const FTheatreRouteFollowerView& F : FollowedBy)
		{
			const FString Name = F.Character.IsEmpty() ? F.DisplayName : F.Character;
			if (!Name.IsEmpty())
			{
				Names.AddUnique(Name);
			}
		}
		return Names.Num() == 0 ? FString() : TEXT("leads ") + FString::Join(Names, TEXT(", "));
	}

	FString ElideToWidth(const FString& Text, float MaxWidth, TFunctionRef<float(const FString&)> Measure)
	{
		if (Text.IsEmpty() || Measure(Text) <= MaxWidth)
		{
			return Text;
		}
		static const FString Dots = TEXT("...");
		int32 Lo = 0;               // fits (with dots)
		int32 Hi = Text.Len() - 1;  // the longest prefix worth trying
		if (Measure(Dots) > MaxWidth)
		{
			return Dots;
		}
		while (Lo < Hi)
		{
			const int32 Mid = (Lo + Hi + 1) / 2;
			if (Measure(Text.Left(Mid).TrimEnd() + Dots) <= MaxWidth)
			{
				Lo = Mid;
			}
			else
			{
				Hi = Mid - 1;
			}
		}
		return Text.Left(Lo).TrimEnd() + Dots;
	}
}
