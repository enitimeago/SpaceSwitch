// SPDX-License-Identifier: AGPL-3.0-only
#include "CameraStatus.h"
#include <cstdio>
#include <cstdlib>

static void Check(bool ok, const char* what)
{
    if (!ok) { std::fprintf(stderr, "%s\n", what); std::exit(1); }
}

int main()
{
    wchar_t name[100];
    swprintf_s(name, L"Local\\SpaceSyncCameraTest-%lu", GetCurrentProcessId());
    CameraStatus reader(name);
    reader.Poll(true);
    Check(reader.result == CameraStatus::Result::Unavailable, "missing mapping");
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
        0, sizeof(QlhsStatus), name);
    Check(mapping != nullptr, "create synthetic mapping");
    auto* view = static_cast<QlhsStatus*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(QlhsStatus)));
    Check(view != nullptr, "map synthetic status");
    view->magic = QLHS_MAGIC;
    view->version = QLHS_VERSION;
    view->updated = 10;
    view->state = QLHS_LOCKED;
    view->yaw_deg = 42;
    reader.Poll(true);
    Check(reader.result == CameraStatus::Result::Ready && reader.status.yaw_deg == 42, "valid snapshot");
    view->seq = 1;
    view->yaw_deg = 99;
    reader.Poll(true);
    Check(reader.result == CameraStatus::Result::Busy && reader.status.yaw_deg == 42, "odd sequence rejected");
    Check(!reader.Send(QLHS_CMD_PAUSE) && view->cmd_seq == 0, "busy commands rejected");
    view->seq = 2;
    view->version = QLHS_VERSION + 1;
    reader.Poll(true);
    Check(reader.result == CameraStatus::Result::Incompatible && reader.version == QLHS_VERSION + 1, "unknown version");
    Check(!reader.Send(QLHS_CMD_RECALIBRATE) && view->cmd_seq == 0, "unknown version cannot command");
    view->version = QLHS_VERSION;
    Check(reader.Send(QLHS_CMD_PAUSE) && view->cmd == QLHS_CMD_PAUSE && view->cmd_seq == 1, "command publication");
    QlhsStatus confirmed = reader.status;
    view->headset[0] = 'B';
    Check(!reader.Send(QLHS_CMD_RECALIBRATE, &confirmed) && view->cmd_seq == 1, "changed confirmation target rejected");
    Sleep(3100);
    reader.Poll(true);
    Check(reader.result == CameraStatus::Result::Stale, "unchanged driver clock is stale");
    Check(!reader.Send(QLHS_CMD_RESUME) && view->cmd_seq == 1, "stale commands rejected");
    view->updated = 11;
    reader.Poll(true);
    Check(reader.result == CameraStatus::Result::Ready, "clock advance recovers");
    UnmapViewOfFile(view);
    CloseHandle(mapping);
    reader.Poll(true);
    Check(reader.result == CameraStatus::Result::Unavailable, "reader does not retain dead mapping");
    std::puts("Camera status tests passed");
}
