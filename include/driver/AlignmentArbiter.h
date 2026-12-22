// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "AlignmentOwnership.h"
// The host's decision of who owns the poses, from the selected method, the headset's profile, other drivers and what
// the cameras are doing. There is one per vrserver, so its state is global. It has to outlive the host: the DLL-load
// watch uses it until the process exits.
//
// Any thread may call these. The camera engine's worker does, holding the engine's lock, while a pose may hold the
// host's lock and be waiting for the engine's. So nothing here may take the host's lock.
namespace alignment {
void SetMethod(Method);
// The headset changed and its profile isn't here yet: nobody owns the poses, and camera effects stop at once.
void SetProfilePending(bool);
Owner CurrentOwner();
// Whether, and why, another driver owns alignment this session (latched). Upstream SpaceSync wins over a
// standalone QuestLHSync: two drivers rewriting the same poses would fight, so SpaceSwitch yields entirely.
Yield CurrentYield();
bool ExternalLoaded();
// Whether a standalone QuestLHSync was found this session (latched), even if upstream SpaceSync came later and is the
// one CurrentYield names.
bool StandaloneQuestLHSyncLoaded();
// From now on stops the camera effects while another driver's DLL is still loading, before it runs. Call once.
// False if Windows won't tell us about DLL loads.
bool WatchForOtherDrivers();
}
