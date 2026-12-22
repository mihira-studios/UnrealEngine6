// Copyright Mihira Visual Labs Pvt Ltd.

#include "Usd/TheatreSceneData.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/Paths.h"

namespace TheatreSceneData
{
	namespace
	{
		/** A string field; null or missing = empty. */
		FString StringField(const FJsonObject& Obj, const TCHAR* Name)
		{
			FString Out;
			const TSharedPtr<FJsonValue> Value = Obj.TryGetField(Name);
			if (Value.IsValid() && Value->Type == EJson::String)
			{
				Out = Value->AsString();
			}
			return Out;
		}

		/** An integral number field; null, missing or not a number = unset. */
		TOptional<int32> IntField(const FJsonObject& Obj, const TCHAR* Name)
		{
			const TSharedPtr<FJsonValue> Value = Obj.TryGetField(Name);
			if (!Value.IsValid() || Value->Type != EJson::Number)
			{
				return TOptional<int32>();
			}
			return FMath::RoundToInt32(Value->AsNumber());
		}

		bool BoolField(const FJsonObject& Obj, const TCHAR* Name)
		{
			const TSharedPtr<FJsonValue> Value = Obj.TryGetField(Name);
			return Value.IsValid() && Value->Type == EJson::Boolean && Value->AsBool();
		}

		const TArray<TSharedPtr<FJsonValue>>* ArrayField(const FJsonObject& Obj, const TCHAR* Name)
		{
			const TSharedPtr<FJsonValue> Value = Obj.TryGetField(Name);
			return Value.IsValid() && Value->Type == EJson::Array ? &Value->AsArray() : nullptr;
		}

		TArray<FString> StringArrayField(const FJsonObject& Obj, const TCHAR* Name)
		{
			TArray<FString> Out;
			if (const TArray<TSharedPtr<FJsonValue>>* Items = ArrayField(Obj, Name))
			{
				for (const TSharedPtr<FJsonValue>& Item : *Items)
				{
					if (Item.IsValid() && Item->Type == EJson::String)
					{
						Out.Add(Item->AsString());
					}
				}
			}
			return Out;
		}

		const FJsonObject* ObjectOf(const TSharedPtr<FJsonValue>& Value)
		{
			return Value.IsValid() && Value->Type == EJson::Object && Value->AsObject().IsValid() ? Value->AsObject().Get() : nullptr;
		}

		FGuid GuidOf(const FString& Text)
		{
			FGuid Out;
			return !Text.IsEmpty() && FGuid::Parse(Text, Out) ? Out : FGuid();
		}

		FProblem ParseProblem(const FJsonObject& Obj)
		{
			FProblem Out;
			Out.Code = StringField(Obj, TEXT("code"));
			Out.Message = StringField(Obj, TEXT("message"));
			Out.Shot = StringField(Obj, TEXT("shot"));
			Out.Take = StringField(Obj, TEXT("take"));
			Out.File = StringField(Obj, TEXT("file"));
			return Out;
		}

		/** A registry entry ("takes"). False = skipped (OutProblem says why). */
		bool ParseRegisteredTake(const FJsonObject& Obj, const FString& SequenceDir, FTheatreSceneDataTake& Out, FString& OutWhy)
		{
			const FString TypeToken = StringField(Obj, TEXT("type"));
			if (!ParseTakeType(TypeToken, Out.Type))
			{
				OutWhy = FString::Printf(TEXT("unknown take type '%s'"), *TypeToken);
				return false;
			}
			Out.Prim = StringField(Obj, TEXT("prim"));
			if (Out.Prim.IsEmpty())
			{
				OutWhy = TEXT("no prim");
				return false;
			}
			Out.Id = GuidOf(StringField(Obj, TEXT("id")));
			Out.Name = TakeNameFromStored(StringField(Obj, TEXT("name")));	 // the stored "None" of an unnamed take reads as empty
			Out.File = ResolveSequencePath(SequenceDir, StringField(Obj, TEXT("file")));
			Out.bFileExists = BoolField(Obj, TEXT("file_exists"));
			Out.bActive = BoolField(Obj, TEXT("active"));
			Out.bRegistered = true;
			if (const TArray<TSharedPtr<FJsonValue>>* Sections = ArrayField(Obj, TEXT("sections")))
			{
				for (const TSharedPtr<FJsonValue>& Item : *Sections)
				{
					const FJsonObject* SectionObj = ObjectOf(Item);
					const TOptional<int32> Start = SectionObj ? IntField(*SectionObj, TEXT("start_frame")) : TOptional<int32>();
					const TOptional<int32> End = SectionObj ? IntField(*SectionObj, TEXT("end_frame")) : TOptional<int32>();
					if (!Start.IsSet() || !End.IsSet())
					{
						continue;	 // the writer refuses these; a hand-edited sidecar may not
					}
					FTheatreSceneDataSection& Section = Out.Sections.AddDefaulted_GetRef();
					Section.Id = GuidOf(StringField(*SectionObj, TEXT("id")));
					Section.Name = StringField(*SectionObj, TEXT("name"));
					Section.StartFrame = Start.GetValue();
					Section.EndFrame = End.GetValue();
				}
			}
			for (const FString& Authored : StringArrayField(Obj, TEXT("authored_files")))
			{
				Out.AuthoredFiles.Add(ResolveSequencePath(SequenceDir, Authored));
			}
			Out.WaypointPayload = StringField(Obj, TEXT("waypoint_payload"));
			Out.WaypointPayloadVersion = IntField(Obj, TEXT("waypoint_payload_version")).Get(0);
			return true;
		}

		/** A discovery entry ("unregistered_active" / "found_on_disk"). False = no usable type. */
		bool ParseFoundFile(const FJsonObject& Obj, const FString& SequenceDir, FTheatreFoundTakeFile& Out)
		{
			if (!ParseTakeType(StringField(Obj, TEXT("type")), Out.Type))
			{
				return false;
			}
			Out.RelativeFile = StringField(Obj, TEXT("file"));
			Out.File = ResolveSequencePath(SequenceDir, Out.RelativeFile);
			Out.PrimName = StringField(Obj, TEXT("prim_name"));
			Out.Prim = StringField(Obj, TEXT("prim"));
			Out.Prefix = StringField(Obj, TEXT("prefix"));
			Out.Version = StringField(Obj, TEXT("version"));
			return !Out.File.IsEmpty();
		}

		/** A "dcc_anim_takes" entry. False = no file. */
		bool ParseDccAnimFile(const FJsonObject& Obj, const FString& SequenceDir, FTheatreSceneDataAnimFile& Out)
		{
			Out.RelativeFile = StringField(Obj, TEXT("file"));
			Out.File = ResolveSequencePath(SequenceDir, Out.RelativeFile);
			Out.PrimName = StringField(Obj, TEXT("prim_name"));
			Out.Prim = StringField(Obj, TEXT("prim"));
			Out.Version = StringField(Obj, TEXT("version"));
			Out.Name = StringField(Obj, TEXT("name"));
			if (Out.Name.IsEmpty())
			{
				Out.Name = FPaths::GetBaseFilename(Out.File);
			}
			Out.bActive = BoolField(Obj, TEXT("active"));
			Out.Frames = IntField(Obj, TEXT("frames"));
			return !Out.File.IsEmpty();
		}

		FString JoinSections(const TArray<FTheatreSceneDataSection>& Sections)
		{
			TArray<FString> Parts;
			for (const FTheatreSceneDataSection& Section : Sections)
			{
				Parts.Add(FString::Printf(TEXT("%s %d-%d"), Section.Name.IsEmpty() ? TEXT("(unnamed)") : *Section.Name,
					Section.StartFrame, Section.EndFrame));
			}
			return Parts.Num() > 0 ? FString::Join(Parts, TEXT(", ")) : FString(TEXT("no sections"));
		}

		bool SameSections(const TArray<FTheatreSceneDataSection>& A, const TArray<FTheatreSceneDataSection>& B)
		{
			if (A.Num() != B.Num())
			{
				return false;
			}
			for (int32 Index = 0; Index < A.Num(); ++Index)
			{
				if (A[Index].Name != B[Index].Name || A[Index].StartFrame != B[Index].StartFrame || A[Index].EndFrame != B[Index].EndFrame)
				{
					return false;
				}
			}
			return true;
		}

		FString DescribeTake(ETheatreSceneDataTakeType Type, const FString& Prim, const FString& Name)
		{
			return FString::Printf(TEXT("%s take '%s' on %s"), TakeTypeToken(Type), *Name, *FPaths::GetCleanFilename(Prim));
		}

		FString JoinOrDash(const TArray<FString>& Items)
		{
			return Items.Num() > 0 ? FString::Join(Items, TEXT(", ")) : FString(TEXT("-"));
		}
	}

	const TCHAR* TakeTypeToken(ETheatreSceneDataTakeType Type)
	{
		switch (Type)
		{
		case ETheatreSceneDataTakeType::Camera:   return TEXT("camera");
		case ETheatreSceneDataTakeType::VCam:     return TEXT("vcam");
		case ETheatreSceneDataTakeType::Anim:     return TEXT("anim");
		case ETheatreSceneDataTakeType::Waypoint: return TEXT("waypoint");
		}
		return TEXT("camera");
	}

	bool ParseTakeType(const FString& Token, ETheatreSceneDataTakeType& OutType)
	{
		// Exact tokens (doc 112 section 2.3: allowedTokens), case-sensitive like the writer.
		if (Token.Equals(TEXT("camera"), ESearchCase::CaseSensitive))   { OutType = ETheatreSceneDataTakeType::Camera; return true; }
		if (Token.Equals(TEXT("vcam"), ESearchCase::CaseSensitive))     { OutType = ETheatreSceneDataTakeType::VCam; return true; }
		if (Token.Equals(TEXT("anim"), ESearchCase::CaseSensitive))     { OutType = ETheatreSceneDataTakeType::Anim; return true; }
		if (Token.Equals(TEXT("waypoint"), ESearchCase::CaseSensitive)) { OutType = ETheatreSceneDataTakeType::Waypoint; return true; }
		return false;
	}

	FString ResolveSequencePath(const FString& SequenceDir, const FString& Stored)
	{
		if (Stored.IsEmpty())
		{
			return FString();
		}
		FString Path = Stored;
		FPaths::NormalizeFilename(Path);
		if (FPaths::IsRelative(Path))
		{
			if (Path.StartsWith(TEXT("./")))
			{
				Path.RightChopInline(2);
			}
			FString Dir = SequenceDir;
			FPaths::NormalizeFilename(Dir);
			Path = FPaths::Combine(Dir, Path);
		}
		FPaths::CollapseRelativeDirectories(Path);
		return Path;
	}

	FString PathKey(const FString& Path)
	{
		FString Out = Path;
		FPaths::NormalizeFilename(Out);
		FPaths::CollapseRelativeDirectories(Out);
		return Out.ToLower();
	}

	FString TakeNameFromStored(const FString& Stored)
	{
		return Stored.Equals(TEXT("None"), ESearchCase::IgnoreCase) ? FString() : Stored;
	}

	bool ParseSceneData(const FJsonObject& Root, FSceneData& Out, FString& OutError)
	{
		Out = FSceneData();
		const TArray<TSharedPtr<FJsonValue>>* Shots = ArrayField(Root, TEXT("shots"));
		Out.SequenceDir = StringField(Root, TEXT("sequence_dir"));
		if (!Shots || Out.SequenceDir.IsEmpty())
		{
			OutError = TEXT("get_scene_data returned no 'shots' list or no 'sequence_dir'");
			return false;
		}
		Out.Sequence = StringField(Root, TEXT("sequence"));
		Out.SceneFormat = IntField(Root, TEXT("scene_format"));
		Out.bWritable = BoolField(Root, TEXT("writable"));
		Out.RegistrySource = StringField(Root, TEXT("registry_source"));
		if (const FJsonObject* Sidecar = ObjectOf(Root.TryGetField(TEXT("sidecar"))))
		{
			Out.SidecarRevision = StringField(*Sidecar, TEXT("revision"));
			Out.SidecarSource = StringField(*Sidecar, TEXT("source"));
		}
		if (const TArray<TSharedPtr<FJsonValue>>* Problems = ArrayField(Root, TEXT("problems")))
		{
			for (const TSharedPtr<FJsonValue>& Item : *Problems)
			{
				if (const FJsonObject* ProblemObj = ObjectOf(Item))
				{
					Out.Problems.Add(ParseProblem(*ProblemObj));
				}
			}
		}

		for (const TSharedPtr<FJsonValue>& Item : *Shots)
		{
			const FJsonObject* ShotObj = ObjectOf(Item);
			if (!ShotObj)
			{
				OutError = TEXT("get_scene_data returned a shot that is not an object");
				return false;
			}
			FShotData& Shot = Out.Shots.AddDefaulted_GetRef();
			Shot.Name = StringField(*ShotObj, TEXT("name"));
			if (Shot.Name.IsEmpty())
			{
				OutError = TEXT("get_scene_data returned a shot with no name");
				return false;
			}
			Shot.Id = GuidOf(StringField(*ShotObj, TEXT("id")));
			const TArray<TSharedPtr<FJsonValue>>* Window = ArrayField(*ShotObj, TEXT("window"));
			Shot.bHasWindow = Window && Window->Num() == 2;
			Shot.ShotStartFrame = IntField(*ShotObj, TEXT("shot_start_frame"));
			Shot.ShotEndFrame = IntField(*ShotObj, TEXT("shot_end_frame"));
			Shot.DurationFrames = IntField(*ShotObj, TEXT("duration_frames"));
			const TSharedPtr<FJsonValue> Prims = ShotObj->TryGetField(TEXT("shot_prims"));
			Shot.bShotPrimsStored = Prims.IsValid() && Prims->Type == EJson::Array;
			Shot.ShotPrims = StringArrayField(*ShotObj, TEXT("shot_prims"));
			Shot.ActiveCamera = StringField(*ShotObj, TEXT("active_camera"));

			if (const TArray<TSharedPtr<FJsonValue>>* Takes = ArrayField(*ShotObj, TEXT("takes")))
			{
				for (const TSharedPtr<FJsonValue>& TakeItem : *Takes)
				{
					const FJsonObject* TakeObj = ObjectOf(TakeItem);
					if (!TakeObj)
					{
						continue;
					}
					FTheatreSceneDataTake Take;
					FString Why;
					if (ParseRegisteredTake(*TakeObj, Out.SequenceDir, Take, Why))
					{
						Shot.Takes.Add(MoveTemp(Take));
					}
					else
					{
						Out.Problems.Add({TEXT("TAKE_SKIPPED"),
							FString::Printf(TEXT("registered take '%s' cannot be shown: %s"), *StringField(*TakeObj, TEXT("name")), *Why),
							Shot.Name, StringField(*TakeObj, TEXT("id")), FString()});
					}
				}
			}
			for (const TPair<const TCHAR*, bool>& List : {TPair<const TCHAR*, bool>(TEXT("unregistered_active"), true), TPair<const TCHAR*, bool>(TEXT("found_on_disk"), false)})
			{
				const TArray<TSharedPtr<FJsonValue>>* Items = ArrayField(*ShotObj, List.Key);
				if (!Items)
				{
					continue;
				}
				for (const TSharedPtr<FJsonValue>& FoundItem : *Items)
				{
					const FJsonObject* FoundObj = ObjectOf(FoundItem);
					FTheatreFoundTakeFile Found;
					if (!FoundObj || !ParseFoundFile(*FoundObj, Out.SequenceDir, Found))
					{
						continue;
					}
					if (!List.Value)
					{
						Shot.FoundOnDisk.Add(MoveTemp(Found));
						continue;
					}
					if (Found.Prim.IsEmpty())
					{
						continue;	 // theatre_py already reported it (TAKE_PRIM_UNRESOLVED): nothing to attach it to
					}
					FTheatreSceneDataTake Take;
					Take.Type = Found.Type;
					Take.Name = Found.Version.IsEmpty() ? FPaths::GetBaseFilename(Found.File) : Found.Version;
					Take.Prim = Found.Prim;
					Take.File = Found.File;
					Take.bFileExists = true;
					Take.bActive = true;
					Take.bRegistered = false;
					Shot.UnregisteredActive.Add(MoveTemp(Take));
				}
			}
			if (const TArray<TSharedPtr<FJsonValue>>* Anim = ArrayField(*ShotObj, TEXT("dcc_anim_takes")))
			{
				for (const TSharedPtr<FJsonValue>& AnimItem : *Anim)
				{
					const FJsonObject* AnimObj = ObjectOf(AnimItem);
					FTheatreSceneDataAnimFile File;
					if (AnimObj && ParseDccAnimFile(*AnimObj, Out.SequenceDir, File))
					{
						Shot.DccAnimTakes.Add(MoveTemp(File));
					}
				}
			}
		}

		const FString ListSource = StringField(Root, TEXT("shot_list_source"));
		Out.bShotListFromClips = ListSource.IsEmpty()
			? Out.Shots.ContainsByPredicate([](const FShotData& Shot) { return Shot.bHasWindow; })	 // an older theatre_py
			: ListSource == TEXT("clips");
		return true;
	}

	void ResolveDisplayedActive(TArray<FTheatreSceneDataTake>& Takes)
	{
		TSet<FString> PrimsWithActive;
		for (const FTheatreSceneDataTake& Take : Takes)
		{
			if (Take.bActive)
			{
				PrimsWithActive.Add(Take.Prim);
			}
		}
		TMap<FString, int32> NewestEmpty;
		for (int32 Index = 0; Index < Takes.Num(); ++Index)
		{
			const FTheatreSceneDataTake& Take = Takes[Index];
			if (Take.bRegistered && Take.File.IsEmpty() && !PrimsWithActive.Contains(Take.Prim))
			{
				NewestEmpty.Add(Take.Prim, Index);	 // later entries overwrite: the newest wins
			}
		}
		for (const TPair<FString, int32>& Pair : NewestEmpty)
		{
			Takes[Pair.Value].bActive = true;
		}
	}

	TArray<FShotModel> BuildShotModels(const FSceneData& Data, TArray<FProblem>& OutNotes)
	{
		TArray<FShotModel> Models;
		Models.Reserve(Data.Shots.Num());
		for (const FShotData& Shot : Data.Shots)
		{
			if (Data.bShotListFromClips && !Shot.bHasWindow)
			{
				OutNotes.Add({TEXT("SHOT_FOLDER_NOT_IN_SCENE"),
					FString::Printf(TEXT("shot folder %s has no window in the scene clips layer: it is not a shot and is not shown"), *Shot.Name),
					Shot.Name, FString(), FString()});
				continue;
			}
			FShotModel& Model = Models.AddDefaulted_GetRef();
			Model.Name = Shot.Name;
			Model.Id = Shot.Id;
			if (Shot.ShotStartFrame.IsSet() && Shot.DurationFrames.IsSet() && Shot.DurationFrames.GetValue() >= 0)
			{
				Model.ShotStartFrame = Shot.ShotStartFrame.GetValue();
				Model.FrameCount = Shot.DurationFrames.GetValue() + 1;
			}
			else
			{
				Model.ShotStartFrame = Shot.ShotStartFrame.Get(1001);
				Model.FrameCount = 1;
				OutNotes.Add({TEXT("SHOT_FRAMES_MISSING"),
					FString::Printf(TEXT("shot %s has no start / end on its shot root: shown as 1 frame from %d"), *Shot.Name, Model.ShotStartFrame),
					Shot.Name, FString(), FString()});
			}
			Model.bShotPrimsStored = Shot.bShotPrimsStored;
			Model.ShotPrims = Shot.ShotPrims;
			Model.ActiveCamera = Shot.ActiveCamera;

			for (const FTheatreSceneDataTake& Take : Shot.Takes)
			{
				if (Take.Type == ETheatreSceneDataTakeType::Anim)
				{
					OutNotes.Add({TEXT("ANIM_TAKE_NOT_MODELLED"),
						FString::Printf(TEXT("registry entry '%s' on %s is an anim take: anim takes are shown from this machine's Theatre data, not the registry (doc 115 section 12)"), *Take.Name, *Take.Prim),
						Shot.Name, Take.Id.ToString(EGuidFormats::DigitsWithHyphensLower), Take.File});
					continue;
				}
				Model.Takes.Add(Take);
			}
			const int32 LastFrame = Model.ShotStartFrame + Model.FrameCount - 1;
			for (const FTheatreSceneDataTake& Unregistered : Shot.UnregisteredActive)
			{
				if (Unregistered.Type == ETheatreSceneDataTakeType::Anim)
				{
					continue;
				}
				FTheatreSceneDataTake& Take = Model.Takes.Add_GetRef(Unregistered);
				FTheatreSceneDataSection& Section = Take.Sections.AddDefaulted_GetRef();
				// Deterministic, so a rebuild keeps the same section identity; never stored.
				Section.Id = FGuid::NewDeterministicGuid(PathKey(Take.File));
				Section.Name = Take.Name;
				Section.StartFrame = Model.ShotStartFrame;
				Section.EndFrame = LastFrame;
			}
			ResolveDisplayedActive(Model.Takes);
			for (const FTheatreFoundTakeFile& Found : Shot.FoundOnDisk)
			{
				if (Found.Type != ETheatreSceneDataTakeType::Anim)
				{
					Model.FoundOnDisk.Add(Found);
				}
			}
			for (const FTheatreSceneDataAnimFile& Anim : Shot.DccAnimTakes)
			{
				if (!Anim.Prim.IsEmpty())	 // else theatre_py already reported TAKE_PRIM_UNRESOLVED: nothing to attach it to
				{
					Model.DccAnimTakes.Add(Anim);
				}
			}
		}
		return Models;
	}

	TArray<FTheatreSceneDataAnimFile> DccAnimTakesToShow(const TArray<FTheatreSceneDataAnimFile>& OnDisk, const TArray<FString>& UassetAnimFiles)
	{
		TSet<FString> Covered;
		for (const FString& File : UassetAnimFiles)
		{
			if (!File.IsEmpty())
			{
				Covered.Add(PathKey(File));
			}
		}
		TArray<FTheatreSceneDataAnimFile> Out;
		for (const FTheatreSceneDataAnimFile& Anim : OnDisk)
		{
			if (!Covered.Contains(PathKey(Anim.File)))
			{
				Out.Add(Anim);
			}
		}
		return Out;
	}

	FString FDifference::ToString() const
	{
		return FString::Printf(TEXT("%s: %s - USD: %s; this machine: %s"), *Shot, *What, *Usd, *Uasset);
	}

	TArray<FDifference> DiffShots(const TArray<FShotModel>& Usd, const TArray<FShotSnapshot>& Uasset)
	{
		TArray<FDifference> Out;
		for (const FShotSnapshot& Old : Uasset)
		{
			if (!Usd.ContainsByPredicate([&Old](const FShotModel& M) { return M.Name == Old.Name; }))
			{
				Out.Add({Old.Name, TEXT("shot"), TEXT("not in the sequence"), TEXT("present"), /*bUassetOnly*/ true});
			}
		}
		for (const FShotModel& New : Usd)
		{
			const FShotSnapshot* Old = Uasset.FindByPredicate([&New](const FShotSnapshot& S) { return S.Name == New.Name; });
			if (!Old)
			{
				Out.Add({New.Name, TEXT("shot"), TEXT("present"), TEXT("not in this machine's Theatre data")});
				continue;
			}
			if (Old->FrameCount != New.FrameCount)
			{
				Out.Add({New.Name, TEXT("length"), FString::Printf(TEXT("%d frames"), New.FrameCount), FString::Printf(TEXT("%d frames"), Old->FrameCount)});
			}
			if (Old->ShotStartFrame != New.ShotStartFrame)
			{
				Out.Add({New.Name, TEXT("first frame"), FString::FromInt(New.ShotStartFrame), FString::FromInt(Old->ShotStartFrame)});
			}
			if (!New.ActiveCamera.IsEmpty() && New.ActiveCamera != Old->ActiveCamera)
			{
				Out.Add({New.Name, TEXT("active camera"), New.ActiveCamera, Old->ActiveCamera.IsEmpty() ? FString(TEXT("none")) : Old->ActiveCamera});
			}
			if (New.bShotPrimsStored)
			{
				TArray<FString> OnlyUsd, OnlyOld;
				for (const FString& Prim : New.ShotPrims)
				{
					if (!Old->ShotPrims.Contains(Prim))
					{
						OnlyUsd.Add(Prim);
					}
				}
				for (const FString& Prim : Old->ShotPrims)
				{
					if (!New.ShotPrims.Contains(Prim))
					{
						OnlyOld.Add(Prim);
					}
				}
				if (OnlyUsd.Num() > 0 || OnlyOld.Num() > 0)
				{
					Out.Add({New.Name, TEXT("prims in the shot"), JoinOrDash(OnlyUsd), JoinOrDash(OnlyOld), /*bUassetOnly*/ OnlyOld.Num() > 0});
				}
			}

			// Takes: by file first, then prim + type + name. Anim takes never take part (carried from the uasset).
			TArray<const FTheatreSceneDataTake*> UsdTakes;
			for (const FTheatreSceneDataTake& Take : New.Takes)
			{
				if (Take.Type != ETheatreSceneDataTakeType::Anim)
				{
					UsdTakes.Add(&Take);
				}
			}
			TArray<const FTakeSnapshot*> OldTakes;
			for (const FTakeSnapshot& Take : Old->Takes)
			{
				if (Take.Type != ETheatreSceneDataTakeType::Anim)
				{
					OldTakes.Add(&Take);
				}
			}
			TArray<TPair<const FTheatreSceneDataTake*, const FTakeSnapshot*>> Pairs;
			const auto Match = [&UsdTakes, &OldTakes, &Pairs](TFunctionRef<bool(const FTheatreSceneDataTake&, const FTakeSnapshot&)> Same)
			{
				for (int32 U = UsdTakes.Num() - 1; U >= 0; --U)
				{
					for (int32 O = 0; O < OldTakes.Num(); ++O)
					{
						if (Same(*UsdTakes[U], *OldTakes[O]))
						{
							Pairs.Emplace(UsdTakes[U], OldTakes[O]);
							UsdTakes.RemoveAt(U);
							OldTakes.RemoveAt(O);
							break;
						}
					}
				}
			};
			Match([](const FTheatreSceneDataTake& A, const FTakeSnapshot& B)
			{
				return !A.File.IsEmpty() && !B.File.IsEmpty() && PathKey(A.File) == PathKey(B.File);
			});
			Match([](const FTheatreSceneDataTake& A, const FTakeSnapshot& B)
			{
				return A.Prim == B.Prim && A.Type == B.Type && TakeNameFromStored(A.Name) == TakeNameFromStored(B.Name);
			});
			// Stable report order: matched pairs in USD order (the keys point into New.Takes, so address order is its order).
			Pairs.Sort([](const TPair<const FTheatreSceneDataTake*, const FTakeSnapshot*>& A, const TPair<const FTheatreSceneDataTake*, const FTakeSnapshot*>& B)
			{
				return A.Key < B.Key;
			});
			for (const TPair<const FTheatreSceneDataTake*, const FTakeSnapshot*>& Pair : Pairs)
			{
				const FTheatreSceneDataTake& A = *Pair.Key;
				const FTakeSnapshot& B = *Pair.Value;
				const FString Label = DescribeTake(A.Type, A.Prim, A.Name);
				if (TakeNameFromStored(A.Name) != TakeNameFromStored(B.Name))	 // "None" == "" (4.0.1)
				{
					Out.Add({New.Name, Label + TEXT(": name"), A.Name, B.Name});
				}
				if (A.Type != B.Type)
				{
					Out.Add({New.Name, Label + TEXT(": type"), TakeTypeToken(A.Type), TakeTypeToken(B.Type)});
				}
				if (A.bActive != B.bActive)
				{
					Out.Add({New.Name, Label + TEXT(": active"), A.bActive ? TEXT("active") : TEXT("inactive"), B.bActive ? TEXT("active") : TEXT("inactive")});
				}
				if (!SameSections(A.Sections, B.Sections))
				{
					Out.Add({New.Name, Label + TEXT(": sections"), JoinSections(A.Sections), JoinSections(B.Sections)});
				}
			}
			for (const FTheatreSceneDataTake* Take : UsdTakes)
			{
				Out.Add({New.Name, DescribeTake(Take->Type, Take->Prim, Take->Name), Take->bRegistered ? TEXT("present") : TEXT("present (sublayered, not registered)"),
					TEXT("not in this machine's Theatre data")});
			}
			for (const FTakeSnapshot* Take : OldTakes)
			{
				Out.Add({New.Name, DescribeTake(Take->Type, Take->Prim, Take->Name), TEXT("not in the scene data"), TEXT("present"), /*bUassetOnly*/ true});
			}
		}
		return Out;
	}

	EDivergence ClassifyDivergence(bool bUassetExists, const TOptional<FString>& UassetRevision, const FString& SidecarRevision)
	{
		if (!bUassetExists)
		{
			return EDivergence::None;
		}
		if (!UassetRevision.IsSet())
		{
			return EDivergence::Warn;
		}
		return UassetRevision.GetValue() == SidecarRevision ? EDivergence::InStep : EDivergence::Silent;
	}
}
