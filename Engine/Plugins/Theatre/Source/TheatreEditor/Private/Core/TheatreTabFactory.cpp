#include "TheatreTabFactory.h"
#include "SlateWidgetRegistry.h"
#include "TheatreEditor.h"
#include "TheatreEditor/Public/SHelloWorldTab.h"
#include "Widgets/STheatreTimeline.h"
#include "Widgets/STheatreAssetLibrary.h"
#include "Widgets/STheatreAgentChat.h"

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

	// The Media Panel is deliberately NOT a child of STheatreTimeline any more. It used to be passed
	// in as the MediaControls named slot, which meant collapsing the Timeline drawer took the
	// playback controls out of the layout with it. It is now mounted as its own viewport overlay by
	// FTheatreEditorModule (see MountMediaPanelOverlay), so it survives the drawer collapsing and
	// simply re-anchors above whatever the bottom edge is currently showing.
	FSlateWidgetRegistry::Get().Register(TabId_Timeline, []()
		{
			return SNew(STheatreTimeline);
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