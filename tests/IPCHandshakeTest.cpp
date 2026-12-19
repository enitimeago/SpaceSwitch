// SPDX-License-Identifier: AGPL-3.0-only
// IPCClient against fake drivers on a private pipe: drivers from other protocol versions (larger or smaller
// Request and Response) must be reported as a version mismatch, same-version drivers with another layout as a
// layout mismatch, and neither may connect. Goes through TryConnect, the path the overlay uses.
#include "IPCClient.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string& what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
	if (!ok) ++failures;
}

struct FakeDriver
{
	const char* name;
	DWORD requestBuffer;   // the driver's sizeof(Request)
	DWORD handshakeReply;  // the driver's sizeof(Response)
	uint32_t version;
	DWORD statusReply;     // after the handshake, answer one request with this many bytes; 0: don't
};

// Serves one connection like a driver of that version: reads into a requestBuffer-sized buffer and replies with
// whole messages of the driver's sizes. It drops the pipe on any read error, ERROR_MORE_DATA included, so an
// overlay sending more than that driver's Request fails here. Real drivers differ there (DriverIPCTest.cpp).
static void Serve(const std::string& pipeName, const FakeDriver& d, HANDLE ready)
{
	HANDLE pipe = CreateNamedPipeA(pipeName.c_str(), PIPE_ACCESS_DUPLEX,
		PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 1, 4096, 4096, 1000, nullptr);
	SetEvent(ready);
	if (pipe == INVALID_HANDLE_VALUE) return;
	ConnectNamedPipe(pipe, nullptr);
	auto reply = [&](protocol::ResponseType type, DWORD size) {
		std::vector<char> bytes(size, 0);
		std::memcpy(bytes.data(), &type, sizeof type);
		std::memcpy(bytes.data() + offsetof(protocol::Response, protocol), &d.version, sizeof d.version);
		DWORD written = 0;
		WriteFile(pipe, bytes.data(), size, &written, nullptr);
	};
	std::vector<char> request(d.requestBuffer);
	DWORD read = 0;
	if (ReadFile(pipe, request.data(), d.requestBuffer, &read, nullptr))
	{
		reply(protocol::ResponseHandshake, d.handshakeReply);
		if (d.statusReply && ReadFile(pipe, request.data(), d.requestBuffer, &read, nullptr))
			reply(protocol::ResponseStatus, d.statusReply);
		while (ReadFile(pipe, request.data(), d.requestBuffer, &read, nullptr)) { } // until the client closes
	}
	CloseHandle(pipe);
}

static std::string Describe(IPCClient::Mismatch m)
{
	return m == IPCClient::Mismatch::Version ? "version" : m == IPCClient::Mismatch::Layout ? "layout" : "none";
}

int main()
{
	const std::string pipeName = "\\\\.\\pipe\\SpaceSwitchHandshakeTest-" + std::to_string(GetCurrentProcessId());
	const DWORD req = sizeof(protocol::Request), resp = sizeof(protocol::Response);
	const DWORD minimal = offsetof(protocol::Response, protocol) + sizeof(protocol::Protocol);
	const uint32_t v = protocol::Version;
	using M = IPCClient::Mismatch;

	struct Case { FakeDriver driver; bool connects; M mismatch; };
	const Case cases[] = {
		{ { "same build",                     req,      resp,      v,     0 }, true,  M::None },
		{ { "older driver, smaller Response", req,      resp - 64, v - 1, 0 }, false, M::Version },
		{ { "older driver, minimal Response", req,      minimal,   v - 1, 0 }, false, M::Version },
		{ { "older driver, smaller Request",  req - 64, resp,      v - 1, 0 }, false, M::Version },
		{ { "same sizes, other version",      req,      resp,      v + 1, 0 }, false, M::Version },
		// The same pipe behaviour (a reply longer than ours) with different versions: different diagnoses.
		{ { "newer driver, larger Response",  req,      resp + 64, v + 1, 0 }, false, M::Version },
		{ { "same version, larger Response",  req,      resp + 64, v,     0 }, false, M::Layout },
		{ { "same version, smaller Response", req,      resp - 64, v,     0 }, false, M::Layout },
	};

	for (const auto& c : cases)
	{
		HANDLE ready = CreateEventA(nullptr, TRUE, FALSE, nullptr);
		std::thread server(Serve, pipeName, c.driver, ready);
		WaitForSingleObject(ready, 5000);
		bool connected;
		M mismatch;
		std::string message;
		{
			IPCClient client(pipeName); // closes its pipe when it goes, so the server finishes
			connected = client.TryConnect();
			mismatch = client.LastMismatch();
			message = client.LastMismatchMessage();
		}
		server.join();
		CloseHandle(ready);

		check(connected == c.connects && mismatch == c.mismatch,
			std::string(c.driver.name) + ": " + (connected ? "connected" : "not connected") + ", mismatch " + Describe(mismatch));
		if (mismatch == M::Version)
			check(message.find("protocol " + std::to_string(c.driver.version)) != std::string::npos &&
				message.find("Restart SteamVR") != std::string::npos, "  message names the driver's version: " + message);
		if (mismatch == M::Layout)
			check(message.find(std::to_string(resp)) != std::string::npos, "  message names the sizes: " + message);
	}

	// A mismatch is forgotten once no driver answers at all: that is "not loaded", not "different version".
	// A failed TryConnect closes its pipe itself, so one client can try again.
	{
		IPCClient client(pipeName);
		HANDLE ready = CreateEventA(nullptr, TRUE, FALSE, nullptr);
		const FakeDriver older{ "older", req, resp, v - 1, 0 };
		std::thread server(Serve, pipeName, older, ready);
		WaitForSingleObject(ready, 5000);
		client.TryConnect();
		const M before = client.LastMismatch();
		server.join();
		CloseHandle(ready);
		const bool connected = client.TryConnect();
		check(before == M::Version && !connected && client.LastMismatch() == M::None && client.LastMismatchMessage().empty(),
			"mismatch cleared when no driver answers");
	}

	// After a good handshake, an ordinary reply longer than a Response is rejected and the pipe closed,
	// instead of leaving its rest to be read as the next response.
	{
		HANDLE ready = CreateEventA(nullptr, TRUE, FALSE, nullptr);
		const FakeDriver longStatus{ "long status", req, resp, v, resp + 64 };
		std::thread server(Serve, pipeName, longStatus, ready);
		WaitForSingleObject(ready, 5000);
		{
			IPCClient client(pipeName);
			const bool connected = client.TryConnect();
			const protocol::Response r = client.SendBlocking(protocol::Request(protocol::RequestGetStatus));
			check(connected && r.type == protocol::ResponseInvalid && !client.IsConnected(),
				"oversized ordinary reply rejected and disconnected");
		}
		server.join();
		CloseHandle(ready);
	}

	std::printf("%s (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
