// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreBeatClips.h"

#include "Actors/TheatreCharacterProxy.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/Skeleton.h"
#include "BonePose.h"
#include "Misc/MemStack.h"
#include "Blocking/TheatreRouteMontage.h"
#include "Blocking/TheatreRouteTiming.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "MotionWarpingComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TheatreStageSettings.h"
#include "UObject/SoftObjectPath.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreBeatClips, Log, All);

namespace TheatreBeatClips
{
	FName SlotName()
	{
		static const FName Name(TEXT("DefaultSlot"));
		return Name;
	}

	FString DescribeFacts(const FClipFacts& F)
	{
		return FString::Printf(TEXT("%s (%s%s, skeleton %s): plays %.4f s (length %.4f / rate %.3f) | blend in %.3f s, out %.3f s, auto blend-out %s%s | root over the clip: max %.2f cm, net %s cm, net yaw %+.2f deg, max yaw %.2f deg (%d samples; source root-motion flag %d) | %d notify event(s) on the source"),
			*F.ObjectPath, *F.AssetClass, F.bDynamicMontage ? TEXT(" as a dynamic montage") : TEXT(""), *F.SkeletonPath,
			F.PlaySeconds, F.LengthSeconds, F.RateScale, F.BlendInSeconds, F.BlendOutSeconds, F.bAutoBlendOut ? TEXT("on") : TEXT("OFF"),
			F.bAutoBlendOut ? *FString::Printf(TEXT(" from %.4f s"), F.AutoBlendOutStartSeconds) : TEXT(""),
			F.RootMaxTranslationCm, *F.RootNetTranslationCm.ToCompactString(), F.RootNetYawDeg, F.RootMaxYawDeg, F.NumRootSamples,
			F.bSourceRootMotionFlag ? 1 : 0, F.NumSourceNotifies);
	}

	// ---- the list -------------------------------------------------------------------------------------------------------------

	FString ClipListPath()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
		return Plugin.IsValid() ? FPaths::Combine(Plugin->GetContentDir(), TEXT("Direction"), TEXT("beat_clips.json")) : FString();
	}

	bool ParseClipList(const FString& Json, const FString& PathForMessages, FClipList& Out, FString& OutError)
	{
		Out = FClipList();
		Out.Path = PathForMessages;
		auto Fail = [&OutError, &PathForMessages](const FString& Why)
		{
			OutError = FString::Printf(TEXT("beat clip list %s: %s"), *PathForMessages, *Why);
			return false;
		};
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Root) || !Root.IsValid())
		{
			return Fail(TEXT("not a JSON object"));
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Root->Values)
		{
			// "events" (doc 89a X2, the traversal clips): its contents are ParseTraversalClips' to validate; here only its shape.
			if (Pair.Key == TEXT("events"))
			{
				if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::Object)
				{
					return Fail(TEXT("'events' must be an object {<traversal class>: {clips: [...]}}"));
				}
				continue;
			}
			// "pairs" (doc 95 section 4, the lead's takedown catalogue): parsed by theatre_py's _pair_catalogue today and by the C2 pairs
			// parser later; here only its shape, so the beat / traversal lists never fail on it. Not in BeatClipListHash (beats only).
			if (Pair.Key == TEXT("pairs"))
			{
				if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::Object)
				{
					return Fail(TEXT("'pairs' must be an object {<pair kind>: [entries]}"));
				}
				continue;
			}
			// "upper" (doc 108 s3.2, the upper-body clip catalogue): its contents are TheatreUpperBody::ParseUpperCatalogue's to validate (the
			// "events" precedent); here only its shape. Accepted BEFORE the content is merged (main-agent ruling 2026-11-06: parser first,
			// data second) - a file carrying it must not make every look-around unreadable. Not in BeatClipListHash.
			if (Pair.Key == TEXT("upper"))
			{
				if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::Object)
				{
					return Fail(TEXT("'upper' must be an object {<name>: {clips: [...], additive?}}"));
				}
				continue;
			}
			// A key starting with '_' is a note (stream A's "_proposal"): never read, never hashed.
			if (Pair.Key.StartsWith(TEXT("_")))
			{
				continue;
			}
			if (Pair.Key != TEXT("schemaVersion") && Pair.Key != TEXT("notes") && Pair.Key != TEXT("beats"))
			{
				return Fail(FString::Printf(TEXT("unknown top-level key '%s' (schemaVersion, notes, beats, events, pairs, upper only; '_' keys are notes)"), *Pair.Key));
			}
		}
		double Version = 0.0;
		if (!Root->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1.0)
		{
			return Fail(TEXT("schemaVersion must be 1"));
		}
		const TSharedPtr<FJsonObject>* Beats = nullptr;
		if (!Root->TryGetObjectField(TEXT("beats"), Beats) || !Beats || !Beats->IsValid())
		{
			return Fail(TEXT("'beats' must be an object {<beat kind>: {clips: [...]}}"));
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Kind : (*Beats)->Values)
		{
			const TSharedPtr<FJsonObject> Entry = Kind.Value.IsValid() ? Kind.Value->AsObject() : nullptr;
			if (!Entry.IsValid())
			{
				return Fail(FString::Printf(TEXT("beats.%s must be an object"), *Kind.Key));
			}
			// 2026-11-11 (choreoGRAPH sitOn, S2): beats.sitOn is the bench catalogue ({into: [...], idle, out}) - its contents are
			// TheatreRouteSit::ParseSitCatalogue's to validate (the "events" precedent); here only that it IS that shape, so a file carrying it
			// never makes every look-around unreadable. It never enters ClipsByKind: SelectClip has no list for sitOn (the sit resolver chooses
			// by approach direction, never "the first clip") and CanonicalBeatClipListText - the beat_clips.json= hash every look-around take
			// carries - is byte-identical with or without it. A sit take hashes its catalogue in ";sit=" (clips=) instead.
			if (Kind.Key == TEXT("sitOn"))
			{
				if (!Entry->HasField(TEXT("into")) || Entry->HasField(TEXT("clips")))
				{
					return Fail(TEXT("beats.sitOn must be the bench catalogue {into: [{direction, foot, clip}, ...], idle, out} (no 'clips' list: a sit's clip is chosen by approach direction)"));
				}
				continue;
			}
			const bool bPerform = Kind.Key == PerformKind();
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Entry->Values)
			{
				// Doc 108 (stream A's proposal): beats.perform may also list "additiveClips" / "laterRootMotion" - object paths, informational.
				if (bPerform && (Field.Key == TEXT("additiveClips") || Field.Key == TEXT("laterRootMotion")))
				{
					const TArray<TSharedPtr<FJsonValue>>* Extra = nullptr;
					if (!Entry->TryGetArrayField(Field.Key, Extra) || !Extra)
					{
						return Fail(FString::Printf(TEXT("beats.perform.%s must be a list of object paths"), *Field.Key));
					}
					for (const TSharedPtr<FJsonValue>& V : *Extra)
					{
						FString P;
						if (!V.IsValid() || !V->TryGetString(P) || !P.StartsWith(TEXT("/")) || P != P.TrimStartAndEnd())
						{
							return Fail(FString::Printf(TEXT("beats.perform.%s: every entry must be an object path string starting with '/', got '%s'"), *Field.Key, *P));
						}
					}
					continue;
				}
				if (Field.Key != TEXT("clips"))
				{
					return Fail(FString::Printf(TEXT("beats.%s has unknown key '%s' (clips only%s)"), *Kind.Key, *Field.Key,
						bPerform ? TEXT(", plus additiveClips / laterRootMotion on perform") : TEXT("")));
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Clips = nullptr;
			if (!Entry->TryGetArrayField(TEXT("clips"), Clips) || !Clips || Clips->Num() == 0)
			{
				return Fail(FString::Printf(TEXT("beats.%s.clips must be a non-empty list of object paths"), *Kind.Key));
			}
			TArray<FString> Paths;
			for (const TSharedPtr<FJsonValue>& V : *Clips)
			{
				FString P;
				if (!V.IsValid() || !V->TryGetString(P) || !P.StartsWith(TEXT("/")) || P != P.TrimStartAndEnd())
				{
					return Fail(FString::Printf(TEXT("beats.%s.clips: every entry must be an object path string starting with '/', got '%s'"), *Kind.Key, *P));
				}
				for (const FString& Seen : Paths)
				{
					if (Seen.Equals(P, ESearchCase::IgnoreCase))
					{
						return Fail(FString::Printf(TEXT("beats.%s.clips lists %s twice"), *Kind.Key, *P));
					}
				}
				Paths.Add(P);
			}
			Out.ClipsByKind.Add(Kind.Key, MoveTemp(Paths));
		}
		return true;
	}

	FString CanonicalBeatClipListText(const FClipList& List)
	{
		// The PARSED list (kinds sorted; each kind's clips in file order - the first is the default), not the file's bytes: the text
		// BeatClipListHash always hashed (moved here, 2026-11-06), minus `perform` (doc 108: the takes that use it carry ";upperclips=").
		TArray<FString> Kinds;
		List.ClipsByKind.GetKeys(Kinds);
		Kinds.Sort();
		FString Canonical;
		for (const FString& Kind : Kinds)
		{
			if (Kind == PerformKind())
			{
				continue;
			}
			Canonical += Kind + TEXT(":") + FString::Join(List.ClipsByKind.FindChecked(Kind), TEXT("|")) + TEXT("\n");
		}
		return Canonical;
	}

	bool LoadClipList(FClipList& Out, FString& OutError)
	{
		const FString Path = ClipListPath();
		if (Path.IsEmpty())
		{
			OutError = TEXT("beat clip list: the Theatre plugin was not found, so Content/Direction/beat_clips.json cannot be located");
			return false;
		}
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path))
		{
			OutError = FString::Printf(TEXT("beat clip list %s: cannot read the file"), *Path);
			return false;
		}
		FString Json;
		FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num());
		if (!ParseClipList(Json, Path, Out, OutError))
		{
			return false;
		}
		Out.ContentMd5 = FMD5::HashBytes(Bytes.GetData(), Bytes.Num());
		return true;
	}

	namespace
	{
		/** "/Mount/Path/Asset.Asset" -> "Asset" (the part after the last '.', else after the last '/'). */
		FString AssetNameOf(const FString& ObjectPath)
		{
			int32 Dot = INDEX_NONE, Slash = INDEX_NONE;
			ObjectPath.FindLastChar(TEXT('.'), Dot);
			ObjectPath.FindLastChar(TEXT('/'), Slash);
			return Dot > Slash ? ObjectPath.Mid(Dot + 1) : ObjectPath.Mid(Slash + 1);
		}
	}

	bool SelectClip(const FClipList& List, const FString& Kind, const FString& Variant, FString& OutObjectPath, FString& OutHow, FString& OutWhyNot)
	{
		OutObjectPath.Reset();
		OutHow.Reset();
		OutWhyNot.Reset();
		const TArray<FString>* Clips = List.ClipsByKind.Find(Kind);
		const FString ListName = FPaths::GetCleanFilename(List.Path.IsEmpty() ? FString(TEXT("beat_clips.json")) : List.Path);
		if (!Variant.IsEmpty())
		{
			if (Variant.StartsWith(TEXT("/")))
			{
				OutObjectPath = Variant;
				OutHow = TEXT("the beat's variant (an object path)");
				return true;
			}
			if (!Clips)
			{
				OutWhyNot = FString::Printf(TEXT("the beat's variant '%s' is not an object path ('/...') and %s lists no %s clips to match it against"), *Variant, *ListName, *Kind);
				return false;
			}
			TArray<FString> Matches;
			for (const FString& C : *Clips)
			{
				if (AssetNameOf(C).Equals(Variant, ESearchCase::IgnoreCase))
				{
					Matches.Add(C);
				}
			}
			if (Matches.Num() == 1)
			{
				OutObjectPath = Matches[0];
				OutHow = FString::Printf(TEXT("the beat's variant '%s' (a listed %s clip)"), *Variant, *Kind);
				return true;
			}
			OutWhyNot = Matches.Num() == 0
				? FString::Printf(TEXT("the beat's variant '%s' names none of the %d %s clips in %s and is not an object path ('/...')"), *Variant, Clips->Num(), *Kind, *ListName)
				: FString::Printf(TEXT("the beat's variant '%s' matches %d %s clips in %s - use the object path"), *Variant, Matches.Num(), *Kind, *ListName);
			return false;
		}
		if (!Clips || Clips->Num() == 0)
		{
			OutWhyNot = FString::Printf(TEXT("%s lists no %s clips and the beat has no variant naming one"), *ListName, *Kind);
			return false;
		}
		OutObjectPath = (*Clips)[0];
		OutHow = FString::Printf(TEXT("the default (the first of %d %s clips in %s)"), Clips->Num(), *Kind, *ListName);
		return true;
	}

	// ---- the asset ------------------------------------------------------------------------------------------------------------

	namespace
	{
		/** MakeSlotMontage's body; OutAnim = the loaded source asset. */
		bool MakeSlotMontageFrom(const FString& ObjectPath, const FPlayableOptions& Options, TStrongObjectPtr<UAnimMontage>& OutMontage,
			UAnimSequenceBase*& OutAnim, FString& OutError)
		{
			OutMontage.Reset();
			OutAnim = nullptr;
			const FSoftObjectPath Soft(ObjectPath);
			UAnimSequenceBase* Anim = Soft.IsValid() ? Cast<UAnimSequenceBase>(Soft.TryLoad()) : nullptr;
			if (!Anim)
			{
				OutError = FString::Printf(TEXT("no animation asset (sequence or montage) loads from '%s'"), *ObjectPath);
				return false;
			}
			OutAnim = Anim;
			const FName Slot = Options.Slot.IsNone() ? SlotName() : Options.Slot;
			if (!FMath::IsFinite(Options.LoopCount) || Options.LoopCount <= 0.0)
			{
				OutError = FString::Printf(TEXT("%s: a repeat count of %.6f cannot be played"), *Anim->GetPathName(), Options.LoopCount);
				return false;
			}
			UAnimMontage* Montage = Cast<UAnimMontage>(Anim);
			if (Montage)
			{
				// A montage asset plays as it is: it carries its own slot, blends and length - a request for another one is refused, never
				// silently ignored (doc 108: the upper-body clips and a looped perform must be sequences).
				if (Slot != SlotName() || Options.LoopCount != 1.0)
				{
					OutError = FString::Printf(TEXT("%s is a montage asset: it plays in its own slot at its own length, so it cannot be %s - use the animation sequence"),
						*Anim->GetPathName(), Options.LoopCount != 1.0 ? TEXT("repeated (loop)") : *FString::Printf(TEXT("played in slot %s"), *Slot.ToString()));
					return false;
				}
			}
			else
			{
				// The engine's own wrapper (the one PlaySlotAnimationAsDynamicMontage uses); the option defaults are its own blends. A repeat
				// uses the engine's fractional-loop wrapper (the last repeat cut), so the montage lasts LoopCount x the clip.
				const float BlendIn = static_cast<float>(FMath::Max(0.0, Options.BlendInSeconds));
				const float BlendOut = static_cast<float>(FMath::Max(0.0, Options.BlendOutSeconds));
				Montage = Options.LoopCount == 1.0
					? UAnimMontage::CreateSlotAnimationAsDynamicMontage(Anim, Slot, BlendIn, BlendOut)
					: UAnimMontage::CreateSlotAnimationAsDynamicMontage_WithFractionalLoops(Anim, Slot, BlendIn, BlendOut, static_cast<float>(Options.LoopCount));
				if (!Montage)
				{
					OutError = FString::Printf(TEXT("%s (%s) cannot be wrapped in a dynamic montage (LogAnimMontage says why)"), *Anim->GetPathName(), *Anim->GetClass()->GetName());
					return false;
				}
			}
			OutMontage.Reset(Montage);
			return true;
		}
	}

	bool MakeSlotMontage(const FString& ObjectPath, const FPlayableOptions& Options, TStrongObjectPtr<UAnimMontage>& OutMontage, FString& OutError)
	{
		UAnimSequenceBase* Anim = nullptr;
		return MakeSlotMontageFrom(ObjectPath, Options, OutMontage, Anim, OutError);
	}

	bool LoadPlayable(const FString& ObjectPath, TStrongObjectPtr<UAnimMontage>& OutMontage, FClipFacts& OutFacts, FString& OutError)
	{
		// The engine's own default blends in SlotName(): exactly the montage this function always made (FPlayableOptions' defaults).
		return LoadPlayable(ObjectPath, FPlayableOptions(), OutMontage, OutFacts, OutError);
	}

	bool LoadPlayable(const FString& ObjectPath, const FPlayableOptions& Options, TStrongObjectPtr<UAnimMontage>& OutMontage, FClipFacts& OutFacts,
		FString& OutError)
	{
		OutFacts = FClipFacts();
		UAnimSequenceBase* Anim = nullptr;
		if (!MakeSlotMontageFrom(ObjectPath, Options, OutMontage, Anim, OutError))
		{
			return false;
		}
		UAnimMontage* Montage = OutMontage.Get();
		const bool bDynamic = Montage != Anim;

		FClipFacts& F = OutFacts;
		F.bAdditive = Anim->IsValidAdditive();
		F.Slot = bDynamic ? (Options.Slot.IsNone() ? SlotName() : Options.Slot)
			: (Montage->SlotAnimTracks.Num() > 0 ? Montage->SlotAnimTracks[0].SlotName : NAME_None);
		F.LoopCount = Options.LoopCount;
		F.ObjectPath = Anim->GetPathName();
		F.AssetClass = Anim->GetClass()->GetName();
		F.SkeletonPath = GetPathNameSafe(Anim->GetSkeleton());
		F.bDynamicMontage = bDynamic;
		F.LengthSeconds = Montage->GetPlayLength();
		F.RateScale = Montage->RateScale;
		const double TBC = FMath::Abs(F.RateScale);
		if (F.LengthSeconds <= 0.0 || TBC < UE_KINDA_SMALL_NUMBER)
		{
			OutError = FString::Printf(TEXT("%s has play length %.4f s and rate scale %.3f - nothing to play"), *F.ObjectPath, F.LengthSeconds, F.RateScale);
			OutMontage.Reset();
			return false;
		}
		F.PlaySeconds = F.LengthSeconds / TBC;
		F.BlendInSeconds = Montage->BlendIn.GetBlendTime();
		F.BlendOutSeconds = Montage->BlendOut.GetBlendTime();
		F.bAutoBlendOut = Montage->bEnableAutoBlendOut;
		// FAnimMontageInstance's auto blend-out trigger: BlendOutTriggerTime if >= 0, else the blend-out time (the montage spike's rule).
		const double Lead = F.bAutoBlendOut ? (Montage->BlendOutTriggerTime >= 0.0f ? Montage->BlendOutTriggerTime : F.BlendOutSeconds) : 0.0;
		F.AutoBlendOutStartSeconds = FMath::Max(0.0, F.LengthSeconds - Lead) / TBC;
		F.bSourceRootMotionFlag = Anim->HasRootMotion();
		F.NumSourceNotifies = Anim->Notifies.Num();

		// The root track, read the way the montage spike's kinematic consumer reads it (ignores bEnableRootMotion), from the start to
		// every bake step: how far the root strays anywhere in the clip, not just start -> end.
		const int32 NumSamples = FMath::Max(1, FMath::CeilToInt32(F.LengthSeconds / GRootSampleSeconds));
		for (int32 K = 1; K <= NumSamples; ++K)
		{
			const float T = static_cast<float>(FMath::Min(F.LengthSeconds, K * GRootSampleSeconds));
			const FTransform Root = UMotionWarpingUtilities::ExtractRootMotionFromAnimation(Montage, 0.0f, T);
			const double Cm = Root.GetTranslation().Size();
			const double Yaw = Root.GetRotation().Rotator().Yaw;
			F.RootMaxTranslationCm = FMath::Max(F.RootMaxTranslationCm, Cm);
			F.RootMaxYawDeg = FMath::Max(F.RootMaxYawDeg, FMath::Abs(Yaw));
			if (K == NumSamples)
			{
				F.RootNetTranslationCm = Root.GetTranslation();
				F.RootNetYawDeg = Yaw;
			}
		}
		F.NumRootSamples = NumSamples;
		return true;
	}

	bool IsOverlayKind(const FString& Kind)
	{
		// Doc 108 s3.1 (stream C): a perform plays in place exactly like a look-around (root <= 2 cm, auto blend-out on).
		return Kind == TEXT("lookAround") || Kind == PerformKind();
	}

	bool CheckOverlayPlayable(const FClipFacts& F, FString& OutWhyNot)
	{
		if (F.RootMaxTranslationCm > GOverlayMaxRootTranslationCm)
		{
			OutWhyNot = FString::Printf(TEXT("clip %s moves its root up to %.2f cm (net %s cm); a look-around plays IN PLACE (nothing applies a clip's root motion while the character stands on its mark), so a clip that moves more than %.1f cm would be played wrong"),
				*F.ObjectPath, F.RootMaxTranslationCm, *F.RootNetTranslationCm.ToCompactString(), GOverlayMaxRootTranslationCm);
			return false;
		}
		if (!F.bAutoBlendOut)
		{
			OutWhyNot = FString::Printf(TEXT("clip %s has auto blend-out OFF: it would hold its last pose instead of handing back to the standing idle"), *F.ObjectPath);
			return false;
		}
		return true;
	}

	bool CheckSkeleton(const UAnimMontage& Montage, FString& OutWhyNot)
	{
		const UTheatreStageSettings& Settings = UTheatreStageSettings::Get();
		UClass* ProxyClass = Settings.SimulationProxyClass.Get() ? Settings.SimulationProxyClass.Get() : ATheatreCharacterProxy::StaticClass();
		const ATheatreCharacterProxy* Cdo = ProxyClass->GetDefaultObject<ATheatreCharacterProxy>();
		const USkeletalMeshComponent* SimMesh = Cdo ? Cdo->GetSimMesh() : nullptr;
		const USkeletalMesh* Mesh = SimMesh ? SimMesh->GetSkeletalMeshAsset() : nullptr;
		const USkeleton* SimSkeleton = Mesh ? Mesh->GetSkeleton() : nullptr;
		const USkeleton* ClipSkeleton = Montage.GetSkeleton();
		if (!SimSkeleton || !ClipSkeleton || SimSkeleton == ClipSkeleton)
		{
			return true;
		}
#if WITH_EDITORONLY_DATA
		if (SimSkeleton->IsCompatibleForEditor(ClipSkeleton))
		{
			return true;
		}
#endif
		OutWhyNot = FString::Printf(TEXT("the clip is authored on %s, which is not the simulation mesh's skeleton %s (%s) - it cannot play on the character"),
			*GetPathNameSafe(ClipSkeleton), *GetPathNameSafe(SimSkeleton), *GetPathNameSafe(Mesh));
		return false;
	}

	bool ResolveBeatClip(const TheatreRouteTiming::FBeatInput& Beat, TheatreRouteTiming::FBeatClip& OutClip, FString& OutWhyNot)
	{
		OutClip = TheatreRouteTiming::FBeatClip();
		OutWhyNot.Reset();
		FClipList List;
		FString ListError;
		if (!LoadClipList(List, ListError))
		{
			// A variant that is an object path does not need the list; anything else does, and a broken list is said, never guessed past.
			if (!Beat.Variant.StartsWith(TEXT("/")))
			{
				OutWhyNot = ListError;
				return false;
			}
			List = FClipList();
		}
		FString ObjectPath, How;
		if (!SelectClip(List, Beat.Kind, Beat.Variant, ObjectPath, How, OutWhyNot))
		{
			return false;
		}
		TStrongObjectPtr<UAnimMontage> Montage;
		FClipFacts Facts;
		FString LoadError;
		if (!LoadPlayable(ObjectPath, Montage, Facts, LoadError))
		{
			OutWhyNot = FString::Printf(TEXT("%s chose %s, but %s"), *How, *ObjectPath, *LoadError);
			return false;
		}
		if (!CheckSkeleton(*Montage, OutWhyNot))
		{
			return false;
		}
		if (IsOverlayKind(Beat.Kind) && !CheckOverlayPlayable(Facts, OutWhyNot))
		{
			return false;
		}
		OutClip.ObjectPath = Facts.ObjectPath;
		OutClip.Seconds = Facts.PlaySeconds;
		OutClip.Source = FString::Printf(TEXT("%s, chosen by %s: plays %.3f s (length %.3f s / rate %.3f%s)%s"),
			*Facts.ObjectPath, *How, Facts.PlaySeconds, Facts.LengthSeconds, Facts.RateScale, Facts.bDynamicMontage ? TEXT(", a sequence played as a dynamic montage") : TEXT(""),
			Beat.Provider.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("; provider pin '%s' is not interpreted (no provider registry yet)"), *Beat.Provider));
		return true;
	}

	// ---- console: the read-only clip probe (doc 84 step 2's "one short console probe for the lead") ------------------------------

	namespace
	{
		void ClipFactsCommand(const TArray<FString>& Args)
		{
			const FString What = Args.Num() > 0 ? Args[0] : FString(TEXT("lookAround"));
			TArray<FString> Paths;
			FString Kind = What;
			if (What.StartsWith(TEXT("/")))
			{
				Paths.Add(What);
				Kind = TEXT("lookAround");
			}
			else
			{
				FClipList List;
				FString Error;
				if (!LoadClipList(List, Error))
				{
					UE_LOG(LogTheatreBeatClips, Error, TEXT("Theatre.Route.ClipFacts: %s"), *Error);
					return;
				}
				const TArray<FString>* Clips = List.ClipsByKind.Find(What);
				if (!Clips)
				{
					UE_LOG(LogTheatreBeatClips, Error, TEXT("Theatre.Route.ClipFacts: %s lists no '%s' clips."), *List.Path, *What);
					return;
				}
				Paths = *Clips;
				UE_LOG(LogTheatreBeatClips, Log, TEXT("=== Route.ClipFacts %s: %d clip(s) in %s (md5 %s); the FIRST is the default ==="), *What, Paths.Num(), *List.Path, *List.ContentMd5);
			}
			for (int32 I = 0; I < Paths.Num(); ++I)
			{
				TStrongObjectPtr<UAnimMontage> Montage;
				FClipFacts Facts;
				FString Error;
				if (!LoadPlayable(Paths[I], Montage, Facts, Error))
				{
					UE_LOG(LogTheatreBeatClips, Warning, TEXT("  [%d]%s REFUSED %s: %s"), I, I == 0 ? TEXT(" default") : TEXT(""), *Paths[I], *Error);
					continue;
				}
				FString WhyNot;
				const bool bSkeleton = CheckSkeleton(*Montage, WhyNot);
				const bool bOverlay = !IsOverlayKind(Kind) || (bSkeleton && CheckOverlayPlayable(Facts, WhyNot));
				UE_LOG(LogTheatreBeatClips, Log, TEXT("  [%d]%s %s %s"), I, I == 0 ? TEXT(" default") : TEXT(""), bSkeleton && bOverlay ? TEXT("PLAYABLE") : TEXT("REFUSED"), *DescribeFacts(Facts));
				if (!(bSkeleton && bOverlay))
				{
					UE_LOG(LogTheatreBeatClips, Warning, TEXT("      why: %s"), *WhyNot);
				}
			}
		}

		static FAutoConsoleCommand GClipFactsCmd(
			TEXT("Theatre.Route.ClipFacts"),
			TEXT("Doc 84. READ-ONLY: the facts of every clip a beat kind may play (Content/Direction/beat_clips.json) - play time, blends, auto blend-out, ")
			TEXT("how far the root moves - and whether a look-around may play it. Usage: Theatre.Route.ClipFacts [<beat kind> | <object path>] (default lookAround)"),
			FConsoleCommandWithArgsDelegate::CreateStatic(&ClipFactsCommand));
	}
}

// =====================================================================================================================================
// TRAVERSAL CLIPS (doc 89a, slice X2) - see the header. Separate from the beat functions above; shares only LoadPlayable / AssetNameOf.
// =====================================================================================================================================

namespace TheatreBeatClips
{
	bool ParseTraversalClips(const FString& Json, const FString& PathForMessages, FTraversalClipList& Out, FString& OutError)
	{
		Out = FTraversalClipList();
		Out.Path = PathForMessages;
		auto Fail = [&OutError, &PathForMessages, &Out](const FString& Why)
		{
			OutError = FString::Printf(TEXT("traversal clip list %s: %s"), *PathForMessages, *Why);
			Out.ClipsByClass.Reset(); // never a partial list
			return false;
		};
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Json), Root) || !Root.IsValid())
		{
			return Fail(TEXT("not a JSON object"));
		}
		const TSharedPtr<FJsonValue> EventsValue = Root->TryGetField(TEXT("events"));
		if (!EventsValue.IsValid())
		{
			return true; // no traversal clips listed: an empty list
		}
		const TSharedPtr<FJsonObject> Events = EventsValue->Type == EJson::Object ? EventsValue->AsObject() : nullptr;
		if (!Events.IsValid())
		{
			return Fail(TEXT("'events' must be an object {<traversal class>: {clips: [...]}}"));
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>>& ClassPair : Events->Values)
		{
			TheatreRouteCrossing::ETraversalClass Class;
			if (!TheatreRouteCrossing::ParseTraversalClass(ClassPair.Key, Class))
			{
				return Fail(FString::Printf(TEXT("events.%s: unknown traversal class (vault, hurdle, mantle, climb)"), *ClassPair.Key));
			}
			const TSharedPtr<FJsonObject> Entry = ClassPair.Value.IsValid() && ClassPair.Value->Type == EJson::Object ? ClassPair.Value->AsObject() : nullptr;
			if (!Entry.IsValid())
			{
				return Fail(FString::Printf(TEXT("events.%s must be an object"), *ClassPair.Key));
			}
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : Entry->Values)
			{
				if (Field.Key != TEXT("clips"))
				{
					return Fail(FString::Printf(TEXT("events.%s has unknown key '%s' (clips only)"), *ClassPair.Key, *Field.Key));
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Clips = nullptr;
			if (!Entry->TryGetArrayField(TEXT("clips"), Clips) || !Clips || Clips->Num() == 0)
			{
				return Fail(FString::Printf(TEXT("events.%s.clips must be a non-empty list of {path, gait, minHeightCm, maxHeightCm, maxClearDepthCm?}"), *ClassPair.Key));
			}
			TArray<FTraversalClipEntry> Parsed;
			for (int32 I = 0; I < Clips->Num(); ++I)
			{
				const TSharedPtr<FJsonValue>& V = (*Clips)[I];
				const TSharedPtr<FJsonObject> C = V.IsValid() && V->Type == EJson::Object ? V->AsObject() : nullptr;
				const FString Where = FString::Printf(TEXT("events.%s.clips[%d]"), *ClassPair.Key, I);
				if (!C.IsValid())
				{
					return Fail(FString::Printf(TEXT("%s must be an object"), *Where));
				}
				for (const TPair<FString, TSharedPtr<FJsonValue>>& Field : C->Values)
				{
					if (Field.Key != TEXT("path") && Field.Key != TEXT("gait") && Field.Key != TEXT("minHeightCm") && Field.Key != TEXT("maxHeightCm")
						&& Field.Key != TEXT("maxClearDepthCm"))
					{
						return Fail(FString::Printf(TEXT("%s has unknown key '%s' (path, gait, minHeightCm, maxHeightCm, maxClearDepthCm)"), *Where, *Field.Key));
					}
				}
				FTraversalClipEntry E;
				if (!C->TryGetStringField(TEXT("path"), E.ObjectPath) || !E.ObjectPath.StartsWith(TEXT("/")) || E.ObjectPath != E.ObjectPath.TrimStartAndEnd())
				{
					return Fail(FString::Printf(TEXT("%s.path must be an object path string starting with '/'"), *Where));
				}
				if (!C->TryGetStringField(TEXT("gait"), E.Gait) || !(E.Gait == TEXT("walk") || E.Gait == TEXT("run") || E.Gait == TEXT("stand") || E.Gait == TEXT("any")))
				{
					return Fail(FString::Printf(TEXT("%s.gait must be walk, run, stand or any"), *Where));
				}
				if (!C->TryGetNumberField(TEXT("minHeightCm"), E.MinHeightCm) || !C->TryGetNumberField(TEXT("maxHeightCm"), E.MaxHeightCm)
					|| !FMath::IsFinite(E.MinHeightCm) || !FMath::IsFinite(E.MaxHeightCm) || E.MinHeightCm < 0.0 || E.MaxHeightCm <= E.MinHeightCm)
				{
					return Fail(FString::Printf(TEXT("%s needs minHeightCm >= 0 and maxHeightCm > minHeightCm (every clip states its own band)"), *Where));
				}
				if (C->HasField(TEXT("maxClearDepthCm"))
					&& (!C->TryGetNumberField(TEXT("maxClearDepthCm"), E.MaxClearDepthCm) || !FMath::IsFinite(E.MaxClearDepthCm) || E.MaxClearDepthCm <= 0.0))
				{
					return Fail(FString::Printf(TEXT("%s.maxClearDepthCm, when given, must be > 0"), *Where));
				}
				for (const FTraversalClipEntry& Seen : Parsed)
				{
					if (Seen.ObjectPath.Equals(E.ObjectPath, ESearchCase::IgnoreCase))
					{
						return Fail(FString::Printf(TEXT("events.%s.clips lists %s twice"), *ClassPair.Key, *E.ObjectPath));
					}
				}
				Parsed.Add(MoveTemp(E));
			}
			Out.ClipsByClass.Add(ClassPair.Key, MoveTemp(Parsed));
		}
		return true;
	}

	bool LoadTraversalClips(FTraversalClipList& Out, FString& OutError)
	{
		const FString Path = ClipListPath();
		FString Json;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path))
		{
			OutError = FString::Printf(TEXT("traversal clip list: cannot read %s"),
				Path.IsEmpty() ? TEXT("Content/Direction/beat_clips.json (the Theatre plugin was not found)") : *Path);
			return false;
		}
		return ParseTraversalClips(Json, Path, Out, OutError);
	}

	bool SelectTraversalClip(const FTraversalClipList& List, TheatreRouteCrossing::ETraversalClass Class, const FString& Gait, double HeightCm,
		const FString& Variant, FTraversalClipEntry& OutEntry, FString& OutHow, FString& OutWhyNot, TArray<FString>& OutWarnings)
	{
		OutEntry = FTraversalClipEntry();
		OutHow.Reset();
		OutWhyNot.Reset();
		const FString ClassName = TheatreRouteCrossing::TraversalClassName(Class);
		const TArray<FTraversalClipEntry>* Clips = List.ClipsByClass.Find(ClassName);
		const FString ListName = FPaths::GetCleanFilename(List.Path.IsEmpty() ? FString(TEXT("beat_clips.json")) : List.Path);
		auto InBand = [HeightCm](const FTraversalClipEntry& E) { return HeightCm >= E.MinHeightCm && HeightCm <= E.MaxHeightCm; };
		/** How far the height is outside a clip's band (0 inside it). */
		auto BandGap = [HeightCm](const FTraversalClipEntry& E) { return FMath::Max3(0.0, E.MinHeightCm - HeightCm, HeightCm - E.MaxHeightCm); };
		auto OffBandWarning = [&OutWarnings, HeightCm](const FTraversalClipEntry& E, const TCHAR* Why)
		{
			OutWarnings.Add(FString::Printf(TEXT("%s: %s is listed for %.0f-%.0f cm and the obstacle is %.0f cm - it plays, but expect clipping or stretching"),
				Why, *E.ObjectPath, E.MinHeightCm, E.MaxHeightCm, HeightCm));
		};

		if (!Variant.IsEmpty())
		{
			// A listed clip (by asset name or path) is compared with its guideline band; an unlisted object path plays as is, with a warning.
			TArray<const FTraversalClipEntry*> Matches;
			if (Clips)
			{
				for (const FTraversalClipEntry& E : *Clips)
				{
					const bool bMatch = Variant.StartsWith(TEXT("/")) ? E.ObjectPath.Equals(Variant, ESearchCase::IgnoreCase)
						: AssetNameOf(E.ObjectPath).Equals(Variant, ESearchCase::IgnoreCase);
					if (bMatch)
					{
						Matches.Add(&E);
					}
				}
			}
			if (Matches.Num() == 1)
			{
				OutEntry = *Matches[0];
				OutHow = FString::Printf(TEXT("the event's variant '%s'"), *Variant);
				if (!InBand(OutEntry))
				{
					OffBandWarning(OutEntry, TEXT("the event's variant"));
				}
				return true;
			}
			if (Matches.Num() == 0 && Variant.StartsWith(TEXT("/")))
			{
				OutEntry.ObjectPath = Variant;
				OutEntry.Gait = TEXT("any");
				OutEntry.MinHeightCm = 0.0;
				OutEntry.MaxHeightCm = UE_DOUBLE_BIG_NUMBER; // no guideline: nothing to compare (said below)
				OutHow = FString::Printf(TEXT("the event's variant (an object path not in %s)"), *ListName);
				OutWarnings.Add(FString::Printf(TEXT("the event's variant %s is not listed in %s, so there is no guideline height for it"), *Variant, *ListName));
				return true;
			}
			OutWhyNot = Matches.Num() == 0
				? FString::Printf(TEXT("the event's variant '%s' names none of the %s clips in %s and is not an object path ('/...')"), *Variant, *ClassName, *ListName)
				: FString::Printf(TEXT("the event's variant '%s' matches %d %s clips in %s - use the object path"), *Variant, Matches.Num(), *ClassName, *ListName);
			return false;
		}
		if (!Clips || Clips->Num() == 0)
		{
			OutWhyNot = FString::Printf(TEXT("%s lists no %s clips (its 'events' section) - no clip listed"), *ListName, *ClassName);
			return false;
		}
		const FString Wanted[2] = { Gait, FString(TEXT("any")) };
		// In band first: the leg's gait, then "any".
		for (const FString& Want : Wanted)
		{
			for (const FTraversalClipEntry& E : *Clips)
			{
				if (E.Gait == Want && InBand(E))
				{
					OutEntry = E;
					OutHow = FString::Printf(TEXT("the first %s clip in %s for gait %s at %.1f cm"), *ClassName, *ListName, *Want, HeightCm);
					return true;
				}
			}
		}
		// No band holds the height (bands are guidelines): the leg's-gait clip whose band is nearest, then "any"'s; first listed on a tie.
		for (const FString& Want : Wanted)
		{
			const FTraversalClipEntry* Best = nullptr;
			for (const FTraversalClipEntry& E : *Clips)
			{
				if (E.Gait == Want && (!Best || BandGap(E) < BandGap(*Best)))
				{
					Best = &E;
				}
			}
			if (Best)
			{
				OutEntry = *Best;
				OutHow = FString::Printf(TEXT("the %s clip in %s for gait %s whose guideline band is nearest %.1f cm"), *ClassName, *ListName, *Want, HeightCm);
				OffBandWarning(OutEntry, TEXT("no listed clip is made for this height"));
				return true;
			}
		}
		OutWhyNot = FString::Printf(TEXT("%s lists no %s clip for gait '%s' or 'any' - no clip listed"), *ListName, *ClassName, *Gait);
		return false;
	}

	FName TraversalAttachBone()
	{
		static const FName Name(TEXT("attach"));
		return Name;
	}

	namespace
	{
		/**
		 * Positions of Bones at montage time T in the clip's POS-0 ROOT FRAME, on the clip's OWN skeleton - no mesh, no AnimInstance.
		 * The vault spike's "authored" recipe (TheatreMontageSpike.cpp LogVaultAttachAndAuthored part E): EvalOnSkeleton with root motion
		 * EXTRACTED ({root, bones} + EnsureParentsExistAndSort, curves DisallowAll, UMotionWarpingUtilities::ExtractComponentSpacePose),
		 * then each bone carried by the clip's root motion from pos 0 (TheatreRouteMontage::ExtractRootMotion = the spike's OfflineRm).
		 * Re-implemented because the spike file is the montage-lift slice's harness.
		 *
		 * WHY NOT the root-NOT-extracted pose alone (the bug this replaced, 2026-10-13): on GASP's traversal clips that pose's root bone
		 * sits at the component origin at EVERY time (the spike logs root CS (0,0,0) at pos 0 and at each window end), so differencing
		 * the root bone between two times measured 0 cm of travel - every take-off / landing distance came out 0, and the ledge height
		 * was 'attach' over the CURRENT root (0.1 cm on the mantle). The travel lives in the root-motion track, which is composed here.
		 * OutRoot = the root's position in the same frame (= the root motion's translation). False when a bone is missing.
		 */
		bool EvalTraversalBones(const TheatreRouteMontage::FMontageFacts& M, float T, const TArray<FName>& Bones, FVector& OutRoot, TArray<FVector>& OutBones)
		{
			OutRoot = FVector::ZeroVector;
			OutBones.Init(FVector::ZeroVector, Bones.Num());
			const UAnimMontage* Anim = M.Montage.Get();
			USkeleton* Skeleton = Anim ? Anim->GetSkeleton() : nullptr;
			if (!Skeleton)
			{
				return false;
			}
			const FReferenceSkeleton& Ref = Skeleton->GetReferenceSkeleton();
			TArray<FBoneIndexType> Req = { 0 };
			for (const FName& B : Bones)
			{
				const int32 I = Ref.FindBoneIndex(B);
				if (I == INDEX_NONE)
				{
					return false;
				}
				Req.AddUnique(static_cast<FBoneIndexType>(I));
			}
			Ref.EnsureParentsExistAndSort(Req);
			const FTransform RootMotion = TheatreRouteMontage::ExtractRootMotion(M, 0.0f, T);
			OutRoot = RootMotion.GetTranslation();
			FMemMark Mark(FMemStack::Get());
			FBoneContainer Container(Req, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Skeleton);
			FCSPose<FCompactPose> Pose;
			UMotionWarpingUtilities::ExtractComponentSpacePose(Anim, Container, T, /*bExtractRootMotion=*/true, Pose);
			for (int32 K = 0; K < Bones.Num(); ++K)
			{
				const int32 MeshIdx = Container.GetPoseBoneIndexForBoneName(Bones[K]);
				if (MeshIdx == INDEX_NONE)
				{
					return false;
				}
				const FCompactPoseBoneIndex C = Container.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIdx));
				if (C == INDEX_NONE)
				{
					return false;
				}
				OutBones[K] = RootMotion.TransformPosition(Pose.GetComponentSpaceTransform(C).GetLocation());
			}
			return true;
		}
	}

	bool EvalBonesInStartFrame(const TheatreRouteMontage::FMontageFacts& M, float T, const TArray<FName>& Bones, FVector& OutRoot, TArray<FVector>& OutBones)
	{
		// The traversal planner's recipe, shared with the sit (TheatreRouteSit) so both read clip poses the same way.
		return EvalTraversalBones(M, T, Bones, OutRoot, OutBones);
	}

	bool ReadTraversalFacts(const FString& ObjectPath, TheatreRouteCrossing::ETraversalClass Class, FTraversalFacts& OutFacts, FString& OutError,
		bool bMovementInput)
	{
		namespace TRM = TheatreRouteMontage;
		OutFacts = FTraversalFacts();
		TStrongObjectPtr<UAnimMontage> Montage;
		if (!LoadPlayable(ObjectPath, Montage, OutFacts.Clip, OutError))
		{
			return false;
		}
		const FString ClipPath = OutFacts.Clip.ObjectPath;

		// ONE SOURCE OF TRUTH (2026-10-13): the warp windows, the walk-in, the hand-off and the stop are the montage player's own reads
		// (TheatreRouteMontage, lifted from the spikes that PASSED) - nothing here re-derives them. The only rule added here is the
		// vault / hurdle touchdown below.
		TRM::FMontageFacts M;
		TRM::ReadMontageFacts(Montage.Get(), M);
		const FName FrontLedge = TRM::FrontLedgeName();
		for (const TRM::FWarpWindow& W : M.Windows)
		{
			if (W.Target != FrontLedge && W.Target != TRM::BackLedgeName() && W.Target != TRM::BackFloorName())
			{
				continue;
			}
			FTraversalWarpWindow Window;
			Window.Target = W.Target;
			Window.StartSeconds = W.Start;
			Window.EndSeconds = W.End;
			OutFacts.Windows.Add(Window);
			if (W.Target == FrontLedge)
			{
				OutFacts.FrontLedgeEndSeconds = FMath::Max(OutFacts.FrontLedgeEndSeconds, static_cast<double>(W.End));
			}
		}
		if (OutFacts.FrontLedgeEndSeconds < 0.0)
		{
			OutError = FString::Printf(TEXT("%s has no FrontLedge motion-warping window - it cannot be placed on an obstacle's front ledge"), *ClipPath);
			return false;
		}

		TRM::FRootTrackFacts Root;
		TRM::ComputeRootTrackFacts(M, GRootSampleSeconds, TOptional<double>(), Root);
		OutFacts.ApproachDirLocal = Root.ApproachDirLocal;
		OutFacts.HandOffCm = Root.DispToWarpEndCm;
		const double PlayRate = FMath::Max(static_cast<double>(UE_KINDA_SMALL_NUMBER), FMath::Abs(OutFacts.Clip.RateScale));
		OutFacts.EntrySpeedCmS = Root.WalkSpeedCmS * PlayRate; // montage-time cm/s -> play-time cm/s (see the header)

		// The held intent is a mantle / climb rule only (a vault / hurdle always has a next mark; its hand-back is the touchdown rule below).
		OutFacts.bMovementInput = bMovementInput && TheatreRouteCrossing::EndsOnTop(Class);
		const TRM::FTraversalStop Model = TRM::ModelTraversalStop(M, Root.ApproachDirLocal, Root.DispToWarpEndCm, OutFacts.bMovementInput);
		if (!Model.Refusal.IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s: %s"), *ClipPath, *Model.Refusal);
			return false;
		}
		OutFacts.ModelStopSeconds = Model.StopPos;
		OutFacts.bModelStopByStopper = Model.bByStopper;
		double Stop = Model.StopPos;
		FString Rule = Model.bByStopper ? TEXT("GASP's stopper (MontageBlendOut) window start, before the auto blend-out")
			: (M.AutoBlendOutLead > 0.0f ? TEXT("the montage's own auto blend-out start") : TEXT("the end of the clip"));
		if (!Model.Stoppers.IsEmpty())
		{
			Rule += FString::Printf(TEXT("; stopper windows: %s"), *Model.Stoppers);
		}
		// Mantle / climb: a non-firing window that opens while the root is still off its final height would be SUPPRESSED by the descent
		// guard (airborne) and the clip then self-stopped once grounded - earlier than this model. Not modelled: said loudly.
		if (TheatreRouteCrossing::EndsOnTop(Class) && Model.AnyStopperPos >= 0.0f && Model.AnyStopperPos < Stop)
		{
			const double ZAtWindow = TRM::ExtractRootMotion(M, 0.0f, Model.AnyStopperPos).GetTranslation().Z;
			const double ZAtStop = TRM::ExtractRootMotion(M, 0.0f, static_cast<float>(Stop)).GetTranslation().Z;
			if (FMath::Abs(ZAtStop - ZAtWindow) > TRM::GDescentGroundCm)
			{
				Rule += FString::Printf(TEXT("; WARNING: the root is %.1f cm off its final height when the first stopper window opens (%.4f s) - if the bake reads it airborne it self-stops the clip once grounded, before this stop"),
					ZAtStop - ZAtWindow, Model.AnyStopperPos);
			}
		}

		// Held input (mantle / climb going on from the top): the "With Movement Input" window now stops the clip at its START - but the
		// descent guard holds any stopper while the root is off the ground, so a window that opens before the root has settled on the top
		// would stop later than this model. Not modelled: said loudly (the same check as above, against the clip's settled height).
		if (OutFacts.bMovementInput && Model.bByStopper)
		{
			const double ZAtStop = TRM::ExtractRootMotion(M, 0.0f, static_cast<float>(Stop)).GetTranslation().Z;
			const double ZSettled = TRM::ExtractRootMotion(M, 0.0f, M.Length - M.AutoBlendOutLead).GetTranslation().Z;
			if (FMath::Abs(ZSettled - ZAtStop) > TRM::GDescentGroundCm)
			{
				Rule += FString::Printf(TEXT("; WARNING: with the held movement input the clip stops at %.4f s, %.1f cm off its settled height - if the bake reads it airborne it stops once grounded, after this stop"),
					Stop, ZSettled - ZAtStop);
			}
		}

		// Vault / hurdle: the clip plays on past its stop while airborne (the vault spike's descent rule, doc 77 P4): it hands back at the
		// touchdown - the first time after the FrontLedge window the root is back at its starting height - when its stop OR any stopper
		// window (whatever its condition: the descent guard suppresses every one while airborne, then the consumer self-stops the clip
		// once grounded - TheatreRouteMontage::EvaluateHandBack) comes before the touchdown; else at its stop.
		// Mantle / climb keep the montage player's stop (the climb-top early-stop model).
		if (!TheatreRouteCrossing::EndsOnTop(Class))
		{
			const double StartZ = TRM::ExtractRootMotion(M, 0.0f, 0.0f).GetTranslation().Z;
			const int32 First = FMath::CeilToInt32(OutFacts.FrontLedgeEndSeconds / GRootSampleSeconds);
			const int32 Last = FMath::FloorToInt32(static_cast<double>(M.Length) / GRootSampleSeconds);
			for (int32 K = First; K <= Last; ++K)
			{
				const double T = K * GRootSampleSeconds;
				const double Z = TRM::ExtractRootMotion(M, 0.0f, static_cast<float>(T)).GetTranslation().Z;
				if (Z - StartZ <= GTouchdownToleranceCm)
				{
					OutFacts.TouchdownSeconds = T;
					break;
				}
			}
			if (OutFacts.TouchdownSeconds < 0.0)
			{
				OutError = FString::Printf(TEXT("%s never brings its root back within %.1f cm of its starting height after the FrontLedge window - it does not land"),
					*ClipPath, GTouchdownToleranceCm);
				return false;
			}
			// Identical to max(stop, touchdown) for a clip whose stoppers all fire (every vault / hurdle listed on 2026-10-14).
			const double FirstWindow = Model.AnyStopperPos >= 0.0f ? FMath::Min(static_cast<double>(Model.AnyStopperPos), Stop) : Stop;
			if (FirstWindow < OutFacts.TouchdownSeconds)
			{
				Rule = OutFacts.TouchdownSeconds > Stop ? FString::Printf(TEXT("the touchdown (later than %s)"), *Rule)
					: FString::Printf(TEXT("the touchdown (a stopper window opens airborne at %.4f s: suppressed, then the clip is self-stopped once grounded; %s)"), FirstWindow, *Rule);
				Stop = OutFacts.TouchdownSeconds;
			}
		}
		OutFacts.StopSeconds = Stop;
		OutFacts.StopRule = Rule;

		// Exit speed (doc 89a X4, see the header): the median per-step horizontal root speed over the window before the hand-back.
		{
			TArray<double> Speeds;
			const double From = FMath::Max(0.0, Stop - GExitSpeedWindowSeconds);
			FVector Previous = TRM::ExtractRootMotion(M, 0.0f, static_cast<float>(From)).GetTranslation();
			double PreviousT = From;
			for (double T = From + GRootSampleSeconds; T <= Stop + 1e-9; T += GRootSampleSeconds)
			{
				const double At = FMath::Min(T, Stop);
				const FVector P = TRM::ExtractRootMotion(M, 0.0f, static_cast<float>(At)).GetTranslation();
				if (At - PreviousT > 1e-9)
				{
					Speeds.Add(FVector::Dist2D(P, Previous) / (At - PreviousT));
				}
				Previous = P;
				PreviousT = At;
			}
			Speeds.Sort();
			OutFacts.ExitSpeedCmS = Speeds.Num() > 0 ? Speeds[Speeds.Num() / 2] * PlayRate : 0.0;
		}
		// 2026-11-11 (vault-then-drop): the root's velocity AT the hand-back - one root sample's travel ending on StopSeconds (the step the
		// bake's kinematic consumer applies last before it hands the root to the fall), horizontal and vertical. Nothing else reads it.
		{
			const double To = Stop;
			const double From = FMath::Max(0.0, Stop - GRootSampleSeconds);
			if (To - From > 1e-9)
			{
				const FVector P0 = TRM::ExtractRootMotion(M, 0.0f, static_cast<float>(From)).GetTranslation();
				const FVector P1 = TRM::ExtractRootMotion(M, 0.0f, static_cast<float>(To)).GetTranslation();
				OutFacts.HandBackVelocityCs = (P1 - P0) / (To - From) * PlayRate;
			}
		}

		// The bone points in the pos-0 root frame, on the clip's own skeleton (no mesh, so no mesh-yaw convention).
		const TArray<FName> Attach = { TraversalAttachBone() };
		TArray<FVector> Points;
		FVector LedgeTimeRoot;
		if (!EvalTraversalBones(M, 0.0f, Attach, OutFacts.RootAtStartCs, Points)
			|| !EvalTraversalBones(M, static_cast<float>(OutFacts.FrontLedgeEndSeconds), Attach, LedgeTimeRoot, Points))
		{
			OutError = FString::Printf(TEXT("%s's skeleton %s has no '%s' bone - the clip's ledge contact cannot be measured"),
				*ClipPath, *OutFacts.Clip.SkeletonPath, *TraversalAttachBone().ToString());
			return false;
		}
		OutFacts.AttachAtFrontLedgeEndCs = Points[0];
		EvalTraversalBones(M, static_cast<float>(OutFacts.StopSeconds), Attach, OutFacts.RootAtStopCs, Points);

		// 2026-10-14 (the sc_02 sh002 hurdle handed back 37.7 cm PAST the landing measured from the front ledge, at the predicted time):
		// the bake also warps a BackLedge / BackFloor window (BuildWarpTargets: BackLedge = the front ledge + the obstacle's depth,
		// BackFloor = that + ReadBackFloorRule's distance), so the root leaves the LAST such window on the REAL back ledge / floor and
		// only the clip's travel after it is unwarped. The landing is measured from there (MakeTraversalGeometry). Clips with no such
		// window (the walk vault: two FrontLedge windows only) read nothing here and keep the front-ledge measure, unchanged.
		{
			const TRM::FWarpWindow* Back = nullptr;
			for (const TRM::FWarpWindow& W : M.Windows)
			{
				// Only a window that warps TRANSLATION pins the root (a rotation-only window moves nothing along the crossing).
				const bool bBackTarget = (W.Target == TRM::BackLedgeName() || W.Target == TRM::BackFloorName()) && W.bWarpTranslation;
				// The last to end; on a tie the BackFloor (it is the later pin along the motion).
				if (bBackTarget && W.End <= Stop + 1e-6
					&& (!Back || W.End > Back->End || (W.End == Back->End && W.Target == TRM::BackFloorName())))
				{
					Back = &W;
				}
			}
			if (Back && Back->End < OutFacts.FrontLedgeEndSeconds)
			{
				Back = nullptr; // a FrontLedge window pins the root after it: the front-ledge measure is the last pin, as before
			}
			if (Back)
			{
				OutFacts.BackWindowTarget = Back->Target;
				OutFacts.BackWindowEndSeconds = Back->End;
				TRM::FBackFloorInfo BackFloor;
				TRM::ReadBackFloorRule(M, Root.ApproachDirLocal, BackFloor);
				OutFacts.BackFloorBeyondCm = Back->Target == TRM::BackFloorName() ? BackFloor.BeyondCm : 0.0;
				if (Back->Provider == 2)
				{
					// EWarpPointAnimProvider::Bone - the engine's root target = (root relative to that bone at the window end) x target.
					const TArray<FName> WarpBone = { Back->Bone };
					FVector RootAtEnd;
					TArray<FVector> BonePoints;
					if (EvalTraversalBones(M, Back->End, WarpBone, RootAtEnd, BonePoints))
					{
						OutFacts.WarpPointAtBackEndCs = BonePoints[0];
						OutFacts.bBackWindowModelled = true;
					}
					else
					{
						OutFacts.BackWindowNote = FString::Printf(TEXT("its %s window warps bone '%s', which the clip's skeleton lacks"),
							*Back->Target.ToString(), *Back->Bone.ToString());
					}
				}
				else if (Back->Provider == 0)
				{
					// EWarpPointAnimProvider::None - the root itself is warped onto the target.
					OutFacts.WarpPointAtBackEndCs = TRM::ExtractRootMotion(M, 0.0f, Back->End).GetTranslation();
					OutFacts.bBackWindowModelled = true;
				}
				else
				{
					OutFacts.BackWindowNote = FString::Printf(TEXT("its %s window uses a static warp point, which the planner does not model"),
						*Back->Target.ToString());
				}
			}
		}
		return true;
	}

	TheatreRouteCrossing::FTraversalClipGeometry MakeTraversalGeometry(const FTraversalFacts& Facts, const FTraversalClipEntry& Entry)
	{
		TheatreRouteCrossing::FTraversalClipGeometry G;
		G.ClipPath = Entry.ObjectPath;
		G.MinHeightCm = Entry.MinHeightCm;
		G.MaxHeightCm = Entry.MaxHeightCm;
		G.MaxClearDepthCm = Entry.MaxClearDepthCm;
		// Every distance is measured along the clip's walk-in (the montage player's ApproachDirLocal - the axis the spikes measure "fwd"
		// on); facts that carry none fall back to the root's own horizontal travel (root start -> root stop).
		const FVector Walk(Facts.ApproachDirLocal.X, Facts.ApproachDirLocal.Y, 0.0);
		const FVector Travel(Facts.RootAtStopCs.X - Facts.RootAtStartCs.X, Facts.RootAtStopCs.Y - Facts.RootAtStartCs.Y, 0.0);
		const FVector Dir = Walk.IsNearlyZero() ? Travel.GetSafeNormal() : Walk.GetSafeNormal();
		const FVector StartToLedge = Facts.AttachAtFrontLedgeEndCs - Facts.RootAtStartCs;
		const FVector LedgeToStop = Facts.RootAtStopCs - Facts.AttachAtFrontLedgeEndCs;
		G.TakeOffToLedgeCm = FVector::DotProduct(FVector(StartToLedge.X, StartToLedge.Y, 0.0), Dir);
		G.LandingFromLedgeCm = FVector::DotProduct(FVector(LedgeToStop.X, LedgeToStop.Y, 0.0), Dir);
		// The last BackLedge / BackFloor window the bake warps (ReadTraversalFacts): the landing is measured from its warp point instead
		// (TheatreRouteCrossing::LandingAlongCm adds the obstacle's real depth and the BackFloor distance). Unmodelled = the front ledge.
		if (Facts.bBackWindowModelled && (Facts.BackWindowTarget == TheatreRouteMontage::BackLedgeName() || Facts.BackWindowTarget == TheatreRouteMontage::BackFloorName()))
		{
			using EAnchor = TheatreRouteCrossing::FTraversalClipGeometry::ELandingAnchor;
			const FVector AnchorToStop = Facts.RootAtStopCs - Facts.WarpPointAtBackEndCs;
			G.LandingAnchor = Facts.BackWindowTarget == TheatreRouteMontage::BackFloorName() ? EAnchor::BackFloor : EAnchor::BackLedge;
			G.LandingFromAnchorCm = FVector::DotProduct(FVector(AnchorToStop.X, AnchorToStop.Y, 0.0), Dir);
			G.BackFloorBeyondCm = G.LandingAnchor == EAnchor::BackFloor ? Facts.BackFloorBeyondCm : 0.0;
		}
		G.AuthoredLedgeHeightCm = StartToLedge.Z;
		// Play time (montage time / rate): the hand on the ledge (= a vault mark's time after the take-off) and the hand-back.
		const double Rate = FMath::Max(static_cast<double>(UE_KINDA_SMALL_NUMBER), FMath::Abs(Facts.Clip.RateScale));
		G.SecondsToLedge = FMath::Max(0.0, Facts.FrontLedgeEndSeconds) / Rate;
		G.SecondsToHandBack = FMath::Max(0.0, Facts.StopSeconds) / Rate;
		// 2026-11-11 (vault-then-drop): the root's velocity at the hand-back, along the walk-in and up (already play-time).
		G.HandBackHorizontalSpeedCmS = FVector::DotProduct(FVector(Facts.HandBackVelocityCs.X, Facts.HandBackVelocityCs.Y, 0.0), Dir);
		G.HandBackVerticalSpeedCmS = Facts.HandBackVelocityCs.Z;
		return G;
	}
}
