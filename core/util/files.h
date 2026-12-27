// Whole-file reads, atomic writes and the invalid-file rule.
#pragma once
#include <cstdio>
#include <string>

namespace lhsync {

// Contents of path into out. false when the file cannot be opened or read.
bool ReadFile(const std::string &path, std::string &out);

// Writes text to <path>.tmp, then renames <path>.tmp over path. false on any failure; path is then unchanged.
bool WriteFileAtomic(const std::string &path, const std::string &text);

// A new or emptied binary file; nullptr when it cannot be opened. On Windows fopen reads the path in the code page of the
// process. That of vrserver.exe is not UTF-8, so fopen fails there on a path that is not ASCII.
std::FILE *OpenForWriting(const std::string &path);

// <path>.invalid
std::string InvalidPath(const std::string &path);

// Renames path to <path>.invalid, replacing an existing <path>.invalid.
bool RenameInvalid(const std::string &path);

bool FileExists(const std::string &path);

}  // namespace lhsync
