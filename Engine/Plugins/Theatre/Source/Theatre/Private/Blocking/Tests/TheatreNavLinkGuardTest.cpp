// Copyright 2026 Mihira Visual Labs


#include "Misc/AutomationTest.h"

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 *  Guards brief 37's acceptance criterion 7 and ADR 32 D4 requirement 4: Theatre never sets
 *  CustomNavLinkId, anywhere.
 *
 *  This is a source-scanning test rather than a behavioural one on purpose. AC 7 is a negative claim
 *  about the whole codebase — "no call site does X" — and there is no runtime state that expresses it,
 *  so the only way to hold the line mechanically is to read the tree. Asserting it in a design document
 *  is not a check.
 *
 *  Why it earns a test at all: a set CustomNavLinkId is the sole reachability condition for the
 *  unguarded UNavigationSystemV1 dereferences inside UPathFollowingComponent's custom-link handling.
 *  Theatre runs with NO navigation system by design, so reaching those lines is a CRASH, not a
 *  degraded path — and it would be introduced by someone innocently copying an engine AI sample.
 *  Cheap, permanent, and it fails at the moment of introduction instead of at a director's desk.
 *
 *  Comment mentions are allowed (the identifier has to be nameable in the notes that explain the rule).
 *  Anything else fails. A non-comment line may opt out explicitly with THEATRE-ALLOW-NAVLINK-MENTION,
 *  which exists so that an opt-out is a visible, reviewable decision rather than a silent weakening of
 *  the check.
 *
 *  Run: Session Frontend -> Automation -> Theatre.Blocking, or
 *       -ExecCmds="Automation RunTests Theatre.Blocking; Quit"
 */

namespace
{
	/** The identifier this test exists to keep out of the tree. */
	const FString ForbiddenSymbol = TEXT("CustomNavLinkId");

	/** Same-line escape hatch for a deliberate non-comment mention. */
	const FString AllowMarker = TEXT("THEATRE-ALLOW-NAVLINK-MENTION");

	/** This file names the symbol constantly; excluded by filename so the guard does not trip on
	 *  itself. Matched on the leaf name because the plugin can be mounted from any root. */
	const FString SelfFileName = TEXT("TheatreNavLinkGuardTest.cpp");

	/** A comment line is a mention, not a use. Deliberately conservative: only lines that BEGIN a
	 *  comment are exempt, so `SomeCall(CustomNavLinkId); // note` is still a failure. The known cost
	 *  is that a mention inside a multi-line block comment whose continuation lines start with neither
	 *  '*' nor '//' would be reported — that is the safe direction for this check to be wrong in. */
	bool IsCommentLine(const FString& TrimmedLine)
	{
		return TrimmedLine.StartsWith(TEXT("//"))
			|| TrimmedLine.StartsWith(TEXT("*"))
			|| TrimmedLine.StartsWith(TEXT("/*"));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FTheatreNavLinkGuardTest,
	"Theatre.Blocking.NavLinks.NoCustomNavLinkId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTheatreNavLinkGuardTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Theatre"));
	if (!Plugin.IsValid())
	{
		// Not a skip. A guard that cannot find what it guards has failed, and a silent pass here is
		// exactly the outcome this test is built to prevent.
		AddError(TEXT("Could not resolve the Theatre plugin, so no source was scanned. Treat as a failure, not a skip."));
		return false;
	}

	const FString SourceDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Source"));

	TArray<FString> SourceFiles;
	IFileManager::Get().FindFilesRecursive(SourceFiles, *SourceDir, TEXT("*.cpp"), true, false, false);
	IFileManager::Get().FindFilesRecursive(SourceFiles, *SourceDir, TEXT("*.h"), true, false, false);

	// The scan-found-nothing case is the one that would let a broken path masquerade as a pass.
	if (!TestTrue(
		FString::Printf(TEXT("the scan found source files under %s"), *SourceDir),
		SourceFiles.Num() > 0))
	{
		return false;
	}

	TArray<FString> Violations;

	for (const FString& FilePath : SourceFiles)
	{
		if (FPaths::GetCleanFilename(FilePath) == SelfFileName)
		{
			continue;
		}

		FString FileContents;
		if (!FFileHelper::LoadFileToString(FileContents, *FilePath))
		{
			// An unreadable source file is a hole in the guard, so it is reported rather than skipped.
			AddError(FString::Printf(TEXT("Could not read %s, so it was not checked."), *FilePath));
			continue;
		}

		if (!FileContents.Contains(ForbiddenSymbol))
		{
			continue;
		}

		TArray<FString> Lines;
		FileContents.ParseIntoArrayLines(Lines, /*InCullEmpty=*/false);

		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			const FString& Line = Lines[Index];
			if (!Line.Contains(ForbiddenSymbol))
			{
				continue;
			}

			const FString Trimmed = Line.TrimStart();
			if (IsCommentLine(Trimmed) || Line.Contains(AllowMarker))
			{
				continue;
			}

			// file:line so the report is clickable from the log.
			Violations.Add(FString::Printf(TEXT("%s:%d: %s"), *FilePath, Index + 1, *Line.TrimStartAndEnd()));
		}
	}

	for (const FString& Violation : Violations)
	{
		AddError(Violation);
	}

	return TestEqual(
		FString::Printf(
			TEXT("%s is never referenced outside comments (%d files scanned)"),
			*ForbiddenSymbol, SourceFiles.Num()),
		Violations.Num(), 0);
}

#endif // WITH_DEV_AUTOMATION_TESTS
