/*******************************************************************************************
*
* Open-source WindTerm-style flexible sidebar container for FOSTerm (derived from WoTerm).
* Licensed under the Apache License, Version 2.0.
*
*******************************************************************************************/

#pragma once

#include <QWidget>
#include <QPointer>
#include <QList>
#include <QStringList>
#include <QIcon>

class QStackedWidget;
class QTabWidget;
class QToolButton;
class QPushButton;
class QLabel;
class QMenu;

class QWoSideDockContainer : public QWidget
{
    Q_OBJECT
public:
    struct PanelMeta {
        QString id;
        QString title;
        QString iconPath;
    };

    explicit QWoSideDockContainer(bool isRightSide, QWidget *parent = nullptr);
    ~QWoSideDockContainer() override;

    void setAvailablePanels(const QList<PanelMeta>& panels);
    void setOtherSidePanelIds(const QStringList& ids);
    void addPanel(const QString& id, const QString& title, const QString& iconPath, QWidget *widget);
    QWidget *takePanel(const QString& id, QWidget *newParent);
    void takeAllPanels(QWidget *newParent);
    bool hasPanel(const QString& id) const;
    QStringList panelIds() const;
    QString currentPanelId() const;
    void setCurrentPanel(const QString& id);

signals:
    void panelToggleRequested(const QString& id, bool checked);
    void movePanelToOppositeRequested(const QString& id);
    void swapSidebarsRequested();
    void currentPanelChanged(const QString& id);

private slots:
    void onMenuAboutToShow();
    void onMoveOppositeClicked();
    void onTabCurrentChanged(int idx);

private:
    int indexOfPanel(const QString& id) const;
    void syncViewState();

private:
    bool m_isRightSide;
    QList<PanelMeta> m_availablePanels;
    QStringList m_otherSidePanelIds;

    QPointer<QToolButton> m_btnSelectPanels;
    QPointer<QToolButton> m_btnMoveOpposite;
    QPointer<QMenu> m_panelMenu;
    QPointer<QStackedWidget> m_bodyStack;
    QPointer<QWidget> m_emptyPage;
    QPointer<QPushButton> m_btnEmptyChoose;
    QPointer<QTabWidget> m_tabs;
};
