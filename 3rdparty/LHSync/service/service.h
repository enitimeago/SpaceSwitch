// Service: the part of LHSync that is the same under every host.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "core/link/protocol.h"
#include "core/util/event.h"
#include "service/head_sample_source.h"
#include "service/host.h"
#include "service/imu/imu_provider.h"
#include "service/stations/station_source.h"

namespace lhsync {

struct ServiceOptions {
  std::string data_dir;       // "" for platform::DataDir()
  std::string endpoint_name;  // "" for platform::ControlEndpointName()
  // Headset link. Tests pass loopback targets and other ports.
  int link_tcp_port = kLinkTcpPort;   // port asked when a discovery reply names none
  int link_udp_port = kLinkUdpPort;   // discovery port
  std::vector<std::string> discovery_targets;  // "addr[:port]"; empty: the broadcast addresses of this PC's interfaces
  bool openhouse_room = true;  // the OpenHouse room mapping is a station source
  std::string openhouse_mapping;  // "" for platform::OpenHouseRoomMappingName(); tests pass another name
  bool builtin_imu = true;     // doorman_receiver, valve_receiver and device_config are IMU providers
  // Times of the headset link and the activation (s). Tests shorten them.
  double link_reply_window_s = 0.6;  // discovery reply window
  double link_quiet_s = 20;          // a session without camera frames gives way to another candidate after this
  double link_quiet_again_s = 120;   // the same on that headset's next turn
  double link_silent_s = 10;         // a session with nothing received for this long ends
  double search_fast_for_s = 60;     // search rounds every 2 s for this long, then every 10 s; warning no_part after it
  double host_start_retry_s = 5;     // a failed Host::Start is called again after this
};

class Service {
 public:
  // host outlives the service.
  Service(Host &host, ServiceOptions options);
  ~Service();  // Stop()
  Service(const Service &) = delete;
  Service &operator=(const Service &) = delete;

  // Extension points for a host. Call them before Start.
  void AddStationSource(std::unique_ptr<StationSource> source);
  void AddImuProvider(std::unique_ptr<ImuProvider> provider);
  // source outlives the service.
  void SetHeadSampleSource(HeadSampleSource *source);

  // Starts the worker, the control server and the log file.
  bool Start(std::string *error);
  // Ends the threads, calls Host::Stop when Host::Start was called, closes the files.
  void Stop();

  // The sink of the service's own events: the log file, the recorder and the control clients.
  EventSink *events();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace lhsync
