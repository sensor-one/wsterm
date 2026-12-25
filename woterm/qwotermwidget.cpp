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

#include "qwotermwidget.h"
#include "qwosetting.h"
#include "qwosshconf.h"
#include "qwosessionttyproperty.h"
#include "qwoutils.h"
#include "qwoglobal.h"
#include "qwotermmask.h"
#include "qwotermwidgetimpl.h"
#include "qwopasswordinput.h"
#include "qwoevent.h"
#include "qwoloadingwidget.h"
#include "qwofloatwindow.h"
#include "qwomainwindow.h"
#include "qwocommanddispatch.h"
#include "qwocommandhistory.h"
#include "qwotermautocompletepopup.h"
#include "qwoshowerwidget.h"
#include "qwoshower.h"
#include "qkxmessagebox.h"
#include "qwoptytermwidget.h"
#include "qkxbackgroundimagerender.h"
#include "qkxutils.h"
#include "qwoshowerwidget.h"
#include "qkxtermitem.h"

#include <QApplication>
#include <QDebug>
#include <QMenu>
#include <QClipboard>
#include <QSplitter>
#include <QLabel>
#include <QTimer>
#include <QTime>
#include <QShortcut>
#include <QFileDialog>
#include <QFileInfo>
#include <QDateTime>
#include <QKeyEvent>
#include <QDir>
#include <QDialog>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QCheckBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFontDatabase>
#include <QFile>
#include <QFontDatabase>


QList<QPointer<QWoTermWidget>> QWoTermWidget::m_gsTermsAll;
QPointer<QWoTermWidget> QWoTermWidget::m_gsTermWidget;
QPointer<QKxBackgroundImageRender> QWoTermWidget::m_bkImageRender;

QWoTermWidget::QWoTermWidget(const QString& target, int gid, ETermType ttype, QWidget *parent)
    : QKxTermWidget(parent)
    , m_target(target)
    , m_gid(gid)
    , m_bexit(false)
    , m_rkeyMode(ERKM_NotDefined)
    , m_selectCopy(true)
    , m_acEnabled(QWoSetting::termAutoCompleteEnabled())
    , m_acPendingProbe(false)
    , m_connectionGeneration(1)
    , m_lastNotifiedConnState(ECS_None)
    , m_ttype(ttype)
{
    static int idx = 0;
    addToTermImpl();
    setObjectName(QString("QWoTermWidget:%1").arg(idx++));    
    setAttribute(Qt::WA_StyledBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    initDefault();
    initCustom();

    setFocusPolicy(Qt::StrongFocus);
    setFocus();

    m_loading = new QWoLoadingWidget(QColor("#1296DB"), this);

    m_term->installEventFilter(this);
    m_gsTermsAll.append(this);

    QTimer *timer = new QTimer(this);
    QObject::connect(timer, SIGNAL(timeout()), this, SLOT(onTimeoutToSelectCopy()));
    QObject::connect((QKxTermItem*)m_term, &QKxTermItem::selectChanged, this, [=]{
        if(!m_selectCopy || !m_term->hasFocus()) {
            return;
        }
        timer->start(150);
    });
    QObject::connect((QKxTermItem*)m_term, &QKxTermItem::zoomChanged, this, [=](int percent) {
        if(QWoMainWindow *mw = QWoMainWindow::instance()) {
            mw->refreshLoggingStatus();
            mw->showTemporaryStatus(tr("Zoom: %1%").arg(percent), 1500);
        }
    });
    QObject::connect((QKxTermItem*)m_term, &QKxTermItem::desktopNotification, this, [=](const QString &title, const QString &body) {
        if(QWoMainWindow *mw = QWoMainWindow::instance()) {
            mw->handleTerminalNotification(findTermImpl(), title, body);
        }
    });
    m_acTimer = new QTimer(this);
    m_acTimer->setSingleShot(true);
    QObject::connect(m_acTimer, SIGNAL(timeout()), this, SLOT(onAutoCompleteTimeout()));

    m_term->setMultiLinePasteHandler([this](const QString &rawText, QString &outText, int &outLineDelayMs) -> bool {
        const auto generation = m_connectionGeneration;
        if(!QWoSetting::confirmMultiLinePaste()) {
            outText = rawText;
            outLineDelayMs = QWoSetting::multiLinePasteLineDelayMs();
            return true;
        }
        hideAutoCompletePopup();
        QPointer<QWoTermWidget> self(this);
        QWidget *dialogParent = (window() != this) ? window() : nullptr;
        QPointer<QDialog> dlg(new QDialog(dialogParent));
        dlg->setWindowTitle(tr("Multi-line Paste"));
        dlg->setMinimumSize(520, 340);
        dlg->resize(580, 380);
        QObject::connect(this, &QObject::destroyed, dlg.data(), &QDialog::reject);

        QVBoxLayout *root = new QVBoxLayout(dlg);
        root->setContentsMargins(12, 12, 12, 12);
        root->setSpacing(8);

        QLabel *lblInfo = new QLabel(dlg);
        root->addWidget(lblInfo);

        QPlainTextEdit *editor = new QPlainTextEdit(dlg);
        editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        editor->setLineWrapMode(QPlainTextEdit::NoWrap);
        editor->setPlainText(rawText);
        root->addWidget(editor, 1);

        auto refreshCounts = [lblInfo, editor]() {
            const QString txt = editor->toPlainText();
            const int lines = txt.isEmpty() ? 0 : (txt.count(QLatin1Char('\n')) + 1);
            lblInfo->setText(tr("Review or edit before pasting (%1 lines, %2 chars):").arg(lines).arg(txt.size()));
        };
        refreshCounts();
        QObject::connect(editor, &QPlainTextEdit::textChanged, dlg.data(), refreshCounts);

        QHBoxLayout *delayRow = new QHBoxLayout();
        delayRow->setSpacing(8);
        QLabel *lblDelay = new QLabel(tr("Line delay:"), dlg);
        QSpinBox *spinDelay = new QSpinBox(dlg);
        spinDelay->setRange(0, 2000);
        spinDelay->setSingleStep(10);
        spinDelay->setSuffix(tr(" ms"));
        spinDelay->setSpecialValueText(tr("0 ms (Immediate)"));
        spinDelay->setMinimumWidth(140);
        spinDelay->setValue(QWoSetting::multiLinePasteLineDelayMs());
        QLabel *lblDelayHint = new QLabel(
            tr("A delay sends lines individually. Press Esc to stop. Bracketed paste always sends the text together."), dlg);
        lblDelayHint->setWordWrap(true);
        delayRow->addWidget(lblDelay);
        delayRow->addWidget(spinDelay);
        delayRow->addWidget(lblDelayHint, 1);
        root->addLayout(delayRow);

        QHBoxLayout *footRow = new QHBoxLayout();
        footRow->setSpacing(8);
        QCheckBox *chkDontAsk = new QCheckBox(tr("Do not ask again (can re-enable in System Options)"), dlg);
        QPushButton *btnCancel = new QPushButton(tr("Cancel"), dlg);
        QPushButton *btnPaste = new QPushButton(tr("Paste"), dlg);
        btnCancel->setAutoDefault(false);
        btnCancel->setDefault(false);
        btnPaste->setAutoDefault(true);
        btnPaste->setDefault(true);
        footRow->addWidget(chkDontAsk);
        footRow->addStretch(1);
        footRow->addWidget(btnCancel);
        footRow->addWidget(btnPaste);
        root->addLayout(footRow);

        QObject::connect(btnCancel, SIGNAL(clicked()), dlg.data(), SLOT(reject()));
        QObject::connect(btnPaste, SIGNAL(clicked()), dlg.data(), SLOT(accept()));
        QShortcut *scCtrlEnter = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), dlg);
        QObject::connect(scCtrlEnter, SIGNAL(activated()), dlg.data(), SLOT(accept()));
        QShortcut *scCtrlKpEnter = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Enter), dlg);
        QObject::connect(scCtrlKpEnter, SIGNAL(activated()), dlg.data(), SLOT(accept()));

        btnPaste->setFocus();
        const int ret = dlg->exec();
        if(!dlg || !self || ret != QDialog::Accepted || generation != self->m_connectionGeneration) {
            delete dlg.data();
            return false;
        }
        const int delayVal = spinDelay->value();
        const bool dontAsk = chkDontAsk->isChecked();
        const QString editedText = editor->toPlainText();
        delete dlg.data();
        QWoSetting::setMultiLinePasteLineDelayMs(delayVal);
        if(dontAsk) {
            QWoSetting::setConfirmMultiLinePaste(false);
        }
        outText = editedText;
        outLineDelayMs = delayVal;
        return !outText.isEmpty();
    });

    QObject::connect((QKxTermItem*)m_term, &QKxTermItem::outputArrived, this, [=]() {
        notifyOutputActivity();
    });
    QObject::connect((QKxTermItem*)m_term, &QKxTermItem::contentUpdated, this, [=]() {
        if(!m_acEnabled || m_term == nullptr) {
            return;
        }
        if(m_acEchoTracker.awaitingEcho) {
            QString beforeCursor;
            QString afterCursor;
            const bool gotLine = m_term->currentCursorLineParts(&beforeCursor, &afterCursor);
            if(!m_acEchoTracker.onTerminalContentUpdated(beforeCursor, afterCursor, gotLine)) {
                // Still waiting for remaining chunked echo(es) or backspace echo to match local input
                if(m_acPopup && m_acPopup->isVisible()) {
                    m_acPopup->clearExplicitSelection();
                    m_acPopup->hide();
                }
                return;
            }
        }
        if(m_acPendingProbe && m_acTimer) {
            m_acTimer->start(25);
        }else if(m_acPopup && m_acPopup->isVisible() && m_acTimer) {
            // Re-validate visible popup whenever unsolicited terminal output changes the screen
            m_acPendingProbe = true;
            m_acTimer->start(25);
        }
    });
}

QWoTermWidget::~QWoTermWidget()
{
    m_gsTermsAll.removeAll(this);
    removeFromTermImpl();
}


QWoTermWidget *QWoTermWidget::lastFocusTermWidget()
{
    return m_gsTermWidget;
}

QList<QPointer<QWoTermWidget> > QWoTermWidget::termsAll()
{
    return m_gsTermsAll;;
}

void QWoTermWidget::setImplementWidget(QWoShowerWidget *impl)
{
    m_implementWidget = impl;
}

QWoShowerWidget *QWoTermWidget::implementWidget()
{
    return m_implementWidget;
}

void QWoTermWidget::bumpConnectionGeneration()
{
    m_term->cancelPacedPaste();
    ++m_connectionGeneration;
}

void QWoTermWidget::notifyConnectionStateChanged()
{
    const EConnectionState cur = connectionState();
    if(cur != m_lastNotifiedConnState) {
        if(m_lastNotifiedConnState != ECS_None || cur == ECS_Disconnected) {
            bumpConnectionGeneration();
        }
        m_lastNotifiedConnState = cur;
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        QWoShowerWidget *owner = findTermImpl();
        if(owner == nullptr) {
            owner = m_implementWidget;
        }
        if(owner != nullptr) {
            mw->refreshTabVisualState(owner);
        }
    }
}

void QWoTermWidget::notifyOutputActivity()
{
    if(isVisible()) {
        return;
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        QWoShowerWidget *owner = findTermImpl();
        if(owner == nullptr) {
            owner = m_implementWidget;
        }
        if(owner != nullptr) {
            mw->markTabOutputActivity(owner);
        }
    }
}

void QWoTermWidget::closeAndDelete()
{
    if(m_bexit) {
        return;
    }
    m_bexit = true;
    m_term->cancelPacedPaste();
    QWoTermWidgetImpl *impl = findTermImpl();
    const bool primary = impl && impl->termAll().value(0) == this;
    detachWidget();
    deleteLater();
    if(!impl) {
        return;
    }
    if(!primary && termType() == ETTRemoteTarget) {
        emit impl->remotePaneClosed(target());
    }
    if(impl->termCount() == 0) {
        if(impl->m_termRoot) {
            impl->m_termRoot->deleteLater();
        }
    }else if(primary) {
        if(auto *shower = qobject_cast<QWoShower*>(impl->parentWidget())) {
            shower->promoteFirstPane(impl);
        }else{
            impl->setProperty("needsPrimaryPanePromotion", true);
        }
    }
}

void QWoTermWidget::triggerPropertyCheck()
{
    initDefault();
    initCustom();
}

QString QWoTermWidget::target() const
{
    return m_target;
}

int QWoTermWidget::gid() const
{
    return m_gid;
}

bool QWoTermWidget::isLocalShell()
{
    return m_ttype == ETTLocalShell;
}

void QWoTermWidget::showLoading(bool on)
{
    if(m_loading) {
        m_loading->setVisible(on);
    }
}

void QWoTermWidget::reloadProperty()
{
    initCustom();
}

static QKxTermItem::TuiMouseRightClickMode parseTuiRightClickMode(const QString &mode)
{
    if(mode == QLatin1String("app_passthrough")) {
        return QKxTermItem::ETM_AppPassthrough;
    }
    if(mode == QLatin1String("single_paste_double_app")) {
        return QKxTermItem::ETM_RightSinglePasteDoubleApp;
    }
    return QKxTermItem::ETM_RightPasteMiddleMenu;
}

void QWoTermWidget::applyGlobalInputPreferences()
{
    m_rkeyMode = QWoSetting::rightClickDirectPaste() ? ERKM_DirectPaste : ERKM_NotDefined;
    m_selectCopy = QWoSetting::autoCopyOnSelect();
    m_acEnabled = QWoSetting::termAutoCompleteEnabled();
    if(!m_acEnabled) {
        hideAutoCompletePopup();
    }
    if(m_term) {
        m_term->setPasteShortcut(QWoSetting::customShortcut("termPaste"));
        m_term->setCopyShortcut(QWoSetting::customShortcut("termCopy"));
        m_term->setTuiMouseRightClickMode(parseTuiRightClickMode(QWoSetting::tuiMouseRightClickMode()));
        m_term->setOutputHighlightEnabled(QWoSetting::outputHighlightEnabled());
    }
}

void QWoTermWidget::zoomIn()
{
    if(m_term) {
        m_term->zoomIn(1);
    }
}

void QWoTermWidget::zoomOut()
{
    if(m_term) {
        m_term->zoomOut(1);
    }
}

void QWoTermWidget::resetZoom()
{
    if(m_term) {
        m_term->resetZoom();
    }
}

int QWoTermWidget::zoomPercent() const
{
    return m_term ? m_term->zoomPercent() : 100;
}

QString QWoTermWidget::currentTextCodec() const
{
    return m_term ? m_term->textCodec() : QString::fromLatin1(DEFAULT_TEXT_CODEC);
}

QFont QWoTermWidget::currentTerminalFont() const
{
    return m_term ? m_term->terminalFont() : QFontDatabase::systemFont(QFontDatabase::FixedFont);
}

void QWoTermWidget::applySessionCodec(const QString &codec, bool persist)
{
    QString clean = codec.trimmed().isEmpty() ? QString::fromLatin1(DEFAULT_TEXT_CODEC) : codec.trimmed();
    if(m_term) {
        m_term->setTextCodec(clean);
    }
    if(persist) {
        if(m_ttype == ETTLocalShell) {
            QVariantMap prop = QWoSetting::localShell();
            prop.insert("textCodec", clean);
            prop.insert("textcodec", clean);
            QWoSetting::setLocalShell(prop);
        }else if(m_ttype == ETTSerialPort) {
            QVariantMap prop = QWoSetting::serialPort();
            prop.insert("textCodec", clean);
            prop.insert("textcodec", clean);
            QWoSetting::setSerialPort(prop);
        }else{
            HostInfo hi = QWoSshConf::instance()->find(m_target);
            if(hi.isValid()) {
                QVariantMap prop = HostInfo::configure(hi.props, hi.type);
                prop.insert("textCodec", clean);
                prop.insert("textcodec", clean);
                HostInfo::updateConfigure(hi.props, hi.type, prop);
                if(QWoSshConf::instance()->exists(hi.name)) {
                    QWoSshConf::instance()->modify(hi);
                }else if(QWoSshConf::instance()->isTempHost(hi.name)) {
                    QWoSshConf::instance()->updateTempHost(hi);
                }
            }
        }
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshLoggingStatus();
        mw->showTemporaryStatus(tr("Character encoding: %1").arg(clean), 1800);
    }
}

void QWoTermWidget::applySessionFont(const QString &family, int pointSize, bool persist)
{
    if(family.trimmed().isEmpty()) {
        return;
    }
    int clampedSize = qBound(6, pointSize, 48);
    if(m_term) {
        m_term->setTerminalFont(family, clampedSize);
    }
    if(persist) {
        if(m_ttype == ETTLocalShell) {
            QVariantMap prop = QWoSetting::localShell();
            prop.insert("fontName", family);
            prop.insert("fontSize", clampedSize);
            QWoSetting::setLocalShell(prop);
        }else if(m_ttype == ETTSerialPort) {
            QVariantMap prop = QWoSetting::serialPort();
            prop.insert("fontName", family);
            prop.insert("fontSize", clampedSize);
            QWoSetting::setSerialPort(prop);
        }else{
            HostInfo hi = QWoSshConf::instance()->find(m_target);
            if(hi.isValid()) {
                QVariantMap prop = HostInfo::configure(hi.props, hi.type);
                prop.insert("fontName", family);
                prop.insert("fontSize", clampedSize);
                HostInfo::updateConfigure(hi.props, hi.type, prop);
                if(QWoSshConf::instance()->exists(hi.name)) {
                    QWoSshConf::instance()->modify(hi);
                }else if(QWoSshConf::instance()->isTempHost(hi.name)) {
                    QWoSshConf::instance()->updateTempHost(hi);
                }
            }
        }
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshLoggingStatus();
        mw->showTemporaryStatus(tr("Font: %1, %2pt").arg(family).arg(clampedSize), 1800);
    }
}

bool QWoTermWidget::hasHistoryFile() const
{
    return m_term->hasHistoryFile();
}

QString QWoTermWidget::historyFilePath() const
{
    return m_term->historyFilePath();
}

void QWoTermWidget::outputHistoryToFile()
{
    onOutputHistoryToFile();
}

void QWoTermWidget::stopOutputHistoryFile()
{
    onStopOutputHistoryFile();
}

void QWoTermWidget::openSessionOptions(int initialCategory)
{
    if(m_ttype == ETTLocalShell) {
        QVariantMap prop = QWoSetting::localShell();
        QWoSessionTTYProperty dlg(QWoSessionTTYProperty::ETTY_LocalShell, this);
        dlg.setSessionTitle(tr("Local Shell"));
        dlg.setCustom(prop);
        if(initialCategory >= 0) {
            dlg.selectCategory(initialCategory);
        }
        int code = dlg.exec();
        if(code == QDialog::Accepted) {
            QVariantMap res = dlg.result();
            if(!res.isEmpty()) {
                QWoSetting::setLocalShell(res);
                for(int i = 0; i < m_gsTermsAll.size(); ++i) {
                    QWoTermWidget *tw = m_gsTermsAll.at(i);
                    if(tw && tw->termType() == ETTLocalShell) {
                        tw->reloadProperty();
                    }
                }
            }
        }else if(code == QDialog::Accepted + 1) {
            for(int i = 0; i < m_gsTermsAll.size(); ++i) {
                QWoTermWidget *tw = m_gsTermsAll.at(i);
                if(tw) {
                    tw->reloadProperty();
                }
            }
        }
        if(QWoMainWindow *mw = QWoMainWindow::instance()) {
            mw->refreshLoggingStatus();
        }
        return;
    }

    if(m_ttype == ETTSerialPort) {
        QVariantMap prop = QWoSetting::serialPort();
        QWoSessionTTYProperty dlg(QWoSessionTTYProperty::ETTY_SerialPort, this);
        dlg.setSessionTitle(tr("Serial Port"));
        dlg.setCustom(prop);
        if(initialCategory >= 0) {
            dlg.selectCategory(initialCategory);
        }
        int code = dlg.exec();
        if(code == QDialog::Accepted) {
            QVariantMap res = dlg.result();
            if(!res.isEmpty()) {
                QWoSetting::setSerialPort(res);
                for(int i = 0; i < m_gsTermsAll.size(); ++i) {
                    QWoTermWidget *tw = m_gsTermsAll.at(i);
                    if(tw && tw->termType() == ETTSerialPort) {
                        tw->reloadProperty();
                    }
                }
            }
        }else if(code == QDialog::Accepted + 1) {
            for(int i = 0; i < m_gsTermsAll.size(); ++i) {
                QWoTermWidget *tw = m_gsTermsAll.at(i);
                if(tw) {
                    tw->reloadProperty();
                }
            }
        }
        if(QWoMainWindow *mw = QWoMainWindow::instance()) {
            mw->refreshLoggingStatus();
        }
        return;
    }

    HostInfo hi = QWoSshConf::instance()->find(m_target);
    QWoSessionTTYProperty dlg(QWoSessionTTYProperty::ETTY_RemoteTarget, this);
    dlg.setSessionTitle(hi.isValid() ? hi.name : m_target);
    if(hi.isValid()) {
        dlg.setCustom(HostInfo::configure(hi.props, hi.type));
    }else{
        dlg.setCustom(QVariantMap());
    }
    if(initialCategory >= 0) {
        dlg.selectCategory(initialCategory);
    }
    int code = dlg.exec();
    if(code == QDialog::Accepted) {
        QVariantMap res = dlg.result();
        if(!res.isEmpty() && hi.isValid()) {
            HostInfo::updateConfigure(hi.props, hi.type, res);
            if(QWoSshConf::instance()->exists(hi.name)) {
                QWoSshConf::instance()->modify(hi);
            }else if(QWoSshConf::instance()->isTempHost(hi.name)) {
                QWoSshConf::instance()->updateTempHost(hi);
            }
            for(int i = 0; i < m_gsTermsAll.size(); ++i) {
                QWoTermWidget *tw = m_gsTermsAll.at(i);
                if(tw && tw->target() == m_target) {
                    tw->reloadProperty();
                }
            }
        }
    }else if(code == QDialog::Accepted + 1) {
        for(int i = 0; i < m_gsTermsAll.size(); ++i) {
            QWoTermWidget *tw = m_gsTermsAll.at(i);
            if(tw) {
                tw->reloadProperty();
            }
        }
    }
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshLoggingStatus();
    }
}

void QWoTermWidget::closeEvent(QCloseEvent *event)
{
    emit aboutToClose(event);
    QKxTermWidget::closeEvent(event);
}

void QWoTermWidget::resizeEvent(QResizeEvent *event)
{
    QKxTermWidget::resizeEvent(event);
    m_loading->setGeometry(0, 0, width(), height());
    hideAutoCompletePopup();
}

bool QWoTermWidget::event(QEvent *ev)
{
    if(ev->type() == QWoEvent::EventType) {
        return handleWoEvent(ev);
    }
    return QKxTermWidget::event(ev);
}

void QWoTermWidget::initDefault()
{
    QVariantMap mdata = QWoSetting::ttyDefault();
    resetProperty(mdata, true);
}

void QWoTermWidget::initCustom()
{
    if(m_ttype == ETTLocalShell) {
        QVariantMap mdata = QWoSetting::localShell();
        resetProperty(mdata);
    }else if(m_ttype == ETTSerialPort) {
        QVariantMap mdata = QWoSetting::serialPort();
        resetProperty(mdata);
    }else{
        HostInfo hi = QWoSshConf::instance()->find(m_target);
        QVariantMap mdata = hi.merge(hi.type, QWoSetting::ttyDefault());
        resetProperty(mdata);
    }
}

void QWoTermWidget::onResetTermSize()
{
    m_term->updateTermSize();
}

void QWoTermWidget::onCleanHistory()
{
    m_term->cleanHistory();
}

void QWoTermWidget::copyAllToClipboard()
{
    QString txt = m_term->copyAllText();
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        int lines = txt.isEmpty() ? 0 : (txt.count('\n') + 1);
        mw->showTemporaryStatus(tr("Copied entire session (%1 lines, %2 chars)").arg(lines).arg(txt.length()));
    }
}

void QWoTermWidget::onOutputHistoryToFile()
{
    QString pathLast = QWoSetting::value("histroy/lastSavePath").toString();
    QString dirPath;
    if(!pathLast.isEmpty()) {
        QFileInfo fi(pathLast);
        if(fi.isDir()) {
            dirPath = fi.absoluteFilePath();
        }else if(fi.dir().exists()) {
            dirPath = fi.absolutePath();
        }
    }
    if(dirPath.isEmpty()) {
        dirPath = QWoSetting::historyFilePath();
    }
    QString baseName = m_target.isEmpty() ? (m_ttype == ETTLocalShell ? QStringLiteral("LocalShell") : QStringLiteral("Session")) : m_target;
    baseName.replace(QRegExp(QStringLiteral("[\\\\/:*?\"<>|\\s]+")), QStringLiteral("_"));
    QString defaultFile = QDir(dirPath).filePath(
        QStringLiteral("%1_%2.log").arg(baseName, QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")));

    QString file = QFileDialog::getSaveFileName(this, tr("Log Session From Now"), defaultFile, tr("Log Files (*.log);;Text Files (*.txt);;All Files (*.*)"));
    if(file.isEmpty()) {
        return;
    }
    QFile hit(file);
    if(!hit.open(QIODevice::WriteOnly | QIODevice::Append)) {
        QKxMessageBox::warning(this, tr("Warning"), tr("Failed to create or open log file."));
        return;
    }
    hit.close();
    m_term->setHistoryFile(file);
    QWoSetting::setValue("histroy/lastSavePath", file);
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshLoggingStatus();
    }
}

void QWoTermWidget::onStopOutputHistoryFile()
{
    m_term->stopHistoryFile();
    if(QWoMainWindow *mw = QWoMainWindow::instance()) {
        mw->refreshLoggingStatus();
    }
}

void QWoTermWidget::onFloatThisTab()
{
    QWoFloatWindow *wfloat = qobject_cast<QWoFloatWindow*>(topLevelWidget());
    if(wfloat != nullptr) {
        return;
    }
    QWidget *parent = parentWidget();
    QWoShowerWidget *shower = qobject_cast<QWoShowerWidget*>(parent);
    while(parent != nullptr && shower == nullptr){
        parent = parent->parentWidget();
        shower = qobject_cast<QWoShowerWidget*>(parent);
    }
    if(shower != nullptr) {
        QMetaObject::invokeMethod(QWoMainWindow::shower(), "floatSession", Q_ARG(QWoShowerWidget*, shower), Q_ARG(bool, false));
    }
}

void QWoTermWidget::onTimeoutToSelectCopy()
{
    QTimer *timer = qobject_cast<QTimer*>(sender());
    if(timer) {
        timer->stop();
    }
    if(!m_selectCopy) {
        return;
    }
    QString txt = m_term->selectedText();
    if(txt.isEmpty()) {
        return;
    }
    QClipboard *clip = QGuiApplication::clipboard();
    clip->setText(txt);
}

void QWoTermWidget::resetProperty(QVariantMap mdata, bool force)
{
    if(mdata.isEmpty() && !force) {
        return;
    }
    QString schema = mdata.value("colorSchema", DEFAULT_COLOR_SCHEMA).toString();
    m_term->setColorSchema(schema);

    QString keyboard = mdata.value("keyTranslator", DEFAULT_KEY_TRANSLATOR).toString();
    m_term->setKeyTranslatorByName(keyboard);

    const QString defaultBsMode = (m_ttype == ETTLocalShell) ? QStringLiteral("del") : QStringLiteral("bs");
    const QString defaultDelMode = (m_ttype == ETTLocalShell) ? QStringLiteral("vt220") : QStringLiteral("del");

    QString bsMode = mdata.value("backspaceMode", defaultBsMode).toString();
    if(bsMode == "del") {
        m_term->setBackspaceMode(QKxTermItem::EBM_AsciiDel);
    }else if(bsMode == "bs") {
        m_term->setBackspaceMode(QKxTermItem::EBM_AsciiBs);
    }else if(bsMode == "vt220") {
        m_term->setBackspaceMode(QKxTermItem::EBM_Vt220Delete);
    }else{
        m_term->setBackspaceMode(QKxTermItem::EBM_Keytab);
    }

    QString delMode = mdata.value("deleteMode", defaultDelMode).toString();
    if(delMode == "vt220") {
        m_term->setDeleteMode(QKxTermItem::EDM_Vt220);
    }else if(delMode == "del") {
        m_term->setDeleteMode(QKxTermItem::EDM_AsciiDel);
    }else if(delMode == "bs") {
        m_term->setDeleteMode(QKxTermItem::EDM_AsciiBs);
    }else{
        m_term->setDeleteMode(QKxTermItem::EDM_Keytab);
    }

    QString codec = mdata.value("textCodec", mdata.value("textcodec", DEFAULT_TEXT_CODEC)).toString();
    m_term->setTextCodec(codec);

    QFont ft = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    QString fontName = mdata.value("fontName", ft.family()).toString();
    int fontSize = qBound(6, mdata.value("fontSize", ft.pointSize()).toInt(), 48);
    if(!fontName.isEmpty()) {
        m_term->setTerminalFont(fontName, fontSize);
    }
    QString cursorType = mdata.value("cursorType", "block").toString();
    if(cursorType.isEmpty() || cursorType == "block") {
        m_term->setCursorType(QKxTermItem::CT_Block);
    }else if(cursorType == "underline") {
        m_term->setCursorType(QKxTermItem::CT_Underline);
    }else {
        m_term->setCursorType(QKxTermItem::CT_IBeam);
    }
    int lines = mdata.value("historyLength", DEFAULT_HISTORY_LINE_LENGTH).toInt();
    m_term->setHistorySize(lines);
    bool dragPaste = mdata.value("dragPaste", false).toBool();
    bool dragInput = mdata.value("dragInput", false).toBool();
    if(dragPaste) {
        m_term->setDragTextMode(QKxTermItem::DTM_DragCopyAndPaste);
    }else if(dragInput) {
        m_term->setDragTextMode(QKxTermItem::DTM_DragToInput);
    }else{
        m_term->setDragTextMode(QKxTermItem::DTM_NotDefined);
    }
    bool hasSessionOverride = mdata.value("sessionMouseOverride", false).toBool();
    bool rkeyCopy = hasSessionOverride ? mdata.value("rkeyCopy", false).toBool() : false;
    bool rkeyPaste = hasSessionOverride ? mdata.value("rkeyPaste", false).toBool() : false;
    bool rkeyDirectPaste = hasSessionOverride
            ? mdata.value("rkeyDirectPaste", false).toBool()
            : QWoSetting::rightClickDirectPaste();
    if(rkeyDirectPaste) {
        m_rkeyMode = ERKM_DirectPaste;
    }else if(rkeyCopy) {
        m_rkeyMode = ERKM_Copy;
    }else if(rkeyPaste) {
        m_rkeyMode = ERKM_CopyPaste;
    }else{
        m_rkeyMode = ERKM_NotDefined;
    }
    m_selectCopy = hasSessionOverride
            ? mdata.value("selectCopy", QWoSetting::autoCopyOnSelect()).toBool()
            : QWoSetting::autoCopyOnSelect();
    m_term->setPasteShortcut(QWoSetting::customShortcut("termPaste"));
    m_term->setCopyShortcut(QWoSetting::customShortcut("termCopy"));
    m_term->setTuiMouseRightClickMode(parseTuiRightClickMode(QWoSetting::tuiMouseRightClickMode()));
    m_term->setOutputHighlightEnabled(QWoSetting::outputHighlightEnabled());


    QString path = QWoSetting::terminalBackgroundImage();
    int alpha = QWoSetting::terminalBackgroundImageAlpha();
    bool smooth = QWoSetting::terminalBackgroundImageEdgeSmooth();
    QString position = QWoSetting::terminalBackgroundImagePosition();
    if(path.isEmpty()) {
        if(m_bkImageRender) {
            m_bkImageRender->deleteLater();
        }
        return;
    }
    if(m_bkImageRender == nullptr) {
        m_bkImageRender = new QKxBackgroundImageRender(QCoreApplication::instance());
    }
    m_bkImageRender->setImagePath(path, position, smooth, alpha);
    m_term->setBackgroundImageRender(m_bkImageRender);
}

void QWoTermWidget::splitWidget(const QString& target, int gid, bool vertical)
{
    QSplitter *splitParent = qobject_cast<QSplitter*>(parent());
    if(splitParent == nullptr) {
        return;
    }

    QWoTermWidgetImpl *impl = findTermImpl();
    impl->updateEnable(false);
    int cnt = splitParent->count();
    QSplitter *splitter = splitParent;
    if(cnt > 1) {
        QList<int> ls = splitParent->sizes();
        int idx = splitParent->indexOf(this);
        QSplitter *splitNew = new QSplitter(splitParent);
        splitParent->insertWidget(idx, splitNew);
        splitNew->setChildrenCollapsible(false);
        splitNew->addWidget(this);
        splitParent->setSizes(ls);
        splitter = splitNew;
        splitter->setHandleWidth(1);
        splitter->setOpaqueResize(false);
    }
    splitter->setOrientation(vertical ? Qt::Vertical : Qt::Horizontal);
    QWoTermWidget *term = impl->createTermWidget(target, gid, splitter);
    splitter->addWidget(term);
    term->show();
    int width = splitter->width();
    QList<int> ls;
    ls << width / 2 << width / 2;
    splitter->setSizes(ls);
    impl->updateEnable(true);
    impl->addToList(term);
}

bool QWoTermWidget::attachWidget(QWoTermWidget *term, bool vertical)
{
    if(term == nullptr) {
        return false;
    }
    QSplitter *splitParent = qobject_cast<QSplitter*>(parent());
    if(splitParent == nullptr) {
        return false;
    }

    QWoTermWidgetImpl *impl = findTermImpl();
    if(impl == nullptr) {
        return false;
    }
    impl->updateEnable(false);
    int cnt = splitParent->count();
    QSplitter *splitter = splitParent;
    if(cnt > 1) {
        QList<int> ls = splitParent->sizes();
        int idx = splitParent->indexOf(this);
        QSplitter *splitNew = new QSplitter(splitParent);
        splitParent->insertWidget(idx, splitNew);
        splitNew->setChildrenCollapsible(false);
        splitNew->addWidget(this);
        splitParent->setSizes(ls);
        splitter = splitNew;
        splitter->setHandleWidth(1);
        splitter->setOpaqueResize(false);
    }
    splitter->setOrientation(vertical ? Qt::Vertical : Qt::Horizontal);
    term->setParent(splitter);
    term->setImplementWidget(impl);
    splitter->addWidget(term);
    term->show();
    int span = qMax(200, vertical ? splitter->height() : splitter->width());
    QList<int> ls;
    ls << span / 2 << span / 2;
    splitter->setSizes(ls);
    impl->updateEnable(true);
    impl->addToList(term);
    return true;
}

void QWoTermWidget::detachWidget()
{
    QWoTermWidgetImpl *oldImpl = findTermImpl();
    QSplitter *termRoot = oldImpl ? oldImpl->m_termRoot.data() : nullptr;
    if(oldImpl != nullptr) {
        QObject::disconnect(this, nullptr, oldImpl, nullptr);
    }
    removeFromTermImpl();
    m_implementWidget = nullptr;
    if(oldImpl != nullptr && oldImpl->lastFocusWidget() == this) {
        const QList<QPointer<QWoTermWidget>> rem = oldImpl->termAll();
        oldImpl->setLastFocusWidget(rem.isEmpty() ? nullptr : rem.first().data());
    }
    QSplitter *splitParent = qobject_cast<QSplitter*>(parent());
    setParent(nullptr);
    if(splitParent == nullptr) {
        return;
    }
    // Collapse/unwrap only intermediate sub-splitters strictly below m_termRoot.
    // Never delete m_termRoot or m_root here: doing so fires onRootSplitterDestroy()
    // and kills the remaining tab while separating merged panes.
    while(splitParent != nullptr && splitParent != termRoot) {
        QSplitter *grandParent = qobject_cast<QSplitter*>(splitParent->parent());
        if(splitParent->count() == 0) {
            splitParent->hide();
            splitParent->setParent(nullptr);
            splitParent->deleteLater();
            splitParent = grandParent;
        }else if(splitParent->count() == 1 && grandParent != nullptr) {
            int idx = grandParent->indexOf(splitParent);
            QWidget *onlyChild = splitParent->widget(0);
            if(onlyChild != nullptr) {
                onlyChild->setParent(grandParent);
                grandParent->insertWidget(idx, onlyChild);
                onlyChild->show();
            }
            splitParent->hide();
            splitParent->setParent(nullptr);
            splitParent->deleteLater();
            break;
        }else{
            break;
        }
    }
}

void QWoTermWidget::onMovePaneToSeparateTab()
{
    QWoTermWidgetImpl *impl = findTermImpl();
    auto *shower = impl ? qobject_cast<QWoShower*>(impl->parentWidget()) : nullptr;
    if(shower) {
        QPointer<QWoTermWidget> pane(this);
        QPointer<QWoTermWidgetImpl> owner(impl);
        QTimer::singleShot(0, shower, [shower, pane, owner]() {
            if(pane && owner && owner->termCount() > 1 && pane->implementWidget() == owner.data()) {
                shower->seperateSingleTermToTab(pane);
            }
        });
    }
}

void QWoTermWidget::onSeparateAllPanesToTabs()
{
    QPointer<QWoTermWidgetImpl> impl = findTermImpl();
    auto *shower = impl ? qobject_cast<QWoShower*>(impl->parentWidget()) : nullptr;
    if(shower) {
        QTimer::singleShot(0, shower, [shower, impl]() {
            if(impl && impl->termCount() > 1) {
                shower->seperateToRightTabFor(impl);
            }
        });
    }
}

void QWoTermWidget::appendSeparatePaneActions(QMenu *menu, bool persistentMenu)
{
    if(menu == nullptr) {
        return;
    }
    if(persistentMenu) {
        m_actSeparatePane = menu->addAction(
            QIcon("../private/skins/black/seperate.png"),
            tr("Move pane to separate tab"),
            this,
            SLOT(onMovePaneToSeparateTab()));
        m_actSeparateAllPanes = menu->addAction(
            QIcon("../private/skins/black/seperate.png"),
            tr("Restore all panes to separate tabs"),
            this,
            SLOT(onSeparateAllPanesToTabs()));
        syncSeparatePaneActions();
    }else{
        QWoTermWidgetImpl *impl = findTermImpl();
        if(impl != nullptr && impl->termCount() > 1 && qobject_cast<QWoShower*>(impl->parentWidget()) != nullptr) {
            menu->addAction(
                QIcon("../private/skins/black/seperate.png"),
                tr("Move pane to separate tab"),
                this,
                SLOT(onMovePaneToSeparateTab()));
            menu->addAction(
                QIcon("../private/skins/black/seperate.png"),
                tr("Restore all panes to separate tabs"),
                this,
                SLOT(onSeparateAllPanesToTabs()));
        }
    }
}

void QWoTermWidget::syncSeparatePaneActions()
{
    QWoTermWidgetImpl *impl = findTermImpl();
    const bool multi = (impl != nullptr && impl->termCount() > 1
                        && qobject_cast<QWoShower*>(impl->parentWidget()) != nullptr);
    if(m_actSeparatePane) {
        m_actSeparatePane->setVisible(multi);
    }
    if(m_actSeparateAllPanes) {
        m_actSeparateAllPanes->setVisible(multi);
    }
}

QWoTermWidget::ETermType QWoTermWidget::termType() const
{
    return m_ttype;
}

QWoTermWidgetImpl *QWoTermWidget::findTermImpl()
{
    for(QWidget *p = parentWidget(); p; p = p->parentWidget()) {
        if(auto *impl = qobject_cast<QWoTermWidgetImpl*>(p)) {
            return impl;
        }
    }
    return nullptr;
}

void QWoTermWidget::addToTermImpl()
{
    QWoTermWidgetImpl *impl = findTermImpl();
    if(impl) {
        impl->addToList(this);
    }
}

void QWoTermWidget::removeFromTermImpl()
{
    QWoTermWidgetImpl *impl = findTermImpl();
    if(impl) {
        impl->removeFromList(this);
    }
}

void QWoTermWidget::onBroadcastMessage(int type, QVariant msg)
{
    qDebug() << "type" << type << "msg" << msg;
}

bool QWoTermWidget::handleWoEvent(QEvent *ev)
{
    if(ev->type() != QWoEvent::EventType) {
        return false;
    }
    QWoEvent *we = (QWoEvent*)ev;
    QWoEvent::WoEventType type = we->eventType();
    if(type == QWoEvent::PropertyChanged) {
        triggerPropertyCheck();
    }

    return false;
}

bool QWoTermWidget::handleRightClickAction(QContextMenuEvent *ev)
{
    if(ev == nullptr) {
        return false;
    }
    // When a terminal application (e.g. herdr, tmux, vim, mc, htop) has enabled
    // mouse reporting, let the application own plain right-click exclusively so
    // FOSTerm's context menu never covers it and direct-paste never triggers.
    // Holding Shift+Right-Click bypasses app mouse mode to open FOSTerm's menu.
    if(m_term && m_term->mouseTrackingEnabled()
       && ev->reason() == QContextMenuEvent::Mouse
       && (ev->modifiers() & Qt::ShiftModifier) == Qt::NoModifier) {
        ev->accept();
        return true;
    }
    if(m_rkeyMode == ERKM_NotDefined) {
        return false;
    }
    if(ev->reason() != QContextMenuEvent::Mouse
       || (ev->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) != Qt::NoModifier) {
        return false;
    }
    if(m_rkeyMode == ERKM_DirectPaste) {
        m_term->tryToPaste();
        return true;
    }
    return copyWhenOverSelectionText(ev->pos(), m_rkeyMode == ERKM_CopyPaste);
}

void QWoTermWidget::captureCurrentCommandLine()
{
    if(!m_acEnabled || m_term == nullptr || m_term->isAltScreen() || m_term->readOnly()) {
        return;
    }
    const EConnectionState st = connectionState();
    if(st == ECS_Disconnected || st == ECS_Connecting) {
        return;
    }
    const QString cmd = m_acEchoTracker.commandForHistory(m_term->currentCursorLineText());
    if(!cmd.trimmed().isEmpty()) {
        QWoCommandHistory::instance()->recordCommand(cmd, m_target);
    }
}

void QWoTermWidget::hideAutoCompletePopup()
{
    m_acPendingProbe = false;
    m_acEchoTracker.reset();
    if(m_acTimer && m_acTimer->isActive()) {
        m_acTimer->stop();
    }
    if(m_acPopup) {
        m_acPopup->clearExplicitSelection();
        if(m_acPopup->isVisible()) {
            m_acPopup->hide();
        }
    }
}

void QWoTermWidget::onAutoCompleteTimeout()
{
    // If local keystrokes/backspaces have not all been echoed onto the terminal cursor line yet
    // (e.g. chunked/high-latency SSH echo or no-echo password prompt), never trust the partial line.
    if(m_acEchoTracker.awaitingEcho) {
        if(m_acPopup && m_acPopup->isVisible()) {
            m_acPopup->clearExplicitSelection();
            m_acPopup->hide();
        }
        return;
    }
    m_acPendingProbe = false;
    if(!m_acEnabled || m_term == nullptr || !m_term->hasFocus()
       || m_term->isAltScreen() || m_term->readOnly()) {
        hideAutoCompletePopup();
        return;
    }
    const EConnectionState st = connectionState();
    if(st == ECS_Disconnected || st == ECS_Connecting) {
        hideAutoCompletePopup();
        return;
    }
    QString beforeCursor;
    QString afterCursor;
    if(!m_term->currentCursorLineParts(&beforeCursor, &afterCursor)) {
        hideAutoCompletePopup();
        return;
    }
    if(!afterCursor.trimmed().isEmpty()) {
        hideAutoCompletePopup();
        return;
    }
    bool hasLeadingSpace = false;
    const QString typed = WoCommandHistoryUtil::extractTypedCommand(beforeCursor, &hasLeadingSpace);
    if(hasLeadingSpace || typed.size() < 2) {
        hideAutoCompletePopup();
        return;
    }
    const QList<WoCommandSuggestion> items = QWoCommandHistory::instance()->suggest(typed, m_target, 8);
    if(items.isEmpty()) {
        hideAutoCompletePopup();
        return;
    }
    const QRect curLocal = m_term->cursorViewportRect();
    if(!curLocal.isValid()) {
        hideAutoCompletePopup();
        return;
    }
    if(m_acPopup == nullptr) {
        m_acPopup = new QWoTermAutoCompletePopup(this);
        QObject::connect(m_acPopup, &QWoTermAutoCompletePopup::suggestionAccepted,
                         this, &QWoTermWidget::onAutoCompleteAccepted);
    }
    const QRect anchorGlobal(m_term->mapToGlobal(curLocal.topLeft()), curLocal.size());
    m_acPopup->showSuggestions(items, typed, anchorGlobal);
}

bool QWoTermWidget::onAutoCompleteAccepted(const QString &command, bool execute)
{
    if(!m_acEnabled || command.isEmpty() || m_term == nullptr
       || m_term->isAltScreen() || m_term->readOnly()) {
        hideAutoCompletePopup();
        return false;
    }
    const QString popupPrefix = m_acPopup ? m_acPopup->typedPrefix() : QString();
    const bool stale = m_acPendingProbe || m_acEchoTracker.awaitingEcho || (m_acTimer && m_acTimer->isActive());
    QString beforeCursor;
    QString afterCursor;
    const bool gotLine = m_term->currentCursorLineParts(&beforeCursor, &afterCursor);
    bool suffixValid = false;
    QString payload = gotLine
        ? WoCommandHistoryUtil::computeAutoCompleteSuffix(
              command, popupPrefix, beforeCursor, afterCursor, stale, &suffixValid)
        : QString();

    hideAutoCompletePopup();

    if(!suffixValid) {
        return false;
    }
    if(execute) {
        payload.append(QLatin1Char('\r'));
        if(m_acEnabled) {
            QWoCommandHistory::instance()->recordCommand(command, m_target);
        }
    }
    if(!payload.isEmpty()) {
        const QByteArray encoded = WoCommandDispatch::encodeForCodec(payload, currentTextCodec());
        if(!encoded.isEmpty()) {
            if(!execute) {
                // Tab inserts a suffix without submitting. Enter may follow before it echoes.
                m_acEchoTracker.onLocalKey(beforeCursor, afterCursor, gotLine, false, payload);
            }
            sendInput(encoded);
        }
    }
    if(m_term) {
        m_term->setFocus();
    }
    return true;
}

bool QWoTermWidget::eventFilter(QObject *obj, QEvent *ev)
{
    QEvent::Type type = ev->type();
    if(type == QEvent::KeyPress && obj == m_term) {
        QKeyEvent *ke = static_cast<QKeyEvent*>(ev);
        const int key = ke->key();
        const Qt::KeyboardModifiers mods = ke->modifiers()
            & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
        const bool popupVis = (m_acPopup != nullptr && m_acPopup->isVisible());
        const bool popupStale = m_acPendingProbe || m_acEchoTracker.awaitingEcho || (m_acTimer && m_acTimer->isActive());

        if(popupVis) {
            if(key == Qt::Key_Escape && mods == Qt::NoModifier) {
                hideAutoCompletePopup();
                return true;
            }
            if(!popupStale) {
                if(key == Qt::Key_Up && mods == Qt::NoModifier) {
                    m_acPopup->moveSelection(-1);
                    return true;
                }
                if(key == Qt::Key_Down && mods == Qt::NoModifier) {
                    m_acPopup->moveSelection(1);
                    return true;
                }
                if(key == Qt::Key_Right && mods == Qt::NoModifier) {
                    if(onAutoCompleteAccepted(m_acPopup->currentCommand(), false)) {
                        return true;
                    }
                    // If screen line changed, fall through so shell handles Right normally
                }
                if(key == Qt::Key_Tab && mods == Qt::NoModifier) {
                    if(m_acPopup->hasExplicitSelection()) {
                        if(onAutoCompleteAccepted(m_acPopup->currentCommand(), false)) {
                            return true;
                        }
                    } else {
                        // Preserve native shell Tab completion (e.g. Linux path/command completion)
                        // unless the user explicitly picked a history suggestion with Up/Down.
                        hideAutoCompletePopup();
                    }
                    // Fall through so shell handles Tab normally
                }
                if((key == Qt::Key_Return || key == Qt::Key_Enter) && mods == Qt::NoModifier) {
                    if(m_acPopup->hasExplicitSelection()) {
                        if(onAutoCompleteAccepted(m_acPopup->currentCommand(), true)) {
                            return true;
                        }
                    }else{
                        // User did not explicitly pick a suggestion with Up/Down:
                        // never mutate the user's typed command on plain Enter.
                        captureCurrentCommandLine();
                        hideAutoCompletePopup();
                    }
                }
            }else if(key == Qt::Key_Return || key == Qt::Key_Enter
                     || key == Qt::Key_Tab || key == Qt::Key_Up || key == Qt::Key_Down) {
                if((key == Qt::Key_Return || key == Qt::Key_Enter) && mods == Qt::NoModifier) {
                    captureCurrentCommandLine();
                }
                hideAutoCompletePopup();
            }
            if(key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Home
               || key == Qt::Key_End || key == Qt::Key_PageUp || key == Qt::Key_PageDown
               || (mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) != Qt::NoModifier) {
                hideAutoCompletePopup();
            }
        }else{
            if((key == Qt::Key_Return || key == Qt::Key_Enter) && mods == Qt::NoModifier) {
                captureCurrentCommandLine();
            }
        }

        if(m_acEnabled && !m_term->isAltScreen() && !m_term->readOnly()) {
            const bool isPlainPrintable =
                ((mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) == Qt::NoModifier)
                && !ke->text().isEmpty()
                && ke->text().at(0).unicode() >= 0x20
                && ke->text().at(0).unicode() != 0x7F;
            if(key == Qt::Key_Backspace || isPlainPrintable) {
                // Immediately hide stale popup and record expected local input so chunked or
                // unrelated terminal updates cannot re-enable autocomplete prematurely.
                if(m_acPopup && m_acPopup->isVisible()) {
                    m_acPopup->clearExplicitSelection();
                    m_acPopup->hide();
                }
                QString beforeCursor;
                QString afterCursor;
                const bool gotLine = m_term->currentCursorLineParts(&beforeCursor, &afterCursor);
                m_acEchoTracker.onLocalKey(
                    beforeCursor, afterCursor, gotLine,
                    key == Qt::Key_Backspace,
                    isPlainPrintable ? ke->text() : QString());
                m_acPendingProbe = true;
                if(m_acTimer) {
                    m_acTimer->start(75);
                }
            }else if(key == Qt::Key_Return || key == Qt::Key_Enter
                     || key == Qt::Key_Delete
                     || key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Home
                     || key == Qt::Key_End || key == Qt::Key_Up || key == Qt::Key_Down
                     || key == Qt::Key_Tab || key == Qt::Key_Escape
                     || (mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) != Qt::NoModifier) {
                hideAutoCompletePopup();
            }
        }
    }else if(type == QEvent::InputMethod) {
        if(obj == m_term) {
            hideAutoCompletePopup();
        }
    }else if(type == QEvent::FocusIn) {
        if(obj == m_term) {
            m_gsTermWidget = this;
            if(m_implementWidget) {
                m_implementWidget->setLastFocusWidget(this);
            }
            if(QWoMainWindow *mw = QWoMainWindow::instance()) {
                mw->onActiveTermFocusChanged();
            }
        }
    }else if(type == QEvent::FocusOut || type == QEvent::Hide
             || type == QEvent::Wheel || type == QEvent::MouseButtonPress) {
        if(obj == m_term) {
            hideAutoCompletePopup();
        }
    }else if(type == QEvent::MouseButtonRelease) {
        if(obj == m_term && m_selectCopy) {
            QMouseEvent *me = static_cast<QMouseEvent*>(ev);
            if(me->button() == Qt::LeftButton) {
                QTimer::singleShot(0, this, SLOT(onTimeoutToSelectCopy()));
            }
        }
    }
    return QKxTermWidget::eventFilter(obj, ev);
}
