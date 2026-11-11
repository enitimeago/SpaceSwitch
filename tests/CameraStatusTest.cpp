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
    Check(!reader.Send(QLHS_CMD_RECORD_ON) && view->cmd == QLHS_CMD_PAUSE && view->cmd_seq == 1,
        "rapid Record cannot overwrite outstanding Pause");
    view->updated = 10.25;
    reader.Poll(true);
    Check(reader.CommandPending(), "new publication alone is not consumption acknowledgement");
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
    Check(reader.CommandPending() && !reader.Send(QLHS_CMD_RECORD_ON), "staleness recovery cannot release unconsumed command");

    // The driver's single-slot consumption logic, without an engine or live state.
    int32_t seen = 0;
    auto consume = [&]() {
        const int32_t seq = view->cmd_seq;
        if (seq == seen) return;
        seen = seq;
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&view->seq));
        switch (view->cmd)
        {
        case QLHS_CMD_PAUSE: view->paused = 1; break;
        case QLHS_CMD_RESUME: view->paused = 0; break;
        case QLHS_CMD_RECORD_ON: view->recording = 1; break;
        case QLHS_CMD_RECORD_OFF: view->recording = 0; break;
        }
        view->updated += .25;
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&view->seq));
    };
    // Restore the same target: the previous identity-change test was intentional.
    view->headset[0] = 0;
    consume();
    reader.Poll(true);
    Check(!reader.CommandPending() && view->paused, "Pause effect releases mailbox");
    Check(reader.Send(QLHS_CMD_RECORD_ON), "Record allowed after Pause effect");
    Check(!reader.Send(QLHS_CMD_RESUME), "Resume waits for Record");
    consume();
    reader.Poll(true);
    Check(!reader.CommandPending() && view->paused && view->recording, "Pause and Record both survive");
    Check(reader.Send(QLHS_CMD_RESUME), "Resume after Record acknowledgement");
    consume();
    reader.Poll(true);
    Check(!reader.CommandPending() && !view->paused, "Resume acknowledgement");
    const int32_t completedSeq = view->cmd_seq;
    Check(reader.Send(QLHS_CMD_RESUME) && !reader.CommandPending() && view->cmd_seq == completedSeq,
        "already satisfied toggle does not occupy mailbox");
    QlhsStatus previousTarget = reader.status;
    view->headset[0] = 'C';
    Check(!reader.Send(QLHS_CMD_RECALIBRATE, &previousTarget) && view->cmd_seq == completedSeq,
        "publication rechecks confirmation target with no outstanding command");
    view->headset[0] = 0;

    auto log = [&](const char* message) {
        strcpy_s(view->log[view->nlog++ % 8], message);
        view->updated += .25;
    };
    log("force recalibrate: everything learned about the alignment is dropped, starting over");
    Check(reader.Send(QLHS_CMD_RECALIBRATE), "recalibration published");
    view->updated += .25;
    reader.Poll(true);
    Check(reader.CommandPending(), "old recalibration log is not acknowledgement");
    Check(!reader.Send(QLHS_CMD_RECORD_OFF), "Record cannot overwrite recalibration");
    log("unrelated status message");
    reader.Poll(true);
    Check(reader.CommandPending(), "unrelated log is not acknowledgement");
    log("force recalibrate: everything learned about the alignment is dropped, starting over");
    reader.Poll(true);
    Check(!reader.CommandPending(), "new recalibration completion releases mailbox");
    Check(reader.Send(QLHS_CMD_RECALIBRATE), "second recalibration published");
    log("force recalibrate rejected: headset changed; restart SteamVR");
    reader.Poll(true);
    Check(!reader.CommandPending() && reader.CommandFailed(), "driver rejection is observed as failure");
    view->recording = 0;
    Check(reader.Send(QLHS_CMD_RECORD_ON), "recording request published");
    log("can't open a recording file");
    reader.Poll(true);
    Check(!reader.CommandPending() && reader.CommandFailed(), "recording failure releases consumed command");

    CameraConfirmation dialog;
    dialog.Observe("SteamVR-A", false, false);
    Check(dialog.Begin(reader.status) && dialog.Matches(reader.status), "confirmation opens for A");
    // Camera publication can still describe A and advance after SteamVR switches.
    view->updated += .25;
    reader.Poll(true);
    dialog.Observe("SteamVR-B", false, false);
    Check(!dialog.Matches(reader.status), "independent SteamVR replacement invalidates confirmation");
    dialog.Observe("SteamVR-A", false, false);
    Check(!dialog.Matches(reader.status), "returning to A cannot revive old confirmation");
    Check(dialog.Begin(reader.status), "explicit fresh confirmation can open");
    dialog.Observe("SteamVR-A", false, true);
    Check(!dialog.CanOpen() && !dialog.Matches(reader.status) && !dialog.Begin(reader.status),
        "built-in restart blocks opening and confirming even with unchanged camera identity");
    dialog.Observe("SteamVR-A", true, true);
    Check(dialog.Begin(reader.status) && dialog.Matches(reader.status), "standalone unaffected by built-in restart");
    dialog.Observe("", true, false);
    Check(!dialog.Matches(reader.status), "disconnect invalidates confirmation");
    dialog.Close();
    Check(reader.Send(QLHS_CMD_RECALIBRATE), "recalibration before log overrun");
    log("force recalibrate: everything learned about the alignment is dropped, starting over");
    for (int i = 0; i < 8; ++i) log("later unrelated log entry");
    reader.Poll(true);
    Check(reader.CommandPending() && !reader.Send(QLHS_CMD_RECORD_ON),
        "missed completion remains blocked rather than guessing consumption");
    UnmapViewOfFile(view);
    CloseHandle(mapping);
    reader.Poll(true);
    Check(reader.result == CameraStatus::Result::Unavailable, "reader does not retain dead mapping");
    std::puts("Camera status tests passed");
}
