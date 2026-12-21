// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

// The git commit this was built from, such as "1a3856c12345". It ends in "-dirty" when tracked files
// had uncommitted changes, and is "unknown" when git couldn't tell.
//
// Defined by //:build_stamp, whose source is generated on each new commit. It is a function rather than
// a macro in Version.h so that a new commit recompiles that one file and not everything that includes this.
const char* BuildCommit();
