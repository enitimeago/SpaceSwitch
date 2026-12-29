// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstring>
#include <string>
#include "../../3rdparty/QuestLHSync/src/common/qlhs_status.h"

inline bool SameCameraTarget(const QlhsStatus& current, const QlhsStatus& expected)
{
    return current.updated >= expected.updated
        && std::strncmp(current.hmd, expected.hmd, sizeof current.hmd) == 0
        && std::strncmp(current.hmd_system, expected.hmd_system, sizeof current.hmd_system) == 0
        && std::strncmp(current.headset, expected.headset, sizeof current.headset) == 0
        && std::strncmp(current.headset_addr, expected.headset_addr, sizeof current.headset_addr) == 0;
}

// SteamVR's identity is independent of the camera worker, which can keep A's
// identity after SteamVR replaces A with B. Observe on every UI frame, in all tabs, and
// regularly while the UI isn't drawn.
class CameraConfirmation
{
public:
    void Observe(const std::string& connectedSerial, bool external, bool restartRequired)
    {
        if (open_ && (connectedSerial != serial_ || external != external_
            || (!external && restartRequired))) invalid_ = true;
        serial_ = connectedSerial;
        external_ = external;
        restartRequired_ = restartRequired;
    }

    bool CanOpen() const { return !serial_.empty() && (external_ || !restartRequired_); }
    bool Begin(const QlhsStatus& status)
    {
        if (!CanOpen()) return false;
        target = status;
        open_ = true;
        invalid_ = false;
        return true;
    }
    bool Matches(const QlhsStatus& status) const
    {
        return open_ && !invalid_ && CanOpen() && SameCameraTarget(status, target);
    }
    void Close() { open_ = false; }
    QlhsStatus target{};

private:
    std::string serial_;
    bool external_ = false, restartRequired_ = false, open_ = false, invalid_ = false;
};
