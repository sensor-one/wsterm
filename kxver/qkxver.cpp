/*******************************************************************************************
*
* Open-source Community implementation of QKxVer for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#include "qkxver.h"

#include <QCryptographicHash>
#include <QHostInfo>
#include <QNetworkInterface>
#include <QSysInfo>
#include <climits>

Q_GLOBAL_STATIC(QKxVer, gKxVer)

QKxVer::QKxVer(QObject *parent)
    : QObject(parent)
{
    probeBestMid();
}

QKxVer::~QKxVer()
{
}

QKxVer *QKxVer::instance()
{
    return gKxVer;
}

void QKxVer::installQSettingCipher()
{
    // Community build uses standard QSettings format.
}

QKxVer::ELicenseType QKxVer::licenseType() const
{
    return EUltimateVersion;
}

bool QKxVer::isFreeVersion() const
{
    return false;
}

bool QKxVer::isFullFeather() const
{
    return true;
}

bool QKxVer::isUltimateVersion() const
{
    return true;
}

bool QKxVer::isExpired() const
{
    return false;
}

int QKxVer::maxTabCount() const
{
    return INT_MAX;
}

int QKxVer::maxSessionCount() const
{
    return INT_MAX;
}

int QKxVer::expireDaysLeft() const
{
    return 0;
}

QDate QKxVer::sinceDate() const
{
    return QDate(1972, 1, 1);
}

QDate QKxVer::expireDate() const
{
    return QDate(9999, 12, 30);
}

QString QKxVer::licenseKey() const
{
    return QString();
}

QString QKxVer::machineID() const
{
    return m_machineId;
}

QString QKxVer::machineProbeID() const
{
    return m_machineId;
}

void QKxVer::probeBestMid()
{
    QByteArray raw = QSysInfo::machineUniqueId();
    if(raw.isEmpty()) {
        raw = QHostInfo::localHostName().toUtf8();
    }
    QByteArray hash = QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex();
    m_machineId = QString::fromLatin1(hash.left(32)).toUpper();
}

bool QKxVer::forceProbeMidToMachineMid()
{
    probeBestMid();
    return !m_machineId.isEmpty();
}

QString QKxVer::machineInformation() const
{
    return QString("%1/%2").arg(QSysInfo::prettyProductName(), QHostInfo::localHostName());
}

QString QKxVer::reportInformation() const
{
    return QString();
}

QString QKxVer::macAddressesAsString() const
{
    QStringList macs;
    QList<QNetworkInterface> ifs = QNetworkInterface::allInterfaces();
    for(int i = 0; i < ifs.size(); ++i) {
        const QNetworkInterface &iface = ifs.at(i);
        if(!(iface.flags() & QNetworkInterface::IsLoopBack)) {
            QString hw = iface.hardwareAddress();
            if(!hw.isEmpty()) {
                macs.append(hw);
            }
        }
    }
    return macs.join("\n");
}

QString QKxVer::buildRedeemInformation(const QString &code) const
{
    Q_UNUSED(code);
    return QString();
}

QString QKxVer::encryptKey(const QString &mid, const QString &key) const
{
    Q_UNUSED(mid);
    Q_UNUSED(key);
    return QString();
}

QString QKxVer::decryptKey(const QString &mid, const QString &data) const
{
    Q_UNUSED(mid);
    Q_UNUSED(data);
    return QString();
}

bool QKxVer::valid(const QString &key, int &licenseType, QString &errMsg) const
{
    Q_UNUSED(key);
    licenseType = EFreeVersion;
    errMsg = tr("Commercial license activation is not available in the open-source community build.");
    return false;
}

bool QKxVer::parse(const QString &key, QString &errMsg)
{
    Q_UNUSED(key);
    errMsg = tr("Commercial license activation is not available in the open-source community build.");
    return false;
}

bool QKxVer::remove()
{
    return false;
}
