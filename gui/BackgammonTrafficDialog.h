/*******************************************************************************
 * gui/BackgammonTrafficDialog.h                                               *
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

#pragma once

#include <QDialog>
#include <QHash>
#include <QTimer>

#include <retroshare/rsgxsifacetypes.h>

#include "services/BackgammonDebug.h"

namespace Ui { class BackgammonTrafficDialog; }

class QTreeWidgetItem;

// Backgammon settings -> Debug -> "Debug window…" (layout in the .ui):
//   Traffic  – every log line of the plugin (packets in and out, tunnel
//              requests, status changes, reconnections, closes, invitations,
//              games), kept in memory by services/BackgammonDebug.h whether
//              or not the log files are on. Filter, area, only problems,
//              pause, copy, clear.
//   Tunnels  – the GXS tunnels of the matches and what each is used for.
// Works without logging.
class BackgammonTrafficDialog : public QDialog
{
    Q_OBJECT

public:
    explicit BackgammonTrafficDialog(QWidget *parent = nullptr);
    ~BackgammonTrafficDialog() override;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void pollEvents();
    void addEvent(const BackgammonDebug::Event &event);
    void applyFilter(QTreeWidgetItem *item) const;
    void applyFilterAll();
    void refreshTunnels();
    void refreshSummary();
    void copyAll();
    QString peerText(const QString &hexId);
    QString peerText(const RsGxsId &id);

    Ui::BackgammonTrafficDialog *ui;
    QTimer m_poll;       // new log lines
    QTimer m_refresh;    // tunnels
    uint64_t m_lastEventId = 0;
    int m_in = 0, m_out = 0, m_problems = 0;
    QHash<QString, QString> m_names;          // gxs id -> "name (id)", once known
    QHash<QString, QString> m_tunnelPeers;    // tunnel id -> peer gxs id
};
