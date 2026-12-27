#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <thread>

#include "platform/platform.h"
#include "platform/run.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync::platform;

namespace {

std::string UniqueName(const char *prefix) {
  std::random_device rd;
  return std::string(prefix) + "-" + std::to_string((long long)CurrentPid()) + "-" + std::to_string(rd() % 1000000u);
}

std::string EnvOr(const char *name) {
  const char *v = getenv(name);
  return v ? std::string(v) : std::string();
}

bool Contains(const std::string &s, const std::string &part) {
#ifdef _WIN32
  std::string a = s, b = part;
  for (auto &c : a) c = (char)tolower((unsigned char)c);
  for (auto &c : b) c = (char)tolower((unsigned char)c);
  return !b.empty() && a.find(b) != std::string::npos;
#else
  return !part.empty() && s.find(part) != std::string::npos;
#endif
}

}  // namespace

TEST_CASE("clock") {
  double a = MonotonicSeconds();
  int64_t na = MonotonicNanoseconds();
  SleepMs(20);
  double b = MonotonicSeconds();
  int64_t nb = MonotonicNanoseconds();
  CHECK(b - a >= 0.015);
  CHECK(b - a < 5.0);
  CHECK(nb - na >= 15000000);
  CHECK(std::abs((double)na * 1e-9 - a) < 1.0);
  CHECK(WallSeconds() > 1700000000);
  std::string f = WallTimeForFileName();
  REQUIRE(f.size() == 15);
  CHECK(f[8] == '-');
}

TEST_CASE("address text") {
  uint32_t a = 0;
  CHECK(ParseIpv4("192.168.0.20", a));
  CHECK(a == 0xC0A80014u);
  CHECK(Ipv4ToString(a) == "192.168.0.20");
  CHECK(!ParseIpv4("192.168.0", a));
  CHECK(!ParseIpv4("192.168.0.256", a));
  CHECK(!ParseIpv4("192.168.0.1x", a));
  CHECK(!ParseIpv4("", a));
  CHECK(ResolveIpv4("127.0.0.1", a));
  CHECK(a == kIpv4Loopback);

  CHECK(LogAddress(0xC0A80014u) == "192.168.0.20");
  CHECK(LogAddress(0x0A000001u) == "10.0.0.1");
  CHECK(LogAddress(0xAC100001u) == "172.16.0.1");
  CHECK(LogAddress(0xAC1F0001u) == "172.31.0.1");
  CHECK(LogAddress(0xA9FE0101u) == "169.254.1.1");
  CHECK(LogAddress(kIpv4Loopback) == "127.0.0.1");
  CHECK(LogAddress(0xAC200001u) == "<public>");   // first address after 172.16/12
  CHECK(LogAddress(0x0B000001u) == "<public>");   // 11/8
  CHECK(LogAddress(0xC0A90001u) == "<public>");   // first address after 192.168/16
  CHECK(LogAddress(std::string("203.0.113.7")) == "<public>");
  CHECK(LogAddress(std::string("192.168.1.5")) == "192.168.1.5");
  CHECK(LogAddress(std::string("headset.lan")) == "<host>");
}

TEST_CASE("interface list") {
  auto list = ListIpv4Interfaces();
  REQUIRE(!list.empty());
  for (auto &i : list) {
    CHECK(i.broadcast == (i.address | ~i.netmask));
    CHECK(i.prefix_length >= 0);
    CHECK(i.prefix_length <= 32);
  }
}

TEST_CASE("tcp loopback") {
  TcpListener l;
  std::string err;
  REQUIRE_MESSAGE(l.Listen(kIpv4Loopback, 0, 4, &err), err);
  REQUIRE(l.port() != 0);

  TcpStream c;
  REQUIRE_MESSAGE(c.Connect(kIpv4Loopback, l.port(), 3.0, &err), err);
  TcpStream s;
  REQUIRE(l.Accept(s, 3.0));
  CHECK(s.peer_address() == kIpv4Loopback);

  char buf[64];
  CHECK(s.Read(buf, sizeof buf, 0.05) == 0);
  REQUIRE(c.WriteAll(std::string("P 1 100\n"), 1.0));
  int n = s.Read(buf, sizeof buf, 2.0);
  REQUIRE(n == 8);
  CHECK(std::string(buf, 8) == "P 1 100\n");

  REQUIRE(s.WriteAll(std::string("Q 1 100 200\n"), 1.0));
  std::string got;
  while (got.size() < 12) {
    n = c.Read(buf, sizeof buf, 2.0);
    REQUIRE(n > 0);
    got.append(buf, (size_t)n);
  }
  CHECK(got == "Q 1 100 200\n");

  // Large write: 4 MiB through a reader thread.
  std::string big(4 << 20, 'x');
  std::atomic<size_t> total{0};
  std::thread reader([&] {
    char rb[65536];
    while (total < big.size()) {
      int r = s.Read(rb, sizeof rb, 5.0);
      if (r <= 0) break;
      total += (size_t)r;
    }
  });
  CHECK(c.WriteAll(big, 10.0));
  reader.join();
  CHECK(total == big.size());

  c.Close();
  CHECK(s.Read(buf, sizeof buf, 2.0) == -1);

  TcpStream refused;
  TcpListener closed_port;
  REQUIRE(closed_port.Listen(kIpv4Loopback, 0));
  uint16_t port = closed_port.port();
  closed_port.Close();
  CHECK(!refused.Connect(kIpv4Loopback, port, 2.0, &err));
  CHECK(!err.empty());
}

TEST_CASE("udp loopback") {
  UdpSocket a, b;
  std::string err;
  REQUIRE_MESSAGE(a.Open(kIpv4Any, 0, true, &err), err);
  REQUIRE_MESSAGE(b.Open(kIpv4Loopback, 0, false, &err), err);
  char buf[256];
  CHECK(b.RecvFrom(buf, sizeof buf, 0.05, nullptr, nullptr) == 0);
  REQUIRE(a.SendTo(kIpv4Loopback, b.port(), std::string("QLHS?")));
  uint32_t from = 0;
  uint16_t from_port = 0;
  int n = b.RecvFrom(buf, sizeof buf, 2.0, &from, &from_port);
  REQUIRE(n == 5);
  CHECK(std::string(buf, 5) == "QLHS?");
  CHECK(from == kIpv4Loopback);
  CHECK(from_port == a.port());
  REQUIRE(b.SendTo(from, from_port, std::string("QLHS 1 LHB-00000001 47280 model")));
  n = a.RecvFrom(buf, sizeof buf, 2.0, nullptr, nullptr);
  CHECK(n == 31);
}

TEST_CASE("shared memory reader") {
  std::string name = UniqueName("lhsync-test-map");
  SharedMemoryReader r;
  CHECK(!r.Open(name));
  CHECK(!r.is_open());
  const char text[] = "room mapping test";
#ifdef _WIN32
  std::wstring wname = L"Local\\" + std::wstring(name.begin(), name.end());
  HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, wname.c_str());
  REQUIRE(m != nullptr);
  void *view = MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, 4096);
  REQUIRE(view != nullptr);
  memcpy(view, text, sizeof text);
#else
  std::string full = "/" + name;
  int fd = shm_open(full.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
  REQUIRE(fd >= 0);
  REQUIRE(ftruncate(fd, 4096) == 0);
  void *view = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  REQUIRE(view != MAP_FAILED);
  memcpy(view, text, sizeof text);
#endif
  REQUIRE(r.Open(name));
  CHECK(r.size() >= 4096);
  CHECK(memcmp(r.data(), text, sizeof text) == 0);
  ((char *)view)[0] = 'R';
  CHECK(((const char *)r.data())[0] == 'R');
  r.Close();
  CHECK(!r.is_open());
#ifdef _WIN32
  UnmapViewOfFile(view);
  CloseHandle(m);
#else
  munmap(view, 4096);
  close(fd);
  shm_unlink(full.c_str());
#endif
  CHECK(!r.Open(name));
#ifdef _WIN32
  CHECK(OpenHouseRoomMappingName() == "openhouse-room");
#else
  CHECK(OpenHouseRoomMappingName() == "openhouse-room-" + std::to_string((unsigned long)getuid()));
#endif
}

TEST_CASE("paths") {
  std::string data = DataDir();
  REQUIRE(!data.empty());
  CHECK(data.size() > 6);
  CHECK(data.compare(data.size() - 6, 6, "LHSync") == 0);
#ifdef _WIN32
  CHECK(DataDirLogName() == "%LOCALAPPDATA%\\LHSync");
  std::string home = EnvOr("USERPROFILE");
  std::string account = EnvOr("USERNAME");
  std::string log_file = data + "\\lhsync.log";
#else
  CHECK(DataDirLogName() == "$XDG_DATA_HOME/LHSync");
  std::string home = EnvOr("HOME");
  std::string account = EnvOr("USER");
  std::string log_file = data + "/lhsync.log";
#endif
  std::string shown = LogPath(log_file);
  CHECK(shown.compare(0, DataDirLogName().size(), DataDirLogName()) == 0);
  CHECK(shown.size() == DataDirLogName().size() + 11);
  if (home.size() > 1) CHECK(!Contains(shown, home));
  if (account.size() > 1) CHECK(!Contains(shown, account));

  std::string other = LogPath(home + (home.empty() ? "" : "/") + "Documents/notes.txt");
  if (home.size() > 1) CHECK(!Contains(other, home));
  if (account.size() > 1) CHECK(!Contains(other, account));

  CHECK(!ExecutableDir().empty());
  CHECK(!ModuleDir().empty());
  CHECK(!OpenVrPathsFile().empty());
  CHECK(OpenVrPathsFile().find("openvrpaths.vrpath") != std::string::npos);
}

TEST_CASE("log path rendering with synthetic folders") {
#ifdef _WIN32
  const std::string home = "D:\\Profiles\\acct01";
  const std::string lad = home + "\\AppData\\Local";
  const std::string data = lad + "\\LHSync";
  CHECK(LogPathWith(data + "\\room.json", data, lad, home, "acct01") == "%LOCALAPPDATA%\\LHSync\\room.json");
  CHECK(LogPathWith("d:/profiles/ACCT01/appdata/local/LHSync/x", data, lad, home, "acct01") ==
        "%LOCALAPPDATA%\\LHSync\\x");
  CHECK(LogPathWith(data + "/recordings/a.lhrec", data, lad, home, "acct01") ==
        "%LOCALAPPDATA%\\LHSync\\recordings\\a.lhrec");
  CHECK(LogPathWith(lad + "\\openvr\\openvrpaths.vrpath", data, lad, home, "acct01") ==
        "%LOCALAPPDATA%\\openvr\\openvrpaths.vrpath");
  CHECK(LogPathWith(home + "\\Desktop\\a.lhrec", data, lad, home, "acct01") == "%USERPROFILE%\\Desktop\\a.lhrec");
  CHECK(LogPathWith("E:\\Games\\acct01\\Steam\\config", data, lad, home, "acct01") == "E:\\Games\\<user>\\Steam\\config");
  CHECK(LogPathWith("E:\\Games\\acct011\\x", data, lad, home, "acct01") == "E:\\Games\\acct011\\x");
  CHECK(LogPathWith(data + "x\\y", data, lad, home, "") == "%LOCALAPPDATA%\\LHSyncx\\y");
#else
  const std::string home = "/srv/accounts/acct01";
  const std::string data = home + "/.local/share/LHSync";
  CHECK(LogPathWith(data + "/room.json", data, "", home, "acct01") == "$XDG_DATA_HOME/LHSync/room.json");
  CHECK(LogPathWith(data, data, "", home, "acct01") == "$XDG_DATA_HOME/LHSync");
  CHECK(LogPathWith(home + "/.steam/steam/config", data, "", home, "acct01") == "~/.steam/steam/config");
  CHECK(LogPathWith("/mnt/acct01/x", data, "", home, "acct01") == "/mnt/<user>/x");
  CHECK(LogPathWith(home + "x/y", data, "", home, "") == home + "x/y");
#endif
}

TEST_CASE("steamvr config folder from openvrpaths.vrpath") {
  CHECK(SteamVrConfigDirFromVrPaths("{\"config\":[\"D:\\\\Steam\\\\config\"],\"runtime\":[\"D:\\\\SteamVR\"]}") ==
        "D:\\Steam\\config");
  CHECK(SteamVrConfigDirFromVrPaths("{\"runtime\":[]}").empty());
  CHECK(SteamVrConfigDirFromVrPaths("{\"config\":[]}").empty());
  CHECK(SteamVrConfigDirFromVrPaths("{ broken").empty());
}

TEST_CASE("command line quoting") {
  CHECK(QuoteCommandLine("C:\\a b\\x.exe", {"--server", "123"}) == "\"C:\\a b\\x.exe\" --server 123");
  CHECK(QuoteCommandLine("x", {"a b", ""}) == "\"x\" \"a b\" \"\"");
  CHECK(QuoteCommandLine("x", {"say \"hi\""}) == "\"x\" \"say \\\"hi\\\"\"");
  CHECK(QuoteCommandLine("x", {"D:\\dir with space\\"}) == "\"x\" \"D:\\dir with space\\\\\"");
  CHECK(QuoteCommandLine("x", {"D:\\plain\\"}) == "\"x\" D:\\plain\\");
}

TEST_CASE("process start and exit") {
  CHECK(CurrentPid() > 0);
  CHECK(ProcessAlive(CurrentPid()));

  std::random_device rd;
  std::filesystem::path dir = std::filesystem::temp_directory_path() / ("lhsync-test-" + std::to_string(rd()));
  std::filesystem::create_directories(dir);
  std::string marker = (dir / "child.txt").string();
#ifdef _WIN32
  std::string exe = ExecutableDir() + "\\test_platform.exe";
#else
  std::string exe = ExecutableDir() + "/test_platform";
#endif
  REQUIRE(std::filesystem::exists(exe));
  Pid pid = 0;
  std::string err;
  REQUIRE_MESSAGE(StartDetached(exe, {"--child", marker, "400"}, dir.string(), &pid, &err), err);
  CHECK(pid > 0);
  CHECK(pid != CurrentPid());
  CHECK(ProcessAlive(pid));
#ifdef _WIN32
  CHECK(ProcessRunning("test_platform.exe"));
  CHECK(ProcessRunning("TEST_PLATFORM.EXE"));
#else
  CHECK(ProcessRunning("test_platform"));
#endif
  CHECK_FALSE(ProcessRunning("lhsync-no-such-process"));
  CHECK_FALSE(ProcessRunning(""));
  CHECK(!WaitProcessExit(pid, 0.05));
  CHECK(WaitProcessExit(pid, 15.0));
  CHECK(!ProcessAlive(pid));

  std::ifstream f(marker, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  CHECK(text.compare(0, 6, "child ") == 0);
  std::error_code ec;
  CHECK(std::filesystem::equivalent(std::filesystem::path(text.substr(6)), dir, ec));
  f.close();
  std::filesystem::remove_all(dir, ec);

  CHECK(!StartDetached(exe + ".missing", {}, "", nullptr, &err));
}

#ifdef __linux__
TEST_CASE("a console script runs in its folder, also when the terminal starts in another") {
  namespace fs = std::filesystem;
  std::random_device rd;
  fs::path root = fs::temp_directory_path() / ("lhsync-test-" + std::to_string(rd()));
  fs::path dir = root / "it's here", bin = root / "bin";
  fs::create_directories(dir);
  fs::create_directories(bin);
  std::ofstream(dir / "payload") << "x";
  // A terminal that starts its command in /, as wezterm does in the home folder.
  std::ofstream(bin / "x-terminal-emulator") << "#!/bin/sh\ncd /\nshift\nexec \"$@\" </dev/null\n";
  fs::permissions(bin / "x-terminal-emulator", fs::perms::owner_all);
  const std::string path = EnvOr("PATH");
  setenv("PATH", (bin.string() + ":" + path).c_str(), 1);
  std::string err;
  bool started = StartConsoleScript("cp payload copied", dir.string(), &err);
  setenv("PATH", path.c_str(), 1);
  REQUIRE_MESSAGE(started, err);
  for (int i = 0; i < 500 && !fs::exists(dir / "copied"); i++) SleepMs(10);
  CHECK(fs::exists(dir / "copied"));
  std::error_code ec;
  fs::remove_all(root, ec);
}
#endif

TEST_CASE("single instance") {
  std::string name = UniqueName("lhsync-test-app");
  std::atomic<int> signals{0};
  SingleInstance first;
  std::string err;
  REQUIRE_MESSAGE(first.Acquire(name, [&] { signals++; }, &err), err);
  CHECK(first.held());

  SingleInstance second;
  CHECK(!second.Acquire(name, [] {}, &err));
  CHECK(!second.held());
  double end = MonotonicSeconds() + 5.0;
  while (signals == 0 && MonotonicSeconds() < end) SleepMs(10);
  CHECK(signals == 1);

  first.Release();
  CHECK(!first.held());
  SingleInstance third;
  CHECK(third.Acquire(name, nullptr, &err));
#ifdef _WIN32
  CHECK(AppInstanceName() == "LHSync-app");
#else
  CHECK(AppInstanceName() == "lhsync-app-" + std::to_string((unsigned long)getuid()));
#endif
}

TEST_CASE("hid") {
  CHECK(HidSupported());
  for (auto &d : HidEnumerate(0x28de)) CHECK(d.vendor_id == 0x28de);
  HidReader r;
  std::string err;
  CHECK(!r.Open("no-such-device", &err));
  CHECK(!err.empty());
  CHECK(!r.is_open());
  uint8_t buf[8];
  CHECK(r.Read(buf, sizeof buf, 0.01) == -1);
}
