// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#include "IPCClient.h"

#include <cstddef>
#include <string>
#include <stdexcept>

static std::string LastErrorString(DWORD lastError)
{
	LPSTR buffer = nullptr;
	size_t size = FormatMessageA(
		FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
		NULL, lastError, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPSTR)&buffer, 0, NULL
	);

	std::string message(buffer, size);
	LocalFree(buffer);
	return message;
}

IPCClient::~IPCClient()
{
	if (pipe && pipe != INVALID_HANDLE_VALUE)
		CloseHandle(pipe);
}

void IPCClient::Connect()
{
	const int maxAttempts = 3;
	DWORD delayMs = 2000;

	for (int attempt = 1; attempt <= maxAttempts; ++attempt)
	{
		try
		{
			ConnectInternal();
			return;
		}
		catch (const std::runtime_error& e)
		{
			if (pipe && pipe != INVALID_HANDLE_VALUE)
				CloseHandle(pipe);
			pipe = INVALID_HANDLE_VALUE;

			if (attempt >= 3)
				throw;

			fprintf(stderr, "IPC connect failed (attempt %d/3), retrying in %lums: %s\n", attempt, delayMs, e.what());
			Sleep(delayMs);
			delayMs *= 2;
		}
	}
}

bool IPCClient::TryConnect()
{
	try
	{
		ConnectInternal(100);
		mismatch = Mismatch::None;
		mismatchMessage.clear();
		return true;
	}
	catch (const MismatchError& e)
	{
		mismatch = e.kind;
		mismatchMessage = e.what();
		Disconnect();
		return false;
	}
	catch (const std::runtime_error&)
	{
		mismatch = Mismatch::None;
		mismatchMessage.clear();
		Disconnect();
		return false;
	}
}

void IPCClient::Disconnect()
{
	if (pipe && pipe != INVALID_HANDLE_VALUE)
		CloseHandle(pipe);
	pipe = INVALID_HANDLE_VALUE;
}

protocol::Response IPCClient::SendBlocking(const protocol::Request &request)
{
	if (!IsConnected())
		return protocol::Response(protocol::ResponseInvalid);
	try
	{
		Send(request);
		return Receive();
	}
	catch (const std::runtime_error&)
	{
		Disconnect();
		return protocol::Response(protocol::ResponseInvalid);
	}
}

void IPCClient::Send(const protocol::Request &request, DWORD size)
{
	DWORD bytesWritten;
	BOOL success = WriteFile(pipe, &request, size, &bytesWritten, 0);
	if (!success)
	{
		throw std::runtime_error("Error writing IPC request. Error: " + LastErrorString(GetLastError()));
	}
}

DWORD IPCClient::ReceiveAny(protocol::Response &response, bool &moreData)
{
	DWORD bytesRead = 0;
	BOOL success = ReadFile(pipe, &response, sizeof response, &bytesRead, 0);
	moreData = false;
	if (!success)
	{
		DWORD lastError = GetLastError();
		if (lastError != ERROR_MORE_DATA)
		{
			throw std::runtime_error("Error reading IPC response. Error: " + LastErrorString(lastError));
		}
		moreData = true;
	}
	return bytesRead;
}

protocol::Response IPCClient::Receive()
{
	protocol::Response response(protocol::ResponseInvalid);
	bool moreData;
	DWORD bytesRead = ReceiveAny(response, moreData);

	// A longer message would leave its rest in the pipe, to be misread as the next response.
	if (moreData || bytesRead != sizeof response)
	{
		throw std::runtime_error("Invalid IPC response with size " + std::to_string(bytesRead) + (moreData ? "+" : ""));
	}

	return response;
}

void IPCClient::ConnectInternal(DWORD waitMs)
{
	WaitNamedPipeA(pipeName.c_str(), waitMs);
	pipe = CreateFileA(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
	if (pipe == INVALID_HANDLE_VALUE)
	{
		throw std::runtime_error(BRAND_NAME " driver unavailable. Make sure SteamVR is running and the " BRAND_NAME " add-on is enabled in SteamVR settings.");
	}

	DWORD mode = PIPE_READMODE_MESSAGE;
	if (!SetNamedPipeHandleState(pipe, &mode, 0, 0))
	{
		throw std::runtime_error("Couldn't set pipe mode. Error: " + LastErrorString(GetLastError()));
	}

	// The driver may be from another protocol version (SpaceSwitch updated while vrserver still runs the old
	// driver), with a larger or smaller Request and Response than ours. A full-size request would make a
	// driver with a smaller Request drop the pipe, and a short reply would fail the size check, both before
	// the version check below could explain the problem. So send only the type, which every driver's
	// handshake handler needs, and read the version from any reply that carries it (Protocol.h pins where).
	const protocol::Request handshake(protocol::RequestHandshake);
	Send(handshake, sizeof handshake.type);
	protocol::Response response(protocol::ResponseInvalid);
	bool moreData;
	DWORD bytesRead = ReceiveAny(response, moreData);

	if (bytesRead < offsetof(protocol::Response, protocol) + sizeof(protocol::Protocol))
	{
		throw std::runtime_error("Invalid IPC response with size " + std::to_string(bytesRead));
	}

	if (response.type != protocol::ResponseHandshake)
	{
		throw std::runtime_error("Unexpected IPC handshake response type " + std::to_string(response.type));
	}

	// Usually SpaceSwitch was updated while SteamVR kept running the old driver, so restarting SteamVR is
	// the first thing to try.
	if (response.protocol.version != protocol::Version)
	{
		throw MismatchError(Mismatch::Version,
			"The running " BRAND_NAME " driver speaks protocol " + std::to_string(response.protocol.version) +
			" and this overlay protocol " + std::to_string(protocol::Version) +
			". Restart SteamVR to load the installed driver; if that doesn't help, reinstall " BRAND_NAME "."
		);
	}

	// Same version must mean the same layout. A mismatch here is a build whose protocol changed without a
	// Version bump; using it would misread every later response.
	if (moreData || bytesRead != sizeof response)
	{
		throw MismatchError(Mismatch::Layout,
			"The " BRAND_NAME " driver and overlay both report protocol version " + std::to_string(protocol::Version) +
			" but disagree on its layout (driver response " + std::to_string(bytesRead) + (moreData ? "+" : "") +
			" bytes, expected " + std::to_string(sizeof response) + "). Install matching builds and restart SteamVR."
		);
	}
}
