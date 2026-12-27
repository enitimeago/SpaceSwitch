#include "service/imu/doorman_receiver.h"

#include <atomic>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include "platform/clock.h"
#include "service/imu/doorman_report.h"

namespace lhsync {

namespace {

std::string Upper(const std::string &s) {
  std::string out = s;
  for (char &c : out)
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  return out;
}

bool IsDongle(const platform::HidDeviceInfo &d, const std::string &upper_serial) {
  return d.vendor_id == kDoormanVendorId && d.product_id == kDoormanProductId && !d.serial.empty() &&
         Upper(d.serial) == upper_serial;
}

// One open source of a slot. Its sink is called with mutex held and active true.
struct SlotState {
  std::string key;
  int slot = 0;
  ImuSink *sink = nullptr;
  std::mutex mutex;
  std::atomic<bool> active{false};
  std::atomic<bool> done{false};
  std::atomic<int64_t> samples{0};
};

class Dongle;

// Shared by the provider and its dongles. Keys: upper-case USB serial.
struct DongleTable {
  std::mutex m;
  std::map<std::string, std::weak_ptr<Dongle>> dongles;
  std::map<std::string, double> retry_until;
};

// One run of a dongle's reader threads (one per interface), which share one parser.
struct ReaderRun {
  std::atomic<bool> stop{false};
  std::mutex m;  // parser
  DoormanParser parser;
};

// The dongle whose reader thread this is; null on other threads.
thread_local const Dongle *tls_reader = nullptr;

class Dongle : public std::enable_shared_from_this<Dongle> {
 public:
  Dongle(std::string upper_serial, const DoormanOptions &o, std::shared_ptr<DongleTable> table)
      : serial_(std::move(upper_serial)), o_(o), table_(std::move(table)) {}

  ~Dongle() {
    for (auto &t : threads_) {
      if (!t.joinable()) continue;
      if (t.get_id() == std::this_thread::get_id())
        t.detach();
      else
        t.join();
    }
  }

  bool failed() const {
    std::lock_guard<std::mutex> g(m_);
    return failed_;
  }

  // Registers a started source; starts the reader threads when they are not running.
  bool Add(const std::shared_ptr<SlotState> &st) {
    std::lock_guard<std::mutex> g(m_);
    if (failed_) return false;
    if (!running_) {
      std::vector<std::unique_ptr<ReceiverPort>> ports;
      for (const auto &d : o_.hid->Enumerate(kDoormanVendorId)) {
        if (!IsDongle(d, serial_)) continue;
        if (auto p = o_.hid->Open(d.path)) ports.push_back(std::move(p));
      }
      if (ports.empty()) return false;
      auto run = std::make_shared<ReaderRun>();
      run_ = run;
      running_ = true;
      auto self = shared_from_this();
      for (auto &p : ports)
        threads_.emplace_back([self, run, port = std::move(p)]() mutable { self->ReadPort(std::move(port), *run); });
    }
    st->active = true;
    slots_.push_back(st);
    return true;
  }

  // Unregisters a source. No sink call of it runs or starts after it returns.
  void Remove(const std::shared_ptr<SlotState> &st) {
    std::vector<std::thread> ts;
    {
      std::lock_guard<std::mutex> g(m_);
      for (size_t i = 0; i < slots_.size(); i++)
        if (slots_[i] == st) {
          slots_.erase(slots_.begin() + (std::ptrdiff_t)i);
          break;
        }
      st->active = false;
      if (slots_.empty() && running_) {
        if (run_) run_->stop = true;
        running_ = false;
        ts = std::move(threads_);
        threads_.clear();
      }
    }
    if (tls_reader != this) {
      std::lock_guard<std::mutex> wait(st->mutex);
    }
    for (auto &t : ts) {
      if (!t.joinable()) continue;
      if (tls_reader == this)  // from a sink, on a reader thread
        t.detach();
      else
        t.join();
    }
  }

 private:
  // Reads one interface until the run stops or a read fails (the dongle fails); its reports go to the run's parser.
  void ReadPort(std::unique_ptr<ReceiverPort> port, ReaderRun &run) {
    tls_reader = this;
    uint8_t buf[kDoormanReportBytes];
    std::vector<std::pair<int, ImuSample>> got;
    std::vector<std::shared_ptr<SlotState>> targets;
    bool gone = false;
    while (!run.stop) {
      int n = port->Read(buf, sizeof buf, kDoormanReadS);
      if (n < 0) {
        gone = true;
        break;
      }
      if (n == 0) continue;
      const double arrival = o_.clock();
      const uint8_t *r = buf;
      size_t len = (size_t)n;
      if (o_.report_id_byte) {
        r++;
        len--;
      }
      got.clear();
      {
        std::lock_guard<std::mutex> g(run.m);
        run.parser.Feed(r, len, [&](int slot, const uint8_t *f, size_t fn) {
          ImuSample s;
          if (DecodeDoormanImu(f, fn, arrival, &s)) got.push_back({slot, s});
        });
      }
      for (const auto &e : got) Deliver(e.first, e.second, run.stop, targets);
    }
    port.reset();
    if (gone) {
      run.stop = true;
      Fail();
    }
    tls_reader = nullptr;
  }

  // Gives a sample of a slot to the slot's active sources.
  void Deliver(int slot, const ImuSample &s, const std::atomic<bool> &stop,
               std::vector<std::shared_ptr<SlotState>> &targets) {
    targets.clear();
    {
      std::lock_guard<std::mutex> g(m_);
      if (stop) return;
      for (const auto &st : slots_)
        if (st->slot == slot) targets.push_back(st);
    }
    for (const auto &st : targets) {
      std::lock_guard<std::mutex> g(st->mutex);
      if (!st->active) continue;
      st->sink->OnImu(st->key, s);
      st->samples++;
    }
  }

  void Fail() {
    {
      std::lock_guard<std::mutex> g(table_->m);
      table_->retry_until[serial_] = o_.clock() + kDoormanRetryS;
      auto it = table_->dongles.find(serial_);
      if (it != table_->dongles.end() && it->second.lock().get() == this) table_->dongles.erase(it);
    }
    std::lock_guard<std::mutex> g(m_);
    failed_ = true;
    for (const auto &st : slots_) st->done = true;
  }

  const std::string serial_;
  const DoormanOptions o_;
  std::shared_ptr<DongleTable> table_;
  mutable std::mutex m_;  // slots_, running_, failed_, threads_, run_
  std::vector<std::shared_ptr<SlotState>> slots_;
  bool running_ = false;
  bool failed_ = false;
  std::vector<std::thread> threads_;
  std::shared_ptr<ReaderRun> run_;
};

class DoormanSource : public ImuSource {
 public:
  DoormanSource(std::string key, int slot, std::shared_ptr<Dongle> dongle) : dongle_(std::move(dongle)) {
    st_->key = std::move(key);
    st_->slot = slot;
  }
  ~DoormanSource() override { Stop(); }

  std::string Key() const override { return st_->key; }

  bool Start(ImuSink *sink) override {
    if (started_ || !sink) return false;
    started_ = true;
    st_->sink = sink;
    if (!dongle_->Add(st_)) {
      st_->done = true;
      return false;
    }
    return true;
  }

  void Stop() override {
    if (started_ && !stopped_) dongle_->Remove(st_);
    stopped_ = true;
    st_->done = true;
  }

  bool Done() const override { return st_->done; }
  int64_t Samples() const override { return st_->samples; }

 private:
  std::shared_ptr<SlotState> st_ = std::make_shared<SlotState>();
  std::shared_ptr<Dongle> dongle_;
  bool started_ = false;
  bool stopped_ = false;
};

class DoormanProvider : public ImuProvider {
 public:
  explicit DoormanProvider(DoormanOptions o) : o_(std::move(o)) {
    if (!o_.hid) o_.hid = PlatformReceiverHid();
    if (!o_.clock) o_.clock = [] { return platform::MonotonicSeconds(); };
  }

  std::string SourceFor(const HostDevice &device) override {
    std::string serial;
    int slot = 0;
    if (!ParseDoormanReceiver(device.receiver, &serial, &slot)) return "";
    double now = o_.clock();
    if (!listed_ || now - list_time_ >= kDoormanListS) List(now);
    return Present(Upper(serial)) ? device.receiver : "";
  }

  std::unique_ptr<ImuSource> Open(const std::string &key) override {
    std::string serial;
    int slot = 0;
    if (!ParseDoormanReceiver(key, &serial, &slot)) return nullptr;
    const std::string upper = Upper(serial);
    double now = o_.clock();
    {
      std::lock_guard<std::mutex> g(table_->m);
      auto it = table_->retry_until.find(upper);
      if (it != table_->retry_until.end() && now < it->second) return nullptr;
    }
    List(now);
    if (!Present(upper)) return nullptr;
    std::shared_ptr<Dongle> dongle;
    {
      std::lock_guard<std::mutex> g(table_->m);
      auto &w = table_->dongles[upper];
      dongle = w.lock();
      if (!dongle || dongle->failed()) {
        dongle = std::make_shared<Dongle>(upper, o_, table_);
        w = dongle;
      }
    }
    return std::make_unique<DoormanSource>(key, slot, std::move(dongle));
  }

  bool Calibration(const std::string &, const std::string &, ImuCalibration *) override { return false; }

 private:
  void List(double now) {
    list_ = o_.hid->Enumerate(kDoormanVendorId);
    list_time_ = now;
    listed_ = true;
  }

  bool Present(const std::string &upper_serial) const {
    for (const auto &d : list_)
      if (IsDongle(d, upper_serial)) return true;
    return false;
  }

  DoormanOptions o_;
  std::shared_ptr<DongleTable> table_ = std::make_shared<DongleTable>();
  std::vector<platform::HidDeviceInfo> list_;
  double list_time_ = 0;
  bool listed_ = false;
};

}  // namespace

bool ParseDoormanReceiver(const std::string &name, std::string *usb_serial, int *slot) {
  const std::string prefix = kDoormanReceiverPrefix;
  if (name.size() < prefix.size() + 3 || name.compare(0, prefix.size(), prefix) != 0) return false;
  size_t n = name.size();
  char d = name[n - 1];
  if (name[n - 2] != '/' || d < '0' || d > '9') return false;
  std::string serial = name.substr(prefix.size(), n - 2 - prefix.size());
  if (serial.empty() || serial.find('/') != std::string::npos) return false;
  if (usb_serial) *usb_serial = serial;
  if (slot) *slot = d - '0';
  return true;
}

std::unique_ptr<ImuProvider> MakeDoormanProvider(DoormanOptions options) {
  return std::make_unique<DoormanProvider>(std::move(options));
}

std::unique_ptr<ImuProvider> MakeDoormanProvider() { return MakeDoormanProvider(DoormanOptions()); }

}  // namespace lhsync
