// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <memory>
#include <string>

// The Camera tab while the driver runs LHSync: its app's Status, Details and Settings pages, drawn with SpaceSwitch's
// widgets. LHSync's own code supplies the connection, the status and the English texts. QuestLHSync's tab is
// UserInterface::RenderCamera, which this shares nothing with, so that it can be dropped along with that engine.
class LHSyncTab
{
public:
	explicit LHSyncTab(const std::string& endpoint);
	~LHSyncTab();
	LHSyncTab(const LHSyncTab&) = delete;
	LHSyncTab& operator=(const LHSyncTab&) = delete;

	// Every frame, whichever tab is shown, and regularly while none are drawn: takes in what arrived since the last one.
	void Poll(bool driverConnected);
	// LHSync answers, or did and has gone quiet while the driver is still there.
	bool InUse() const;
	// notApplied: Lighthouse calibration is selected, so the alignment isn't used.
	void Render(float width, bool notApplied);

	enum class Page { Status, Details, Settings };
	void Show(Page page);

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};
