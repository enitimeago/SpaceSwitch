// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <Windows.h>

#include <stdexcept>
#include <string>
#include <utility>

#include "Protocol.h"

class IPCClient
{
public:
	// Why a driver that answered the handshake can't be used: it speaks another protocol version, or the same
	// version with a different layout (a protocol change without a Version bump).
	enum class Mismatch { None, Version, Layout };

	struct MismatchError : std::runtime_error
	{
		Mismatch kind;
		MismatchError(Mismatch kind, const std::string &message) : std::runtime_error(message), kind(kind) { }
	};

	// pipeName is the driver's pipe; tests pass their own so they never meet a running SteamVR.
	explicit IPCClient(std::string pipeName = SPACESYNC_PIPE_NAME) : pipeName(std::move(pipeName)) { }
	~IPCClient();

	void Connect();
	// One attempt. On failure, LastMismatch()/LastMismatchMessage() say whether a driver answered but didn't
	// match; both are cleared by a successful connection or by finding no driver at all.
	bool TryConnect();
	bool IsConnected() const { return pipe && pipe != INVALID_HANDLE_VALUE; }
	Mismatch LastMismatch() const { return mismatch; }
	const std::string &LastMismatchMessage() const { return mismatchMessage; }
	protocol::Response SendBlocking(const protocol::Request &request);

	// size defaults to the whole message. The handshake sends less, see ConnectInternal.
	void Send(const protocol::Request &request, DWORD size = sizeof(protocol::Request));
	// Accepts exactly one whole Response message; anything shorter or longer throws.
	protocol::Response Receive();

private:
	void ConnectInternal(DWORD waitMs = 1000);
	void Disconnect();
	// Reads one message into response, whatever its size. Returns the bytes read; moreData is true when the
	// message was larger than a Response and the rest is still unread.
	DWORD ReceiveAny(protocol::Response &response, bool &moreData);

	std::string pipeName;
	HANDLE pipe = INVALID_HANDLE_VALUE;
	Mismatch mismatch = Mismatch::None;
	std::string mismatchMessage;
};