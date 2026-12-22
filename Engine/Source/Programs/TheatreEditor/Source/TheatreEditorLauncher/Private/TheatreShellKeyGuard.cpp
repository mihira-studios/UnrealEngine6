// Copyright Epic Games, Inc. All Rights Reserved.

#include "TheatreShellKeyGuard.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

DEFINE_LOG_CATEGORY_STATIC(LogTheatreKeyGuard, Log, All);

namespace TheatreShellKeyGuard
{
	FName GetMainFrameContextName()
	{
		// FMainFrameCommands: TCommands<...>(TEXT("MainFrame"), ...) in MainFrameActions.cpp.
		return FName(TEXT("MainFrame"));
	}

	const TArray<FName>& GetBlockedCommandNames()
	{
		// UI_COMMAND(SaveAll, ...) and UI_COMMAND(ChooseFilesToSave, ...): the command name is the macro's first token.
		static const TArray<FName> Names = { FName(TEXT("SaveAll")), FName(TEXT("ChooseFilesToSave")) };
		return Names;
	}

	int32 UnmapBlockedCommands(FUICommandList& List, TFunctionRef<TSharedPtr<const FUICommandInfo>(FName)> LookupCommand)
	{
		int32 NumUnmapped = 0;
		for (const FName& Name : GetBlockedCommandNames())
		{
			const TSharedPtr<const FUICommandInfo> Command = LookupCommand(Name);
			if (Command.IsValid() && List.GetActionForCommand(Command) != nullptr)
			{
				List.UnmapAction(Command);
				++NumUnmapped;
			}
		}
		return NumUnmapped;
	}

	int32 Apply()
	{
		// GetModulePtr does not load; MainFrame is loaded by the engine, not by us.
		IMainFrameModule* MainFrame = FModuleManager::GetModulePtr<IMainFrameModule>(TEXT("MainFrame"));
		if (!MainFrame)
		{
			return INDEX_NONE;
		}

		const FName Context = GetMainFrameContextName();
		const int32 NumUnmapped = UnmapBlockedCommands(
			*MainFrame->GetMainFrameCommandBindings(),
			[Context](FName CommandName) -> TSharedPtr<const FUICommandInfo>
			{
				return FInputBindingManager::Get().FindCommandInContext(Context, CommandName);
			});

		if (NumUnmapped > 0)
		{
			UE_LOG(LogTheatreKeyGuard, Display,
				TEXT("[keyguard] Unmapped %d MainFrame save command(s) from the global action list: Ctrl+Shift+S (Save All) and Ctrl+Alt+Shift+S (Choose Files to Save) no longer reach a save flow. The unhandled-key handler itself is untouched (Undo / Redo / play-world / widget reflector keep working)."),
				NumUnmapped);
		}
		return NumUnmapped;
	}
}

#if !UE_BUILD_SHIPPING
namespace TheatreShellKeyProbe
{
	const TCHAR* ReachabilityText(bool bReachable)
	{
		return bReachable ? TEXT("REACHABLE") : TEXT("BLOCKED");
	}

	void LogChord(const FInputChord& Chord, const TCHAR* Label)
	{
		IMainFrameModule* MainFrame = FModuleManager::GetModulePtr<IMainFrameModule>(TEXT("MainFrame"));
		if (!MainFrame)
		{
			UE_LOG(LogTheatreKeyGuard, Display, TEXT("[keyguard] probe chord %s: MainFrame not loaded (no handler, nothing reachable)."), Label);
			return;
		}

		const TSharedPtr<FUICommandInfo> Command = FInputBindingManager::Get().FindCommandInContext(
			TheatreShellKeyGuard::GetMainFrameContextName(), Chord, /*bCheckDefault*/ true);
		if (!Command.IsValid())
		{
			UE_LOG(LogTheatreKeyGuard, Display, TEXT("[keyguard] probe chord %s: no MainFrame command owns it (BLOCKED)."), Label);
			return;
		}

		// GetActionForCommand only LOOKS UP the action; nothing executes, so no dialog can open.
		const bool bMapped = MainFrame->GetMainFrameCommandBindings()->GetActionForCommand(Command) != nullptr;
		UE_LOG(LogTheatreKeyGuard, Display, TEXT("[keyguard] probe chord %s -> command '%s': %s (action %s in the MainFrame list)."),
			Label, *Command->GetCommandName().ToString(), ReachabilityText(bMapped), bMapped ? TEXT("MAPPED") : TEXT("UNMAPPED"));
	}

	/**
	 * Theatre.Shell.KeyProbe [chords|widgetreflector]
	 *   chords          - report whether the two save chords still map to an action (lookup only, never executes).
	 *   widgetreflector - feed a synthetic Ctrl+Shift+W through FSlateApplication::ProcessKeyDownEvent, which reaches the
	 *                     SAME unhandled-key handler as the save chords but is harmless (non-modal), report whether it was
	 *                     consumed / the tab appeared, and close the tab at once. It is the "handler still alive" control.
	 * In-process only: no global input, no focus change.
	 */
	void RunKeyProbe(const TArray<FString>& Args)
	{
		const FString Mode = Args.Num() > 0 ? Args[0].ToLower() : TEXT("chords");

		if (Mode == TEXT("chords"))
		{
			LogChord(FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::S), TEXT("Ctrl+Shift+S"));
			LogChord(FInputChord(EModifierKey::Control | EModifierKey::Alt | EModifierKey::Shift, EKeys::S), TEXT("Ctrl+Alt+Shift+S"));
			return;
		}

		if (Mode == TEXT("widgetreflector"))
		{
			const FTabId ReflectorTabId(FName(TEXT("WidgetReflector")));
			const bool bOpenBefore = FGlobalTabmanager::Get()->FindExistingLiveTab(ReflectorTabId).IsValid();

			const FModifierKeysState Mods(/*LShift*/ true, /*RShift*/ false, /*LCtrl*/ true, /*RCtrl*/ false,
				/*LAlt*/ false, /*RAlt*/ false, /*LCmd*/ false, /*RCmd*/ false, /*CapsLock*/ false);
			const FKeyEvent KeyEvent(EKeys::W, Mods, /*UserIndex*/ 0, /*bIsRepeat*/ false, /*CharacterCode*/ 'W', /*KeyCode*/ 'W');
			const bool bHandled = FSlateApplication::Get().ProcessKeyDownEvent(KeyEvent);

			const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(ReflectorTabId);
			const bool bOpenAfter = Tab.IsValid();
			UE_LOG(LogTheatreKeyGuard, Display,
				TEXT("[keyguard] probe Ctrl+Shift+W: ProcessKeyDownEvent handled=%d, reflector tab before=%d after=%d (handled/after=1 means the unhandled-key handler is alive)."),
				bHandled ? 1 : 0, bOpenBefore ? 1 : 0, bOpenAfter ? 1 : 0);

			if (Tab.IsValid() && !bOpenBefore)
			{
				Tab->RequestCloseTab(); // never leave the probe's window up
			}
			return;
		}

		UE_LOG(LogTheatreKeyGuard, Warning, TEXT("[keyguard] Usage: Theatre.Shell.KeyProbe [chords|widgetreflector]"));
	}

	FAutoConsoleCommand GTheatreShellKeyProbe(
		TEXT("Theatre.Shell.KeyProbe"),
		TEXT("Theatre.exe only. 'chords' reports whether Ctrl+Shift+S / Ctrl+Alt+Shift+S still reach a MainFrame action (lookup only). 'widgetreflector' sends an in-process Ctrl+Shift+W (harmless control) through the unhandled-key handler and closes the tab."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunKeyProbe));
}
#endif // !UE_BUILD_SHIPPING
