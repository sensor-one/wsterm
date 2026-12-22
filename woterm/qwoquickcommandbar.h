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

#pragma once

#include <QWidget>
#include <QPointer>
#include <QList>
#include <QHash>
#include <QVariantMap>

class QHBoxLayout;
class QComboBox;
class QScrollArea;
class QToolButton;
class QFrame;
class QMenu;
class QWoShowerWidget;
class QWoTermWidget;

struct QuickCommandStep {
    int delayMs;
    QByteArray payload;

    QuickCommandStep(int d = 0, const QByteArray& p = QByteArray())
        : delayMs(d), payload(p) {}
};

struct QuickCommandItem {
    QString id;
    QString label;
    QString command;
    QString group;
    QString color;
    bool appendEnter;
    bool sendToAllPanes;
    bool parseEscapes;
    bool crtEscapes;

    QuickCommandItem()
        : group(QStringLiteral("Default"))
        , appendEnter(true)
        , sendToAllPanes(false)
        , parseEscapes(true)
        , crtEscapes(false)
    {}

    QVariantMap toVariantMap() const;
    static QuickCommandItem fromVariantMap(const QVariantMap& m);
};

class QWoQuickCommandBar : public QWidget
{
    Q_OBJECT
public:
    explicit QWoQuickCommandBar(QWidget *parent = nullptr);
    virtual ~QWoQuickCommandBar();

    QList<QuickCommandItem> items() const;
    void reload();
    void refreshDisplayMetrics();
    void setActiveTerminal(QWoShowerWidget *widget, QWoTermWidget *pane);
    void setActiveSession(const QString &sessionKey, bool persistent = true);
    QString activeSessionKey() const { return m_activeSessionKey; }
    QString currentGroup() const { return m_currentGroup; }
    void migrateSessionGroup(const QString &oldSessionKey, bool oldPersistent,
                             const QString &newSessionKey, bool newPersistent, bool keepTemp = false);

    static QByteArray buildPayload(const QuickCommandItem& item);
    static QList<QuickCommandStep> buildSteps(const QuickCommandItem& item);
    static bool hasDelayedSteps(const QuickCommandItem& item);
    static int resolveButtonWidth(int textWidth, int padWidth, int configuredWidth, bool fixedWidth);
    static bool importFromCrtButtonBar(QWidget *parent);

public slots:
    void openAddDialog();
    void openAddDialogWithPreset(const QString& command, bool appendEnter = true, bool parseEscapes = true);
    void openManageDialog();

signals:
    void sendCommandRequested(const QByteArray& payload, bool sendToAllPanes);
    void sendCommandSequenceRequested(const QString& label, const QList<QuickCommandStep>& steps, bool sendToAllPanes);
    void closeRequested();

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;
    void resizeEvent(QResizeEvent *ev) override;
    void showEvent(QShowEvent *ev) override;

private slots:
    void onGroupChanged(int index);
    void onButtonContextMenu(const QPoint& pos);
    void onOverflowClicked();
    void updateOverflowButton();

private:
    void buildUi();
    void loadFromSettings();
    void saveToSettings();
    void refreshGroups();
    void rebuildButtons();
    void updateButtonMetrics(QToolButton *btn, const QuickCommandItem &it, int maxWidth);
    QToolButton *createCommandButton(const QuickCommandItem &it, QWidget *parent, int maxWidth = 0);
    void executeItemById(const QString &id, bool forceAllPanes = false);
    void showItemContextMenu(const QString &id, const QPoint &globalPos);
    void appendButtonWidthMenu(QMenu *menu);
    QStringList collectHiddenItemIds() const;
    bool showEditDialog(QuickCommandItem *item, bool isNew);
    int findIndexById(const QString& id) const;
    QStringList allGroups() const;
    void refreshActiveGroup();
    void removeSessionGroup(const QString &key, bool persistent);
    QString resolveGroupForActiveSession() const;
    void seedDefaultCommands();

private:
    QList<QuickCommandItem> m_items;
    QString m_defaultGroup;
    QString m_currentGroup;
    QString m_activeSessionKey;
    bool m_activeSessionPersistent;
    QHash<QString, QString> m_tempSessionGroups;
    QList<QPointer<QToolButton>> m_cmdButtons;
    QPointer<QComboBox> m_comboGroup;
    QPointer<QScrollArea> m_scrollArea;
    QPointer<QWidget> m_btnContainer;
    QPointer<QHBoxLayout> m_btnLayout;
    QPointer<QToolButton> m_btnOverflow;
    QPointer<QFrame> m_overflowPopup;
    qint64 m_lastOverflowHideMs;
    QPointer<QToolButton> m_btnAdd;
    QPointer<QToolButton> m_btnManage;
    QPointer<QToolButton> m_btnClose;
};
