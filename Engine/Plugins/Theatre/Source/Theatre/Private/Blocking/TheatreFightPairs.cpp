// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreFightPairs.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Blocking/TheatreRouteMontage.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "PoseSearch/PoseSearchInteractionAsset.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TheatreStageSettings.h"

namespace TheatreFightPairs
{
	namespace
	{
		// Unique names: anonymous namespaces merge across a unity blob.
		const TCHAR* const GFightPairsRequired[] = { TEXT("id"), TEXT("label"), TEXT("strike"), TEXT("psia"), TEXT("direction"), TEXT("entry"),
			TEXT("contactSeconds"), TEXT("victimEnds"), TEXT("attackerEnds") };
		const TCHAR* const GFightPairsOptional[] = { TEXT("attacker"), TEXT("victim"), TEXT("offsetOverride"), TEXT("notes"), TEXT("hits") };
		const TCHAR* const GFightPairsDirections[] = { TEXT("front"), TEXT("back"), TEXT("left"), TEXT("right") };
		const TCHAR* const GFightPairsEntries[] = { TEXT("stand"), TEXT("walk"), TEXT("run") };

		template <int32 N>
		bool FightPairsIn(const FString& S, const TCHAR* const (&List)[N])
		{
			for (const TCHAR* L : List)
			{
				if (S.Equals(L, ESearchCase::CaseSensitive))
				{
					return true;
				}
			}
			return false;
		}

		template <int32 N>
		FString FightPairsListText(const TCHAR* const (&List)[N])
		{
			TArray<FString> Out;
			for (const TCHAR* L : List)
			{
				Out.Add(FString::Printf(TEXT("'%s'"), L));
			}
			return FString::Printf(TEXT("(%s)"), *FString::Join(Out, TEXT(", ")));
		}

		/** A short printable form of a JSON value (the messages' "got ..."). */
		FString FightPairsRepr(const TSharedPtr<FJsonValue>& V)
		{
			if (!V.IsValid() || V->Type == EJson::Null || V->Type == EJson::None)
			{
				return TEXT("None");
			}
			switch (V->Type)
			{
			case EJson::String:  return FString::Printf(TEXT("'%s'"), *V->AsString());
			case EJson::Number:  return FString::Printf(TEXT("%.9g"), V->AsNumber());
			case EJson::Boolean: return V->AsBool() ? TEXT("True") : TEXT("False");
			case EJson::Array:   return TEXT("[...]");
			case EJson::Object:  return TEXT("{...}");
			default:             return TEXT("?");
			}
		}

		/** _pair_catalogue._text: a non-empty string with no leading / trailing whitespace. */
		bool FightPairsText(const TSharedPtr<FJsonValue>& V, FString* Out = nullptr)
		{
			if (!V.IsValid() || V->Type != EJson::String)
			{
				return false;
			}
			const FString S = V->AsString();
			if (Out)
			{
				*Out = S;
			}
			return !S.TrimStartAndEnd().IsEmpty() && S == S.TrimStartAndEnd();
		}

		/** A finite JSON number (a bool is not a number: JSON keeps them apart, as Python's isinstance(bool) check does). */
		bool FightPairsNumber(const TSharedPtr<FJsonValue>& V, double& Out)
		{
			if (!V.IsValid() || V->Type != EJson::Number)
			{
				return false;
			}
			Out = V->AsNumber();
			return FMath::IsFinite(Out);
		}

		/** _pair_catalogue._entry_problem, check for check in the same order. Empty = the entry is good (OutEntry filled). */
		FString FightPairsEntryProblem(const FString& Kind, int32 I, const TSharedPtr<FJsonValue>& RowValue, FPairEntry& OutEntry)
		{
			const FString Where = FString::Printf(TEXT("pairs.%s[%d]"), *Kind, I);
			if (!RowValue.IsValid() || RowValue->Type != EJson::Object)
			{
				return FString::Printf(TEXT("%s must be an object"), *Where);
			}
			const TSharedPtr<FJsonObject> Row = RowValue->AsObject();
			const TSharedPtr<FJsonValue> IdValue = Row->TryGetField(TEXT("id"));
			const FString Label = IdValue.IsValid() && IdValue->Type == EJson::String ? FString::Printf(TEXT("%s ('%s')"), *Where, *IdValue->AsString()) : Where;

			TArray<FString> Missing;
			for (const TCHAR* K : GFightPairsRequired)
			{
				if (!Row->Values.Contains(K))
				{
					Missing.Add(FString::Printf(TEXT("'%s'"), K));
				}
			}
			if (Missing.Num() > 0)
			{
				return FString::Printf(TEXT("%s is missing [%s]"), *Label, *FString::Join(Missing, TEXT(", ")));
			}
			TArray<FString> Unknown;
			for (const TPair<FString, TSharedPtr<FJsonValue>>& P : Row->Values)
			{
				if (!FightPairsIn(P.Key, GFightPairsRequired) && !FightPairsIn(P.Key, GFightPairsOptional))
				{
					Unknown.Add(P.Key);
				}
			}
			if (Unknown.Num() > 0)
			{
				Unknown.Sort();
				return FString::Printf(TEXT("%s has unknown keys [%s] (allowed: %s %s)"), *Label, *FString::Join(Unknown, TEXT(", ")),
					*FightPairsListText(GFightPairsRequired), *FightPairsListText(GFightPairsOptional));
			}
			FPairEntry E;
			E.Kind = Kind;
			struct FTextField { const TCHAR* Key; FString* Out; };
			const FTextField TextFields[] = { { TEXT("id"), &E.Id }, { TEXT("label"), &E.Label }, { TEXT("strike"), &E.Strike },
				{ TEXT("victimEnds"), &E.VictimEnds }, { TEXT("attackerEnds"), &E.AttackerEnds } };
			for (const FTextField& F : TextFields)
			{
				const TSharedPtr<FJsonValue> V = Row->TryGetField(F.Key);
				if (!FightPairsText(V, F.Out))
				{
					return FString::Printf(TEXT("%s: %s must be a non-empty string, got %s"), *Label, F.Key, *FightPairsRepr(V));
				}
			}
			struct FPathField { const TCHAR* Key; FString* Out; };
			const FPathField PathFields[] = { { TEXT("psia"), &E.Psia }, { TEXT("attacker"), &E.AttackerMontage }, { TEXT("victim"), &E.VictimMontage } };
			for (const FPathField& F : PathFields)
			{
				if (!Row->Values.Contains(F.Key))
				{
					continue;
				}
				const TSharedPtr<FJsonValue> V = Row->TryGetField(F.Key);
				if (!FightPairsText(V, F.Out) || !F.Out->StartsWith(TEXT("/")))
				{
					return FString::Printf(TEXT("%s: %s must be an Unreal object path ('/Mount/Path/Asset.Asset'), got %s"), *Label, F.Key, *FightPairsRepr(V));
				}
			}
			const TSharedPtr<FJsonValue> Direction = Row->TryGetField(TEXT("direction"));
			if (!Direction.IsValid() || Direction->Type != EJson::String || !FightPairsIn(Direction->AsString(), GFightPairsDirections))
			{
				return FString::Printf(TEXT("%s: direction must be one of %s, got %s"), *Label, *FightPairsListText(GFightPairsDirections), *FightPairsRepr(Direction));
			}
			E.Direction = Direction->AsString();
			const TSharedPtr<FJsonValue> EntryValue = Row->TryGetField(TEXT("entry"));
			if (!EntryValue.IsValid() || EntryValue->Type != EJson::String || !FightPairsIn(EntryValue->AsString(), GFightPairsEntries))
			{
				return FString::Printf(TEXT("%s: entry must be one of %s, got %s"), *Label, *FightPairsListText(GFightPairsEntries), *FightPairsRepr(EntryValue));
			}
			E.Entry = EntryValue->AsString();
			const TSharedPtr<FJsonValue> Contact = Row->TryGetField(TEXT("contactSeconds"));
			if (!FightPairsNumber(Contact, E.ContactSeconds) || E.ContactSeconds <= 0.0)
			{
				return FString::Printf(TEXT("%s: contactSeconds must be a finite number > 0, got %s"), *Label, *FightPairsRepr(Contact));
			}
			if (Row->Values.Contains(TEXT("offsetOverride")))
			{
				const TSharedPtr<FJsonValue> Off = Row->TryGetField(TEXT("offsetOverride"));
				const TSharedPtr<FJsonObject> O = Off.IsValid() && Off->Type == EJson::Object ? Off->AsObject() : nullptr;
				bool bGood = O.IsValid() && O->Values.Num() == 3;
				double* Outs[3] = { &E.OverrideXCm, &E.OverrideYCm, &E.OverrideYawDeg };
				const TCHAR* Keys[3] = { TEXT("xCm"), TEXT("yCm"), TEXT("yawDeg") };
				for (int32 K = 0; bGood && K < 3; ++K)
				{
					bGood = O->Values.Contains(Keys[K]) && FightPairsNumber(O->TryGetField(Keys[K]), *Outs[K]);
				}
				if (!bGood)
				{
					return FString::Printf(TEXT("%s: offsetOverride must be exactly {xCm, yCm, yawDeg} finite numbers, got %s"), *Label, *FightPairsRepr(Off));
				}
				E.bHasOffsetOverride = true;
			}
			if (Row->Values.Contains(TEXT("notes")))
			{
				const TSharedPtr<FJsonValue> Notes = Row->TryGetField(TEXT("notes"));
				if (!Notes.IsValid() || Notes->Type != EJson::String)
				{
					return FString::Printf(TEXT("%s: notes must be a string"), *Label);
				}
				E.Notes = Notes->AsString();
			}
			if (Row->Values.Contains(TEXT("hits")))
			{
				const TSharedPtr<FJsonValue> HitsValue = Row->TryGetField(TEXT("hits"));
				if (!HitsValue.IsValid() || HitsValue->Type != EJson::Array || HitsValue->AsArray().Num() == 0)
				{
					return FString::Printf(TEXT("%s: hits must be a non-empty list of {strike, seconds}"), *Label);
				}
				double Prev = 0.0;
				const TArray<TSharedPtr<FJsonValue>>& Hits = HitsValue->AsArray();
				for (int32 K = 0; K < Hits.Num(); ++K)
				{
					const TSharedPtr<FJsonObject> H = Hits[K].IsValid() && Hits[K]->Type == EJson::Object ? Hits[K]->AsObject() : nullptr;
					FPairHit Hit;
					if (!H.IsValid() || H->Values.Num() != 2 || !H->Values.Contains(TEXT("strike")) || !H->Values.Contains(TEXT("seconds"))
						|| !FightPairsText(H->TryGetField(TEXT("strike")), &Hit.Strike))
					{
						return FString::Printf(TEXT("%s: hits[%d] must be exactly {strike: non-empty string, seconds: number}, got %s"), *Label, K, *FightPairsRepr(Hits[K]));
					}
					const TSharedPtr<FJsonValue> Sec = H->TryGetField(TEXT("seconds"));
					if (!FightPairsNumber(Sec, Hit.Seconds) || Hit.Seconds <= Prev)
					{
						return FString::Printf(TEXT("%s: hits[%d].seconds must be a finite number after the previous hit, got %s"), *Label, K, *FightPairsRepr(Sec));
					}
					Prev = Hit.Seconds;
					E.Hits.Add(MoveTemp(Hit));
				}
				if (FMath::Abs(E.Hits[0].Seconds - E.ContactSeconds) > 1e-9)
				{
					return FString::Printf(TEXT("%s: the first hit (%.9g) must be contactSeconds (%.9g)"), *Label, E.Hits[0].Seconds, E.ContactSeconds);
				}
			}
			OutEntry = MoveTemp(E);
			return FString();
		}

		FString FightPairsSide(const FString& Direction)
		{
			if (Direction == TEXT("front")) return TEXT("the front");
			if (Direction == TEXT("back"))  return TEXT("behind");
			if (Direction == TEXT("left"))  return TEXT("the left");
			if (Direction == TEXT("right")) return TEXT("the right");
			return Direction;
		}
	}

	const TCHAR* LexToString(ECatalogueStatus Status)
	{
		switch (Status)
		{
		case ECatalogueStatus::Ok:        return TEXT("ok");
		case ECatalogueStatus::NotFound:  return TEXT("not_found");
		case ECatalogueStatus::NoSection: return TEXT("no_pairs_section");
		case ECatalogueStatus::Malformed: return TEXT("malformed");
		}
		return TEXT("?");
	}

	TArray<FPairHit> FPairEntry::HitsOrContact() const
	{
		if (Hits.Num() > 0)
		{
			return Hits;
		}
		FPairHit H;
		H.Strike = Strike;
		H.Seconds = ContactSeconds;
		return { H };
	}

	bool ParsePairCatalogue(const FString& Json, const FString& PathForMessages, FPairCatalogue& Out)
	{
		Out = FPairCatalogue();
		Out.Path = PathForMessages;
		auto Bad = [&Out, &PathForMessages](const FString& Why)
		{
			Out.ByKind.Reset(); // never a partial catalogue
			Out.Status = ECatalogueStatus::Malformed;
			Out.Problem = FString::Printf(TEXT("the clip catalogue %s cannot be used: %s - fix the file (doc 95 section 4)"), *PathForMessages, *Why);
			return false;
		};
		TSharedPtr<FJsonValue> RootValue;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), RootValue) || !RootValue.IsValid())
		{
			return Bad(TEXT("it is not valid JSON"));
		}
		if (RootValue->Type != EJson::Object)
		{
			return Bad(TEXT("its top level must be an object"));
		}
		const TSharedPtr<FJsonObject> Root = RootValue->AsObject();
		if (!Root->Values.Contains(TEXT("pairs")))
		{
			Out.Status = ECatalogueStatus::NoSection;
			Out.Problem = FString::Printf(TEXT("the clip catalogue %s has no \"pairs\" section yet - the lead's takedown catalogue goes there (doc 95 section 4)"), *PathForMessages);
			return false;
		}
		const TSharedPtr<FJsonValue> PairsValue = Root->TryGetField(TEXT("pairs"));
		if (!PairsValue.IsValid() || PairsValue->Type != EJson::Object)
		{
			return Bad(TEXT("\"pairs\" must be an object {kind: [entries]}"));
		}
		TMap<FString, FString> Seen; // id -> where
		for (const TPair<FString, TSharedPtr<FJsonValue>>& KindPair : PairsValue->AsObject()->Values)
		{
			if (!KindPair.Value.IsValid() || KindPair.Value->Type != EJson::Array)
			{
				return Bad(FString::Printf(TEXT("pairs.%s must be a list of entries"), *KindPair.Key));
			}
			TArray<FPairEntry> Entries;
			const TArray<TSharedPtr<FJsonValue>>& Rows = KindPair.Value->AsArray();
			for (int32 I = 0; I < Rows.Num(); ++I)
			{
				FPairEntry E;
				const FString Why = FightPairsEntryProblem(KindPair.Key, I, Rows[I], E);
				if (!Why.IsEmpty())
				{
					return Bad(Why);
				}
				const FString Where = FString::Printf(TEXT("pairs.%s[%d]"), *KindPair.Key, I);
				if (const FString* First = Seen.Find(E.Id))
				{
					return Bad(FString::Printf(TEXT("id '%s' is listed twice (%s and %s); a beat's variant names one entry"), *E.Id, **First, *Where));
				}
				Seen.Add(E.Id, Where);
				Entries.Add(MoveTemp(E));
			}
			Out.ByKind.Add(KindPair.Key, MoveTemp(Entries));
		}
		Out.Status = ECatalogueStatus::Ok;
		return true;
	}

	bool LoadPairCatalogue(FPairCatalogue& Out)
	{
		Out = FPairCatalogue();
		const FString Path = TheatreBeatClips::ClipListPath();
		Out.Path = Path;
		FString Json;
		if (Path.IsEmpty())
		{
			Out.Problem = TEXT("the clip catalogue cannot be located: the Theatre plugin was not found");
			return false;
		}
		if (!FFileHelper::LoadFileToString(Json, *Path))
		{
			Out.Problem = FString::Printf(TEXT("the clip catalogue %s cannot be read"), *Path);
			return false;
		}
		return ParsePairCatalogue(Json, Path, Out);
	}

	bool SelectPair(const FPairCatalogue& Catalogue, const FString& Kind, const FString& Direction, const FString& Entry, const FString& Variant,
		FPairEntry& OutEntry, FString& OutWhyNot)
	{
		OutWhyNot.Reset();
		if (Catalogue.Status != ECatalogueStatus::Ok)
		{
			OutWhyNot = Catalogue.Problem;
			return false;
		}
		// 2026-10-25 (a proposal attacker read "No takedown clip: no  from  () is listed in the clip catalogue ..."): a takedown with a field
		// missing names what is missing, never a sentence with holes. (A variant needs the side and entry too: it is checked against them.)
		TArray<FString> Missing;
		if (Kind.IsEmpty())
		{
			Missing.Add(TEXT("kind"));
		}
		if (Direction.IsEmpty())
		{
			Missing.Add(TEXT("side"));
		}
		if (Entry.IsEmpty())
		{
			Missing.Add(TEXT("entry (stand / walk / run)"));
		}
		if (Missing.Num() > 0)
		{
			OutWhyNot = FString::Printf(TEXT("the takedown does not say its %s (an attacker reads them off its victim's takedown), so no clip can be picked from the clip catalogue %s"),
				*FString::Join(Missing, TEXT(", ")), *Catalogue.Path);
			return false;
		}
		static const TArray<FPairEntry> None;
		const TArray<FPairEntry>* Rows = Catalogue.ByKind.Find(Kind);
		const TArray<FPairEntry>& List = Rows ? *Rows : None;
		if (!Variant.IsEmpty())
		{
			const FPairEntry* Hit = List.FindByPredicate([&Variant](const FPairEntry& E) { return E.Id == Variant; });
			if (!Hit)
			{
				TArray<FString> Ids;
				for (const FPairEntry& E : List)
				{
					Ids.Add(E.Id);
				}
				OutWhyNot = FString::Printf(TEXT("variant '%s' is not a %s in the clip catalogue %s (%s)"), *Variant, *Kind, *Catalogue.Path,
					Ids.Num() > 0 ? *FString::Printf(TEXT("ids: %s"), *FString::Join(Ids, TEXT(", "))) : TEXT("it lists none"));
				return false;
			}
			if (Hit->Direction != Direction || Hit->Entry != Entry)
			{
				OutWhyNot = FString::Printf(TEXT("variant '%s' is a %s %s from %s, but this beat asks for a %s %s from %s - pick a matching variant, or change the beat's direction / entry"),
					*Variant, *Hit->Entry, *Kind, *FightPairsSide(Hit->Direction), *Entry, *Kind, *FightPairsSide(Direction));
				return false;
			}
			OutEntry = *Hit;
			return true;
		}
		const FPairEntry* Hit = List.FindByPredicate([&Direction, &Entry](const FPairEntry& E) { return E.Direction == Direction && E.Entry == Entry; });
		if (!Hit)
		{
			OutWhyNot = FString::Printf(TEXT("no %s from %s (%s) is listed in the clip catalogue %s"), *Kind, *FightPairsSide(Direction), *Entry, *Catalogue.Path);
			return false;
		}
		OutEntry = *Hit;
		return true;
	}

	FString CanonicalPairCatalogue(const FPairCatalogue& Catalogue)
	{
		TArray<FString> Kinds;
		Catalogue.ByKind.GetKeys(Kinds);
		Kinds.Sort();
		FString Canonical;
		for (const FString& Kind : Kinds)
		{
			Canonical += Kind + TEXT(":");
			for (const FPairEntry& E : Catalogue.ByKind.FindChecked(Kind))
			{
				FString Hits;
				for (const FPairHit& H : E.Hits)
				{
					Hits += FString::Printf(TEXT("%.9g,"), H.Seconds);
				}
				Canonical += FString::Printf(TEXT("%s/%s/%s/%s/%.9g/%s/%s/%s/%s/%s/%s|"), *E.Id, *E.Psia, *E.Direction, *E.Entry, E.ContactSeconds,
					*E.VictimEnds, *E.AttackerEnds, *E.AttackerMontage, *E.VictimMontage,
					E.bHasOffsetOverride ? *FString::Printf(TEXT("%.9g,%.9g,%.9g"), E.OverrideXCm, E.OverrideYCm, E.OverrideYawDeg) : TEXT("-"), *Hits);
			}
			Canonical += TEXT("\n");
		}
		return Canonical;
	}

	FString PairCatalogueHash()
	{
		FPairCatalogue Catalogue;
		LoadPairCatalogue(Catalogue);
		if (Catalogue.Status == ECatalogueStatus::NoSection)
		{
			return TEXT("none");
		}
		if (Catalogue.Status != ECatalogueStatus::Ok)
		{
			return TEXT("unreadable");
		}
		return FMD5::HashAnsiString(*CanonicalPairCatalogue(Catalogue));
	}

	// ---- the facts -----------------------------------------------------------------------------------------------------------

	namespace
	{
		/** One role of the PSIA, read the way the C0 probe reads it (TheatreFightProbe.cpp ReadRole, minus the log reads). The override
		 *  montage (catalogue "attacker" / "victim") replaces the role's animation; the role's Origin is kept. */
		bool FightPairsReadRole(const UPoseSearchInteractionAsset& Psia, const FName Role, const FString& OverridePath, UAnimMontage*& OutMontage,
			TheatreFight::FPairRoleClip& OutClip, FString& OutError)
		{
			const FPoseSearchInteractionAssetItem* Item = Psia.Items.FindByPredicate([Role](const FPoseSearchInteractionAssetItem& I) { return I.Role.IsEqual(Role, ENameCase::IgnoreCase); });
			if (!Item)
			{
				FString Roles;
				for (const FPoseSearchInteractionAssetItem& I : Psia.Items)
				{
					Roles += I.Role.ToString() + TEXT(" ");
				}
				OutError = FString::Printf(TEXT("%s has no '%s' role (roles: %s)"), *Psia.GetName(), *Role.ToString(), *Roles.TrimEnd());
				return false;
			}
			UAnimMontage* M = OverridePath.IsEmpty() ? Cast<UAnimMontage>(Item->Animation.Get()) : LoadObject<UAnimMontage>(nullptr, *OverridePath);
			if (!M)
			{
				OutError = OverridePath.IsEmpty()
					? FString::Printf(TEXT("%s's %s animation %s is not a montage"), *Psia.GetName(), *Role.ToString(), *GetPathNameSafe(Item->Animation.Get()))
					: FString::Printf(TEXT("the catalogue's %s override %s does not load as a montage"), *Role.ToString(), *OverridePath);
				return false;
			}
			if (M->SlotAnimTracks.Num() != 1 || M->SlotAnimTracks[0].AnimTrack.AnimSegments.Num() < 1)
			{
				OutError = FString::Printf(TEXT("%s has %d slot tracks; a paired clip plays exactly one"), *M->GetName(), M->SlotAnimTracks.Num());
				return false;
			}
			const FAnimSegment& Seg = M->SlotAnimTracks[0].AnimTrack.AnimSegments[0];
			const UAnimSequence* Seq = Cast<UAnimSequence>(Seg.GetAnimReference().Get());
			if (!Seq)
			{
				OutError = FString::Printf(TEXT("%s's first segment is not a UAnimSequence"), *M->GetName());
				return false;
			}
			OutClip.Origin = Item->Origin;
			OutClip.RootAtStart = Seq->ExtractRootTrackTransform(FAnimExtractContext(static_cast<double>(Seg.ConvertTrackPosToAnimPos(0.0f))), nullptr);
			switch (Seq->RootMotionRootLock.GetValue())
			{
			case ERootMotionRootLock::AnimFirstFrame:
				OutClip.RootLock = Seq->ExtractRootTrackTransform(FAnimExtractContext(0.0), nullptr);
				break;
			case ERootMotionRootLock::Zero:
				OutClip.RootLock = FTransform::Identity;
				break;
			default:
				OutClip.RootLock = (Seq->GetSkeleton() && Seq->GetSkeleton()->GetReferenceSkeleton().GetNum() > 0)
					? Seq->GetSkeleton()->GetReferenceSkeleton().GetRefBonePose()[0] : FTransform::Identity;
				break;
			}
			OutMontage = M;
			return true;
		}

		/** The simulation proxy CDO's sim-mesh relative transform (the baker reads the same component: SIM on purpose, 77b row 10). */
		bool FightPairsMeshToActor(FTransform& Out)
		{
			const UTheatreStageSettings& Settings = UTheatreStageSettings::Get();
			UClass* ProxyClass = Settings.SimulationProxyClass.Get() ? Settings.SimulationProxyClass.Get() : ATheatreCharacterProxy::StaticClass();
			const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
			const USkeletalMeshComponent* SimMesh = Cdo ? Cdo->GetSimMesh() : nullptr;
			if (!SimMesh)
			{
				return false;
			}
			Out = SimMesh->GetRelativeTransform();
			return true;
		}
	}

	bool ReadPairFacts(const FPairEntry& Entry, FPairFacts& Out, FString& OutError)
	{
		Out = FPairFacts();
		Out.Entry = Entry;
		const UPoseSearchInteractionAsset* Psia = LoadObject<UPoseSearchInteractionAsset>(nullptr, *Entry.Psia);
		if (!Psia)
		{
			OutError = FString::Printf(TEXT("%s (%s) does not load as a pose-search interaction asset"), *Entry.Psia, *Entry.Id);
			return false;
		}
		UAnimMontage* RoleA = nullptr;
		UAnimMontage* RoleV = nullptr;
		TheatreFight::FPairRoleClip ClipA, ClipV;
		if (!FightPairsReadRole(*Psia, FName(TEXT("Attacker")), Entry.AttackerMontage, RoleA, ClipA, OutError)
			|| !FightPairsReadRole(*Psia, FName(TEXT("Victim")), Entry.VictimMontage, RoleV, ClipV, OutError))
		{
			return false;
		}
		FTransform MeshToActor;
		if (!FightPairsMeshToActor(MeshToActor))
		{
			OutError = TEXT("the simulation proxy class has no sim mesh to measure the pair offset against");
			return false;
		}
		if (!TheatreFight::ComputePairOffset(ClipA, ClipV, MeshToActor, TheatreFight::EPairOffsetModel::Gasp, Out.PsiaOffset, OutError))
		{
			OutError = FString::Printf(TEXT("%s: %s"), *Entry.Psia, *OutError);
			return false;
		}
		if (Out.PsiaOffset.TiltDeg > TheatreFight::GMaxPairTiltDeg)
		{
			Out.Warnings.Add(FString::Printf(TEXT("the pair in %s is tilted %.1f deg off vertical; the planar offset drops the tilt"), *Psia->GetName(), Out.PsiaOffset.TiltDeg));
		}
		if (Entry.bHasOffsetOverride)
		{
			Out.Offset.AttackerInVictimCm = FVector(Entry.OverrideXCm, Entry.OverrideYCm, 0.0);
			Out.Offset.YawDeg = Entry.OverrideYawDeg;
			Out.OffsetSource = TEXT("offsetOverride");
		}
		else
		{
			Out.Offset = Out.PsiaOffset;
			Out.OffsetSource = TEXT("psia (gasp)");
		}
		TheatreFight::EPairDirection Listed = TheatreFight::EPairDirection::Front;
		double Angle = 0.0;
		const TheatreFight::EPairDirection Measured = TheatreFight::ClassifyDirection(Out.Offset, &Angle);
		if (TheatreFight::ParsePairDirection(Entry.Direction, Listed) && Listed != Measured)
		{
			Out.Warnings.Add(FString::Printf(TEXT("%s is listed as from %s, but its offset puts the attacker at %s (%.0f deg)"),
				*Entry.Id, *FightPairsSide(Entry.Direction), *FightPairsSide(TheatreFight::LexToString(Measured)), Angle));
		}

		FString LoadError;
		if (!TheatreBeatClips::LoadPlayable(RoleA->GetPathName(), Out.AttackerMontage, Out.AttackerClip, LoadError)
			|| !TheatreBeatClips::LoadPlayable(RoleV->GetPathName(), Out.VictimMontage, Out.VictimClip, LoadError))
		{
			OutError = FString::Printf(TEXT("%s: %s"), *Entry.Id, *LoadError);
			return false;
		}
		for (const UAnimMontage* M : { Out.AttackerMontage.Get(), Out.VictimMontage.Get() })
		{
			if (!TheatreBeatClips::CheckSkeleton(*M, OutError))
			{
				return false;
			}
		}
		Out.AttackerRate = FMath::Max(static_cast<double>(UE_KINDA_SMALL_NUMBER), FMath::Abs(Out.AttackerClip.RateScale));
		for (const FPairHit& H : Entry.HitsOrContact())
		{
			if (H.Seconds > Out.AttackerClip.LengthSeconds + 1e-6)
			{
				OutError = FString::Printf(TEXT("%s: the catalogue's hit at %.3f s (attacker-clip seconds) is after the end of the attacker clip (%.3f s)"),
					*Entry.Id, H.Seconds, Out.AttackerClip.LengthSeconds);
				return false;
			}
			FPairHit Real = H;
			Real.Seconds = H.Seconds / Out.AttackerRate;
			Out.HitsReal.Add(Real);
		}
		Out.ContactRealSeconds = Entry.ContactSeconds / Out.AttackerRate;

		FTheatreRagdollTrigger Trigger;
		TheatreRouteMontage::FRagdollTriggerRead TriggerRead;
		FString TriggerError;
		if (TheatreRouteMontage::ReadRagdollTrigger(*Out.VictimMontage.Get(), Trigger, TriggerRead, TriggerError))
		{
			Out.RagdollTriggerClipSeconds = Trigger.NotifyTimeSec;
			Out.RagdollTriggerRealSeconds = Trigger.NotifyTimeSec / FMath::Max(static_cast<double>(UE_KINDA_SMALL_NUMBER), FMath::Abs(Out.VictimClip.RateScale));
		}
		else if (Entry.VictimEnds == TEXT("ragdoll"))
		{
			Out.Warnings.Add(FString::Printf(TEXT("%s ends the victim in a ragdoll, but its victim clip has no usable ragdoll trigger (%s)"), *Entry.Id, *TriggerError));
		}
		return true;
	}

	bool ResolvePairForBeat(const TheatreRouteTiming::FBeatInput& Beat, FPairFacts& OutFacts, FString& OutWhyNot)
	{
		FPairCatalogue Catalogue;
		LoadPairCatalogue(Catalogue);
		FPairEntry Entry;
		if (!SelectPair(Catalogue, Beat.PairKind, Beat.PairDirection, Beat.PairEntry, Beat.PairVariant, Entry, OutWhyNot))
		{
			return false;
		}
		return ReadPairFacts(Entry, OutFacts, OutWhyNot);
	}

	bool IsGetsUp(const FString& PairAfter)
	{
		return PairAfter.Equals(GPairAfterGetsUp, ESearchCase::CaseSensitive);
	}

	EVictimAfter DecideVictimAfter(const FString& VictimEnds, const FString& PairAfter)
	{
		if (!IsGetsUp(PairAfter))
		{
			return EVictimAfter::StaysDown;
		}
		return VictimEnds == GVictimEndsRagdoll ? EVictimAfter::GetsUp : EVictimAfter::NotRagdoll;
	}

	bool GetUpHoldsSettle(bool bGetsUp, bool bRagdollStarted, bool bGetUpDone, bool bGetUpRefused)
	{
		return bGetsUp && bRagdollStarted && !bGetUpDone && !bGetUpRefused;
	}

	bool AfterGetUpHoldsSettle(bool bHasAfterBeats, bool bGetUpDone, bool bGetUpRefused, bool bAfterBeatsDone)
	{
		return bHasAfterBeats && bGetUpDone && !bGetUpRefused && !bAfterBeatsDone;
	}

	bool AttackerEndPose(const FPairFacts& Facts, const TheatreFight::FContactPose& VictimClipStart, TheatreFight::FContactPose& OutEnd,
		float& OutClipEndPos, FString& OutWhyNot)
	{
		UAnimMontage* Montage = Facts.AttackerMontage.Get();
		if (!Montage)
		{
			OutWhyNot = FString::Printf(TEXT("the takedown %s has no attacker montage loaded"), *Facts.Entry.Id);
			return false;
		}
		FTransform MeshToActor;
		if (!FightPairsMeshToActor(MeshToActor))
		{
			OutWhyNot = TEXT("the simulation proxy has no sim mesh to map the attacker clip's root motion through");
			return false;
		}
		TheatreRouteMontage::FMontageFacts M;
		TheatreRouteMontage::ReadMontageFacts(Montage, M);
		// The attacker's hand-back (SimPairedStep): the montage stops being ACTIVE when its own auto blend-out begins - the root motion is
		// dropped there and the driver holds the attacker where the clip left it. No auto blend-out: the clip's end.
		OutClipEndPos = FMath::Max(0.0f, M.Length - M.AutoBlendOutLead);
		const FTransform RootMotion = TheatreRouteMontage::ExtractRootMotion(M, 0.0f, OutClipEndPos);
		OutEnd = TheatreFight::ComposeRootMotion(TheatreFight::AttackerPoseFromVictim(VictimClipStart, Facts.Offset), RootMotion, MeshToActor);
		return true;
	}

	bool ResolvePairBeatClip(const TheatreRouteTiming::FBeatInput& Beat, TheatreRouteTiming::FPairBeatClip& OutClip, FString& OutWhyNot)
	{
		OutClip = TheatreRouteTiming::FPairBeatClip();
		const bool bVictim = Beat.PairRole == TEXT("victim");
		if (!bVictim && Beat.PairRole != TEXT("attacker"))
		{
			OutWhyNot = FString::Printf(TEXT("a paired beat needs pairRole victim or attacker, got '%s'"), *Beat.PairRole);
			return false;
		}
		FPairFacts Facts;
		if (!ResolvePairForBeat(Beat, Facts, OutWhyNot))
		{
			return false;
		}
		const TheatreBeatClips::FClipFacts& Clip = bVictim ? Facts.VictimClip : Facts.AttackerClip;
		OutClip.ClipId = Facts.Entry.Id;
		OutClip.Label = Facts.Entry.Label;
		OutClip.Strike = Facts.Entry.Strike;
		OutClip.ObjectPath = Clip.ObjectPath;
		OutClip.Seconds = Clip.PlaySeconds;
		OutClip.ContactSeconds = Facts.ContactRealSeconds;
		for (const FPairHit& H : Facts.HitsReal)
		{
			OutClip.Hits.Add(TPair<FString, double>(H.Strike, H.Seconds));
		}
		OutClip.RagdollSeconds = bVictim ? Facts.RagdollTriggerRealSeconds : -1.0;
		OutClip.Source = FString::Printf(TEXT("%s '%s' (%s): the %s clip %s plays %.3f s (length %.3f / rate %.3f); first hit %.3f s after the clip start"),
			*Facts.Entry.Id, *Facts.Entry.Label, *Facts.Entry.Psia, bVictim ? TEXT("victim") : TEXT("attacker"), *Clip.ObjectPath, Clip.PlaySeconds,
			Clip.LengthSeconds, Clip.RateScale, Facts.ContactRealSeconds);
		OutClip.Warnings = Facts.Warnings;
		return true;
	}

	// ---- the attacker's approach (doc 95 "As built (no wait at contact)") ------------------------------------------------------------

	TArray<TheatreFight::FDepartureMarkInfo> DepartureMarksFromPlan(const TheatreRouteTiming::FTakePlan& Plan,
		const TArray<TheatreRouteTiming::FMarkInput>& TimingMarks, const TArray<int32>& SyncedMarks)
	{
		TArray<TheatreFight::FDepartureMarkInfo> Out;
		Out.SetNum(Plan.Marks.Num());
		for (int32 J = 0; J < Plan.Marks.Num(); ++J)
		{
			const TheatreRouteTiming::FMarkPlan& M = Plan.Marks[J];
			TheatreFight::FDepartureMarkInfo& Info = Out[J];
			Info.Name = M.Name;
			Info.bCanHold = J == 0 || M.RouteKind == TEXT("STOP");
			Info.bSynced = SyncedMarks.Contains(J);
			Info.bElastic = TimingMarks.IsValidIndex(J) && TheatreRouteTiming::MarkAbsorbsSlack(TimingMarks[J]);
		}
		return Out;
	}

	TheatreFight::FApproachInput MakeApproachInput(const TheatreGenAnimSolver::FSolveResult& Solved, const TheatreGenAnimSolver::FGaitTable& Gaits,
		const TArray<TheatreGenAnimSolver::FMarkInput>& SolverMarks, int32 I, const TheatreRouteTiming::FBeatPlan& B, double LeaderClipStartSec,
		const TheatreFight::FDepartureStop& Departure)
	{
		TheatreFight::FApproachInput In;
		if (I > 0 && Solved.Legs.IsValidIndex(I))
		{
			const TheatreGenAnimSolver::FLegResult& Leg = Solved.Legs[I];
			In.LegLengthCm = Leg.RoundedLengthCm;
			In.LegStartSpeedCmS = Leg.StartSpeedCmS;
			In.NaturalTravelSec = Leg.TravelSecondsSolved;
			In.NaturalCruiseCmS = Leg.CruiseCmS;
			In.bLegTimeAuthored = Leg.bAuthoredTravel;
			In.LegGaitIndex = Leg.GaitIndex;
		}
		// The beat starts after the mark's earlier beats (offset); the turn onto the victim comes first, then the clip.
		In.ArriveSec = (Solved.Marks.IsValidIndex(I) ? Solved.Marks[I].ArrivalTimeSec : 0.0) + B.OffsetSeconds.Get(0.0);
		In.TurnSec = B.PairTurnSeconds;
		In.LeaderClipStartSec = LeaderClipStartSec;
		In.ExplicitGaitIndex = SolverMarks.IsValidIndex(I) ? Gaits.ParseGaitName(SolverMarks[I].GaitName) : -1;
		In.FloorRow = TheatreFight::SlowdownFloorRow(Gaits, In.ExplicitGaitIndex);
		In.Departure = Departure;
		return In;
	}

	bool ApplyDepartureDelay(const TheatreFight::FApproachPlan& Approach, TArray<TheatreRouteTiming::FMarkInput>& InOutTimingMarks)
	{
		if (!(Approach.DepartureDelaySec > 0.0) || !InOutTimingMarks.IsValidIndex(Approach.DepartureMarkIndex))
		{
			return false;
		}
		TheatreRouteTiming::FMarkInput& M = InOutTimingMarks[Approach.DepartureMarkIndex];
		if (Approach.bDepartureElastic)
		{
			M.ElasticSlackSeconds += Approach.DepartureDelaySec;
		}
		else
		{
			M.DepartureHoldSeconds += Approach.DepartureDelaySec;
		}
		return true;
	}

	FString DescribeDeparture(const TheatreFight::FApproachPlan& Approach)
	{
		if (!(Approach.DepartureDelaySec > 0.0))
		{
			return FString();
		}
		const FString Where = Approach.DepartureMarkIndex == 0 ? FString::Printf(TEXT("its start (%s)"), *Approach.DepartureMarkName) : Approach.DepartureMarkName;
		return Approach.bDepartureElastic
			? FString::Printf(TEXT("waits %.2f s longer in its idle at %s"), Approach.DepartureDelaySec, *Where)
			: FString::Printf(TEXT("leaves %s %.2f s later"), *Where, Approach.DepartureDelaySec);
	}

	// ---- arrive facing (doc 95 "As built (arrive facing + proposal victim)") ----------------------------------------------------------

	bool MakeContactApproach(const TArray<TheatreRouteTiming::FMarkInput>& TimingMarks, const TArray<TheatreGenAnimSolver::FMarkInput>& SolverMarks,
		TheatreGenAnimSolveWorld::FLegApproach& Out, FString& OutWhyNot)
	{
		Out = TheatreGenAnimSolveWorld::FLegApproach();
		OutWhyNot.Reset();
		for (int32 I = 0; I < TimingMarks.Num(); ++I)
		{
			for (const TheatreRouteTiming::FBeatInput& B : TimingMarks[I].Beats)
			{
				if (B.Kind != TEXT("paired") || B.PairRole != TEXT("attacker"))
				{
					continue;
				}
				// v1: one attacker beat per take (PAIR_NOT_LAST) - the first one found is the takedown.
				if (I == 0)
				{
					OutWhyNot = TEXT("the takedown is on START, so nothing walks into it");
					return false;
				}
				if (!B.PairTargetYawDeg.IsSet())
				{
					OutWhyNot = TEXT("the victim's pose at its clip start is not known yet, so there is no facing to arrive with");
					return false;
				}
				if (!SolverMarks.IsValidIndex(I) || !SolverMarks.IsValidIndex(I - 1))
				{
					OutWhyNot = FString::Printf(TEXT("internal: the solver marks (%d) do not cover mark %d and the one before it"), SolverMarks.Num(), I);
					return false;
				}
				const FVector& Contact = SolverMarks[I].LocationUE;
				const double Distance = TheatreFight::ApproachDistanceCm(FVector::Dist2D(SolverMarks[I - 1].LocationUE, Contact));
				Out.ToMarkIndex = I;
				Out.ViaUE = TheatreFight::ApproachPointFor(Contact, *B.PairTargetYawDeg, Distance);
				Out.MaxSnapCm = TheatreFight::GApproachMaxSnapCm;
				Out.MaxCornerDeg = TheatreFight::GApproachMaxCornerDeg;
				return true;
			}
		}
		return false; // no attacker paired beat: nothing to say
	}

	const TheatreGenAnimSolveWorld::FLegApproachOutcome* FindContactApproachOutcome(const TheatreGenAnimSolveWorld::FLegApproach& Request,
		const TArray<TheatreGenAnimSolveWorld::FLegApproachOutcome>& Outcomes)
	{
		return Outcomes.FindByPredicate([&Request](const TheatreGenAnimSolveWorld::FLegApproachOutcome& O) { return O.ToMarkIndex == Request.ToMarkIndex; });
	}

	FString DescribeContactApproach(const TheatreGenAnimSolveWorld::FLegApproach& Request,
		const TArray<TheatreGenAnimSolveWorld::FLegApproachOutcome>& Outcomes, const FVector& ContactUE)
	{
		const TheatreGenAnimSolveWorld::FLegApproachOutcome* O = FindContactApproachOutcome(Request, Outcomes);
		if (!O)
		{
			return TEXT("not used: the solve never saw it; it turns on the mark as before");
		}
		if (!O->bUsed)
		{
			return FString::Printf(TEXT("not used: %s; it turns on the mark as before"), *O->WhyNot);
		}
		return FString::Printf(TEXT("walks in through (%.1f, %.1f) - %.0f cm behind the contact spot on its takedown facing, a %.0f deg turn there (navmesh snap %.1f cm)"),
			O->ViaSnappedUE.X, O->ViaSnappedUE.Y, FVector::Dist2D(O->ViaSnappedUE, ContactUE), O->CornerDeg, O->SnapCm);
	}

	// ---- doc 95 "As built (walking victim settles; recorded re-place)" -----------------------------------------------------------------

	FDerivedBasis ChooseDerivedBasis(const FVictimClipStart& Kept, const FVictimClipStart& Recorded, const FString& RecordedFrom, const FString& RecordedState)
	{
		FDerivedBasis Out;
		if (Kept.bSet)
		{
			Out.bRecorded = true;
			Out.From = TEXT("kept");
			Out.Clip = Kept;
			return Out;
		}
		Out.From = TEXT("plan");
		if (!Recorded.bSet)
		{
			return Out; // nothing recorded is playing: the plan, nothing to explain
		}
		// AimAttackerFromRecording's two refusals, as plan reasons: no source, or a record that is not FRESH.
		if (RecordedFrom.IsEmpty())
		{
			Out.WhyPlan = TEXT("its recording's source is unknown");
			return Out;
		}
		if (RecordedFrom == TEXT("record") && RecordedState != TEXT("FRESH"))
		{
			Out.WhyPlan = FString::Printf(TEXT("its recording is out of date (%s)"), RecordedState.IsEmpty() ? TEXT("?") : *RecordedState);
			return Out;
		}
		Out.bRecorded = true;
		Out.From = RecordedFrom;
		Out.Clip = Recorded;
		return Out;
	}

	const TCHAR* DerivedBasisName(const FDerivedBasis& Basis)
	{
		return Basis.bRecorded ? TEXT("recorded") : TEXT("plan");
	}

	FVector VictimPlannedStandPoint(const FVector& MarkUE, const TArray<FVector>& DrivenPoints, bool bIsLastMark)
	{
		if (!bIsLastMark || DrivenPoints.Num() == 0)
		{
			return MarkUE;
		}
		const FVector& End = DrivenPoints.Last();
		return FVector(End.X, End.Y, MarkUE.Z);
	}
}
