// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>
#include "CameraConfirmation.h"

// Reopen for each poll: retaining a view would keep a dead driver's mapping alive
// across SteamVR restarts. Never create or initialise the driver's mapping here.
class CameraStatus
{
public:
    explicit CameraStatus(const wchar_t* name = QLHS_SHM_NAME) : name_(name) {}
    enum class Result { Unavailable, Busy, Incompatible, Stale, Ready };
    QlhsStatus status{};
    Result result = Result::Unavailable;
    uint32_t version = 0;
    bool CommandPending() const { return pending_ != QLHS_CMD_NONE; }
    bool CommandFailed() const { return commandFailed_; }

    void Poll(bool force = false)
    {
        const ULONGLONG now = GetTickCount64();
        if (!force && polled_ && now - lastPoll_ < 200) return;
        polled_ = true;
        lastPoll_ = now;
        QlhsStatus next{};
        result = Read(next, FILE_MAP_READ);
        if (result != Result::Ready) return;
        if (!haveUpdate_ || next.updated != lastUpdated_)
        {
            haveUpdate_ = true;
            lastUpdated_ = next.updated;
            changedAt_ = now;
        }
        status = next;
        if (!std::isfinite(next.updated) || now - changedAt_ >= 3000)
            result = Result::Stale;
        if (result == Result::Ready) ObserveCommand(next);
    }

    bool Send(QlhsCmd command, const QlhsStatus* expected = nullptr)
    {
        Poll(true);
        if (result != Result::Ready || CommandPending()) return false;
        // Validate the current mapping again before touching command offsets.
        HANDLE mapping = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name_);
        if (!mapping) return false;
        auto* view = static_cast<QlhsStatus*>(MapViewOfFile(mapping,
            FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(QlhsStatus)));
        QlhsStatus current{};
        bool ok = view && view->magic == QLHS_MAGIC && view->version == QLHS_VERSION
            && Copy(view, current) && current.magic == QLHS_MAGIC
            && current.version == QLHS_VERSION && current.updated == status.updated;
        if (ok && expected)
            ok = SameCameraTarget(current, *expected);
        if (ok)
        {
            commandFailed_ = false;
            // A single-slot mailbox has no consumption counter. Never publish a
            // second command until status establishes the first one's result.
            // Do not publish an already satisfied toggle: its unchanged state
            // could otherwise be mistaken for evidence of consumption.
            if (!EffectObserved(command, current))
            {
                pending_ = command;
                sentFrom_ = current;
                view->cmd = command;
                MemoryBarrier();
                InterlockedIncrement(reinterpret_cast<volatile LONG*>(&view->cmd_seq));
            }
        }
        if (view) UnmapViewOfFile(view);
        CloseHandle(mapping);
        return ok;
    }

private:
    static bool EffectObserved(QlhsCmd command, const QlhsStatus& current)
    {
        switch (command)
        {
        case QLHS_CMD_PAUSE: return current.paused != 0;
        case QLHS_CMD_RESUME: return current.paused == 0;
        case QLHS_CMD_RECORD_ON: return current.recording != 0;
        case QLHS_CMD_RECORD_OFF: return current.recording == 0;
        default: return false;
        }
    }

    void ObserveCommand(const QlhsStatus& current)
    {
        if (!CommandPending() || current.updated <= sentFrom_.updated
            || !SameCameraTarget(current, sentFrom_)) return;
        bool done = EffectObserved(pending_, current);
        // These are upstream protocol-v2 log messages, not UI strings. Limit
        // inspection to entries added after sending; an old completion is no ack.
        const uint32_t added = current.nlog - sentFrom_.nlog;
        if (added < 0x80000000u)
            for (uint32_t i = 0; i < added && i < 8; ++i)
            {
                const auto& line = current.log[(current.nlog - 1 - i) % 8];
                const std::string message(line, strnlen(line, sizeof line));
                if (pending_ == QLHS_CMD_RECALIBRATE && message.find(
                    "force recalibrate: everything learned about the alignment is dropped, starting over") != std::string::npos)
                    done = true;
                if (pending_ == QLHS_CMD_RECORD_ON && message.find("can't open a recording file") != std::string::npos)
                {
                    commandFailed_ = true;
                    done = true;
                }
                if (pending_ == QLHS_CMD_RECALIBRATE && message.find(
                    "force recalibrate rejected: headset changed; restart SteamVR") != std::string::npos)
                {
                    commandFailed_ = true;
                    done = true;
                }
            }
        if (done) pending_ = QLHS_CMD_NONE;
        // No timeout-based release or automatic retry: neither proves consumption,
        // and retrying recalibration could discard alignment a second time.
    }

    static bool Copy(const QlhsStatus* view, QlhsStatus& out)
    {
        for (int attempt = 0; attempt < 16; ++attempt)
        {
            const int32_t seq = view->seq;
            if (seq & 1) continue;
            MemoryBarrier();
            // Commands are a separate writer and are not part of this seqlock.
            std::memcpy(&out, view, offsetof(QlhsStatus, cmd_seq));
            MemoryBarrier();
            if (seq == view->seq) return true;
        }
        return false;
    }

    Result Read(QlhsStatus& out, DWORD access)
    {
        HANDLE mapping = OpenFileMappingW(access, FALSE, name_);
        if (!mapping) return Result::Unavailable;
        // Only the common identity prefix is read until its version is known.
        struct Identity { uint32_t magic, version; volatile int32_t seq; };
        auto* identity = static_cast<const Identity*>(MapViewOfFile(mapping,
            access, 0, 0, sizeof(Identity)));
        Result readResult = Result::Unavailable;
        bool known = false;
        if (identity)
        {
            readResult = Result::Busy;
            for (int attempt = 0; attempt < 16; ++attempt)
            {
                const int32_t seq = identity->seq;
                if (seq & 1) continue;
                MemoryBarrier();
                const uint32_t magic = identity->magic, v = identity->version;
                MemoryBarrier();
                if (seq != identity->seq) continue;
                version = v;
                readResult = magic != QLHS_MAGIC ? Result::Unavailable
                    : v != QLHS_VERSION ? Result::Incompatible : Result::Ready;
                known = readResult == Result::Ready;
                break;
            }
            UnmapViewOfFile(identity);
        }
        if (known)
        {
            auto* view = static_cast<const QlhsStatus*>(MapViewOfFile(mapping,
                access, 0, 0, sizeof(QlhsStatus)));
            readResult = !view ? Result::Unavailable : !Copy(view, out) ? Result::Busy
                : out.magic != QLHS_MAGIC ? Result::Unavailable
                : out.version != QLHS_VERSION ? Result::Incompatible : Result::Ready;
            if (view) UnmapViewOfFile(view);
            if (readResult == Result::Incompatible) version = out.version;
        }
        CloseHandle(mapping);
        return readResult;
    }

    bool polled_ = false, haveUpdate_ = false;
    const wchar_t* name_;
    double lastUpdated_ = 0;
    ULONGLONG lastPoll_ = 0, changedAt_ = 0;
    QlhsCmd pending_ = QLHS_CMD_NONE;
    QlhsStatus sentFrom_{};
    bool commandFailed_ = false;
};
