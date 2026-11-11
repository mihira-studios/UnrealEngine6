// Copyright Mihira Visual Labs Pvt Ltd.

#include "TheatreBlockingPairText.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace TheatreBlockingPair
{
	namespace
	{
		using TheatreBlockingCast::ESyncTone;

		const TCHAR* const NotBakedYetCode = TEXT("PAIR_NOT_BAKED_YET");

		FString PStr(const TSharedPtr<FJsonObject>& O, const TCHAR* Key)
		{
			FString Out;
			if (O.IsValid())
			{
				O->TryGetStringField(Key, Out); // JSON null / a number reads as not set
			}
			return Out;
		}

		TOptional<double> PNum(const TSharedPtr<FJsonObject>& O, const TCHAR* Key)
		{
			double V = 0.0;
			if (O.IsValid() && O->TryGetNumberField(Key, V) && FMath::IsFinite(V))
			{
				return V;
			}
			return TOptional<double>();
		}

		TSharedPtr<FJsonObject> PObj(const TSharedPtr<FJsonObject>& O, const TCHAR* Key)
		{
			const TSharedPtr<FJsonObject>* Field = nullptr;
			if (O.IsValid() && O->TryGetObjectField(Key, Field) && Field && Field->IsValid())
			{
				return *Field;
			}
			return nullptr;
		}

		const TArray<TSharedPtr<FJsonValue>>* PArr(const TSharedPtr<FJsonObject>& O, const TCHAR* Key)
		{
			const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
			if (O.IsValid() && O->TryGetArrayField(Key, Arr))
			{
				return Arr;
			}
			return nullptr;
		}

		TSharedPtr<FJsonObject> PAsObj(const TSharedPtr<FJsonValue>& V)
		{
			const TSharedPtr<FJsonObject>* O = nullptr;
			if (V.IsValid() && V->TryGetObject(O) && O && O->IsValid())
			{
				return *O;
			}
			return nullptr;
		}

		TArray<FHit> PHits(const TSharedPtr<FJsonObject>& O, const TCHAR* Key)
		{
			TArray<FHit> Out;
			if (const TArray<TSharedPtr<FJsonValue>>* Arr = PArr(O, Key))
			{
				for (const TSharedPtr<FJsonValue>& V : *Arr)
				{
					const TSharedPtr<FJsonObject> H = PAsObj(V);
					const TOptional<double> Seconds = PNum(H, TEXT("seconds"));
					if (Seconds.IsSet())
					{
						Out.Add(FHit{ PStr(H, TEXT("strike")), Seconds.GetValue() });
					}
				}
			}
			return Out;
		}

		FPartner PPartner(const TSharedPtr<FJsonObject>& O)
		{
			FPartner P;
			P.Character = PStr(O, TEXT("character"));
			if (P.Character.IsEmpty())
			{
				P.Character = PStr(O, TEXT("display_name"));
			}
			P.TakePath = PStr(O, TEXT("take_path"));
			P.PrimPath = PStr(O, TEXT("prim_path"));
			P.Mark = PStr(O, TEXT("mark"));
			P.Beat = PStr(O, TEXT("beat"));
			return P;
		}

		/** "A", "A and B", "A, B and C". */
		FString JoinNames(const TArray<FString>& Names)
		{
			if (Names.Num() <= 1)
			{
				return Names.Num() == 1 ? Names[0] : FString();
			}
			FString Out;
			for (int32 I = 0; I < Names.Num(); ++I)
			{
				Out += Names[I];
				if (I < Names.Num() - 2)
				{
					Out += TEXT(", ");
				}
				else if (I == Names.Num() - 2)
				{
					Out += TEXT(" and ");
				}
			}
			return Out;
		}

		ESyncTone ToneOfStatus(const FString& Status)
		{
			if (Status.IsEmpty() || Status == TEXT("ok"))
			{
				return ESyncTone::Neutral;
			}
			return Status == TEXT("refused") ? ESyncTone::Problem : ESyncTone::Warning;
		}

		bool HasRealProblem(const FAuthored& A)
		{
			return A.Problems.ContainsByPredicate([](const FProblem& P) { return P.Code != NotBakedYetCode; });
		}

		/** " from behind" (leading space) or empty. */
		FString SpacedDirection(const FString& Direction)
		{
			const FString Phrase = DirectionPhrase(Direction);
			return Phrase.IsEmpty() ? FString() : TEXT(" ") + Phrase;
		}

		FString ClipLabelOf(const FAuthored& A, const FPreview& P)
		{
			if (P.bPresent && !P.Label.IsEmpty())
			{
				return P.Label;
			}
			return A.bHasClip ? A.ClipLabel : FString();
		}

		FString StrikeOf(const FAuthored& A, const FPreview& P)
		{
			if (P.bPresent && !P.Strike.IsEmpty())
			{
				return P.Strike;
			}
			return A.bHasClip ? A.ClipStrike : FString();
		}

		/** "hit 3.86 s, 4.73 s" from the preview; "predicting..." while one is due; empty otherwise. */
		FString HitPart(const FPreview& P, bool bPredicting)
		{
			if (P.bPresent && P.HitsReal.Num() > 0)
			{
				return FormatHits(P.HitsReal);
			}
			return (!P.bPresent && bPredicting) ? FString(TEXT("hit times: predicting...")) : FString();
		}

		FString JoinParts(const FString& A, const FString& B)
		{
			if (A.IsEmpty())
			{
				return B;
			}
			return B.IsEmpty() ? A : FString::Printf(TEXT("%s - %s"), *A, *B);
		}

		/** The preview's own sentence, toned by its status; a status with no sentence gets a fallback. Empty: nothing reported. */
		FLine PreviewStatusLine(const FPreview& P)
		{
			FLine L;
			if (!P.bPresent)
			{
				return L;
			}
			L.Tone = ToneOfStatus(P.Status);
			if (!P.Message.IsEmpty())
			{
				L.Text = P.Message;
			}
			else if (P.Status == TEXT("amber"))
			{
				L.Text = TEXT("the takedown's timing needs a look (no detail given)");
			}
			else if (P.Status == TEXT("refused"))
			{
				L.Text = TEXT("the takedown cannot be predicted (no detail given)");
			}
			return L;
		}
	}

	// ---- catalogue ----

	FCatalogue ParseCatalogue(const FString& JsonText, const FString& PathForMessages)
	{
		FCatalogue Out;
		const FString Name = PathForMessages.IsEmpty() ? FString(TEXT("beat_clips.json")) : PathForMessages;
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			Out.Problem = FString::Printf(TEXT("The clip catalogue %s could not be read (it is not valid JSON)."), *Name);
			return Out;
		}
		const TSharedPtr<FJsonObject> Pairs = PObj(Root, TEXT("pairs"));
		if (!Pairs.IsValid())
		{
			Out.Problem = FString::Printf(TEXT("The clip catalogue %s has no takedowns yet (no \"pairs\" section)."), *Name);
			return Out;
		}
		const TArray<TSharedPtr<FJsonValue>>* Rows = PArr(Pairs, TEXT("takedown"));
		if (!Rows)
		{
			Out.Problem = FString::Printf(TEXT("The clip catalogue %s lists no takedowns."), *Name);
			return Out;
		}
		TArray<FString> Skipped;
		for (int32 I = 0; I < Rows->Num(); ++I)
		{
			const TSharedPtr<FJsonObject> Row = PAsObj((*Rows)[I]);
			FCatalogueEntry E;
			E.Id = PStr(Row, TEXT("id"));
			E.Label = PStr(Row, TEXT("label"));
			E.Strike = PStr(Row, TEXT("strike"));
			E.Direction = PStr(Row, TEXT("direction"));
			E.Entry = PStr(Row, TEXT("entry"));
			if (E.Id.IsEmpty() || E.Label.IsEmpty() || E.Direction.IsEmpty() || E.Entry.IsEmpty())
			{
				Skipped.Add(E.Id.IsEmpty() ? FString::Printf(TEXT("entry %d"), I + 1) : E.Id);
				continue;
			}
			E.Hits = PHits(Row, TEXT("hits"));
			Out.Takedowns.Add(MoveTemp(E));
		}
		if (Skipped.Num() > 0)
		{
			Out.Problem = FString::Printf(TEXT("Some takedowns in %s are not listed (each needs an id, label, direction and entry): %s."),
				*Name, *FString::Join(Skipped, TEXT(", ")));
		}
		return Out;
	}

	TArray<FCatalogueEntry> EntriesFor(const FCatalogue& Catalogue, const FString& Direction, const FString& Entry)
	{
		return Catalogue.Takedowns.FilterByPredicate([&](const FCatalogueEntry& E) { return E.Direction == Direction && E.Entry == Entry; });
	}

	// ---- pair objects ----

	FAuthored ParseAuthored(const TSharedPtr<FJsonObject>& Pair)
	{
		FAuthored A;
		if (!Pair.IsValid())
		{
			return A;
		}
		A.bPaired = true;
		A.Role = PStr(Pair, TEXT("role"));
		// The takedown: get_route_take's resolved "takedown" (the victim's, on both roles), else the victim's own stored intent.
		if (const TSharedPtr<FJsonObject> Takedown = PObj(Pair, TEXT("takedown")))
		{
			A.Kind = PStr(Takedown, TEXT("kind"));
			A.Direction = PStr(Takedown, TEXT("direction"));
			A.Entry = PStr(Takedown, TEXT("entry"));
			A.Variant = PStr(Takedown, TEXT("variant"));
			A.After = PStr(Takedown, TEXT("after"));
		}
		else
		{
			A.Kind = PStr(Pair, TEXT("kind"));
			A.Direction = PStr(Pair, TEXT("direction"));
			A.Entry = PStr(Pair, TEXT("entry"));
			A.After = PStr(Pair, TEXT("after")); // an edit's view: the stored value (null = the default)
		}
		// Doc 95 "As built (get-up)": exactly "getsUp" gets up; anything else (absent, null, "staysDown") is the default.
		A.After = A.After.Equals(TEXT("getsUp"), ESearchCase::CaseSensitive) ? FString(TEXT("getsUp")) : FString(TEXT("staysDown"));
		A.LeaderTakeId = PStr(Pair, TEXT("leader_take_id"));
		A.LeaderMark = PStr(Pair, TEXT("leader_mark"));
		A.LeaderBeat = PStr(Pair, TEXT("leader_beat"));
		if (const TSharedPtr<FJsonObject> Leader = PObj(Pair, TEXT("leader")))
		{
			A.Leader = PPartner(Leader);
		}
		if (const TArray<TSharedPtr<FJsonValue>>* Followers = PArr(Pair, TEXT("followed_by")))
		{
			for (const TSharedPtr<FJsonValue>& V : *Followers)
			{
				if (const TSharedPtr<FJsonObject> F = PAsObj(V))
				{
					A.FollowedBy.Add(PPartner(F));
				}
			}
		}
		if (const TSharedPtr<FJsonObject> Clip = PObj(Pair, TEXT("clip")))
		{
			A.bHasClip = true;
			A.ClipId = PStr(Clip, TEXT("id"));
			A.ClipLabel = PStr(Clip, TEXT("label"));
			A.ClipStrike = PStr(Clip, TEXT("strike"));
			A.ClipVictimEnds = PStr(Clip, TEXT("victim_ends"));
			A.ClipHits = PHits(Clip, TEXT("hits"));
		}
		if (const TArray<TSharedPtr<FJsonValue>>* Problems = PArr(Pair, TEXT("problems")))
		{
			A.bResolved = true;
			for (const TSharedPtr<FJsonValue>& V : *Problems)
			{
				if (const TSharedPtr<FJsonObject> P = PAsObj(V))
				{
					A.Problems.Add(FProblem{ PStr(P, TEXT("code")), PStr(P, TEXT("detail")) });
				}
			}
		}
		return A;
	}

	FPreview ParsePreview(const TSharedPtr<FJsonObject>& Pair)
	{
		FPreview P;
		if (!Pair.IsValid())
		{
			return P;
		}
		P.bPresent = true;
		P.Role = PStr(Pair, TEXT("role"));
		P.ClipId = PStr(Pair, TEXT("clip_id"));
		P.Label = PStr(Pair, TEXT("label"));
		P.Strike = PStr(Pair, TEXT("strike"));
		P.HitsReal = PHits(Pair, TEXT("hits_real"));
		P.Partner.TakePath = PStr(Pair, TEXT("partner_take_path"));
		P.Partner.Mark = PStr(Pair, TEXT("partner_mark"));
		P.Partner.Beat = PStr(Pair, TEXT("partner_beat"));
		if (const TSharedPtr<FJsonObject> Derived = PObj(Pair, TEXT("derived_attacker")))
		{
			const TArray<TSharedPtr<FJsonValue>>* Loc = PArr(Derived, TEXT("location"));
			double X = 0.0, Y = 0.0, Z = 0.0;
			if (Loc && Loc->Num() == 3 && (*Loc)[0].IsValid() && (*Loc)[1].IsValid() && (*Loc)[2].IsValid()
				&& (*Loc)[0]->TryGetNumber(X) && (*Loc)[1]->TryGetNumber(Y) && (*Loc)[2]->TryGetNumber(Z)
				&& FMath::IsFinite(X) && FMath::IsFinite(Y) && FMath::IsFinite(Z))
			{
				P.DerivedLocation = FVector(X, Y, Z);
			}
			P.DerivedYawDeg = PNum(Derived, TEXT("yaw_deg"));
		}
		P.Status = PStr(Pair, TEXT("status"));
		P.Message = PStr(Pair, TEXT("message"));
		P.WaitSeconds = PNum(Pair, TEXT("wait_seconds"));
		P.DepartureDelaySeconds = PNum(Pair, TEXT("departure_delay_seconds"));
		P.DepartureMark = PStr(Pair, TEXT("departure_mark"));
		bool bElastic = false;
		P.bDepartureElastic = Pair->TryGetBoolField(TEXT("departure_elastic"), bElastic) && bElastic;
		return P;
	}

	FAuthored AuthoredOf(const FTheatreRouteBeatView& Beat)
	{
		return ParseAuthored(Beat.PairJson);
	}

	FPreview PreviewOf(const FTheatreRouteBeatView& Beat)
	{
		return ParsePreview(Beat.PreviewPairJson);
	}

	// ---- words ----

	FString DirectionPhrase(const FString& Direction)
	{
		if (Direction.IsEmpty())
		{
			return FString();
		}
		if (Direction == TEXT("front")) { return TEXT("from the front"); }
		if (Direction == TEXT("back")) { return TEXT("from behind"); }
		if (Direction == TEXT("left")) { return TEXT("from the left"); }
		if (Direction == TEXT("right")) { return TEXT("from the right"); }
		return FString::Printf(TEXT("from %s"), *Direction);
	}

	FString FormatHits(const TArray<FHit>& HitsReal)
	{
		if (HitsReal.Num() == 0)
		{
			return FString();
		}
		TArray<FString> Parts;
		for (const FHit& H : HitsReal)
		{
			Parts.Add(FString::Printf(TEXT("%.2f s"), H.Seconds));
		}
		return TEXT("hit ") + FString::Join(Parts, TEXT(", "));
	}

	FString PickerSecondLine(const FCatalogueEntry& Entry)
	{
		if (!Entry.Strike.IsEmpty())
		{
			return Entry.Strike;
		}
		TArray<FString> Strikes;
		for (const FHit& H : Entry.Hits)
		{
			if (!H.Strike.IsEmpty())
			{
				Strikes.Add(H.Strike);
			}
		}
		return FString::Join(Strikes, TEXT(", "));
	}

	FString ProblemFallback(const FString& Code)
	{
		if (Code == TEXT("PAIR_BROKEN")) { return TEXT("This attack is tied to a takedown that no longer exists: tie it again."); }
		if (Code == TEXT("PAIR_LEADER_NOT_VICTIM")) { return TEXT("This attack is tied to a beat that is not a takedown."); }
		if (Code == TEXT("PAIR_SAME_CHARACTER") || Code == TEXT("PAIR_NOT_CHARACTER")) { return TEXT("A takedown needs two different characters."); }
		if (Code == TEXT("PAIR_TWICE")) { return TEXT("More than one attacker is tied to this takedown; only one is allowed."); }
		if (Code == TEXT("PAIR_NOT_LAST")) { return TEXT("The takedown must be the last beat of the last mark: nothing plays after it yet."); }
		if (Code == TEXT("PAIR_ENTRY_NOT_STAND")) { return TEXT("Only standing takedowns work in this beta."); }
		if (Code == TEXT("PAIR_NO_CLIP")) { return TEXT("No clip in the catalogue fits this takedown."); }
		if (Code == TEXT("PAIR_MARK_STALE")) { return TEXT("The attacker's mark is no longer where the takedown needs it: press Re-place."); }
		if (Code == TEXT("PAIR_IN_ISLAND")) { return TEXT("These two are in one moment or group; a takedown needs them as separate takes."); }
		if (Code == TEXT("PAIR_AFTER_NOT_RAGDOLL")) { return TEXT("This takedown does not end with the victim on the ground, so there is nothing to get up from: set it back to stays down, or pick a takedown that ends in a fall."); }
		if (Code == TEXT("PAIR_AFTER_TARGET")) { return TEXT("After the get-up, a turn can face only the attacker tied to this takedown: pick it, or turn by degrees / a direction."); }
		if (Code == TEXT("DEPENDENCY_CYCLE")) { return TEXT("These takes wait for each other in a loop."); }
		return Code;
	}

	bool IsNotRecordableYet(const FAuthored& A)
	{
		return A.Problems.ContainsByPredicate([](const FProblem& P) { return P.Code == NotBakedYetCode; });
	}

	FString NotRecordableLine()
	{
		return TEXT("Not recordable yet: the takedown is stored and checked, but Record cannot play it yet.");
	}

	TArray<FLine> VictimCardLines(const FAuthored& A, const FPreview& P, bool bPredicting)
	{
		TArray<FLine> Lines;
		if (!A.IsVictim())
		{
			return Lines;
		}
		const FString Label = ClipLabelOf(A, P);
		const FString Dir = SpacedDirection(A.Direction);
		FLine Title;
		Title.bStrong = true;
		if (!Label.IsEmpty())
		{
			Title.Text = FString::Printf(TEXT("Takedown%s: %s"), *Dir, *Label);
		}
		else
		{
			// Resolved with no clip = the catalogue has none for it (PAIR_NO_CLIP says why, red, below).
			Title.Text = A.bResolved ? FString::Printf(TEXT("Takedown%s: no clip for it in the catalogue"), *Dir) : FString::Printf(TEXT("Takedown%s"), *Dir);
		}
		Lines.Add(Title);

		const FString Second = JoinParts(StrikeOf(A, P), HitPart(P, bPredicting));
		if (!Second.IsEmpty())
		{
			Lines.Add(FLine{ Second });
		}

		if (A.bResolved)
		{
			TArray<FString> Names;
			for (const FPartner& F : A.FollowedBy)
			{
				Names.Add(F.Character.IsEmpty() ? FString(TEXT("?")) : F.Character);
			}
			const FString Phrase = DirectionPhrase(A.Direction);
			if (Names.Num() == 0)
			{
				Lines.Add(FLine{ TEXT("No attacker yet: on the attacker's tab, + Beat > Attack (tie to a takedown).") });
			}
			else
			{
				const FString Verb = Names.Num() == 1 ? TEXT("attacks") : TEXT("attack");
				Lines.Add(FLine{ Phrase.IsEmpty() ? FString::Printf(TEXT("%s %s"), *JoinNames(Names), *Verb)
					: FString::Printf(TEXT("%s %s %s"), *JoinNames(Names), *Verb, *Phrase) });
			}
		}

		const FLine Status = PreviewStatusLine(P);
		if (!Status.Text.IsEmpty())
		{
			Lines.Add(Status);
		}
		return Lines;
	}

	TArray<FLine> AttackerCardLines(const FAuthored& A, const FPreview& P, const TOptional<double>& ArriveSeconds, const FString& PartnerNameFromPreview, bool bPredicting)
	{
		TArray<FLine> Lines;
		if (!A.IsAttacker())
		{
			return Lines;
		}
		if (!A.IsTied())
		{
			FLine Title;
			Title.bStrong = true;
			Title.Text = TEXT("Attack: not tied to a takedown yet");
			Lines.Add(Title);
			Lines.Add(FLine{ TEXT("Use Tie to takedown... to pick whose takedown this is.") });
			return Lines;
		}

		FString Name = A.Leader.Character;
		if (Name.IsEmpty())
		{
			Name = PartnerNameFromPreview;
		}
		if (Name.IsEmpty())
		{
			Name = TEXT("the victim");
		}
		FLine Title;
		Title.bStrong = true;
		Title.Text = FString::Printf(TEXT("attacks %s%s"), *Name, *SpacedDirection(A.Direction));
		if (ArriveSeconds.IsSet())
		{
			Title.Text += FString::Printf(TEXT(" - arrives %.2f s"), ArriveSeconds.GetValue());
		}
		Lines.Add(Title);

		FString Clip = ClipLabelOf(A, P);
		const FString Strike = StrikeOf(A, P);
		if (!Clip.IsEmpty() && !Strike.IsEmpty())
		{
			Clip = FString::Printf(TEXT("%s (%s)"), *Clip, *Strike);
		}
		const FString Second = JoinParts(Clip, HitPart(P, bPredicting));
		if (!Second.IsEmpty())
		{
			Lines.Add(FLine{ Second });
		}

		// The wait / late sentence is the preview's own ("Manny2 waits 0.40 s behind Manny1"): no wait number is derived here.
		const FLine Status = PreviewStatusLine(P);
		if (!Status.Text.IsEmpty())
		{
			Lines.Add(Status);
		}
		else if (!P.bPresent && bPredicting)
		{
			Lines.Add(FLine{ TEXT("predicting...") });
		}
		return Lines;
	}

	TArray<FLine> ProblemLines(const FAuthored& A)
	{
		TArray<FLine> Lines;
		TSet<FString> Seen;
		for (const FProblem& P : A.Problems)
		{
			if (P.Code == NotBakedYetCode)
			{
				continue;
			}
			const FString Text = P.Detail.IsEmpty() ? ProblemFallback(P.Code) : P.Detail;
			if (!Text.IsEmpty() && !Seen.Contains(Text))
			{
				Seen.Add(Text);
				Lines.Add(FLine{ Text, ESyncTone::Problem });
			}
		}
		return Lines;
	}

	TheatreBlockingCast::FSyncStatusLine CellBadge(const FAuthored& A, const FPreview& P, const FString& PartnerNameFromPreview)
	{
		TheatreBlockingCast::FSyncStatusLine Badge;
		if (!A.bPaired)
		{
			return Badge;
		}
		if (A.IsVictim())
		{
			TArray<FString> Names;
			for (const FPartner& F : A.FollowedBy)
			{
				Names.Add(F.Character.IsEmpty() ? FString(TEXT("?")) : F.Character);
			}
			if (Names.Num() == 0 && !PartnerNameFromPreview.IsEmpty())
			{
				Names.Add(PartnerNameFromPreview);
			}
			Badge.Text = Names.Num() > 0 ? FString::Printf(TEXT("takedown by %s"), *JoinNames(Names))
				: (A.bResolved ? FString(TEXT("takedown (no attacker yet)")) : FString(TEXT("takedown")));
		}
		else if (A.IsAttacker())
		{
			const FString Name = !A.Leader.Character.IsEmpty() ? A.Leader.Character : PartnerNameFromPreview;
			Badge.Text = !A.IsTied() ? FString(TEXT("takedown (not tied)"))
				: (Name.IsEmpty() ? FString(TEXT("takedown")) : FString::Printf(TEXT("takedown of %s"), *Name));
		}
		else
		{
			Badge.Text = TEXT("takedown");
		}
		if (HasRealProblem(A) || (P.bPresent && P.Status == TEXT("refused")))
		{
			Badge.Tone = ESyncTone::Problem;
		}
		else if (P.bPresent && P.Status == TEXT("amber"))
		{
			Badge.Tone = ESyncTone::Warning;
		}
		return Badge;
	}

	// ---- decisions ----

	FPlaceDecision DecidePlace(const FAuthored& A, const FPreview& P, bool bLastBeatOfLastMark, bool bMarkIsStart, bool bMarkAtPlace, bool bPreviewStale)
	{
		FPlaceDecision D;
		if (!A.IsAttacker())
		{
			return D;
		}
		D.bShow = true;
		D.bReplace = bLastBeatOfLastMark && !bMarkIsStart && !bMarkAtPlace;
		D.Label = D.bReplace ? TEXT("Re-place") : TEXT("Place attacker");
		D.LeaderTakePath = !A.Leader.TakePath.IsEmpty() ? A.Leader.TakePath : P.Partner.TakePath;
		D.LeaderMark = A.LeaderMark;
		D.LeaderBeat = A.LeaderBeat;
		if (!A.IsTied())
		{
			D.Reason = TEXT("Tie it to a takedown first (Tie to takedown...).");
			return D;
		}
		if (D.LeaderTakePath.IsEmpty())
		{
			D.Reason = TEXT("The victim's take could not be found: tie it again.");
			return D;
		}
		// The prediction must be for THIS tie and current: a derived spot for an earlier tie (or before the last edit) must never be written.
		const bool bSameTie = P.bPresent
			&& (P.Partner.TakePath.IsEmpty() || P.Partner.TakePath == D.LeaderTakePath)
			&& (P.Partner.Mark.IsEmpty() || P.Partner.Mark == A.LeaderMark)
			&& (P.Partner.Beat.IsEmpty() || P.Partner.Beat == A.LeaderBeat);
		if (!bSameTie || bPreviewStale || !P.DerivedLocation.IsSet())
		{
			D.Reason = TEXT("waiting for the takedown's prediction");
			return D;
		}
		D.bEnabled = true;
		D.Location = P.DerivedLocation.GetValue();
		D.Reason = D.bReplace
			? FString(TEXT("Move this mark onto the spot the takedown needs. One Ctrl+Z."))
			: FString(TEXT("Add a contact mark at the end of the route, on the spot the takedown needs, and move this attack onto it. One Ctrl+Z."));
		return D;
	}

	FString AddPairedBlockedReason(bool bIsLastMark, const FString& LastMarkName, const FString& ExistingWhere)
	{
		if (!ExistingWhere.IsEmpty())
		{
			return FString::Printf(TEXT("This character already has a takedown beat (%s): change or delete that one."), *ExistingWhere);
		}
		if (!bIsLastMark)
		{
			return FString::Printf(TEXT("Only on the last mark (%s): the takedown must be the last thing the character does."), *LastMarkName);
		}
		return FString();
	}

	// ---- the card's short lines ----

	namespace
	{
		/** "hits 3.86, 4.73 s" from the preview (2 decimals; the long form is FormatHits). */
		FString ShortHits(const FPreview& P)
		{
			TArray<FString> Parts;
			for (const FHit& H : P.HitsReal)
			{
				Parts.Add(FString::Printf(TEXT("%.2f"), H.Seconds));
			}
			return Parts.Num() == 0 ? FString() : FString::Printf(TEXT("hits %s s"), *FString::Join(Parts, TEXT(", ")));
		}

		FLine ShortStatus(const FPreview& P)
		{
			return ShortPreviewStatus(P);
		}

		/** "arrive" + seconds as the card header always printed them ("arrive 3.5s", "~" while stale); "arrive -" unknown. */
		FString ArrivePart(const TOptional<double>& Arrive, bool bStale)
		{
			return Arrive.IsSet() ? FString::Printf(TEXT("arrive %s%.1fs"), bStale ? TEXT("~") : TEXT(""), Arrive.GetValue()) : FString(TEXT("arrive -"));
		}

		int32 ToneRank(ESyncTone Tone)
		{
			return Tone == ESyncTone::Problem ? 2 : (Tone == ESyncTone::Warning ? 1 : 0);
		}
	}

	TOptional<double> ParseLateSeconds(const FString& Message)
	{
		// "<who> gets there 0.36 s after <whom>'s takedown starts. ..." (TheatreRouteSolvePreview's late sentence).
		static const FString Lead = TEXT(" gets there ");
		static const FString Tail = TEXT(" s after ");
		const int32 At = Message.Find(Lead, ESearchCase::CaseSensitive);
		if (At == INDEX_NONE)
		{
			return TOptional<double>();
		}
		const int32 NumStart = At + Lead.Len();
		const int32 TailAt = Message.Find(Tail, ESearchCase::CaseSensitive, ESearchDir::FromStart, NumStart);
		if (TailAt == INDEX_NONE || !Message.Mid(TailAt + Tail.Len()).Contains(TEXT("takedown starts")))
		{
			return TOptional<double>();
		}
		const FString Number = Message.Mid(NumStart, TailAt - NumStart).TrimStartAndEnd();
		if (Number.IsEmpty() || !Number.IsNumeric())
		{
			return TOptional<double>();
		}
		const double Seconds = FCString::Atod(*Number);
		return (FMath::IsFinite(Seconds) && Seconds >= 0.0) ? TOptional<double>(Seconds) : TOptional<double>();
	}

	FString DepartureWords(const FPreview& P, bool bLong)
	{
		if (!P.DepartureDelaySeconds.IsSet() || P.DepartureDelaySeconds.GetValue() < 0.05)
		{
			return FString();
		}
		const double D = P.DepartureDelaySeconds.GetValue();
		if (!bLong)
		{
			return P.bDepartureElastic ? FString::Printf(TEXT("waits %.1f s longer in its idle"), D) : FString::Printf(TEXT("leaves %.1f s later"), D);
		}
		const FString At = P.DepartureMark.IsEmpty() ? FString() : FString(TEXT(" at ")) + P.DepartureMark;
		const FString Spaced = P.DepartureMark.IsEmpty() ? FString() : FString(TEXT(" ")) + P.DepartureMark;
		return P.bDepartureElastic
			? FString::Printf(TEXT("waits %.2f s longer in its idle%s, so it arrives as the takedown starts"), D, *At)
			: FString::Printf(TEXT("leaves%s %.2f s later, so it arrives as the takedown starts"), *Spaced, D);
	}

	FLine ShortPreviewStatus(const FPreview& P)
	{
		// Doc 95 "As built (no wait at contact)": the preview's STATUS is the amber / red rule now (amber = a stand at contact over the on-time
		// limit); the old card-side "long wait" (wait over 1 s) is gone - wait_seconds now means that last-resort stand, normally 0.
		FLine L = PreviewStatusLine(P);
		if (L.Text.IsEmpty() || L.Tone == ESyncTone::Neutral)
		{
			return FLine();
		}
		L.Tooltip = L.Text;
		const TOptional<double> Late = ParseLateSeconds(L.Text);
		if (L.Text.StartsWith(TEXT("PAIR_MARK_STALE")))
		{
			L.Text = TEXT("mark off the spot - Re-place");
		}
		else if (Late.IsSet())
		{
			L.Text = FString::Printf(TEXT("late %.1f s"), Late.GetValue());
		}
		else if (P.Status == TEXT("amber") && P.WaitSeconds.IsSet() && P.WaitSeconds.GetValue() >= 0.05)
		{
			L.Text = FString::Printf(TEXT("stands %.1f s at contact"), P.WaitSeconds.GetValue());
		}
		else
		{
			L.Text = TheatreBlockingCast::Shorten(L.Text, 34);
		}
		return L;
	}

	TArray<FLine> ShortVictimLines(const FAuthored& A, const FPreview& P, bool bPredicting)
	{
		TArray<FLine> Lines;
		if (!A.IsVictim())
		{
			return Lines;
		}
		const TArray<FLine> Long = VictimCardLines(A, P, bPredicting);
		const FString Label = ClipLabelOf(A, P);
		FLine Title;
		Title.bStrong = true;
		Title.Text = Label.IsEmpty() ? (A.bResolved ? FString(TEXT("takedown: no clip")) : FString(TEXT("takedown"))) : TEXT("takedown: ") + Label;
		Title.Tooltip = Long.Num() > 0 ? Long[0].Text : FString();
		Lines.Add(Title);

		FLine Who;
		const FString Side = SideWord(A.Direction);
		if (A.bResolved)
		{
			TArray<FString> Names;
			for (const FPartner& F : A.FollowedBy)
			{
				Names.Add(F.Character.IsEmpty() ? FString(TEXT("?")) : F.Character);
			}
			Who.Text = Names.Num() == 0 ? FString(TEXT("no attacker yet")) : TEXT("by ") + FString::Join(Names, TEXT(", "));
			Who.Tone = Names.Num() == 0 ? ESyncTone::Warning : ESyncTone::Neutral;
			Who.Tooltip = Long.Num() > 2 ? Long[2].Text : FString();
		}
		if (!Side.IsEmpty())
		{
			Who.Text = Who.Text.IsEmpty() ? FString::Printf(TEXT("from %s"), *Side) : FString::Printf(TEXT("from %s - %s"), *Side, *Who.Text);
		}
		if (!Who.Text.IsEmpty())
		{
			Lines.Add(Who);
		}

		FLine Hits;
		Hits.Text = (P.bPresent && P.HitsReal.Num() > 0) ? ShortHits(P) : ((!P.bPresent && bPredicting) ? FString(TEXT("hits: predicting...")) : FString());
		Hits.Tooltip = JoinParts(StrikeOf(A, P), FormatHits(P.HitsReal));
		if (!Hits.Text.IsEmpty())
		{
			Lines.Add(Hits);
		}
		const FLine Status = ShortStatus(P);
		if (!Status.Text.IsEmpty())
		{
			Lines.Add(Status);
		}
		return Lines;
	}

	TArray<FLine> ShortAttackerLines(const FAuthored& A, const FPreview& P, const TOptional<double>& ArriveSeconds, const FString& PartnerNameFromPreview, bool bPredicting)
	{
		TArray<FLine> Lines;
		if (!A.IsAttacker())
		{
			return Lines;
		}
		if (!A.IsTied())
		{
			Lines.Add(FLine{ TEXT("attack: not tied yet"), ESyncTone::Warning, true, TEXT("Use Tie to takedown... to pick whose takedown this is.") });
			return Lines;
		}
		const TArray<FLine> Long = AttackerCardLines(A, P, ArriveSeconds, PartnerNameFromPreview, bPredicting);
		FString Name = !A.Leader.Character.IsEmpty() ? A.Leader.Character : PartnerNameFromPreview;
		if (Name.IsEmpty())
		{
			Name = TEXT("the victim");
		}
		const FString Side = SideWord(A.Direction);
		FLine Title;
		Title.bStrong = true;
		Title.Text = Side.IsEmpty() ? FString::Printf(TEXT("attacks %s"), *Name) : FString::Printf(TEXT("attacks %s from %s"), *Name, *Side);
		Title.Tooltip = Long.Num() > 0 ? Long[0].Text : FString();
		Lines.Add(Title);

		const FString Label = ClipLabelOf(A, P);
		if (!Label.IsEmpty())
		{
			Lines.Add(FLine{ TEXT("takedown: ") + Label, ESyncTone::Neutral, false, Long.Num() > 1 ? Long[1].Text : FString() });
		}

		// Doc 95 "As built (no wait at contact)": the slack goes BEFORE departure ("leaves N s later" / "waits N s longer in its idle" at
		// departure_mark); wait_seconds is only the last-resort stand at the contact mark, normally 0.
		TArray<FString> Timing;
		TArray<FString> TimingTip;
		if (ArriveSeconds.IsSet())
		{
			Timing.Add(FString::Printf(TEXT("arrive %.1f s"), ArriveSeconds.GetValue()));
			TimingTip.Add(FString::Printf(TEXT("arrives at this mark %.2f s after the shot starts (predicted)"), ArriveSeconds.GetValue()));
		}
		if (P.bPresent)
		{
			const FString Departure = DepartureWords(P, false);
			if (!Departure.IsEmpty())
			{
				Timing.Add(Departure);
				TimingTip.Add(DepartureWords(P, true));
			}
			if (P.WaitSeconds.IsSet() && P.WaitSeconds.GetValue() >= 0.05)
			{
				Timing.Add(FString::Printf(TEXT("stands %.1f s at contact"), P.WaitSeconds.GetValue()));
				TimingTip.Add(FString::Printf(TEXT("stands %.2f s on the contact mark before the clip starts (a last resort: nothing earlier could wait)"), P.WaitSeconds.GetValue()));
			}
		}
		if (Timing.Num() > 0)
		{
			Lines.Add(FLine{ FString::Join(Timing, TEXT(", ")), ESyncTone::Neutral, false, FString::Join(TimingTip, TEXT("\n")) });
		}

		const FLine Status = ShortStatus(P);
		if (!Status.Text.IsEmpty())
		{
			Lines.Add(Status);
		}
		else if (!P.bPresent && bPredicting)
		{
			Lines.Add(FLine{ TEXT("predicting...") });
		}
		return Lines;
	}

	FLine ShortProblemLine(const FProblem& Problem)
	{
		FLine L;
		L.Tone = ESyncTone::Problem;
		L.Tooltip = Problem.Detail.IsEmpty() ? ProblemFallback(Problem.Code) : Problem.Detail;
		const FString& C = Problem.Code;
		if (C == TEXT("PAIR_MARK_STALE")) { L.Text = TEXT("mark off the spot - Re-place"); }
		else if (C == TEXT("PAIR_BROKEN")) { L.Text = TEXT("tie broken - tie again"); }
		else if (C == TEXT("PAIR_LEADER_NOT_VICTIM")) { L.Text = TEXT("tied to a non-takedown"); }
		else if (C == TEXT("PAIR_SAME_CHARACTER") || C == TEXT("PAIR_NOT_CHARACTER")) { L.Text = TEXT("needs two characters"); }
		else if (C == TEXT("PAIR_TWICE")) { L.Text = TEXT("two attackers - one only"); }
		else if (C == TEXT("PAIR_NOT_LAST")) { L.Text = TEXT("must be the last beat"); }
		else if (C == TEXT("PAIR_ENTRY_NOT_STAND")) { L.Text = TEXT("standing only"); }
		else if (C == TEXT("PAIR_NO_CLIP")) { L.Text = TEXT("no clip in the catalogue"); }
		else if (C == TEXT("PAIR_IN_ISLAND")) { L.Text = TEXT("in a moment / group"); }
		else if (C == TEXT("PAIR_AFTER_NOT_RAGDOLL")) { L.Text = TEXT("can't get up - no fall"); }
		else if (C == TEXT("PAIR_AFTER_TARGET")) { L.Text = TEXT("turn faces the attacker only"); }
		else if (C == TEXT("DEPENDENCY_CYCLE")) { L.Text = TEXT("loop - takes wait on each other"); }
		else { L.Text = TheatreBlockingCast::Shorten(L.Tooltip, 32); }
		return L;
	}

	TArray<FLine> ShortProblemLines(const FAuthored& A)
	{
		TArray<FLine> Lines;
		TSet<FString> Seen;
		for (const FProblem& P : A.Problems)
		{
			if (P.Code == NotBakedYetCode)
			{
				continue;
			}
			FLine L = ShortProblemLine(P);
			if (P.Code == TEXT("PAIR_NOT_LAST") && A.IsVictim() && A.GetsUp())
			{
				L.Text = TEXT("after a get-up: turn / idle / look around"); // doc 95 "As built (beats after a get-up)"
			}
			if (!Seen.Contains(L.Text))
			{
				Seen.Add(L.Text);
				Lines.Add(L);
			}
		}
		return Lines;
	}

	// ---- the victim's "after:" pill (doc 95 "As built (get-up)") ----

	FAfterRow AfterRow(const FAuthored& A, const FString& VictimName)
	{
		FAfterRow Row;
		if (!A.IsVictim())
		{
			return Row;
		}
		Row.bShow = true;
		const FString Who = VictimName.IsEmpty() ? FString(TEXT("This character")) : VictimName;
		Row.Caption = TEXT("after:");
		Row.CaptionTooltip = FString::Printf(TEXT("What %s does once the takedown has put them on the ground. One Ctrl+Z."), *Who);
		// Known and not a ragdoll ending: "gets up" has nothing to start from. Unknown (an edit's view, before the re-read): allowed.
		const bool bRagdollEnding = A.ClipVictimEnds.IsEmpty() || A.ClipVictimEnds == TEXT("ragdoll");
		FAfterPill Down;
		Down.Label = TEXT("stays down");
		Down.Value = TEXT("staysDown");
		Down.bOn = !A.GetsUp();
		Down.Tooltip = FString::Printf(TEXT("%s stays down to the end of the take (the default)."), *Who);
		FAfterPill Up;
		Up.Label = TEXT("gets up");
		Up.Value = TEXT("getsUp");
		Up.bOn = A.GetsUp();
		Up.bEnabled = bRagdollEnding || Up.bOn;
		Up.Tooltip = bRagdollEnding
			? FString::Printf(TEXT("%s gets up when the body comes to rest - the time is not directable (it depends on how the fall lands). Then %s holds standing where they got up to the end of the take."), *Who, *Who)
			: FString::Printf(TEXT("This takedown ends with %s %s, not on the ground, so there is nothing to get up from."), *Who, *A.ClipVictimEnds);
		Row.Pills = { Down, Up };
		return Row;
	}

	// ---- the card headline ----

	FHeadline CardHeadline(const FHeadlineInput& In)
	{
		FHeadline H;
		const FString Arrive = ArrivePart(In.ArriveSeconds, In.bPreviewStale);
		TArray<FString> Tip;
		if (In.ArriveSeconds.IsSet())
		{
			Tip.Add(FString::Printf(TEXT("arrives %.2f s after the shot starts%s"), In.ArriveSeconds.GetValue(), In.bPreviewStale ? TEXT(" (before the last edit)") : TEXT(" (predicted)")));
		}

		// The candidates for the worst status, in the order a tie of tone keeps: takedown problems, the takedown's prediction, "Arrive with",
		// then the card's other warnings.
		TArray<FLine> Candidates;
		const bool bPair = In.Pair.bPaired;
		const FPreview Preview = In.bPredicting ? FPreview() : In.PairPreview;
		if (bPair)
		{
			for (const FLine& L : ShortProblemLines(In.Pair))
			{
				Candidates.Add(L);
			}
			const FLine Status = ShortPreviewStatus(Preview);
			if (!Status.Text.IsEmpty())
			{
				Candidates.Add(Status);
			}
		}
		if (In.bSyncSet && In.SyncShort.Tone != ESyncTone::Neutral && !In.SyncShort.Text.IsEmpty())
		{
			Candidates.Add(FLine{ In.SyncShort.Text, In.SyncShort.Tone, false, In.SyncLong });
		}
		for (const FString& W : In.Warnings)
		{
			if (!W.IsEmpty())
			{
				Candidates.Add(FLine{ TheatreBlockingCast::Shorten(W, 30), ESyncTone::Warning, false, W });
			}
		}
		const FLine* Worst = nullptr;
		for (const FLine& C : Candidates)
		{
			if (!Worst || ToneRank(C.Tone) > ToneRank(Worst->Tone))
			{
				Worst = &C;
			}
		}

		// The full sentences, whatever the headline picked.
		if (bPair)
		{
			const TArray<FLine> Long = In.Pair.IsVictim()
				? VictimCardLines(In.Pair, Preview, In.bPredicting)
				: AttackerCardLines(In.Pair, Preview, In.ArriveSeconds, In.PartnerName, In.bPredicting);
			for (const FLine& L : Long)
			{
				Tip.Add(L.Text);
			}
			if (In.Pair.IsAttacker())
			{
				const FString Departure = DepartureWords(Preview, true);
				if (!Departure.IsEmpty())
				{
					Tip.Add(Departure);
				}
			}
			for (const FLine& L : ProblemLines(In.Pair))
			{
				Tip.Add(L.Text);
			}
		}
		if (In.bSyncSet && !In.SyncLong.IsEmpty())
		{
			Tip.Add(In.SyncLong);
		}
		if (!In.FollowedLong.IsEmpty())
		{
			Tip.Add(In.FollowedLong);
		}
		for (const FString& W : In.Warnings)
		{
			Tip.AddUnique(W);
		}

		FString Fact;
		if (Worst && Worst->Tone != ESyncTone::Neutral)
		{
			Fact = Worst->Text;
			H.Tone = Worst->Tone;
		}
		else if (bPair && In.Pair.IsVictim())
		{
			// The takedown's start = this mark's arrival + the beat's start inside the stay (doc 95: a standing victim's one-mark take).
			const FString Label = ClipLabelOf(In.Pair, Preview);
			if (In.ArriveSeconds.IsSet() && In.PairOffsetSeconds.IsSet() && !In.bPredicting)
			{
				Fact = FString::Printf(TEXT("takedown at %s%.1fs"), In.bPreviewStale ? TEXT("~") : TEXT(""), In.ArriveSeconds.GetValue() + In.PairOffsetSeconds.GetValue());
				if (!Label.IsEmpty())
				{
					Fact += TEXT(": ") + Label;
				}
			}
			else
			{
				Fact = Label.IsEmpty() ? FString(TEXT("takedown")) : TEXT("takedown: ") + Label;
			}
		}
		else if (bPair && In.Pair.IsAttacker())
		{
			const FString Label = ClipLabelOf(In.Pair, Preview);
			Fact = !In.Pair.IsTied() ? FString(TEXT("attack: not tied yet")) : (Label.IsEmpty() ? FString(TEXT("takedown")) : TEXT("takedown: ") + Label);
			if (!In.Pair.IsTied())
			{
				H.Tone = ESyncTone::Warning;
			}
		}
		else if (In.bSyncSet && !In.SyncShort.Text.IsEmpty())
		{
			Fact = In.SyncShort.Text;
		}
		else if (!In.FollowedShort.IsEmpty())
		{
			Fact = In.FollowedShort;
		}

		// U+00B7 MIDDLE DOT: in the engine's default (Roboto) face.
		H.Text = Fact.IsEmpty() ? Arrive : FString::Printf(TEXT("%s · %s"), *Arrive, *Fact);
		H.Tooltip = FString::Join(Tip, TEXT("\n"));
		return H;
	}

	// ---- the attack side ----

	const TArray<FString>& Sides()
	{
		static const TArray<FString> All = { TEXT("front"), TEXT("back"), TEXT("left"), TEXT("right") };
		return All;
	}

	FString SideWord(const FString& Side)
	{
		return Side == TEXT("back") ? FString(TEXT("behind")) : Side;
	}

	double SideAngleDeg(const FString& Side)
	{
		if (Side == TEXT("right")) { return 90.0; }
		if (Side == TEXT("back")) { return 180.0; }
		if (Side == TEXT("left")) { return -90.0; }
		return 0.0;
	}

	TOptional<double> VictimFacingFromDerived(const FVector& VictimLocation, const FVector& DerivedAttacker, const FString& CurrentSide)
	{
		const FVector2D D(DerivedAttacker.X - VictimLocation.X, DerivedAttacker.Y - VictimLocation.Y);
		if (D.Size() < 1.0 || !Sides().Contains(CurrentSide))
		{
			return TOptional<double>();
		}
		// UE yaw: atan2(Y, X), +90 = +Y = the right of a character facing +X.
		return FRotator::NormalizeAxis(FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X)) - SideAngleDeg(CurrentSide));
	}

	FString NearestSide(const FVector& VictimLocation, double VictimFacingDeg, const FVector& Attacker)
	{
		const FVector2D D(Attacker.X - VictimLocation.X, Attacker.Y - VictimLocation.Y);
		if (D.Size() < 1.0)
		{
			return FString();
		}
		const double Relative = FRotator::NormalizeAxis(FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X)) - VictimFacingDeg);
		// Tie order front, right, left, back (MY call: a dead-diagonal attacker is offered the side it can be seen from).
		static const TCHAR* Order[] = { TEXT("front"), TEXT("right"), TEXT("left"), TEXT("back") };
		FString Best;
		double BestDiff = TNumericLimits<double>::Max();
		for (const TCHAR* Side : Order)
		{
			const double Diff = FMath::Abs(FRotator::NormalizeAxis(Relative - SideAngleDeg(Side)));
			if (Diff < BestDiff - 1e-6)
			{
				BestDiff = Diff;
				Best = Side;
			}
		}
		return Best;
	}

	TOptional<double> ContactOffCm(const FPreview& P, const FVector& MarkLocation)
	{
		if (!P.DerivedLocation.IsSet())
		{
			return TOptional<double>();
		}
		const FVector D = P.DerivedLocation.GetValue();
		return FVector2D(D.X - MarkLocation.X, D.Y - MarkLocation.Y).Size();
	}

	const FCatalogueEntry* DefaultEntryFor(const FCatalogue& Catalogue, const FString& Side)
	{
		return Catalogue.Takedowns.FindByPredicate([&Side](const FCatalogueEntry& E) { return E.Direction == Side && E.Entry == TEXT("stand"); });
	}

	FCatalogue LoadCatalogue()
	{
		FCatalogue Catalogue;
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
		const FString Path = Plugin.IsValid() ? FPaths::Combine(Plugin->GetContentDir(), TEXT("Direction"), TEXT("beat_clips.json")) : FString();
		FString Text;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Text, *Path))
		{
			Catalogue.Problem = Path.IsEmpty()
				? FString(TEXT("The clip catalogue cannot be found (the Theatre plugin was not found)."))
				: FString::Printf(TEXT("The clip catalogue %s could not be read."), *Path);
			return Catalogue;
		}
		return ParseCatalogue(Text, FPaths::GetCleanFilename(Path));
	}

	// ---- "Tie to takedown..." ----

	TArray<FTieCandidate> BuildTieCandidates(const TArray<FTieSource>& Sources, const FString& ThisTakePath, const FString& Self,
		const FString& CurrentTieTakePath, const FString& CurrentTieMark, const FString& CurrentTieBeat, TArray<FString>& OutLeftOut)
	{
		TArray<FTieCandidate> Out;
		OutLeftOut.Reset();
		for (const FTieSource& Source : Sources)
		{
			if (Source.bFollowsThis)
			{
				OutLeftOut.Add(FString::Printf(TEXT("%s is not listed: it already waits for %s."), *Source.Character, *Self));
				continue;
			}
			for (const FTieSource::FBeat& B : Source.Beats)
			{
				const FAuthored A = ParseAuthored(B.Pair);
				if (!A.IsVictim())
				{
					continue;
				}
				FTieCandidate C;
				C.Character = Source.Character;
				C.TakePath = Source.TakePath;
				C.Mark = B.Mark;
				C.Beat = B.Beat;
				const FString Label = A.bHasClip && !A.ClipLabel.IsEmpty() ? A.ClipLabel : FString(TEXT("takedown"));
				const FString Phrase = DirectionPhrase(A.Direction);
				C.Label = Phrase.IsEmpty() ? FString::Printf(TEXT("%s: %s (%s / %s)"), *Source.Character, *Label, *B.Mark, *B.Beat)
					: FString::Printf(TEXT("%s: %s, %s (%s / %s)"), *Source.Character, *Label, *Phrase, *B.Mark, *B.Beat);
				C.bCurrent = C.TakePath == CurrentTieTakePath && C.Mark == CurrentTieMark && C.Beat == CurrentTieBeat;
				TArray<FString> Others;
				for (const FPartner& F : A.FollowedBy)
				{
					if (F.TakePath != ThisTakePath)
					{
						Others.Add(F.Character.IsEmpty() ? FString(TEXT("another character")) : F.Character);
					}
				}
				if (Others.Num() > 0)
				{
					C.bEnabled = false;
					C.Why = FString::Printf(TEXT("%s already %s here - one attacker per takedown."), *JoinNames(Others), Others.Num() == 1 ? TEXT("attacks") : TEXT("attack"));
				}
				Out.Add(MoveTemp(C));
			}
		}
		return Out;
	}
}
