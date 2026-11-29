// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "application/playback/playback_controller.hpp"
#include <QAbstractItemModel>
#include <unordered_map>
namespace playlist::qt {
class PlaylistModel final : public QAbstractItemModel {
  public:
    enum Column { Order, Title, Artist, License, Duration, ColumnCount };
    explicit PlaylistModel(QObject* parent = nullptr);
    // Returns true only if the hierarchy required a model reset.
    bool setState(const playback::ControllerSnapshot& state);
    [[nodiscard]] std::optional<ItemId> entryId(const QModelIndex& index) const;
    [[nodiscard]] QModelIndex indexForId(ItemId id) const;
    [[nodiscard]] std::optional<ItemId> mediaId(const QModelIndex& index) const;
    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& = {}) const override {
        return ColumnCount;
    }
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

  private:
    // internalId == 0: top-level; otherwise parent row + 1.
    const MediaItem* media(const QModelIndex& index) const;
    void setPlaying(std::optional<ItemId> id);
    Snapshot snapshot_ = std::make_shared<const Playlist>();
    std::optional<ItemId> playing_;
    std::vector<ItemId> order_;
    std::unordered_map<ItemId, std::size_t> positions_;
    std::map<ItemId, std::string> failed_, discovery_errors_;
    std::map<ItemId, std::uint64_t> pending_;
    std::vector<ItemId> staged_;
};
} // namespace playlist::qt
