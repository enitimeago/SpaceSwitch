#include "app/fixture_host.h"

#include <cstdio>

#include "core/util/json.h"

namespace lhsync {

using pages::Command;

void FixtureHost::OnCommand(const Command &c) {
  std::printf("%s\n", pages::ActionOf(c).c_str());
  std::fflush(stdout);
  pages::StatusModel &s = model_.status;
  switch (c.kind) {
    case Command::Set: {
      JVal v;
      if (!JParse(c.value, v)) break;
      if (s.settings.t != JVal::Obj) s.settings.t = JVal::Obj;
      bool found = false;
      for (auto &kv : s.settings.o)
        if (kv.first == c.key) {
          kv.second = v;
          found = true;
        }
      if (!found) s.settings.o.emplace_back(c.key, v);
      break;
    }
    case Command::Pause:
      s.paused = c.on;
      if (c.on && s.state == "aligned") s.state = "paused";
      if (!c.on && s.state == "paused") s.state = "aligned";
      break;
    case Command::ChooseHeadset:
      s.headset_choice = c.id == "auto" ? "" : c.id;
      for (auto &cd : s.candidates)
        if (cd.id == c.id) {
          s.headset_model = cd.model;
          s.headset_id = cd.id;
          s.headset_address = cd.address;
        }
      break;
    case Command::SetupChooseDevice:
      model_.setup.chosen_serial = c.id;
      break;
    default:
      break;
  }
}

}  // namespace lhsync
