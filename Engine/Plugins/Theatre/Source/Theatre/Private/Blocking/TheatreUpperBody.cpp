// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreUpperBody.h"

#include "Blocking/TheatreBeatClips.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/FileHelper.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace TheatreUpperBody
{
	FName UpperBodySlotName()
	{
		static const FName Name(TEXT("UpperBody"));
		return Name;
	}

	FName UpperBodyAdditiveSlotName()
	{
		static const FName Name(TEXT("UpperBodyAdditive"));
		return Name;
	}

	bool IsWeaponName(const FString& Name)
	{
		return Name == TEXT("rifle") || Name == TEXT("pistol") || Name == TEXT("shotgun");
	}

	EAimOffset AimOffsetFor(const FString& Weapon, const FString& Stance)
	{
		// Lyra ships rifle hip / ADS / crouch and pistol ADS only (lead 2026-11-06): the shotgun aims through the rifle's (as Lyra does),
		// the pistol's hip through its ADS. Carry does not aim.
		const bool bPistol = Weapon == TEXT("pistol");
		if (Stance == TEXT("hip"))
		{
			return bPistol ? EAimOffset::PistolAds : EAimOffset::RifleHip;
		}
		if (Stance == TEXT("ads"))
		{
			return bPistol ? EAimOffset::PistolAds : EAimOffset::RifleAds;
		}
		return EAimOffset::None;
	}

	// =================================================================================================================================
	// items
	// =================================================================================================================================

	namespace
	{
		FString StringField(const TSharedPtr<FJsonObject>& O, const TCHAR* Field)
		{
			FString S;
			const TSharedPtr<FJsonValue> V = O.IsValid() ? O->TryGetField(Field) : nullptr;
			if (V.IsValid() && !V->IsNull())
			{
				V->TryGetString(S);
			}
			return S;
		}

		/** Absent or null = unset; a non-number / non-finite = false (malformed). */
		bool OptionalNumber(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, TOptional<double>& Out)
		{
			Out.Reset();
			const TSharedPtr<FJsonValue> V = O->TryGetField(Field);
			if (!V.IsValid() || V->IsNull())
			{
				return true;
			}
			double D = 0.0;
			if (!V->TryGetNumber(D) || !FMath::IsFinite(D))
			{
				return false;
			}
			Out = D;
			return true;
		}

		const TCHAR* KindName(EKind Kind)
		{
			return Kind == EKind::Stance ? TEXT("stance") : Kind == EKind::Action ? TEXT("action") : TEXT("gesture");
		}

		/** {location, forward, right, up} (UE cm / unit axes) -> the frame whose X / Y / Z are forward / right / up. */
		bool ParseFrame(const TSharedPtr<FJsonObject>& O, FTransform& Out)
		{
			if (!O.IsValid())
			{
				return false;
			}
			auto Vec = [&O](const TCHAR* Field, FVector& V)
			{
				const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
				if (!O->TryGetArrayField(Field, A) || !A || A->Num() != 3)
				{
					return false;
				}
				double C[3];
				for (int32 I = 0; I < 3; ++I)
				{
					if (!(*A)[I].IsValid() || !(*A)[I]->TryGetNumber(C[I]) || !FMath::IsFinite(C[I]))
					{
						return false;
					}
				}
				V = FVector(C[0], C[1], C[2]);
				return true;
			};
			FVector Location, Forward, Right, Up;
			if (!Vec(TEXT("location"), Location) || !Vec(TEXT("forward"), Forward) || !Vec(TEXT("right"), Right) || !Vec(TEXT("up"), Up))
			{
				return false;
			}
			if (Forward.IsNearlyZero() || Right.IsNearlyZero() || Up.IsNearlyZero())
			{
				return false;
			}
			const FMatrix M(Forward.GetSafeNormal(), Right.GetSafeNormal(), Up.GetSafeNormal(), Location);
			Out = FTransform(M);
			Out.SetScale3D(FVector::OneVector);
			return true;
		}
	}

	bool ParseXyz(const FString& Value, const TCHAR* Prefix, FVector& Out)
	{
		if (!Value.StartsWith(Prefix, ESearchCase::CaseSensitive))
		{
			return false;
		}
		TArray<FString> Parts;
		Value.RightChop(FCString::Strlen(Prefix)).ParseIntoArray(Parts, TEXT(","), /*InCullEmpty=*/false);
		if (Parts.Num() != 3)
		{
			return false;
		}
		double C[3];
		for (int32 I = 0; I < 3; ++I)
		{
			const FString P = Parts[I].TrimStartAndEnd();
			if (P.IsEmpty() || !P.IsNumeric())
			{
				return false;
			}
			C[I] = FCString::Atod(*P);
			if (!FMath::IsFinite(C[I]))
			{
				return false;
			}
		}
		Out = FVector(C[0], C[1], C[2]);
		return true;
	}

	bool ParseItemsJson(const TArray<TSharedPtr<FJsonValue>>& Values, TArray<FItem>& OutItems, FString& OutError)
	{
		OutItems.Reset();
		auto Fail = [&OutItems, &OutError](const FString& Why)
		{
			OutItems.Reset(); // never a partial list
			OutError = FString::Printf(TEXT("upper-body items: %s"), *Why);
			return false;
		};
		for (int32 Index = 0; Index < Values.Num(); ++Index)
		{
			const TSharedPtr<FJsonObject> O = Values[Index].IsValid() && Values[Index]->Type == EJson::Object ? Values[Index]->AsObject() : nullptr;
			if (!O.IsValid())
			{
				return Fail(FString::Printf(TEXT("row %d is not an object"), Index));
			}
			FItem It;
			It.Name = StringField(O, TEXT("name"));
			const FString Kind = StringField(O, TEXT("kind"));
			if (It.Name.IsEmpty())
			{
				return Fail(FString::Printf(TEXT("row %d has no name"), Index));
			}
			if (Kind == TEXT("stance"))
			{
				It.Kind = EKind::Stance;
			}
			else if (Kind == TEXT("action"))
			{
				It.Kind = EKind::Action;
			}
			else if (Kind == TEXT("gesture"))
			{
				It.Kind = EKind::Gesture;
			}
			else
			{
				return Fail(FString::Printf(TEXT("%s: unknown kind '%s' (stance, action, gesture)"), *It.Name, *Kind));
			}
			It.AnchorMark = StringField(O, TEXT("anchor_mark"));
			const FString Anchor = StringField(O, TEXT("anchor"));
			if (!Anchor.IsEmpty() && Anchor != TEXT("arrive") && Anchor != TEXT("depart"))
			{
				return Fail(FString::Printf(TEXT("%s: anchor '%s' (arrive, depart)"), *It.Name, *Anchor));
			}
			It.bDepart = !It.AnchorMark.IsEmpty() && Anchor == TEXT("depart");
			TOptional<double> Offset, Duration, BlendIn, BlendOut;
			if (!OptionalNumber(O, TEXT("offset_seconds"), Offset) || !OptionalNumber(O, TEXT("duration_seconds"), Duration)
				|| !OptionalNumber(O, TEXT("blend_in_seconds"), BlendIn) || !OptionalNumber(O, TEXT("blend_out_seconds"), BlendOut))
			{
				return Fail(FString::Printf(TEXT("%s: offset / duration / blend seconds must be finite numbers"), *It.Name));
			}
			It.OffsetSeconds = Offset.Get(0.0);
			if (Duration.IsSet() && *Duration > 0.0)
			{
				It.DurationSeconds = *Duration;
			}
			It.BlendInSeconds = FMath::Max(0.0, BlendIn.Get(GDefaultBlendSeconds));
			It.BlendOutSeconds = FMath::Max(0.0, BlendOut.Get(GDefaultBlendSeconds));
			It.Stance = StringField(O, TEXT("stance"));
			It.AimTarget = StringField(O, TEXT("aim_target"));
			It.Clip = StringField(O, TEXT("clip"));
			O->TryGetBoolField(TEXT("loop"), It.bLoop);
			It.Gesture = StringField(O, TEXT("gesture"));
			const FString Hand = StringField(O, TEXT("hand"));
			It.Hand = Hand == TEXT("left") ? EHand::Left : Hand == TEXT("right") ? EHand::Right : Hand == TEXT("both") ? EHand::Both : EHand::None;
			It.Target = StringField(O, TEXT("target"));
			const TSharedPtr<FJsonValue> FingersValue = O->TryGetField(TEXT("fingers"));
			if (FingersValue.IsValid() && !FingersValue->IsNull())
			{
				const TArray<TSharedPtr<FJsonValue>>* Fingers = nullptr;
				if (!O->TryGetArrayField(TEXT("fingers"), Fingers) || !Fingers || Fingers->Num() != GNumFingers)
				{
					return Fail(FString::Printf(TEXT("%s: fingers must be %d curls"), *It.Name, GNumFingers));
				}
				for (const TSharedPtr<FJsonValue>& F : *Fingers)
				{
					double C = 0.0;
					if (!F.IsValid() || !F->TryGetNumber(C) || !FMath::IsFinite(C))
					{
						return Fail(FString::Printf(TEXT("%s: fingers must be numbers 0..1"), *It.Name));
					}
					It.Fingers.Add(FMath::Clamp(C, 0.0, 1.0));
				}
			}
			// The shape rules that matter to the driver (Python validates the rest on every read and write).
			if (It.Kind == EKind::Stance && It.Stance != TEXT("carry") && It.Stance != TEXT("hip") && It.Stance != TEXT("ads"))
			{
				return Fail(FString::Printf(TEXT("%s: stance '%s' (carry, hip, ads)"), *It.Name, *It.Stance));
			}
			if (It.Kind == EKind::Action && It.Clip.IsEmpty())
			{
				return Fail(FString::Printf(TEXT("%s: an action needs a clip"), *It.Name));
			}
			if (It.Kind == EKind::Action && It.bLoop && !It.DurationSeconds.IsSet())
			{
				return Fail(FString::Printf(TEXT("%s: a looped action needs a duration"), *It.Name));
			}
			if (It.Kind == EKind::Gesture)
			{
				FGesturePreset Preset;
				if (!FindGesturePreset(It.Gesture, Preset))
				{
					return Fail(FString::Printf(TEXT("%s: unknown gesture '%s' (fist, raise, point, wave, palm, pose)"), *It.Name, *It.Gesture));
				}
				if (It.Hand == EHand::None)
				{
					return Fail(FString::Printf(TEXT("%s: a gesture needs a hand (left, right, both)"), *It.Name));
				}
				if (!It.DurationSeconds.IsSet())
				{
					return Fail(FString::Printf(TEXT("%s: a gesture needs a duration"), *It.Name));
				}
			}
			for (const FItem& Seen : OutItems)
			{
				if (Seen.Name == It.Name)
				{
					return Fail(FString::Printf(TEXT("%s is listed twice"), *It.Name));
				}
			}
			OutItems.Add(MoveTemp(It));
		}
		return true;
	}

	// =================================================================================================================================
	// timing + validity (mirrors theatre_py _route_upper)
	// =================================================================================================================================

	TArray<FSpan> ResolveSpans(const TArray<FItem>& Items, const TMap<FString, FMarkTime>& MarkTimes, TOptional<double> TakeEndSeconds,
		const TMap<FString, double>& ActionClipSeconds)
	{
		TArray<FSpan> Out;
		TArray<double> StanceStarts;
		for (int32 I = 0; I < Items.Num(); ++I)
		{
			const FItem& It = Items[I];
			FSpan Span;
			Span.Name = It.Name;
			Span.Item = I;
			if (It.AnchorMark.IsEmpty())
			{
				Span.Start = It.OffsetSeconds;
			}
			else if (const FMarkTime* Times = MarkTimes.Find(It.AnchorMark))
			{
				const TOptional<double>& Anchor = It.bDepart ? Times->Leave : Times->Arrive;
				if (Anchor.IsSet())
				{
					Span.Start = *Anchor + It.OffsetSeconds;
				}
			}
			if (It.Kind == EKind::Stance && Span.Start.IsSet())
			{
				StanceStarts.Add(*Span.Start);
			}
			Out.Add(MoveTemp(Span));
		}
		StanceStarts.Sort();
		for (FSpan& Span : Out)
		{
			const FItem& It = Items[Span.Item];
			Span.EndRule = TEXT("unresolved");
			if (!Span.Start.IsSet())
			{
				continue;
			}
			const double Start = *Span.Start;
			if (It.DurationSeconds.IsSet())
			{
				Span.End = Start + *It.DurationSeconds;
				Span.EndRule = TEXT("duration");
			}
			else if (It.Kind == EKind::Stance)
			{
				const double* Later = StanceStarts.FindByPredicate([Start](double S) { return S > Start + GSpanEpsilon; });
				if (Later)
				{
					Span.End = *Later;
					Span.EndRule = TEXT("next_stance");
				}
				else
				{
					Span.EndRule = TEXT("take_end");
					if (TakeEndSeconds.IsSet())
					{
						Span.End = FMath::Max(Start, *TakeEndSeconds);
					}
				}
			}
			else if (It.Kind == EKind::Action)
			{
				Span.EndRule = TEXT("clip");
				if (const double* Seconds = ActionClipSeconds.Find(It.Name))
				{
					Span.End = Start + *Seconds;
				}
			}
		}
		return Out;
	}

	namespace
	{
		/** _route_upper._overlaps: a positive-length intersection; an unknown end only overlaps an equal start. */
		bool Overlaps(const TOptional<double>& AS, const TOptional<double>& AE, const TOptional<double>& BS, const TOptional<double>& BE)
		{
			if (!AS.IsSet() || !BS.IsSet())
			{
				return false;
			}
			if (!AE.IsSet() || !BE.IsSet())
			{
				return FMath::Abs(*AS - *BS) <= GSpanEpsilon;
			}
			return FMath::Min(*AE, *BE) - FMath::Max(*AS, *BS) > GSpanEpsilon;
		}

		FProblem Problem(const TCHAR* Code, const FString& Item, const FString& Detail)
		{
			FProblem P;
			P.Code = Code;
			P.Item = Item;
			P.Detail = Detail;
			P.bAmber = FCString::Strcmp(Code, GCodeInTraversal) == 0 || FCString::Strcmp(Code, GCodeClamped) == 0;
			return P;
		}

		FString HandsText(bool bLeft, bool bRight)
		{
			return bLeft && bRight ? FString(TEXT("left and right")) : bLeft ? FString(TEXT("left")) : FString(TEXT("right"));
		}
	}

	TArray<FProblem> TimedProblems(const TArray<FItem>& Items, const TArray<FSpan>& Spans, const TArray<FWindow>& Traversals)
	{
		TArray<FProblem> Out;
		// Python iterates sorted names; so do we (the later name carries a pair's problem).
		TArray<int32> Order;
		for (int32 I = 0; I < Items.Num(); ++I)
		{
			Order.Add(I);
		}
		Order.Sort([&Items](int32 A, int32 B) { return Items[A].Name.Compare(Items[B].Name, ESearchCase::CaseSensitive) < 0; });
		auto SpanOf = [&Spans](int32 Item) -> const FSpan&
		{
			for (const FSpan& S : Spans)
			{
				if (S.Item == Item)
				{
					return S;
				}
			}
			static const FSpan None;
			return None;
		};
		for (int32 X = 0; X < Order.Num(); ++X)
		{
			for (int32 Y = X + 1; Y < Order.Num(); ++Y)
			{
				const FItem& A = Items[Order[X]];
				const FItem& B = Items[Order[Y]];
				const FSpan& SA = SpanOf(Order[X]);
				const FSpan& SB = SpanOf(Order[Y]);
				if (A.Kind != B.Kind || !Overlaps(SA.Start, SA.End, SB.Start, SB.End))
				{
					continue;
				}
				FString What;
				if (A.Kind == EKind::Gesture)
				{
					const bool bLeft = UsesHand(A.Hand, 0) && UsesHand(B.Hand, 0);
					const bool bRight = UsesHand(A.Hand, 1) && UsesHand(B.Hand, 1);
					if (!bLeft && !bRight)
					{
						continue;
					}
					What = FString::Printf(TEXT("gestures on the %s hand"), *HandsText(bLeft, bRight));
				}
				else
				{
					What = FString::Printf(TEXT("%ss"), KindName(A.Kind));
				}
				Out.Add(Problem(GCodeOverlap, B.Name, FString::Printf(TEXT("upper-body items %s and %s overlap (%s play one at a time) - move or shorten one"),
					*A.Name, *B.Name, *What)));
			}
		}
		TArray<const FSpan*> Stances;
		for (const int32 I : Order)
		{
			const FSpan& S = SpanOf(I);
			if (Items[I].Kind == EKind::Stance && S.Start.IsSet())
			{
				Stances.Add(&S);
			}
		}
		auto Inside = [&Stances](double T)
		{
			for (const FSpan* S : Stances)
			{
				if (*S->Start - GSpanEpsilon <= T && (!S->End.IsSet() || T < *S->End - GSpanEpsilon))
				{
					return true;
				}
			}
			return false;
		};
		for (const int32 I : Order)
		{
			const FItem& It = Items[I];
			const FSpan& T = SpanOf(I);
			if (!T.Start.IsSet())
			{
				continue;
			}
			if (It.Kind == EKind::Gesture)
			{
				for (const FSpan* S : Stances)
				{
					if (Overlaps(T.Start, T.End, S->Start, S->End))
					{
						Out.Add(Problem(GCodeHandBusy, It.Name, FString::Printf(TEXT("gesture %s plays during a rifle stance, when both hands are on the rifle - move it outside the stance or end the stance first"),
							*It.Name)));
						break;
					}
				}
			}
			if (It.Kind == EKind::Action && !Inside(*T.Start))
			{
				Out.Add(Problem(GCodeActionNoStance, It.Name, FString::Printf(TEXT("action %s starts at %.2f s, outside every rifle stance - an action plays from a stance (add one that covers it)"),
					*It.Name, *T.Start)));
			}
			for (const FWindow& W : Traversals)
			{
				if (Overlaps(T.Start, T.End, TOptional<double>(W.Start), TOptional<double>(W.End)))
				{
					Out.Add(Problem(GCodeInTraversal, It.Name, FString::Printf(TEXT("upper-body item %s overlaps a traversal (%.2f-%.2f s): it is switched off during the clip and blends back after it"),
						*It.Name, W.Start, W.End)));
					break;
				}
			}
		}
		return Out;
	}

	// =================================================================================================================================
	// weights
	// =================================================================================================================================

	double SpanWeight(double T, double Start, double End, double BlendInSeconds, double BlendOutSeconds)
	{
		if (!(End > Start) || T < Start || T > End)
		{
			return 0.0;
		}
		const double Length = End - Start;
		const double In = FMath::Clamp(BlendInSeconds, 0.0, Length);
		const double Out = FMath::Clamp(BlendOutSeconds, 0.0, Length);
		double W = 1.0;
		if (In > 0.0)
		{
			W = FMath::Min(W, (T - Start) / In);
		}
		if (Out > 0.0)
		{
			W = FMath::Min(W, (End - T) / Out);
		}
		return FMath::Clamp(W, 0.0, 1.0);
	}

	void HoldOpenStanceEdges(FTrackItem& TI, const FSpan& Span, double RecordStartSeconds, double RecordEndSeconds)
	{
		if (TI.Item.Kind != EKind::Stance || !Span.Start.IsSet())
		{
			return;
		}
		if (TI.Item.AnchorMark.IsEmpty() && *Span.Start <= GSpanEpsilon && RecordStartSeconds < TI.Start)
		{
			TI.Start = RecordStartSeconds;
			TI.Item.BlendInSeconds = 0.0;
		}
		if (Span.EndRule == TEXT("take_end") && RecordEndSeconds > TI.End)
		{
			TI.End = RecordEndSeconds;
			TI.Item.BlendOutSeconds = 0.0;
		}
	}

	double TraversalFactor(double T, const TArray<FWindow>& Windows)
	{
		double Factor = 1.0;
		const double B = GTraversalBlendSeconds;
		for (const FWindow& W : Windows)
		{
			double F = 1.0;
			if (T >= W.Start && T <= W.End)
			{
				F = 0.0;
			}
			else if (T < W.Start && T > W.Start - B)
			{
				F = (W.Start - T) / B;
			}
			else if (T > W.End && T < W.End + B)
			{
				F = (T - W.End) / B;
			}
			Factor = FMath::Min(Factor, F);
		}
		return FMath::Clamp(Factor, 0.0, 1.0);
	}

	// =================================================================================================================================
	// gestures + envelope
	// =================================================================================================================================

	bool FindGesturePreset(const FString& Gesture, FGesturePreset& Out)
	{
		// TUNABLES (doc 108b): character frame from the feet, UE cm, the RIGHT hand (the left mirrors Y); curls thumb .. pinky.
		Out = FGesturePreset();
		auto Curls = [&Out](float T, float I, float M, float R, float P)
		{
			Out.Curls[0] = T; Out.Curls[1] = I; Out.Curls[2] = M; Out.Curls[3] = R; Out.Curls[4] = P;
		};
		if (Gesture == TEXT("fist"))
		{
			Curls(1.f, 1.f, 1.f, 1.f, 1.f);
			return true;
		}
		if (Gesture == TEXT("raise"))
		{
			Out.bMovesHand = true;
			Out.RightHandSelfCm = FVector(15.0, 25.0, 195.0);
			Curls(0.15f, 0.15f, 0.15f, 0.15f, 0.15f);
			return true;
		}
		if (Gesture == TEXT("point"))
		{
			Out.bMovesHand = true;
			Out.bPoints = true;
			Out.RightHandSelfCm = FVector(55.0, 20.0, 140.0);
			Curls(0.6f, 0.f, 1.f, 1.f, 1.f);
			return true;
		}
		if (Gesture == TEXT("wave"))
		{
			Out.bMovesHand = true;
			Out.bWave = true;
			Out.RightHandSelfCm = FVector(25.0, 35.0, 175.0);
			Curls(0.1f, 0.1f, 0.1f, 0.1f, 0.1f);
			return true;
		}
		if (Gesture == TEXT("palm"))
		{
			Out.bMovesHand = true;
			Out.RightHandSelfCm = FVector(45.0, 20.0, 135.0);
			return true;
		}
		if (Gesture == TEXT("pose"))
		{
			return true; // fingers from the item (or open); the hand moves only with a target
		}
		return false;
	}

	FVector ClampToEnvelope(const FVector& WantedCs, const FArmReach& Reach, double& OutMovedCm)
	{
		FVector P = WantedCs;
		// 1. Out of the torso capsule (pelvis -> neck): pushed away from the closest point of its axis.
		const FVector Axis = Reach.TorsoTopCs - Reach.TorsoBottomCs;
		const double AxisLen2 = Axis.SizeSquared();
		const double U = AxisLen2 > UE_SMALL_NUMBER ? FMath::Clamp(FVector::DotProduct(P - Reach.TorsoBottomCs, Axis) / AxisLen2, 0.0, 1.0) : 0.0;
		const FVector Closest = Reach.TorsoBottomCs + Axis * U;
		const FVector Away = P - Closest;
		if (Away.Size() < Reach.TorsoRadiusCm)
		{
			// Inside: out along the horizontal-ish direction from the axis (the shoulder's side when the point is ON the axis).
			FVector Dir = Away.GetSafeNormal();
			if (Dir.IsNearlyZero())
			{
				Dir = (Reach.ShoulderCs - Closest).GetSafeNormal();
			}
			if (Dir.IsNearlyZero())
			{
				Dir = FVector::ForwardVector;
			}
			P = Closest + Dir * Reach.TorsoRadiusCm;
		}
		// 2. Within reach of the shoulder.
		const FVector FromShoulder = P - Reach.ShoulderCs;
		if (Reach.MaxReachCm > 0.0 && FromShoulder.Size() > Reach.MaxReachCm)
		{
			P = Reach.ShoulderCs + FromShoulder.GetSafeNormal() * Reach.MaxReachCm;
		}
		OutMovedCm = FVector::Dist(P, WantedCs);
		return P;
	}

	// =================================================================================================================================
	// catalogue
	// =================================================================================================================================

	bool ParseUpperCatalogue(const FString& Json, const FString& PathForMessages, FCatalogue& Out, FString& OutError)
	{
		Out = FCatalogue();
		Out.Path = PathForMessages;
		auto Fail = [&Out, &OutError, &PathForMessages](const FString& Why)
		{
			Out.Weapons.Reset(); // never a partial list
			OutError = FString::Printf(TEXT("upper-body clip list %s: %s"), *PathForMessages, *Why);
			return false;
		};
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Root) || !Root.IsValid())
		{
			return Fail(TEXT("not a JSON object"));
		}
		const TSharedPtr<FJsonValue> UpperValue = Root->TryGetField(TEXT("upper"));
		if (!UpperValue.IsValid())
		{
			return true; // no upper-body clips listed: an empty catalogue
		}
		const TSharedPtr<FJsonObject> Upper = UpperValue->Type == EJson::Object ? UpperValue->AsObject() : nullptr;
		if (!Upper.IsValid())
		{
			return Fail(TEXT("'upper' must be an object {<weapon>: {<action>: {clips: [...], additive?}, stance: {<pose>: {clips: [...]}}}}"));
		}
		// One entry: {"clips": [object paths], "additive"?: bool}. Where = "upper.rifle.fire" for the messages.
		auto ParseEntry = [](const TSharedPtr<FJsonValue>& Value, const FString& Where, FUpperEntry& Parsed, FString& Why)
		{
			const TSharedPtr<FJsonObject> Entry = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
			if (!Entry.IsValid())
			{
				Why = FString::Printf(TEXT("%s must be an object {clips: [...], additive?}"), *Where);
				return false;
			}
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Entry->Values)
			{
				if (Field.Key == TEXT("additive"))
				{
					// EJson::Boolean only: FJsonValueNumber::TryGetBool accepts any number (1 -> true), which would let "additive": 1 through.
					bool b = false;
					if (!Field.Value.IsValid() || Field.Value->Type != EJson::Boolean || !Field.Value->TryGetBool(b))
					{
						Why = FString::Printf(TEXT("%s.additive must be true or false"), *Where);
						return false;
					}
					Parsed.bAdditive = b;
				}
				else if (Field.Key != TEXT("clips") && !Field.Key.StartsWith(TEXT("_")))
				{
					Why = FString::Printf(TEXT("%s has unknown key '%s' (clips, additive)"), *Where, *Field.Key);
					return false;
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Clips = nullptr;
			if (!Entry->TryGetArrayField(TEXT("clips"), Clips) || !Clips || Clips->Num() == 0)
			{
				Why = FString::Printf(TEXT("%s.clips must be a non-empty list of object paths"), *Where);
				return false;
			}
			for (const TSharedPtr<FJsonValue>& V : *Clips)
			{
				FString P;
				if (!V.IsValid() || !V->TryGetString(P) || !P.StartsWith(TEXT("/")) || P != P.TrimStartAndEnd())
				{
					Why = FString::Printf(TEXT("%s.clips: every entry must be an object path string starting with '/', got '%s'"), *Where, *P);
					return false;
				}
				for (const FString& Seen : Parsed.Clips)
				{
					if (Seen.Equals(P, ESearchCase::IgnoreCase))
					{
						Why = FString::Printf(TEXT("%s.clips lists %s twice"), *Where, *P);
						return false;
					}
				}
				Parsed.Clips.Add(P);
			}
			return true;
		};
		for (const TPair<FString, TSharedPtr<FJsonValue>>& WeaponPair : Upper->Values)
		{
			if (WeaponPair.Key.StartsWith(TEXT("_")))
			{
				continue; // a note: never read
			}
			if (!IsWeaponName(WeaponPair.Key))
			{
				return Fail(FString::Printf(TEXT("upper.%s: unknown weapon (rifle, pistol, shotgun)"), *WeaponPair.Key));
			}
			const TSharedPtr<FJsonObject> WeaponObject = WeaponPair.Value.IsValid() && WeaponPair.Value->Type == EJson::Object ? WeaponPair.Value->AsObject() : nullptr;
			if (!WeaponObject.IsValid())
			{
				return Fail(FString::Printf(TEXT("upper.%s must be an object {<action>: {clips: [...]}, stance: {...}}"), *WeaponPair.Key));
			}
			FWeaponClips Clips;
			FString Why;
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : WeaponObject->Values)
			{
				if (Pair.Key.StartsWith(TEXT("_")))
				{
					continue;
				}
				if (Pair.Key == TEXT("stance"))
				{
					const TSharedPtr<FJsonObject> Stances = Pair.Value.IsValid() && Pair.Value->Type == EJson::Object ? Pair.Value->AsObject() : nullptr;
					if (!Stances.IsValid())
					{
						return Fail(FString::Printf(TEXT("upper.%s.stance must be an object {<hip|ads|crouch>: {clips: [...]}}"), *WeaponPair.Key));
					}
					for (const TPair<FString, TSharedPtr<FJsonValue>>& Pose : Stances->Values)
					{
						if (Pose.Key.StartsWith(TEXT("_")))
						{
							continue;
						}
						if (Pose.Key != TEXT("hip") && Pose.Key != TEXT("ads") && Pose.Key != TEXT("crouch"))
						{
							return Fail(FString::Printf(TEXT("upper.%s.stance.%s: unknown pose (hip, ads, crouch)"), *WeaponPair.Key, *Pose.Key));
						}
						FUpperEntry Parsed;
						if (!ParseEntry(Pose.Value, FString::Printf(TEXT("upper.%s.stance.%s"), *WeaponPair.Key, *Pose.Key), Parsed, Why))
						{
							return Fail(Why);
						}
						Clips.Stances.Add(Pose.Key, MoveTemp(Parsed));
					}
					continue;
				}
				FUpperEntry Parsed;
				if (!ParseEntry(Pair.Value, FString::Printf(TEXT("upper.%s.%s"), *WeaponPair.Key, *Pair.Key), Parsed, Why))
				{
					return Fail(Why);
				}
				Clips.Actions.Add(Pair.Key, MoveTemp(Parsed));
			}
			Out.Weapons.Add(WeaponPair.Key, MoveTemp(Clips));
		}
		return true;
	}

	bool LoadUpperCatalogue(FCatalogue& Out, FString& OutError)
	{
		const FString Path = TheatreBeatClips::ClipListPath();
		FString Json;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
		{
			OutError = FString::Printf(TEXT("upper-body clip list: cannot read %s"),
				Path.IsEmpty() ? TEXT("Content/Direction/beat_clips.json (the Theatre plugin was not found)") : *Path);
			return false;
		}
		return ParseUpperCatalogue(Json, Path, Out, OutError);
	}

	bool SelectUpperClip(const FCatalogue& Catalogue, const FString& Weapon, const FString& ClipOrName, FString& OutPath, FString& OutHow,
		FString& OutWhyNot, bool& bOutNotForWeapon)
	{
		OutPath.Reset();
		OutHow.Reset();
		OutWhyNot.Reset();
		bOutNotForWeapon = false;
		if (ClipOrName.StartsWith(TEXT("/")))
		{
			OutPath = ClipOrName;
			OutHow = TEXT("the item's clip (an object path)");
			return true;
		}
		const FWeaponClips* Clips = Catalogue.Weapons.Find(Weapon);
		const FUpperEntry* Entry = Clips && ClipOrName != TEXT("stance") ? Clips->Actions.Find(ClipOrName) : nullptr;
		if (!Entry || Entry->Clips.Num() == 0)
		{
			TArray<FString> Names;
			if (Clips)
			{
				Clips->Actions.GetKeys(Names);
			}
			Names.Sort();
			bOutNotForWeapon = true;
			OutWhyNot = FString::Printf(TEXT("%s: action '%s' is not an object path ('/...') and beat_clips.json lists no upper.%s.%s clip (the %s has: %s)"),
				GCodeActionNotForWeapon, *ClipOrName, Weapon.IsEmpty() ? TEXT("<no weapon>") : *Weapon, *ClipOrName,
				Weapon.IsEmpty() ? TEXT("character") : *Weapon, Names.Num() > 0 ? *FString::Join(Names, TEXT(", ")) : TEXT("none"));
			return false;
		}
		OutPath = Entry->Clips[0];
		OutHow = FString::Printf(TEXT("the first upper.%s.%s clip in beat_clips.json"), *Weapon, *ClipOrName);
		return true;
	}

	FString StancePoseClip(const FCatalogue& Catalogue, const FString& Weapon, const FString& Stance)
	{
		const FWeaponClips* Clips = Catalogue.Weapons.Find(Weapon);
		const FUpperEntry* Entry = Clips ? Clips->Stances.Find(Stance) : nullptr;
		return Entry && Entry->Clips.Num() > 0 ? Entry->Clips[0] : FString();
	}

	TOptional<bool> CatalogueAdditive(const FCatalogue& Catalogue, const FString& Weapon, const FString& Action)
	{
		const FWeaponClips* Clips = Catalogue.Weapons.Find(Weapon);
		const FUpperEntry* Entry = Clips ? Clips->Actions.Find(Action) : nullptr;
		return Entry ? Entry->bAdditive : TOptional<bool>();
	}

	// =================================================================================================================================
	// fingerprint references
	// =================================================================================================================================

	bool CollectClipRefs(const TArray<TSharedPtr<FJsonValue>>* UpperValues, const TArray<TSharedPtr<FJsonValue>>& MarkValues,
		const TArray<TSharedPtr<FJsonValue>>* WeaponValues, FClipRefs& Out, FString& OutError)
	{
		Out = FClipRefs();
		if (UpperValues && !ParseItemsJson(*UpperValues, Out.Items, OutError))
		{
			return false;
		}
		if (WeaponValues)
		{
			FWeapon Weapon;
			if (!ParseWeaponJson(*WeaponValues, Weapon, OutError))
			{
				return false;
			}
			Out.Weapon = Weapon.Weapon;
		}
		for (const TSharedPtr<FJsonValue>& MV : MarkValues)
		{
			const TSharedPtr<FJsonObject> M = MV.IsValid() && MV->Type == EJson::Object ? MV->AsObject() : nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Beats = nullptr;
			if (!M.IsValid() || !M->TryGetArrayField(TEXT("beats"), Beats) || !Beats)
			{
				continue;
			}
			for (const TSharedPtr<FJsonValue>& BV : *Beats)
			{
				const TSharedPtr<FJsonObject> B = BV.IsValid() && BV->Type == EJson::Object ? BV->AsObject() : nullptr;
				if (B.IsValid() && StringField(B, TEXT("kind")) == TheatreBeatClips::PerformKind())
				{
					FPerformRef Ref;
					Ref.Mark = StringField(M, TEXT("name"));
					Ref.Beat = StringField(B, TEXT("name"));
					Ref.Variant = StringField(B, TEXT("variant"));
					Out.Performs.Add(MoveTemp(Ref));
				}
			}
		}
		return true;
	}

	FString CanonicalUpperClips(const FClipRefs& Refs, const FCatalogue* Upper, const TheatreBeatClips::FClipList* Beats)
	{
		TArray<const FItem*> Items;
		for (const FItem& It : Refs.Items)
		{
			if (It.Kind != EKind::Gesture)
			{
				Items.Add(&It);
			}
		}
		Items.Sort([](const FItem& A, const FItem& B) { return A.Name.Compare(B.Name, ESearchCase::CaseSensitive) < 0; });
		TArray<FString> Lines;
		for (const FItem* It : Items)
		{
			if (It->Kind == EKind::Stance)
			{
				const FString Pose = Upper ? StancePoseClip(*Upper, Refs.Weapon, It->Stance) : FString(TEXT("unreadable"));
				Lines.Add(FString::Printf(TEXT("%s=%s/stance/%s:%s"), *It->Name, *Refs.Weapon, *It->Stance, Pose.IsEmpty() ? TEXT("none") : *Pose));
				continue;
			}
			FString Path, How, WhyNot;
			bool bNotForWeapon = false;
			const FString Resolved = !Upper ? FString(TEXT("unreadable"))
				: SelectUpperClip(*Upper, Refs.Weapon, It->Clip, Path, How, WhyNot, bNotForWeapon) ? Path : FString::Printf(TEXT("unresolved:%s"), *It->Clip);
			Lines.Add(FString::Printf(TEXT("%s=%s/action:%s"), *It->Name, *Refs.Weapon, *Resolved));
		}
		for (const FPerformRef& P : Refs.Performs)
		{
			FString Path, How, WhyNot;
			const FString Resolved = !Beats ? FString(TEXT("unreadable"))
				: TheatreBeatClips::SelectClip(*Beats, TheatreBeatClips::PerformKind(), P.Variant, Path, How, WhyNot) ? Path : FString::Printf(TEXT("unresolved:%s"), *P.Variant);
			Lines.Add(FString::Printf(TEXT("%s/%s=perform:%s"), *P.Mark, *P.Beat, *Resolved));
		}
		return FString::Join(Lines, TEXT("\n"));
	}

	FString UpperClipsHash(const FClipRefs& Refs)
	{
		FCatalogue Upper;
		TheatreBeatClips::FClipList Beats;
		FString Error;
		const bool bUpper = LoadUpperCatalogue(Upper, Error);
		const bool bBeats = TheatreBeatClips::LoadClipList(Beats, Error);
		return FMD5::HashAnsiString(*CanonicalUpperClips(Refs, bUpper ? &Upper : nullptr, bBeats ? &Beats : nullptr));
	}

	// =================================================================================================================================
	// the rifle
	// =================================================================================================================================

	FVector PyBoneVectorToUe(const FVector& V)
	{
		return FVector(V.X, -V.Z, V.Y);
	}

	FTransform PyBoneBasisToUe(const FTransform& InPy)
	{
		// A frame expressed in the Python bone basis -> the same frame in UE's bone frame: its origin and its three axes, each
		// turned by PyBoneVectorToUe (a proper rotation, det +1, so the frame stays right-handed in UE's sense).
		const FVector X = PyBoneVectorToUe(InPy.GetUnitAxis(EAxis::X));
		const FVector Y = PyBoneVectorToUe(InPy.GetUnitAxis(EAxis::Y));
		const FVector Z = PyBoneVectorToUe(InPy.GetUnitAxis(EAxis::Z));
		return FTransform(FMatrix(X, Y, Z, FVector::ZeroVector).ToQuat(), PyBoneVectorToUe(InPy.GetLocation()), InPy.GetScale3D());
	}

	bool ParseWeaponJson(const TArray<TSharedPtr<FJsonValue>>& Rows, FWeapon& Out, FString& OutError)
	{
		Out = FWeapon();
		for (const TSharedPtr<FJsonValue>& RV : Rows)
		{
			const TSharedPtr<FJsonObject> R = RV.IsValid() && RV->Type == EJson::Object ? RV->AsObject() : nullptr;
			if (!R.IsValid())
			{
				OutError = TEXT("upper_weapon: a row is not an object");
				return false;
			}
			const FString Joint = StringField(R, TEXT("joint"));
			const FString Weapon = StringField(R, TEXT("weapon"));
			if ((Joint != TEXT("hand_r") && Joint != TEXT("hand_l")) || !IsWeaponName(Weapon))
			{
				continue; // on the back / another joint, or a held prop that is not a weapon
			}
			Out.bHeld = true;
			Out.Weapon = Weapon;
			Out.WeaponHand = Joint == TEXT("hand_l") ? EHand::Left : EHand::Right;
			Out.Prop = StringField(R, TEXT("prop"));
			const TArray<TSharedPtr<FJsonValue>>* Foregrip = nullptr;
			if (R->TryGetArrayField(TEXT("foregrip"), Foregrip) && Foregrip)
			{
				const TSharedPtr<FJsonValue> GripValue = R->TryGetField(TEXT("grip"));
				FTransform Grip = FTransform::Identity;
				double C[3] = { 0.0, 0.0, 0.0 };
				bool bPoint = Foregrip->Num() == 3;
				for (int32 I = 0; bPoint && I < 3; ++I)
				{
					bPoint = (*Foregrip)[I].IsValid() && (*Foregrip)[I]->TryGetNumber(C[I]) && FMath::IsFinite(C[I]);
				}
				// The grip's location is None when the holder's joint unit could not be measured (doc 99 hold_view): then nothing is placed.
				if (!bPoint || (GripValue.IsValid() && !GripValue->IsNull() && !ParseFrame(GripValue->AsObject(), Grip)))
				{
					OutError = FString::Printf(TEXT("upper_weapon %s: foregrip must be [x, y, z] and grip {location, forward, right, up}"), *Out.Prop);
					return false;
				}
				// The grip arrives in the Python hold code's bone basis (animlib._route_holds._joint_to_bone: the joint frame as read
				// through USD). UE's actual bone frame - the one WeaponHandWorld (the capture mesh's socket) and the rig use - is that
				// basis turned 90 deg about the bone's X: v_ue = (x, -z, y) of v_py. MEASURED 2026-11-11 (8 finger bases per hand, the
				// recorded skeleton vs Lyra's UE5 clip on the same skeleton: 0.0 deg). Without it the support point and hand turned
				// 90 deg about the weapon hand's X (the lead saw the wrist through the handguard, then the palm over it).
				Grip = PyBoneBasisToUe(Grip);
				// The prop's frame in the weapon hand's bone frame (the grip), applied to the support point in the prop's frame.
				Out.SupportPointInHandCm = Grip.TransformPosition(FVector(C[0], C[1], C[2]));
				// 2026-11-11: the support hand's orientation on the prop, when the prop has one (both axes or neither).
				FVector Axes[2];
				bool bFrame = true;
				const TCHAR* const Names[2] = { TEXT("foregrip_forward"), TEXT("foregrip_up") };
				for (int32 A = 0; A < 2 && bFrame; ++A)
				{
					const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
					double V[3] = { 0.0, 0.0, 0.0 };
					bFrame = R->TryGetArrayField(Names[A], Arr) && Arr && Arr->Num() == 3;
					for (int32 I = 0; bFrame && I < 3; ++I)
					{
						bFrame = (*Arr)[I].IsValid() && (*Arr)[I]->TryGetNumber(V[I]) && FMath::IsFinite(V[I]);
					}
					Axes[A] = FVector(V[0], V[1], V[2]);
					bFrame = bFrame && !Axes[A].IsNearlyZero();
				}
				if (bFrame)
				{
					const FQuat OnProp = FRotationMatrix::MakeFromXZ(Axes[0], Axes[1]).ToQuat();
					Out.SupportRotInHand = (Grip.GetRotation() * OnProp).GetNormalized();
				}
			}
			return true; // the first held weapon (one hold per shot, doc 99 D3)
		}
		return true;
	}

	// =================================================================================================================================
	// the evaluation
	// =================================================================================================================================

	namespace
	{
		FVector SelfToWorld(const FFrameInput& In, const FVector& SelfCm)
		{
			return In.FeetWorld + FRotator(0.0, In.ActorYawDeg, 0.0).RotateVector(SelfCm);
		}

		FArmReach ReachOf(const FFrameInput& In, int32 Side)
		{
			FArmReach R;
			const FBoneSample& B = In.Bones;
			R.ShoulderCs = B.UpperArm[Side].GetLocation();
			R.MaxReachCm = (FVector::Dist(B.UpperArm[Side].GetLocation(), B.LowerArm[Side].GetLocation())
				+ FVector::Dist(B.LowerArm[Side].GetLocation(), B.Hand[Side].GetLocation())) * GReachFraction;
			R.TorsoBottomCs = B.Pelvis.GetLocation();
			R.TorsoTopCs = B.Neck.GetLocation();
			return R;
		}
	}

	FPose Evaluate(const FTrack& Track, double T, const FFrameInput& In)
	{
		FPose Pose;
		const double Factor = TraversalFactor(T, Track.Traversals);
		Pose.LayerWeight = static_cast<float>(Factor);
		for (int32 Side = 0; Side < 2; ++Side)
		{
			Pose.HandGoal[Side] = In.bHasBones ? In.Bones.Hand[Side] : FTransform::Identity;
		}

		// ---- the stance (one at a time): aim + the support hand on the rifle's foregrip.
		int32 Stance = INDEX_NONE;
		double StanceW = 0.0;
		int32 Action = INDEX_NONE;
		for (int32 I = 0; I < Track.Items.Num(); ++I)
		{
			const FTrackItem& TI = Track.Items[I];
			const double W = SpanWeight(T, TI.Start, TI.End, TI.Item.BlendInSeconds, TI.Item.BlendOutSeconds);
			if (W <= 0.0)
			{
				continue;
			}
			if (TI.Item.Kind == EKind::Stance && W > StanceW)
			{
				Stance = I;
				StanceW = W;
			}
			else if (TI.Item.Kind == EKind::Action && Action == INDEX_NONE)
			{
				Action = I;
			}
		}
		if (Stance != INDEX_NONE)
		{
			const FTrackItem& S = Track.Items[Stance];
			const double W = StanceW * Factor;
			const EAimOffset Offset = AimOffsetFor(Track.Weapon.Weapon, S.Item.Stance);
			if (Offset != EAimOffset::None)
			{
				Pose.AimAlpha = static_cast<float>(W);
				Pose.AimOffsetIndex = static_cast<int32>(Offset);
				// An action's own aim target wins while it plays; else the stance's; none = straight ahead (0, 0).
				const FTrackItem* AimFrom = Action != INDEX_NONE && Track.Items[Action].bAimWorld ? &Track.Items[Action] : (S.bAimWorld ? &S : nullptr);
				if (AimFrom)
				{
					const FVector Chest = In.bHasBones ? In.MeshToWorld.TransformPosition(In.Bones.Chest.GetLocation()) : In.FeetWorld + FVector(0.0, 0.0, 140.0);
					const FVector Dir = AimFrom->AimWorld - Chest;
					if (!Dir.IsNearlyZero())
					{
						const double Yaw = FMath::FindDeltaAngleDegrees(In.ActorYawDeg, FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X)));
						const double Pitch = FMath::RadiansToDegrees(FMath::Atan2(Dir.Z, Dir.Size2D()));
						Pose.AimYawDeg = static_cast<float>(FMath::Clamp(Yaw, -GAimLimitDeg, GAimLimitDeg));
						Pose.AimPitchDeg = static_cast<float>(FMath::Clamp(Pitch, -GAimLimitDeg, GAimLimitDeg));
					}
				}
			}
			if (Track.Weapon.bHeld && Track.Weapon.SupportPointInHandCm.IsSet() && In.bHasWeaponHand && In.bHasBones)
			{
				// The support hand on the weapon's foregrip: a POINT (the prop's theatre:hold:foregrip, through the grip), with the wrist
				// kept straight on its forearm (no hand orientation is authored - the gesture rule).
				const int32 Support = Track.Weapon.WeaponHand == EHand::Left ? 1 : 0;
				// The point is where the VISIBLE hand must be (the prop follows the visible weapon hand); the rig moves the SIM hand,
				// so aim the sim hand off by the retarget's visible-minus-sim offset (2026-11-11).
				const FVector GoalWorld = In.WeaponHandWorld.TransformPosition(*Track.Weapon.SupportPointInHandCm)
					- (In.bHasSupportRetargetDelta ? In.SupportVisibleMinusSimWorld : FVector::ZeroVector);
				double Moved = 0.0;
				const FVector GoalCs = ClampToEnvelope(In.MeshToWorld.InverseTransformPosition(GoalWorld), ReachOf(In, Support), Moved);
				if (Moved > GClampReportCm)
				{
					FClampNote Note;
					Note.Item = Stance;
					Note.MovedCm = Moved;
					Pose.Clamps.Add(Note);
				}
				// 2026-11-11: the prop's own hand orientation when it has one (the palm wraps the foregrip as Lyra's clip has it);
				// otherwise the wrist stays straight on its forearm.
				const FQuat GoalRot = Track.Weapon.SupportRotInHand.IsSet()
					? In.MeshToWorld.InverseTransformRotation(In.WeaponHandWorld.GetRotation() * *Track.Weapon.SupportRotInHand)
					: In.Bones.LowerArm[Support].GetRotation() * Track.HandRefLocal[Support];
				Pose.HandGoal[Support] = FTransform(GoalRot, GoalCs);
				Pose.HandAlpha[Support] = static_cast<float>(W);
			}
		}

		// ---- gestures (per hand, one at a time): the hand goal + the finger curls.
		for (int32 I = 0; I < Track.Items.Num(); ++I)
		{
			const FTrackItem& G = Track.Items[I];
			if (G.Item.Kind != EKind::Gesture)
			{
				continue;
			}
			const double W = SpanWeight(T, G.Start, G.End, G.Item.BlendInSeconds, G.Item.BlendOutSeconds) * Factor;
			FGesturePreset Preset;
			if (W <= 0.0 || !FindGesturePreset(G.Item.Gesture, Preset))
			{
				continue;
			}
			for (int32 Side = 0; Side < 2; ++Side)
			{
				if (!UsesHand(G.Item.Hand, Side))
				{
					continue;
				}
				for (int32 F = 0; F < 5; ++F)
				{
					const double Curl = G.Item.Fingers.Num() == GNumFingers ? G.Item.Fingers[Side * 5 + F] : static_cast<double>(Preset.Curls[F]);
					Pose.Curls[Side * 5 + F] = static_cast<float>(FMath::Clamp(Curl * W, 0.0, 1.0));
				}
				const bool bMoves = Preset.bMovesHand || G.bTargetSelf || G.bTargetWorld;
				if (!bMoves || !In.bHasBones || W < Pose.HandAlpha[Side])
				{
					continue;
				}
				const double Mirror = Side == 0 ? -1.0 : 1.0;
				FVector WantWorld;
				if (G.bTargetSelf)
				{
					// `self:` names the item's hand's point; with both hands it is the right hand's and the left mirrors it.
					const FVector Self = G.Item.Hand == EHand::Both ? FVector(G.TargetSelf.X, G.TargetSelf.Y * Mirror, G.TargetSelf.Z) : G.TargetSelf;
					WantWorld = SelfToWorld(In, Self);
				}
				else if (G.bTargetWorld && Preset.bPoints)
				{
					const FVector Shoulder = In.MeshToWorld.TransformPosition(In.Bones.UpperArm[Side].GetLocation());
					const FVector Dir = (G.TargetWorld - Shoulder).GetSafeNormal();
					WantWorld = Dir.IsNearlyZero() ? G.TargetWorld : Shoulder + Dir * GPointReachCm;
				}
				else if (G.bTargetWorld)
				{
					WantWorld = G.TargetWorld;
				}
				else
				{
					FVector Self(Preset.RightHandSelfCm.X, Preset.RightHandSelfCm.Y * Mirror, Preset.RightHandSelfCm.Z);
					if (Preset.bWave)
					{
						Self.Y += Mirror * GWaveAmplitudeCm * FMath::Sin(2.0 * UE_DOUBLE_PI * GWaveHz * (T - G.Start));
					}
					WantWorld = SelfToWorld(In, Self);
				}
				double Moved = 0.0;
				const FVector GoalCs = ClampToEnvelope(In.MeshToWorld.InverseTransformPosition(WantWorld), ReachOf(In, Side), Moved);
				if (Moved > GClampReportCm)
				{
					FClampNote Note;
					Note.Item = I;
					Note.MovedCm = Moved;
					Pose.Clamps.Add(Note);
				}
				// The wrist stays straight: the hand's REF-POSE rotation relative to its forearm, on the forearm as it is now.
				const FQuat Rot = In.Bones.LowerArm[Side].GetRotation() * Track.HandRefLocal[Side];
				Pose.HandGoal[Side] = FTransform(Rot, GoalCs);
				Pose.HandAlpha[Side] = static_cast<float>(W);
			}
		}
		return Pose;
	}

	// =================================================================================================================================
	// cues
	// =================================================================================================================================

	TArray<FCue> BuildCues(const FTrack& Track, const TMap<int32, FClipInfo>& Clips)
	{
		TArray<FCue> Out;
		// Non-additive actions interrupt the stance pose (they replace the arms); additive ones play on top of it.
		struct FInterrupt
		{
			double Start = 0.0;
			double End = 0.0;
			double BlendIn = 0.0;
			double BlendOut = 0.0;
		};
		TArray<FInterrupt> Interrupts;
		for (int32 I = 0; I < Track.Items.Num(); ++I)
		{
			const FTrackItem& A = Track.Items[I];
			const FClipInfo* Clip = Clips.Find(I);
			if (A.Item.Kind != EKind::Action || !Clip || Clip->Seconds <= 0.0 || !(A.End > A.Start))
			{
				continue;
			}
			FCue Cue;
			Cue.Item = I;
			Cue.ClipPath = Clip->Path;
			Cue.StartSeconds = A.Start;
			Cue.LengthSeconds = A.End - A.Start;
			Cue.ClipSeconds = Clip->Seconds;
			Cue.BlendInSeconds = A.Item.BlendInSeconds;
			Cue.BlendOutSeconds = A.Item.BlendOutSeconds;
			Cue.bAdditive = Clip->bAdditive;
			Cue.bStopGroup = !Clip->bAdditive;
			Cue.What = FString::Printf(TEXT("action %s"), *A.Item.Name);
			Out.Add(Cue);
			if (!Clip->bAdditive)
			{
				Interrupts.Add({ A.Start, A.End, A.Item.BlendInSeconds, A.Item.BlendOutSeconds });
			}
		}
		Interrupts.Sort([](const FInterrupt& X, const FInterrupt& Y) { return X.Start < Y.Start; });
		for (int32 I = 0; I < Track.Items.Num(); ++I)
		{
			const FTrackItem& S = Track.Items[I];
			const FClipInfo* Clip = Clips.Find(I);
			if (S.Item.Kind != EKind::Stance || !Clip || Clip->Seconds <= 0.0 || !(S.End > S.Start))
			{
				continue;
			}
			// The stance's segments between the actions that interrupt it. A segment after an action starts at the action's blend-out
			// (cross-fade); one that ends at an action runs a margin longer (the action's group stop ends it, over its blend-in).
			double SegStart = S.Start;
			double SegBlendIn = S.Item.BlendInSeconds;
			int32 Segment = 0;
			auto AddSegment = [&](double From, double To, bool bEndsAtStanceEnd, double BlendIn)
			{
				if (To - From <= GSpanEpsilon)
				{
					return;
				}
				FCue Cue;
				Cue.Item = I;
				Cue.ClipPath = Clip->Path;
				Cue.StartSeconds = From;
				Cue.LengthSeconds = (To - From) + (bEndsAtStanceEnd ? 0.0 : GStanceResumeMarginSeconds);
				Cue.ClipSeconds = Clip->Seconds;
				Cue.BlendInSeconds = BlendIn;
				Cue.BlendOutSeconds = S.Item.BlendOutSeconds;
				Cue.bStopGroup = false;
				Cue.What = FString::Printf(TEXT("stance %s (%s) pose, segment %d"), *S.Item.Name, *S.Item.Stance, Segment++);
				Out.Add(Cue);
			};
			for (const FInterrupt& X : Interrupts)
			{
				if (X.End <= S.Start + GSpanEpsilon || X.Start >= S.End - GSpanEpsilon)
				{
					continue;
				}
				AddSegment(SegStart, FMath::Max(SegStart, X.Start), false, SegBlendIn);
				SegStart = FMath::Max(X.Start, X.End - X.BlendOut);
				SegBlendIn = X.BlendOut;
			}
			AddSegment(SegStart, S.End, true, SegBlendIn);
		}
		Out.Sort([](const FCue& A, const FCue& B) { return A.StartSeconds < B.StartSeconds || (A.StartSeconds == B.StartSeconds && A.Item < B.Item); });
		return Out;
	}
}
