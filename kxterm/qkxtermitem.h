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

#ifndef QTERM_H
#define QTERM_H

#include "qvtedef.h"

#include <QWidget>
#include <QPointer>
#include <QCursor>
#include <QTouchEvent>
#include <QKeySequence>
#include <QHash>
#include <functional>

class QVteImpl;
class QKxView;
class QTheme;
class QKxKeyTranslator;
class QKxColorSchema;
class QTimer;
class QLabel;
class QKxTouchPoint;
class QKxBackgroundImageRender;
class QKxEchoInput;
class QFile;
class QTextCodec;
class QTextDecoder;
class QTERM_EXPORT QKxTermItem : public QWidget
{
    Q_OBJECT
public:
    enum CursorType {
        CT_Block = 0,
        CT_Underline,
        CT_IBeam
    };
    enum PaintFlag {
        PF_None = 0,
        PF_Normal = 1,
        PF_Selection = 2,
        PF_Scroll = 4,
        PF_FullScreen = 8
    };
    enum DragTextMode{
        DTM_NotDefined = 0,
        DTM_DragToInput,
        DTM_DragCopyAndPaste
    };
    enum BackspaceMode {
        EBM_Keytab = 0,
        EBM_AsciiDel,
        EBM_AsciiBs,
        EBM_Vt220Delete
    };
    enum DeleteMode {
        EDM_Keytab = 0,
        EDM_Vt220,
        EDM_AsciiDel,
        EDM_AsciiBs
    };
    enum TuiMouseRightClickMode {
        ETM_RightPasteMiddleMenu = 0,
        ETM_AppPassthrough = 1,
        ETM_RightSinglePasteDoubleApp = 2
    };

    Q_ENUM(CursorType)
    Q_ENUM(SelectionMode)
    Q_ENUM(DragTextMode)
    Q_ENUM(BackspaceMode)
    Q_ENUM(DeleteMode)
    Q_ENUM(TuiMouseRightClickMode)
    Q_DECLARE_FLAGS(PaintFlags, PaintFlag)

    Q_PROPERTY(QFont font READ font WRITE setFont)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily)
    Q_PROPERTY(bool blinkAlway READ blinkAlway WRITE setBlinkAlway)

    Q_PROPERTY(int scrollValue READ scrollValue)
    Q_PROPERTY(int scrollMaxValue READ scrollMaxValue)
    Q_PROPERTY(bool highContrast READ highContrast WRITE setHighContrast)
    Q_PROPERTY(bool outputHighlightEnabled READ outputHighlightEnabled WRITE setOutputHighlightEnabled)
    Q_PROPERTY(CursorType cursorType READ cursorType WRITE setCursorType)
    Q_PROPERTY(SelectionMode selectionMode READ selectionMode WRITE setSelectionMode)
    Q_PROPERTY(QColor background READ backgroundColor)
    Q_PROPERTY(QString name READ termName WRITE setTermName)
    Q_PROPERTY(int historySize READ historySize WRITE setHistorySize)
    Q_PROPERTY(QString colorSchema READ colorSchema WRITE setColorSchema)
    Q_PROPERTY(bool inputEnable READ inputEnable WRITE setInputEnable)
public:
    explicit QKxTermItem(QWidget *parent = nullptr);
    ~QKxTermItem();

    void setBackgroundImageRender(QKxBackgroundImageRender *render);

    QFont terminalFont() const;
    QFontInfo setTerminalFont(const QString& family, int fontSize);
    int cellWidth() const { return m_fontWidth; }
    int cellHeight() const { return m_fontHeight + m_spaceLine + m_lineWidth; }
    bool isAsciiStyleUniform(int styleMask = 0) const;
    static QFont createFont(const QString& familiy, int fontSize=12);

    QString textCodec() const;
    void setTextCodec(const QString& c);

    bool inputEnable() const;
    void setInputEnable(bool on);

    bool readOnly() const;
    void setReadOnly(bool on);

    DragTextMode dragTextMode() const;
    void setDragTextMode(DragTextMode mode);

    bool isOverSelection(const QPoint& pt);


    int fontSize() const;
    void setFontSize(int sz);
    void zoomIn(int steps = 1);
    void zoomOut(int steps = 1);
    void resetZoom();
    int zoomPercent() const;

    QString fontFamily() const;
    void setFontFamily(const QString& name);

    bool blinkAlway() const;
    void setBlinkAlway(bool on);

    int scrollMaxValue() const;
    int scrollValue() const;

    bool highContrast() const;
    void setHighContrast(bool on);

    bool outputHighlightEnabled() const;
    void setOutputHighlightEnabled(bool on);

    void setBackgroundColor(const QColor& clr);
    QColor backgroundColor() const;

    CursorType cursorType() const;
    void setCursorType(const CursorType& t);

    QCursor mouseCursor() const;
    void setMouseCursor(const QCursor& cur);

    SelectionMode selectionMode() const;
    void setSelectionMode(SelectionMode m);

    QSize termSize() const;
    QSize termViewSize() const;
    QString selectedText() const;

    bool echoInputEnabled() const;
    void setEchoInputEnabled(bool on);
    void setEchoInput(QKxEchoInput *echo);

    void scrollToEnd();
    bool scrollTo(int y);

    QKxKeyTranslator *keyTranslator() const;
    void setKeyTranslator(QKxKeyTranslator *translator);
    QString keyTranslatorName() const;
    void setKeyTranslatorByName(const QString& name);

    BackspaceMode backspaceMode() const;
    void setBackspaceMode(BackspaceMode mode);
    DeleteMode deleteMode() const;
    void setDeleteMode(DeleteMode mode);
    TuiMouseRightClickMode tuiMouseRightClickMode() const;
    void setTuiMouseRightClickMode(TuiMouseRightClickMode mode);

    QKeySequence pasteShortcut() const;
    void setPasteShortcut(const QKeySequence& seq);
    QKeySequence copyShortcut() const;
    void setCopyShortcut(const QKeySequence& seq);

    QString colorSchema() const;
    void setColorSchema(const QString& name);

    QString termName() const;
    void setTermName(const QString& name);
    void showTermName(bool on);

    QPoint cursorToScreenPosition();
    QPoint cursorToViewPosition();
    QPoint viewToScreenPosition(const QPoint& pt);

    int historySize() const;
    void setHistorySize(int s);
    void setHistoryFile(const QString& file);
    void stopHistoryFile();
    bool hasHistoryFile() const;
    QString historyFilePath() const;

    void cleanHistory();
    void cleanScreen();
    void cleanAll();

    bool appMode();
    bool isAltScreen() const;
    bool mouseTrackingEnabled() const;
    QString plainText(const QPoint& start, const QPoint& end);

    bool tryToCheckIdleState();
    // code: >= 0, command result.
    // code: < 0, custom result.
    bool executeCommand(const QString& cmd, QString& content, QString& reason, int timeout = 3000);
    int lastCommandExitCode();

    // simulate
    void simulateKeyPress(QKeyEvent *ev);
    void simulateKeyRelease(QKeyEvent *ev);

    // theme
    Q_INVOKABLE QStringList availableKeytabs() const;
    Q_INVOKABLE QStringList availableColorSchemas() const;
    Q_INVOKABLE QStringList availableFontFamilies() const;
    Q_INVOKABLE void clearAll();
    Q_INVOKABLE void preview();
    // copy or paste.
    bool canCopy() const;
    bool canPaste() const;
    Q_INVOKABLE void tryToCopy();
    Q_INVOKABLE void tryToPaste();
    Q_INVOKABLE void pastePlainText(const QString& txt);
    using MultiLinePasteHandler = std::function<bool(const QString &rawText, QString &outText, int &outLineDelayMs)>;
    void setMultiLinePasteHandler(MultiLinePasteHandler handler);
    void cancelPacedPaste();
    bool isPacedPasteActive() const;
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE QString copyAllText();
    Q_INVOKABLE QString currentCursorLineText() const;
    Q_INVOKABLE bool currentCursorLineParts(QString *beforeCursor, QString *afterCursor) const;
    Q_INVOKABLE QRect cursorViewportRect() const;
    Q_INVOKABLE QStringList recentPrimaryLines(int maxLogicalLines = 12) const;
    QStringList recentPrimaryLinesWithIds(int maxLogicalLines, QVector<qint64> *outLineIds) const;
    Q_INVOKABLE void tryToShowFindTool();

    void resetTermSize();
signals:
    void readOnlyChanged();
    void sendData(const QByteArray& buf);
    void termSizeChanged(int lines, int columns);
    //void scrollValueChanged(qreal lines, qreal position);
    void scrollValueChanged(int lines, int position);
    void backgroundChanged(const QColor &clr);
    void titleChanged(const QString& title);
    void desktopNotification(const QString& title, const QString& body);
    void contentUpdated();
    void outputArrived();
    void zoomChanged(int percent);
    void activePathArrived(const QString& path);
    void showFindTool();
    void selectChanged();
    void historyFileChanged(bool active, const QString& filePath);

public slots:
    void onScreenChanged();
    void onBlinkTimeout();
    void onSelectChanged();
    void onContentChanged(bool full);
    void onRepaintTimeout();
    void onTripleClickTimeout();
    void onSelectClickTimeout();
    void onGuessActivePathChanged(const QString& path);
    void onSetActive();
    void onKeyAutoRepeat();
    void onPacedPasteTick();
public:
    Q_INVOKABLE void scrollLine(int n);
    Q_INVOKABLE void scrollPage(int n);
    Q_INVOKABLE void scrollToTop();
    Q_INVOKABLE void scrollToBottom();
    Q_INVOKABLE void resetState();
    Q_INVOKABLE void echoInput(const QByteArray& data);
    Q_INVOKABLE void parse(const QByteArray& data);
    Q_INVOKABLE void unicodeParse(const QString& data);
    Q_INVOKABLE void parseTest();
    Q_INVOKABLE void parseError(const QByteArray& data);
    Q_INVOKABLE void directSendData(const QByteArray& data);
    Q_INVOKABLE void updateTermSize();
    Q_INVOKABLE void updateTermSize(int rows, int cols);
    Q_INVOKABLE void refreshDisplayMetrics(bool force = false);
    Q_INVOKABLE void updateScrollPosition(qreal position);
    Q_INVOKABLE bool loadKeyTranslator(const QString &path);
    Q_INVOKABLE bool loadColorSchema(const QString &path);
    Q_INVOKABLE bool find(const QString& key, bool match, bool regular);
    Q_INVOKABLE bool findPrev(bool match, bool regular);
    Q_INVOKABLE bool findNext(bool match, bool regular);
    Q_INVOKABLE void findAll(bool match, bool regular);
    Q_INVOKABLE void clearSelection();    
    Q_INVOKABLE void showInputMethod(bool show);    
    Q_INVOKABLE QVariant inputMethodQuery(Qt::InputMethodQuery query, const QVariant& v) const;
protected:
    virtual void paint(QPainter *p);
    virtual void paintEvent(QPaintEvent *ev);
    virtual void focusInEvent(QFocusEvent *ev);
    virtual void focusOutEvent(QFocusEvent *ev);
    virtual void resizeEvent(QResizeEvent *ev);
    virtual void keyPressEvent(QKeyEvent *ev);
    virtual void keyReleaseEvent(QKeyEvent *ev);
    virtual void mousePressEvent(QMouseEvent *ev);
    virtual void mouseMoveEvent( QMouseEvent* );
    virtual void mouseReleaseEvent(QMouseEvent *ev);
    virtual void mouseDoubleClickEvent(QMouseEvent* ev);
    virtual void wheelEvent(QWheelEvent *ev);
    virtual bool focusNextPrevChild(bool next);

    virtual void inputMethodEvent(QInputMethodEvent *ev);
    virtual QVariant inputMethodQuery(Qt::InputMethodQuery query) const;
    virtual bool event(QEvent *e);
    virtual bool eventFilter(QObject *watched, QEvent *ev);

    virtual void dragEnterEvent(QDragEnterEvent *event);
    virtual void dragMoveEvent(QDragMoveEvent *event);
    virtual void dragLeaveEvent(QDragLeaveEvent *event);
    virtual void dropEvent(QDropEvent *event);

    // touchevent
    virtual void touchBeginEvent(QTouchEvent *e);
    virtual void touchUpdateEvent(QTouchEvent *e);
    virtual void touchEndEvent(QTouchEvent *e);
    virtual void touchCancelEvent(QTouchEvent *e);
private:
    void updateView(PaintFlag flag = PF_Normal);
    void updateScrollValue(int v);
    void updateFontInfo();
    bool displayMetricsChanged() const;
    void scheduleDisplayRefresh();
    void applyTermSize(bool forceNotify);
    void updateImage();
    void drawLine(QPainter *p, int r, const TermLine& line);
    void drawCursor(QPainter *p, const QRect& rt, const QColor& bg, const QColor& fg,  bool &inverse);
    void handleKeyEvent(QKeyEvent *ev);
    bool encodeEnhancedKeyEvent(QKeyEvent *ev, bool isRelease, QByteArray& out) const;
    void handleSendData(const QByteArray& buf);
    void sendPasteText(const QString &txt);
    void sendMouseReport(int buttonCode, bool pressed, const QPoint& pos, Qt::KeyboardModifiers mods);
    void scroll(int offsety);    
    bool isLineVisible(int y);
    // -1: timeout.
    //  1: title changed.
    int wait(int timeout=3000);    
    void initTitle();
    void resetTitlePosition(bool byCursor = false);
    void resetTouchPointPosition();
    QPoint widgetPointToTermViewPosition(const QPoint& pt);
protected:
    QFont font() const;
    void setFont(const QFont& ft);
private:
    QPointer<QLabel> m_title;
    QPointer<QVteImpl> m_vte;
    QPointer<QKxView> m_view;
    QList<TermLine> m_image;
    QPointer<QKxKeyTranslator> m_keyTranslator;
    BackspaceMode m_backspaceMode;
    DeleteMode m_deleteMode;
    QPointer<QKxColorSchema> m_colorSchema;
    //blink
    QPointer<QTimer> m_blinker;
    QList<QRect> m_blinkRects;
    int m_blinkCountLeft;
    bool m_blinkShow;

    //repaint timer
    QPointer<QTimer> m_ticker;
    QPointer<QTimer> m_ticker2;
    PaintFlags m_flagPaints;

    int m_rows;
    int m_columns;
    QFont m_font;
    int m_spaceLine;
    int m_fontWidth;
    int m_fontHeight;
    int m_lineWidth;
    bool m_asciiUniform[4];
    int m_lastDpiX;
    int m_lastDpiY;
    qreal m_lastDpr;
    bool m_dpiRefreshPending;
    bool m_termSizeDeferred;
    int m_scrollValue;
    int m_scrollMaxValue;
    bool m_autoScrollToEnd;
    bool m_highContrast;
    bool m_outputHighlightEnabled;

    //cursor
    bool m_cursorReverse;
    int m_cursorLeftBlink;
    int m_cursorLeftReverse;
    bool m_screenReverse;
    CursorType m_cursorType;
    QRect m_cursorRect;
    QRect m_cursorRectLast;

    // focus
    bool m_focus;

    // selection.
    QPoint m_selectStart;
    QPoint m_selectEnd;
    SelectionMode m_selectMode;
    bool m_tripleClick;

    QString m_preeditText;
    QRect m_preeditRect;

    int m_touchCount;

    bool m_blinkAlway;

    QPointF m_touch;

    QColor m_backgroundColor;

    QString m_pathActive;

    QPoint m_ptClicked;

    bool m_bEchoInputEnabled;
    QPointer<QKxEchoInput> m_echoInput;

    bool m_readOnly;
    bool m_dragEnabled;
    DragTextMode m_dragMode;
    QPoint m_ptDraged;


    int m_lineDragStart;
    qint64 m_updateFullLast;

    /* background image */
    QPointer<QKxBackgroundImageRender> m_bkImageRender;

    void appendSessionLogBytes(const QByteArray &data);
    void appendSessionLogText(const QString &text);
    void flushSessionLogLine(bool force);
    void resetSessionLogDecoder();
private:
    QPointer<QTimer> m_keyAutoRepeat;
    QKeyEvent m_keyRepeat;
    qint64 m_timeLast;
    QPointer<QTimer> m_pasteTimer;
    QStringList m_pasteQueue;
    MultiLinePasteHandler m_multiLinePasteHandler;

    // real-time session log (from-now logging)
    QFile *m_logFile;
    QString m_logFilePath;
    int m_logAnsiState;
    QString m_logLineBuf;
    QTextDecoder *m_logDecoder;
    QTextCodec *m_logDecoderCodec;

    // customizable terminal shortcuts
    QKeySequence m_pasteShortcut;
    QKeySequence m_copyShortcut;
    int m_defaultFontSize;
    QPoint m_lastMouseCell;
    bool m_appMouseClickPending;
    bool m_localMouseSelection;
    TuiMouseRightClickMode m_tuiMouseRightClickMode;
    QPointer<QTimer> m_rclickPasteTimer;
    bool m_rclickDoubleConsumed;
    bool m_tuiRClickAsAppMenu;
    bool m_ctrlCConsumedForCopy;
    QHash<quint64, qreal> m_glyphWidthCache;
};

#endif // QTERM_H
