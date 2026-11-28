#pragma once
#include "core/playlist.hpp"
#include <QAbstractItemModel>
namespace playlist::qt {
class PlaylistModel final : public QAbstractItemModel {
  public:
    enum Column { Order, Title, Artist, License, Duration, ColumnCount };
    explicit PlaylistModel(QObject* parent = nullptr);
    void setSnapshot(Snapshot snapshot);
    void setPlaying(std::optional<ItemId> id);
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
    Snapshot snapshot_ = std::make_shared<const Playlist>();
    std::optional<ItemId> playing_;
};
} // namespace playlist::qt
