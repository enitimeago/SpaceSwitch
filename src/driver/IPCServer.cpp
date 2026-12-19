// SPDX-License-Identifier: AGPL-3.0-only
// Modified by Shinyflvres, 2026-08-23. Part of SpaceSync, a modified version of OpenVR-SpaceOverride by Nyabsi (AGPL-3.0). See NOTICE.md

#include "IPCServer.h"
#include "Logging.h"
#include "ServerTrackedDeviceProvider.h"

void IPCServer::HandleRequest(const protocol::Request &request, protocol::Response &response)
{
	switch (request.type)
	{
	case protocol::RequestAlignmentPolicy:
		driver->SetAlignmentPolicy(request.alignmentPolicy);
		response.type = protocol::ResponseSuccess;
		break;
	case protocol::RequestHandshake:
		response.type = protocol::ResponseHandshake;
		response.protocol.version = protocol::Version;
		break;

	case protocol::RequestSetDeviceTransform:
		driver->SetDeviceTransform(request.setDeviceTransform);
		response.type = protocol::ResponseSuccess;
		break;

	case protocol::RequestSetHmdTracker:
		driver->SetHmdTracker(request.setHmdTracker);
		response.type = protocol::ResponseSuccess;
		break;

	case protocol::RequestSetSlamSync:
		driver->SetSlamSync(request.setSlamSync);
		response.type = protocol::ResponseSuccess;
		break;

	case protocol::RequestSetOneEuro:
		driver->SetOneEuro(request.setOneEuro);
		response.type = protocol::ResponseSuccess;
		break;

	case protocol::RequestGetStatus:
		driver->GetStatus(response.status);
		response.type = protocol::ResponseStatus;
		break;

	case protocol::RequestSetUniverseLock:
		driver->SetUniverseLock(request.setUniverseLock);
		response.type = protocol::ResponseSuccess;
		break;

	default:
		LOG("Invalid IPC request: %d", request.type);
		response = protocol::Response(protocol::ResponseInvalid); // not the previous request's answer
		break;
	}
}

IPCServer::~IPCServer()
{
	Stop();
}

void IPCServer::Run()
{
	// Everything Stop() relies on is set up before the thread starts, so the driver can be unloaded at any
	// time: had the thread not set it yet, Stop() would skip the join and the joinable thread would terminate.
	// Two events: connectEvent belongs to the pending ConnectNamedPipe, so only its completion may set it.
	connectEvent = CreateEvent(0, TRUE, FALSE, 0);
	stopEvent = CreateEvent(0, TRUE, FALSE, 0);
	if (!connectEvent || !stopEvent)
	{
		LOG("CreateEvent failed in IPCServer::Run. Error: %d", GetLastError());
		if (connectEvent) CloseHandle(connectEvent);
		if (stopEvent) CloseHandle(stopEvent);
		connectEvent = stopEvent = nullptr;
		return;
	}
	stop = false;
	running = true;
	mainThread = std::thread(RunThread, this);
}

void IPCServer::Stop()
{
	TRACE("IPCServer::Stop()");
	if (!running)
		return;

	stop = true;
	SetEvent(stopEvent);
	mainThread.join();
	running = false;
	CloseHandle(connectEvent);
	CloseHandle(stopEvent);
	connectEvent = stopEvent = nullptr;
	TRACE("IPCServer::Stop() finished");
}

IPCServer::PipeInstance *IPCServer::CreatePipeInstance(HANDLE pipe)
{
	auto pipeInst = new PipeInstance(); // zeroed: ReadFileEx refuses an OVERLAPPED with a stray offset
	pipeInst->pipe = pipe;
	pipeInst->server = this;
	pipes.insert(pipeInst);
	return pipeInst;
}

void IPCServer::ClosePipeInstance(PipeInstance *pipeInst)
{
	DisconnectNamedPipe(pipeInst->pipe);
	CloseHandle(pipeInst->pipe);
	pipes.erase(pipeInst);
	delete pipeInst;
}

void IPCServer::RunThread(IPCServer *_this)
{
	OVERLAPPED connectOverlap = {};
	connectOverlap.hEvent = _this->connectEvent;
	const HANDLE events[] = { _this->connectEvent, _this->stopEvent };

	HANDLE nextPipe;
	BOOL connectPending = CreateAndConnectInstance(&connectOverlap, nextPipe);

	// Errors leave the loop too, so that everything below is cleaned up.
	while (!_this->stop)
	{
		DWORD wait = WaitForMultipleObjectsEx(2, events, FALSE, INFINITE, TRUE);

		if (_this->stop || wait == WAIT_OBJECT_0 + 1)
		{
			break;
		}
		else if (wait == WAIT_OBJECT_0)
		{
			// When connectPending is false, the last call to CreateAndConnectInstance
			// picked up a connected client and triggered this event, so we can simply
			// create a new pipe instance for it. If true, the client was still pending
			// connection when CreateAndConnectInstance returned, so this event was triggered
			// internally and we need to flush out the result, or something like that.
			if (connectPending)
			{
				DWORD bytesConnect;
				BOOL success = GetOverlappedResult(nextPipe, &connectOverlap, &bytesConnect, FALSE);
				if (!success)
				{
					LOG("GetOverlappedResult failed in RunThread. Error: %d", GetLastError());
					break;
				}
			}

			LOG("IPC client connected");

			auto pipeInst = _this->CreatePipeInstance(nextPipe);
			CompletedWriteCallback(0, sizeof protocol::Response, (LPOVERLAPPED) pipeInst);

			connectPending = CreateAndConnectInstance(&connectOverlap, nextPipe);
		}
		else if (wait != WAIT_IO_COMPLETION)
		{
			LOG("WaitForMultipleObjectsEx failed in RunThread. Error %d", GetLastError());
			break;
		}
	}

	// Stop listening, or a client connecting later would wait for an answer that never comes. The connect is
	// cancelled and waited for first, as connectOverlap lives on this stack. Only the connect sets its event,
	// so the wait lasts until the connect has finished with connectOverlap.
	if (nextPipe != INVALID_HANDLE_VALUE)
	{
		if (connectPending)
		{
			DWORD unused;
			CancelIoEx(nextPipe, &connectOverlap);
			GetOverlappedResult(nextPipe, &connectOverlap, &unused, TRUE);
		}
		CloseHandle(nextPipe);
	}

	// Each client has a read or write in flight, whose completion routine closes the client now that stop is
	// set. Cancel them and let those routines run here, so that nothing completes into a deleted PipeInstance.
	for (PipeInstance *pipeInst : _this->pipes)
	{
		CancelIoEx(pipeInst->pipe, &pipeInst->overlap);
	}
	const ULONGLONG giveUp = GetTickCount64() + 2000;
	while (!_this->pipes.empty() && GetTickCount64() < giveUp)
	{
		SleepEx(100, TRUE);
	}
	if (!_this->pipes.empty())
	{
		LOG("IPC clients still busy after 2 s, closing %d anyway", (int) _this->pipes.size());
		while (!_this->pipes.empty())
		{
			_this->ClosePipeInstance(*_this->pipes.begin()); // erases it from pipes
		}
	}
}

BOOL IPCServer::CreateAndConnectInstance(LPOVERLAPPED overlap, HANDLE &pipe)
{
	pipe = CreateNamedPipe(
		TEXT(SPACESYNC_PIPE_NAME),
		PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
		PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
		PIPE_UNLIMITED_INSTANCES,
		sizeof protocol::Request,
		sizeof protocol::Response,
		1000,
		0
	);

	if (pipe == INVALID_HANDLE_VALUE)
	{
		LOG("CreateNamedPipe failed. Error: %d", GetLastError());
		return FALSE;
	}

	ConnectNamedPipe(pipe, overlap);

	switch(GetLastError())
	{
	case ERROR_IO_PENDING:
		// Mark a pending connection by returning true, and when the connection
		// completes an event will trigger automatically.
		return TRUE;

	case ERROR_PIPE_CONNECTED:
		// Signal the event loop that a client is connected.
		if (SetEvent(overlap->hEvent))
			return FALSE;
	}

	LOG("ConnectNamedPipe failed. Error: %d", GetLastError());
	return FALSE;
}

void IPCServer::CompletedReadCallback(DWORD err, DWORD bytesRead, LPOVERLAPPED overlap)
{
	PipeInstance *pipeInst = (PipeInstance *) overlap;
	BOOL success = FALSE;

	// Shutting down: close the client rather than answer it or start another read (RunThread waits for this).
	if (pipeInst->server->stop)
	{
		pipeInst->server->ClosePipeInstance(pipeInst);
		return;
	}

	// A message longer than the buffer completes without an error: only the overlapped result says so.
	DWORD unused;
	if (err == 0 && !GetOverlappedResult(pipeInst->pipe, overlap, &unused, FALSE) && GetLastError() == ERROR_MORE_DATA)
	{
		LOG("IPC message longer than %d bytes, disconnecting the client", (int) sizeof pipeInst->message);
		pipeInst->server->ClosePipeInstance(pipeInst);
		return;
	}

	if (err == 0 && bytesRead > 0)
	{
		// The handshake may be just its type (newer overlays send only that, so any driver can answer it), or
		// longer (older overlays send a whole Request of their own size). Every other request must be a whole
		// Request: a shorter one would be read from a buffer still holding the previous request's bytes, and a
		// longer one has another layout. Only an overlay with another layout under the same version sends one.
		const bool whole = bytesRead == sizeof protocol::Request;
		const bool handshake = bytesRead >= sizeof pipeInst->message.request.type && pipeInst->message.request.type == protocol::RequestHandshake;
		if (whole || handshake)
		{
			pipeInst->server->HandleRequest(pipeInst->message.request, pipeInst->response);
		}
		else
		{
			static bool logged = false; // completion routines all run on the IPC thread
			if (!logged)
			{
				LOG("IPC request of %d bytes rejected, expected %d: the overlay was built with a different protocol layout under the same version", (int) bytesRead, (int) sizeof protocol::Request);
				logged = true;
			}
			pipeInst->response = protocol::Response(protocol::ResponseInvalid);
		}
		success = WriteFileEx(
			pipeInst->pipe,
			&pipeInst->response,
			sizeof protocol::Response,
			overlap,
			(LPOVERLAPPED_COMPLETION_ROUTINE) CompletedWriteCallback
		);
	}

	if (!success)
	{
		if (err == ERROR_BROKEN_PIPE)
		{
			LOG("IPC client disconnecting normally");
		}
		else
		{
			LOG("IPC client disconnecting due to error (via CompletedReadCallback), error: %d, bytesRead: %d", err, bytesRead);
		}
		pipeInst->server->ClosePipeInstance(pipeInst);
	}
}

void IPCServer::CompletedWriteCallback(DWORD err, DWORD bytesWritten, LPOVERLAPPED overlap)
{
	PipeInstance *pipeInst = (PipeInstance *) overlap;
	BOOL success = FALSE;

	// Shutting down: see CompletedReadCallback.
	if (pipeInst->server->stop)
	{
		pipeInst->server->ClosePipeInstance(pipeInst);
		return;
	}

	if (err == 0 && bytesWritten == sizeof protocol::Response)
	{
		success = ReadFileEx(
			pipeInst->pipe,
			pipeInst->message.bytes,
			sizeof pipeInst->message.bytes,
			overlap,
			(LPOVERLAPPED_COMPLETION_ROUTINE) CompletedReadCallback
		);
	}

	if (!success)
	{
		LOG("IPC client disconnecting due to error (via CompletedWriteCallback), error: %d, bytesWritten: %d", err, bytesWritten);
		pipeInst->server->ClosePipeInstance(pipeInst);
	}
}
