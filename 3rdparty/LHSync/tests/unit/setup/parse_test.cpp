// Output parsers, command forms, the user@address validation and the scp and ssh command lines.
#include "app/setup/adb.h"
#include "app/setup/probe.h"
#include "app/setup/root_module.h"
#include "app/setup/ssh.h"
#include "third_party/doctest/doctest.h"

using namespace lhsync::setup;

TEST_CASE("devices -l output") {
  std::string out =
      "* daemon not running; starting now at tcp:5037\n"
      "* daemon started successfully\n"
      "List of devices attached\n"
      "1WMHH000000001         device usb:1-1 product:seacliff model:Quest_Pro device:seacliff transport_id:1\n"
      "1WMHH000000002\tunauthorized usb:1-2 transport_id:2\n"
      "192.168.1.20:5555      offline\n"
      "\n";
  std::vector<AdbDeviceLine> d = ParseDevices(out);
  REQUIRE(d.size() == 3);
  CHECK(d[0].serial == "1WMHH000000001");
  CHECK(d[0].state == "device");
  CHECK(d[0].device == "seacliff");
  CHECK(d[0].model == "Quest_Pro");
  CHECK(d[1].state == "unauthorized");
  CHECK(d[2].state == "offline");
  CHECK(ParseDevices("List of devices attached\n\n").empty());
  CHECK(ParseDevices("").empty());
}

TEST_CASE("mdns services output") {
  std::vector<AdbMdnsService> s = ParseMdnsServices(
      "List of discovered mdns services\n"
      "adb-1WMHH000000001-Xy12Ab\t_adb._tcp\t192.168.1.20:5555\n"
      "adb-1WMHH000000002-Cd34Ef\t_adb-tls-connect._tcp.\t192.168.1.21:37000\r\n"
      "* daemon started successfully\n"
      "broken\t_adb._tcp\n"
      "nohost\t_adb._tcp\t192.168.1.22\n");
  REQUIRE(s.size() == 2);
  CHECK(s[0].instance == "adb-1WMHH000000001-Xy12Ab");
  CHECK(s[0].type == "_adb._tcp");
  CHECK(s[0].address == "192.168.1.20:5555");
  CHECK(s[1].type == "_adb-tls-connect._tcp");
  CHECK(s[1].address == "192.168.1.21:37000");
  CHECK(ParseMdnsServices("List of discovered mdns services\n\n").empty());
  CHECK(ParseMdnsServices("").empty());
}

TEST_CASE("getprop, su -c id, versions") {
  CHECK(ParseGetprop("seacliff\r\n") == "seacliff");
  CHECK(ParseGetprop("\n\n") == "");
  CHECK(RootGranted("uid=0(root) gid=0(root)\n"));
  CHECK_FALSE(RootGranted("Permission denied\n"));
  CHECK_FALSE(RootGranted("uid=2000(shell) gid=2000(shell)\n"));
  CHECK(ParseClientVersion("Android Debug Bridge version 1.0.41\nVersion 35.0.2\n") == 41);
  CHECK(ParseClientVersion("garbage") == 0);
  CHECK(ParseServerVersion("OKAY00040029") == 41);
  CHECK(ParseServerVersion("OKAY00040028") == 40);
  CHECK(ParseServerVersion("FAIL0004xxxx") == 0);
  CHECK(ParseServerVersion("OKAY0004") == 0);
  CHECK(LastLine("- Copying\n! Installation failed\n\n") == "! Installation failed");
  CHECK(LastLine("") == "");
}

TEST_CASE("Magisk command forms") {
  CHECK(RootCheckCommand() == "su -c id");
  const std::string p = kPushPath;
  CHECK(p == "/sdcard/Download/LHSync-part.zip");
  CHECK(InstallCommand(p) == "su -c 'magisk --install-module /sdcard/Download/LHSync-part.zip'");
  CHECK(RemoveCommand(p) == "rm -f /sdcard/Download/LHSync-part.zip");
  CHECK(StartCommand("lhsync") ==
        "su -c 'setsid sh /data/adb/modules_update/lhsync/service.sh </dev/null >/dev/null 2>&1 &'");
  CHECK(PidofCommand() == "su -c 'pidof lhsyncd'");
  CHECK(ModulePropCommand("lhsync") == "su -c 'cat /data/adb/modules/lhsync/module.prop'");
  CHECK(ModulePropCommand("lhsync", true) == "su -c 'cat /data/adb/modules_update/lhsync/module.prop'");
  CHECK(ModulePropVersion("id=lhsync\nversion=v2.0.0\nversionCode=200\n") == "2.0.0");
  CHECK(ModulePropVersion("id=lhsync\n") == "");
}

TEST_CASE("discovery reply") {
  DiscoveryReply r;
  REQUIRE(ParseDiscoveryReply("QLHS 1 1WMHH000000001 47280 Quest_Pro capturing part=2.0.0 peers=192.168.1.10", r));
  CHECK(r.serial == "1WMHH000000001");
  CHECK(r.tcp_port == 47280);
  CHECK(r.model == "Quest Pro");
  CHECK(r.state == "capturing");
  CHECK(r.part == "2.0.0");
  REQUIRE(ParseDiscoveryReply("QLHS 1 1WMHH000000001 47280 Quest_Pro idle", r));
  CHECK(r.part == "");
  CHECK_FALSE(ParseDiscoveryReply("QLHS?", r));
  CHECK_FALSE(ParseDiscoveryReply("QLHS 2 x 47280 m idle", r));
  CHECK_FALSE(ParseDiscoveryReply("QLHS 1 x port m idle", r));
}

TEST_CASE("user@address validation") {
  CHECK(ValidSshTarget("deck@192.168.1.20"));
  CHECK(ValidSshTarget("deck@steamdeck.local"));
  CHECK(ValidSshTarget("a_b-c.d@host-1"));
  CHECK_FALSE(ValidSshTarget(""));
  CHECK_FALSE(ValidSshTarget("192.168.1.20"));        // no @
  CHECK_FALSE(ValidSshTarget("deck@@192.168.1.20"));  // two @
  CHECK_FALSE(ValidSshTarget("deck@a@b"));
  CHECK_FALSE(ValidSshTarget("@192.168.1.20"));
  CHECK_FALSE(ValidSshTarget("deck@"));
  CHECK_FALSE(ValidSshTarget("deck @192.168.1.20"));  // space
  CHECK_FALSE(ValidSshTarget("deck@192.168.1.20 -o"));
  CHECK_FALSE(ValidSshTarget("\"deck\"@192.168.1.20"));  // quote
  CHECK_FALSE(ValidSshTarget("deck'@192.168.1.20"));
  CHECK_FALSE(ValidSshTarget("-oProxyCommand=x@h"));     // option-like
  CHECK_FALSE(ValidSshTarget("deck@-oProxyCommand=x"));
  CHECK_FALSE(ValidSshTarget("deck@h&calc"));
  CHECK_FALSE(ValidSshTarget("deck@h;ls"));
  CHECK_FALSE(ValidSshTarget("deck@h|x"));
  CHECK_FALSE(ValidSshTarget("deck@h%PATH%"));
  CHECK_FALSE(ValidSshTarget("deck@h$x"));
}

TEST_CASE("scp and ssh command lines") {
  const std::string file = "LHSync-frame.tar.gz", script = "LHSync-frame/install.sh", target = "deck@192.168.1.20";
  std::vector<std::string> scp = ScpArgs(file, target);
  REQUIRE(scp.size() == 2);
  CHECK(scp[0] == "LHSync-frame.tar.gz");
  CHECK(scp[1] == "deck@192.168.1.20:/tmp/");
  std::string remote = RemoteCommand(file, script);
  CHECK(remote == "cd /tmp && tar -xzf LHSync-frame.tar.gz && cd LHSync-frame && sh ./install.sh");
  CHECK(RemoteCommand(file, "install.sh") == "cd /tmp && tar -xzf LHSync-frame.tar.gz && sh ./install.sh");
  std::vector<std::string> ssh = SshArgs(target, remote);
  REQUIRE(ssh.size() == 3);
  CHECK(ssh[0] == "-t");
  CHECK(ssh[1] == target);
  CHECK(ssh[2] == remote);
  CHECK(ConsoleScript(file, script, target) ==
        "scp \"LHSync-frame.tar.gz\" \"deck@192.168.1.20:/tmp/\" && "
        "ssh \"-t\" \"deck@192.168.1.20\" "
        "\"cd /tmp && tar -xzf LHSync-frame.tar.gz && cd LHSync-frame && sh ./install.sh\"");
  CHECK(ConsoleScript(file, script, "deck@h&x").empty());
  CHECK(ConsoleScript("../x.tar.gz", script, target).empty());
  CHECK(ConsoleScript(file, "../install.sh", target).empty());
  CHECK(ConsoleScript(file, "/etc/x.sh", target).empty());
  CHECK_FALSE(ValidFileName("-x.tar.gz"));
  CHECK_FALSE(ValidFileName("a b.tar.gz"));
  CHECK(ValidScriptPath("LHSync-frame/install.sh"));
}

TEST_CASE("ssh install: a relay key file goes to the headset with the part") {
  const std::string file = "LHSync-frame.tar.gz", script = "LHSync-frame/install.sh", target = "deck@192.168.1.20";
#ifdef _WIN32
  const std::string path = "D:\\data\\LH Sync & Co\\relay.key";
#else
  const std::string path = "/var/lib/lh sync/relay.key";
#endif
  SshRelayKey key{path, "--relay-key-file"};
  CHECK(ValidRelayKey(SshRelayKey()));
  CHECK(ValidRelayKey(key));
  CHECK(FileNameOf(path) == "relay.key");
  CHECK(FileNameOf("relay.key") == "relay.key");
  CHECK(FileNameOf("a/b\\c.key") == "c.key");

  std::vector<std::string> scp = ScpArgs(file, target, path);
  REQUIRE(scp.size() == 3);
  CHECK(scp[0] == file);
  CHECK(scp[1] == path);
  CHECK(scp[2] == "deck@192.168.1.20:/tmp/");
  CHECK(RemoteCommand(file, script, key) ==
        "(cd /tmp && tar -xzf LHSync-frame.tar.gz && cd LHSync-frame && sh ./install.sh --relay-key-file "
        "/tmp/relay.key); rm -f /tmp/relay.key");
  CHECK(ConsoleScript(file, script, target, key) ==
        "scp \"LHSync-frame.tar.gz\" \"" + path + "\" \"deck@192.168.1.20:/tmp/\" && "
        "ssh \"-t\" \"deck@192.168.1.20\" "
        "\"(cd /tmp && tar -xzf LHSync-frame.tar.gz && cd LHSync-frame && sh ./install.sh --relay-key-file "
        "/tmp/relay.key); rm -f /tmp/relay.key\"");
  CHECK(ConsoleScript(file, script, target, SshRelayKey()) == ConsoleScript(file, script, target));

  // A path or an option that a command line would read as something else: no script.
  for (const char *bad : {"relay\".key", "%TEMP%/relay.key", "$HOME/relay.key", "`id`/relay.key", "dir/-relay.key",
                          "dir/.relay.key", "dir/relay key", "dir/"}) {
    INFO(bad);
    CHECK_FALSE(ValidRelayKey(SshRelayKey{bad, "--relay-key-file"}));
    CHECK(ConsoleScript(file, script, target, SshRelayKey{bad, "--relay-key-file"}).empty());
  }
  for (const char *bad : {"relay-key-file", "-k", "--", "--Relay", "--relay key", "--relay;id", ""}) {
    INFO(bad);
    CHECK_FALSE(ValidRelayKey(SshRelayKey{path, bad}));
  }
  CHECK_FALSE(ValidRelayKey(SshRelayKey{"", "--relay-key-file"}));
#ifndef _WIN32
  CHECK_FALSE(ValidRelayKey(SshRelayKey{"/var/lib/a\\b/relay.key", "--relay-key-file"}));
#endif
}
