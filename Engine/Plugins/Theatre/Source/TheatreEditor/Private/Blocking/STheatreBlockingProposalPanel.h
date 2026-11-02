// Copyright Mihira Visual Labs Pvt Ltd.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SBox;

/**
 * The Blocking tray's proposal strip (BA3b, doc 80b section 8 items 3 and 5-7): the open proposal's change list, the
 * ghost path's predicted times, the blockers, and Accept / Reject. Collapsed while the shot has no open proposal.
 *
 * It is a pure view of UTheatreBlockingProposalService (Theatre module): it never calls Python or reads USD. Accept is
 * enabled only when the service's view says accept_ready, and clicking it accepts the revision the view shows.
 *
 * It also holds the service's OBSERVING reference: ghosts, path lines and proposal reads exist only while this widget
 * does, i.e. only while the Blocking tray is mounted.
 */
class STheatreBlockingProposalPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STheatreBlockingProposalPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~STheatreBlockingProposalPanel() override;

private:
	void Rebuild();

	TSharedPtr<SBox> Host;
	FDelegateHandle ViewChangedHandle;
	bool bObserving = false;
};
