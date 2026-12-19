// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include "Protocol.h"

#include <atomic>
#include <thread>
#include <set>
#include <mutex>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

class ServerTrackedDeviceProvider;

class IPCServer
{
public:
	IPCServer(ServerTrackedDeviceProvider *driver) : driver(driver) { }
	~IPCServer();

	void Run();
	void Stop();

private:
	void HandleRequest(const protocol::Request &request, protocol::Response &response);

	struct PipeInstance
	{
		OVERLAPPED overlap = {}; // Used by the API. First, as callbacks get it as the PipeInstance.
		HANDLE pipe;
		IPCServer *server;

		// Larger than any Request, so that a longer one arrives whole and can be refused (CompletedReadCallback).
		union Message
		{
			Message() : request() { }
			protocol::Request request;
			char bytes[4096];
		} message;
		protocol::Response response;
	};

	PipeInstance *CreatePipeInstance(HANDLE pipe);
	void ClosePipeInstance(PipeInstance *pipeInst);

	static void RunThread(IPCServer *_this);
	static BOOL CreateAndConnectInstance(LPOVERLAPPED overlap, HANDLE &pipe);
	static void WINAPI CompletedReadCallback(DWORD err, DWORD bytesRead, LPOVERLAPPED overlap);
	static void WINAPI CompletedWriteCallback(DWORD err, DWORD bytesWritten, LPOVERLAPPED overlap);

	std::thread mainThread;

	bool running = false;           // only Run() and Stop() touch it
	std::atomic<bool> stop = false; // read by the thread

	std::set<PipeInstance *> pipes;
	HANDLE connectEvent = nullptr; // set only by the pending connect
	HANDLE stopEvent = nullptr;

	ServerTrackedDeviceProvider *driver;
};
