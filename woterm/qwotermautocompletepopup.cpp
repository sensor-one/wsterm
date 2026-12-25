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

#include "qwotermautocompletepopup.h"

#include <QApplication>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QListWidget>
#include <QPainter>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace {

static const int kRoleCommand       = Qt::UserRole + 1;
static const int kRolePrefixLen     = Qt::UserRole + 2;
static const int kRoleCount         = Qt::UserRole + 3;
static const int kRoleFromSession   = Qt::UserRole + 4;
static const int kPopupRowHeight    = 26;
static const int kPopupMaxVisible   = 8;

class AutoCompleteItemDelegate : public QStyledItemDelegate
{
public:
    explicit AutoCompleteItemDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize sz = QStyledItemDelegate::sizeHint(option, index);
        sz.setHeight(kPopupRowHeight);
        return sz;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        painter->save();

        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const bool selected = (opt.state & QStyle::State_Selected);
        const bool hovered = (opt.state & QStyle::State_MouseOver);

        // Draw item background via current QSS/style (without default text)
        opt.text.clear();
        QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

        const QString cmd = index.data(kRoleCommand).toString();
        const int prefixLen = qBound(0, index.data(kRolePrefixLen).toInt(), cmd.size());

        const QRect r = opt.rect.adjusted(8, 0, -8, 0);
        // QSS sets foreground color on QPalette::Text across all 4 skins (black/blue/gold are light text on dark bg)
        const bool darkBg = opt.palette.color(QPalette::Text).lightness() >= 128;
        const QRect textRect = r;

        QColor normalColor = selected
            ? opt.palette.color(QPalette::HighlightedText)
            : opt.palette.color(QPalette::Text);
        QColor matchColor = selected
            ? QColor(darkBg ? QStringLiteral("#7dd3fc") : QStringLiteral("#ffffff"))
            : QColor(darkBg ? QStringLiteral("#4fc1ff") : QStringLiteral("#0066cc"));
        if(hovered && !selected) {
            normalColor = opt.palette.color(QPalette::Text);
        }

        // Draw matched prefix (bold accent) + elided suffix
        QFont boldFont = opt.font;
        boldFont.setBold(true);
        QFontMetrics boldFm(boldFont);
        QFontMetrics normalFm(opt.font);

        const QString prefix = cmd.left(prefixLen);
        const QString suffix = cmd.mid(prefixLen);
        const int prefixW = boldFm.horizontalAdvance(prefix);

        painter->setFont(boldFont);
        painter->setPen(matchColor);
        if(prefixW >= textRect.width()) {
            const QString elided = boldFm.elidedText(prefix, Qt::ElideRight, textRect.width());
            painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, elided);
        }else{
            painter->drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, prefix);
            const QRect suffixRect(textRect.left() + prefixW, textRect.top(),
                                   textRect.width() - prefixW, textRect.height());
            painter->setFont(opt.font);
            painter->setPen(normalColor);
            const QString elidedSuffix = normalFm.elidedText(suffix, Qt::ElideRight, suffixRect.width());
            painter->drawText(suffixRect, Qt::AlignLeft | Qt::AlignVCenter, elidedSuffix);
        }

        painter->restore();
    }
};

} // namespace

QWoTermAutoCompletePopup::QWoTermAutoCompletePopup(QWidget *parent)
    : QFrame(parent, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus)
    , m_explicitSelection(false)
{
    setObjectName(QStringLiteral("termAutoCompletePopup"));
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setFocusPolicy(Qt::NoFocus);

    QVBoxLayout *lay = new QVBoxLayout(this);
    lay->setContentsMargins(1, 1, 1, 1);
    lay->setSpacing(0);

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("termAutoCompleteList"));
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setMouseTracking(true);
    m_list->setUniformItemSizes(true);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSize(10);
    m_list->setFont(mono);
    m_list->setItemDelegate(new AutoCompleteItemDelegate(m_list));
    lay->addWidget(m_list);

    QObject::connect(m_list, &QListWidget::itemClicked, this, &QWoTermAutoCompletePopup::onItemClicked);
}

QWoTermAutoCompletePopup::~QWoTermAutoCompletePopup()
{
}

void QWoTermAutoCompletePopup::showSuggestions(const QList<WoCommandSuggestion> &items,
                                               const QString &typedPrefix,
                                               const QRect &anchorGlobalRect)
{
    if(items.isEmpty() || !anchorGlobalRect.isValid()) {
        hide();
        return;
    }

    m_typedPrefix = typedPrefix;
    m_explicitSelection = false;
    m_list->clear();

    QFontMetrics fm(m_list->font());
    int maxTextW = 180;
    for(int i = 0; i < items.size(); ++i) {
        const WoCommandSuggestion &sug = items.at(i);
        QListWidgetItem *it = new QListWidgetItem(m_list);
        it->setData(kRoleCommand, sug.command);
        it->setData(kRolePrefixLen, typedPrefix.size());
        it->setData(kRoleCount, sug.count);
        it->setData(kRoleFromSession, sug.fromCurrentSession);
        it->setToolTip(sug.command);
        const int w = fm.horizontalAdvance(sug.command) + 28;
        if(w > maxTextW) {
            maxTextW = w;
        }
    }
    m_list->clearSelection();
    m_list->setCurrentRow(-1);

    const int visibleRows = qMin(items.size(), kPopupMaxVisible);
    const int listH = visibleRows * kPopupRowHeight + 4;
    const int popupW = qBound(200, maxTextW, 560);
    const int popupH = listH + 2;

    m_list->setFixedHeight(listH);
    resize(popupW, popupH);

    QRect screenGeom;
    if(QScreen *scr = QApplication::screenAt(anchorGlobalRect.center())) {
        screenGeom = scr->availableGeometry();
    }else if(QScreen *primary = QApplication::primaryScreen()) {
        screenGeom = primary->availableGeometry();
    }

    int x = anchorGlobalRect.left();
    int y = anchorGlobalRect.bottom() + 2;
    if(screenGeom.isValid()) {
        if(y + popupH > screenGeom.bottom()) {
            const int aboveY = anchorGlobalRect.top() - popupH - 2;
            if(aboveY >= screenGeom.top()) {
                y = aboveY;
            }else{
                y = qMax(screenGeom.top(), screenGeom.bottom() - popupH);
            }
        }
        if(x + popupW > screenGeom.right()) {
            x = qMax(screenGeom.left(), screenGeom.right() - popupW);
        }
        if(x < screenGeom.left()) {
            x = screenGeom.left();
        }
    }

    move(x, y);
    if(!isVisible()) {
        show();
    }
    raise();
}

void QWoTermAutoCompletePopup::moveSelection(int delta)
{
    if(!m_list || m_list->count() == 0) {
        return;
    }
    int cur = m_list->currentRow();
    if(!m_explicitSelection || cur < 0) {
        cur = (delta >= 0) ? 0 : (m_list->count() - 1);
    }else{
        cur = (cur + delta) % m_list->count();
        if(cur < 0) {
            cur += m_list->count();
        }
    }
    m_explicitSelection = true;
    m_list->setCurrentRow(cur);
    m_list->scrollToItem(m_list->currentItem());
}

bool QWoTermAutoCompletePopup::hasExplicitSelection() const
{
    return m_explicitSelection && m_list && m_list->currentItem() != nullptr;
}

void QWoTermAutoCompletePopup::clearExplicitSelection()
{
    m_explicitSelection = false;
    if(m_list) {
        m_list->clearSelection();
        m_list->setCurrentRow(-1);
    }
}

QString QWoTermAutoCompletePopup::currentCommand() const
{
    if(!m_list || !m_list->currentItem()) {
        return QString();
    }
    return m_list->currentItem()->data(kRoleCommand).toString();
}

QString QWoTermAutoCompletePopup::typedPrefix() const
{
    return m_typedPrefix;
}

void QWoTermAutoCompletePopup::onItemClicked(QListWidgetItem *item)
{
    if(item) {
        emit suggestionAccepted(item->data(kRoleCommand).toString(), false);
    }
}

void QWoTermAutoCompletePopup::onItemDoubleClicked(QListWidgetItem *item)
{
    if(item) {
        emit suggestionAccepted(item->data(kRoleCommand).toString(), true);
    }
}
