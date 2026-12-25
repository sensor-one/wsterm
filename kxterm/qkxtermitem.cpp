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

#include "qkxtermitem.h"
#include "qvteimpl.h"
#include "qkxhistory.h"
#include "qkxscreen.h"
#include "qkxview.h"
#include "qkxutils.h"
#include "qkxhistory.h"
#include "qkxkeytranslator.h"
#include "qkxcolorschema.h"
#include "qkxoutputhighlighter.h"
#include "qkxechoinput.h"
#include "qkxbackgroundimagerender.h"
#include "qkxboxdrawing.h"

#include <stdlib.h>
#include <stdio.h>

#include <QGuiApplication>

#include <QClipboard>
#include <QPainter>
#include <QTimer>
#include <QtMath>
#include <QDebug>
#include <QFocusEvent>
#include <QFontMetricsF>
#include <QPainter>
#include <QLabel>
#include <QDrag>
#include <QMimeData>
#include <QFontDatabase>
#include <QInputMethod>
#include <QDateTime>
#include <QTextCodec>
#include <QFile>
#include <QStyle>

#define REPAINT_TIMEOUT1 (20)
#define REPAINT_TIMEOUT2 (40)
#define BLINK_MAX_COUNT (9)


/***
 * Windows only AlignBaseline can be better.
 * https://www.freesion.com/article/83151447592/
 *
 * neither cleartype or freetype are truetype.
*/
#ifdef Q_OS_WIN
/* window defaut Qt::AlignTop,bold and simple has same ascent.
 * Windows only AlignBaseline can be better.
 * QTextEdit, it seem AlignTop.
 *
 * window cleartype, only alignbaseline is better than other.
*/
#define TEXT_DRAW_FLAGS     (Qt::AlignBaseline|Qt::TextDontClip)
#else
/***
 * linux freetype, only AlignBottom is better than other.
*/
#define TEXT_DRAW_FLAGS     (Qt::AlignBottom|Qt::TextDontClip)
#endif


QKxTermItem::QKxTermItem(QWidget* parent)
    : QWidget(parent)
    , m_rows(40)
    , m_columns(80)
    , m_spaceLine(0)
    , m_lineWidth(0)
    , m_lastDpiX(-1)
    , m_lastDpiY(-1)
    , m_lastDpr(0.0)
    , m_dpiRefreshPending(false)
    , m_termSizeDeferred(false)
    , m_scrollValue(-1)
    , m_scrollMaxValue(-1)
    , m_autoScrollToEnd(true)    
    , m_highContrast(false)
    , m_outputHighlightEnabled(true)
    , m_focus(false)    
    , m_tripleClick(false)
    , m_blinkAlway(false)
    , m_bEchoInputEnabled(false)
    , m_readOnly(false)
    , m_dragMode(DTM_NotDefined)
    , m_ptDraged(-1,-1)
    , m_keyRepeat(QEvent::None, 0, Qt::NoModifier)
    , m_backspaceMode(EBM_AsciiBs)
    , m_deleteMode(EDM_AsciiDel)
    , m_logFile(nullptr)
    , m_logAnsiState(0)
    , m_logDecoder(nullptr)
    , m_logDecoderCodec(nullptr)
#if !defined(Q_OS_MAC)
    , m_pasteShortcut(QKeySequence(Qt::CTRL | Qt::Key_V))
    , m_copyShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C))
#endif
    , m_defaultFontSize(12)
    , m_lastMouseCell(-1, -1)
    , m_appMouseClickPending(false)
    , m_localMouseSelection(false)
    , m_tuiMouseRightClickMode(ETM_RightPasteMiddleMenu)
    , m_rclickDoubleConsumed(false)
    , m_tuiRClickAsAppMenu(false)
    , m_ctrlCConsumedForCopy(false)
{
    static int idx = 0;
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_InputMethodEnabled, true);
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    setObjectName(QString("QKxTermItem:%1").arg(idx++));
    setInputEnable(true);

    initTitle();

    m_vte = new QVteImpl(this);
    m_view = new QKxView(this);
    m_view->setScreen(m_vte->screen());
    QObject::connect(m_vte, SIGNAL(contentChanged(bool)), this, SLOT(onContentChanged(bool)));
    QObject::connect(m_view, SIGNAL(selectChanged()), this, SIGNAL(selectChanged()));
    QObject::connect(m_view, SIGNAL(selectChanged()), this, SLOT(onSelectChanged()));
    QObject::connect(m_vte, SIGNAL(screenChanged()), this, SLOT(onScreenChanged()));
    QObject::connect(m_vte, SIGNAL(sendData(QByteArray)), this, SIGNAL(sendData(QByteArray)));
    QObject::connect(m_vte, SIGNAL(titleChanged(QString)), this, SIGNAL(titleChanged(QString)));
    QObject::connect(m_vte, SIGNAL(titleChanged(QString)), this, SLOT(onGuessActivePathChanged(QString)));
    QObject::connect(m_vte, SIGNAL(workingDirectoryChanged(QString)), this, SIGNAL(activePathArrived(QString)));
    QObject::connect(m_vte, SIGNAL(desktopNotification(QString,QString)), this, SIGNAL(desktopNotification(QString,QString)));

    m_cursorReverse = false;
    m_cursorLeftBlink = 0;
    m_cursorLeftReverse = 0;
    m_blinkCountLeft = 0;
    m_blinkShow = true;
    m_screenReverse = false;
    m_updateFullLast = 0;

    m_blinker = new QTimer(this);
    QObject::connect(m_blinker, SIGNAL(timeout()), this, SLOT(onBlinkTimeout()));
    m_blinker->start(500);

    setCursorType(CT_Block);
    setMouseCursor(Qt::IBeamCursor);
    setSelectionMode(SM_LineText);

    m_ticker = new QTimer(this);
    m_ticker2 = new QTimer(this);
    m_ticker->setSingleShot(true);
    m_ticker2->setSingleShot(true);
    QObject::connect(m_ticker, SIGNAL(timeout()), this, SLOT(onRepaintTimeout()));
    QObject::connect(m_ticker2, SIGNAL(timeout()), this, SLOT(onRepaintTimeout()));

    m_rclickPasteTimer = new QTimer(this);
    m_rclickPasteTimer->setSingleShot(true);
    QObject::connect(m_rclickPasteTimer, &QTimer::timeout, this, [this]() {
        tryToPaste();
    });

    setKeyTranslatorByName(DEFAULT_KEY_TRANSLATOR);
    setColorSchema(DEFAULT_COLOR_SCHEMA);
    if(m_colorSchema == nullptr) {
        // Ensure painting never dereferences a null color schema if theme files are unavailable.
        m_colorSchema = new QKxColorSchema(this);
        if(m_vte) {
            m_vte->setColorSchema(m_colorSchema);
        }
        setBackgroundColor(m_colorSchema->background());
    }

    m_asciiUniform[0] = false;
    m_asciiUniform[1] = false;
    m_asciiUniform[2] = false;
    m_asciiUniform[3] = false;

    QFont ft = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    QString family = ft.family();
    int pt = ft.pointSize();

    QFont font = createFont(family, pt);
    setFont(font);
    setFocusPolicy(Qt::StrongFocus);
    QTimer::singleShot(100, this, SLOT(onSetActive()));
}

QKxTermItem::~QKxTermItem()
{
    stopHistoryFile();
}

void QKxTermItem::setBackgroundImageRender(QKxBackgroundImageRender *render)
{
    m_bkImageRender = render;
}

QFont QKxTermItem::terminalFont() const
{
    return m_font;
}

QFontInfo QKxTermItem::setTerminalFont(const QString &family, int fontSize)
{
    QFont ft = createFont(family, fontSize);
    m_defaultFontSize = ft.pointSize() > 0 ? ft.pointSize() : fontSize;
    setFont(ft);
    return QFontInfo(ft);
}

QFont QKxTermItem::font() const
{
    return m_font;
}

bool QKxTermItem::isAsciiStyleUniform(int styleMask) const
{
    if(styleMask < 0 || styleMask >= 4) {
        return false;
    }
    return m_asciiUniform[styleMask];
}

void QKxTermItem::setFont(const QFont &ft)
{
    if(ft != m_font) {
        m_font = ft;
        updateFontInfo();
        updateTermSize();
        updateView(PF_FullScreen);
        m_vte->setFont(ft);
    }
}

QFont QKxTermItem::createFont(const QString &family, int ftSize)
{
    static QStringList monos;
    static QMap<QString, bool> once;
    if(monos.isEmpty()) {
        QFontDatabase fdb;
        QStringList list = fdb.families(QFontDatabase::Latin);
        for (int i = 0; i < list.size(); ++i) {
            const QString& name = list.at(i);
            if(!name.toLower().contains("mono")) {
                continue;
            }
            // fix pitch = fix width.
            if(!fdb.isFixedPitch(name)) {
                continue;
            }
            monos.append(name);
        }
    }
    if(!monos.isEmpty()) {
        if(!once.contains(family)) {
            QFont::removeSubstitutions(family);
            once.insert(family, true);
            // Avoid being referenced to other strange non equal width fonts when the target font does not exist.
            // so we proactively provide a set of selected fixed pitch fonts
            QFont::insertSubstitutions(family, monos);
        }
    }
    ftSize = QKxUtils::suggestFontSize(family, ftSize);
    QFont font(family, ftSize);
    int strategy = QFont::PreferAntialias|QFont::ForceIntegerMetrics;
    font.setFamily(family);
    font.setPointSize(ftSize);
    // don't not open the follow code.
    //font.setWeight(QFont::Normal);
    //font.setStyle(QFont::StyleNormal);
    font.setFixedPitch(true);
    /*
     * When kerning is enabled, glyph metrics do not add up anymore, even for Latin text.
     * In other words, the assumption that width('a') + width('b') is equal to width("ab") is not necessarily true.
     */
    font.setKerning(false); // must be false.
    font.setStyleName(QString()); // must be empty. or will effect different weight.
    font.setStyleHint(QFont::TypeWriter, QFont::StyleStrategy(strategy));
    font.setHintingPreference(QFont::PreferFullHinting);
    return font;
}

QString QKxTermItem::textCodec() const
{
    return m_vte->textCodec();
}

void QKxTermItem::setTextCodec(const QString &c)
{
    QTextCodec *oldCodec = m_vte ? m_vte->getTextCodec() : nullptr;
    m_vte->setTextCodec(c);
    QTextCodec *newCodec = m_vte ? m_vte->getTextCodec() : nullptr;
    if(m_logFile != nullptr && m_logFile->isOpen() && newCodec != oldCodec) {
        resetSessionLogDecoder();
    }
}

bool QKxTermItem::inputEnable() const
{
    return true;
}

void QKxTermItem::setInputEnable(bool on)
{

}

bool QKxTermItem::readOnly() const
{
    return m_readOnly;
}

void QKxTermItem::setReadOnly(bool on)
{
    if(on != m_readOnly) {
        if(on) {
            cancelPacedPaste();
        }
        m_readOnly = on;
        emit readOnlyChanged();
    }
}

QKxTermItem::DragTextMode QKxTermItem::dragTextMode() const
{
    return m_dragMode;
}

void QKxTermItem::setDragTextMode(DragTextMode mode)
{
    m_dragMode = mode;
    if(mode != DTM_NotDefined) {
        setAcceptDrops(true);
    }else{
        setAcceptDrops(false);
    }
}

bool QKxTermItem::isOverSelection(const QPoint &_pt)
{
    QPoint pt = widgetPointToTermViewPosition(_pt);
    return m_view->isOverSelection(pt);
}

int QKxTermItem::fontSize() const
{
    return m_font.pointSize();
}

void QKxTermItem::setFontSize(int sz)
{
    int clamped = qBound(6, sz, 48);
    QFont ft = createFont(m_font.family(), clamped);
    setFont(ft);
    emit zoomChanged(zoomPercent());
}

void QKxTermItem::zoomIn(int steps)
{
    if(steps <= 0) {
        return;
    }
    int cur = m_font.pointSize();
    if(cur <= 0) {
        cur = m_defaultFontSize > 0 ? m_defaultFontSize : 12;
    }
    QString fam = m_font.family();
    int next = cur;
    for(int s = 0; s < steps; ++s) {
        int probe = next + 1;
        while(probe <= 48) {
            int sug = QKxUtils::suggestFontSize(fam, probe);
            if(sug > next && sug <= 48) {
                next = sug;
                break;
            }
            ++probe;
        }
        if(probe > 48) {
            break;
        }
    }
    if(next != cur) {
        QFont ft = createFont(fam, next);
        setFont(ft);
        emit zoomChanged(zoomPercent());
    }
}

void QKxTermItem::zoomOut(int steps)
{
    if(steps <= 0) {
        return;
    }
    int cur = m_font.pointSize();
    if(cur <= 0) {
        cur = m_defaultFontSize > 0 ? m_defaultFontSize : 12;
    }
    QString fam = m_font.family();
    int next = cur;
    for(int s = 0; s < steps; ++s) {
        int probe = next - 1;
        while(probe >= 6) {
            int sug = QKxUtils::suggestFontSize(fam, probe);
            if(sug < next && sug >= 6) {
                next = sug;
                break;
            }
            --probe;
        }
        if(probe < 6) {
            break;
        }
    }
    if(next != cur) {
        QFont ft = createFont(fam, next);
        setFont(ft);
        emit zoomChanged(zoomPercent());
    }
}

void QKxTermItem::resetZoom()
{
    int base = m_defaultFontSize > 0 ? m_defaultFontSize : 12;
    if(m_font.pointSize() != base) {
        QFont ft = createFont(m_font.family(), base);
        setFont(ft);
    }
    emit zoomChanged(zoomPercent());
}

int QKxTermItem::zoomPercent() const
{
    int base = m_defaultFontSize > 0 ? m_defaultFontSize : 12;
    int cur = m_font.pointSize() > 0 ? m_font.pointSize() : base;
    return qRound((double)cur * 100.0 / (double)base);
}

QString QKxTermItem::fontFamily() const
{
    return m_font.family();
}

void QKxTermItem::setFontFamily(const QString &name)
{
    QFont ft = m_font;
    ft.setFamily(name);
    setFont(ft);
}

bool QKxTermItem::blinkAlway() const
{
    return m_blinkAlway;
}

void QKxTermItem::setBlinkAlway(bool on)
{
    m_blinkAlway = on;
}

int QKxTermItem::scrollMaxValue() const
{
    return m_view->historyLineCount();
}

int QKxTermItem::scrollValue() const
{
    return m_scrollValue;
}

bool QKxTermItem::highContrast() const
{
    return m_highContrast;
}

void QKxTermItem::setHighContrast(bool on)
{
    m_highContrast = on;
}

bool QKxTermItem::outputHighlightEnabled() const
{
    return m_outputHighlightEnabled;
}

void QKxTermItem::setOutputHighlightEnabled(bool on)
{
    if(m_outputHighlightEnabled != on) {
        m_outputHighlightEnabled = on;
        updateView(PF_FullScreen);
    }
}

void QKxTermItem::setBackgroundColor(const QColor &clr)
{
    if(m_backgroundColor != clr) {
        m_backgroundColor = clr;
        m_flagPaints |= PF_FullScreen;
        emit backgroundChanged(clr);
    }
}

QColor QKxTermItem::backgroundColor() const
{
    return m_backgroundColor;
}

QKxTermItem::CursorType QKxTermItem::cursorType() const
{
    return m_cursorType;
}

void QKxTermItem::setCursorType(const QKxTermItem::CursorType &t)
{
    m_cursorType = t;
}

QCursor QKxTermItem::mouseCursor() const
{
    return cursor();
}

void QKxTermItem::setMouseCursor(const QCursor &cur)
{
    setCursor(cur);
}

SelectionMode QKxTermItem::selectionMode() const
{
    return m_selectMode;
}

void QKxTermItem::setSelectionMode(SelectionMode m)
{
    m_selectMode = m;
}

QSize QKxTermItem::termSize() const
{
    return QSize(m_columns, m_rows);
}

QSize QKxTermItem::termViewSize() const
{
    return QSize(m_columns, m_view->historyLineCount() + m_rows);
}

QString QKxTermItem::selectedText() const
{
    return m_view->selectedText();
}

bool QKxTermItem::echoInputEnabled() const
{
    return m_bEchoInputEnabled;
}

void QKxTermItem::setEchoInputEnabled(bool on)
{
    m_bEchoInputEnabled = on;
}

void QKxTermItem::setEchoInput(QKxEchoInput *echo)
{
    m_echoInput = echo;
}

void QKxTermItem::scrollToEnd()
{
    int value = m_view->historyLineCount();
    if(value != m_scrollValue) {
        updateScrollValue(value);
    }
}

bool QKxTermItem::scrollTo(int y)
{
    if(y != m_scrollValue) {
        updateScrollValue(y);
        return true;
    }
    return false;
}

QKxKeyTranslator *QKxTermItem::keyTranslator() const
{
    return m_keyTranslator;
}

void QKxTermItem::setKeyTranslator(QKxKeyTranslator *translator)
{
    m_keyTranslator = translator;
}

QString QKxTermItem::keyTranslatorName() const
{
    if(m_keyTranslator) {
        return m_keyTranslator->name();
    }
    return QString();
}

void QKxTermItem::setKeyTranslatorByName(const QString &name)
{
    QString path = QKxUtils::keytabPath(name);
    if(path.isEmpty()) {
        QString err = QString("\r\nkey translator file named of %1 is not exist").arg(name);
        QMetaObject::invokeMethod(this, "parseError", Qt::QueuedConnection, Q_ARG(QByteArray, err.toUtf8()));
        return;
    }

    if(!loadKeyTranslator(path)) {
        QString err = QString("\r\nThe file format is incorrect, please check its content and try to load the default configure.");
        err += "\r\n";
        err += path;
        QByteArray msg = err.toUtf8();
        QMetaObject::invokeMethod(this, "parseError", Qt::QueuedConnection, Q_ARG(QByteArray, msg));

        QString path = QKxUtils::keytabPath(DEFAULT_KEY_TRANSLATOR);
        if(QFile::exists(path)) {
            loadKeyTranslator(path);
        }
        return;
    }
}

QKxTermItem::BackspaceMode QKxTermItem::backspaceMode() const
{
    return m_backspaceMode;
}

void QKxTermItem::setBackspaceMode(BackspaceMode mode)
{
    m_backspaceMode = mode;
}

QKxTermItem::DeleteMode QKxTermItem::deleteMode() const
{
    return m_deleteMode;
}

void QKxTermItem::setDeleteMode(DeleteMode mode)
{
    m_deleteMode = mode;
}

QKxTermItem::TuiMouseRightClickMode QKxTermItem::tuiMouseRightClickMode() const
{
    return m_tuiMouseRightClickMode;
}

void QKxTermItem::setTuiMouseRightClickMode(TuiMouseRightClickMode mode)
{
    m_tuiMouseRightClickMode = mode;
    if(m_rclickPasteTimer && m_rclickPasteTimer->isActive()) {
        m_rclickPasteTimer->stop();
    }
    m_rclickDoubleConsumed = false;
    m_tuiRClickAsAppMenu = false;
}

QKeySequence QKxTermItem::pasteShortcut() const
{
    return m_pasteShortcut;
}

void QKxTermItem::setPasteShortcut(const QKeySequence &seq)
{
    m_pasteShortcut = seq;
}

QKeySequence QKxTermItem::copyShortcut() const
{
    return m_copyShortcut;
}

void QKxTermItem::setCopyShortcut(const QKeySequence &seq)
{
    m_copyShortcut = seq;
}

QString QKxTermItem::colorSchema() const
{
    if(m_colorSchema) {
        return m_colorSchema->name();
    }
    return QString();
}

void QKxTermItem::setColorSchema(const QString &name)
{
    QString path = QKxUtils::colorSchemaPath(name);
    if(path.isEmpty()) {
        QString err = QString("failed to load the color schema named of %1").arg(name);
        QMetaObject::invokeMethod(this, "parseError", Qt::QueuedConnection, Q_ARG(QByteArray, err.toUtf8()));
        return;
    }
    if(!loadColorSchema(path)) {
        QString err = QString("The file format is incorrect, please check its content.");
        err += "\r\n";
        err += path;
        QByteArray msg = err.toUtf8();
        QMetaObject::invokeMethod(this, "parseError", Qt::QueuedConnection, Q_ARG(QByteArray, msg));
        return;
    }
    setBackgroundColor(m_colorSchema->background());
}

QString QKxTermItem::termName() const
{
    return m_title->text();
}

void QKxTermItem::setTermName(const QString &name)
{
    m_title->setText(name);
    resetTitlePosition(false);
}

void QKxTermItem::showTermName(bool on)
{
    if(m_title) {
        m_title->setVisible(on);
    }
}

QPoint QKxTermItem::cursorToScreenPosition()
{
    return m_view->cursorToScreenPosition();
}

QPoint QKxTermItem::cursorToViewPosition()
{
    return m_view->cursorToViewPosition();
}

QPoint QKxTermItem::viewToScreenPosition(const QPoint &pt)
{
    return m_view->viewToScreenPosition(pt);
}

int QKxTermItem::historySize() const
{
    return m_vte->historySize();
}

void QKxTermItem::setHistorySize(int s)
{
    m_vte->setHistorySize(s);
}

void QKxTermItem::setHistoryFile(const QString &file)
{
    stopHistoryFile();
    if(file.isEmpty()) {
        return;
    }
    QFile *f = new QFile(file, this);
    if(!f->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        delete f;
        return;
    }
    m_logFile = f;
    m_logFilePath = file;
    m_logAnsiState = 0;
    m_logLineBuf.clear();
    resetSessionLogDecoder();
    QString header = QStringLiteral("============================================================\n"
                                    "Session log started: %1\n"
                                    "============================================================\n")
            .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
    m_logFile->write(header.toUtf8());
    m_logFile->flush();
    emit historyFileChanged(true, m_logFilePath);
}

void QKxTermItem::stopHistoryFile()
{
    if(m_logFile != nullptr) {
        flushSessionLogLine(true);
        QString footer = QStringLiteral("\n============================================================\n"
                                        "Session log stopped: %1\n"
                                        "============================================================\n")
                .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
        m_logFile->write(footer.toUtf8());
        m_logFile->flush();
        m_logFile->close();
        delete m_logFile;
        m_logFile = nullptr;
        QString oldPath = m_logFilePath;
        m_logFilePath.clear();
        m_logAnsiState = 0;
        m_logLineBuf.clear();
        delete m_logDecoder;
        m_logDecoder = nullptr;
        m_logDecoderCodec = nullptr;
        emit historyFileChanged(false, oldPath);
    }
    if(m_vte && m_vte->hasHistoryFile()) {
        m_vte->stopHistoryFile();
    }
}

void QKxTermItem::cleanHistory()
{
    m_vte->cleanHistory();
    scrollToEnd();
    update();
}

void QKxTermItem::cleanScreen()
{
    m_vte->cleanScreen();
    scrollToEnd();
    update();
}

void QKxTermItem::cleanAll()
{
    m_vte->cleanAll();
    scrollToEnd();
    update();
}

bool QKxTermItem::hasHistoryFile() const
{
    return (m_logFile != nullptr && m_logFile->isOpen()) || (m_vte && m_vte->hasHistoryFile());
}

QString QKxTermItem::historyFilePath() const
{
    return m_logFilePath;
}

void QKxTermItem::resetSessionLogDecoder()
{
    delete m_logDecoder;
    m_logDecoder = nullptr;
    m_logDecoderCodec = nullptr;
    QTextCodec *codec = m_vte ? m_vte->getTextCodec() : QTextCodec::codecForName("UTF-8");
    if(codec == nullptr) {
        codec = QTextCodec::codecForName("UTF-8");
    }
    if(codec != nullptr) {
        m_logDecoderCodec = codec;
        m_logDecoder = codec->makeDecoder(QTextCodec::IgnoreHeader);
    }
}

void QKxTermItem::appendSessionLogBytes(const QByteArray &data)
{
    if(m_logFile == nullptr || !m_logFile->isOpen() || data.isEmpty()) {
        return;
    }
    QTextCodec *codec = m_vte ? m_vte->getTextCodec() : QTextCodec::codecForName("UTF-8");
    if(codec == nullptr) {
        codec = QTextCodec::codecForName("UTF-8");
    }
    if(m_logDecoder == nullptr || m_logDecoderCodec != codec) {
        resetSessionLogDecoder();
    }
    QString text = m_logDecoder ? m_logDecoder->toUnicode(data) : QString::fromUtf8(data);
    appendSessionLogText(text);
}

void QKxTermItem::appendSessionLogText(const QString &text)
{
    if(m_logFile == nullptr || !m_logFile->isOpen() || text.isEmpty()) {
        return;
    }
    bool wroteLine = false;
    for(int i = 0; i < text.length(); ++i) {
        QChar ch = text.at(i);
        ushort u = ch.unicode();
        switch(m_logAnsiState) {
        case 0: // Normal
            if(u == 0x1B) {
                m_logAnsiState = 1;
            }else if(u == '\n') {
                flushSessionLogLine(true);
                wroteLine = true;
            }else if(u == '\r') {
                // Ignore CR (clean LF line endings in Text mode)
            }else if(u == '\b') {
                if(!m_logLineBuf.isEmpty()) {
                    m_logLineBuf.chop(1);
                }
            }else if(u == '\t' || u >= 0x20) {
                m_logLineBuf.append(ch);
            }
            break;
        case 1: // After ESC
            if(u == '[') {
                m_logAnsiState = 2; // CSI
            }else if(u == ']' || u == 'P' || u == 'X' || u == '^' || u == '_') {
                m_logAnsiState = 3; // OSC / DCS / APC
            }else if(u == '(' || u == ')' || u == '*' || u == '+') {
                m_logAnsiState = 5; // Charset designator (1 byte)
            }else{
                m_logAnsiState = 0;
            }
            break;
        case 2: // CSI parameters until final byte 0x40..0x7E
            if(u >= 0x40 && u <= 0x7E) {
                if((u == 'H' || u == 'f' || u == 'E') && !m_logLineBuf.isEmpty()) {
                    flushSessionLogLine(true);
                    wroteLine = true;
                }
                m_logAnsiState = 0;
            }
            break;
        case 3: // OSC / DCS until BEL or ST (ESC \)
            if(u == 0x07) {
                m_logAnsiState = 0;
            }else if(u == 0x1B) {
                m_logAnsiState = 4;
            }
            break;
        case 4: // Expecting '\' to close ST
            if(u == '\\') {
                m_logAnsiState = 0;
            }else if(u != 0x1B) {
                m_logAnsiState = 3;
            }
            break;
        case 5: // Skip 1 charset byte
            m_logAnsiState = 0;
            break;
        }
    }
    if(wroteLine) {
        m_logFile->flush();
    }
}

void QKxTermItem::flushSessionLogLine(bool force)
{
    if(m_logFile == nullptr || !m_logFile->isOpen()) {
        return;
    }
    if(!force && m_logLineBuf.isEmpty()) {
        return;
    }
    if(!m_logLineBuf.isEmpty()) {
        m_logFile->write(m_logLineBuf.toUtf8());
        m_logLineBuf.clear();
    }
    m_logFile->write("\n");
}

bool QKxTermItem::appMode()
{
    return m_vte->appMode();
}

bool QKxTermItem::isAltScreen() const
{
    return m_vte && m_vte->isAltScreen();
}

bool QKxTermItem::mouseTrackingEnabled() const
{
    if(m_vte == nullptr) {
        return false;
    }
    unsigned int states = m_vte->states();
    return (states & (TF_MOUSE_9 | TF_MOUSE_1000 | TF_MOUSE_1001 | TF_MOUSE_1002 | TF_MOUSE_1003)) != 0;
}

void QKxTermItem::sendMouseReport(int buttonCode, bool pressed, const QPoint &pos, Qt::KeyboardModifiers mods)
{
    if(m_vte == nullptr) {
        return;
    }
    unsigned int states = m_vte->states();
    if((states & (TF_MOUSE_9 | TF_MOUSE_1000 | TF_MOUSE_1001 | TF_MOUSE_1002 | TF_MOUSE_1003)) == 0) {
        return;
    }
    int lineHeight = qMax(1, int(m_fontHeight + m_spaceLine + m_lineWidth));
    int charWidth = qMax(1, int(m_fontWidth));
    int x = qBound(1, (pos.x() / charWidth) + 1, qMax(1, m_columns));
    int y = qBound(1, (pos.y() / lineHeight) + 1, qMax(1, m_rows));

    int modifier = 0;
    if(mods & Qt::ShiftModifier) {
        modifier += 0x04;
    }
    if(mods & Qt::AltModifier) {
        modifier += 0x08;
    }
    if(mods & Qt::ControlModifier) {
        modifier += 0x10;
    }

    char buf[48] = {0};
    // Priority 1: SGR Extended Mouse (1006) — used by modern TUI apps (herdr, tmux, vim, htop, etc.)
    if(states & TF_MOUSE_1006) {
        int cb = buttonCode + modifier;
        char suffix = pressed ? 'M' : 'm';
        int cnt = qsnprintf(buf, sizeof(buf), "\033[<%d;%d;%d%c", cb, x, y, suffix);
        if(cnt > 0) {
            handleSendData(QByteArray(buf, cnt));
        }
        return;
    }
    // Priority 2: URXVT Extended Mouse (1015)
    if(states & TF_MOUSE_1015) {
        int cb = pressed ? (buttonCode + modifier + 32) : (3 + modifier + 32);
        int cnt = qsnprintf(buf, sizeof(buf), "\033[%d;%d;%dM", cb, x, y);
        if(cnt > 0) {
            handleSendData(QByteArray(buf, cnt));
        }
        return;
    }
    // Priority 3: Standard X10 / VT200 Mouse (9 / 1000 / 1001 / 1002 / 1003)
    if((states & TF_MOUSE_9) && !pressed) {
        return;
    }
    if(x <= 223 && y <= 223) {
        int cb = pressed ? (buttonCode + modifier + 32) : (3 + modifier + 32);
        int cnt = qsnprintf(buf, sizeof(buf), "\033[M%c%c%c", cb, x + 32, y + 32);
        if(cnt > 0) {
            handleSendData(QByteArray(buf, cnt));
        }
    }
}

QString QKxTermItem::plainText(const QPoint &start, const QPoint &end)
{
    return m_view->plainText(start, end);
}

bool QKxTermItem::tryToCheckIdleState()
{
    static int gid = 0;
    gid++;
    QString echo = QString("[id=%1]Check idle state").arg(gid);
    QString cmd = QString("echo \"%1\" > /dev/null").arg(echo);
    cmd += "\r\n";
    handleSendData(cmd.toLatin1());
    QPoint pt1 = m_view->cursorToViewPosition();
    int id = m_view->setCapture(pt1);
    wait(1000);
    if(!m_view->releaseCapture(id, &pt1)) {
        return false;
    }
    QPoint pt2 = m_view->cursorToViewPosition();
    QString content = plainText(pt1, pt2);
    return content.contains(echo);
}

bool QKxTermItem::executeCommand(const QString &_cmd, QString &content, QString &reason, int msTimeout)
{
    if(m_readOnly) {
        reason = tr("In read-only mode, no commands can be executed.");
        return false;
    }
    if(appMode()) {
        reason = tr("There are no conditions for executing commands in the current state.");
        return false;
    }
    QString cmd = _cmd;
    if(!cmd.endsWith("\r\n")) {
        if(cmd.endsWith("\r") || cmd.endsWith("\n")) {
            cmd.replace(cmd.length()-1, "\r\n");
        }else{
            cmd += "\r\n";
        }
    }
    handleSendData(cmd.toUtf8());
    QPoint pt1 = m_view->cursorToViewPosition();
    int id = m_view->setCapture(pt1);
    wait(msTimeout);
    if(!m_view->releaseCapture(id, &pt1)) {
        return false;
    }
    QPoint pt2 = m_view->cursorToViewPosition();
    content = plainText(pt1, pt2);
    // make sure the content include the command.
    int pos = content.indexOf(_cmd);
    if(pos > 0) {
        content = content.mid(pos);
    }
    return true;
}

void QKxTermItem::simulateKeyPress(QKeyEvent *ev)
{
    keyPressEvent(ev);
}

void QKxTermItem::simulateKeyRelease(QKeyEvent *ev)
{
    keyReleaseEvent(ev);
}

QStringList QKxTermItem::availableKeytabs() const
{
    return QKxUtils::availableKeytabs();
}

QStringList QKxTermItem::availableColorSchemas() const
{
    return QKxUtils::availableColorSchemas();
}

QStringList QKxTermItem::availableFontFamilies() const
{
    return QKxUtils::availableFontFamilies();
}

void QKxTermItem::clearAll()
{
    m_vte->clearAll();
    clearSelection();
    updateView(PF_FullScreen);
}

void QKxTermItem::preview()
{
    QByteArray seqTxt;
    seqTxt.append("\033[31mRed \033[32mGreen \033[33mYellow \033[34mBlue");
    seqTxt.append("\r\n\033[35mMagenta \033[36mCyan \033[37mWhite \033[39mDefault");
    seqTxt.append("\r\n\033[40mBlack \033[41mRed \033[42mGreen \033[43mYellow \033[44mBlue");
    seqTxt.append("\r\n\033[45mMagenta \033[46mCyan \033[47mWhite \033[49mDefault");
    parse(seqTxt);
}

bool QKxTermItem::canCopy() const
{
    QString selTxt = selectedText();
    return !selTxt.isEmpty();
}

bool QKxTermItem::canPaste() const
{
    if(m_readOnly) {
        return false;
    }
    QClipboard *clip = QGuiApplication::clipboard();
    QString clipTxt = clip->text();
    return !clipTxt.isEmpty();
}

void QKxTermItem::tryToCopy()
{
    QClipboard *clip = QGuiApplication::clipboard();
    QString selTxt = selectedText();
    if(!selTxt.isEmpty()) {
        clip->setText(selTxt);
    }
}

void QKxTermItem::tryToPaste()
{
    cancelPacedPaste();
    if(m_readOnly) {
        return;
    }

    QClipboard *clip = QGuiApplication::clipboard();
    QString clipTxt = clip->text();
    if(clipTxt.isEmpty()) {
        return;
    }

    QString normalized = clipTxt;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    int lineDelayMs = 0;
    if(normalized.contains(QLatin1Char('\n')) && m_multiLinePasteHandler) {
        QPointer<QKxTermItem> self(this);
        QString edited = normalized;
        if(!m_multiLinePasteHandler(normalized, edited, lineDelayMs)) {
            return;
        }
        if(!self || m_readOnly) {
            return;
        }
        normalized = edited;
        normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
        if(normalized.isEmpty()) {
            return;
        }
    }

    // A bracketed paste is one transaction. Never send its newlines as Enter.
    if(lineDelayMs > 0 && normalized.contains(QLatin1Char('\n'))
       && !m_vte->bracketedPaste() && !(m_echoInput && m_bEchoInputEnabled)) {
        const QStringList parts = normalized.split(QLatin1Char('\n'));
        for(int i = 0; i < parts.size(); ++i) {
            const bool isLast = (i == parts.size() - 1);
            QString chunk = parts.at(i);
            if(!isLast) {
                chunk.append(QLatin1Char('\r'));
            }
            if(!chunk.isEmpty()) {
                m_pasteQueue.append(chunk);
            }
        }
        if(!m_pasteQueue.isEmpty()) {
            if(m_pasteTimer == nullptr) {
                m_pasteTimer = new QTimer(this);
                QObject::connect(m_pasteTimer, SIGNAL(timeout()), this, SLOT(onPacedPasteTick()));
            }
            m_pasteTimer->setInterval(qBound(1, lineDelayMs, 5000));
            onPacedPasteTick();
            if(!m_pasteQueue.isEmpty()) {
                m_pasteTimer->start();
            }
        }
        return;
    }

    pastePlainText(normalized);
}

void QKxTermItem::setMultiLinePasteHandler(MultiLinePasteHandler handler)
{
    m_multiLinePasteHandler = std::move(handler);
}

void QKxTermItem::cancelPacedPaste()
{
    m_pasteQueue.clear();
    if(m_pasteTimer && m_pasteTimer->isActive()) {
        m_pasteTimer->stop();
    }
}

bool QKxTermItem::isPacedPasteActive() const
{
    return m_pasteTimer != nullptr && m_pasteTimer->isActive();
}

void QKxTermItem::onPacedPasteTick()
{
    if(m_readOnly || m_pasteQueue.isEmpty() || m_vte->bracketedPaste()
       || (m_echoInput && m_bEchoInputEnabled)) {
        cancelPacedPaste();
        return;
    }
    const QString chunk = m_pasteQueue.takeFirst();
    sendPasteText(chunk);
    if(m_pasteQueue.isEmpty() && m_pasteTimer) {
        m_pasteTimer->stop();
    }
}

void QKxTermItem::pastePlainText(const QString &txt)
{
    cancelPacedPaste();
    sendPasteText(txt);
}

void QKxTermItem::sendPasteText(const QString &txt)
{
    if(!txt.isEmpty()){
        if(m_echoInput != nullptr && m_bEchoInputEnabled) {
            m_echoInput->tryToPaste(txt);
        }else{
            QTextCodec *m_codec = m_vte->getTextCodec();
            QByteArray buf = m_codec->fromUnicode(txt);
            if(m_vte->bracketedPaste()) {
                buf.replace("\r\n", "\n");
                buf.replace('\r', '\n');
                buf.replace("\033[200~", "");
                while(buf.contains("\033[201~")) {
                    buf.replace("\033[201~", "");
                }
                QByteArray wrapped;
                wrapped.reserve(buf.size() + 12);
                wrapped.append("\033[200~");
                wrapped.append(buf);
                wrapped.append("\033[201~");
                handleSendData(wrapped);
            }else{
                buf.replace("\r\n", "\r");
                buf.replace('\n', '\r');
                handleSendData(buf);
            }
        }
    }
}

void QKxTermItem::selectAll()
{
    int total = m_view->lineCount();
    if(total <= 0) {
        return;
    }
    int lastY = total - 1;
    while(lastY > 0 && m_view->lineAt(lastY).cs.isEmpty()) {
        lastY--;
    }
    m_selectStart = QPoint(0, 0);
    m_selectEnd = QPoint(m_columns > 0 ? m_columns - 1 : 0, lastY);
    m_view->setSelection(m_selectStart, m_selectEnd);
    updateView(PF_Selection);
}

QString QKxTermItem::copyAllText()
{
    selectAll();
    QString txt = selectedText();
    if(!txt.isEmpty()) {
        QClipboard *clip = QGuiApplication::clipboard();
        clip->setText(txt);
    }
    return txt;
}

void QKxTermItem::tryToShowFindTool()
{
    emit showFindTool();
}

void QKxTermItem::resetTermSize()
{
    updateTermSize();
}

void QKxTermItem::resetState()
{
    cancelPacedPaste();
    if(appMode()){
        parse("\033[?25h\033[?25l\033[?1049l");        
    }
    m_vte->resetState();
    updateView(PF_FullScreen);
}

void QKxTermItem::echoInput(const QByteArray &data)
{
    m_vte->process(data);
}

int QKxTermItem::wait(int timeout)
{
    QEventLoop loop;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&loop] () {
        loop.exit(-1);
    });
    QObject::connect(m_vte, SIGNAL(titleChanged(QString)), &loop, SLOT(quit()));
    timer.setSingleShot(true);
    timer.setInterval(timeout);
    timer.start();
    int code = loop.exec();
    return code;
}

int QKxTermItem::lastCommandExitCode()
{
    static int gid = 0;
    gid++;
    QString prefix = QString("[id=%1]The last exit code:").arg(gid);
    QString subfix = ",You can run it again.";
    QString cmd = QString("echo \"%1$?%2\"\r\n").arg(prefix, subfix);
    handleSendData(cmd.toUtf8());
    QPoint pt1 = m_view->cursorToViewPosition();
    int id = m_view->setCapture(pt1);
    if(wait() != 0) {
        return -1;
    }
    if(!m_view->releaseCapture(id, &pt1)) {
        return -2;
    }
    QPoint pt2 = m_view->cursorToViewPosition();
    QString content = plainText(pt1, pt2);
    QString code = "";
    int pos = content.lastIndexOf(prefix);
    if(pos >= 0) {
        int iStart = pos + prefix.length();
        int iEnd = content.indexOf(subfix, iStart);
        code = content.mid(iStart, iEnd - iStart);
    }
    if(code.isEmpty()) {
        return -3;
    }
    bool ok = false;
    int icode = code.toInt(&ok);
    if(!ok) {
        return -4;
    }
    return icode;
}

void QKxTermItem::initTitle()
{
    m_title = new QLabel(this);
    m_title->setAutoFillBackground(true);
    QPalette pal(Qt::gray);
    m_title->setPalette(pal);
    m_title->setContentsMargins(5, 2, 5, 2);
    m_title->setTextInteractionFlags(Qt::NoTextInteraction);
    m_title->installEventFilter(this);
}

void QKxTermItem::resetTitlePosition(bool bycursor)
{
    QSize sz = size();
    QSize sh = m_title->sizeHint();
    int y = 0;
    if(bycursor) {
        y = m_title->y() > sz.height() / 2 ? 0 :  sz.height()-sh.height();
    }else if(m_title->y() > 10){
        y = sz.height()-sh.height();
    }
    m_title->setGeometry(sz.width() - sh.width() - 1, y, sh.width(), sh.height());
}

QPoint QKxTermItem::widgetPointToTermViewPosition(const QPoint &pt)
{
    int x = pt.x() / m_fontWidth;
    int y = pt.y() / (m_fontHeight + m_spaceLine + m_lineWidth);
    return QPoint(x, y + m_scrollValue);
}

void QKxTermItem::parse(const QByteArray &data)
{
    //qDebug() << data;
    if(m_echoInput != nullptr) {
        m_echoInput->updateCursor(true);
    }
    appendSessionLogBytes(data);
    m_vte->process(data);
    if(!data.isEmpty()) {
        emit contentUpdated();
        if(!isVisible()) {
            emit outputArrived();
        }
    }
}

void QKxTermItem::unicodeParse(const QString &data)
{
    //qDebug() << data;
    if(m_echoInput != nullptr) {
        m_echoInput->updateCursor(true);
    }
    appendSessionLogText(data);
    m_vte->unicodeProcess(data);
    if(!data.isEmpty()) {
        emit contentUpdated();
        if(!isVisible()) {
            emit outputArrived();
        }
    }
}

void QKxTermItem::parseTest()
{
    QByteArray seqTxt;
    seqTxt.append("\033[0m\033[39mPassw");
    seqTxt.append("\033[0m\033[01;31mw_^");
    seqTxt.append("\033[0m\033[39mRed");
    seqTxt.append("\033[0m\033[31mRed\033[01;31mRed");
    seqTxt.append("\033[0m\033[31mRed \033[32mGreen \033[33mYellow \033[34mBlue");
    seqTxt.append("\033[0m\033[01;31maAbBcCdDeEfFhHiIjJkKlLmMnNlLoOpPqQrRsStTuUvV");
    seqTxt.append("\033[0m\033[35mMagenta \033[36mCyan \033[37mWhite \033[39mDefault");
    seqTxt.append("\033[0m\033[40mBlack \033[41mRed \033[42mGreen \033[43mYellow \033[44mBlue");
    seqTxt.append("\033[0m\033[45mMagenta \033[46mCyan \033[47mWhite \033[49mDefault");
    seqTxt.append("\033[0m\033[32mThis is a simple test");
    seqTxt.append("\033[0m\033[01;33mThis is a simple test");
    seqTxt.append("\033[0m\033[34mThis is a simple test");
    seqTxt.append("\033[0m\033[01;35mThis is a simple test");
    seqTxt.append("\033[0m\033[36mThis is a simple test");
    parse(seqTxt);
}

void QKxTermItem::parseError(const QByteArray &data)
{
    static const char redPenOn[] = "\033[1m\033[31m";
    static const int onLength = sizeof(redPenOn);
    static const char redPenOff[] = "\033[0m";
    static const int offLength = sizeof(redPenOff);
    QByteArray buf;
    buf.append(redPenOn, onLength);
    buf.append(data);
    buf.append(redPenOff, offLength);
    m_vte->process(buf);
}

void QKxTermItem::directSendData(const QByteArray &data)
{
    handleSendData(data);
}

void QKxTermItem::updateTermSize(int rows, int cols)
{
    m_vte->resize(rows, cols);
}

bool QKxTermItem::loadKeyTranslator(const QString &path)
{
    if(m_keyTranslator) {
        m_keyTranslator->deleteLater();
    }
    m_keyTranslator = new QKxKeyTranslator(this);
    return m_keyTranslator->load(path);
}

bool QKxTermItem::loadColorSchema(const QString &path)
{
    QKxColorSchema *schema = new QKxColorSchema(this);
    if(schema->load(path)) {
        if(m_colorSchema) {
            m_colorSchema->deleteLater();
        }
        m_colorSchema = schema;
        if(m_vte) {
            m_vte->setColorSchema(m_colorSchema);
        }
        setBackgroundColor(m_colorSchema->background());
        updateView(PF_FullScreen);
        return true;
    }
    schema->deleteLater();
    return false;
}

bool QKxTermItem::find(const QString &key, bool match, bool regular)
{
    if(m_view->find(key, match, regular)) {
        QMap<QPoint, QPoint> sel = m_view->selection();
        if(!sel.isEmpty()) {            
            int y = sel.firstKey().y();
            if(!isLineVisible(y)){
                scrollTo(y);
            }
            return true;
        }
    }
    return false;
}

bool QKxTermItem::findPrev(bool match, bool regular)
{
    if(m_view->findPrev(match, regular)) {
        QMap<QPoint, QPoint> sel = m_view->selection();
        if(!sel.isEmpty()) {
            int y = sel.firstKey().y();
            if(!isLineVisible(y)){
                scrollTo(y - m_rows + 1);
            }
            return true;
        }
    }
    return false;
}

bool QKxTermItem::findNext(bool match, bool regular)
{
    if(m_view->findNext(match, regular)) {
        QMap<QPoint, QPoint> sel = m_view->selection();
        if(!sel.isEmpty()) {
            int y = sel.firstKey().y();
            if(!isLineVisible(y)){
                scrollTo(y);
            }
            return true;
        }
    }
    return false;
}

void QKxTermItem::findAll(bool match, bool regular)
{
    m_view->findAll(match, regular);
}

void QKxTermItem::clearSelection()
{
    m_selectStart = m_selectEnd = QPoint(-1, -1);
    m_view->clearSelection();
}

QVariant QKxTermItem::inputMethodQuery(Qt::InputMethodQuery query) const
{
    return inputMethodQuery(query, QVariant());
}

void QKxTermItem::updateScrollPosition(qreal position)
{
    qreal total = m_view->lineCount();
    int val = qCeil(total * position);
    updateScrollValue(val);
}

void QKxTermItem::onScreenChanged()
{
    m_view->setScreen(m_vte->screen());
    updateScrollValue(m_view->historyLineCount());
    /***
     *  in some anssi mode. the remote pty size had been changed but client do not receive any notice at all.
     *  so we should auto resync the pty size when screen changed.
    */
    updateTermSize();
}

void QKxTermItem::onBlinkTimeout()
{
    // cursor
    if(!m_cursorRect.isEmpty()) {
        if(m_focus || m_blinkAlway) {
            m_cursorLeftBlink = BLINK_MAX_COUNT;
        }else{
            m_cursorLeftBlink--;
        }
        if(m_cursorLeftBlink > -2) {
            m_cursorReverse = !m_cursorReverse;
        }else{
            m_cursorReverse = false;
        }
        if(m_cursorLeftBlink > -3) {
            update(m_cursorRect);
        }
    }

    //blink
    if(!m_blinkRects.isEmpty()) {
        if(m_focus || m_blinkAlway) {
            m_blinkCountLeft = 10;
        }else{
            m_blinkCountLeft--;
        }
        if(m_blinkCountLeft > -2) {
            m_blinkShow = !m_blinkShow;
        }else{
            m_blinkShow = true;
        }
        if(m_blinkCountLeft > -3) {
            for(int i = 0; i < m_blinkRects.length(); i++) {
                update(m_blinkRects.at(i));
            }
        }
    }

    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if(now - m_updateFullLast > 1000) {
        m_updateFullLast = now;
        update(QRect(0, 0, int(width()), int(height())));
    }
}

void QKxTermItem::onSelectChanged()
{
    updateView(PF_Selection);
}

void QKxTermItem::onContentChanged(bool full)
{
    updateView(full ? PF_FullScreen : PF_Normal);
    if(m_autoScrollToEnd) {
        updateScrollValue(m_view->historyLineCount());
    }
}

void QKxTermItem::onRepaintTimeout()
{
    m_ticker->stop();
    m_ticker2->stop();
    if(m_flagPaints > 0) {
        //qDebug() << "paintCount" << m_paintCount;
        if(m_autoScrollToEnd) {
            QPoint pt = m_view->cursorToViewPosition();
            if(pt.y() > m_rows) {
                updateScrollValue(m_view->historyLineCount());
            }
        }
        updateImage();
        m_flagPaints = PF_None;
    }
}

void QKxTermItem::onTripleClickTimeout()
{
    m_tripleClick = false;
}

void QKxTermItem::onSelectClickTimeout()
{
    if(m_selectStart == m_selectEnd && m_selectEnd != QPoint(-1, -1)) {
        m_selectStart = m_selectEnd = QPoint(-1, -1);
    }
}

QString QKxTermItem::currentCursorLineText() const
{
    if(!m_vte || m_vte->isAltScreen()) {
        return QString();
    }
    QKxScreen *scr = m_vte->screen();
    if(!scr) {
        return QString();
    }
    const TermCursor cur = scr->cursor();
    if(cur.y < 0 || cur.y >= scr->rows()) {
        return QString();
    }
    const int histOffset = scr->history() ? scr->history()->lineCount() : 0;
    const int curAbsRow = histOffset + cur.y;
    int startAbsRow = curAbsRow;
    while(startAbsRow > histOffset) {
        const TermLine tl = scr->lineAt(startAbsRow);
        if(!tl.cs.isEmpty() && tl.cs.at(0).wrap) {
            startAbsRow--;
        }else{
            break;
        }
    }
    QString out;
    for(int r = startAbsRow; r <= curAbsRow; ++r) {
        const TermLine tl = scr->lineAt(r);
        for(int i = 0; i < tl.cs.size(); ++i) {
            const TermChar &tc = tl.cs.at(i);
            if(tc.count > 0 && tc.c != 0) {
                tc.appendTo(out);
            }
        }
    }
    return out.trimmed();
}

bool QKxTermItem::currentCursorLineParts(QString *beforeCursor, QString *afterCursor) const
{
    if(beforeCursor) {
        beforeCursor->clear();
    }
    if(afterCursor) {
        afterCursor->clear();
    }
    if(!m_vte || m_vte->isAltScreen()) {
        return false;
    }
    QKxScreen *scr = m_vte->screen();
    if(!scr) {
        return false;
    }
    const TermCursor cur = scr->cursor();
    if(cur.y < 0 || cur.y >= scr->rows() || cur.x < 0) {
        return false;
    }
    const int histOffset = scr->history() ? scr->history()->lineCount() : 0;
    const int totalRows = histOffset + scr->rows();
    const int curAbsRow = histOffset + cur.y;

    int startAbsRow = curAbsRow;
    while(startAbsRow > histOffset) {
        const TermLine tl = scr->lineAt(startAbsRow);
        if(!tl.cs.isEmpty() && tl.cs.at(0).wrap) {
            startAbsRow--;
        }else{
            break;
        }
    }

    int endAbsRow = curAbsRow;
    while(endAbsRow + 1 < totalRows) {
        const TermLine nextTl = scr->lineAt(endAbsRow + 1);
        if(!nextTl.cs.isEmpty() && nextTl.cs.at(0).wrap) {
            endAbsRow++;
        }else{
            break;
        }
    }

    QString before;
    QString after;
    for(int r = startAbsRow; r <= endAbsRow; ++r) {
        const TermLine tl = scr->lineAt(r);
        for(int i = 0; i < tl.cs.size(); ++i) {
            const TermChar &tc = tl.cs.at(i);
            if(tc.count > 0 && tc.c != 0) {
                if(r < curAbsRow || (r == curAbsRow && i < cur.x)) {
                    tc.appendTo(before);
                }else{
                    tc.appendTo(after);
                }
            }
        }
    }
    if(beforeCursor) {
        *beforeCursor = before;
    }
    if(afterCursor) {
        *afterCursor = after;
    }
    return true;
}

QRect QKxTermItem::cursorViewportRect() const
{
    if(!m_view || !m_vte || m_vte->isAltScreen()) {
        return QRect();
    }
    const QPoint pt = m_view->cursorToScreenPosition();
    const int rowH = qMax(1, m_fontHeight + m_spaceLine + m_lineWidth);
    const int colW = qMax(1, m_fontWidth);
    if(pt.x() < 0 || pt.y() < 0) {
        return QRect();
    }
    const QRect rc(pt.x() * colW, pt.y() * rowH, colW, rowH);
    if(!rect().intersects(rc)) {
        return QRect();
    }
    return rc;
}

QStringList QKxTermItem::recentPrimaryLines(int maxLogicalLines) const
{
    return recentPrimaryLinesWithIds(maxLogicalLines, nullptr);
}

QStringList QKxTermItem::recentPrimaryLinesWithIds(int maxLogicalLines, QVector<qint64> *outLineIds) const
{
    QStringList result;
    if(outLineIds) {
        outLineIds->clear();
    }
    // Only skip the alternate screen (vim/top/less). DECCKM alone must not block reading:
    // zsh (e.g. oh-my-zsh zle-line-init "echoti smkx") keeps it enabled at an idle prompt.
    if(maxLogicalLines <= 0 || !m_vte || m_vte->isAltScreen()) {
        return result;
    }
    QKxScreen *scr = m_vte->screen();
    if(!scr) {
        return result;
    }
    const TermCursor cur = scr->cursor();
    if(cur.y < 0 || cur.y >= scr->rows()) {
        return result;
    }
    const int histOffset = scr->history() ? scr->history()->lineCount() : 0;
    const int minAbsRow = qMax(0, histOffset + cur.y - (maxLogicalLines * 4));
    int endRow = histOffset + cur.y;

    QStringList reversed;
    QVector<qint64> reversedIds;
    while(endRow >= minAbsRow && reversed.size() < maxLogicalLines) {
        int startRow = endRow;
        while(startRow > minAbsRow) {
            const TermLine tl = scr->lineAt(startRow);
            if(!tl.cs.isEmpty() && tl.cs.at(0).wrap) {
                startRow--;
            }else{
                break;
            }
        }
        QString out;
        for(int r = startRow; r <= endRow; ++r) {
            const TermLine tl = scr->lineAt(r);
            for(int i = 0; i < tl.cs.size(); ++i) {
                const TermChar &tc = tl.cs.at(i);
                if(tc.count > 0 && tc.c != 0) {
                    tc.appendTo(out);
                }
            }
        }
        reversed.append(out.trimmed());
        // Stable logical line ID preserved across terminal width reflow and history trimming
        reversedIds.append(scr->lineAt(startRow).logicalId);
        endRow = startRow - 1;
    }
    result.reserve(reversed.size());
    if(outLineIds) {
        outLineIds->reserve(reversedIds.size());
    }
    for(int i = reversed.size() - 1; i >= 0; --i) {
        result.append(reversed.at(i));
        if(outLineIds) {
            outLineIds->append(reversedIds.at(i));
        }
    }
    return result;
}

void QKxTermItem::onGuessActivePathChanged(const QString &path)
{
    const QString trimmed = path.trimmed();
    if(trimmed.isEmpty()) {
        return;
    }
    QString pathAct;
    int idx = trimmed.indexOf(QStringLiteral(":\\~"));
    if(idx >= 0) {
        // Bash 5.x RHEL/Rocky /etc/bashrc can emit "user@host:\~" or "user@host:\~/dir"
        pathAct = trimmed.mid(idx + 2);
    }else if((idx = trimmed.indexOf(QStringLiteral(":~"))) >= 0) {
        pathAct = trimmed.mid(idx + 1);
    }else if((idx = trimmed.indexOf(QStringLiteral(":/"))) >= 0) {
        pathAct = trimmed.mid(idx + 1);
    }else if((idx = trimmed.indexOf(QLatin1Char(':'))) >= 0) {
        int pos = idx + 1;
        while(pos < trimmed.length() && trimmed.at(pos) == QChar::Space) {
            ++pos;
        }
        if(pos < trimmed.length() && trimmed.at(pos) == QLatin1Char('\\')
           && pos + 1 < trimmed.length() && trimmed.at(pos + 1) == QLatin1Char('~')) {
            ++pos;
        }
        if(pos < trimmed.length() && (trimmed.at(pos) == QLatin1Char('/') || trimmed.at(pos) == QLatin1Char('~'))) {
            pathAct = trimmed.mid(pos);
        }
    }else if(trimmed == QStringLiteral("~") || trimmed.startsWith(QStringLiteral("~/"))
             || trimmed.startsWith(QLatin1Char('/'))) {
        // Bare path title (e.g. zsh / starship title set directly to working directory)
        pathAct = trimmed;
    }else if(trimmed == QStringLiteral("\\~") || trimmed.startsWith(QStringLiteral("\\~/"))) {
        pathAct = trimmed.mid(1);
    }
    pathAct = pathAct.trimmed();
    if(pathAct.isEmpty()) {
        return;
    }
    emit activePathArrived(pathAct);
}

void QKxTermItem::onSetActive()
{
    raise();
    setFocus();
}

void QKxTermItem::onKeyAutoRepeat()
{
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    if(now - m_timeLast > 1000) {
        QTimer *timer = qobject_cast<QTimer*>(sender());
        timer->stop();
    }
    if(m_keyRepeat.type() != QEvent::None) {
        handleKeyEvent(&m_keyRepeat);
    }
}

void QKxTermItem::paint(QPainter *p)
{
    if(m_image.isEmpty()) {
        return;
    }
    p->save();
    p->setFont(m_font);
    p->setLayoutDirection(Qt::LeftToRight);
    //p->setCompositionMode(QPainter::CompositionMode_SourceOver);
    //QPainter::Antialiasing | QPainter::HighQualityAntialiasing
    p->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::HighQualityAntialiasing);
    m_blinkRects.clear();
    m_cursorRect = QRect();
    for(int r = 0; r < m_rows && r < m_image.length(); r++) {
        drawLine(p, r, m_image.at(r));
    }
    if(!m_preeditText.isEmpty() && m_colorSchema){
        p->fillRect(m_preeditRect, m_colorSchema->foreground());
        p->setPen(m_colorSchema->background());
        p->drawText(m_preeditRect, TEXT_DRAW_FLAGS, m_preeditText);
    }
    p->restore();
}

void QKxTermItem::paintEvent(QPaintEvent *ev)
{
    if(displayMetricsChanged()) {
        scheduleDisplayRefresh();
    }
    QPainter p(this);
    p.setClipRegion(ev->region());
    p.fillRect(rect(), m_backgroundColor);
    if(m_bkImageRender) {
        m_bkImageRender->render(&p, rect());
    }
    paint(&p);
}

void QKxTermItem::focusInEvent(QFocusEvent *ev)
{
    m_focus = true;
    ev->accept();
    m_ptDraged = m_ptClicked = QPoint(-1, -1);
    if(m_vte && m_vte->focusReporting()) {
        handleSendData(QByteArray("\033[I"));
    }
}

void QKxTermItem::focusOutEvent(QFocusEvent *ev)
{
    m_focus = false;
    m_ptDraged = m_ptClicked = QPoint(-1, -1);
    if(m_vte && m_vte->focusReporting()) {
        handleSendData(QByteArray("\033[O"));
    }
}

void QKxTermItem::resizeEvent(QResizeEvent *ev)
{
    if(displayMetricsChanged()) {
        refreshDisplayMetrics();
    }else{
        applyTermSize(false);
    }
    m_flagPaints |= PF_FullScreen;
    resetTitlePosition(false);
}

void QKxTermItem::keyPressEvent(QKeyEvent *ev)
{
    ev->accept();
    if(m_bEchoInputEnabled && m_echoInput != nullptr) {
        m_echoInput->onKeyPressEvent(ev);
        return;
    }
    Qt::KeyboardModifiers modifier = ev->modifiers();
    if(modifier == Qt::NoModifier){
        clearSelection();
    }

#if defined (Q_OS_MAC)
    if(!ev->isAutoRepeat()) {
        m_keyRepeat = QKeyEvent(QEvent::None, 0, Qt::NoModifier);
        if(m_keyAutoRepeat) {
            m_keyAutoRepeat->stop();
        }
        handleKeyEvent(ev);
    }else{
        m_keyRepeat = QKeyEvent(ev->type(), ev->key(), ev->modifiers(), ev->text(), true);
        if(m_keyAutoRepeat == nullptr) {
            m_keyAutoRepeat = new QTimer(this);
            m_keyAutoRepeat->setTimerType(Qt::PreciseTimer);
            QObject::connect(m_keyAutoRepeat, SIGNAL(timeout()), this, SLOT(onKeyAutoRepeat()));
        }
        if(!m_keyAutoRepeat->isActive()) {
            m_keyAutoRepeat->start(10);            
        }
        m_timeLast = QDateTime::currentMSecsSinceEpoch();
    }
#else
    handleKeyEvent(ev);
#endif
}

void QKxTermItem::keyReleaseEvent(QKeyEvent *ev)
{    
    ev->accept();
    if(m_bEchoInputEnabled && m_echoInput != nullptr) {
        m_echoInput->onKeyReleaseEvent(ev);
        return;
    }
    m_keyRepeat = QKeyEvent(QEvent::None, 0, Qt::NoModifier);
    if(m_keyAutoRepeat) {
        m_keyAutoRepeat->stop();
    }
    if(m_vte && (m_vte->kittyKeyboardFlags() & 2) != 0 && !ev->isAutoRepeat()) {
        int key = ev->key();
        Qt::KeyboardModifiers cleanMod = ev->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
        int normKey = (key == Qt::Key_Backtab) ? Qt::Key_Tab : key;
        if(key == Qt::Key_Backtab) {
            cleanMod |= Qt::ShiftModifier;
        }
        int pressedCombo = normKey | static_cast<int>(cleanMod);
        bool isCopyShortcut = !m_copyShortcut.isEmpty() && pressedCombo == m_copyShortcut[0]
            && (m_copyShortcut != QKeySequence(Qt::CTRL | Qt::Key_C) || m_ctrlCConsumedForCopy);
        if(pressedCombo == QKeySequence(Qt::CTRL | Qt::Key_C)[0]) {
            m_ctrlCConsumedForCopy = false;
        }
        bool isLocalShortcut = (!m_pasteShortcut.isEmpty() && pressedCombo == m_pasteShortcut[0])
            || isCopyShortcut
            || (key == Qt::Key_Insert && (cleanMod == Qt::ShiftModifier || cleanMod == Qt::ControlModifier));
        if(!isLocalShortcut) {
            QByteArray releaseBuf;
            if(encodeEnhancedKeyEvent(ev, true, releaseBuf) && !releaseBuf.isEmpty()) {
                handleSendData(releaseBuf);
            }
        }
    }
}

void QKxTermItem::mousePressEvent(QMouseEvent *ev)
{
    ev->accept();
    setFocus();
    m_appMouseClickPending = false;
    m_localMouseSelection = false;
    m_tuiRClickAsAppMenu = false;

    if((ev->modifiers() & Qt::ShiftModifier) && ev->button() == Qt::RightButton) {
        if(m_rclickPasteTimer && m_rclickPasteTimer->isActive()) {
            m_rclickPasteTimer->stop();
        }
        m_rclickDoubleConsumed = false;
        return;
    }

    const bool appMouse = mouseTrackingEnabled() && !(ev->modifiers() & Qt::ShiftModifier);
    if(appMouse) {
        // Handle Right/Middle click policy inside TUI mouse apps (herdr / tmux / vim / htop)
        if(ev->button() == Qt::RightButton) {
            if(m_tuiMouseRightClickMode == ETM_RightPasteMiddleMenu) {
                if(ev->modifiers() & Qt::AltModifier) {
                    // Alt+Right-Click acts as app right-click (for trackpads without a middle button)
                    m_tuiRClickAsAppMenu = true;
                    m_ptClicked = ev->pos();
                    m_lastMouseCell = QPoint(-1, -1);
                    sendMouseReport(2, true, ev->pos(), ev->modifiers() & ~Qt::AltModifier);
                    return;
                }
                // Plain Right-Click pastes immediately on release (0ms delay).
                return;
            }
            if(m_tuiMouseRightClickMode == ETM_RightSinglePasteDoubleApp) {
                if(m_rclickPasteTimer && m_rclickPasteTimer->isActive()) {
                    m_rclickPasteTimer->stop();
                    m_rclickDoubleConsumed = true;
                    m_ptClicked = ev->pos();
                    m_lastMouseCell = QPoint(-1, -1);
                    sendMouseReport(2, true, ev->pos(), ev->modifiers());
                    return;
                }
                m_rclickDoubleConsumed = false;
                return;
            }
            // ETM_AppPassthrough: fall through to forward right-click directly to app.
        }else if(ev->button() == Qt::MiddleButton) {
            if(m_tuiMouseRightClickMode == ETM_RightPasteMiddleMenu) {
                // Default TUI mode: Middle-Click opens app right-click menu (sends button=2).
                m_ptClicked = ev->pos();
                m_lastMouseCell = QPoint(-1, -1);
                sendMouseReport(2, true, ev->pos(), ev->modifiers());
                return;
            }
            if(m_tuiMouseRightClickMode == ETM_AppPassthrough) {
                // Passthrough mode: Middle-Click pastes on release (0ms delay).
                return;
            }
        }

        const unsigned int states = m_vte->states();
        const bool appWantsDrag = (states & (TF_MOUSE_1002 | TF_MOUSE_1003)) != 0;
        if(ev->button() == Qt::LeftButton && !appWantsDrag) {
            // App requested clicks/wheel only (?1000h), NOT drag (?1002h/?1003h):
            // Defer click until release so plain left-drag still selects & copies text seamlessly!
            m_ptDraged = QPoint(-1, -1);
            clearSelection();
            m_ptClicked = ev->pos();
            m_appMouseClickPending = true;
            return;
        }
        int key = -1;
        switch(ev->button()) {
        case Qt::LeftButton:
            key = 0;
            break;
        case Qt::MiddleButton:
            key = 1;
            break;
        case Qt::RightButton:
            key = 2;
            break;
        default:
            break;
        }
        if(key >= 0) {
            m_ptClicked = ev->pos();
            m_lastMouseCell = QPoint(-1, -1);
            sendMouseReport(key, true, ev->pos(), ev->modifiers());
            return;
        }
    }

    if(ev->buttons() & Qt::LeftButton) {
        m_localMouseSelection = true;
        m_ptDraged = QPoint(-1,-1);
        if(m_tripleClick) {
            // only world selection can come here.
            QMap<QPoint, QPoint> sels = m_view->selection();
            if(sels.isEmpty()) {
                return;
            }
            QRect sel = QRect(sels.firstKey(), sels.first()).normalized();
            sel.translate(0, -m_scrollValue);
            QRect rt = QRect(sel.left() * m_fontWidth,
                             sel.top() * (m_fontHeight + m_spaceLine + m_lineWidth),
                             (sel.width()+1) * m_fontWidth,
                             (sel.height()+1) *(m_fontHeight + m_spaceLine + m_lineWidth));
            if(rt.contains(ev->pos())) {
                m_view->selectLine(sel.y() + m_scrollValue);
                return;
            }
        }
        Qt::KeyboardModifiers modifier = ev->modifiers();
        // When mouse tracking is active, Shift+Left-Click bypasses app mouse mode to start
        // a fresh local selection; only extend an existing selection in normal shell mode.
        if((modifier & Qt::ShiftModifier) && !mouseTrackingEnabled()) {
            if(m_selectEnd != m_selectStart) {
                QPoint pt = widgetPointToTermViewPosition(ev->pos());
                m_selectEnd = pt;
                m_view->setSelection(m_selectStart, m_selectEnd);
                return;
            }
        }
        m_ptClicked = QPoint(-1,-1);
        QPoint pt = widgetPointToTermViewPosition(ev->pos());
        if(m_dragMode != DTM_NotDefined && m_view->isOverSelection(pt)) {
            m_ptDraged = ev->pos();
            return;
        }
        clearSelection();
        m_ptClicked = ev->pos();
    }
}

void QKxTermItem::mouseMoveEvent(QMouseEvent *ev)
{
    if(m_appMouseClickPending && (ev->buttons() & Qt::LeftButton)) {
        if((ev->pos() - m_ptClicked).manhattanLength() < 4) {
            return;
        }
        // User is dragging in click-only mouse mode: switch smoothly to local text selection.
        m_appMouseClickPending = false;
        m_localMouseSelection = true;
    }else if(!m_localMouseSelection && mouseTrackingEnabled() && !(ev->modifiers() & Qt::ShiftModifier)) {
        unsigned int states = m_vte->states();
        bool wantAnyMotion = (states & TF_MOUSE_1003) != 0;
        bool wantDragMotion = (states & TF_MOUSE_1002) != 0 && ev->buttons() != Qt::NoButton;
        if(wantAnyMotion || wantDragMotion) {
            int lineHeight = qMax(1, int(m_fontHeight + m_spaceLine + m_lineWidth));
            int charWidth = qMax(1, int(m_fontWidth));
            QPoint cell(ev->pos().x() / charWidth, ev->pos().y() / lineHeight);
            if(cell != m_lastMouseCell) {
                m_lastMouseCell = cell;
                int btn = 3; // motion with no button
                if(ev->buttons() & Qt::LeftButton) {
                    btn = 0;
                }else if(ev->buttons() & Qt::MiddleButton) {
                    btn = 1;
                }else if(ev->buttons() & Qt::RightButton) {
                    btn = 2;
                }
                sendMouseReport(32 + btn, true, ev->pos(), ev->modifiers());
            }
            return;
        }
        if((ev->buttons() & Qt::LeftButton) == 0 || (states & (TF_MOUSE_1002 | TF_MOUSE_1003)) != 0) {
            return;
        }
    }

    if(ev->buttons() & Qt::LeftButton) {
        QPoint pt = ev->pos();
        if(m_dragMode != DTM_NotDefined && m_ptDraged != QPoint(-1,-1)) {
            int x = qAbs(pt.x() - m_ptDraged.x());
            int y = qAbs(pt.y() - m_ptDraged.y());
            if(x >= 5 || y >= 5) {
                QDrag drag(this);
                QMimeData *mimeData = new QMimeData(); // can not delete it for QDrag will auto delete it.
                QString txtSel = selectedText();
                mimeData->setText(txtSel);
                drag.setMimeData(mimeData);
                drag.exec(Qt::CopyAction|Qt::MoveAction);
                if(!txtSel.isEmpty()) {
                    if(m_dragMode == DTM_DragCopyAndPaste) {
                        QClipboard *clip = QGuiApplication::clipboard();
                        clip->setText(txtSel);
                    }
                    handleSendData(txtSel.toUtf8());
                }
                m_ptDraged = QPoint(-1,-1);
                return;
            }
        }

        if(m_ptClicked == QPoint(-1,-1)) {
            return;
        }
        if(m_selectStart == QPoint(-1,-1)){
            m_selectStart = m_selectEnd = widgetPointToTermViewPosition(m_ptClicked);
        }
        m_selectEnd = widgetPointToTermViewPosition(pt);
        m_view->setSelection(m_selectStart, m_selectEnd);
    }
}

void QKxTermItem::mouseReleaseEvent(QMouseEvent *ev)
{
    QPoint pt = ev->pos();
    if(m_dragMode != DTM_NotDefined && pt == m_ptDraged) {
        clearSelection();
    }
    m_ptDraged = QPoint(-1,-1);

    if(m_localMouseSelection && ev->button() == Qt::LeftButton) {
        // Stay strictly in local selection mode even if Shift was released before the mouse button.
        m_localMouseSelection = false;
        return;
    }

    if(m_appMouseClickPending && ev->button() == Qt::LeftButton) {
        m_appMouseClickPending = false;
        sendMouseReport(0, true, m_ptClicked, ev->modifiers());
        sendMouseReport(0, false, pt, ev->modifiers());
        return;
    }

    if(mouseTrackingEnabled() && !(ev->modifiers() & Qt::ShiftModifier)) {
        if(ev->button() == Qt::RightButton) {
            if(m_tuiMouseRightClickMode == ETM_RightPasteMiddleMenu) {
                if(m_tuiRClickAsAppMenu) {
                    m_tuiRClickAsAppMenu = false;
                    sendMouseReport(2, false, pt, ev->modifiers() & ~Qt::AltModifier);
                    m_lastMouseCell = QPoint(-1, -1);
                    return;
                }
                tryToPaste();
                return;
            }
            if(m_tuiMouseRightClickMode == ETM_RightSinglePasteDoubleApp) {
                if(m_rclickDoubleConsumed) {
                    m_rclickDoubleConsumed = false;
                    sendMouseReport(2, false, pt, ev->modifiers());
                    m_lastMouseCell = QPoint(-1, -1);
                    return;
                }
                if(m_rclickPasteTimer) {
                    m_rclickPasteTimer->start(220);
                }
                return;
            }
            // ETM_AppPassthrough: fall through to send button=2 release to app.
        }else if(ev->button() == Qt::MiddleButton) {
            if(m_tuiMouseRightClickMode == ETM_RightPasteMiddleMenu) {
                sendMouseReport(2, false, pt, ev->modifiers());
                m_lastMouseCell = QPoint(-1, -1);
                return;
            }
            if(m_tuiMouseRightClickMode == ETM_AppPassthrough) {
                tryToPaste();
                return;
            }
        }

        const unsigned int states = m_vte->states();
        const bool appWantsDrag = (states & (TF_MOUSE_1002 | TF_MOUSE_1003)) != 0;
        if(ev->button() == Qt::LeftButton && !appWantsDrag) {
            return;
        }
        int key = -1;
        switch(ev->button()) {
        case Qt::LeftButton:
            key = 0;
            break;
        case Qt::MiddleButton:
            key = 1;
            break;
        case Qt::RightButton:
            key = 2;
            break;
        default:
            break;
        }
        if(key >= 0) {
            sendMouseReport(key, false, pt, ev->modifiers());
            m_lastMouseCell = QPoint(-1, -1);
        }
    }
}

void QKxTermItem::mouseDoubleClickEvent(QMouseEvent *ev)
{
    ev->accept();
    if(mouseTrackingEnabled() && !(ev->modifiers() & Qt::ShiftModifier)) {
        if(ev->button() == Qt::RightButton) {
            if(m_tuiMouseRightClickMode == ETM_RightSinglePasteDoubleApp) {
                if(m_rclickPasteTimer && m_rclickPasteTimer->isActive()) {
                    m_rclickPasteTimer->stop();
                }
                m_rclickDoubleConsumed = true;
                m_localMouseSelection = false;
                m_ptClicked = ev->pos();
                m_lastMouseCell = QPoint(-1, -1);
                sendMouseReport(2, true, ev->pos(), ev->modifiers());
                return;
            }
            if(m_tuiMouseRightClickMode == ETM_RightPasteMiddleMenu) {
                if(ev->modifiers() & Qt::AltModifier) {
                    m_tuiRClickAsAppMenu = true;
                    sendMouseReport(2, true, ev->pos(), ev->modifiers() & ~Qt::AltModifier);
                }
                // Plain second right-click pastes again on release.
                return;
            }
        }else if(ev->button() == Qt::MiddleButton) {
            if(m_tuiMouseRightClickMode == ETM_RightPasteMiddleMenu) {
                sendMouseReport(2, true, ev->pos(), ev->modifiers());
                return;
            }
            if(m_tuiMouseRightClickMode == ETM_AppPassthrough) {
                return;
            }
        }
        const unsigned int states = m_vte->states();
        const bool appWantsDrag = (states & (TF_MOUSE_1002 | TF_MOUSE_1003)) != 0;
        if(ev->button() == Qt::LeftButton && !appWantsDrag) {
            // Keep click-only (?1000h) press/release strictly paired on double-click.
            m_ptClicked = ev->pos();
            m_appMouseClickPending = true;
            m_localMouseSelection = false;
            return;
        }
        int key = -1;
        if(ev->button() == Qt::LeftButton) key = 0;
        else if(ev->button() == Qt::MiddleButton) key = 1;
        else if(ev->button() == Qt::RightButton) key = 2;
        if(key >= 0) {
            m_localMouseSelection = false;
            sendMouseReport(key, true, ev->pos(), ev->modifiers());
        }
        return;
    }
    if(ev->buttons() & Qt::LeftButton) {
        m_localMouseSelection = true;
        QPoint pt = widgetPointToTermViewPosition(ev->pos());
        m_view->selectWord(pt);
        m_tripleClick = true;
        QTimer::singleShot(500,this, SLOT(onTripleClickTimeout()));
    }
}

void QKxTermItem::wheelEvent(QWheelEvent *ev)
{
    if(ev->modifiers() & Qt::ControlModifier) {
        int dy = ev->angleDelta().y();
        if(dy == 0) {
            dy = ev->delta();
        }
        if(dy > 0) {
            zoomIn(1);
        }else if(dy < 0) {
            zoomOut(1);
        }
        ev->accept();
        return;
    }
    if(mouseTrackingEnabled() && !(ev->modifiers() & Qt::ShiftModifier)) {
        int dy = ev->angleDelta().y();
        if(dy == 0) {
            dy = ev->delta();
        }
        if(dy != 0) {
            sendMouseReport(dy > 0 ? 64 : 65, true, ev->pos(), ev->modifiers());
            ev->accept();
            return;
        }
    }
    if (ev->orientation() != Qt::Vertical){
        return;
    }    
    int lineToScroll = ev->delta() / 30;
    int vmax = m_view->historyLineCount();
    if(vmax) {
        int value = m_scrollValue;
        value -= lineToScroll;
        if(value < 0) {
            value = 0;
        }else if(value > vmax) {
            value = vmax;
        }
        updateScrollValue(value);
    }else {
        int key = ev->delta() > 0 ? Qt::Key_Up : Qt::Key_Down;
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        for (int i=0; i < qAbs(lineToScroll);i++) {
            handleKeyEvent(&event);
        }
    }

    Qt::MouseButtons btns = ev->buttons();
    if((btns & Qt::LeftButton) && m_selectEnd.y() > 0 && m_selectStart.y() > 0) {
        QPoint pt = ev->pos();
         //qDebug() << "mouseMoveEvent" << rt;
         m_selectEnd = widgetPointToTermViewPosition(pt);
         m_view->setSelection(m_selectStart, m_selectEnd);
    }
}

bool QKxTermItem::focusNextPrevChild(bool next)
{
    return false;
}

void QKxTermItem::inputMethodEvent(QInputMethodEvent *ev)
{
    ev->accept();
    QString tmp = ev->commitString();
    if(!tmp.isEmpty()) {
        m_preeditText.clear();
        update(m_preeditRect);
        QKeyEvent keyEvent(QEvent::KeyPress, 0, Qt::NoModifier, ev->commitString());
        handleKeyEvent(&keyEvent);
        return;
    }
    m_preeditText = ev->preeditString();
    const QPoint& pt = m_view->cursorToScreenPosition();
    QRect rt = QRect(pt.x() * m_fontWidth,
                          pt.y() * (m_fontHeight+m_spaceLine + m_lineWidth),
                          m_fontWidth * m_preeditText.length(),
                          m_fontHeight+m_spaceLine + m_lineWidth);
    QRegion rgn(rt);
    rgn |= m_preeditRect;
    m_preeditRect = rt;
    //qDebug() << "inputMethod" << m_preeditText << ev->commitString() << m_preeditRect;
    update(rgn.boundingRect());
}

QVariant QKxTermItem::inputMethodQuery(Qt::InputMethodQuery query, const QVariant& v) const
{
    //qDebug() << "inputMethodQuery" << query << v;
    if(m_view && inputEnable()) {
        QPoint pt = m_view->cursorToScreenPosition();
        pt = QPoint(pt.x() * m_fontWidth, (pt.y()+1) * (m_fontHeight+m_spaceLine + m_lineWidth));
        if(query == Qt::ImEnabled) {
            return 1;
        }else if(query == Qt::ImMicroFocus) {
            return QRect(pt.x(), pt.y(), 1, 1);
        }else if(query == Qt::ImFont) {
            return m_font;
        }else if(query == Qt::ImHints) {
            Qt::InputMethodHints hints;
            hints |= Qt::ImhNoAutoUppercase;
            hints |= Qt::ImhPreferLatin;
            hints |= Qt::ImhNoPredictiveText;
            return int(hints);
        }
    }

    return QWidget::inputMethodQuery(query);
}

void QKxTermItem::showInputMethod(bool show)
{
    QInputMethod *im = QGuiApplication::inputMethod();
    if(im && !im->isVisible()){
        im->setVisible(show);
    }
}

bool QKxTermItem::event(QEvent *e)
{
    QEvent::Type type = e->type();
    switch (type) {
    case QEvent::TouchBegin:
        touchBeginEvent(reinterpret_cast<QTouchEvent*>(e));
        if(e->isAccepted()) {
            return true;
        }
        break;
    case QEvent::TouchUpdate:
        touchUpdateEvent(reinterpret_cast<QTouchEvent*>(e));
        if(e->isAccepted()) {
            return true;
        }
        break;
    case QEvent::TouchEnd:
        touchEndEvent(reinterpret_cast<QTouchEvent*>(e));
        if(e->isAccepted()) {
            return true;
        }
        break;
    case QEvent::TouchCancel:
        touchCancelEvent(reinterpret_cast<QTouchEvent*>(e));
        if(e->isAccepted()) {
            return true;
        }
        break;
    case QEvent::ScreenChangeInternal: {
        const bool handled = QWidget::event(e);
        scheduleDisplayRefresh();
        return handled;
    }
    case QEvent::Show:
    case QEvent::StyleChange: {
        const bool handled = QWidget::event(e);
        refreshDisplayMetrics(false);
        return handled;
    }
    default:
        break;
    }
    return QWidget::event(e);
}

bool QKxTermItem::eventFilter(QObject *obj, QEvent *ev)
{
    QEvent::Type type = ev->type();
    if(type == QEvent::Enter) {
        QLabel *label = qobject_cast<QLabel*>(obj);
        if(label) {
            resetTitlePosition(true);
        }
    }
    return QWidget::eventFilter(obj, ev);
}

void QKxTermItem::dragEnterEvent(QDragEnterEvent *event)
{
    event->setAccepted(event->source() == this);
}

void QKxTermItem::dragMoveEvent(QDragMoveEvent *event)
{
    qDebug() << "dragMoveEvent";
}

void QKxTermItem::dragLeaveEvent(QDragLeaveEvent *event)
{
    qDebug() << "dragLeaveEvent";
}

void QKxTermItem::dropEvent(QDropEvent *event)
{
    event->setAccepted(event->source() == this);
    event->setDropAction(Qt::LinkAction);
}

void QKxTermItem::touchBeginEvent(QTouchEvent *e)
{
    qDebug() << "touchBeginEvent" << (e->target() != nullptr ? e->target()->objectName() : "nullptr") << e->touchPoints();
    e->setAccepted(true);
    m_lineDragStart = m_scrollValue;
}

void QKxTermItem::touchUpdateEvent(QTouchEvent *e)
{
    qDebug() << "touchUpdateEvent" << (e->target() != nullptr ? e->target()->objectName() : "nullptr") << e->touchPoints();
    const QList<QTouchEvent::TouchPoint>& tps = e->touchPoints();
    if(tps.isEmpty()) {
        return;
    }
    QTouchEvent::TouchPoint tp = tps.first();
    QPointF delta = tp.lastPos() - tp.pos();
    qDebug() << "touchUpdateEvent" << delta;
    QPointF offset = tp.lastPos() - tp.startPos();
    {
        int lineToScroll = offset.y() / m_fontHeight;
        int vmax = m_view->historyLineCount();
        if(vmax) {
            int value = m_lineDragStart;
            value -= lineToScroll;
            if(value < 0) {
                value = 0;
            }else if(value > vmax) {
                value = vmax;
            }
            updateScrollValue(value);
        }
    }

    {
        int lineToScroll = delta.y() / m_fontHeight;
        int vmax = m_view->historyLineCount();
        if(vmax) {
            int value = m_scrollValue;
            value -= lineToScroll;
            if(value < 0) {
                value = 0;
            }else if(value > vmax) {
                value = vmax;
            }
            updateScrollValue(value);
        }
    }
}

void QKxTermItem::touchEndEvent(QTouchEvent *e)
{
    qDebug() << "touchEndEvent" << (e->target() != nullptr ? e->target()->objectName() : "nullptr") << e->touchPoints();
}

void QKxTermItem::touchCancelEvent(QTouchEvent *e)
{
    qDebug() << "touchCancelEvent" << (e->target() != nullptr ? e->target()->objectName() : "nullptr") << e->touchPoints();
}

void QKxTermItem::updateView(QKxTermItem::PaintFlag flags)
{
    m_flagPaints |= flags;
    m_ticker->setSingleShot(true);
    m_ticker->start(REPAINT_TIMEOUT1);
    if(!m_ticker2->isActive()) {
        m_ticker2->setSingleShot(true);
        m_ticker2->start(REPAINT_TIMEOUT2);
    }

    if(flags & PF_FullScreen) {
        m_updateFullLast = QDateTime::currentMSecsSinceEpoch();
    }
}

void QKxTermItem::updateScrollValue(int val)
{
    int vmax = m_view->historyLineCount();
    if(val < 0) {
        val = 0;
    }
    if(val > vmax) {
        val = vmax;
    }
    if(val != m_scrollValue || vmax != m_scrollMaxValue) {
        m_scrollValue = val;
        m_scrollMaxValue = vmax;
        m_autoScrollToEnd = qAbs(vmax - val) < 3;
        updateView(PF_Scroll);
#ifdef MOBILE
        int total = m_view->lineCount();
        qreal sz = qreal(m_rows) / qreal(total);
        qreal pos = qreal(m_scrollValue) / qreal(total);
        emit scrollValueChanged(sz, pos);
#else
        emit scrollValueChanged(vmax, m_scrollValue);
#endif
    }
}

void QKxTermItem::updateFontInfo()
{
    // Measure cell width from the regular font (NOT bold) so fonts with synthetic bold
    // (e.g. Lucida Console, NSimSun/SimHei, Cascadia Light, MS Gothic, Fixedsys) do not
    // inflate m_fontWidth by +1px per column and cause cumulative cursor misalignment.
    QFontMetrics fmReg(m_font, this);
    QFontMetricsF fmRegF(m_font, this);
    const QString repStr = QLatin1String(REPCHAR);
    const qreal avgW = repStr.isEmpty() ? 8.0 : (fmRegF.horizontalAdvance(repStr) / qreal(repStr.length()));
    int w = qMax(1, qRound(avgW));

    // Measure height/lineWidth with bold+decorations included so bold or underlined glyphs are never clipped.
    QFont ftBold = m_font;
    ftBold.setUnderline(true);
    ftBold.setOverline(true);
    ftBold.setBold(true);
    QFontMetrics fmBold(ftBold, this);
    int h = qMax(1, qMax(fmReg.height(), fmBold.height()));
    int n = qMax(fmReg.lineWidth(), fmBold.lineWidth());

    // Determine per style (regular/bold/italic/bold+italic) whether batched ASCII drawText
    // matches the exact column grid m_fontWidth. Any style that deviates (proportional fonts,
    // synthetic-bold fonts, fractional advances, or width-altering ligatures) automatically
    // uses grid-locked per-cell rendering in drawLine() so text and cursor never drift.
    auto checkAsciiUniform = [&](bool bold, bool italic) -> bool {
        QFont testFt = m_font;
        testFt.setBold(bold);
        testFt.setItalic(italic);
        QFontMetricsF fm(testFt, this);
        const qreal target = qreal(w);
        for(int ch = 0x20; ch <= 0x7E; ++ch) {
            if(qAbs(fm.horizontalAdvance(QChar(ch)) - target) > 0.05) {
                return false;
            }
        }
        static const QString ligProbe = QStringLiteral("-> != === >= <= fi fl WiM");
        if(qAbs(fm.horizontalAdvance(ligProbe) - target * qreal(ligProbe.length())) > 0.15) {
            return false;
        }
        return true;
    };
    m_asciiUniform[0] = checkAsciiUniform(false, false);
    m_asciiUniform[1] = checkAsciiUniform(true, false);
    m_asciiUniform[2] = checkAsciiUniform(false, true);
    m_asciiUniform[3] = checkAsciiUniform(true, true);

    m_fontWidth = w;
    m_fontHeight = h;
    m_lineWidth = n; // the width of the underline and strikeout lines, adjusted for the point size of the font.
    m_lastDpiX = logicalDpiX();
    m_lastDpiY = logicalDpiY();
    m_lastDpr = devicePixelRatioF();
    m_glyphWidthCache.clear();
    m_cursorRect = QRect();
    m_cursorRectLast = QRect();
}

bool QKxTermItem::displayMetricsChanged() const
{
    return logicalDpiX() != m_lastDpiX || logicalDpiY() != m_lastDpiY
        || !qFuzzyCompare(devicePixelRatioF(), m_lastDpr);
}

void QKxTermItem::scheduleDisplayRefresh()
{
    if(m_dpiRefreshPending) {
        return;
    }
    m_dpiRefreshPending = true;
    QTimer::singleShot(0, this, [this]() {
        m_dpiRefreshPending = false;
        refreshDisplayMetrics(true);
    });
}

void QKxTermItem::refreshDisplayMetrics(bool force)
{
    if(!force && !displayMetricsChanged()) {
        // A hidden pane can already have the new font metrics but still use its old grid.
        if(m_termSizeDeferred && isVisible()) {
            applyTermSize(false);
        }
        return;
    }
    updateFontInfo();
    if(m_vte) {
        m_vte->setFont(m_font);
    }
    applyTermSize(false);
    if(m_title) {
        if(QStyle *st = m_title->style()) {
            st->unpolish(m_title);
            st->polish(m_title);
        }
        m_title->updateGeometry();
        resetTitlePosition(false);
    }
    updateView(PF_FullScreen);
}

void QKxTermItem::updateTermSize()
{
    // Explicit resyncs (e.g. after a terminal screen switch) must still reach the PTY.
    applyTermSize(true);
}

void QKxTermItem::applyTermSize(bool forceNotify)
{
    const int lineHeight = cellHeight();
    const int charWidth = cellWidth();
    if(lineHeight <= 0 || charWidth <= 0 || width() <= 0 || height() <= 0
       || (!isVisible() && (width() < charWidth * 30 || height() < lineHeight * 6))) {
        m_termSizeDeferred = true;
        return;
    }
    m_termSizeDeferred = false;
    const int newRows = qMax(2, height() / lineHeight);
    const int newCols = qMax(10, width() / charWidth);
    if(!forceNotify && newRows == m_rows && newCols == m_columns) {
        return;
    }
    int oldHistory = m_view->historyLineCount();
    bool wasAtBottom = m_autoScrollToEnd || m_scrollValue < 0 || m_scrollValue >= oldHistory;
    m_rows = newRows;
    m_columns = newCols;
    updateTermSize(m_rows, m_columns);
    int newHistory = m_view->historyLineCount();
    int targetScroll = wasAtBottom ? newHistory : qBound(0, m_scrollValue + (newHistory - oldHistory), newHistory);
    updateScrollValue(targetScroll);
    emit termSizeChanged(m_rows, m_columns);
    updateView(PF_FullScreen);
}

void QKxTermItem::updateImage()
{
    bool reverse;
    QList<TermLine> image = m_view->viewport(m_scrollValue, m_rows, m_columns, &reverse, m_selectMode);
    if(m_outputHighlightEnabled && m_vte && !m_vte->isAltScreen()) {
        const QColor effectiveBg = reverse
            ? (m_colorSchema ? m_colorSchema->foreground() : m_backgroundColor)
            : (m_colorSchema ? m_colorSchema->background() : m_backgroundColor);
        const bool darkBg = effectiveBg.lightness() < 128;
        QKxOutputHighlighter::sharedInstance().highlightImage(image, darkBg);
    }
    if(m_screenReverse != reverse) {
        m_screenReverse = reverse;
        update(QRect(0, 0, int(width()), int(height())));
        if(m_colorSchema) {
            setBackgroundColor(reverse ? m_colorSchema->foreground() : m_colorSchema->background());
        }
    }
    if(m_flagPaints.testFlag(PF_FullScreen) || m_flagPaints.testFlag(PF_Scroll)) {
        update(QRect(0, 0, int(width()), int(height())));
    }else {
        int row = qMax(image.length(), m_image.length());
        QRegion clip;
        for(int r = 0; r < row; r++) {
            if(image.length() <= r) {
                image.append(TermLine());
            }
            if(m_image.length() <= r) {
                m_image.append(TermLine());
            }
            TermLine& src = image[r];
            TermLine& dst = m_image[r];
            int col = qMax(src.cs.length(), dst.cs.length());
            if(src.cs.length() < col) {
                src.cs.resize(col);
            }
            if(dst.cs.length() < col) {
                dst.cs.resize(col);
            }
            if(src.xcur >= 0) {
                const TermChar& c = src.cs.at(src.xcur);
                QRect rt(src.xcur * m_fontWidth, r * (m_fontHeight + m_spaceLine + m_lineWidth), m_fontWidth * c.count, m_fontHeight + m_spaceLine + m_lineWidth);
                clip |= rt.adjusted(-2, -2, 2, 2);
            }
            if(dst.xcur >= 0) {
                const TermChar& c = dst.cs.at(dst.xcur);
                QRect rt(dst.xcur * m_fontWidth, r * (m_fontHeight + m_spaceLine + m_lineWidth), m_fontWidth * c.count, m_fontHeight + m_spaceLine + m_lineWidth);
                clip |= rt.adjusted(-2, -2, 2, 2);
            }
            int y = r * (m_fontHeight + m_spaceLine + m_lineWidth);
            int c = 0;
            int cnt = 0;
            while(c < col) {
                TermChar& s = src.cs[c];
                TermChar& d = dst.cs[c];
                if(s.equal(d)) {
                    cnt += s.count;
                    c++;
                    continue;
                }
                int x = cnt * m_fontWidth;
                cnt += s.count;
                c++;
                while(c < col) {
                    TermChar& s = src.cs[c];
                    TermChar& d = dst.cs[c];
                    if(s.equal(d)) {
                        break;
                    }
                    cnt += s.count;
                    c++;
                }
                int x2 = cnt * m_fontWidth;
                QRect rt(x, y, x2 - x,  m_fontHeight + m_spaceLine + m_lineWidth);
                clip |= rt;
            }
        }
        if(clip.rectCount() == 0) {
            return;
        }
        //qDebug() << "updateClip" << rts;
        update(clip);
    }
    m_cursorReverse = true;
    m_image = image;
}

void QKxTermItem::drawLine(QPainter *p, int row,  const TermLine &line)
{
    if(line.cs.isEmpty() || line.t == TS_BottomHalf) {
        return;
    }
    int col = 0;
    int y = row * (m_fontHeight + m_spaceLine + m_lineWidth);
    QTransform textScale;
    if (line.t == TS_TopHalf) {
        textScale.scale(2,2);
    }else if (line.t == TS_DoubleWidth) {
        textScale.scale(2,1);
    }
    p->setWorldTransform(textScale, true);

    if(line.xcur >= 0) {
        int i = row + 1 - 1;
    }

    QVector<TermChar>::const_iterator iter = line.cs.begin();
    while(iter != line.cs.end()){
        QString out;
        int x = col * m_fontWidth;
        TermAttributes attr = iter->attr;
        bool graphic = iter->graphic;
        int cnt = iter->count;
        if(cnt <= 0) {
            iter++;
            continue;
        }
        char32_t singleCodepoint = iter->c;
        bool hasExtra = !iter->extra.isEmpty();
        bool isAsciiRun = (iter->c >= 0x20 && iter->c <= 0x7E && cnt == 1 && !hasExtra);
        iter->appendTo(out);
        bool bCursor = false;
        if(col == line.xcur && !m_readOnly) {
            iter++;
            bCursor = true;
        }else if(isAsciiRun){
            for(iter++; iter != line.cs.end(); iter++){
                if(!attr.equal(iter->attr) || iter->count != 1 || graphic != iter->graphic
                   || col + cnt == line.xcur || iter->c < 0x20 || iter->c > 0x7E || !iter->extra.isEmpty()) {
                    break;
                }
                iter->appendTo(out);
                cnt += iter->count;
            }
        }else{
            iter++;
        }
        col += cnt;
        //wchar_t c = out.at(out.length() - 1).unicode();
        if(!m_vte->appMode() && isAsciiRun){
            const unsigned int keepSpaceMask = TermAttributes::AF_Reverse
                                             | TermAttributes::AF_Underline
                                             | TermAttributes::AF_Strike
                                             | TermAttributes::AF_Overline;
            if(!(attr.flags & keepSpaceMask) && !bCursor && attr.bg.isDefault() && attr.fg.isDefault()) {
                for(int i = 0; i < out.length(); i++) {
                    if(out.at(i) != QChar(32)) {
                        out.remove(0, i);
                        cnt -= i;
                        x += m_fontWidth * i;
                        break;
                    }
                }
                for(int i = out.length() - 1; i > 0; i--) {
                    if(out.at(i) != QChar(32)) {
                        int n = out.length();
                        out.resize(i+1);
                        cnt -= n - i - 1;
                        break;
                    }
                }
                if(cnt == 0) {
                    continue;
                }
            }
        }

        if(m_colorSchema == nullptr) {
            return;
        }
        QColor bg = m_colorSchema->bg(attr.bg);
        QColor fg = bCursor ? m_colorSchema->cursor() : m_colorSchema->fg(attr.fg);
        if(m_screenReverse) {
            qSwap(bg, fg);
            qSwap(attr.bg, attr.fg);
        }

        bool reverse = attr.flags & TermAttributes::AF_Reverse;
        bool colorful = attr.bg.isColorful();

        const int cellH = m_fontHeight + m_spaceLine + m_lineWidth;
        QRect rt(x, y, m_fontWidth * cnt, m_fontHeight);
        QRect brt(x, y, m_fontWidth * cnt, cellH);
        rt.moveTopLeft(textScale.inverted().map(rt.topLeft()));

        if (reverse) {
            qSwap(bg, fg);
            colorful = attr.fg.isColorful();
        }
        if(m_highContrast && colorful) {
            fg = m_colorSchema->pretty(bg);
        }
        if(attr.flags & TermAttributes::AF_HalfBright) {
            fg = QColor((fg.red() * 6 + bg.red() * 4) / 10,
                        (fg.green() * 6 + bg.green() * 4) / 10,
                        (fg.blue() * 6 + bg.blue() * 4) / 10,
                        fg.alpha());
        }
        if(bCursor) {
            if(m_cursorType != CT_Block) {
                p->fillRect(brt, bg);
            }
        }else{
            if(bg != m_backgroundColor) {
                p->fillRect(brt, bg);
            }
        }
        if(bCursor) {
            drawCursor(p, brt, bg, fg, reverse);
        }
        QFont ft = m_font;        
        if(attr.flags & TermAttributes::AF_Invisible) {
            continue;
        }
        if(attr.flags & TermAttributes::AF_Blink) {
            m_blinkRects.append(rt.adjusted(-2, -2, 2, 2));
            if(!m_blinkShow) {
                continue;
            }
        }
        if(attr.flags & TermAttributes::AF_Bold) {
            ft.setBold(true);
        }
        if(attr.flags & TermAttributes::AF_Underline){
            ft.setUnderline(true);
        }
        // don't support italic for italic width not equal to regular width.
        if(attr.flags & TermAttributes::AF_Italic) {
            ft.setItalic(true);
        }
        if(attr.flags & TermAttributes::AF_Overline) {
            ft.setOverline(true);
        }
        if(attr.flags & TermAttributes::AF_Strike) {
            ft.setStrikeOut(true);
        }
        p->setFont(ft);
        if(bCursor) {
            p->setPen(reverse ? bg : fg);
        }else{
            p->setPen(fg);
        }

        const int styleIdx = ((attr.flags & TermAttributes::AF_Bold) ? 1 : 0)
                           | ((attr.flags & TermAttributes::AF_Italic) ? 2 : 0);
        if(!isAsciiRun && !hasExtra && cnt == 1
           && singleCodepoint >= 0x2500 && singleCodepoint <= 0x259F) {
            const QColor glyphColor = bCursor ? (reverse ? bg : fg) : fg;
            if(QKxBoxDrawing::drawBoxOrBlockGlyph(p, singleCodepoint, brt, glyphColor, m_lineWidth)) {
                continue;
            }
        }
        if(!isAsciiRun && !out.isEmpty()) {
            qreal glyphW = 0.0;
            if(!hasExtra) {
                quint64 cacheKey = (quint64(styleIdx) << 32) | quint64(singleCodepoint);
                auto itW = m_glyphWidthCache.constFind(cacheKey);
                if(itW != m_glyphWidthCache.constEnd()) {
                    glyphW = itW.value();
                }else{
                    QFontMetricsF fm(ft, this);
                    glyphW = fm.horizontalAdvance(out);
                    if(m_glyphWidthCache.size() > 8192) {
                        m_glyphWidthCache.clear();
                    }
                    m_glyphWidthCache.insert(cacheKey, glyphW);
                }
            }else{
                QFontMetricsF fm(ft, this);
                glyphW = fm.horizontalAdvance(out);
            }
            qreal targetW = qreal(m_fontWidth * cnt);
            if(glyphW > targetW + 0.5 && targetW > 0.0) {
                p->save();
                p->translate(rt.left(), 0);
                p->scale(targetW / glyphW, 1.0);
                QRect scaledRt(0, rt.top(), qCeil(glyphW) + 2, rt.height());
                p->drawText(scaledRt, TEXT_DRAW_FLAGS, LTR_OVERRIDE_CHAR + out);
                p->restore();
            }else{
                p->drawText(rt, TEXT_DRAW_FLAGS, LTR_OVERRIDE_CHAR + out);
            }
        }else if(isAsciiRun && !m_asciiUniform[styleIdx] && !out.isEmpty()) {
            // Grid-locked per-cell rendering for non-uniform styles (proportional fonts,
            // synthetic-bold fonts, fractional advances, or width-altering ligatures).
            const unsigned int decoMask = TermAttributes::AF_Underline
                                        | TermAttributes::AF_Strike
                                        | TermAttributes::AF_Overline;
            const bool hasDeco = (attr.flags & decoMask) != 0;
            const qreal targetW = qreal(m_fontWidth);
            for(int i = 0; i < out.length(); ++i) {
                const QChar ch = out.at(i);
                if(ch == QLatin1Char(' ') && !hasDeco) {
                    continue;
                }
                const QRect cellRt(rt.left() + i * m_fontWidth, rt.top(), m_fontWidth, rt.height());
                const quint64 cacheKey = (quint64(styleIdx) << 32) | quint64(ch.unicode());
                qreal glyphW = 0.0;
                auto itW = m_glyphWidthCache.constFind(cacheKey);
                if(itW != m_glyphWidthCache.constEnd()) {
                    glyphW = itW.value();
                }else{
                    QFontMetricsF fm(ft, this);
                    glyphW = fm.horizontalAdvance(ch);
                    if(m_glyphWidthCache.size() > 8192) {
                        m_glyphWidthCache.clear();
                    }
                    m_glyphWidthCache.insert(cacheKey, glyphW);
                }
                const QString glyphText = QString(LTR_OVERRIDE_CHAR) + ch;
                if(glyphW > targetW + 0.5 && targetW > 0.0) {
                    p->save();
                    p->translate(cellRt.left(), 0);
                    p->scale(targetW / glyphW, 1.0);
                    QRect scaledRt(0, cellRt.top(), qCeil(glyphW) + 2, cellRt.height());
                    p->drawText(scaledRt, TEXT_DRAW_FLAGS, glyphText);
                    p->restore();
                }else{
                    const int xOff = (glyphW < targetW - 1.0) ? qRound((targetW - glyphW) * 0.5) : 0;
                    p->drawText(cellRt.translated(xOff, 0), TEXT_DRAW_FLAGS, glyphText);
                }
            }
        }else{
            p->drawText(rt, TEXT_DRAW_FLAGS, LTR_OVERRIDE_CHAR + out);
        }
    }
    p->setWorldTransform(textScale.inverted(), true);
}

void QKxTermItem::drawCursor(QPainter *p, const QRect &rt, const QColor &bg, const QColor &fg, bool &inverse)
{
    //qDebug() << "drawCursor" << m_focus;
    bool showCursor = false;
    m_cursorRect = rt.adjusted(-2, -2, 2, 2);
    if(m_cursorRectLast != m_cursorRect) {
        showCursor = true;
        m_cursorLeftReverse = BLINK_MAX_COUNT;
    }else{
        showCursor = m_cursorReverse;
    }
    if(m_cursorLeftReverse > (BLINK_MAX_COUNT - 3)) {
        showCursor = true;
        m_cursorLeftReverse--;
    }
    m_cursorRectLast = m_cursorRect;
    if(m_cursorType == CT_Block) {
        if(m_focus || m_blinkAlway) {
            p->fillRect(rt, showCursor ? fg : bg);
            inverse = showCursor;
        }else{
            p->fillRect(rt, bg);
            p->setPen(fg);
            p->drawRect(rt);
            inverse = false;
        }
    }else if(m_cursorType == CT_Underline) {
        inverse = false;
        p->fillRect(rt, bg);
        if(showCursor){
            QPen pen = p->pen();
            pen.setWidth(2);
            pen.setColor(fg);
            p->setPen(pen);
            p->drawLine(rt.bottomLeft(), rt.bottomRight());
        }
    }else if(m_cursorType == CT_IBeam) {
        inverse = false;
        p->fillRect(rt, bg);
        if(showCursor){
            QPen pen = p->pen();
            pen.setWidth(2);
            pen.setColor(fg);
            p->setPen(pen);
            p->drawLine(rt.topLeft(), rt.bottomLeft());
        }
    }
}

void QKxTermItem::handleKeyEvent(QKeyEvent *ev)
{
    unsigned int states = m_vte->states();
    QKxKeyTranslator::VTModes vtmode;
    vtmode |= states & TF_DECANM ? QKxKeyTranslator::VM_ANSI_YES : QKxKeyTranslator::VM_ANSI_NO;
    vtmode |= states & TF_LNM ? QKxKeyTranslator::VM_NEWLINE_YES : QKxKeyTranslator::VM_NEWLINE_NO;
    vtmode |= states & TF_DECCKM ? QKxKeyTranslator::VM_APPCUKEY_YES : QKxKeyTranslator::VM_APPCUKEY_NO;
    vtmode |= states & TF_SCREEN ? QKxKeyTranslator::VM_APPSCREEN_YES : QKxKeyTranslator::VM_APPSCREEN_NO;
    vtmode |= states & TF_DECKPAM ? QKxKeyTranslator::VM_APPKEYPAD_YES : QKxKeyTranslator::VM_APPKEYPAD_NO;
    int key = ev->key();
    Qt::KeyboardModifiers modifiers = ev->modifiers();
    Qt::KeyboardModifiers cleanMod = modifiers & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    if(isPacedPasteActive()) {
        if(key == Qt::Key_Escape && cleanMod == Qt::NoModifier) {
            cancelPacedPaste();
            return;
        }
        if(key == Qt::Key_C && cleanMod == Qt::ControlModifier) {
            cancelPacedPaste();
        }
    }
    int normKey = (key == Qt::Key_Backtab) ? Qt::Key_Tab : key;
    if(key == Qt::Key_Backtab) {
        cleanMod |= Qt::ShiftModifier;
    }
    int pressedCombo = normKey | static_cast<int>(cleanMod);
    if((!m_pasteShortcut.isEmpty() && pressedCombo == m_pasteShortcut[0])
       || (key == Qt::Key_Insert && cleanMod == Qt::ShiftModifier)) {
        tryToPaste();
        return;
    }
    if(key == Qt::Key_Insert && cleanMod == Qt::ControlModifier) {
        tryToCopy();
        return;
    }
    if(!m_copyShortcut.isEmpty() && pressedCombo == m_copyShortcut[0]) {
        if(m_copyShortcut == QKeySequence(Qt::CTRL | Qt::Key_C)) {
            if(!selectedText().isEmpty()) {
                m_ctrlCConsumedForCopy = true;
                tryToCopy();
                clearSelection();
                return;
            }
            m_ctrlCConsumedForCopy = false;
        }else{
            tryToCopy();
            return;
        }
    }

    QByteArray enhancedBuf;
    if(encodeEnhancedKeyEvent(ev, false, enhancedBuf) && !enhancedBuf.isEmpty()) {
        handleSendData(enhancedBuf);
        return;
    }

    QByteArray buf;
    QKxKeyTranslator::EOperation op = QKxKeyTranslator::ENotDefined;
    if(m_keyTranslator) {
        m_keyTranslator->match(key, modifiers, vtmode, op, buf);
    }

    if(op == QKxKeyTranslator::ENotDefined) {
        if(key == Qt::Key_Backspace && m_backspaceMode != EBM_Keytab) {
            if(cleanMod == Qt::NoModifier || cleanMod == Qt::AltModifier) {
                if(m_backspaceMode == EBM_AsciiDel) {
                    buf = QByteArray("\x7f", 1);
                }else if(m_backspaceMode == EBM_AsciiBs) {
                    buf = QByteArray("\x08", 1);
                }else if(m_backspaceMode == EBM_Vt220Delete) {
                    buf = QByteArray("\033[3~");
                }
                if(cleanMod == Qt::AltModifier && !buf.isEmpty()) {
                    buf.prepend('\033');
                }
            }else if(cleanMod == Qt::ControlModifier) {
                if(m_backspaceMode == EBM_AsciiBs) {
                    buf = QByteArray("\x7f", 1);
                }else if(m_backspaceMode == EBM_AsciiDel) {
                    buf = QByteArray("\x08", 1);
                }
            }
        }else if(key == Qt::Key_Delete && m_deleteMode != EDM_Keytab) {
            if(cleanMod == Qt::NoModifier) {
                if(m_deleteMode == EDM_Vt220) {
                    buf = QByteArray("\033[3~");
                }else if(m_deleteMode == EDM_AsciiDel) {
                    buf = QByteArray("\x7f", 1);
                }else if(m_deleteMode == EDM_AsciiBs) {
                    buf = QByteArray("\x08", 1);
                }
            }
        }
    }

    // operation first.
    if(op == QKxKeyTranslator::ECopy) {
        tryToCopy();
    }else if(op == QKxKeyTranslator::EPaste) {
        tryToPaste();
    }else if(op == QKxKeyTranslator::EFind){
        tryToShowFindTool();
    }else if(op == QKxKeyTranslator::EScrollLineUp) {
        scrollLine(-3);
    }else if(op == QKxKeyTranslator::EScrollPageUp) {
        scrollPage(-1);
    }else if(op == QKxKeyTranslator::EScrollUpToTop) {
        scrollToTop();
    }else if(op == QKxKeyTranslator::EScrollLineDown) {
        scrollLine(3);
    }else if(op == QKxKeyTranslator::EScrollPageDown) {
        scrollPage(1);
    }else if(op == QKxKeyTranslator::EScrollDownToBottom) {
        scrollToBottom();
    }else if(op == QKxKeyTranslator::ESelectLineUp) {
        if(m_selectStart == QPoint(-1,-1)) {
            TermCursor tc = m_view->cursor();
            m_selectStart = m_selectEnd = QPoint(tc.x, tc.y + m_scrollValue);
        }
        int y = m_selectEnd.y() - 1;
        m_selectEnd.setY(y > 0 ? y : 0);
        qDebug() << "start:" << m_selectStart << "end:" << m_selectEnd;
        m_view->setSelection(m_selectStart, m_selectEnd);
    }else if(op == QKxKeyTranslator::ESelectLineDown) {
        if(m_selectStart == QPoint(-1,-1)) {
            TermCursor tc = m_view->cursor();
            m_selectStart = m_selectEnd = QPoint(tc.x, tc.y + m_scrollValue);
        }
        int y = m_selectEnd.y() + 1;
        m_selectEnd.setY(y >= m_view->lineCount() ? m_view->lineCount() - 1 : y);
        qDebug() << "start:" << m_selectStart << "end:" << m_selectEnd;
        m_view->setSelection(m_selectStart, m_selectEnd);
    }else if(op == QKxKeyTranslator::ESelectLineLeft) {
        if(m_selectStart == QPoint(-1,-1)) {
            TermCursor tc = m_view->cursor();
            m_selectStart = m_selectEnd = QPoint(tc.x, tc.y + m_scrollValue);
        }
        int x = m_selectEnd.x() - 1;
        m_selectEnd.setX(x > 0 ? x : 0);
        qDebug() << "start:" << m_selectStart << "end:" << m_selectEnd;
        m_view->setSelection(m_selectStart, m_selectEnd);
    }else if(op == QKxKeyTranslator::ESelectLineRight) {
        if(m_selectStart == QPoint(-1,-1)) {
            TermCursor tc = m_view->cursor();
            m_selectStart = m_selectEnd = QPoint(tc.x, tc.y + m_scrollValue);
        }
        int x = m_selectEnd.x() + 1;
        m_selectEnd.setX(x >= m_columns ? m_columns - 1 : x);
        qDebug() << "start:" << m_selectStart << "end:" << m_selectEnd;
        m_view->setSelection(m_selectStart, m_selectEnd);
    }else if(op == QKxKeyTranslator::ESelectLineHome) {
        if(m_selectStart == QPoint(-1,-1)) {
            TermCursor tc = m_view->cursor();
            m_selectStart = m_selectEnd = QPoint(tc.x, tc.y + m_scrollValue);
        }
        m_selectEnd.setX(0);
        qDebug() << "start:" << m_selectStart << "end:" << m_selectEnd;
        m_view->setSelection(m_selectStart, m_selectEnd);
    }else if(op == QKxKeyTranslator::ESelectLineEnd) {
        if(m_selectStart == QPoint(-1,-1)) {
            TermCursor tc = m_view->cursor();
            m_selectStart = m_selectEnd = QPoint(tc.x, tc.y + m_scrollValue);
        }
        m_selectEnd.setX(m_columns-1);
        qDebug() << "start:" << m_selectStart << "end:" << m_selectEnd;
        m_view->setSelection(m_selectStart, m_selectEnd);
    }else if(op == QKxKeyTranslator::ESelectAll) {
        selectAll();
    }else if(!buf.isEmpty()) {
        char tmp[100];
        sprintf(tmp, "0x%x", ev->key());
        qDebug() << "from match:" << tmp  << "buf:" << buf << "text:" << ev->text();
        handleSendData(buf);
    }else{
        if(ev->key() >= 0x40 && ev->key() < 0x5f && (ev->modifiers() & Qt::ControlModifier)) {
            buf.append(ev->key() & 0x1f);
        }else if(ev->key() == Qt::Key_Tab) {
            buf.append(0x09);
        }else if(ev->key() == Qt::Key_PageUp) {
            buf.append("\033[5~");
        }else if(ev->key() == Qt::Key_PageDown) {
            buf.append("\033[6~");
        }else {
            QTextCodec *m_codec = m_vte->getTextCodec();
            QByteArray tmp = m_codec->fromUnicode(ev->text());            
            buf.append(tmp);
        }
        if(!buf.isEmpty()) {
            char str[100];
            sprintf(str, "0x%x", ev->key());
            qDebug() << "keyPressEvent key:" << str << " UnicodeText:" << ev->text() << " RemoteText:" << buf;
            handleSendData(buf);
        }
    }
}

bool QKxTermItem::encodeEnhancedKeyEvent(QKeyEvent *ev, bool isRelease, QByteArray &out) const
{
    if(m_vte == nullptr || ev == nullptr) {
        return false;
    }
    const unsigned int kflags = m_vte->kittyKeyboardFlags();
    const int mokLevel = m_vte->modifyOtherKeysLevel();
    if(kflags == 0 && mokLevel < 2) {
        return false;
    }

    int key = ev->key();
    Qt::KeyboardModifiers cleanMod = ev->modifiers() & (Qt::ShiftModifier | Qt::AltModifier | Qt::ControlModifier | Qt::MetaModifier);
    if(key == Qt::Key_Backtab) {
        key = Qt::Key_Tab;
        cleanMod |= Qt::ShiftModifier;
    }

    if(key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt
       || key == Qt::Key_Meta || key == Qt::Key_AltGr || key == Qt::Key_CapsLock
       || key == Qt::Key_NumLock || key == Qt::Key_ScrollLock || key == Qt::Key_Super_L
       || key == Qt::Key_Super_R || key == Qt::Key_Hyper_L || key == Qt::Key_Hyper_R) {
        return false;
    }

    int modBits = 0;
    if(cleanMod & Qt::ShiftModifier)   modBits |= 1;
    if(cleanMod & Qt::AltModifier)     modBits |= 2;
    if(cleanMod & Qt::ControlModifier) modBits |= 4;
    if(cleanMod & Qt::MetaModifier)    modBits |= 8;
    const int modParam = 1 + modBits;
    const bool hasNonShiftMod = (cleanMod & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) != 0;

    auto unshiftAscii = [](int k) -> int {
        switch(k) {
        case '!': return '1';
        case '@': return '2';
        case '#': return '3';
        case '$': return '4';
        case '%': return '5';
        case '^': return '6';
        case '&': return '7';
        case '*': return '8';
        case '(': return '9';
        case ')': return '0';
        case '_': return '-';
        case '+': return '=';
        case '{': return '[';
        case '}': return ']';
        case '|': return '\\';
        case ':': return ';';
        case '"': return '\'';
        case '<': return ',';
        case '>': return '.';
        case '?': return '/';
        case '~': return '`';
        default: return k;
        }
    };

    int baseCp = 0;
    int shiftedCp = 0;
    bool encode = false;

    const bool reportAll = (kflags & 8) != 0;
    if(key == Qt::Key_Escape) {
        baseCp = 27;
        encode = (kflags != 0) || (modBits != 0);
    }else if(key == Qt::Key_Return || key == Qt::Key_Enter) {
        baseCp = 13;
        encode = (modBits != 0) || reportAll;
    }else if(key == Qt::Key_Tab) {
        baseCp = 9;
        encode = (kflags != 0) ? ((modBits != 0) || reportAll) : hasNonShiftMod;
    }else if(key == Qt::Key_Backspace) {
        baseCp = 127;
        encode = (modBits != 0) || reportAll;
    }else if(key == Qt::Key_Space) {
        baseCp = 32;
        encode = (kflags != 0) ? ((modBits != 0) || reportAll) : hasNonShiftMod;
    }else if(key >= Qt::Key_A && key <= Qt::Key_Z) {
        baseCp = key + 32;
        if(cleanMod & Qt::ShiftModifier) {
            shiftedCp = key;
        }
        encode = (kflags != 0) ? (hasNonShiftMod || reportAll)
                               : ((cleanMod & Qt::ControlModifier) && (cleanMod & (Qt::ShiftModifier | Qt::AltModifier)));
    }else if(key >= 0x21 && key <= 0x7E) {
        if(cleanMod & Qt::ShiftModifier) {
            int unshifted = unshiftAscii(key);
            if(unshifted != key) {
                baseCp = unshifted;
                shiftedCp = key;
            }else{
                baseCp = key;
            }
        }else{
            baseCp = key;
        }
        encode = (kflags != 0) ? (hasNonShiftMod || reportAll)
                               : ((cleanMod & Qt::ControlModifier) && (cleanMod & (Qt::ShiftModifier | Qt::AltModifier)));
    }

    if(!encode || baseCp <= 0) {
        return false;
    }

    if(kflags != 0) {
        const bool reportEvents = (kflags & 2) != 0;
        if(isRelease && !reportEvents) {
            return false;
        }
        int eventType = 1;
        if(isRelease) {
            eventType = 3;
        }else if(reportEvents && ev->isAutoRepeat()) {
            eventType = 2;
        }

        QString keyPart = QString::number(baseCp);
        if((kflags & 4) != 0 && shiftedCp > 0 && shiftedCp != baseCp) {
            keyPart += QLatin1Char(':') + QString::number(shiftedCp);
        }

        QString textPart;
        if((kflags & 16) != 0 && !isRelease && !hasNonShiftMod) {
            const QVector<uint> ucs4 = ev->text().toUcs4();
            QStringList cps;
            for(int i = 0; i < ucs4.size(); ++i) {
                uint cp = ucs4.at(i);
                if(cp >= 0x20 && cp != 0x7F) {
                    cps.append(QString::number(cp));
                }
            }
            if(!cps.isEmpty()) {
                textPart = QLatin1Char(';') + cps.join(QLatin1Char(':'));
            }
        }

        QString modPart;
        if(eventType > 1) {
            modPart = QString::number(modParam) + QLatin1Char(':') + QString::number(eventType);
        }else if(modParam > 1 || !textPart.isEmpty()) {
            modPart = QString::number(modParam);
        }

        QString seq = QStringLiteral("\x1b[") + keyPart;
        if(!modPart.isEmpty()) {
            seq += QLatin1Char(';') + modPart;
        }
        seq += textPart + QLatin1Char('u');
        out = seq.toLatin1();
        return true;
    }

    // xterm modifyOtherKeys level 2 fallback (press only)
    if(isRelease || modBits == 0) {
        return false;
    }
    int mokCp = (shiftedCp > 0) ? shiftedCp : baseCp;
    out = QStringLiteral("\x1b[27;%1;%2~").arg(modParam).arg(mokCp).toLatin1();
    return true;
}

void QKxTermItem::handleSendData(const QByteArray &buf)
{
    if(m_readOnly) {
        return;
    }
    emit sendData(buf);
}

void QKxTermItem::scroll(int yoffset)
{
    int lineToScroll = yoffset / m_fontHeight;
    int vmax = m_view->historyLineCount();
    if(vmax > 0) {
        int value = m_scrollValue;
        value += lineToScroll;
        if(value < 0) {
            value = 0;
        }else if(value > vmax) {
            value = vmax;
        }
        updateScrollValue(value);
    }else {
        int key = yoffset > 0 ? Qt::Key_Up : Qt::Key_Down;
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        for (int i=0; i < qAbs(lineToScroll);i++) {
            handleKeyEvent(&event);
        }
    }
}

void QKxTermItem::scrollLine(int lineToScroll)
{
    int vmax = m_view->historyLineCount();
    if(vmax > 0) {
        int value = m_scrollValue;
        value += lineToScroll;
        if(value < 0) {
            value = 0;
        }else if(value > vmax) {
            value = vmax;
        }
        updateScrollValue(value);
    }else{
        int key = lineToScroll > 0 ? Qt::Key_Up : Qt::Key_Down;
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        for (int i=0; i < qAbs(lineToScroll);i++) {
            handleKeyEvent(&event);
        }
    }
}

void QKxTermItem::scrollPage(int n)
{
    int line = n > 0 ? (n*m_rows - 1) : (n*m_rows + 1);
    scrollLine(line);
}

void QKxTermItem::scrollToTop()
{
    updateScrollValue(0);
}

void QKxTermItem::scrollToBottom()
{
    int vmax = m_view->historyLineCount();
    updateScrollValue(vmax);
}

bool QKxTermItem::isLineVisible(int y)
{
    if(y < m_scrollValue || y >= m_scrollValue + m_rows) {
        return false;
    }
    return true;
}
