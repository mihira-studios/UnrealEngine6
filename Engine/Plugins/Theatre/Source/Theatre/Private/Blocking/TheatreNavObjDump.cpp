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
}
