#include "TheatreTabFactory.h"
#include "SlateWidgetRegistry.h"
#include "TheatreEditor.h"
#include "TheatreEditor/Public/SHelloWorldTab.h"
#include "Widgets/STheatreTimeline.h"
#include "Widgets/STheatreAssetLibrary.h"
#include "Widgets/STheatreAgentChat.h"
#include "Widgets/STheatreMediaPanel.h"

const FName FTheatreTabFactory::TabId_AssetLibrary = FName(TEXT("AssetLibrary"));
const FName FTheatreTabFactory::TabId_Timeline = FName(TEXT("Timeline"));
const FName FTheatreTabFactory::TabId_HelloWorld = FName(TEXT("TheatreTab"));
const FName FTheatreTabFactory::TabId_AnotherExample = FName(TEXT("TheatreAnotherExampleTab"));
const FName FTheatreTabFactory::TabId_AgentChat = FName(TEXT("AgentChat"));


void FTheatreTabFactory::RegisterAll()
{
	FSlateWidgetRegistry::Get().Register(TabId_AssetLibrary, []()
		{
			return SNew(STheatreAssetLibrary);
		});

	FSlateWidgetRegistry::Get().Register(TabId_Timeline, []()
		{
			return SNew(STheatreTimeline)
				.MediaControls()
				[
					// Match the Outliner overlay card width so the two left-edge panels align.
					SNew(STheatreMediaPanel)
					.Width(FTheatreEditorModule::TheatreOutlinerOverlayWidth)
				];
		});

	FSlateWidgetRegistry::Get().Register(TabId_HelloWorld, []()
		{
			return SNew(SHelloWorldTab);
		});
	
	FSlateWidgetRegistry::Get().Register(TabId_AnotherExample, []()
		{
			return SNew(STextBlock)
				.Text(NSLOCTEXT("Theatre", "AnyTabContent", "This is a dynamically spawned Theatre tab."));
		});

	FSlateWidgetRegistry::Get().Register(TabId_AgentChat, []()
		{
			return SNew(STheatreAgentChat);
		});
}


void FTheatreTabFactory::UnregisterAll()
{
	FSlateWidgetRegistry::Get().Unregister(TabId_AssetLibrary);
	FSlateWidgetRegistry::Get().Unregister(TabId_Timeline);
	FSlateWidgetRegistry::Get().Unregister(TabId_HelloWorld);
	FSlateWidgetRegistry::Get().Unregister(TabId_AnotherExample);
	FSlateWidgetRegistry::Get().Unregister(TabId_AgentChat);
}