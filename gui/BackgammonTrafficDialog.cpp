/*******************************************************************************
 * gui/BackgammonTrafficDialog.cpp                                             *
 *                                                                             *
 * Copyright (C) 2026 RetroShare Team <retroshare.project@gmail.com>           *
 *                                                                             *
 * This program is free software: you can redistribute it and/or modify        *
 * it under the terms of the GNU Affero General Public License as              *
 * published by the Free Software Foundation, either version 3 of the          *
 * License, or (at your option) any later version.                             *
 *                                                                             *
 * This program is distributed in the hope that it will be useful,             *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of              *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the                *
 * GNU Affero General Public License for more details.                         *
 *                                                                             *
 * You should have received a copy of the GNU Affero General Public License    *
 * along with this program. If not, see <https://www.gnu.org/licenses/>.       *
 *                                                                             *
 *******************************************************************************/

#include "BackgammonTrafficDialog.h"
#include "ui_BackgammonTrafficDialog.h"

#include "services/BackgammonService.h"

#include "util/misc.h"

#include <retroshare/rsidentity.h>

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QHeaderView>
#include <QRegularExpression>
#include <QScrollBar>

namespace {
constexpr int MaxRows = 5000;
constexpr int PollMs = 300;
constexpr int RefreshMs = 1000;
const int ProblemRole = Qt::UserRole + 1;
const int AreaRole = Qt::UserRole + 2;

enum TrafficColumn { ColTime, ColWhat, ColArea, ColPeer, ColTunnel, ColMessage, ColBytes, ColNote };
enum TunnelColumn {
    TunTunnel, TunPeer, TunOwn, TunSide, TunStatus, TunUse, TunPending, TunBytesOut, TunBytesIn,
    TunPacketsOut, TunPacketsIn, TunColumnCount
};

enum Kind { In, Out, Drop, Status, Note };

// One log line split into the columns of the Traffic tab. Tunnel lines look
// like "SEND tunnel=... to=... type=turn bytes=64 ok=1 match=..." (see
// services/BackgammonDebug.h); other lines go to the Note column as they are.
struct ParsedLine
{
    Kind kind = Note;
    QString peer;      // full gxs id
    QString tunnel;    // full tunnel id
    QString message;
    int bytes = 0;
    QString note;
    bool problem = false;
};

ParsedLine parseLine(const QString &text)
{
    static const QRegularExpression field(QStringLiteral("\\b(tunnel|to|from|peer|type|bytes)=(\\S+)"));
    static const QRegularExpression problem(QStringLiteral(
        "\\bok=0\\b|FAILED|DROPPED|REMOTELY_CLOSED|TUNNEL_DN|LINKDOWN|GIVEUP|did not come|"
        "refused|given up|could not be sent|not legal"));
    ParsedLine line;
    const QString verb = text.section(QLatin1Char(' '), 0, 0);
    QString from, to, other;
    QString rest = text;
    QRegularExpressionMatchIterator it = field.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString key = m.captured(1), value = m.captured(2);
        if (key == QLatin1String("tunnel") && line.tunnel.isEmpty())
            line.tunnel = value;
        else if (key == QLatin1String("from"))
            from = value;
        else if (key == QLatin1String("to"))
            to = value;
        else if (key == QLatin1String("peer") && other.isEmpty())
            other = value;
        else if (key == QLatin1String("type"))
            line.message = value;
        else if (key == QLatin1String("bytes"))
            line.bytes = value.toInt();
        else
            continue;
        rest.replace(m.captured(0), QString());
    }
    if (verb == QLatin1String("SEND"))
        line.kind = Out;
    else if (verb == QLatin1String("RECV"))
        line.kind = In;
    else if (verb == QLatin1String("STATUS"))
        line.kind = Status;
    line.problem = problem.match(text).hasMatch();
    if (text.contains(QLatin1String("DROPPED")))
        line.kind = Drop;
    // The other side: who gets what we send, who sent what we get.
    line.peer = line.kind == Out ? (to.isEmpty() ? other : to)
                                 : (!from.isEmpty() ? from : (!other.isEmpty() ? other : to));
    const bool tunnelVerb = verb.size() > 1 && verb == verb.toUpper();
    if (line.message.isEmpty() && tunnelVerb)
        line.message = verb;
    if (tunnelVerb)
        rest.remove(0, verb.size());
    line.note = rest.simplified();
    return line;
}

QString kindText(Kind kind)
{
    switch (kind) {
    case In:     return BackgammonTrafficDialog::tr("In");
    case Out:    return BackgammonTrafficDialog::tr("Out");
    case Drop:   return BackgammonTrafficDialog::tr("Dropped");
    case Status: return BackgammonTrafficDialog::tr("Tunnel");
    case Note:   return BackgammonTrafficDialog::tr("Note");
    }
    return QString();
}

QString statusText(uint32_t status)
{
    switch (status) {
    case RsGxsTunnelService::RS_GXS_TUNNEL_STATUS_UNKNOWN:         return BackgammonTrafficDialog::tr("Unknown");
    case RsGxsTunnelService::RS_GXS_TUNNEL_STATUS_TUNNEL_DN:       return BackgammonTrafficDialog::tr("Down – looking for a route");
    case RsGxsTunnelService::RS_GXS_TUNNEL_STATUS_CAN_TALK:        return BackgammonTrafficDialog::tr("Can talk");
    case RsGxsTunnelService::RS_GXS_TUNNEL_STATUS_REMOTELY_CLOSED: return BackgammonTrafficDialog::tr("Remotely closed");
    }
    return BackgammonTrafficDialog::tr("Unknown (%1)").arg(status);
}

QString shortId(const QString &id)
{
    return id.left(8);
}

QString hexId(const RsGxsTunnelId &id)
{
    return QString::fromStdString(id.toStdString());
}

const QColor ProblemColour(200, 40, 40);
const QColor InColour(20, 120, 40);
const QColor OutColour(30, 80, 170);
const QColor StatusColour(150, 100, 0);
}

BackgammonTrafficDialog::BackgammonTrafficDialog(QWidget *parent)
    : QDialog(parent),
      ui(new Ui::BackgammonTrafficDialog)
{
    ui->setupUi(this);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowFlags(windowFlags() | Qt::Window | Qt::WindowMinMaxButtonsHint);
    ui->trafficTree->header()->setStretchLastSection(true);
    ui->tunnelsTree->header()->setStretchLastSection(true);

    ui->areaCombo->addItem(tr("All areas"), -1);
    ui->areaCombo->addItem(tr("tunnel"), int(BackgammonDebug::Tunnel));
    ui->areaCombo->addItem(tr("game"), int(BackgammonDebug::Game));

    refreshTunnels();   // knows the peers of the tunnels for the first lines
    pollEvents();
    for (int column = 0; column < ColNote; ++column)
        ui->trafficTree->resizeColumnToContents(column);
    ui->trafficTree->scrollToBottom();

    // Lines are written from RetroShare's threads too: poll the shared buffer.
    m_poll.setInterval(PollMs);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        if (!ui->pauseCheck->isChecked())
            pollEvents();
    });
    m_refresh.setInterval(RefreshMs);
    connect(&m_refresh, &QTimer::timeout, this, [this] {
        if (ui->tabs->currentWidget() == ui->tunnelsTab)
            refreshTunnels();
    });
    connect(ui->tabs, &QTabWidget::currentChanged, this, [this] {
        if (ui->tabs->currentWidget() == ui->tunnelsTab)
            refreshTunnels();
    });
    connect(ui->clearButton, &QPushButton::clicked, this, [this] {
        BackgammonDebug::clearEvents();
        ui->trafficTree->clear();
        m_in = m_out = m_problems = 0;
        refreshSummary();
    });
    connect(ui->copyButton, &QPushButton::clicked, this, &BackgammonTrafficDialog::copyAll);
    connect(ui->filterEdit, &QLineEdit::textChanged, this, &BackgammonTrafficDialog::applyFilterAll);
    connect(ui->problemsCheck, &QCheckBox::toggled, this, &BackgammonTrafficDialog::applyFilterAll);
    connect(ui->areaCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &BackgammonTrafficDialog::applyFilterAll);
    refreshSummary();
}

BackgammonTrafficDialog::~BackgammonTrafficDialog()
{
    delete ui;
}

// The timers run only while the window is shown: a hidden window costs nothing.
void BackgammonTrafficDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    pollEvents();
    m_poll.start();
    m_refresh.start();
}

void BackgammonTrafficDialog::hideEvent(QHideEvent *event)
{
    m_poll.stop();
    m_refresh.stop();
    QDialog::hideEvent(event);
}

QString BackgammonTrafficDialog::peerText(const QString &hexId)
{
    if (hexId.isEmpty())
        return QString();
    const auto cached = m_names.constFind(hexId);
    if (cached != m_names.constEnd())
        return cached.value();
    const RsGxsId id(hexId.toStdString());
    RsIdentityDetails details;
    if (id.isNull() || !rsIdentity || !rsIdentity->getIdDetails(id, details) || details.mNickname.empty())
        return shortId(hexId);   // not known yet: asked again next time
    const QString text = QStringLiteral("%1 (%2)").arg(QString::fromUtf8(details.mNickname.c_str()), shortId(hexId));
    m_names.insert(hexId, text);
    return text;
}

QString BackgammonTrafficDialog::peerText(const RsGxsId &id)
{
    return id.isNull() ? QString() : peerText(QString::fromStdString(id.toStdString()));
}

void BackgammonTrafficDialog::pollEvents()
{
    const std::vector<BackgammonDebug::Event> events = BackgammonDebug::eventsSince(m_lastEventId);
    if (events.empty())
        return;
    QScrollBar *bar = ui->trafficTree->verticalScrollBar();
    const bool atEnd = bar->value() == bar->maximum();
    ui->trafficTree->setUpdatesEnabled(false);
    for (const BackgammonDebug::Event &event : events)
        addEvent(event);
    m_lastEventId = events.back().id;
    ui->trafficTree->setUpdatesEnabled(true);
    if (atEnd)
        ui->trafficTree->scrollToBottom();
    refreshSummary();
}

void BackgammonTrafficDialog::addEvent(const BackgammonDebug::Event &event)
{
    const QString text = QString::fromStdString(event.text);
    ParsedLine line = parseLine(text);
    // Status lines come from RetroShare's thread without the peer: the
    // tunnel tells who it is.
    if (line.peer.isEmpty() && !line.tunnel.isEmpty())
        line.peer = m_tunnelPeers.value(line.tunnel);

    auto *item = new QTreeWidgetItem;
    item->setText(ColTime, QDateTime::fromMSecsSinceEpoch(event.msecs).toString(QStringLiteral("HH:mm:ss.zzz")));
    item->setText(ColWhat, kindText(line.kind));
    item->setText(ColArea, event.category == BackgammonDebug::Tunnel ? tr("tunnel") : tr("game"));
    item->setText(ColPeer, peerText(line.peer));
    item->setToolTip(ColPeer, line.peer);
    item->setText(ColTunnel, shortId(line.tunnel));
    item->setToolTip(ColTunnel, line.tunnel);
    item->setText(ColMessage, line.message);
    item->setText(ColBytes, line.bytes > 0 ? QString::number(line.bytes) : QString());
    item->setTextAlignment(ColBytes, Qt::AlignRight | Qt::AlignVCenter);
    item->setText(ColNote, line.note);
    item->setToolTip(ColNote, text);   // the whole line, as in the log file
    item->setData(0, ProblemRole, line.problem);
    item->setData(0, AreaRole, event.category);

    QColor colour;
    if (line.problem)
        colour = ProblemColour;
    else if (line.kind == In)
        colour = InColour;
    else if (line.kind == Out)
        colour = OutColour;
    else if (line.kind == Status)
        colour = StatusColour;
    if (colour.isValid())
        for (int column = 0; column <= ColNote; ++column)
            item->setForeground(column, colour);

    if (line.kind == In)
        ++m_in;
    else if (line.kind == Out)
        ++m_out;
    if (line.problem)
        ++m_problems;

    ui->trafficTree->addTopLevelItem(item);
    applyFilter(item);
    while (ui->trafficTree->topLevelItemCount() > MaxRows)
        delete ui->trafficTree->takeTopLevelItem(0);
}

void BackgammonTrafficDialog::applyFilter(QTreeWidgetItem *item) const
{
    const QString filter = ui->filterEdit->text().trimmed();
    const int area = ui->areaCombo->currentData().toInt();
    bool show = !ui->problemsCheck->isChecked() || item->data(0, ProblemRole).toBool();
    if (show && area >= 0)
        show = item->data(0, AreaRole).toInt() == area;
    if (show && !filter.isEmpty()) {
        show = false;
        for (int column = 0; column <= ColNote && !show; ++column)
            show = item->text(column).contains(filter, Qt::CaseInsensitive)
                   || item->toolTip(column).contains(filter, Qt::CaseInsensitive);
    }
    item->setHidden(!show);
}

void BackgammonTrafficDialog::applyFilterAll()
{
    for (int row = 0; row < ui->trafficTree->topLevelItemCount(); ++row)
        applyFilter(ui->trafficTree->topLevelItem(row));
}

void BackgammonTrafficDialog::refreshSummary()
{
    ui->summaryLabel->setText(tr("%1 packets in, %2 out, %3 problems").arg(m_in).arg(m_out).arg(m_problems));
}

void BackgammonTrafficDialog::refreshTunnels()
{
    std::vector<BackgammonService::TunnelTraffic> tunnels;
    const bool available = BackgammonService::instance().tunnelTraffic(tunnels);

    QTreeWidget *tree = ui->tunnelsTree;
    const int scroll = tree->verticalScrollBar()->value();
    tree->setUpdatesEnabled(false);
    tree->clear();
    for (const auto &tunnel : tunnels) {
        const auto &info = tunnel.info;
        const QString tunnelId = hexId(info.tunnel_id);
        const QString peerId = QString::fromStdString(info.destination_gxs_id.toStdString());
        m_tunnelPeers.insert(tunnelId, peerId);

        auto *item = new QTreeWidgetItem(tree);
        item->setText(TunTunnel, shortId(tunnelId));
        item->setToolTip(TunTunnel, tunnelId);
        item->setText(TunPeer, peerText(info.destination_gxs_id));
        item->setToolTip(TunPeer, peerId);
        item->setText(TunOwn, peerText(info.source_gxs_id));
        item->setToolTip(TunOwn, QString::fromStdString(info.source_gxs_id.toStdString()));
        item->setText(TunSide, info.is_client_side ? tr("we opened it") : tr("opened by the peer"));
        item->setText(TunStatus, statusText(info.tunnel_status));
        item->setText(TunUse, tunnel.match);
        item->setText(TunPending, QString::number(info.pending_data_packets));
        item->setText(TunBytesOut, misc::friendlyUnit(float(info.total_size_sent)));
        item->setToolTip(TunBytesOut, tr("%1 bytes").arg(info.total_size_sent));
        item->setText(TunBytesIn, misc::friendlyUnit(float(info.total_size_received)));
        item->setToolTip(TunBytesIn, tr("%1 bytes").arg(info.total_size_received));
        item->setText(TunPacketsOut, QString::number(tunnel.packetsSent));
        item->setText(TunPacketsIn, QString::number(tunnel.packetsReceived));
        for (int column = TunPending; column < TunColumnCount; ++column)
            item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
        const bool problem = info.tunnel_status != RsGxsTunnelService::RS_GXS_TUNNEL_STATUS_CAN_TALK
                             || info.pending_data_packets > 0;
        if (problem)
            for (int column = 0; column < TunColumnCount; ++column)
                item->setForeground(column, ProblemColour);
    }
    if (tunnels.empty()) {
        auto *item = new QTreeWidgetItem(tree);
        item->setText(TunTunnel, available ? tr("No Backgammon tunnels right now. Invite someone or accept an invitation.")
                                           : tr("The tunnel service is not available."));
        item->setFirstColumnSpanned(true);
    }
    for (int column = 0; column < TunUse; ++column)
        tree->resizeColumnToContents(column);
    tree->verticalScrollBar()->setValue(scroll);
    tree->setUpdatesEnabled(true);
}

void BackgammonTrafficDialog::copyAll()
{
    QStringList lines;
    for (int row = 0; row < ui->trafficTree->topLevelItemCount(); ++row) {
        const QTreeWidgetItem *item = ui->trafficTree->topLevelItem(row);
        if (item->isHidden())
            continue;
        QStringList columns;
        for (int column = 0; column <= ColNote; ++column)
            columns << item->text(column);
        // Full ids, so the lines can be matched with the log files.
        if (!item->toolTip(ColPeer).isEmpty())
            columns[ColPeer] += QStringLiteral(" [%1]").arg(item->toolTip(ColPeer));
        if (!item->toolTip(ColTunnel).isEmpty())
            columns[ColTunnel] = item->toolTip(ColTunnel);
        lines << columns.join(QLatin1Char('\t'));
    }
    QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
}
