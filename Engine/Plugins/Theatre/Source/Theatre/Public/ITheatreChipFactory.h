// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"

class SWidget;
struct FSlateBrush;

/**
 * CHIP FACTORY BUS (plugin -> launcher contract, the MIRROR of ITheatreViewportService).
 *
 * The launcher's chip dock owns chip layout + toggle/mode wiring, but the studio wants the chip
 * BUTTONS to be the plugin's STheatreIconButton (styling/behaviour parity). That widget lives in
 * the TheatreSlateStyle plugin DLL, which the launcher must NOT statically link (its binary is in
 * the plugin Binaries dir, not beside Theatre.exe - a link-time import fails the OS loader). So,
 * exactly like the viewport service but in the opposite direction, we broker through
 * IModularFeatures (Core): the PLUGIN implements this factory and registers it; the LAUNCHER's
 * chip dock queries it and asks it to build each chip button. The launcher supplies the label,
 * icon, a POLLED IsActive attribute (so a mode chip stays highlighted when the state changes by
 * another route, e.g. a W/E/R keypress) and a click delegate; the plugin returns a widget built
 * from STheatreIconButton. No static link either way.
 */
class ITheatreChipFactory : public IModularFeature
{
public:
	static FName GetFeatureName()
	{
		static const FName Name(TEXT("TheatreChipFactory"));
		return Name;
	}

	virtual ~ITheatreChipFactory() = default;

	/**
	 * Build a chip button styled as the studio STheatreIconButton.
	 * @param Label      chip text.
	 * @param Icon       optional icon brush (owned by the caller/style; must outlive the widget).
	 * @param IsActive   polled each paint; when true the chip shows its active (accent) look.
	 * @param OnClicked  fired on click.
	 * @param Width,Height  chip size in Slate units.
	 */
	virtual TSharedRef<SWidget> MakeChip(
		const FText& Label,
		const FSlateBrush* Icon,
		const TAttribute<bool>& IsActive,
		const FSimpleDelegate& OnClicked,
		float Width,
		float Height) const = 0;

	/**
	 * Build a DRAWER TAB - the collapsed-state affordance for a panel that slides in from a window
	 * edge. Same bus rationale as MakeChip (studio styling lives in the plugin), but different
	 * chrome: the tab is flush against its window edge, so it is rounded ONLY on the two corners
	 * facing into the interior and reads as cut off by the edge itself.
	 *
	 * There is no IsActive attribute: a drawer tab only ever renders in the CLOSED state (the chip
	 * dock removes it while the panel is open), so it has no active look to poll for.
	 *
	 * @param Hint       full tab text, e.g. "Click here or press 3 to expand the asset library".
	 * @param Icon       optional leading icon brush (owned by the caller/style; must outlive the widget).
	 * @param OnClicked  fired on click (opens the panel).
	 * @param Width      tab width; <= 0 auto-sizes to the hint text.
	 * @param Height     tab height.
	 * @param Edge       which window edge the tab is flush against, as a uint8 cast of
	 *                   ETheatreDockEdge. Passed as uint8 so this header stays independent of
	 *                   ITheatreViewportService.h (the two buses are deliberately uncoupled);
	 *                   the implementer maps it back to decide which corner pair to round.
	 */
	virtual TSharedRef<SWidget> MakeDrawerTab(
		const FText& Hint,
		const FSlateBrush* Icon,
		const FSimpleDelegate& OnClicked,
		float Width,
		float Height,
		uint8 Edge) const = 0;
};

/** Fetch the plugin-provided chip factory, or nullptr if none is registered. Inline + stateless. */
inline ITheatreChipFactory* GetTheatreChipFactory()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	const FName FeatureName = ITheatreChipFactory::GetFeatureName();
	if (ModularFeatures.IsModularFeatureAvailable(FeatureName))
	{
		return &ModularFeatures.GetModularFeature<ITheatreChipFactory>(FeatureName);
	}
	return nullptr;
}
