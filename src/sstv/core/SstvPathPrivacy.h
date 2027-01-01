// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace decodium::sstv {

// Owner-only access to a directory or a regular file.
//
// POSIX expresses it with mode bits. On Windows QFile::setPermissions() only
// toggles the read-only attribute and QFileInfo::permissions() reports group
// and other bits that do not describe the ACL, so the ACL itself is used:
// the current user, SYSTEM and the Administrators group, nobody else.

// Restricts an existing directory; on Windows new children inherit it.
bool makeSstvDirectoryPrivate(const QString& path);

// True when the owner has full use of the path and no other ordinary account
// can reach it. Anything that cannot be read or understood is not private.
bool isSstvPathPrivate(const QString& path);

} // namespace decodium::sstv
