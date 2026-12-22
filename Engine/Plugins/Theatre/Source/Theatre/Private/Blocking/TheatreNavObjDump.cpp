// Copyright 2026 Mihira Visual Labs


#include "Blocking/TheatreNavObjDump.h"

#include "Blocking/TheatreNavTypes.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreNavObj, Log, All);

namespace TheatreNavObjDump
{
	namespace Private
	{
		/** OBJ is 1-indexed, and index-off-by-one is the classic way a dump looks like garbage while
		 *  the underlying data is fine — costing an hour of debugging the wrong stage. */
		static constexpr int32 ObjIndexBase = 1;

		static bool WriteLines(const TArray<FString>& InLines, const FString& InFilePath)
		{
			const FString Directory = FPaths::GetPath(InFilePath);
			if (!Directory.IsEmpty())
			{
				IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
				if (!PlatformFile.DirectoryExists(*Directory))
				{
					PlatformFile.CreateDirectoryTree(*Directory);
				}
			}

			if (!FFileHelper::SaveStringArrayToFile(InLines, *InFilePath))
			{
				UE_LOG(LogTheatreNavObj, Error, TEXT("Failed to write OBJ to '%s'."), *InFilePath);
				return false;
			}

			return true;
		}

		/** OBJ group names cannot contain whitespace and are far easier to select in a viewer without
		 *  slashes, so prim paths get flattened rather than passed through raw. */
		static FString SanitiseGroupName(const FString& InName)
		{
			FString Out = InName;
			Out.ReplaceInline(TEXT("/"), TEXT("_"));
			Out.ReplaceInline(TEXT(" "), TEXT("_"));
			Out.ReplaceInline(TEXT("\t"), TEXT("_"));
			return Out.IsEmpty() ? TEXT("unnamed") : Out;
		}

		static void AppendVertex(TArray<FString>& InOutLines, const FVector& InVert)
		{
			// %.6f rather than %f: default precision loses sub-millimetre detail at the 4km world
			// offsets these sets actually use, which would make a diff between two runs look like a
			// real change when it is only formatting.
			InOutLines.Add(FString::Printf(TEXT("v %.6f %.6f %.6f"), InVert.X, InVert.Y, InVert.Z));
		}

		static void AppendFace(TArray<FString>& InOutLines, int32 I0, int32 I1, int32 I2)
		{
			InOutLines.Add(FString::Printf(TEXT("f %d %d %d"),
				I0 + ObjIndexBase, I1 + ObjIndexBase, I2 + ObjIndexBase));
		}
	}


	bool WriteSoup(const FTheatreNavTriSoup& InSoup, const FString& InFilePath)
	{
		using namespace Private;

		if (InSoup.Verts.Num() == 0 || InSoup.Indices.Num() < 3)
		{
			UE_LOG(LogTheatreNavObj, Warning,
				TEXT("Refusing to write an empty OBJ to '%s' (%d verts, %d indices). ")
				TEXT("An empty file would read as 'the dump worked and the scene is empty'."),
				*InFilePath, InSoup.Verts.Num(), InSoup.Indices.Num());
			return false;
		}

		TArray<FString> Lines;
		// One line per vertex plus one per triangle, plus headers and group markers.
		Lines.Reserve(InSoup.Verts.Num() + InSoup.NumTriangles() + InSoup.Sources.Num() * 2 + 8);

		Lines.Add(TEXT("# Theatre nav gather dump"));
		Lines.Add(TEXT("# UE world space, cm, Z-up, UE winding (basis flip NOT applied)"));
		Lines.Add(FString::Printf(TEXT("# %d verts, %d tris, %d source spans"),
			InSoup.Verts.Num(), InSoup.NumTriangles(), InSoup.Sources.Num()));
		Lines.Add(FString::Printf(TEXT("# bounds %s"), *InSoup.WorldBounds.ToString()));

		// All vertices first — OBJ face indices are file-global, so groups can share the vertex pool.
		for (const FVector& Vert : InSoup.Verts)
		{
			AppendVertex(Lines, Vert);
		}

		// Faces, grouped by source span so a single prim can be isolated in the viewer.
		int32 EmittedIndices = 0;

		for (const FTheatreNavSourceSpan& Span : InSoup.Sources)
		{
			if (Span.IndexCount <= 0)
			{
				continue;
			}

			const FString GroupBase = Span.PrimPath.IsEmpty()
				? Span.ComponentName.ToString()
				: Span.PrimPath;

			// The flip marker is in the group name deliberately: if every group says "flipped" or
			// none do, that is the signature of trap T3 having been resolved wrongly, and it is
			// visible at a glance in the viewer's outliner rather than buried in a log.
			Lines.Add(FString::Printf(TEXT("o %s%s"),
				*SanitiseGroupName(GroupBase),
				Span.bGatherTimeWindingFlipped ? TEXT("__flipped") : TEXT("")));

			// Clamped to the soup, not just to the span, so a stale or over-long span can never index
			// past the array. Step 3, and require a whole triangle to remain.
			const int32 SpanEnd = FMath::Min(Span.FirstIndex + Span.IndexCount, InSoup.Indices.Num());
			for (int32 Index = Span.FirstIndex; Index + 3 <= SpanEnd; Index += 3)
			{
				AppendFace(Lines, InSoup.Indices[Index], InSoup.Indices[Index + 1], InSoup.Indices[Index + 2]);
				EmittedIndices += 3;
			}
		}

		// Anything not covered by a span still gets written, under a catch-all group. A silently
		// truncated dump is worse than an ugly one — it would show a hole that does not exist in the
		// data being diagnosed.
		if (EmittedIndices < InSoup.Indices.Num())
		{
			Lines.Add(FString::Printf(TEXT("o unattributed_%d_indices"), InSoup.Indices.Num() - EmittedIndices));
			UE_LOG(LogTheatreNavObj, Warning,
				TEXT("OBJ dump: %d of %d indices had no source span; written under a catch-all group."),
				InSoup.Indices.Num() - EmittedIndices, InSoup.Indices.Num());

			TSet<int32> Covered;
			for (const FTheatreNavSourceSpan& Span : InSoup.Sources)
			{
				for (int32 Index = Span.FirstIndex; Index < Span.FirstIndex + Span.IndexCount; ++Index)
				{
					Covered.Add(Index);
				}
			}

			for (int32 Index = 0; Index + 2 < InSoup.Indices.Num(); Index += 3)
			{
				if (!Covered.Contains(Index))
				{
					AppendFace(Lines, InSoup.Indices[Index], InSoup.Indices[Index + 1], InSoup.Indices[Index + 2]);
				}
			}
		}

		if (!WriteLines(Lines, InFilePath))
		{
			return false;
		}

		UE_LOG(LogTheatreNavObj, Log, TEXT("Wrote nav gather OBJ: %d verts, %d tris -> %s"),
			InSoup.Verts.Num(), InSoup.NumTriangles(), *InFilePath);
		return true;
	}


	bool WriteTriangles(
		const TArray<FVector>& InVerts,
		const TArray<int32>& InIndices,
		const FString& InFilePath,
		const FString& InObjectName)
	{
		using namespace Private;

		if (InVerts.Num() == 0 || InIndices.Num() < 3)
		{
			UE_LOG(LogTheatreNavObj, Warning,
				TEXT("Refusing to write an empty OBJ to '%s' (%d verts, %d indices)."),
				*InFilePath, InVerts.Num(), InIndices.Num());
			return false;
		}

		TArray<FString> Lines;
		Lines.Reserve(InVerts.Num() + InIndices.Num() / 3 + 4);

		Lines.Add(TEXT("# Theatre nav dump"));
		Lines.Add(TEXT("# UE world space, cm, Z-up"));
		Lines.Add(FString::Printf(TEXT("o %s"), *SanitiseGroupName(InObjectName)));

		for (const FVector& Vert : InVerts)
		{
			AppendVertex(Lines, Vert);
		}

		for (int32 Index = 0; Index + 2 < InIndices.Num(); Index += 3)
		{
			AppendFace(Lines, InIndices[Index], InIndices[Index + 1], InIndices[Index + 2]);
		}

		if (!WriteLines(Lines, InFilePath))
		{
			return false;
		}

		UE_LOG(LogTheatreNavObj, Log, TEXT("Wrote nav OBJ: %d verts, %d tris -> %s"),
			InVerts.Num(), InIndices.Num() / 3, *InFilePath);
		return true;
	}

	bool WritePathRibbon(
		const TArray<FVector>& InPointsUE,
		double InWidthCm,
		double InZOffsetCm,
		const FString& InFilePath)
	{
		if (InPointsUE.Num() < 2)
		{
			UE_LOG(LogTheatreNavObj, Warning,
				TEXT("Refusing to write a path OBJ with %d points to '%s'."),
				InPointsUE.Num(), *InFilePath);
			return false;
		}

		TArray<FVector> Verts;
		TArray<int32> Indices;

		const double HalfWidth = FMath::Max(InWidthCm, 1.0) * 0.5;
		const FVector Lift(0.0, 0.0, InZOffsetCm);

		// One quad per segment. Perpendicular is taken in XY only: a ribbon that banked with the
		// terrain would be harder to read against the navmesh underneath it, which is the whole point
		// of the lift.
		for (int32 SegIndex = 0; SegIndex + 1 < InPointsUE.Num(); ++SegIndex)
		{
			const FVector P0 = InPointsUE[SegIndex] + Lift;
			const FVector P1 = InPointsUE[SegIndex + 1] + Lift;

			FVector Dir = P1 - P0;
			Dir.Z = 0.0;
			if (!Dir.Normalize())
			{
				// Two waypoints at the same XY. Nothing to draw, and normalising a zero vector would
				// give a NaN ribbon that renders as garbage rather than as an absence.
				continue;
			}

			const FVector Perp = FVector(-Dir.Y, Dir.X, 0.0) * HalfWidth;

			const int32 Base = Verts.Num();
			Verts.Add(P0 - Perp);   // A
			Verts.Add(P0 + Perp);   // B
			Verts.Add(P1 + Perp);   // C
			Verts.Add(P1 - Perp);   // D

			// (A, C, B) and (A, D, C), not the natural (A,B,C)/(A,C,D): those wind clockwise from above
			// and would give the ribbon a -Z normal, so it renders black or invisible in a viewer with
			// backface culling on.
			Indices.Append({ Base + 0, Base + 2, Base + 1 });
			Indices.Append({ Base + 0, Base + 3, Base + 2 });
		}

		// A marker per waypoint, wider than the ribbon and lifted a little further so it stays legible
		// where segments meet.
		const double MarkerHalf = HalfWidth * 3.0;
		const FVector MarkerLift(0.0, 0.0, InZOffsetCm + 1.0);

		for (const FVector& Point : InPointsUE)
		{
			const FVector Centre = Point + MarkerLift;
			const int32 Base = Verts.Num();

			Verts.Add(Centre + FVector(-MarkerHalf, -MarkerHalf, 0.0));
			Verts.Add(Centre + FVector( MarkerHalf, -MarkerHalf, 0.0));
			Verts.Add(Centre + FVector( MarkerHalf,  MarkerHalf, 0.0));
			Verts.Add(Centre + FVector(-MarkerHalf,  MarkerHalf, 0.0));

			Indices.Append({ Base + 0, Base + 1, Base + 2 });
			Indices.Append({ Base + 0, Base + 2, Base + 3 });
		}

		return WriteTriangles(Verts, Indices, InFilePath, TEXT("path"));
	}
}
