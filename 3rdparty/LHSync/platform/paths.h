// Folders and path text for logs. Paths are UTF-8; Windows paths use '\'.
#pragma once
#include <string>

namespace lhsync {
namespace platform {

// Data folder: %LOCALAPPDATA%\LHSync (Windows); $XDG_DATA_HOME/LHSync, else ~/.local/share/LHSync (Linux).
std::string DataDir();

// The data folder as it is printed: "%LOCALAPPDATA%\LHSync" (Windows), "$XDG_DATA_HOME/LHSync" (Linux).
std::string DataDirLogName();

// Creates the folder and its missing parents. true when it exists afterwards.
bool CreateDirs(const std::string &path);

// Folder of the module that holds this code: the driver library when linked into it, else the executable.
std::string ModuleDir();

// Folder of the running executable.
std::string ExecutableDir();

// Path of openvrpaths.vrpath: %LOCALAPPDATA%\openvr\openvrpaths.vrpath (Windows);
// $XDG_CONFIG_HOME/openvr/openvrpaths.vrpath, else ~/.config/openvr/openvrpaths.vrpath (Linux).
std::string OpenVrPathsFile();

// SteamVR's config folder: the first entry of "config" in openvrpaths.vrpath. "" when the file or entry is missing.
std::string SteamVrConfigDir();
// As above, from the text of an openvrpaths.vrpath file.
std::string SteamVrConfigDirFromVrPaths(const std::string &json_text);

// Path text for logs and files, with no home-folder path and no account name.
std::string LogPath(const std::string &path);

// LogPath with the folders given; Windows comparison ignores case and treats '/' as '\'.
std::string LogPathWith(const std::string &path, const std::string &data_dir, const std::string &local_app_data,
                        const std::string &home, const std::string &account);

}  // namespace platform
}  // namespace lhsync
