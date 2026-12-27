// The client list of an endpoint server (platform/win/endpoint.cpp, platform/linux/endpoint.cpp). Client has the
// members id, out, drop, reason and queued() (bytes queued, including a write in flight).
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "platform/endpoint.h"

namespace lhsync {
namespace platform {
namespace detail {

template <class Client>
struct ClientTable {
  mutable std::mutex m;
  std::vector<std::unique_ptr<Client>> clients;  // changed by the I/O thread under m
  std::atomic<uint64_t> refused{0};

  void MarkDrop(Client &c, EndpointDrop why) {
    std::lock_guard<std::mutex> g(m);
    if (!c.drop) {
      c.drop = true;
      c.reason = why;
    }
  }

  // The first client marked to drop (when stopping, the first client, with reason kStopped unless it was marked),
  // taken out of the list; nullptr when none.
  std::unique_ptr<Client> TakeDropped(bool stopping) {
    std::lock_guard<std::mutex> g(m);
    for (size_t i = 0; i < clients.size(); i++)
      if (clients[i]->drop || stopping) {
        std::unique_ptr<Client> gone = std::move(clients[i]);
        clients.erase(clients.begin() + (std::ptrdiff_t)i);
        if (stopping && !gone->drop) gone->reason = EndpointDrop::kStopped;
        return gone;
      }
    return nullptr;
  }

  // Queues line + '\n' for the client; a client over max_queued bytes is dropped (kBehind). wake() runs when a
  // client changed. false when the client is unknown, dropped, or dropped now.
  template <class Wake>
  bool QueueLine(EndpointServer::ClientId id, const std::string &line, size_t max_queued, Wake wake) {
    std::lock_guard<std::mutex> g(m);
    for (auto &c : clients) {
      if (c->id != id) continue;
      if (c->drop) return false;
      c->out += line;
      c->out += '\n';
      if (c->queued() > max_queued) {
        c->drop = true;
        c->reason = EndpointDrop::kBehind;
        c->out.clear();
        wake();
        return false;
      }
      wake();
      return true;
    }
    return false;
  }

  std::vector<EndpointServer::ClientId> ClientIds() const {
    std::lock_guard<std::mutex> g(m);
    std::vector<EndpointServer::ClientId> ids;
    for (auto &c : clients) ids.push_back(c->id);
    return ids;
  }

  template <class Wake>
  void MarkDisconnect(EndpointServer::ClientId id, Wake wake) {
    std::lock_guard<std::mutex> g(m);
    for (auto &c : clients)
      if (c->id == id && !c->drop) {
        c->drop = true;
        c->reason = EndpointDrop::kByServer;
        wake();
      }
  }

  size_t LiveCount() const {
    std::lock_guard<std::mutex> g(m);
    size_t n = 0;
    for (auto &c : clients)
      if (!c->drop) n++;
    return n;
  }
};

}  // namespace detail
}  // namespace platform
}  // namespace lhsync
