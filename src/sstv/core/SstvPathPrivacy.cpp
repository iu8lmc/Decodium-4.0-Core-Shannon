// SPDX-License-Identifier: GPL-3.0-or-later
#include "SstvPathPrivacy.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <QByteArray>
#include <windows.h>
#include <aclapi.h>
#include <string>
#endif

namespace decodium::sstv {

#ifdef Q_OS_WIN
namespace {

QByteArray currentUserSid()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return {};
    }
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    QByteArray buffer(static_cast<qsizetype>(needed), Qt::Uninitialized);
    QByteArray sid;
    if (needed != 0
        && GetTokenInformation(token, TokenUser, buffer.data(), needed, &needed)) {
        const PSID user = reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid;
        sid = QByteArray(static_cast<const char*>(user),
                         static_cast<qsizetype>(GetLengthSid(user)));
    }
    CloseHandle(token);
    return sid;
}

QByteArray wellKnownSid(WELL_KNOWN_SID_TYPE type)
{
    QByteArray sid(SECURITY_MAX_SID_SIZE, Qt::Uninitialized);
    DWORD size = static_cast<DWORD>(sid.size());
    if (!CreateWellKnownSid(type, nullptr, sid.data(), &size)) {
        return {};
    }
    sid.resize(static_cast<qsizetype>(size));
    return sid;
}

} // namespace

bool makeSstvDirectoryPrivate(const QString& path)
{
    const QFileInfo info(path);
    if (!info.isDir() || info.isSymLink()) {
        return false;
    }
    QByteArray sids[] = {currentUserSid(),
                         wellKnownSid(WinLocalSystemSid),
                         wellKnownSid(WinBuiltinAdministratorsSid)};
    EXPLICIT_ACCESSW entries[3] = {};
    for (int index = 0; index < 3; ++index) {
        if (sids[index].isEmpty()) {
            return false;
        }
        entries[index].grfAccessPermissions = FILE_ALL_ACCESS;
        entries[index].grfAccessMode = SET_ACCESS;
        entries[index].grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
        entries[index].Trustee.TrusteeForm = TRUSTEE_IS_SID;
        entries[index].Trustee.TrusteeType = TRUSTEE_IS_UNKNOWN;
        entries[index].Trustee.ptstrName =
            reinterpret_cast<LPWSTR>(sids[index].data());
    }
    PACL acl = nullptr;
    if (SetEntriesInAclW(3, entries, nullptr, &acl) != ERROR_SUCCESS) {
        return false;
    }
    std::wstring native = QDir::toNativeSeparators(
        info.absoluteFilePath()).toStdWString();
    const DWORD result = SetNamedSecurityInfoW(
        native.data(), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        nullptr, nullptr, acl, nullptr);
    LocalFree(acl);
    return result == ERROR_SUCCESS && isSstvPathPrivate(path);
}

bool isSstvPathPrivate(const QString& path)
{
    const QFileInfo info(path);
    if (!info.exists() || info.isSymLink()) {
        return false;
    }
    const std::wstring native = QDir::toNativeSeparators(
        info.absoluteFilePath()).toStdWString();
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetNamedSecurityInfoW(native.c_str(), SE_FILE_OBJECT,
                              DACL_SECURITY_INFORMATION, nullptr, nullptr,
                              &acl, nullptr, &descriptor) != ERROR_SUCCESS) {
        return false;
    }
    const QByteArray user = currentUserSid();
    const QByteArray system = wellKnownSid(WinLocalSystemSid);
    const QByteArray administrators = wellKnownSid(WinBuiltinAdministratorsSid);
    // A missing DACL grants everything to everyone.
    bool priv = acl != nullptr && !user.isEmpty() && !system.isEmpty()
        && !administrators.isEmpty();
    bool userGranted = false;
    for (DWORD index = 0; priv && index < acl->AceCount; ++index) {
        void* raw = nullptr;
        if (!GetAce(acl, index, &raw)) {
            priv = false;
            break;
        }
        const auto* header = static_cast<const ACE_HEADER*>(raw);
        if (header->AceType == ACCESS_DENIED_ACE_TYPE) {
            continue;
        }
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) {
            priv = false;
            break;
        }
        // Inherit-only entries do not apply here but would open the children.
        auto* sid = static_cast<PSID>(
            &static_cast<ACCESS_ALLOWED_ACE*>(raw)->SidStart);
        const bool isUser = EqualSid(
            sid, const_cast<char*>(user.constData()));
        userGranted = userGranted
            || (isUser && !(header->AceFlags & INHERIT_ONLY_ACE));
        priv = isUser
            || EqualSid(sid, const_cast<char*>(system.constData()))
            || EqualSid(sid, const_cast<char*>(administrators.constData()));
    }
    LocalFree(descriptor);
    return priv && userGranted;
}
#else
bool makeSstvDirectoryPrivate(const QString& path)
{
    return QFile::setPermissions(path, QFileDevice::ReadOwner
                                           | QFileDevice::WriteOwner
                                           | QFileDevice::ExeOwner);
}

bool isSstvPathPrivate(const QString& path)
{
    const QFileInfo info(path);
    if (!info.exists()) {
        return false;
    }
    auto required = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    auto forbidden = QFileDevice::ReadGroup | QFileDevice::WriteGroup
        | QFileDevice::ExeGroup | QFileDevice::ReadOther
        | QFileDevice::WriteOther | QFileDevice::ExeOther;
    if (info.isDir()) {
        required |= QFileDevice::ExeOwner;
    } else {
        forbidden |= QFileDevice::ExeOwner;
    }
    const auto permissions = info.permissions();
    return (permissions & required) == required && !(permissions & forbidden);
}
#endif

} // namespace decodium::sstv
