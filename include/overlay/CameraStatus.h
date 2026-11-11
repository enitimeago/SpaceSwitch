// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cmath>
#include <cstddef>
#include <cstring>
#include "../../3rdparty/QuestLHSync/src/common/qlhs_status.h"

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
    }

    bool Send(QlhsCmd command, const QlhsStatus* expected = nullptr)
    {
        Poll(true);
        if (result != Result::Ready) return false;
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
            ok = current.updated >= expected->updated
                && std::strncmp(current.hmd, expected->hmd, sizeof current.hmd) == 0
                && std::strncmp(current.hmd_system, expected->hmd_system, sizeof current.hmd_system) == 0
                && std::strncmp(current.headset, expected->headset, sizeof current.headset) == 0
                && std::strncmp(current.headset_addr, expected->headset_addr, sizeof current.headset_addr) == 0;
        if (ok)
        {
            view->cmd = command;
            MemoryBarrier();
            InterlockedIncrement(reinterpret_cast<volatile LONG*>(&view->cmd_seq));
        }
        if (view) UnmapViewOfFile(view);
        CloseHandle(mapping);
        return ok;
    }

private:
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
};
