// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_keys.hpp"

#include <QCryptographicHash>
#include <QString>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#include <wincred.h>
#elif defined(Q_OS_MACOS)
#include <Security/Security.h>
#elif defined(Q_OS_LINUX)
#include <QProcess>
#endif

namespace ghostnote::app {
namespace {

QByteArray account(const QByteArray& address) {
    return QCryptographicHash::hash(address, QCryptographicHash::Sha256).toHex();
}

enum class Action { Read, Write, Erase };

bool accessKey(Action action, const QByteArray& id, QByteArray& value) {
#if defined(Q_OS_WIN)
    auto name = (QStringLiteral("Ghostnote/Chat/") + QString::fromLatin1(id)).toStdWString();
    if (action == Action::Read) {
        PCREDENTIALW item = nullptr;
        if (!CredReadW(name.c_str(), CRED_TYPE_GENERIC, 0, &item)) {
            return false;
        }
        value = QByteArray(reinterpret_cast<const char*>(item->CredentialBlob),
                           static_cast<qsizetype>(item->CredentialBlobSize));
        CredFree(item);
        return true;
    }
    if (action == Action::Erase) {
        return CredDeleteW(name.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
    }
    if (value.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE) {
        return false;
    }
    CREDENTIALW item{};
    item.Type = CRED_TYPE_GENERIC;
    item.TargetName = name.data();
    item.Persist = CRED_PERSIST_LOCAL_MACHINE;
    item.CredentialBlob = reinterpret_cast<LPBYTE>(value.data());
    item.CredentialBlobSize = static_cast<DWORD>(value.size());
    return CredWriteW(&item, 0) != FALSE;
#elif defined(Q_OS_MACOS)
    auto* query = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                            &kCFTypeDictionaryValueCallBacks);
    const auto name = CFStringCreateWithCString(nullptr, id.constData(), kCFStringEncodingUTF8);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, CFSTR("Ghostnote Chat"));
    CFDictionarySetValue(query, kSecAttrAccount, name);
    CFRelease(name);
    OSStatus status = errSecSuccess;
    if (action == Action::Read) {
        CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
        CFTypeRef result = nullptr;
        status = SecItemCopyMatching(query, &result);
        if (result) {
            const auto bytes = static_cast<CFDataRef>(result);
            value = QByteArray(reinterpret_cast<const char*>(CFDataGetBytePtr(bytes)),
                               CFDataGetLength(bytes));
            CFRelease(result);
        }
    } else if (action == Action::Erase) {
        status = SecItemDelete(query);
    } else {
        const auto bytes = CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(value.constData()),
                                        static_cast<CFIndex>(value.size()));
        auto* changes = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                                  &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(changes, kSecValueData, bytes);
        status = SecItemUpdate(query, changes);
        if (status == errSecItemNotFound) {
            CFDictionarySetValue(query, kSecValueData, bytes);
            status = SecItemAdd(query, nullptr);
        }
        CFRelease(changes);
        CFRelease(bytes);
    }
    CFRelease(query);
    return status == errSecSuccess || (action == Action::Erase && status == errSecItemNotFound);
#elif defined(Q_OS_LINUX)
    // libsecret's command-line client. No PATH search, shell, secret on
    // the command line, terminal prompt, file or environment variable.
    QStringList args;
    if (action == Action::Write) {
        args << QStringLiteral("store") << QStringLiteral("--label=Ghostnote Chat");
    } else {
        args << (action == Action::Read ? QStringLiteral("lookup") : QStringLiteral("clear"));
    }
    args << QStringLiteral("application") << QStringLiteral("ghostnote")
         << QStringLiteral("endpoint") << QString::fromLatin1(id);
    QProcess process;
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(QStringLiteral("/usr/bin/secret-tool"), args);
    if (!process.waitForStarted(2000)) {
        return false;
    }
    if (action == Action::Write && process.write(value) != value.size()) {
        process.kill();
        process.waitForFinished();
        return false;
    }
    process.closeWriteChannel();
    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished();
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        return false;
    }
    if (action == Action::Read) {
        value = process.readAllStandardOutput();
    }
    return true;
#else
    Q_UNUSED(action)
    Q_UNUSED(id)
    Q_UNUSED(value)
    return false;
#endif
}
} // namespace

QByteArray ChatKeys::load(const QByteArray& address) {
    const auto id = account(address);
    if (const auto found = keys_.constFind(id); found != keys_.cend()) {
        return found.value();
    }
    QByteArray value;
    if (useSystem_ && accessKey(Action::Read, id, value)) {
        keys_.insert(id, value);
    }
    return value;
}

bool ChatKeys::store(const QByteArray& address, const QByteArray& key) {
    const auto id = account(address);
    keys_.insert(id, key);
    QByteArray value = key;
    return useSystem_ && accessKey(Action::Write, id, value);
}

bool ChatKeys::erase(const QByteArray& address) {
    const auto id = account(address);
    keys_.insert(id, QByteArray{});
    QByteArray unused;
    return !useSystem_ || accessKey(Action::Erase, id, unused);
}
} // namespace ghostnote::app
