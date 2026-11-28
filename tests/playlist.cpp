#include "core/playlist.hpp"
#include <stdexcept>
#include <iostream>
using namespace playlist;
void check(bool value) { if (!value) throw std::runtime_error("check failed"); }
int main() {
    MediaItem a{1,LocalFile{"/music/a.mp3"},{}}, b{3,LocalFile{"/music/b.mp3"},Metadata{"B"}}, c{4,RemoteMedia{"https://example.org"},{}};
    Playlist p({a,DirectoryEntry{2,"/music",{b,c}},DirectoryEntry{5,"/empty",{}},MediaItem{6,a.location,{}}});
    check(p.size()==4); check(p.at(0)->id==1); check(p.at(1)->id==3); check(p.at(2)->id==4); check(p.at(3)->id==6); check(!p.at(4));
    check(p.index_of(3)==1); check(!p.index_of(2)); check(!p.index_of(999));
    check(a.display_name()=="a.mp3"); check(b.display_name()=="B"); check(c.display_name()=="https://example.org");
    Playlist refreshed({a,DirectoryEntry{2,"/music",{MediaItem{7,LocalFile{"/music/new.mp3"},{}},b,c}}});
    check(refreshed.index_of(3)==2); check(p.index_of(3)==1); check(Playlist{}.size()==0);
    bool rejected=false; try { Playlist duplicate({a,a}); } catch (const std::invalid_argument&) { rejected=true; } check(rejected);
    std::cout << "Playlist tests passed\n";
}
