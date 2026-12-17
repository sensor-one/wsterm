/*******************************************************************************************
*
* Copyright (C) 2022 Guangzhou AoYiDuo Network Technology Co.,Ltd. All Rights Reserved.
*
* Contact: http://www.aoyiduo.com
*
*   this file is used under the terms of the Apache License, Version 2.0
* more information follow the website: https://www.apache.org/licenses/LICENSE-2.0.txt
*
*******************************************************************************************/

#include "qwocommandhistory.h"
#include "qwosetting.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <algorithm>

namespace {
static const int kMaxHistoryEntries = 1500;
static const int kMaxSessionsPerEntry = 16;
}

QWoCommandHistory *QWoCommandHistory::instance()
{
    static QPointer<QWoCommandHistory> s_inst;
    if(s_inst.isNull()) {
        s_inst = new QWoCommandHistory(QCoreApplication::instance());
    }
    return s_inst;
}

QWoCommandHistory::QWoCommandHistory(QObject *parent)
    : QObject(parent)
    , m_dirty(false)
{
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(1500);
    QObject::connect(m_saveTimer, &QTimer::timeout, this, &QWoCommandHistory::flushNow);

    load();
}

QWoCommandHistory::~QWoCommandHistory()
{
    flushNow();
}

QString QWoCommandHistory::storagePath() const
{
    return QDir::cleanPath(QWoSetting::applicationDataPath() + QStringLiteral("/command_history.json"));
}

void QWoCommandHistory::recordCommand(const QString &rawCommand, const QString &sessionKey)
{
    if(!QWoSetting::termAutoCompleteEnabled()) {
        return;
    }
    if(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand(rawCommand)) {
        return;
    }
    const QString cmd = rawCommand.trimmed();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const QString sk = sessionKey.trimmed();

    auto it = m_indexByCmd.constFind(cmd);
    if(it != m_indexByCmd.constEnd() && it.value() >= 0 && it.value() < m_entries.size()) {
        WoCommandHistoryEntry &e = m_entries[it.value()];
        e.count += 1;
        e.lastUsed = now;
        if(!sk.isEmpty()) {
            e.sessions.removeAll(sk);
            e.sessions.prepend(sk);
            while(e.sessions.size() > kMaxSessionsPerEntry) {
                e.sessions.removeLast();
            }
        }
    }else{
        WoCommandHistoryEntry e;
        e.command = cmd;
        e.count = 1;
        e.lastUsed = now;
        if(!sk.isEmpty()) {
            e.sessions.append(sk);
        }
        m_indexByCmd.insert(cmd, m_entries.size());
        m_entries.append(e);
        trimIfNeeded();
    }

    m_dirty = true;
    scheduleSave();
}

QList<WoCommandSuggestion> QWoCommandHistory::suggest(const QString &typedPrefix,
                                                      const QString &sessionKey,
                                                      int maxResults) const
{
    return WoCommandHistoryUtil::filterAndRankSuggestions(
        m_entries, typedPrefix, sessionKey.trimmed(), QDateTime::currentSecsSinceEpoch(), maxResults);
}

int QWoCommandHistory::entryCount() const
{
    return m_entries.size();
}

void QWoCommandHistory::clear()
{
    m_entries.clear();
    m_indexByCmd.clear();
    m_dirty = true;
    flushNow();
}

void QWoCommandHistory::flushNow()
{
    if(m_saveTimer && m_saveTimer->isActive()) {
        m_saveTimer->stop();
    }
    if(m_dirty) {
        save();
        m_dirty = false;
    }
}

void QWoCommandHistory::scheduleSave()
{
    if(m_saveTimer) {
        m_saveTimer->start();
    }
}

void QWoCommandHistory::trimIfNeeded()
{
    if(m_entries.size() <= kMaxHistoryEntries) {
        return;
    }
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    std::sort(m_entries.begin(), m_entries.end(), [now](const WoCommandHistoryEntry &a, const WoCommandHistoryEntry &b) {
        const double sa = WoCommandHistoryUtil::computeEntryScore(a, QString(), now);
        const double sb = WoCommandHistoryUtil::computeEntryScore(b, QString(), now);
        if(sa != sb) {
            return sa > sb;
        }
        return a.lastUsed > b.lastUsed;
    });
    while(m_entries.size() > kMaxHistoryEntries) {
        m_entries.removeLast();
    }
    m_indexByCmd.clear();
    for(int i = 0; i < m_entries.size(); ++i) {
        m_indexByCmd.insert(m_entries.at(i).command, i);
    }
}

void QWoCommandHistory::load()
{
    m_entries.clear();
    m_indexByCmd.clear();

    QFile f(storagePath());
    if(!f.exists() || !f.open(QIODevice::ReadOnly)) {
        return;
    }
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    f.close();
    if(err.error != QJsonParseError::NoError || !doc.isArray()) {
        return;
    }
    const QJsonArray arr = doc.array();
    m_entries.reserve(arr.size());
    for(int i = 0; i < arr.size(); ++i) {
        const QJsonObject obj = arr.at(i).toObject();
        const QString cmd = obj.value(QStringLiteral("c")).toString().trimmed();
        if(WoCommandHistoryUtil::isSensitiveOrIgnoredCommand(cmd) || m_indexByCmd.contains(cmd)) {
            continue;
        }
        WoCommandHistoryEntry e;
        e.command = cmd;
        e.count = qMax(1, obj.value(QStringLiteral("n")).toInt(1));
        e.lastUsed = static_cast<qint64>(obj.value(QStringLiteral("t")).toDouble(0));
        const QJsonArray sessArr = obj.value(QStringLiteral("s")).toArray();
        for(int j = 0; j < sessArr.size() && j < kMaxSessionsPerEntry; ++j) {
            const QString s = sessArr.at(j).toString().trimmed();
            if(!s.isEmpty() && !e.sessions.contains(s)) {
                e.sessions.append(s);
            }
        }
        m_indexByCmd.insert(cmd, m_entries.size());
        m_entries.append(e);
    }
    trimIfNeeded();
}

void QWoCommandHistory::save()
{
    const QString path = storagePath();
    QDir().mkpath(QFileInfo(path).absolutePath());

    QJsonArray arr;
    for(int i = 0; i < m_entries.size(); ++i) {
        const WoCommandHistoryEntry &e = m_entries.at(i);
        QJsonObject obj;
        obj.insert(QStringLiteral("c"), e.command);
        obj.insert(QStringLiteral("n"), e.count);
        obj.insert(QStringLiteral("t"), static_cast<double>(e.lastUsed));
        if(!e.sessions.isEmpty()) {
            QJsonArray sArr;
            for(int j = 0; j < e.sessions.size(); ++j) {
                sArr.append(e.sessions.at(j));
            }
            obj.insert(QStringLiteral("s"), sArr);
        }
        arr.append(obj);
    }

    const QString tmpPath = path + QStringLiteral(".tmp");
    QFile f(tmpPath);
    if(!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    f.close();
    QFile::remove(path);
    QFile::rename(tmpPath, path);
}
