#include "ui/imgui/screens/settings/AboutPage.h"
#include "app/system/About.h"
#include "app/system/AppInfo.h"
#include "app/system/AsyncTasks.h"
#include "app/system/Notices.h"
#include "app/system/Platform.h"
#include "app/system/Updater.h"
#include "ui/imgui/panel/Icon.h"
#include "ui/imgui/panel/NewUi.h"
#include "ui/imgui/panel/UiCommon.h"
#include "ui/imgui/panel/UiCursor.h"
#include "ui/imgui/panel/UiFont.h"
#include "ui/imgui/panel/UiRender.h"
#include "ui/imgui/panel/UiSound.h"
#include "ui/imgui/panel/UiState.h"
#include "ui/imgui/panel/UiTheme.h"
#include "ui/imgui/panel/UiWidgets.h"
#include "ui/imgui/screens/shell/Logo.h"
#include "ui/imgui/screens/shell/MainWindow.h"
#include "ui/imgui/screens/shell/Page.h"

#include <iterator>
#include <string>

namespace AboutPage {

    namespace {
        using About::Link;

        constexpr int PROJECT_COUNT = (int) std::size(About::PROJECT);
        constexpr int THANKS_COUNT = (int) std::size(About::THANKS);
        constexpr int CREDIT_COUNT = (int) std::size(About::CREDITS);

        enum class UpdateState { Idle, Checking, Ready, Installing };

        AsyncTasks updateTasks;
        UpdateState updateState = UpdateState::Idle;

        constexpr float HERO_H = 72.0f;
        constexpr float LOGO = 32.0f;

        void openLink(const char* url) {
            UiSound::request(UiSound::PAGE);
            Platform::openUrl(url);
        }

        void tagline(float x, float y, bool blocked) {
            const float h = 16.0f;
            const std::string lead = "an ";
            const std::string link = "open-source";
            const std::string rest = " music player";
            UiRender::textY(lead, x, y, h, UiTheme::textMuted(), UiFont::MEDIUM, UiWidgets::TEXT_SMALL);
            float linkX = x + UiFont::width(lead, UiFont::MEDIUM, UiWidgets::TEXT_SMALL);
            float linkW = UiFont::width(link, UiFont::MEDIUM, UiWidgets::TEXT_SMALL);
            bool hovered = !blocked && NewUi::hit(linkX, y, linkW, h);
            float lit = UiState::motion("settings#about#source", hovered ? 1.0f : 0.0f, 20.0f);
            uint32_t ink = UiRender::mix(UiTheme::accentText(), UiTheme::accent(), lit);
            UiRender::textY(link, linkX, y, h, ink, UiFont::MEDIUM, UiWidgets::TEXT_SMALL);
            if (lit > 0.001f) {
                float saved = UiRender::alphaMul;
                UiRender::alphaMul = saved * lit;
                UiRender::hLine(linkX, linkX + linkW, y + h - 1.0f, ink);
                UiRender::alphaMul = saved;
            }
            UiRender::textY(rest, linkX + linkW, y, h, UiTheme::textMuted(), UiFont::MEDIUM, UiWidgets::TEXT_SMALL);
            if (hovered) {
                UiCursor::hand();
            }
            if (!blocked && NewUi::click(linkX, y, linkW, h)) {
                openLink(About::REPOSITORY_URL);
            }
        }

        void hero(float y, bool blocked) {
            float x = Page::columnLeft();
            Page::card(x, y, Page::columnWidth(), HERO_H);
            Logo::draw(x + 20.0f, y + (HERO_H - LOGO) * 0.5f, LOGO);
            float textX = x + 20.0f + LOGO + 14.0f;
            float titleY = y + (HERO_H - 24.0f - 2.0f - 16.0f) * 0.5f;
            Page::title(AppInfo::NAME, textX, titleY);
            tagline(textX, titleY + 26.0f, blocked);
        }

        void checkUpdate();

        void versionRow(float y, bool blocked) {
            Page::label("版本", y);
            std::string version = About::versionLabel();
            const bool busy = updateState == UpdateState::Checking || updateState == UpdateState::Installing;
            const std::string text = updateState == UpdateState::Installing ? "正在更新"
                    : updateState == UpdateState::Checking                  ? "检查中"
                                                                            : "检查更新";
            const float buttonWidth = Page::buttonWidth(text, Icon::REFRESH);
            const float buttonX = Page::controlRight() - buttonWidth;
            const float versionWidth = UiFont::width(version, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL);
            UiRender::textY(version, buttonX - 10.0f - versionWidth, y, Page::ROW_H, UiTheme::textSecondary(),
                            UiFont::MEDIUM, UiWidgets::TEXT_CONTROL);
            if (Page::button("settings#about#update", text, buttonX, y + (Page::ROW_H - Page::FIELD_H) * 0.5f,
                             buttonWidth, false, blocked || busy, Icon::REFRESH, Page::FIELD_H, busy)) {
                checkUpdate();
            }
        }

        void startInstall(std::int64_t runId, std::string branch) {
            if (updateState == UpdateState::Installing) {
                return;
            }
            updateState = UpdateState::Installing;
            updateTasks.run(
                    [runId, branch = std::move(branch)](std::stop_token token) -> AsyncTasks::Continuation {
                        Updater::InstallResult result =
                                Updater::install(runId, branch, token, [token](std::uint64_t, std::uint64_t) {
                                    return !token.stop_requested();
                                });
                        return [result] {
                            if (!result.started) {
                                updateState = UpdateState::Ready;
                                Notices::add(Notices::Kind::Failed, "更新失败：" + result.error, 5000);
                                return;
                            }
                            Notices::add(Notices::Kind::Done, "更新已下载，正在重启", 3000);
                            MainWindow::quitRequested = true;
                            MainWindow::closeRequested = true;
                        };
                    },
                    [](const std::string& error) -> AsyncTasks::Continuation {
                        return [error] {
                            updateState = UpdateState::Ready;
                            Notices::add(Notices::Kind::Failed, "更新失败：" + error, 5000);
                        };
                    });
        }

        void checkUpdate() {
            if (updateState == UpdateState::Checking || updateState == UpdateState::Installing) {
                return;
            }
            updateState = UpdateState::Checking;
            updateTasks.run(
                    [](std::stop_token token) -> AsyncTasks::Continuation {
                        Updater::CheckResult result = Updater::check(token);
                        return [result] {
                            if (!result.error.empty()) {
                                updateState = UpdateState::Idle;
                                Notices::add(Notices::Kind::Failed, "检查更新失败：" + result.error, 5000);
                            } else if (!result.newer) {
                                updateState = UpdateState::Idle;
                                Notices::add(Notices::Kind::Done, "当前已经是最新版本", 3000);
                            } else {
                                updateState = UpdateState::Ready;
                                Notices::offer(
                                        Notices::Kind::Info, "发现新版本", "更新", "稍后",
                                        [runId = result.runId, branch = result.branch] { startInstall(runId, branch); },
                                        10000);
                            }
                        };
                    },
                    [](const std::string& error) -> AsyncTasks::Continuation {
                        return [error] {
                            updateState = UpdateState::Idle;
                            Notices::add(Notices::Kind::Failed, "检查更新失败：" + error, 5000);
                        };
                    });
        }

        void linkRows(const char* prefix, const Link* links, int count, float y, bool blocked, int above) {
            float x = Page::columnLeft();
            float width = Page::columnWidth();
            for (int i = 0; i < count; i++) {
                const Link& link = links[i];
                float rowY = y + (float) i * Page::ROW_H;
                if (!Page::shown(rowY)) {
                    continue;
                }
                std::string id = std::string(prefix) + link.name;
                bool hovered = !blocked && NewUi::hit(x, rowY, width, Page::ROW_H);
                Page::rowHover(id, rowY, hovered, Page::rowCorners(i + above, count + above));
                Page::label(link.name, rowY);
                float amount = UiState::motion(id + "#icon", hovered ? 1.0f : 0.0f, 20.0f);
                float iconX = Page::controlRight() - 6.0f;
                UiWidgets::icon(Ui::glyph(Icon::EXTERNAL), iconX, rowY + Page::ROW_H * 0.5f,
                                UiRender::mix(UiTheme::textMuted(), UiTheme::textPrimary(), amount), 12.0f);
                float w = UiFont::width(link.value, UiFont::MEDIUM, UiWidgets::TEXT_CONTROL);
                UiRender::textY(link.value, iconX - 18.0f - w, rowY, Page::ROW_H, UiTheme::textMuted(), UiFont::MEDIUM,
                                UiWidgets::TEXT_CONTROL);
                if (!blocked && NewUi::click(x, rowY, width, Page::ROW_H)) {
                    openLink(link.url);
                }
            }
        }

        float linkCard(const char* caption, const char* prefix, const Link* links, int count, float y, bool blocked) {
            float height = Page::CAPTION_H + (float) count * Page::ROW_H;
            if (Page::shown(y, height)) {
                Page::caption(caption, y);
                Page::card(y + Page::CAPTION_H, count);
                linkRows(prefix, links, count, y + Page::CAPTION_H, blocked, 0);
            }
            return y + height + Page::GAP;
        }
    }

    void draw(bool covered) {
        updateTasks.poll();
        if (updateState == UpdateState::Checking || updateState == UpdateState::Installing) {
            UiState::keepAnimating();
        }
        constexpr int PROJECT_ROWS = PROJECT_COUNT + 1;
        constexpr float PROJECT_H = Page::CAPTION_H + (float) PROJECT_ROWS * Page::ROW_H;
        constexpr float CONTENT_H = HERO_H + PROJECT_H + 2.0f * Page::CAPTION_H +
                (float) (THANKS_COUNT + CREDIT_COUNT) * Page::ROW_H + 3.0f * Page::GAP;
        Page::Scroll body("settings#about", Page::top(),
                          MainWindow::contentBottom() - MainWindow::contentInset() - 14.0f, CONTENT_H);
        bool outside = body.begin();
        bool blocked = outside || covered;
        float y = body.top - body.offset;

        if (Page::shown(y, HERO_H)) {
            hero(y, blocked);
        }
        y += HERO_H + Page::GAP;
        if (Page::shown(y, PROJECT_H)) {
            float rowY = y + Page::CAPTION_H;
            Page::caption("项目", y);
            Page::card(rowY, PROJECT_ROWS);
            versionRow(rowY, blocked);
            linkRows("settings#project#", About::PROJECT, PROJECT_COUNT, rowY + Page::ROW_H, blocked, 1);
        }
        y += PROJECT_H + Page::GAP;
        y = linkCard("鸣谢", "settings#thanks#", About::THANKS, THANKS_COUNT, y, blocked);
        linkCard("开源组件", "settings#credit#", About::CREDITS, CREDIT_COUNT, y, blocked);
        body.end();
    }
}
