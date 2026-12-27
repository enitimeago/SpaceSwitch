#include "service/imu/valve_receiver.h"

#include <atomic>
#include <map>
#include <mutex>
#include <thread>

#include "platform/clock.h"
#include "service/imu/receiver_report.h"

namespace lhsync {

namespace {

class PlatformPort : public ReceiverPort {
 public:
  bool Open(const std::string &path) { return reader_.Open(path); }
  int Read(uint8_t *buf, size_t size, double timeout_s) override { return reader_.Read(buf, size, timeout_s); }

 private:
  platform::HidReader reader_;
};

class PlatformHid : public ReceiverHid {
 public:
  std::vector<platform::HidDeviceInfo> Enumerate(uint16_t vendor_id) override {
    return platform::HidEnumerate(vendor_id);
  }
  std::unique_ptr<ReceiverPort> Open(const std::string &path) override {
    auto p = std::make_unique<PlatformPort>();
    if (!p->Open(path)) return nullptr;
    return p;
  }
};

// Shared by the provider and its sources: the time before which each key does not open again.
struct RetryTable {
  std::mutex m;
  std::map<std::string, double> until;
};

class ReceiverSource : public ImuSource {
 public:
  ReceiverSource(std::string key, std::vector<std::unique_ptr<ReceiverPort>> ports, std::function<double()> clock,
                 std::shared_ptr<RetryTable> retry)
      : key_(std::move(key)), ports_(std::move(ports)), clock_(std::move(clock)), retry_(std::move(retry)) {}
  ~ReceiverSource() override { Stop(); }

  std::string Key() const override { return key_; }

  bool Start(ImuSink *sink) override {
    if (started_ || ports_.empty() || !sink) return false;
    started_ = true;
    sink_ = sink;
    thread_ = std::thread(&ReceiverSource::Loop, this);
    return true;
  }

  void Stop() override {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
  }

  bool Done() const override { return done_; }
  int64_t Samples() const override { return samples_; }

 private:
  void Loop() {
    uint8_t buf[kReceiverReportBytes];
    const double timeout = kReceiverReadS / (double)ports_.size();
    bool gone = false;
    while (!stop_ && !gone) {
      for (auto &port : ports_) {
        int n = port->Read(buf, sizeof buf, timeout);
        if (n < 0) {
          gone = true;
          break;
        }
        if (n == 0) continue;
        ImuSample s[2];
        int k = DecodeReceiverReport(buf, (size_t)n, clock_(), s);
        for (int i = 0; i < k; i++) sink_->OnImu(key_, s[i]);
        samples_ += k;
      }
    }
    ports_.clear();
    {
      std::lock_guard<std::mutex> g(retry_->m);
      retry_->until[key_] = clock_() + kReceiverRetryS;
    }
    done_ = true;
  }

  std::string key_;
  std::vector<std::unique_ptr<ReceiverPort>> ports_;
  std::function<double()> clock_;
  std::shared_ptr<RetryTable> retry_;
  ImuSink *sink_ = nullptr;
  std::thread thread_;
  bool started_ = false;
  std::atomic<bool> stop_{false}, done_{false};
  std::atomic<int64_t> samples_{0};
};

class ValveReceiverProvider : public ImuProvider {
 public:
  explicit ValveReceiverProvider(ValveReceiverOptions o) : o_(std::move(o)) {
    if (!o_.hid) o_.hid = PlatformReceiverHid();
    if (!o_.clock) o_.clock = [] { return platform::MonotonicSeconds(); };
  }

  std::string SourceFor(const HostDevice &device) override {
    if (device.receiver.empty()) return "";
    double now = o_.clock();
    if (!listed_ || now - list_time_ >= kReceiverListS) {
      list_ = o_.hid->Enumerate(kValveVendorId);
      list_time_ = now;
      listed_ = true;
    }
    for (const auto &d : list_)
      if (d.vendor_id == kValveVendorId && d.serial == device.receiver) return device.receiver;
    return "";
  }

  std::unique_ptr<ImuSource> Open(const std::string &key) override {
    if (key.empty()) return nullptr;
    double now = o_.clock();
    {
      std::lock_guard<std::mutex> g(retry_->m);
      auto it = retry_->until.find(key);
      if (it != retry_->until.end() && now < it->second) return nullptr;
    }
    list_ = o_.hid->Enumerate(kValveVendorId);
    list_time_ = now;
    listed_ = true;
    std::vector<std::unique_ptr<ReceiverPort>> ports;
    for (const auto &d : list_) {
      if (d.vendor_id != kValveVendorId || d.serial != key) continue;
      if (auto p = o_.hid->Open(d.path)) ports.push_back(std::move(p));
      if (!ports.empty() && !o_.all_interfaces) break;
    }
    if (ports.empty()) return nullptr;
    return std::make_unique<ReceiverSource>(key, std::move(ports), o_.clock, retry_);
  }

  bool Calibration(const std::string &, const std::string &, ImuCalibration *) override { return false; }

 private:
  ValveReceiverOptions o_;
  std::shared_ptr<RetryTable> retry_ = std::make_shared<RetryTable>();
  std::vector<platform::HidDeviceInfo> list_;
  double list_time_ = 0;
  bool listed_ = false;
};

}  // namespace

std::shared_ptr<ReceiverHid> PlatformReceiverHid() { return std::make_shared<PlatformHid>(); }

std::unique_ptr<ImuProvider> MakeValveReceiverProvider(ValveReceiverOptions options) {
  return std::make_unique<ValveReceiverProvider>(std::move(options));
}

std::unique_ptr<ImuProvider> MakeValveReceiverProvider() { return MakeValveReceiverProvider(ValveReceiverOptions()); }

}  // namespace lhsync
