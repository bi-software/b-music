#include "ui/imgui/screens/artist/ArtistPage.h"
#include "ui/imgui/screens/music/SongSelection.h"
#include "app/music/Account.h"
#include "app/music/Artists.h"
#include "app/player/Player.h"
#include "app/system/Notices.h"
#include "ui/imgui/menu/MenuItems.h"
#include "ui/imgui/panel/Icon.h"
#include "ui/imgui/panel/NewUi.h"
#include "ui/imgui/panel/UiCommon.h"
#include "ui/imgui/panel/UiCursor.h"
#include "ui/imgui/panel/UiFont.h"
#include "ui/imgui/panel/UiRender.h"
#include "ui/imgui/panel/UiSelection.h"
#include "ui/imgui/panel/UiSound.h"
#include "ui/imgui/panel/UiState.h"
#include "ui/imgui/panel/UiTheme.h"
#include "ui/imgui/panel/UiWidgets.h"
#include "ui/imgui/screens/account/LoginDialog.h"
#include "ui/imgui/screens/music/MusicGrid.h"
#include "ui/imgui/screens/music/MusicRows.h"
#include "ui/imgui/screens/shell/MainWindow.h"
#include "ui/imgui/screens/shell/Page.h"
#include "ui/imgui/screens/shell/Segments.h"
#include "ui/imgui/screens/shell/SvgIcon.h"
#include "ui/imgui/screens/theme/ThemeEffects.h"

#include "imgui.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace ArtistPage {

    namespace {
        enum Tab { TAB_SONGS, TAB_ALBUMS, TAB_MVS, TAB_ABOUT, TAB_SIMILAR };

        constexpr float COVER = 172.0f;
        constexpr float TEXT_GAP = 28.0f;
        constexpr float TITLE_SIZE = 24.0f;
        constexpr float TITLE_H = 34.0f;
        constexpr float LINE_Y = 42.0f;
        constexpr float LINE_H = 24.0f;
        constexpr float BUTTON_H = 30.0f;
        constexpr float BUTTON_GAP = 10.0f;
        constexpr float TABS_GAP = 24.0f;
        constexpr float LIST_GAP = 14.0f;
        constexpr float ABOUT_LINE = 24.0f;
        constexpr float ABOUT_GAP = 12.0f;
        constexpr float LOAD_AHEAD = 600.0f;
        constexpr float STAT_SPACE = 16.0f;
        constexpr float SORT_SIZE = Segments::HEIGHT;
        constexpr float SORT_GAP = 8.0f;
        constexpr const char* SORT_MENU = "artist#sort#menu";

        struct View {
            int tab = TAB_SONGS;
            Artists::SongSort sort = Artists::SongSort::Hot;
            int playFrame = -1;
            std::uint64_t queue = 0;
            unsigned selection = 0;
        };

        std::unordered_map<std::int64_t, View> views;

        int songCount(const Artists::Detail& detail, const Artists::SongList& songs) {
            if (!songs.more) {
                return (int) songs.items.size();
            }
            return songs.total > 0 ? songs.total : detail.songCount;
        }

        void continuePlayAll(View& view, std::int64_t id, const Artists::SongList& songs) {
            if (view.playFrame < 0) {
                return;
            }
            int frame = ImGui::GetFrameCount();
            if (view.playFrame < frame - 1 || view.queue != Player::queueRevision() ||
                view.selection != Player::selectionRevision() || songs.items.empty()) {
                view.playFrame = -1;
                return;
            }
            view.playFrame = frame;
            if (songs.loading) {
                return;
            }
            if (!songs.problem.empty()) {
                view.playFrame = -1;
                Notices::add(Notices::Kind::Failed, "未能加载全部歌曲，请稍后重试", 3000);
            } else if (songs.more) {
                Artists::moreSongs(id, view.sort);
            } else {
                view.playFrame = -1;
                Player::playAll(songs.items);
            }
        }

        struct About {
            std::int64_t id = 0;
            float width = 0.0f;
            unsigned fonts = 0;
            std::vector<std::string> lines;
        };

        About about;

        const std::vector<std::string>& aboutLines(const Artists::Detail& detail, float width) {
            if (about.id != detail.id || about.width != width || about.fonts != UiFont::generation()) {
                about.id = detail.id;
                about.width = width;
                about.fonts = UiFont::generation();
                about.lines.clear();
                std::string clean;
                for (char c : detail.brief) {
                    if (c != '\r') {
                        clean += c;
                    }
                }
                for (const std::string& line : UiFont::wrap(clean, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL, width)) {
                    about.lines.push_back(line);
                }
            }
            return about.lines;
        }

        float stat(const std::string& label, int value, float x, float y) {
            if (value <= 0) {
                return x;
            }
            UiRender::textLine(label, x, y, LINE_H, UiTheme::textMuted(), UiFont::MEDIUM, UiWidgets::TEXT_SMALL);
            x += UiFont::width(label, UiFont::MEDIUM, UiWidgets::TEXT_SMALL) + 4.0f;
            std::string number = std::to_string(value);
            UiRender::textLine(number, x, y, LINE_H, UiTheme::textPrimary(), UiFont::MEDIUM, UiWidgets::TEXT_SMALL);
            return x + UiFont::width(number, UiFont::MEDIUM, UiWidgets::TEXT_SMALL) + STAT_SPACE;
        }

        void header(View& view, const Artists::Detail& detail, const Artists::SongList& songs, float left, float right,
                    float y, bool blocked) {
            constexpr float MULTI_W = 68.0f;
            float playW = Page::buttonWidth("播放全部", Icon::PLAY);
            float homeW = detail.userId > 0 ? Page::buttonWidth("个人主页", Icon::USER) : 0.0f;
            float actionsW = playW + Page::buttonWidth("已关注", Icon::CHECK) + MULTI_W + 2 * BUTTON_GAP;
            if (homeW > 0.0f) {
                actionsW += BUTTON_GAP + homeW;
            }
            bool compact = right - left < COVER + TEXT_GAP + actionsW;
            float cover = compact ? 128.0f : COVER;
            MusicRows::cover(detail.avatar, left, y, cover, cover * 0.5f, Icon::SINGER);
            float x = left + cover + (compact ? 16.0f : TEXT_GAP);
            float room = std::max(0.0f, right - x);
            UiSelection::textLine(UiFont::fitEnd(detail.name, UiFont::BOLD, TITLE_SIZE, room), x, y, TITLE_H,
                                  UiTheme::textPrimary(), UiFont::BOLD, TITLE_SIZE);
            float lineY = y + LINE_Y;
            if (!detail.alias.empty()) {
                UiSelection::textLine(UiFont::fitEnd(detail.alias, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL, room), x,
                                      lineY, LINE_H, UiTheme::textSecondary(), UiFont::MEDIUM, UiWidgets::TEXT_CONTROL);
                lineY += LINE_H;
            }
            if (!detail.identity.empty()) {
                UiSelection::textLine(UiFont::fitEnd(detail.identity, UiFont::MEDIUM, UiWidgets::TEXT_SMALL, room), x,
                                      lineY, LINE_H, UiTheme::textMuted(), UiFont::MEDIUM, UiWidgets::TEXT_SMALL);
                lineY += LINE_H;
            }
            float statX = stat("单曲", songCount(detail, songs), x, lineY);
            statX = stat("专辑", detail.albumCount, statX, lineY);
            stat("MV", detail.mvCount, statX, lineY);
            float actionsY = y + COVER - BUTTON_H;
            float cursor = compact ? left : x;
            bool pending = view.playFrame >= 0;
            if (Page::button("artist#play", pending ? "取消加载" : "播放全部", cursor, actionsY, playW, true,
                             blocked || songs.items.empty(), pending ? Icon::CLOSE : Icon::PLAY, BUTTON_H)) {
                if (pending) {
                    view.playFrame = -1;
                } else if (!songs.more) {
                    Player::playAll(songs.items);
                } else {
                    view.playFrame = ImGui::GetFrameCount();
                    view.queue = Player::queueRevision();
                    view.selection = Player::selectionRevision();
                    Artists::moreSongs(detail.id, view.sort);
                }
            }
            cursor += playW + BUTTON_GAP;
            bool on = detail.followed;
            std::string label = on ? "已关注" : "关注";
            int glyph = on ? Icon::CHECK : Icon::PLUS;
            float w = Page::buttonWidth(label, glyph);
            if (Page::button("artist#follow", label, cursor, actionsY, w, false, blocked, glyph, BUTTON_H)) {
                if (!Account::signedIn()) {
                    LoginDialog::open();
                } else {
                    Artists::follow(detail.id, !on);
                }
            }
            cursor += w + BUTTON_GAP;
            if (view.tab == TAB_SONGS) {
                SongSelection::entry("artist", cursor, actionsY, blocked, BUTTON_H);
                cursor += MULTI_W + BUTTON_GAP;
            }
            if (detail.userId > 0) {
                if (Page::button("artist#home", "个人主页", cursor, actionsY, homeW, false, blocked, Icon::USER,
                                 BUTTON_H)) {
                    MainWindow::showUser(detail.userId);
                }
            }
        }

        std::vector<Segments::Item> tabItems(const Artists::Detail& detail, const Artists::SongList& songs) {
            int count = songCount(detail, songs);
            return {{TAB_SONGS, "歌曲", Icon::MUSIC, 0, count > 0 ? std::to_string(count) : ""},
                    {TAB_ALBUMS, "专辑", Icon::ALBUM, 0,
                     detail.albumCount > 0 ? std::to_string(detail.albumCount) : ""},
                    {TAB_MVS, "MV", Icon::VIDEO, 0, detail.mvCount > 0 ? std::to_string(detail.mvCount) : ""},
                    {TAB_ABOUT, "歌手详情", Icon::INFO, 0, ""},
                    {TAB_SIMILAR, "相似歌手", Icon::USERS, 0, ""}};
        }

        void chooseSort(View& view, Artists::SongSort next, const std::string& scrollId, float tabsOffset) {
            if (view.sort == next) {
                return;
            }
            view.sort = next;
            view.playFrame = -1;
            if (SongSelection::active()) {
                SongSelection::toggle(SongSelection::Surface::Page);
            }
            if (Page::scrollOffset(scrollId) > tabsOffset) {
                Page::jumpTo(scrollId, tabsOffset);
            }
        }

        void sortButton(View& view, const std::string& scrollId, float tabsOffset, float x, float y, bool blocked) {
            bool menuOpen = NewUi::menuOwner == SORT_MENU;
            bool hovered = !blocked && NewUi::hit(x, y, SORT_SIZE, SORT_SIZE);
            float lit = UiState::motion("artist#sort#hover", hovered || menuOpen ? 1.0f : 0.0f, 18.0f);
            UiRender::roundRect(x, y, SORT_SIZE, SORT_SIZE, 8.0f, UiTheme::surfaceRaised());
            if (lit > 0.001f) {
                UiRender::roundRect(x, y, SORT_SIZE, SORT_SIZE, 8.0f, UiTheme::overlay(Ui::round(16.0f * lit)));
            }
            UiRender::outline(x, y, SORT_SIZE, SORT_SIZE, 8.0f, UiTheme::border(UiTheme::outlineSoft()));
            uint32_t ink = view.sort == Artists::SongSort::Time
                    ? UiTheme::accentText()
                    : UiRender::mix(UiTheme::textSecondary(), UiTheme::textPrimary(), lit);
            ThemeEffects::button("artist#sort", "button", x, y, SORT_SIZE, SORT_SIZE, 8.0f, 0xF, ink, hovered);
            SvgIcon::draw(SvgIcon::Shape::Sort, x + SORT_SIZE * 0.5f, y + SORT_SIZE * 0.5f, 15.0f, ink);
            if (hovered) {
                UiCursor::hand();
                if (!menuOpen) {
                    Page::tooltip(view.sort == Artists::SongSort::Time ? "排序：按创建时间" : "排序：按热度", x, y,
                                  SORT_SIZE, SORT_SIZE);
                }
            }
            if (!blocked && NewUi::click(x, y, SORT_SIZE, SORT_SIZE)) {
                UiSound::request(UiSound::TICK);
                NewUi::openMenu(
                        SORT_MENU,
                        [&view, scrollId, tabsOffset] {
                            MenuItems items;
                            auto option = [&](const char* label, Artists::SongSort sort) {
                                items.push_back(ActionMenuItem::make(label, 0, [&view, sort, scrollId, tabsOffset] {
                                                    chooseSort(view, sort, scrollId, tabsOffset);
                                                })->checkedIf([&view, sort] { return view.sort == sort; }));
                            };
                            option("按热度", Artists::SongSort::Hot);
                            option("按创建时间", Artists::SongSort::Time);
                            return items;
                        },
                        x, y + SORT_SIZE + 6.0f, 136.0f);
            }
        }

        std::vector<MusicGrid::Card> albumCards(const Artists::AlbumList& list) {
            std::vector<MusicGrid::Card> cards;
            for (const MusicSearch::Album& album : list.items) {
                MusicGrid::Card card;
                card.key = std::to_string(album.id);
                card.cover = album.cover;
                card.glyph = Icon::ALBUM;
                card.title = album.name;
                card.detail = MusicRows::day(album.published);
                cards.push_back(std::move(card));
            }
            return cards;
        }

        std::vector<MusicGrid::Card> mvCards(const Artists::MvList& list) {
            std::vector<MusicGrid::Card> cards;
            for (const MusicSearch::Mv& mv : list.items) {
                MusicGrid::Card card;
                card.key = std::to_string(mv.id);
                card.cover = mv.cover;
                card.glyph = Icon::VIDEO;
                card.title = mv.name;
                card.detail = mv.published.empty() ? MusicRows::clock(mv.durationMs) : mv.published;
                card.badge = MusicRows::amount(mv.plays);
                cards.push_back(std::move(card));
            }
            return cards;
        }

        std::vector<MusicGrid::Card> artistCards(const Artists::Similar& list) {
            std::vector<MusicGrid::Card> cards;
            for (const MusicSearch::Artist& artist : list.items) {
                MusicGrid::Card card;
                card.key = std::to_string(artist.id);
                card.cover = artist.avatar;
                card.round = true;
                card.glyph = Icon::SINGER;
                card.title = artist.name;
                card.detail = artist.alias;
                cards.push_back(std::move(card));
            }
            return cards;
        }
    }

    void open(std::int64_t id) {
        views[id] = {};
        if (NewUi::menuOwner == SORT_MENU) {
            NewUi::closeMenu();
        }
        Artists::open(id);
    }

    void draw(std::int64_t id) {
        View& view = views[id];
        const int tab = view.tab;
        const Artists::SongSort songSort = view.sort;
        float left = Page::left();
        float right = Page::right();
        float width = right - left;
        float top = Page::top();
        float bottom = MainWindow::contentBottom();
        const Artists::Detail& detail = Artists::get(id);
        if (detail.name.empty()) {
            view.playFrame = -1;
            float h = std::max(MusicGrid::STATUS_H, (bottom - top) * 0.6f);
            if (!detail.problem.empty()) {
                if (MusicGrid::footer("artist#load", detail.problem, false, false, std::string(), left, right,
                                      top + (h - MusicGrid::STATUS_H) * 0.5f, false)) {
                    Artists::open(id);
                }
            } else {
                Page::spinner((left + right) * 0.5f, top + h * 0.5f, 9.0f, UiTheme::accent());
            }
            return;
        }
        float tabsOffset = COVER + TABS_GAP;
        float bodyOffset = tabsOffset + Segments::HEIGHT + LIST_GAP;
        std::vector<MusicGrid::Card> cards;
        bool wide = false;
        float bodyH = 0.0f;
        const Artists::SongList& songs = Artists::songs(id, songSort);
        const Artists::AlbumList* albums = tab == TAB_ALBUMS ? &Artists::albums(id) : nullptr;
        const Artists::MvList* mvs = tab == TAB_MVS ? &Artists::mvs(id) : nullptr;
        const Artists::Similar* similar = tab == TAB_SIMILAR ? &Artists::similar(id) : nullptr;
        if (albums != nullptr) {
            cards = albumCards(*albums);
            bodyH = MusicGrid::height(cards.size(), width, false) +
                    MusicGrid::footerHeight(albums->loading || albums->more || !albums->problem.empty() ||
                                            cards.empty());
        } else if (mvs != nullptr) {
            cards = mvCards(*mvs);
            wide = true;
            bodyH = MusicGrid::height(cards.size(), width, true) +
                    MusicGrid::footerHeight(mvs->loading || mvs->more || !mvs->problem.empty() || cards.empty());
        } else if (similar != nullptr) {
            cards = artistCards(*similar);
            bodyH = MusicGrid::height(cards.size(), width, false) +
                    MusicGrid::footerHeight(similar->loading || !similar->problem.empty() || cards.empty());
        } else if (tab == TAB_ABOUT) {
            const std::vector<std::string>& lines = aboutLines(detail, width);
            bodyH = (detail.identity.empty() ? 0.0f : ABOUT_LINE + ABOUT_GAP) +
                    std::max<float>(1.0f, (float) lines.size()) * ABOUT_LINE + MusicGrid::END_GAP;
        } else {
            bool songFooter = songs.loading || songs.more || !songs.problem.empty() || songs.items.empty();
            bodyH = (float) songs.items.size() * MusicRows::ROW_H + MusicGrid::footerHeight(songFooter);
        }
        float contentH = bodyOffset + bodyH + MainWindow::contentInset();
        int playingRow = tab == TAB_SONGS ? MusicRows::playingIndex(songs.items) : -1;
        std::string scrollId = "artist#" + std::to_string(id) + "#" + std::to_string(tab);
        float safeBottom = bottom - MainWindow::contentInset();
        float viewH = std::max(0.0f, safeBottom - top);
        float maxScroll = std::max(0.0f, contentH - (bottom - top));
        bool canLocate = tab == TAB_SONGS && playingRow >= 0 && maxScroll > 1.0f;
        Page::Scroll scroll(scrollId, top, bottom, contentH, left, width);
        bool blocked = scroll.begin();
        MusicRows::Locate locate =
                MusicRows::prepareLocate("artist#locate", right, safeBottom, canLocate, false, Page::occluded());
        float y = top - scroll.offset;
        if (y + COVER > top) {
            header(view, detail, songs, left, right, y, blocked);
        }
        float tabsY = y + tabsOffset;
        if (tab != TAB_SONGS && NewUi::menuOwner == SORT_MENU) {
            NewUi::closeMenu();
        }
        if (tabsY + Segments::HEIGHT > top && tabsY < bottom) {
            bool showSort = tab == TAB_SONGS;
            float maxSegW = showSort ? std::max(0.0f, width - SORT_GAP - SORT_SIZE) : width;
            float segW = 0.0f;
            view.tab = Segments::draw("artist", tab, tabItems(detail, songs), left, tabsY, blocked, maxSegW, &segW);
            if (view.tab != tab) {
                view.playFrame = -1;
            }
            if (showSort) {
                sortButton(view, scrollId, tabsOffset, left + segW + SORT_GAP, tabsY, blocked);
            }
        }
        float bodyY = y + bodyOffset;
        if (albums != nullptr || mvs != nullptr || similar != nullptr) {
            int clicked = MusicGrid::draw("artist#grid", cards, left, bodyY, width, top, bottom, wide, blocked);
            if (clicked >= 0) {
                if (albums != nullptr) {
                    MainWindow::showAlbum(albums->items[(size_t) clicked].id);
                } else if (mvs != nullptr) {
                    MainWindow::showMv(mvs->items[(size_t) clicked].id);
                } else {
                    MainWindow::showArtist(similar->items[(size_t) clicked].id);
                }
            }
            float footY = bodyY + MusicGrid::height(cards.size(), width, wide);
            if (albums != nullptr) {
                if (MusicGrid::footer("artist#albums", albums->problem, albums->loading || albums->more, cards.empty(),
                                      "还没有专辑", left, right, footY, blocked)) {
                    Artists::moreAlbums(id);
                }
            } else if (mvs != nullptr) {
                if (MusicGrid::footer("artist#mvs", mvs->problem, mvs->loading || mvs->more, cards.empty(), "还没有 MV",
                                      left, right, footY, blocked)) {
                    Artists::moreMvs(id);
                }
            } else if (MusicGrid::footer("artist#similar", similar->problem, similar->loading, cards.empty(),
                                         "没有找到相似歌手", left, right, footY, blocked)) {
                Artists::retrySimilar(id);
            }
        } else if (tab == TAB_ABOUT) {
            float lineY = bodyY;
            if (!detail.identity.empty()) {
                UiSelection::textLine(UiFont::fitEnd(detail.identity, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL, width),
                                      left, lineY, ABOUT_LINE, UiTheme::textPrimary(), UiFont::MEDIUM,
                                      UiWidgets::TEXT_CONTROL);
                lineY += ABOUT_LINE + ABOUT_GAP;
            }
            const std::vector<std::string>& lines = aboutLines(detail, width);
            if (lines.empty()) {
                UiRender::textLine("暂无歌手介绍", left, lineY, ABOUT_LINE, UiTheme::textMuted(), UiFont::MEDIUM,
                                   UiWidgets::TEXT_CONTROL);
            }
            UiSelection::paragraph(lines, left, lineY, ABOUT_LINE, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL,
                                   detail.brief);
            for (size_t i = 0; i < lines.size(); i++) {
                float rowY = lineY + (float) i * ABOUT_LINE;
                if (rowY + ABOUT_LINE >= top && rowY <= bottom) {
                    UiRender::textLine(lines[i], left, rowY, ABOUT_LINE, UiTheme::textSecondary(), UiFont::MEDIUM,
                                       UiWidgets::TEXT_CONTROL);
                }
            }
        } else {
            MusicRows::songs("artist#" + std::to_string(detail.id) + "#" + std::to_string((int) songSort), songs.items,
                             left, bodyY, width, top, bottom, blocked || locate.hovered);
            if (SongSelection::loading(songs.more, !songs.problem.empty()) && !songs.loading) {
                Artists::moreSongs(id, songSort);
            }
            float footY = bodyY + (float) songs.items.size() * MusicRows::ROW_H;
            if (MusicGrid::footer("artist#songs", songs.problem, songs.loading || songs.more, songs.items.empty(),
                                  "还没有歌曲", left, right, footY, blocked)) {
                Artists::moreSongs(id, songSort);
            }
        }
        scroll.end();
        continuePlayAll(view, id, songs);
        if (MusicRows::drawLocate(locate, Page::occluded())) {
            Page::scrollTo(scrollId,
                           MusicRows::locateTarget(bodyOffset, playingRow, MusicRows::ROW_H, viewH, maxScroll));
            MusicRows::flashPlaying();
        }
        if (scroll.offset + (bottom - top) <= contentH - LOAD_AHEAD) {
            return;
        }
        if (tab == TAB_SONGS && songs.more && !songs.loading && songs.problem.empty()) {
            Artists::moreSongs(id, songSort);
        } else if (albums != nullptr && albums->more && !albums->loading && albums->problem.empty()) {
            Artists::moreAlbums(id);
        } else if (mvs != nullptr && mvs->more && !mvs->loading && mvs->problem.empty()) {
            Artists::moreMvs(id);
        }
    }
}
