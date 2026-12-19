/*******************************************************************************************
*
* Open-source WindTerm session importer (user.sessions / *.sessions / *.json) for FOSTerm.
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include "qwoglobal.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTextCodec>

namespace WindTermSessionParser {

struct ParseResult {
    QList<HostInfo> sessions;
    int filesScanned;
    int totalEntries;
    int skippedLocalOrUnsupported;
    int skippedInvalid;
    QStringList warnings;

    ParseResult()
        : filesScanned(0)
        , totalEntries(0)
        , skippedLocalOrUnsupported(0)
        , skippedInvalid(0)
    {
    }
};

namespace Detail {

inline QString firstString(const QJsonObject &obj, const QStringList &keys)
{
    for(int i = 0; i < keys.size(); ++i) {
        const QJsonValue v = obj.value(keys.at(i));
        if(v.isString()) {
            const QString s = v.toString().trimmed();
            if(!s.isEmpty()) {
                return s;
            }
        }
    }
    return QString();
}

inline int firstPort(const QJsonObject &obj, const QStringList &keys)
{
    for(int i = 0; i < keys.size(); ++i) {
        const QJsonValue v = obj.value(keys.at(i));
        int p = -1;
        if(v.isDouble()) {
            p = v.toInt(-1);
        }else if(v.isString()) {
            bool ok = false;
            const int parsed = v.toString().trimmed().toInt(&ok);
            if(ok) {
                p = parsed;
            }
        }
        if(p > 0 && p <= 65535) {
            return p;
        }
    }
    return -1;
}

inline QString firstStringOrInt(const QJsonObject &obj, const QStringList &keys)
{
    for(int i = 0; i < keys.size(); ++i) {
        const QJsonValue v = obj.value(keys.at(i));
        if(v.isString()) {
            const QString s = v.toString().trimmed();
            if(!s.isEmpty()) {
                return s;
            }
        }else if(v.isDouble()) {
            const double d = v.toDouble();
            if(d == static_cast<int>(d)) {
                return QString::number(static_cast<int>(d));
            }
            return QString::number(d);
        }
    }
    return QString();
}

inline bool looksEncryptedOrInvalidUser(const QString &u)
{
    if(u.isEmpty() || u.size() > 128) {
        return true;
    }
    for(int i = 0; i < u.size(); ++i) {
        if(u.at(i).unicode() < 0x20) {
            return true;
        }
    }
    // WindTerm encrypted credential blobs often look like JSON objects or cipher envelopes
    if((u.startsWith(QLatin1Char('{')) && u.endsWith(QLatin1Char('}')))
       || u.startsWith(QStringLiteral("ENC("))
       || (u.startsWith(QLatin1Char('$')) && u.indexOf(QLatin1Char('$'), 1) > 1)) {
        return true;
    }
    return false;
}

inline QString parseGroupField(const QJsonObject &obj)
{
    const QStringList keys = QStringList() << QStringLiteral("session.group") << QStringLiteral("group");
    for(int i = 0; i < keys.size(); ++i) {
        const QJsonValue v = obj.value(keys.at(i));
        if(v.isString()) {
            const QString s = v.toString().trimmed();
            if(!s.isEmpty()) {
                return s;
            }
        }else if(v.isArray()) {
            const QJsonArray arr = v.toArray();
            QStringList parts;
            for(int j = 0; j < arr.size(); ++j) {
                const QString part = arr.at(j).toString().trimmed();
                if(!part.isEmpty()) {
                    parts.append(part);
                }
            }
            if(!parts.isEmpty()) {
                return parts.join(QLatin1Char('/'));
            }
        }
    }
    return QString();
}

inline QString normalizeGroupName(const QString &rawGroup)
{
    QString g = rawGroup.trimmed();
    g.replace(QLatin1Char('\\'), QLatin1Char('/'));
    g.replace(QLatin1Char('>'), QLatin1Char('/'));
    while(g.contains(QStringLiteral("//"))) {
        g.replace(QStringLiteral("//"), QStringLiteral("/"));
    }
    while(g.startsWith(QLatin1Char('/'))) {
        g.remove(0, 1);
    }
    while(g.endsWith(QLatin1Char('/'))) {
        g.chop(1);
    }
    g = g.trimmed();
    if(g.isEmpty()) {
        return QStringLiteral("Default");
    }
    if(g.size() > 100) {
        g = g.left(100).trimmed();
        if(g.isEmpty()) {
            return QStringLiteral("Default");
        }
    }
    return g;
}

inline void parseTargetEndpoint(const QString &rawTarget,
                                QString *outUser,
                                QString *outHost,
                                int *outPort)
{
    if(outUser) {
        outUser->clear();
    }
    if(outHost) {
        outHost->clear();
    }
    if(outPort) {
        *outPort = -1;
    }

    QString t = rawTarget.trimmed();
    if(t.isEmpty()) {
        return;
    }

    // Strip optional URI scheme like ssh://, sftp://, telnet://, rdp://, vnc://, rlogin://
    const int schemeIdx = t.indexOf(QStringLiteral("://"));
    if(schemeIdx > 0) {
        bool validScheme = true;
        for(int i = 0; i < schemeIdx; ++i) {
            const QChar ch = t.at(i);
            if(!ch.isLetterOrNumber() && ch != QLatin1Char('+') && ch != QLatin1Char('-') && ch != QLatin1Char('.')) {
                validScheme = false;
                break;
            }
        }
        if(validScheme) {
            t = t.mid(schemeIdx + 3);
        }
    }

    // Strip trailing path/query if a URI was supplied
    const int slashIdx = t.indexOf(QLatin1Char('/'));
    if(slashIdx >= 0) {
        t = t.left(slashIdx);
    }

    // Split optional user@host using last '@' so usernames containing '@' (e.g. user@corp@host) work
    const int atIdx = t.lastIndexOf(QLatin1Char('@'));
    if(atIdx >= 0) {
        const QString userPart = t.left(atIdx).trimmed();
        if(outUser && !looksEncryptedOrInvalidUser(userPart)) {
            *outUser = userPart;
        }
        t = t.mid(atIdx + 1).trimmed();
    }

    if(t.isEmpty()) {
        return;
    }

    // Handle bracketed IPv6: [2001:db8::1]:2222 or [2001:db8::1]
    if(t.startsWith(QLatin1Char('['))) {
        const int closeBracket = t.indexOf(QLatin1Char(']'));
        if(closeBracket > 1) {
            if(outHost) {
                *outHost = t.mid(1, closeBracket - 1).trimmed();
            }
            const QString rest = t.mid(closeBracket + 1).trimmed();
            if(rest.startsWith(QLatin1Char(':')) && outPort) {
                bool ok = false;
                const int p = rest.mid(1).trimmed().toInt(&ok);
                if(ok && p > 0 && p <= 65535) {
                    *outPort = p;
                }
            }
            return;
        }
    }

    // Handle host:port (only when there is a single ':' so bare IPv6 literals stay intact)
    const int firstColon = t.indexOf(QLatin1Char(':'));
    const int lastColon = t.lastIndexOf(QLatin1Char(':'));
    if(firstColon > 0 && firstColon == lastColon) {
        bool ok = false;
        const int p = t.mid(firstColon + 1).trimmed().toInt(&ok);
        if(ok && p > 0 && p <= 65535) {
            if(outHost) {
                *outHost = t.left(firstColon).trimmed();
            }
            if(outPort) {
                *outPort = p;
            }
            return;
        }
    }

    if(outHost) {
        *outHost = t;
    }
}

inline QString normalizeSerialParity(const QString &raw)
{
    const QString low = raw.trimmed().toLower();
    if(low == QLatin1String("even") || low == QLatin1String("e") || low == QLatin1String("2")) {
        return QStringLiteral("Even");
    }
    if(low == QLatin1String("odd") || low == QLatin1String("o") || low == QLatin1String("3")) {
        return QStringLiteral("Odd");
    }
    if(low == QLatin1String("space") || low == QLatin1String("s") || low == QLatin1String("4")) {
        return QStringLiteral("Space");
    }
    if(low == QLatin1String("mark") || low == QLatin1String("m") || low == QLatin1String("5")) {
        return QStringLiteral("Mark");
    }
    return QStringLiteral("None");
}

inline QString normalizeSerialFlowControl(const QString &raw)
{
    const QString low = raw.trimmed().toLower();
    if(low.contains(QStringLiteral("rts")) || low.contains(QStringLiteral("cts"))
       || low == QLatin1String("hardware") || low == QLatin1String("1")) {
        return QStringLiteral("RTS/CTS");
    }
    if(low.contains(QStringLiteral("xon")) || low.contains(QStringLiteral("xoff"))
       || low == QLatin1String("software") || low == QLatin1String("2")) {
        return QStringLiteral("XON/XOFF");
    }
    return QStringLiteral("None");
}

inline QString normalizeSerialStopBits(const QString &raw)
{
    const QString clean = raw.trimmed();
    if(clean == QLatin1String("1.5") || clean == QLatin1String("3")) {
        return QStringLiteral("1.5");
    }
    if(clean == QLatin1String("2")) {
        return QStringLiteral("2");
    }
    return QStringLiteral("1");
}

inline QString normalizeSerialDataBits(const QString &raw)
{
    const QString clean = raw.trimmed();
    if(clean == QLatin1String("5") || clean == QLatin1String("6")
       || clean == QLatin1String("7") || clean == QLatin1String("8")) {
        return clean;
    }
    return QStringLiteral("8");
}

inline bool mapProtocol(const QString &rawProto, EHostType *outType, int *outDefaultPort)
{
    const QString low = rawProto.trimmed().toLower();
    if(low == QLatin1String("ssh") || low == QLatin1String("ssh2") || low == QLatin1String("ssh1")) {
        *outType = SshWithSftp;
        *outDefaultPort = 22;
        return true;
    }
    if(low == QLatin1String("sftp")) {
        *outType = SftpOnly;
        *outDefaultPort = 22;
        return true;
    }
    if(low == QLatin1String("telnet")) {
        *outType = Telnet;
        *outDefaultPort = 23;
        return true;
    }
    if(low == QLatin1String("rlogin")) {
        *outType = RLogin;
        *outDefaultPort = 513;
        return true;
    }
    if(low == QLatin1String("rdp") || low == QLatin1String("mstsc")) {
        *outType = Mstsc;
        *outDefaultPort = 3389;
        return true;
    }
    if(low == QLatin1String("vnc")) {
        *outType = Vnc;
        *outDefaultPort = 5900;
        return true;
    }
    if(low == QLatin1String("serial") || low == QLatin1String("serialport") || low == QLatin1String("com")) {
        *outType = SerialPort;
        *outDefaultPort = 0;
        return true;
    }
    return false;
}

inline QString makeUniqueSessionName(const QString &baseName, QSet<QString> &usedNames)
{
    const QString clean = baseName.trimmed();
    if(!usedNames.contains(clean)) {
        usedNames.insert(clean);
        return clean;
    }
    for(int n = 2; n < 100000; ++n) {
        const QString cand = QStringLiteral("%1 (%2)").arg(clean).arg(n);
        if(!usedNames.contains(cand)) {
            usedNames.insert(cand);
            return cand;
        }
    }
    return clean;
}

inline bool extractSessionArray(const QByteArray &rawBytes, QJsonArray *outArray, QString *outError)
{
    if(outArray) {
        *outArray = QJsonArray();
    }
    QByteArray data = rawBytes;
    // Strip UTF-8 BOM if present
    if(data.startsWith("\xEF\xBB\xBF")) {
        data.remove(0, 3);
    }
    data = data.trimmed();
    if(data.isEmpty()) {
        if(outError) {
            *outError = QStringLiteral("Empty session file");
        }
        return false;
    }

    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if(err.error != QJsonParseError::NoError) {
        if(outError) {
            *outError = err.errorString();
        }
        return false;
    }
    if(doc.isArray()) {
        if(outArray) {
            *outArray = doc.array();
        }
        return true;
    }
    if(doc.isObject()) {
        const QJsonObject root = doc.object();
        if(root.value(QStringLiteral("sessions")).isArray()) {
            if(outArray) {
                *outArray = root.value(QStringLiteral("sessions")).toArray();
            }
            return true;
        }
        if(root.contains(QStringLiteral("session.protocol")) || root.contains(QStringLiteral("session.target"))) {
            QJsonArray single;
            single.append(root);
            if(outArray) {
                *outArray = single;
            }
            return true;
        }
    }
    if(outError) {
        *outError = QStringLiteral("Unsupported WindTerm JSON structure");
    }
    return false;
}

} // namespace Detail

// Parses a combined JSON array of WindTerm session objects into FOSTerm HostInfo entries.
// Supports SSH/SFTP/Telnet/RLogin/RDP/VNC/Serial, nested groups, encoding, memos,
// duplicate-label disambiguation, and UUID-based SSH jumpServer resolution.
inline ParseResult parseSessionArray(const QJsonArray &arr)
{
    ParseResult result;
    struct PendingItem {
        HostInfo info;
        QString uuid;
        QString jumpRef;
    };

    QList<PendingItem> pending;
    QSet<QString> usedNames;
    QHash<QString, QString> uuidToSshName;
    QHash<QString, QString> labelToSshName;

    result.totalEntries = arr.size();

    for(int i = 0; i < arr.size(); ++i) {
        if(!arr.at(i).isObject()) {
            result.skippedInvalid++;
            continue;
        }
        const QJsonObject obj = arr.at(i).toObject();

        const QString protoStr = Detail::firstString(obj, QStringList()
            << QStringLiteral("session.protocol")
            << QStringLiteral("protocol"));
        if(protoStr.isEmpty()) {
            // WindTerm group/folder entries often omit session.protocol
            result.skippedLocalOrUnsupported++;
            continue;
        }

        EHostType hostType = SshWithSftp;
        int defaultPort = 22;
        if(!Detail::mapProtocol(protoStr, &hostType, &defaultPort)) {
            // Shell / LocalShell / Raw / etc. are intentionally skipped
            result.skippedLocalOrUnsupported++;
            continue;
        }

        const QString rawTarget = Detail::firstString(obj, QStringList()
            << QStringLiteral("session.target")
            << QStringLiteral("ssh.target")
            << QStringLiteral("target"));
        const QString rawHostFallback = Detail::firstString(obj, QStringList()
            << QStringLiteral("session.host")
            << QStringLiteral("session.hostname")
            << QStringLiteral("ssh.host")
            << QStringLiteral("host"));

        QString parsedUser;
        QString parsedHost;
        int parsedPort = -1;

        HostInfo hi;
        hi.type = hostType;
        hi.port = defaultPort;

        if(hostType == SerialPort) {
            QString portName = !rawTarget.isEmpty()
                ? rawTarget
                : Detail::firstString(obj, QStringList()
                      << QStringLiteral("serial.portName")
                      << QStringLiteral("serial.port")
                      << QStringLiteral("session.portName"));
            if(portName.isEmpty()) {
                portName = rawHostFallback;
            }
            if(portName.isEmpty()) {
                result.skippedInvalid++;
                continue;
            }
            hi.host = portName;
            hi.port = 0;
            const QString baud = Detail::firstStringOrInt(obj, QStringList()
                << QStringLiteral("serial.baudRate")
                << QStringLiteral("session.baudRate")
                << QStringLiteral("baudRate"));
            hi.baudRate = baud.isEmpty() ? QStringLiteral("9600") : baud;
            hi.dataBits = Detail::normalizeSerialDataBits(Detail::firstStringOrInt(obj, QStringList()
                << QStringLiteral("serial.dataBits")
                << QStringLiteral("session.dataBits")
                << QStringLiteral("dataBits")));
            hi.parity = Detail::normalizeSerialParity(Detail::firstStringOrInt(obj, QStringList()
                << QStringLiteral("serial.parity")
                << QStringLiteral("session.parity")
                << QStringLiteral("parity")));
            hi.stopBits = Detail::normalizeSerialStopBits(Detail::firstStringOrInt(obj, QStringList()
                << QStringLiteral("serial.stopBits")
                << QStringLiteral("session.stopBits")
                << QStringLiteral("stopBits")));
            hi.flowControl = Detail::normalizeSerialFlowControl(Detail::firstStringOrInt(obj, QStringList()
                << QStringLiteral("serial.flowControl")
                << QStringLiteral("session.flowControl")
                << QStringLiteral("flowControl")));
        }else{
            Detail::parseTargetEndpoint(rawTarget.isEmpty() ? rawHostFallback : rawTarget,
                                        &parsedUser, &parsedHost, &parsedPort);
            if(parsedHost.isEmpty() && !rawHostFallback.isEmpty()) {
                Detail::parseTargetEndpoint(rawHostFallback, nullptr, &parsedHost, nullptr);
            }
            if(parsedHost.isEmpty()) {
                result.skippedInvalid++;
                continue;
            }
            hi.host = parsedHost;

            const int explicitPort = Detail::firstPort(obj, QStringList()
                << QStringLiteral("session.port")
                << QStringLiteral("ssh.port")
                << QStringLiteral("port"));
            if(explicitPort > 0) {
                hi.port = explicitPort;
            }else if(parsedPort > 0) {
                hi.port = parsedPort;
            }else{
                hi.port = defaultPort;
            }

            if(!parsedUser.isEmpty()) {
                hi.user = parsedUser;
            }else{
                const QString explicitUser = Detail::firstString(obj, QStringList()
                    << QStringLiteral("session.user")
                    << QStringLiteral("session.userName")
                    << QStringLiteral("session.username")
                    << QStringLiteral("ssh.user")
                    << QStringLiteral("ssh.userName")
                    << QStringLiteral("ssh.username")
                    << QStringLiteral("user")
                    << QStringLiteral("username"));
                if(!Detail::looksEncryptedOrInvalidUser(explicitUser)) {
                    hi.user = explicitUser;
                }
            }
        }

        const QString rawLabel = Detail::firstString(obj, QStringList()
            << QStringLiteral("session.label")
            << QStringLiteral("session.name")
            << QStringLiteral("label")
            << QStringLiteral("name"));
        QString baseName = rawLabel;
        if(baseName.isEmpty()) {
            baseName = hi.user.isEmpty() ? hi.host : QStringLiteral("%1@%2").arg(hi.user, hi.host);
        }
        hi.name = Detail::makeUniqueSessionName(baseName, usedNames);

        hi.group = Detail::normalizeGroupName(Detail::parseGroupField(obj));

        hi.memo = Detail::firstString(obj, QStringList()
            << QStringLiteral("session.description")
            << QStringLiteral("session.comment")
            << QStringLiteral("session.note")
            << QStringLiteral("session.memo")
            << QStringLiteral("description")
            << QStringLiteral("memo"));

        const QString rawEncoding = Detail::firstString(obj, QStringList()
            << QStringLiteral("terminal.encoding")
            << QStringLiteral("session.encoding")
            << QStringLiteral("session.charset")
            << QStringLiteral("encoding"));
        if(!rawEncoding.isEmpty() && QTextCodec::codecForName(rawEncoding.toLatin1()) != nullptr) {
            QVariantMap prop = HostInfo::configure(hi.props, hi.type);
            prop.insert(QStringLiteral("textCodec"), rawEncoding);
            prop.insert(QStringLiteral("textcodec"), rawEncoding);
            HostInfo::updateConfigure(hi.props, hi.type, prop);
        }

        if(hi.type == SshWithSftp || hi.type == Telnet || hi.type == RLogin) {
            const QString rawTerm = Detail::firstString(obj, QStringList()
                << QStringLiteral("terminal.term")
                << QStringLiteral("session.term")
                << QStringLiteral("ssh.term")
                << QStringLiteral("term")
                << QStringLiteral("terminalType")
                << QStringLiteral("emulation"));
            const QString mappedTerm = WoTerminalType::mapExternalEmulation(rawTerm);
            if(!mappedTerm.isEmpty()) {
                QVariantMap prop = HostInfo::configure(hi.props, hi.type);
                prop.insert(QStringLiteral("termType"), mappedTerm);
                HostInfo::updateConfigure(hi.props, hi.type, prop);
            }
        }

        PendingItem item;
        item.info = hi;
        item.uuid = Detail::firstString(obj, QStringList()
            << QStringLiteral("session.uuid")
            << QStringLiteral("uuid"));
        item.jumpRef = Detail::firstString(obj, QStringList()
            << QStringLiteral("session.jumpServer")
            << QStringLiteral("ssh.jumpServer")
            << QStringLiteral("jumpServer"));

        if(hi.type == SshWithSftp) {
            if(!item.uuid.isEmpty()) {
                uuidToSshName.insert(item.uuid, hi.name);
            }
            if(!rawLabel.isEmpty() && !labelToSshName.contains(rawLabel)) {
                labelToSshName.insert(rawLabel, hi.name);
            }
        }
        pending.append(item);
    }

    // Second pass: resolve SSH jumpServer UUIDs / labels to imported SshWithSftp session names
    result.sessions.reserve(pending.size());
    for(int i = 0; i < pending.size(); ++i) {
        PendingItem &item = pending[i];
        if((item.info.type == SshWithSftp || item.info.type == SftpOnly) && !item.jumpRef.isEmpty()) {
            QString resolved = uuidToSshName.value(item.jumpRef);
            if(resolved.isEmpty()) {
                resolved = labelToSshName.value(item.jumpRef);
            }
            if(resolved.isEmpty() || resolved == item.info.name) {
                ++result.skippedInvalid;
                result.warnings.append(QStringLiteral("Skipped %1: invalid or missing SSH jump server.")
                                       .arg(item.info.name));
                continue;
            }
            item.info.proxyJump = resolved;
        }
        result.sessions.append(item.info);
    }

    return result;
}

inline ParseResult parseJsonBytes(const QByteArray &jsonBytes, const QString &sourceLabel = QString())
{
    QJsonArray arr;
    QString errMsg;
    if(!Detail::extractSessionArray(jsonBytes, &arr, &errMsg)) {
        ParseResult failed;
        failed.warnings.append(sourceLabel.isEmpty()
                                   ? errMsg
                                   : QStringLiteral("%1: %2").arg(sourceLabel, errMsg));
        return failed;
    }
    return parseSessionArray(arr);
}

// Collects WindTerm session files from either a single file or a WindTerm profile/install directory.
inline QStringList discoverSessionFiles(const QString &inputPath)
{
    QStringList files;
    QFileInfo fi(inputPath);
    if(!fi.exists()) {
        return files;
    }
    if(fi.isFile()) {
        files.append(fi.canonicalFilePath().isEmpty() ? fi.absoluteFilePath() : fi.canonicalFilePath());
        return files;
    }

    QSet<QString> seen;
    const QString rootClean = QDir::cleanPath(fi.absoluteFilePath());
    QDirIterator it(rootClean,
                    QStringList() << QStringLiteral("user.sessions") << QStringLiteral("*.sessions"),
                    QDir::Files | QDir::Readable,
                    QDirIterator::Subdirectories);
    while(it.hasNext()) {
        const QString fpath = it.next();
        const QFileInfo cfi(fpath);
        // Skip WindTerm's built-in system templates and backup/cache subdirectories
        const QString fname = cfi.fileName().toLower();
        if(fname == QLatin1String("system.sessions") || fname == QLatin1String("default.sessions")) {
            continue;
        }
        const QString relPath = QDir(rootClean).relativeFilePath(fpath).toLower();
        const QStringList relParts = relPath.split(QLatin1Char('/'), QString::SkipEmptyParts);
        bool inIgnoredDir = false;
        for(int k = 0; k + 1 < relParts.size(); ++k) {
            const QString &dirName = relParts.at(k);
            if(dirName == QLatin1String("backup") || dirName == QLatin1String("backups")
               || dirName == QLatin1String("cache") || dirName == QLatin1String("tmp")
               || dirName == QLatin1String("temp")) {
                inIgnoredDir = true;
                break;
            }
        }
        if(inIgnoredDir) {
            continue;
        }
        const QString canon = cfi.canonicalFilePath().isEmpty() ? cfi.absoluteFilePath() : cfi.canonicalFilePath();
        if(!seen.contains(canon)) {
            seen.insert(canon);
            files.append(canon);
        }
    }
    files.sort();
    return files;
}

// Parses one or more WindTerm session files from a file path or directory path.
// Merges JSON arrays across all discovered files so jumpServer UUID references resolve across files.
inline ParseResult parseFromPath(const QString &inputPath)
{
    const QStringList files = discoverSessionFiles(inputPath);
    if(files.isEmpty()) {
        ParseResult empty;
        empty.warnings.append(QStringLiteral("No WindTerm session files (user.sessions) found at path."));
        return empty;
    }

    QJsonArray mergedArr;
    QStringList warnings;
    int scanned = 0;
    for(int fIdx = 0; fIdx < files.size(); ++fIdx) {
        const QString &filePath = files.at(fIdx);
        QFile f(filePath);
        if(!f.open(QIODevice::ReadOnly)) {
            warnings.append(QStringLiteral("%1: %2").arg(filePath, f.errorString()));
            continue;
        }
        const QByteArray bytes = f.readAll();
        f.close();
        scanned++;

        QJsonArray subArr;
        QString errMsg;
        if(!Detail::extractSessionArray(bytes, &subArr, &errMsg)) {
            warnings.append(QStringLiteral("%1: %2").arg(QFileInfo(filePath).fileName(), errMsg));
            continue;
        }
        for(int i = 0; i < subArr.size(); ++i) {
            mergedArr.append(subArr.at(i));
        }
    }

    ParseResult combined = parseSessionArray(mergedArr);
    combined.filesScanned = scanned;
    combined.warnings.append(warnings);
    return combined;
}

enum ConflictPolicy {
    ConflictSkip = 0,
    ConflictOverwrite = 1,
    ConflictKeepBoth = 2
};

// Applies a conflict policy against existing FOSTerm session names, keeping proxyJump references consistent.
inline QList<HostInfo> applyConflictPolicy(const QList<HostInfo> &incoming,
                                           const QSet<QString> &existingNames,
                                           ConflictPolicy policy,
                                           int *outSkippedExisting = nullptr)
{
    if(outSkippedExisting) {
        *outSkippedExisting = 0;
    }
    QList<HostInfo> planned;
    QSet<QString> reserved = existingNames;
    for(int i = 0; i < incoming.size(); ++i) {
        reserved.insert(incoming.at(i).name);
    }
    QSet<QString> seenInBatch;
    QHash<QString, QString> renamedMap;

    for(int i = 0; i < incoming.size(); ++i) {
        HostInfo hi = incoming.at(i);
        const bool existsInDb = existingNames.contains(hi.name);
        const bool dupInBatch = seenInBatch.contains(hi.name);
        if(existsInDb && policy == ConflictSkip) {
            if(outSkippedExisting) {
                ++(*outSkippedExisting);
            }
            continue;
        }
        if((existsInDb && policy == ConflictKeepBoth) || dupInBatch) {
            const QString oldName = hi.name;
            hi.name = Detail::makeUniqueSessionName(hi.name, reserved);
            if(!dupInBatch) {
                renamedMap.insert(oldName, hi.name);
            }
            seenInBatch.insert(hi.name);
        }else{
            seenInBatch.insert(hi.name);
            reserved.insert(hi.name);
        }
        planned.append(hi);
    }

    if(!renamedMap.isEmpty()) {
        for(int i = 0; i < planned.size(); ++i) {
            if(!planned[i].proxyJump.isEmpty() && renamedMap.contains(planned[i].proxyJump)) {
                planned[i].proxyJump = renamedMap.value(planned[i].proxyJump);
            }
        }
    }
    return planned;
}

// Searches common WindTerm installation / profile directories for user.sessions on the local machine.
inline QStringList findDefaultWindTermSessionFiles(const QString &homeDir = QDir::homePath())
{
    QStringList candidateRoots;
    if(!homeDir.isEmpty()) {
        candidateRoots << (homeDir + QStringLiteral("/.wind"))
                       << (homeDir + QStringLiteral("/Documents/WindTerm"))
                       << (homeDir + QStringLiteral("/AppData/Roaming/WindTerm"))
                       << (homeDir + QStringLiteral("/AppData/Local/WindTerm"));
        // Also scan top-level WindTerm* folders on Desktop / Home
        const QStringList scanDirs = QStringList() << homeDir << (homeDir + QStringLiteral("/Desktop"));
        for(int i = 0; i < scanDirs.size(); ++i) {
            QDir d(scanDirs.at(i));
            if(!d.exists()) {
                continue;
            }
            const QFileInfoList subDirs = d.entryInfoList(
                QStringList() << QStringLiteral("WindTerm*") << QStringLiteral("windterm*"),
                QDir::Dirs | QDir::NoDotAndDotDot);
            for(int j = 0; j < subDirs.size(); ++j) {
                candidateRoots << subDirs.at(j).absoluteFilePath();
            }
        }
    }
#ifdef Q_OS_WIN
    const QStringList winRoots = QStringList()
        << QStringLiteral("C:/Program Files")
        << QStringLiteral("C:/Program Files (x86)")
        << QStringLiteral("D:/");
    for(int i = 0; i < winRoots.size(); ++i) {
        QDir d(winRoots.at(i));
        if(!d.exists()) {
            continue;
        }
        const QFileInfoList subDirs = d.entryInfoList(
            QStringList() << QStringLiteral("WindTerm*") << QStringLiteral("windterm*"),
            QDir::Dirs | QDir::NoDotAndDotDot);
        for(int j = 0; j < subDirs.size(); ++j) {
            candidateRoots << subDirs.at(j).absoluteFilePath();
        }
    }
#endif

    QStringList found;
    QSet<QString> seen;
    for(int i = 0; i < candidateRoots.size(); ++i) {
        const QString &root = candidateRoots.at(i);
        if(!QFileInfo::exists(root)) {
            continue;
        }
        const QStringList subFiles = discoverSessionFiles(root);
        for(int j = 0; j < subFiles.size(); ++j) {
            if(!seen.contains(subFiles.at(j))) {
                seen.insert(subFiles.at(j));
                found.append(subFiles.at(j));
            }
        }
    }
    return found;
}

} // namespace WindTermSessionParser
