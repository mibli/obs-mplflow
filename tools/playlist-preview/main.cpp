#include "adapters/qt/playlist_model.hpp"
#include <QApplication>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <QWidget>
using namespace playlist;
using namespace std::chrono_literals;
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QWidget window; window.setWindowTitle("Playlist — standalone preview");
    auto* layout = new QVBoxLayout(&window);
    auto* status = new QLabel("Mock playback — double-click a media row", &window);
    auto* tree = new QTreeView(&window);
    auto* model = new qt::PlaylistModel(tree);
    auto track = [](ItemId id, const char* path, const char* title, std::chrono::milliseconds duration) {
        return MediaItem{id, LocalFile{path}, Metadata{title,"Example artist","CC BY 3.0","",duration}};
    };
    auto snapshot = std::make_shared<const Playlist>(std::vector<Entry>{
        track(1,"/music/intro.mp3","Intro",272s),
        DirectoryEntry{2,"/music/ambient",{track(3,"/music/ambient/one.mp3","Distant Echoes",238s),track(4,"/music/ambient/two.mp3","Ancient Mechanisms",254s)}},
        MediaItem{5,LocalFile{"/music/outro.mp3"},{}},
        MediaItem{6,RemoteMedia{"https://example.org/radio"},Metadata{"Remote stream"}}
    });
    model->setSnapshot(snapshot);
    tree->setModel(model); tree->setTreePosition(qt::PlaylistModel::Title); tree->setAlternatingRowColors(true);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows); tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tree->header()->setSectionResizeMode(qt::PlaylistModel::Title,QHeaderView::Stretch);
    tree->expandAll();
    QObject::connect(tree,&QTreeView::doubleClicked,&window,[=](const QModelIndex& i){
        if (auto id=model->mediaId(i)) { model->setPlaying(id); auto pos=snapshot->index_of(*id); if (pos) status->setText(QStringLiteral("Mock playing: ")+QString::fromStdString(snapshot->at(*pos)->display_name())); }
    });
    auto* stop = new QPushButton("Stop (mock)",&window);
    QObject::connect(stop,&QPushButton::clicked,&window,[=]{model->setPlaying(std::nullopt); status->setText("Stopped");});
    layout->addWidget(status); layout->addWidget(tree); layout->addWidget(stop);
    window.resize(850,420); window.show(); return app.exec();
}
