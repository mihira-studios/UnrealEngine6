// Copyright 2026 Mihira Visual Labs

#include "Blocking/TheatreNavAreas.h"

namespace TheatreNavAreas
{
	namespace Private
	{
		/** Splits a prim path into its elements, discarding the leading slash and any empty runs.
		 *  `/world/sq01/env/cliff1/clifwh` -> [world, sq01, env, cliff1, clifwh]. */
		static void SplitPrimPath(const FString& InPrimPath, TArray<FString>& OutElements)
		{
			OutElements.Reset();
			InPrimPath.ParseIntoArray(OutElements, TEXT("/"), /*InCullEmpty=*/true);
		}
	}


	const TCHAR* LexToString(ETheatreNavCategory InCategory)
	{
		switch (InCategory)
		{
		case ETheatreNavCategory::Unknown: return TEXT("Unknown");
		case ETheatreNavCategory::Env:     return TEXT("env");
		case ETheatreNavCategory::Prp:     return TEXT("prp");
		case ETheatreNavCategory::Fol:     return TEXT("fol");
		case ETheatreNavCategory::Chr:     return TEXT("chr");
		case ETheatreNavCategory::Other:   return TEXT("Other");
		}
		return TEXT("<unhandled ETheatreNavCategory>");
	}

	const TCHAR* LexToString(ETheatreNavAreaOverride InOverride)
	{
		switch (InOverride)
		{
		case ETheatreNavAreaOverride::Absent:    return TEXT("Absent");
		case ETheatreNavAreaOverride::Walkable:  return TEXT("Walkable");
		case ETheatreNavAreaOverride::Blocking:  return TEXT("Blocking");
		case ETheatreNavAreaOverride::Malformed: return TEXT("Malformed");
		}
		return TEXT("<unhandled ETheatreNavAreaOverride>");
	}


	ETheatreNavCategory CategoryFromPrimPath(const FString& InPrimPath)
	{
		if (InPrimPath.IsEmpty())
		{
			return ETheatreNavCategory::Unknown;
		}

		TArray<FString> Elements;
		Private::SplitPrimPath(InPrimPath, Elements);

		// `/world/{scope}/{category}/...` — anything shorter cannot name a category. A two-element
		// path like /world/sq01 is the scope itself, which is structural and carries no geometry.
		if (Elements.Num() < 3)
		{
			return ETheatreNavCategory::Unknown;
		}

		// The convention is rooted at `world`. A path that is not is coming from somewhere this policy
		// has never been reasoned about, so it does not get a category by accident.
		if (!Elements[0].Equals(TEXT("world"), ESearchCase::IgnoreCase))
		{
			return ETheatreNavCategory::Unknown;
		}

		const FString& Category = Elements[2];

		if (Category.Equals(TEXT("env"), ESearchCase::IgnoreCase)) { return ETheatreNavCategory::Env; }
		if (Category.Equals(TEXT("prp"), ESearchCase::IgnoreCase)) { return ETheatreNavCategory::Prp; }
		if (Category.Equals(TEXT("fol"), ESearchCase::IgnoreCase)) { return ETheatreNavCategory::Fol; }
		if (Category.Equals(TEXT("chr"), ESearchCase::IgnoreCase)) { return ETheatreNavCategory::Chr; }

		// Matched the shape but not the vocabulary — `cameras`, `lightrig`, or a category added to the
		// stage convention after this table was written. Reported distinctly from Unknown so the
		// second case is visible as "the convention grew" rather than "attribution failed".
		return ETheatreNavCategory::Other;
	}


	bool IsCategoryWalkable(ETheatreNavCategory InCategory)
	{
		switch (InCategory)
		{
		case ETheatreNavCategory::Env:
		case ETheatreNavCategory::Prp:
			return true;

		case ETheatreNavCategory::Fol:
		case ETheatreNavCategory::Chr:
		case ETheatreNavCategory::Other:
		case ETheatreNavCategory::Unknown:
			return false;
		}

		// Unreachable given the enum, but a new value added without touching this switch must not
		// inherit walkability by default. Blocking is the safe side: it fails visibly.
		return false;
	}


	ETheatreNavAreaOverride ParseNavAreaOverride(const FString& InAttributeValue)
	{
		const FString Trimmed = InAttributeValue.TrimStartAndEnd();

		if (Trimmed.IsEmpty())
		{
			return ETheatreNavAreaOverride::Absent;
		}
		if (Trimmed.Equals(TEXT("walkable"), ESearchCase::IgnoreCase))
		{
			return ETheatreNavAreaOverride::Walkable;
		}
		if (Trimmed.Equals(TEXT("null"), ESearchCase::IgnoreCase))
		{
			return ETheatreNavAreaOverride::Blocking;
		}

		// Deliberately NOT a fallback to Absent. See the header: a silently ignored value is a wrong
		// navmesh, a rejected one is a bug report.
		return ETheatreNavAreaOverride::Malformed;
	}


	uint8 ResolveAreaId(
		const FString& InPrimPath,
		const FString& InOverrideValue,
		ETheatreNavCategory& OutCategory,
		ETheatreNavAreaOverride& OutOverride)
	{
		OutCategory = CategoryFromPrimPath(InPrimPath);
		OutOverride = ParseNavAreaOverride(InOverrideValue);

		switch (OutOverride)
		{
		case ETheatreNavAreaOverride::Walkable:
			return WalkableAreaId;

		case ETheatreNavAreaOverride::Blocking:
			return NullAreaId;

		case ETheatreNavAreaOverride::Absent:
		case ETheatreNavAreaOverride::Malformed:
			// Malformed falls through to the category default rather than refusing outright: refusing
			// would strand a whole shot on one typo'd attribute, and the category answer is still the
			// best available. It is NOT silent — OutOverride carries Malformed out, and the caller is
			// required to report it.
			break;
		}

		return IsCategoryWalkable(OutCategory) ? WalkableAreaId : NullAreaId;
	}
}
