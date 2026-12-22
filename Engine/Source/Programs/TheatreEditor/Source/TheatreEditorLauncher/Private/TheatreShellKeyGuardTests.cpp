// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "InputCoreTypes.h"
#include "TheatreShellKeyGuard.h"

// Pure part of TheatreShellKeyGuard: UnmapBlockedCommands only touches the command list it is handed and the lookup it is
// handed, so it is checked against a private binding context + list, never MainFrame's real ones. Runs inside Theatre.exe
// ("Automation RunTests Theatre.Shell.KeyGuard" through the unattended runner); the launcher is not part of UnrealEditor-Cmd.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTheatreShellKeyGuardUnmapTest, "Theatre.Shell.KeyGuard.Unmap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FTheatreShellKeyGuardUnmapTest::RunTest(const FString& Parameters)
{
	const FName ContextName(TEXT("TheatreShellKeyGuardTestContext"));
	TSharedRef<FBindingContext> Context = MakeShared<FBindingContext>(ContextName, FText::GetEmpty(), NAME_None, FName(TEXT("EditorStyle")));

	TSharedPtr<FUICommandInfo> SaveAll;
	TSharedPtr<FUICommandInfo> ChooseFiles;
	TSharedPtr<FUICommandInfo> Bystander;
	FUICommandInfo::MakeCommandInfo(Context, SaveAll, TEXT("SaveAll"), FText::FromString(TEXT("Test command")), FText::GetEmpty(), FSlateIcon(),
		EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::S));
	FUICommandInfo::MakeCommandInfo(Context, ChooseFiles, TEXT("ChooseFilesToSave"), FText::FromString(TEXT("Test command")), FText::GetEmpty(), FSlateIcon(),
		EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::S));
	FUICommandInfo::MakeCommandInfo(Context, Bystander, TEXT("OpenWidgetReflector"), FText::FromString(TEXT("Test command")), FText::GetEmpty(), FSlateIcon(),
		EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::W));

	TSharedRef<FUICommandList> List = MakeShared<FUICommandList>();
	List->MapAction(SaveAll, FExecuteAction());
	List->MapAction(ChooseFiles, FExecuteAction());
	List->MapAction(Bystander, FExecuteAction());

	auto Lookup = [&](FName Name) -> TSharedPtr<const FUICommandInfo>
	{
		return FInputBindingManager::Get().FindCommandInContext(ContextName, Name);
	};

	TestTrue(TEXT("both blocked commands start mapped"), List->GetActionForCommand(SaveAll) && List->GetActionForCommand(ChooseFiles));
	TestEqual(TEXT("first pass unmaps exactly the two blocked commands"), TheatreShellKeyGuard::UnmapBlockedCommands(*List, Lookup), 2);
	TestNull(TEXT("Save All is gone from the list"), List->GetActionForCommand(SaveAll));
	TestNull(TEXT("Choose Files to Save is gone from the list"), List->GetActionForCommand(ChooseFiles));
	TestNotNull(TEXT("an unrelated command (widget reflector) is untouched"), List->GetActionForCommand(Bystander));
	TestEqual(TEXT("second pass is a no-op (idempotent)"), TheatreShellKeyGuard::UnmapBlockedCommands(*List, Lookup), 0);

	// A lookup that finds nothing (command not registered) must not unmap or crash.
	TestEqual(TEXT("unresolvable names unmap nothing"),
		TheatreShellKeyGuard::UnmapBlockedCommands(*List, [](FName) { return TSharedPtr<const FUICommandInfo>(); }), 0);

	TestEqual(TEXT("exactly the two documented command names are blocked"), TheatreShellKeyGuard::GetBlockedCommandNames().Num(), 2);
	TestTrue(TEXT("blocked set names SaveAll"), TheatreShellKeyGuard::GetBlockedCommandNames().Contains(FName(TEXT("SaveAll"))));
	TestTrue(TEXT("blocked set names ChooseFilesToSave"), TheatreShellKeyGuard::GetBlockedCommandNames().Contains(FName(TEXT("ChooseFilesToSave"))));

	FInputBindingManager::Get().RemoveContextByName(ContextName);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
