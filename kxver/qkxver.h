/*******************************************************************************************
*
* Open-source Community Free-Edition implementation of QKxVer for WoTerm builds.
* Strictly operates in EFreeVersion mode without bypassing commercial features.
*
*******************************************************************************************/

#pragma once

#include <QObject>
#include <QString>
#include <QDate>

class QKxLicense
{
public:
    enum ELicenseType {
        EFreeVersion = 0,
        ETrialVersion = 1,
        ESchoolVersion = 2,
        EUltimateVersion = 3
    };
};

class QKxVer : public QObject
{
    Q_OBJECT
public:
    typedef QKxLicense::ELicenseType ELicenseType;
    static const ELicenseType EFreeVersion = QKxLicense::EFreeVersion;
    static const ELicenseType ETrialVersion = QKxLicense::ETrialVersion;
    static const ELicenseType ESchoolVersion = QKxLicense::ESchoolVersion;
    static const ELicenseType EUltimateVersion = QKxLicense::EUltimateVersion;

public:
    explicit QKxVer(QObject *parent = nullptr);
    virtual ~QKxVer();

    static QKxVer *instance();
    static void installQSettingCipher();

    ELicenseType licenseType() const;
    bool isFreeVersion() const;
    bool isFullFeather() const;
    bool isUltimateVersion() const;
    bool isExpired() const;

    int maxTabCount() const;
    int maxSessionCount() const;
    int expireDaysLeft() const;
    QDate sinceDate() const;
    QDate expireDate() const;

    QString licenseKey() const;
    QString machineID() const;
    QString machineProbeID() const;
    void probeBestMid();
    bool forceProbeMidToMachineMid();
    QString machineInformation() const;
    QString reportInformation() const;
    QString macAddressesAsString() const;
    QString buildRedeemInformation(const QString &code) const;
    QString encryptKey(const QString &mid, const QString &key) const;
    QString decryptKey(const QString &mid, const QString &data) const;

    bool valid(const QString &key, int &licenseType, QString &errMsg) const;
    bool parse(const QString &key, QString &errMsg);
    bool remove();

private:
    QString m_machineId;
};
