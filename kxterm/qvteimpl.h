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

#ifndef QVTEIMPL_H
#define QVTEIMPL_H

#include <QObject>
#include <QPointer>
#include <QFont>
#include <QByteArray>

#include "qvtedef.h"

class QTextCodec;
class QKxScreen;
class QKxHistory;
class QKxColorSchema;
class QTimer;

struct VTerm;
struct VTermState;

class QVteImpl : public QObject
{
    Q_OBJECT
private:
    enum UpdateFlag {
        UF_Normal = 0x1,
        UF_FullScreen = 0x2
    };
    Q_DECLARE_FLAGS(UpdateFlags, UpdateFlag)
public:
    explicit QVteImpl(QObject *parent = nullptr);
    virtual ~QVteImpl();
    void setFont(const QFont& ft);
    void setColorSchema(QKxColorSchema *schema);

    QString textCodec() const;
    void setTextCodec(const QString& code);
    QTextCodec *getTextCodec();

    void process(const QByteArray& data);
    void unicodeProcess(const QString& data);
    void resize(int rows, int cols);
    void reset();
    unsigned int states();
    bool isAnsiMode() const;
    bool bracketedPaste() const;
    bool focusReporting() const;
    unsigned int kittyKeyboardFlags() const;
    int modifyOtherKeysLevel() const;

    QKxScreen *screen();
    bool appMode();
    bool isAltScreen() const;

    void clearAll();

    int historySize();
    void setHistorySize(int s);
    void setHistoryFile(const QString& file);
    void stopHistoryFile();
    bool hasHistoryFile() const;
    void resetState();

    void cleanHistory();
    void cleanScreen();
    void cleanAll();
signals:
    void sendData(const QByteArray& data);
    void screenChanged();
    void contentChanged(bool full);
    void titleChanged(const QString& title);
    void workingDirectoryChanged(const QString& path);
    void desktopNotification(const QString& title, const QString& body);
private:
    void initVTerm();
    void flushContentChanged();
    bool isUtf8Codec() const;
    void ttyWrite(const char *s, size_t len);
    void ttyWrite(const char *s);
    void handleOsc4(const QString &payload);
    void handleOsc7(const QString &payload);
    void handleOscDynamicColor(int osc, const QString &payload);
    void handleOscNotification(int osc, const QString &payload);
    void queryColorScheme();
    void applyClipboard(const QByteArray &utf8Data);

    // libvterm static callback bridges
    static void cbOutput(const char *s, size_t len, void *user);
    friend struct LibVTermBridge;
private:
    QTextCodec *m_codec;

    QPointer<QKxScreen> m_cmdScreen;
    QPointer<QKxScreen> m_appScreen;
    QPointer<QKxScreen> m_screen;
    QPointer<QKxColorSchema> m_colorSchema;
    QTimer *m_syncTimer;

    VTerm *m_vt;
    VTermState *m_state;
    int m_rows;
    int m_cols;
    TermAttributes m_penAttrs;
    bool m_syncOutput;

    QFont m_font;
    QString m_code;
    UpdateFlags m_flags;
    QByteArray m_bufLeft;
    QByteArray m_titleBuf;
    QByteArray m_oscBuf;
    QByteArray m_clipBuf;
    bool m_clipOverflow;
    char m_selBuf[4096];
    QVector<unsigned int> m_kittyStackMain;
    QVector<unsigned int> m_kittyStackApp;
    int m_modifyOtherKeysMain;
    int m_modifyOtherKeysApp;
    QString m_osc99PendingId;
    QString m_osc99PendingTitle;
    QString m_osc99PendingBody;
    qint64 m_osc99PendingStartedMs;
};

#endif // QVTEIMPL_H
