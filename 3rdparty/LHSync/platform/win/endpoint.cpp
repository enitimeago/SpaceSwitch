// Control endpoint on a named pipe.
#include <windows.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "platform/clock.h"
#include "platform/detail/client_table.h"
#include "platform/detail/line_splitter.h"
#include "platform/endpoint.h"
#include "platform/win/wide.h"

namespace lhsync {
namespace platform {

using detail::LineSplitter;
using win::Wide;

namespace {

constexpr DWORD kPipeBufferBytes = 64 * 1024;
constexpr DWORD kReadChunk = 16 * 1024;

std::wstring PipePath(const std::string &name) { return L"\\\\.\\pipe\\" + Wide(name); }

HANDLE NewInstance(const std::wstring &path, bool first) {
  DWORD open = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
  DWORD mode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
  return CreateNamedPipeW(path.c_str(), open, mode, PIPE_UNLIMITED_INSTANCES, kPipeBufferBytes, kPipeBufferBytes, 0,
                          nullptr);
}

}  // namespace

std::string ControlEndpointName() { return "LHSync"; }

// ---- EndpointServer

struct ServerClient {
  EndpointServer::ClientId id = 0;
  HANDLE pipe = INVALID_HANDLE_VALUE;
  OVERLAPPED rov{}, wov{};
  char rbuf[kReadChunk];
  bool read_pending = false;
  bool write_pending = false;
  std::string writing;      // bytes of the write in flight; I/O thread only
  LineSplitter split{kMaxLineBytes};
  // Under mutex:
  std::string out;          // queued bytes not yet handed to WriteFile
  size_t inflight = 0;      // writing.size()
  bool drop = false;
  EndpointDrop reason = EndpointDrop::kClosed;
  size_t queued() const { return out.size() + inflight; }
};

struct EndpointServer::Impl : detail::ClientTable<ServerClient> {
  using Client = ServerClient;

  size_t max_clients, max_queued;
  std::wstring path;
  Handler *handler = nullptr;
  std::thread thread;
  HANDLE stop_ev = nullptr, wake_ev = nullptr;
  HANDLE listen = INVALID_HANDLE_VALUE;
  OVERLAPPED conn_ov{};
  bool connect_pending = false;
  bool connected_now = false;  // ConnectNamedPipe reported a client at once
  uint64_t next_id = 1;

  Impl(size_t mc, size_t mq) : max_clients(mc), max_queued(mq) {}

  // Puts the listening instance into the connect state. false on an error.
  bool ArmListen() {
    ResetEvent(conn_ov.hEvent);
    connected_now = false;
    if (ConnectNamedPipe(listen, &conn_ov)) {
      connected_now = true;
    } else {
      DWORD e = GetLastError();
      if (e == ERROR_PIPE_CONNECTED) connected_now = true;
      else if (e != ERROR_IO_PENDING) return false;
    }
    if (connected_now) SetEvent(conn_ov.hEvent);
    connect_pending = true;
    return true;
  }

  void IssueRead(Client &c) {
    if (c.read_pending) return;
    ResetEvent(c.rov.hEvent);
    if (!ReadFile(c.pipe, c.rbuf, kReadChunk, nullptr, &c.rov) && GetLastError() != ERROR_IO_PENDING) {
      MarkDrop(c, EndpointDrop::kClosed);
      return;
    }
    c.read_pending = true;
  }

  void AcceptClient() {
    DWORD n = 0;
    bool ok = connected_now || GetOverlappedResult(listen, &conn_ov, &n, FALSE) != 0;
    connect_pending = false;
    HANDLE p = listen;
    listen = NewInstance(path, false);
    if (!ok) {
      DisconnectNamedPipe(p);
      CloseHandle(p);
    } else {
      size_t count;
      {
        std::lock_guard<std::mutex> g(m);
        count = clients.size();
      }
      if (count >= max_clients) {
        refused++;
        FlushFileBuffers(p);
        DisconnectNamedPipe(p);
        CloseHandle(p);
      } else {
        auto c = std::make_unique<Client>();
        c->id = next_id++;
        c->pipe = p;
        c->rov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        c->wov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        Client *raw = c.get();
        {
          std::lock_guard<std::mutex> g(m);
          clients.push_back(std::move(c));
        }
        if (handler) handler->OnConnect(raw->id);
        IssueRead(*raw);
      }
    }
    if (listen != INVALID_HANDLE_VALUE) ArmListen();
  }

  void ServiceRead(Client &c) {
    if (!c.read_pending || !HasOverlappedIoCompleted(&c.rov)) return;
    DWORD n = 0;
    c.read_pending = false;
    if (!GetOverlappedResult(c.pipe, &c.rov, &n, FALSE)) {
      MarkDrop(c, EndpointDrop::kClosed);
      return;
    }
    std::vector<std::string> lines;
    bool ok = c.split.Feed(c.rbuf, n, [&](const std::string &l) { lines.push_back(l); });
    for (auto &l : lines)
      if (handler) handler->OnLine(c.id, l);
    if (!ok) {
      MarkDrop(c, EndpointDrop::kLineTooLong);
      return;
    }
    IssueRead(c);
  }

  void ServiceWrite(Client &c) {
    if (c.write_pending) {
      if (!HasOverlappedIoCompleted(&c.wov)) return;
      DWORD n = 0;
      c.write_pending = false;
      if (!GetOverlappedResult(c.pipe, &c.wov, &n, FALSE)) {
        MarkDrop(c, EndpointDrop::kClosed);
        return;
      }
      c.writing.erase(0, n);
    }
    {
      std::lock_guard<std::mutex> g(m);
      if (c.drop) return;
      if (c.writing.empty()) c.writing.swap(c.out);
      c.inflight = c.writing.size();
    }
    if (c.writing.empty()) return;
    ResetEvent(c.wov.hEvent);
    DWORD len = (DWORD)(c.writing.size() > 0x40000000 ? 0x40000000 : c.writing.size());
    if (!WriteFile(c.pipe, c.writing.data(), len, nullptr, &c.wov) && GetLastError() != ERROR_IO_PENDING) {
      MarkDrop(c, EndpointDrop::kClosed);
      return;
    }
    c.write_pending = true;
  }

  void CloseClient(Client &c) {
    if (c.read_pending || c.write_pending) {
      CancelIoEx(c.pipe, nullptr);
      DWORD n;
      if (c.read_pending) GetOverlappedResult(c.pipe, &c.rov, &n, TRUE);
      if (c.write_pending) GetOverlappedResult(c.pipe, &c.wov, &n, TRUE);
      c.read_pending = c.write_pending = false;
    }
    DisconnectNamedPipe(c.pipe);
    CloseHandle(c.pipe);
    CloseHandle(c.rov.hEvent);
    CloseHandle(c.wov.hEvent);
  }

  void RemoveDropped(bool stopping) {
    for (;;) {
      std::unique_ptr<Client> gone = TakeDropped(stopping);
      if (!gone) return;
      CloseClient(*gone);
      if (handler) handler->OnDisconnect(gone->id, gone->reason);
    }
  }

  void Run() {
    for (;;) {
      std::vector<HANDLE> hs{stop_ev, wake_ev};
      if (connect_pending) hs.push_back(conn_ov.hEvent);
      {
        std::lock_guard<std::mutex> g(m);
        for (auto &c : clients) {
          if (c->read_pending) hs.push_back(c->rov.hEvent);
          if (c->write_pending) hs.push_back(c->wov.hEvent);
        }
      }
      DWORD r = WaitForMultipleObjects((DWORD)hs.size(), hs.data(), FALSE, 1000);
      if (r == WAIT_OBJECT_0) break;
      if (connect_pending && WaitForSingleObject(conn_ov.hEvent, 0) == WAIT_OBJECT_0) AcceptClient();
      std::vector<Client *> list;
      {
        std::lock_guard<std::mutex> g(m);
        for (auto &c : clients) list.push_back(c.get());
      }
      for (Client *c : list) {
        ServiceRead(*c);
        ServiceWrite(*c);
      }
      RemoveDropped(false);
      if (listen == INVALID_HANDLE_VALUE) {
        listen = NewInstance(path, false);
        if (listen != INVALID_HANDLE_VALUE) ArmListen();
      }
    }
    RemoveDropped(true);
    if (listen != INVALID_HANDLE_VALUE) {
      if (connect_pending) {
        CancelIoEx(listen, &conn_ov);
        DWORD n;
        GetOverlappedResult(listen, &conn_ov, &n, TRUE);
      }
      CloseHandle(listen);
      listen = INVALID_HANDLE_VALUE;
    }
    connect_pending = false;
  }
};

EndpointServer::EndpointServer(size_t max_clients, size_t max_queued_bytes)
    : impl_(std::make_unique<Impl>(max_clients, max_queued_bytes)) {}

EndpointServer::~EndpointServer() { Stop(); }

bool EndpointServer::Start(const std::string &name, Handler *handler, bool *in_use, std::string *error) {
  if (in_use) *in_use = false;
  if (impl_->thread.joinable()) {
    if (error) *error = "already started";
    return false;
  }
  Impl &d = *impl_;
  d.path = PipePath(name);
  d.handler = handler;
  d.listen = NewInstance(d.path, true);
  if (d.listen == INVALID_HANDLE_VALUE) {
    DWORD e = GetLastError();
    if (e == ERROR_ACCESS_DENIED || e == ERROR_PIPE_BUSY) {
      if (in_use) *in_use = true;
      if (error) *error = "endpoint in use";
    } else {
      win::SetError(error, "CreateNamedPipe", e);
    }
    return false;
  }
  d.stop_ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  d.wake_ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  d.conn_ov = OVERLAPPED{};
  d.conn_ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!d.ArmListen()) {
    DWORD e = GetLastError();
    CloseHandle(d.listen);
    d.listen = INVALID_HANDLE_VALUE;
    CloseHandle(d.stop_ev);
    CloseHandle(d.wake_ev);
    CloseHandle(d.conn_ov.hEvent);
    win::SetError(error, "ConnectNamedPipe", e);
    return false;
  }
  d.thread = std::thread([&d] { d.Run(); });
  return true;
}

void EndpointServer::Stop() {
  Impl &d = *impl_;
  if (!d.thread.joinable()) return;
  SetEvent(d.stop_ev);
  d.thread.join();
  CloseHandle(d.stop_ev);
  CloseHandle(d.wake_ev);
  CloseHandle(d.conn_ov.hEvent);
  d.stop_ev = d.wake_ev = d.conn_ov.hEvent = nullptr;
}

bool EndpointServer::Send(ClientId id, const std::string &line) {
  Impl &d = *impl_;
  return d.QueueLine(id, line, d.max_queued, [&d] { SetEvent(d.wake_ev); });
}

void EndpointServer::Broadcast(const std::string &line) {
  for (ClientId id : impl_->ClientIds()) Send(id, line);
}

void EndpointServer::Disconnect(ClientId id) {
  Impl &d = *impl_;
  d.MarkDisconnect(id, [&d] { SetEvent(d.wake_ev); });
}

size_t EndpointServer::client_count() const { return impl_->LiveCount(); }

uint64_t EndpointServer::refused_count() const { return impl_->refused.load(); }

// ---- EndpointClient

struct EndpointClient::Impl {
  HANDLE pipe = INVALID_HANDLE_VALUE;
  OVERLAPPED rov{}, wov{};
  char rbuf[kReadChunk];
  bool read_pending = false;
  bool closed = false;
  LineSplitter split{kMaxLineBytes};

  Impl() {
    rov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    wov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  }
  ~Impl() {
    Close();
    CloseHandle(rov.hEvent);
    CloseHandle(wov.hEvent);
  }
  void Close() {
    if (pipe == INVALID_HANDLE_VALUE) return;
    if (read_pending) {
      CancelIoEx(pipe, &rov);
      DWORD n;
      GetOverlappedResult(pipe, &rov, &n, TRUE);
      read_pending = false;
    }
    CloseHandle(pipe);
    pipe = INVALID_HANDLE_VALUE;
    split.Clear();
  }
};

EndpointClient::EndpointClient() : impl_(std::make_unique<Impl>()) {}
EndpointClient::~EndpointClient() = default;

bool EndpointClient::Connect(const std::string &name, double timeout_s, std::string *error) {
  Impl &d = *impl_;
  d.Close();
  d.closed = false;
  std::wstring path = PipePath(name);
  double end = MonotonicSeconds() + timeout_s;
  for (;;) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      d.pipe = h;
      return true;
    }
    DWORD e = GetLastError();
    double left = end - MonotonicSeconds();
    if (e != ERROR_PIPE_BUSY || (timeout_s >= 0 && left <= 0)) {
      if (error) *error = e == ERROR_FILE_NOT_FOUND ? "no server" : e == ERROR_PIPE_BUSY ? "server busy"
                                                                                           : win::ErrorText("CreateFile", e);
      return false;
    }
    DWORD ms = timeout_s < 0 ? 1000 : win::TimeoutMs(left);
    if (ms == 0) ms = 1;
    WaitNamedPipeW(path.c_str(), ms);
  }
}

bool EndpointClient::SendLine(const std::string &line, double timeout_s) {
  Impl &d = *impl_;
  if (d.pipe == INVALID_HANDLE_VALUE || d.closed) return false;
  std::string data = line + "\n";
  size_t off = 0;
  double end = MonotonicSeconds() + timeout_s;
  while (off < data.size()) {
    ResetEvent(d.wov.hEvent);
    DWORD n = 0;
    if (!WriteFile(d.pipe, data.data() + off, (DWORD)(data.size() - off), nullptr, &d.wov) &&
        GetLastError() != ERROR_IO_PENDING) {
      d.closed = true;
      return false;
    }
    double left = timeout_s < 0 ? -1 : end - MonotonicSeconds();
    DWORD w = WaitForSingleObject(d.wov.hEvent, timeout_s < 0 ? INFINITE : win::TimeoutMs(left > 0 ? left : 0));
    if (w != WAIT_OBJECT_0) {
      CancelIoEx(d.pipe, &d.wov);
      GetOverlappedResult(d.pipe, &d.wov, &n, TRUE);
      return false;
    }
    if (!GetOverlappedResult(d.pipe, &d.wov, &n, FALSE)) {
      d.closed = true;
      return false;
    }
    off += n;
  }
  return true;
}

int EndpointClient::ReadLine(std::string &line, double timeout_s) {
  Impl &d = *impl_;
  if (d.split.Next(line)) return 1;
  if (d.pipe == INVALID_HANDLE_VALUE || d.closed) return -1;
  double end = MonotonicSeconds() + timeout_s;
  for (;;) {
    if (!d.read_pending) {
      ResetEvent(d.rov.hEvent);
      if (!ReadFile(d.pipe, d.rbuf, kReadChunk, nullptr, &d.rov) && GetLastError() != ERROR_IO_PENDING) {
        d.closed = true;
        return -1;
      }
      d.read_pending = true;
    }
    double left = timeout_s < 0 ? -1 : end - MonotonicSeconds();
    DWORD w = WaitForSingleObject(d.rov.hEvent, timeout_s < 0 ? INFINITE : win::TimeoutMs(left > 0 ? left : 0));
    if (w != WAIT_OBJECT_0) return 0;
    DWORD n = 0;
    d.read_pending = false;
    if (!GetOverlappedResult(d.pipe, &d.rov, &n, FALSE)) {
      d.closed = true;
      return -1;
    }
    d.split.Append(d.rbuf, n);
    if (d.split.Next(line)) return 1;
    if (d.split.pending() > kMaxLineBytes) {
      d.closed = true;
      return -1;
    }
  }
}

void EndpointClient::Close() { impl_->Close(); }

bool EndpointClient::is_connected() const { return impl_->pipe != INVALID_HANDLE_VALUE && !impl_->closed; }

}  // namespace platform
}  // namespace lhsync
