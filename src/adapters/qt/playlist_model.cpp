// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/qt/playlist_model.hpp"
#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QFont>
#include <QPalette>
#include <QString>
#include <QStyle>
#include <algorithm>
#include <utility>
namespace playlist::qt {
namespace {
QString text(const std::string& value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}
QString pathText(const std::filesystem::path& path) {
    auto s = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(s.data()),
                             static_cast<qsizetype>(s.size()));
}
// Row/parent coordinates are stable when the hierarchy and occurrence IDs
// are unchanged, even if an immutable metadata revision has been published.
bool same_structure(const Playlist& first, const Playlist& second) {
    const auto& a = first.entries();
    const auto& b = second.entries();
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].index() != b[i].index())
            return false;
        if (const auto* media = std::get_if<MediaItem>(&a[i])) {
            if (media->id != std::get<MediaItem>(b[i]).id)
                return false;
        } else {
            const auto& left = std::get<DirectoryEntry>(a[i]);
            const auto& right = std::get<DirectoryEntry>(b[i]);
            if (left.id != right.id || left.children.size() != right.children.size())
                return false;
            for (std::size_t j = 0; j < left.children.size(); ++j)
                if (left.children[j].id != right.children[j].id)
                    return false;
        }
    }
    return true;
}
} // namespace
PlaylistModel::PlaylistModel(QObject* parent) : QAbstractItemModel(parent) {
}
std::optional<ItemId> PlaylistModel::entryId(const QModelIndex& i) const {
    if (!i.isValid() || i.model() != this)
        return std::nullopt;
    if (const auto* m = media(i))
        return m->id;
    return std::get<DirectoryEntry>(snapshot_->entries().at(i.row())).id;
}
QModelIndex PlaylistModel::indexForId(ItemId id) const {
    for (int r = 0; r < rowCount(); ++r) {
        const auto top = index(r, 0);
        if (entryId(top) == id)
            return top;
        for (int c = 0; c < rowCount(top); ++c) {
            const auto child = index(c, 0, top);
            if (entryId(child) == id)
                return child;
        }
    }
    return {};
}
bool PlaylistModel::setState(const playback::ControllerSnapshot& state) {
    const auto playing = state.token ? state.current : std::nullopt;
    const bool playlist_changed = snapshot_ != state.playlist;
    const bool order_changed = order_ != state.order;
    const bool details = order_changed || failed_ != state.failed_items ||
                         discovery_errors_ != state.discovery_errors ||
                         pending_ != state.pending_discovery ||
                         staged_ != state.staged_directory_refreshes;
    if (!playlist_changed && !details) {
        setPlaying(playing);
        return false;
    }
    const bool reset = playlist_changed && !same_structure(*snapshot_, *state.playlist);
    if (reset)
        beginResetModel();
    snapshot_ = state.playlist;
    if (order_changed) {
        order_ = state.order;
        positions_.clear();
        for (std::size_t i = 0; i < order_.size(); ++i)
            positions_.emplace(order_[i], i);
    }
    failed_ = state.failed_items;
    discovery_errors_ = state.discovery_errors;
    pending_ = state.pending_discovery;
    staged_ = state.staged_directory_refreshes;
    playing_ = playing;
    if (reset) {
        endResetModel();
        return true;
    }
    for (int r = 0; r < rowCount(); ++r) {
        auto top = index(r, 0);
        emit dataChanged(top, index(r, ColumnCount - 1));
        if (rowCount(top))
            emit dataChanged(index(0, 0, top), index(rowCount(top) - 1, ColumnCount - 1, top));
    }
    return false;
}
void PlaylistModel::setPlaying(std::optional<ItemId> id) {
    if (playing_ == id)
        return;
    auto old = playing_;
    playing_ = id;
    // Only affected media rows and their directory headers need repainting.
    for (int r = 0; r < rowCount(); ++r) {
        auto top = index(r, 0);
        auto m = mediaId(top);
        if (m && (m == old || m == id))
            emit dataChanged(top, index(r, ColumnCount - 1));
        bool parentChanged = false;
        for (int c = 0; c < rowCount(top); ++c) {
            auto child = index(c, 0, top);
            auto childId = mediaId(child);
            if (childId && (childId == old || childId == id)) {
                emit dataChanged(child, index(c, ColumnCount - 1, top));
                parentChanged = true;
            }
        }
        if (parentChanged)
            emit dataChanged(top, index(r, ColumnCount - 1));
    }
}
QModelIndex PlaylistModel::index(int row, int col, const QModelIndex& p) const {
    if (!hasIndex(row, col, p))
        return {};
    return createIndex(row, col, p.isValid() ? quintptr(p.row() + 1) : quintptr(0));
}
QModelIndex PlaylistModel::parent(const QModelIndex& child) const {
    if (!child.isValid() || child.internalId() == 0)
        return {};
    return createIndex(static_cast<int>(child.internalId() - 1), 0, quintptr(0));
}
int PlaylistModel::rowCount(const QModelIndex& p) const {
    if (!p.isValid())
        return static_cast<int>(snapshot_->entries().size());
    if (p.column() != 0 || p.internalId() != 0)
        return 0;
    if (const auto* d = std::get_if<DirectoryEntry>(&snapshot_->entries().at(p.row())))
        return static_cast<int>(d->children.size());
    return 0;
}
const MediaItem* PlaylistModel::media(const QModelIndex& i) const {
    if (!i.isValid() || i.model() != this)
        return nullptr;
    if (i.internalId() == 0)
        return std::get_if<MediaItem>(&snapshot_->entries().at(i.row()));
    const auto& d = std::get<DirectoryEntry>(snapshot_->entries().at(i.internalId() - 1));
    return &d.children.at(i.row());
}
std::optional<ItemId> PlaylistModel::mediaId(const QModelIndex& i) const {
    if (const auto* m = media(i))
        return m->id;
    return std::nullopt;
}
QVariant PlaylistModel::headerData(int section, Qt::Orientation o, int role) const {
    if (o != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
    case Order:
        return tr("#");
    case Title:
        return tr("Title");
    case Artist:
        return tr("Artist");
    case License:
        return tr("License");
    case Duration:
        return tr("Duration");
    default:
        return {};
    }
}
QVariant PlaylistModel::data(const QModelIndex& i, int role) const {
    if (!i.isValid() || i.model() != this)
        return {};
    const auto* m = media(i);
    const auto id = entryId(i).value();
    QString diagnostic;
    if (auto f = failed_.find(id); f != failed_.end())
        diagnostic += "\nPlayback: " + text(f->second);
    if (auto f = discovery_errors_.find(id); f != discovery_errors_.end())
        diagnostic += "\nDiscovery: " + text(f->second);
    if (pending_.contains(id))
        diagnostic += "\nDiscovery pending";
    if (std::find(staged_.begin(), staged_.end(), id) != staged_.end())
        diagnostic += "\nRefresh staged";
    const bool warning = failed_.contains(id) || discovery_errors_.contains(id);
    if (!m) {
        const auto& d = std::get<DirectoryEntry>(snapshot_->entries().at(i.row()));
        bool active = false;
        for (const auto& child : d.children)
            if (playing_ == child.id)
                active = true;
        if (role == Qt::DisplayRole && i.column() == Title) {
            auto name = pathText(d.path.filename());
            if (name.isEmpty())
                name = pathText(d.path);
            name += tr(" (%1 items)").arg(static_cast<qulonglong>(d.children.size()));
            if (pending_.contains(id))
                name += tr(" — scanning");
            else if (std::find(staged_.begin(), staged_.end(), id) != staged_.end())
                name += tr(" — update ready");
            return name;
        }
        if (role == Qt::DecorationRole && i.column() == Title)
            return QApplication::style()->standardIcon(active    ? QStyle::SP_MediaPlay
                                                       : warning ? QStyle::SP_MessageBoxWarning
                                                                 : QStyle::SP_DirIcon);
        if (role == Qt::ToolTipRole)
            return pathText(d.path) + diagnostic;
        if (role == Qt::FontRole) {
            QFont f;
            f.setBold(active);
            return f;
        }
        return {};
    }
    bool active = playing_ == m->id;
    if (role == Qt::DisplayRole) {
        switch (i.column()) {
        case Order: {
            auto pos = positions_.find(m->id);
            return pos != positions_.end()
                       ? QVariant::fromValue(static_cast<qulonglong>(pos->second + 1))
                       : QVariant{};
        }
        case Title:
            return text(m->display_name());
        case Artist:
            return text(m->metadata.artist);
        case License:
            return text(m->metadata.license);
        case Duration:
            if (m->metadata.duration) {
                auto s =
                    std::chrono::duration_cast<std::chrono::seconds>(*m->metadata.duration).count();
                return QString("%1:%2")
                    .arg(static_cast<qlonglong>(s / 60))
                    .arg(static_cast<qlonglong>(s % 60), 2, 10, QChar('0'));
            }
            return QStringLiteral("—");
        default:
            return {};
        }
    }
    if (role == Qt::DecorationRole && i.column() == Title && active)
        return QApplication::style()->standardIcon(QStyle::SP_MediaPlay);
    if (role == Qt::DecorationRole && i.column() == Title && warning)
        return QApplication::style()->standardIcon(QStyle::SP_MessageBoxWarning);
    if (role == Qt::FontRole && active) {
        QFont f;
        f.setBold(true);
        return f;
    }
    if (role == Qt::ForegroundRole && i.internalId() != 0 && !active) {
        const auto palette = QApplication::palette();
        const auto fg = palette.color(QPalette::Text);
        const auto bg = palette.color(QPalette::Base);
        return QBrush(QColor::fromRgbF(0.75 * fg.redF() + 0.25 * bg.redF(),
                                       0.75 * fg.greenF() + 0.25 * bg.greenF(),
                                       0.75 * fg.blueF() + 0.25 * bg.blueF()));
    }
    if (role == Qt::ToolTipRole) {
        QString locator = std::holds_alternative<LocalFile>(m->location)
                              ? pathText(std::get<LocalFile>(m->location).path)
                              : text(std::get<RemoteMedia>(m->location).url);
        if (!m->metadata.license.empty())
            locator += "\n" + text(m->metadata.license);
        return locator + diagnostic;
    }
    return {};
}
} // namespace playlist::qt
