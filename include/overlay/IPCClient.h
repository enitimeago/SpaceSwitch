// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <Windows.h>

#include "Protocol.h"

class IPCClient
{
public:
	~IPCClient();

	void Connect();
	bool TryConnect();
	bool IsConnected() const { return pipe && pipe != INVALID_HANDLE_VALUE; }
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

	HANDLE pipe = INVALID_HANDLE_VALUE;
};