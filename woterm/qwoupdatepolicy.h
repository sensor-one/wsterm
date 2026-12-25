/*******************************************************************************************
*
* Copyright (C) 2026 FOSTerm Contributors. All Rights Reserved.
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#ifndef QWOUPDATEPOLICY_H
#define QWOUPDATEPOLICY_H

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace QWoUpdatePolicy {

inline QString defaultFeedUrl()
{
    return QStringLiteral("http://10.190.167.117:8081/pool/fosterm/");
}

struct UpdateManifest {
    QString version;
    QString releaseDate;
    QString packageUrl;
    QString sha256;
    qint64 sizeBytes;
    QString changelogText;
    QString manifestUrl;

    UpdateManifest()
        : sizeBytes(0)
    {
    }

    bool isValid() const
    {
        return !version.isEmpty() && !packageUrl.isEmpty();
    }
};

inline QString normalizeVersion(const QString &raw)
{
    QString s = raw.trimmed();
    while(s.startsWith(QLatin1Char('v')) || s.startsWith(QLatin1Char('V'))) {
        s = s.mid(1).trimmed();
    }
    int dashIdx = s.indexOf(QLatin1Char('-'));
    if(dashIdx > 0) {
        s = s.left(dashIdx).trimmed();
    }
    return s;
}

inline QList<int> splitVersionParts(const QString &raw)
{
    QList<int> parts;
    const QString norm = normalizeVersion(raw);
    if(norm.isEmpty()) {
        return parts;
    }
    const QStringList segs = norm.split(QLatin1Char('.'), QString::SkipEmptyParts);
    for(int i = 0; i < segs.size(); ++i) {
        bool ok = false;
        int val = segs.at(i).toInt(&ok);
        if(!ok || val < 0) {
            return QList<int>();
        }
        parts.append(val);
    }
    return parts;
}

// Returns -1 if a < b, 0 if equal, 1 if a > b.
inline int compareVersions(const QString &a, const QString &b)
{
    const QList<int> pa = splitVersionParts(a);
    const QList<int> pb = splitVersionParts(b);
    if(pa.isEmpty() && pb.isEmpty()) {
        return 0;
    }
    if(pa.isEmpty()) {
        return -1;
    }
    if(pb.isEmpty()) {
        return 1;
    }
    const int n = qMax(pa.size(), pb.size());
    for(int i = 0; i < n; ++i) {
        const int va = (i < pa.size()) ? pa.at(i) : 0;
        const int vb = (i < pb.size()) ? pb.at(i) : 0;
        if(va < vb) {
            return -1;
        }
        if(va > vb) {
            return 1;
        }
    }
    return 0;
}

inline QString resolveManifestUrl(const QString &sourceUrl)
{
    QString trimmed = sourceUrl.trimmed();
    if(trimmed.isEmpty()) {
        return QString();
    }
    if(!trimmed.contains(QStringLiteral("://"))) {
        trimmed = QStringLiteral("http://") + trimmed;
    }
    QUrl url(trimmed);
    const QString scheme = url.scheme().toLower();
    if(!url.isValid() || (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) || url.host().isEmpty()) {
        return QString();
    }
    QString path = url.path();
    if(path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        return url.toString();
    }
    if(!path.endsWith(QLatin1Char('/'))) {
        path.append(QLatin1Char('/'));
    }
    path.append(QStringLiteral("latest.json"));
    url.setPath(path);
    return url.toString();
}

inline QString resolvePackageUrl(const QString &manifestUrl, const QString &rawPkgUrl)
{
    const QString trimmed = rawPkgUrl.trimmed();
    if(trimmed.isEmpty()) {
        return QString();
    }
    QUrl pkg(trimmed);
    if(pkg.isValid() && !pkg.scheme().isEmpty()) {
        const QString scheme = pkg.scheme().toLower();
        if(scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) {
            return QString();
        }
        return pkg.host().isEmpty() ? QString() : pkg.toString();
    }
    QUrl base(manifestUrl);
    const QString baseScheme = base.scheme().toLower();
    if(!base.isValid() || (baseScheme != QStringLiteral("http") && baseScheme != QStringLiteral("https"))) {
        return QString();
    }
    QUrl resolved = base.resolved(QUrl(trimmed));
    const QString resScheme = resolved.scheme().toLower();
    if(!resolved.isValid() || (resScheme != QStringLiteral("http") && resScheme != QStringLiteral("https")) || resolved.host().isEmpty()) {
        return QString();
    }
    return resolved.toString();
}

inline QString formatChangelogValue(const QJsonValue &val)
{
    if(val.isArray()) {
        QStringList lines;
        const QJsonArray arr = val.toArray();
        for(int i = 0; i < arr.size(); ++i) {
            const QString line = arr.at(i).toString().trimmed();
            if(!line.isEmpty()) {
                if(line.startsWith(QLatin1Char('-')) || line.startsWith(QLatin1Char('*'))) {
                    lines.append(line);
                } else {
                    lines.append(QStringLiteral("- ") + line);
                }
            }
        }
        return lines.join(QLatin1Char('\n'));
    }
    if(val.isString()) {
        return val.toString().trimmed();
    }
    return QString();
}

inline bool parseManifestJson(const QByteArray &rawBytes,
                              const QString &manifestUrl,
                              const QString &currentVersion,
                              UpdateManifest *out,
                              QString *errOut = nullptr)
{
    if(!out) {
        return false;
    }
    QByteArray clean = rawBytes;
    if(clean.startsWith("\xEF\xBB\xBF")) {
        clean.remove(0, 3);
    }
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(clean, &parseErr);
    if(parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if(errOut) {
            *errOut = parseErr.errorString();
        }
        return false;
    }
    const QJsonObject obj = doc.object();
    const QString version = normalizeVersion(obj.value(QStringLiteral("version")).toString());
    if(splitVersionParts(version).isEmpty()) {
        if(errOut) {
            *errOut = QStringLiteral("Invalid or missing version field");
        }
        return false;
    }
    QString rawPkg = obj.value(QStringLiteral("package_url")).toString().trimmed();
    if(rawPkg.isEmpty()) {
        rawPkg = obj.value(QStringLiteral("url")).toString().trimmed();
    }
    const QString pkgUrl = resolvePackageUrl(manifestUrl, rawPkg);
    if(pkgUrl.isEmpty()) {
        if(errOut) {
            *errOut = QStringLiteral("Invalid or missing package_url field");
        }
        return false;
    }

    UpdateManifest m;
    m.version = version;
    m.releaseDate = obj.value(QStringLiteral("release_date")).toString().trimmed();
    m.packageUrl = pkgUrl;
    m.sha256 = obj.value(QStringLiteral("sha256")).toString().trimmed().toLower();
    m.sizeBytes = static_cast<qint64>(obj.value(QStringLiteral("size")).toDouble(0.0));
    m.manifestUrl = manifestUrl;

    QString changelog = formatChangelogValue(obj.value(QStringLiteral("changelog")));
    if(changelog.isEmpty()) {
        changelog = formatChangelogValue(obj.value(QStringLiteral("notes")));
    }

    // Optional multi-version history: merge entries newer than currentVersion when provided.
    const QJsonValue histVal = obj.value(QStringLiteral("history"));
    if(histVal.isArray()) {
        const QJsonArray histArr = histVal.toArray();
        QStringList blocks;
        for(int i = 0; i < histArr.size(); ++i) {
            if(!histArr.at(i).isObject()) {
                continue;
            }
            const QJsonObject item = histArr.at(i).toObject();
            const QString hv = normalizeVersion(item.value(QStringLiteral("version")).toString());
            if(hv.isEmpty()) {
                continue;
            }
            if(!currentVersion.isEmpty() && compareVersions(hv, currentVersion) <= 0) {
                continue;
            }
            if(compareVersions(hv, m.version) > 0) {
                continue;
            }
            const QString hdate = item.value(QStringLiteral("release_date")).toString().trimmed();
            const QString hnotes = formatChangelogValue(item.value(QStringLiteral("changelog")));
            if(hnotes.isEmpty()) {
                continue;
            }
            QString header = QStringLiteral("v") + hv;
            if(!hdate.isEmpty()) {
                header += QStringLiteral(" (") + hdate + QStringLiteral(")");
            }
            blocks.append(header + QLatin1Char('\n') + hnotes);
        }
        if(!blocks.isEmpty()) {
            changelog = blocks.join(QStringLiteral("\n\n"));
        }
    }

    m.changelogText = changelog;
    *out = m;
    return true;
}

inline QString readFeedUrlFromConfigFile(const QString &appDirPath)
{
    if(appDirPath.isEmpty()) {
        return QString();
    }
    const QDir binDir(appDirPath);
    QStringList candidates;
    candidates << QDir::cleanPath(binDir.absoluteFilePath(QStringLiteral("../update.json")))
               << QDir::cleanPath(binDir.absoluteFilePath(QStringLiteral("update.json")));
    for(int i = 0; i < candidates.size(); ++i) {
        QFile f(candidates.at(i));
        if(!f.exists() || !f.open(QIODevice::ReadOnly)) {
            continue;
        }
        QByteArray raw = f.readAll();
        if(raw.startsWith("\xEF\xBB\xBF")) {
            raw.remove(0, 3);
        }
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if(!doc.isObject()) {
            continue;
        }
        const QJsonObject obj = doc.object();
        QString url = obj.value(QStringLiteral("update_url")).toString().trimmed();
        if(url.isEmpty()) {
            url = obj.value(QStringLiteral("url")).toString().trimmed();
        }
        if(!url.isEmpty()) {
            return url;
        }
    }
    return QString();
}

} // namespace QWoUpdatePolicy

Q_DECLARE_METATYPE(QWoUpdatePolicy::UpdateManifest)

#endif // QWOUPDATEPOLICY_H
