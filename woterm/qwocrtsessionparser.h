/*******************************************************************************************
*
* Copyright (C) 2026 FOSTerm Contributors. All Rights Reserved.
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#pragma once

#include "qwoglobal.h"
#include "qwowindtermsessionparser.h"

#include <QDir>
#include <QDomDocument>
#include <QDomElement>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTextCodec>

namespace SecureCRTSessionParser {

struct ParseResult {
    QList<HostInfo> sessions;
    int filesScanned;
    int skippedLocalOrUnsupported;
    int skippedInvalid;
    QStringList warnings;

    ParseResult()
        : filesScanned(0)
        , skippedLocalOrUnsupported(0)
        , skippedInvalid(0)
    {
    }
};

namespace Detail {

inline bool parseDwordHex(const QString &raw, quint32 *outVal)
{
    const QString s = raw.trimmed();
    if(s.isEmpty()) {
        return false;
    }
    bool ok = false;
    const quint32 v = s.toUInt(&ok, 16);
    if(ok && outVal) {
        *outVal = v;
    }
    return ok;
}

inline bool parseDwordXml(const QString &raw, quint32 *outVal)
{
    const QString s = raw.trimmed();
    if(s.isEmpty()) {
        return false;
    }
    bool ok = false;
    quint32 v = 0;
    if(s.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive)) {
        v = s.mid(2).toUInt(&ok, 16);
    }else{
        v = s.toUInt(&ok, 10);
    }
    if(ok && outVal) {
        *outVal = v;
    }
    return ok;
}

inline QString mapCrtParity(quint32 code, const QString &rawText = QString())
{
    const QString lower = rawText.trimmed().toLower();
    if(lower == QLatin1String("none")) return QStringLiteral("None");
    if(lower == QLatin1String("odd")) return QStringLiteral("Odd");
    if(lower == QLatin1String("even")) return QStringLiteral("Even");
    if(lower == QLatin1String("mark")) return QStringLiteral("Mark");
    if(lower == QLatin1String("space")) return QStringLiteral("Space");
    // SecureCRT / Windows DCB parity enum: 0=None, 1=Odd, 2=Even, 3=Mark, 4=Space
    switch(code) {
    case 1: return QStringLiteral("Odd");
    case 2: return QStringLiteral("Even");
    case 3: return QStringLiteral("Mark");
    case 4: return QStringLiteral("Space");
    default: return QStringLiteral("None");
    }
}

inline QString mapCrtStopBits(quint32 code, const QString &rawText = QString())
{
    const QString s = rawText.trimmed();
    if(s == QLatin1String("1.5")) return QStringLiteral("1.5");
    // SecureCRT / Windows DCB stop bits enum: 0=1, 1=1.5, 2=2
    switch(code) {
    case 1: return QStringLiteral("1.5");
    case 2: return QStringLiteral("2");
    default: return QStringLiteral("1");
    }
}

inline QString mapCrtDataBits(quint32 code)
{
    if(code >= 5 && code <= 8) {
        return QString::number(code);
    }
    return QStringLiteral("8");
}

inline QString normalizeCrtGroup(const QString &rawGroup)
{
    return WindTermSessionParser::Detail::normalizeGroupName(rawGroup);
}

inline void applyCrtEncoding(HostInfo *hi, const QString &rawEnc)
{
    if(!hi) {
        return;
    }
    const QString enc = rawEnc.trimmed();
    if(enc.isEmpty() || enc.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0) {
        return;
    }
    QVariantMap cfg = hi->configure(hi->type);
    cfg.insert(QStringLiteral("textCodec"), enc);
    cfg.insert(QStringLiteral("textcodec"), enc);
    hi->updateConfigure(hi->type, cfg);
}

inline void applyCrtEmulation(HostInfo *hi, const QString &rawEmulation)
{
    if(!hi) {
        return;
    }
    if(hi->type != SshWithSftp && hi->type != Telnet && hi->type != RLogin) {
        return;
    }
    const QString mapped = WoTerminalType::mapExternalEmulation(rawEmulation);
    if(mapped.isEmpty()) {
        return;
    }
    QVariantMap cfg = hi->configure(hi->type);
    cfg.insert(QStringLiteral("termType"), mapped);
    hi->updateConfigure(hi->type, cfg);
}

inline bool isMetadataOrDefaultName(const QString &name)
{
    return name.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0
        || name.compare(QStringLiteral("__FolderData__"), Qt::CaseInsensitive) == 0;
}

// Unified field map representation shared by both .ini and .xml SecureCRT parsers.
struct RawSessionFields {
    QMap<QString, QString> strings;
    QMap<QString, quint32> dwords;
    QStringList descriptionLines;

    QString firstString(const QStringList &keys) const
    {
        for(int i = 0; i < keys.size(); ++i) {
            const QString v = strings.value(keys.at(i)).trimmed();
            if(!v.isEmpty()) {
                return v;
            }
        }
        return QString();
    }

    bool firstDword(const QStringList &keys, quint32 *outVal) const
    {
        for(int i = 0; i < keys.size(); ++i) {
            auto it = dwords.constFind(keys.at(i));
            if(it != dwords.constEnd()) {
                if(outVal) {
                    *outVal = it.value();
                }
                return true;
            }
        }
        return false;
    }
};

enum BuildStatus {
    BuildOk = 0,
    BuildSkipUnsupported = 1,
    BuildSkipInvalid = 2
};

inline BuildStatus buildHostInfo(const RawSessionFields &fields,
                                 const QString &rawSessionName,
                                 const QString &rawGroupPath,
                                 QSet<QString> &usedNames,
                                 HostInfo *outHost)
{
    const QString protoRaw = fields.firstString(QStringList() << QStringLiteral("Protocol Name"));
    if(protoRaw.isEmpty()) {
        return BuildSkipUnsupported;
    }
    const QString proto = protoRaw.toLower();

    HostInfo hi;
    if(proto == QLatin1String("ssh2") || proto == QLatin1String("ssh1") || proto == QLatin1String("ssh")) {
        hi.type = SshWithSftp;
        QStringList portKeys;
        if(proto == QLatin1String("ssh1")) {
            portKeys << QStringLiteral("[SSH1] Port") << QStringLiteral("[SSH2] Port") << QStringLiteral("Port");
        }else{
            portKeys << QStringLiteral("[SSH2] Port") << QStringLiteral("[SSH1] Port") << QStringLiteral("Port");
        }
        quint32 portVal = 22;
        if(fields.firstDword(portKeys, &portVal) && portVal > 0 && portVal <= 65535) {
            hi.port = static_cast<int>(portVal);
        }else{
            hi.port = 22;
        }
        hi.host = fields.firstString(QStringList()
            << QStringLiteral("Hostname")
            << QStringLiteral("[SSH2] Hostname")
            << QStringLiteral("[SSH1] Hostname"));
        hi.user = fields.firstString(QStringList()
            << QStringLiteral("Username")
            << QStringLiteral("[SSH2] Username")
            << QStringLiteral("[SSH1] Username"));
    }else if(proto == QLatin1String("telnet") || proto == QLatin1String("telnet/ssl")) {
        hi.type = Telnet;
        quint32 portVal = 23;
        if(fields.firstDword(QStringList()
               << QStringLiteral("[Telnet] Port")
               << QStringLiteral("[Telnet/SSL] Port")
               << QStringLiteral("Port"), &portVal)
           && portVal > 0 && portVal <= 65535) {
            hi.port = static_cast<int>(portVal);
        }else{
            hi.port = 23;
        }
        hi.host = fields.firstString(QStringList() << QStringLiteral("Hostname"));
        hi.user = fields.firstString(QStringList() << QStringLiteral("Username"));
    }else if(proto == QLatin1String("rlogin")) {
        hi.type = RLogin;
        quint32 portVal = 513;
        if(fields.firstDword(QStringList() << QStringLiteral("[RLogin] Port") << QStringLiteral("Port"), &portVal)
           && portVal > 0 && portVal <= 65535) {
            hi.port = static_cast<int>(portVal);
        }else{
            hi.port = 513;
        }
        hi.host = fields.firstString(QStringList() << QStringLiteral("Hostname"));
        hi.user = fields.firstString(QStringList() << QStringLiteral("Username"));
    }else if(proto == QLatin1String("rdp")) {
        hi.type = Mstsc;
        quint32 portVal = 3389;
        if(fields.firstDword(QStringList() << QStringLiteral("[RDP] Port") << QStringLiteral("Port"), &portVal)
           && portVal > 0 && portVal <= 65535) {
            hi.port = static_cast<int>(portVal);
        }else{
            hi.port = 3389;
        }
        hi.host = fields.firstString(QStringList() << QStringLiteral("Hostname"));
        hi.user = fields.firstString(QStringList() << QStringLiteral("Username"));
    }else if(proto == QLatin1String("serial")) {
        hi.type = SerialPort;
        hi.port = 0;
        hi.host = fields.firstString(QStringList()
            << QStringLiteral("Com Port")
            << QStringLiteral("Serial Port")
            << QStringLiteral("Hostname"));
        if(hi.host.isEmpty()) {
            return BuildSkipInvalid;
        }
        quint32 baud = 9600;
        if(fields.firstDword(QStringList() << QStringLiteral("Baud Rate"), &baud) && baud > 0) {
            hi.baudRate = QString::number(baud);
        }else{
            hi.baudRate = QStringLiteral("9600");
        }
        quint32 dataBits = 8;
        fields.firstDword(QStringList() << QStringLiteral("Data Bits"), &dataBits);
        hi.dataBits = mapCrtDataBits(dataBits);

        quint32 parityCode = 0;
        fields.firstDword(QStringList() << QStringLiteral("Parity"), &parityCode);
        hi.parity = mapCrtParity(parityCode, fields.firstString(QStringList() << QStringLiteral("Parity")));

        quint32 stopCode = 0;
        fields.firstDword(QStringList() << QStringLiteral("Stop Bits"), &stopCode);
        hi.stopBits = mapCrtStopBits(stopCode, fields.firstString(QStringList() << QStringLiteral("Stop Bits")));

        quint32 rtsCts = 0;
        quint32 xonXoff = 0;
        fields.firstDword(QStringList() << QStringLiteral("RTS/CTS Flow Control"), &rtsCts);
        fields.firstDword(QStringList() << QStringLiteral("XON/XOFF Flow Control"), &xonXoff);
        if(rtsCts != 0) {
            hi.flowControl = QStringLiteral("RTS/CTS");
        }else if(xonXoff != 0) {
            hi.flowControl = QStringLiteral("XON/XOFF");
        }else{
            hi.flowControl = QStringLiteral("None");
        }
    }else{
        // LocalShell / Raw / TAPI / etc.
        return BuildSkipUnsupported;
    }

    if(hi.type != SerialPort && hi.host.isEmpty()) {
        return BuildSkipInvalid;
    }

    QString baseName = rawSessionName.trimmed();
    if(baseName.isEmpty()) {
        baseName = hi.user.isEmpty() ? hi.host : QStringLiteral("%1@%2").arg(hi.user, hi.host);
    }
    hi.name = WindTermSessionParser::Detail::makeUniqueSessionName(baseName, usedNames);
    hi.group = normalizeCrtGroup(rawGroupPath);

    if(!fields.descriptionLines.isEmpty()) {
        QStringList cleaned;
        for(int i = 0; i < fields.descriptionLines.size(); ++i) {
            const QString line = fields.descriptionLines.at(i).trimmed();
            if(!line.isEmpty()) {
                cleaned.append(line);
            }
        }
        hi.memo = cleaned.join(QLatin1Char('\n'));
    }

    applyCrtEncoding(&hi, fields.firstString(QStringList() << QStringLiteral("Character Encoding")));
    applyCrtEmulation(&hi, fields.firstString(QStringList() << QStringLiteral("Emulation")));

    if(outHost) {
        *outHost = hi;
    }
    return BuildOk;
}

inline RawSessionFields parseIniFields(const QByteArray &bytes)
{
    RawSessionFields fields;
    QTextCodec *codec = QTextCodec::codecForUtfText(bytes, QTextCodec::codecForName("UTF-8"));
    QString content = codec ? codec->toUnicode(bytes) : QString::fromUtf8(bytes);
    content.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    content.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = content.split(QLatin1Char('\n'));

    for(int i = 0; i < lines.size(); ++i) {
        const QString rawLine = lines.at(i);
        const QString line = rawLine.trimmed();
        if(line.size() < 5 || line.at(1) != QLatin1Char(':') || line.at(2) != QLatin1Char('"')) {
            continue;
        }
        const QChar typePrefix = line.at(0);
        const int endQuote = line.indexOf(QStringLiteral("\"="), 3);
        if(endQuote < 3) {
            continue;
        }
        const QString key = line.mid(3, endQuote - 3);
        const QString val = line.mid(endQuote + 2);

        if(typePrefix == QLatin1Char('S')) {
            // Never read encrypted SecureCRT password fields
            if(key.compare(QStringLiteral("Password"), Qt::CaseInsensitive) == 0
               || key.compare(QStringLiteral("Password V2"), Qt::CaseInsensitive) == 0) {
                continue;
            }
            fields.strings.insert(key, val);
        }else if(typePrefix == QLatin1Char('D')) {
            quint32 num = 0;
            if(parseDwordHex(val, &num)) {
                fields.dwords.insert(key, num);
            }
        }else if(typePrefix == QLatin1Char('Z')) {
            quint32 count = 0;
            if(parseDwordHex(val, &count) && count > 0) {
                const int n = static_cast<int>(qMin<quint32>(count, 1000));
                if(key.compare(QStringLiteral("Description"), Qt::CaseInsensitive) == 0) {
                    for(int k = 0; k < n && (i + 1) < lines.size(); ++k) {
                        ++i;
                        fields.descriptionLines.append(lines.at(i));
                    }
                }else{
                    i = qMin(lines.size() - 1, i + n);
                }
            }
        }
    }
    return fields;
}

inline void scanIniDirectoryRecursive(const QString &rootDirPath,
                                      const QString &currentDirPath,
                                      QSet<QString> &usedNames,
                                      ParseResult *outRes)
{
    QDir rootDir(rootDirPath);
    QDir curDir(currentDirPath);
    const QFileInfoList entries = curDir.entryInfoList(
        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
        QDir::Name | QDir::IgnoreCase | QDir::DirsLast);

    for(int i = 0; i < entries.size(); ++i) {
        const QFileInfo &fi = entries.at(i);
        if(fi.isDir()) {
            scanIniDirectoryRecursive(rootDirPath, fi.absoluteFilePath(), usedNames, outRes);
            continue;
        }
        if(!fi.fileName().endsWith(QStringLiteral(".ini"), Qt::CaseInsensitive)) {
            continue;
        }
        const QString baseName = fi.completeBaseName();
        if(isMetadataOrDefaultName(baseName)) {
            continue;
        }

        QFile f(fi.absoluteFilePath());
        if(!f.open(QIODevice::ReadOnly)) {
            outRes->warnings.append(QStringLiteral("%1: %2").arg(fi.fileName(), f.errorString()));
            continue;
        }
        const QByteArray bytes = f.readAll();
        f.close();
        outRes->filesScanned++;

        QString relDir = rootDir.relativeFilePath(fi.absolutePath());
        if(relDir == QLatin1String(".") || relDir.isEmpty()) {
            relDir.clear();
        }

        const RawSessionFields fields = parseIniFields(bytes);
        HostInfo hi;
        const BuildStatus status = buildHostInfo(fields, baseName, relDir, usedNames, &hi);
        if(status == BuildOk) {
            outRes->sessions.append(hi);
        }else if(status == BuildSkipUnsupported) {
            outRes->skippedLocalOrUnsupported++;
        }else{
            outRes->skippedInvalid++;
        }
    }
}

inline bool hasDirectStringChild(const QDomElement &el, const QString &name)
{
    for(QDomElement child = el.firstChildElement(QStringLiteral("string"));
        !child.isNull();
        child = child.nextSiblingElement(QStringLiteral("string"))) {
        if(child.attribute(QStringLiteral("name")) == name) {
            return true;
        }
    }
    return false;
}

inline RawSessionFields parseXmlSessionElement(const QDomElement &el)
{
    RawSessionFields fields;
    for(QDomElement child = el.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        const QString tag = child.tagName();
        const QString name = child.attribute(QStringLiteral("name"));
        if(name.isEmpty()) {
            continue;
        }
        if(tag == QLatin1String("string")) {
            if(name.compare(QStringLiteral("Password"), Qt::CaseInsensitive) == 0
               || name.compare(QStringLiteral("Password V2"), Qt::CaseInsensitive) == 0) {
                continue;
            }
            fields.strings.insert(name, child.text());
        }else if(tag == QLatin1String("dword")) {
            quint32 num = 0;
            if(parseDwordXml(child.text(), &num)) {
                fields.dwords.insert(name, num);
            }
        }else if(tag == QLatin1String("multisz") && name.compare(QStringLiteral("Description"), Qt::CaseInsensitive) == 0) {
            for(QDomElement sEl = child.firstChildElement(QStringLiteral("string"));
                !sEl.isNull();
                sEl = sEl.nextSiblingElement(QStringLiteral("string"))) {
                fields.descriptionLines.append(sEl.text());
            }
        }
    }
    return fields;
}

inline void traverseXmlSessions(const QDomElement &parentEl,
                                const QStringList &groupStack,
                                QSet<QString> &usedNames,
                                ParseResult *outRes)
{
    for(QDomElement el = parentEl.firstChildElement(QStringLiteral("key"));
        !el.isNull();
        el = el.nextSiblingElement(QStringLiteral("key"))) {
        const QString keyName = el.attribute(QStringLiteral("name")).trimmed();
        if(keyName.isEmpty() || isMetadataOrDefaultName(keyName)) {
            continue;
        }

        const bool isSession = hasDirectStringChild(el, QStringLiteral("Protocol Name"));
        if(isSession) {
            const RawSessionFields fields = parseXmlSessionElement(el);
            HostInfo hi;
            const QString groupPath = groupStack.join(QLatin1Char('/'));
            const BuildStatus status = buildHostInfo(fields, keyName, groupPath, usedNames, &hi);
            if(status == BuildOk) {
                outRes->sessions.append(hi);
            }else if(status == BuildSkipUnsupported) {
                outRes->skippedLocalOrUnsupported++;
            }else{
                outRes->skippedInvalid++;
            }
        }else{
            // Folder node (may contain nested folders and/or sessions)
            QStringList nextStack = groupStack;
            nextStack.append(keyName);
            traverseXmlSessions(el, nextStack, usedNames, outRes);
        }
    }
}

} // namespace Detail

inline ParseResult parseSessionsDirectory(const QString &dirPath)
{
    ParseResult res;
    QFileInfo fi(dirPath);
    if(!fi.exists() || !fi.isDir()) {
        res.warnings.append(QStringLiteral("Directory does not exist: %1").arg(dirPath));
        return res;
    }
    QSet<QString> usedNames;
    Detail::scanIniDirectoryRecursive(fi.absoluteFilePath(), fi.absoluteFilePath(), usedNames, &res);
    return res;
}

inline ParseResult parseXmlBytes(const QByteArray &xmlBytes)
{
    ParseResult res;
    QDomDocument doc;
    QString errMsg;
    int errLine = 0;
    if(!doc.setContent(xmlBytes, &errMsg, &errLine)) {
        res.warnings.append(QStringLiteral("XML parse error at line %1: %2").arg(errLine).arg(errMsg));
        return res;
    }
    const QDomElement vanDyke = doc.firstChildElement(QStringLiteral("VanDyke"));
    if(vanDyke.isNull()) {
        res.warnings.append(QStringLiteral("Missing <VanDyke> root element in SecureCRT XML."));
        return res;
    }

    QDomElement sessionsEl;
    for(QDomElement keyEl = vanDyke.firstChildElement(QStringLiteral("key"));
        !keyEl.isNull();
        keyEl = keyEl.nextSiblingElement(QStringLiteral("key"))) {
        if(keyEl.attribute(QStringLiteral("name")) == QLatin1String("Sessions")) {
            sessionsEl = keyEl;
            break;
        }
    }
    if(sessionsEl.isNull()) {
        res.warnings.append(QStringLiteral("Missing <key name=\"Sessions\"> section in SecureCRT XML."));
        return res;
    }

    res.filesScanned = 1;
    QSet<QString> usedNames;
    Detail::traverseXmlSessions(sessionsEl, QStringList(), usedNames, &res);
    return res;
}

inline ParseResult parseXmlFile(const QString &xmlPath)
{
    ParseResult res;
    QFile f(xmlPath);
    if(!f.open(QIODevice::ReadOnly)) {
        res.warnings.append(QStringLiteral("Cannot open %1: %2").arg(xmlPath, f.errorString()));
        return res;
    }
    const QByteArray bytes = f.readAll();
    f.close();
    return parseXmlBytes(bytes);
}

} // namespace SecureCRTSessionParser
