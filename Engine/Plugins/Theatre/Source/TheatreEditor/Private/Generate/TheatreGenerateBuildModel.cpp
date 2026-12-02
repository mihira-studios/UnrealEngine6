// Copyright Mihira Visual Labs Pvt Ltd.

#include "Generate/TheatreGenerateBuildModel.h"

#include "SetDesign/TheatreDressingView.h"

#include "Misc/Paths.h"

namespace TheatreGenerateBuildModelImpl
{
	/** The seed warning's fixed text around the reason (theatre_py stagelib/_dressing_proposal._script_prop_category). */
	const TCHAR* const InScriptBut = TEXT(") is in the script but ");
	const TCHAR* const CannotBeBuilt = TEXT(", so it cannot be built in Generate It");

	FString FirstNonEmptyLine(const FString& Text)
	{
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines, /*bCullEmpty*/ true);
		for (FString& Line : Lines)
		{
			Line.TrimStartAndEndInline();
			// A heading of the rendered description ("From the script:") says nothing on its own (hem sc14 2026-12-01).
			if (!Line.IsEmpty() && !Line.EndsWith(TEXT(":")))
			{
				return Line;
			}
		}
		return FString();
	}
}

FTheatreGenerateQueue::EEnqueue FTheatreGenerateQueue::Enqueue(const FString& Key)
{
	if (IsActive(Key))
	{
		return EEnqueue::AlreadyActive;
	}
	if (IsPending(Key))
	{
		return EEnqueue::AlreadyQueued;
	}
	Pending.Add(Key);
	return EEnqueue::Queued;
}

FString FTheatreGenerateQueue::StartNext()
{
	if (HasActive() || Pending.Num() == 0)
	{
		return FString();
	}
	Active = Pending[0];
	Pending.RemoveAt(0);
	return Active;
}

FTheatreGenerateKeySummary FTheatreGenerateKeySummary::FromVersions(const TArray<FTheatreGenerateVersion>& Versions)
{
	FTheatreGenerateKeySummary Out;
	Out.bKnown = true;
	for (const FTheatreGenerateVersion& Row : Versions)
	{
		if (Row.Version > Out.LatestVersion)
		{
			Out.LatestVersion = Row.Version;
			Out.LatestState = Row.State;
		}
		if (Row.State == ETheatreGenerateState::Ready && Row.Version > Out.LatestReadyVersion)
		{
			Out.LatestReadyVersion = Row.Version;
		}
	}
	return Out;
}

namespace TheatreGenerateBuild
{
	FString VersionLabel(int32 Version)
	{
		return FString::Printf(TEXT("v%03d"), Version);
	}

	TArray<FTheatreGenerateTarget> SeedCandidates(const FTheatreDressingView& View)
	{
		TArray<FTheatreGenerateTarget> Out;
		TSet<FString> Seen;	// FString hashes / compares case-insensitively
		for (const FTheatreDressingEntry& Entry : View.Entries)
		{
			const FString Code = Entry.Code.TrimStartAndEnd();
			if (!Entry.bInScript || Entry.CatalogCategory.IsEmpty() || Code.IsEmpty() || Seen.Contains(Code))
			{
				continue;
			}
			Seen.Add(Code);
			if (Entry.bPublished)
			{
				continue;
			}
			FTheatreGenerateTarget& Target = Out.AddDefaulted_GetRef();
			Target.Type = TEXT("props");
			Target.Category = Entry.CatalogCategory;
			Target.Code = Code;
			Target.Name = Entry.Name;
		}
		return Out;
	}

	bool HasLiveVersion(const TArray<FTheatreGenerateVersion>& Versions)
	{
		return Versions.ContainsByPredicate([](const FTheatreGenerateVersion& Row)
		{
			return Row.State == ETheatreGenerateState::Building || Row.State == ETheatreGenerateState::Ready;
		});
	}

	FString MakeSeedDirection(const FString& Sequence, const FString& ProposalId, const FString& Description,
		const FString& Brief)
	{
		const FString Head = FString::Printf(TEXT("Built with the room (set dressing, %s, proposal %s)"), *Sequence, *ProposalId);
		FString Line = TheatreGenerateBuildModelImpl::FirstNonEmptyLine(Description);
		while (Line.EndsWith(TEXT(".")))
		{
			Line.LeftChopInline(1);
			Line.TrimEndInline();
		}
		FString Out = Line.IsEmpty() ? Head + TEXT(".") : FString::Printf(TEXT("%s: %s."), *Head, *Line);
		const FString TrimmedBrief = Brief.TrimStartAndEnd();
		if (!TrimmedBrief.IsEmpty())
		{
			Out += TEXT(" ") + TrimmedBrief;
		}
		return Out;
	}

	FString MakeSeedBrief(const FString& Name, const FVector& SizeCm, const FString& Reason)
	{
		FString Out;
		if (SizeCm.X > 0.0 && SizeCm.Y > 0.0 && SizeCm.Z > 0.0)
		{
			Out = FString::Printf(TEXT("The room's stand-in for %s is %.0f x %.0f x %.0f cm (width x depth x height): build it to about that size."),
				Name.IsEmpty() ? TEXT("it") : *Name, SizeCm.X, SizeCm.Y, SizeCm.Z);
		}
		FString R = Reason.TrimStartAndEnd();
		if (!R.IsEmpty())
		{
			if (!R.EndsWith(TEXT(".")))
			{
				R += TEXT(".");
			}
			Out += (Out.IsEmpty() ? TEXT("") : TEXT(" ")) + FString(TEXT("Why it is in the room: ")) + R;
		}
		return Out;
	}

	FString FormatScriptPropStatus(const FTheatreScriptPropStatusInput& In)
	{
		if (!In.bInScript)
		{
			return FString();
		}
		if (In.CatalogCategory.IsEmpty())
		{
			return FString::Printf(TEXT("Generate It: not offered (%s)"),
				In.NotOfferedReason.IsEmpty() ? TEXT("no catalog category") : *In.NotOfferedReason);
		}
		if (In.bPublished)
		{
			return TEXT("Generate It: published");
		}
		if (In.bBuilding)
		{
			return In.BuildingVersion > 0 ? FString::Printf(TEXT("Generate It: building %s"), *VersionLabel(In.BuildingVersion))
				: FString(TEXT("Generate It: building"));
		}
		if (In.bQueued)
		{
			return In.QueuePosition > 1 ? FString::Printf(TEXT("Generate It: queued (%d ahead)"), In.QueuePosition - 1)
				: FString(TEXT("Generate It: queued (next)"));
		}
		if (In.Summary.bKnown && In.Summary.LatestReadyVersion > 0)
		{
			return FString::Printf(TEXT("Generate It: %s ready"), *VersionLabel(In.Summary.LatestReadyVersion));
		}
		if (In.Summary.bKnown && In.Summary.LatestVersion > 0)
		{
			return FString::Printf(TEXT("Generate It: %s %s"), *VersionLabel(In.Summary.LatestVersion),
				*TheatreGenerateJson::StateToString(In.Summary.LatestState));
		}
		return TEXT("Generate It: not built yet");
	}

	FString NotOfferedReason(const TArray<FString>& Warnings, const FString& Code)
	{
		using namespace TheatreGenerateBuildModelImpl;
		const FString Marker = FString::Printf(TEXT("(%s%s"), *Code, InScriptBut);
		for (const FString& Warning : Warnings)
		{
			const int32 At = Warning.Find(Marker, ESearchCase::CaseSensitive);
			if (At == INDEX_NONE)
			{
				continue;
			}
			FString Why = Warning.Mid(At + Marker.Len());
			const int32 End = Why.Find(CannotBeBuilt, ESearchCase::CaseSensitive);
			if (End != INDEX_NONE)
			{
				Why.LeftInline(End);
			}
			Why.TrimStartAndEndInline();
			if (!Why.IsEmpty())
			{
				return Why;
			}
		}
		return TEXT("no single props category in the catalog listing");
	}

	FString FindSequenceDir(const FString& RootLayerPath, TFunctionRef<bool(const FString& Path)> FileExists)
	{
		FString Dir = FPaths::GetPath(RootLayerPath.Replace(TEXT("\\"), TEXT("/")));
		for (int32 Depth = 0; Depth < 8 && !Dir.IsEmpty(); ++Depth)
		{
			const FString Name = FPaths::GetCleanFilename(Dir);
			if (!Name.IsEmpty() && FileExists(FString::Printf(TEXT("%s/master/%s_master.usda"), *Dir, *Name)))
			{
				return Dir;
			}
			const FString Parent = FPaths::GetPath(Dir);
			if (Parent == Dir)
			{
				break;
			}
			Dir = Parent;
		}
		return FString();
	}
}
