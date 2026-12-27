// Install layout: <root>\lhsync\bin\win64\LHSync.exe, <root>\headset-parts\, <root>\adb\adb.exe.
#pragma once
#include <string>
#include <vector>

#include "core/util/modules.h"

namespace lhsync {
namespace setup {

// The first ancestor folder of exe_dir, 1 to 4 levels up, that holds a folder "headset-parts"; "" when none does.
std::string FindPayloadRoot(const std::string &exe_dir);

// <root>/headset-parts; "" for an empty root.
std::string PartsDir(const std::string &root);

// The modules built into this build with `version`, each with dir set to PartsDir(root).
std::vector<Module> BuiltinModulesAt(const std::string &root, const std::string &version);

// The modules folder: <data folder>/modules; "" without a data folder.
std::string ModulesDir();

// The adb program: Windows <root>\adb\adb.exe when it exists; Linux "adb" from PATH. "" when absent.
std::string FindAdb(const std::string &root);

}  // namespace setup
}  // namespace lhsync
