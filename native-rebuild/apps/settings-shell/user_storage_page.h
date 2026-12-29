#pragma once
#include "apps/settings-shell/ui/settings_page.h"
#include <array>
#include <filesystem>
#include <functional>
#include <utility>

namespace lume::remake {

class UserStoragePage final : public SettingsPage {
    using Path = std::filesystem::path;
public:
    struct Folder {
        Path current, pending;
        bool failed = false;
    };
    UserStoragePage(std::function<Folder(bool)> directory, std::function<bool(const Path&)> open,
                    std::function<HRESULT(bool,const Path&)> change)
        : directory_(std::move(directory)), open_(std::move(open)), change_(std::move(change)) {}

    void Paint(SettingsCanvas& c, PageBounds b, bool focused) override {
        SettingsPage::Paint(c, b, focused);
        for (std::size_t i = 0; i < display_.size(); ++i) {
            const auto r = rows_.GuideTarget(b, {0, i * 2});
            c.Text(display_[i].c_str(), c.detail.Get(), b.left + 108, r.top + b.scroll,
                b.right - 31, r.bottom + b.scroll, Palette{}.secondary);
            if (status_[i].simplified[0]) {
                const auto action = rows_.GuideTarget(b, {0, i * 2 + 1});
                c.Text(status_[i].For(language_), c.detail.Get(), b.left + 130, action.top + b.scroll,
                    b.right - 10, action.bottom + b.scroll, Palette{}.secondary);
            }
        }
    }
    labels::Text Error() const override { return error_; }
    void ReleaseGraphics() override { error_ = labels::Empty; }

private:
    static constexpr labels::Text Storage{L"存储位置", L"儲存位置", L"Storage locations"};
    static constexpr labels::Text OpenFailed{L"无法打开目录。", L"無法開啟目錄。", L"Could not open the folder."};
    static constexpr labels::Text Change{L"更改目录", L"變更目錄", L"Change folder"};
    static constexpr labels::Text Restart{L"重启 Lume 后生效", L"重新啟動 Lume 後生效", L"Applies after restart"};
    static constexpr labels::Text MoveFailed{L"迁移失败，仍使用原目录", L"移轉失敗，仍使用原目錄", L"Move failed. Using original folder."};
    static constexpr labels::Text Invalid{L"无法使用这个目录，请选择其他位置。", L"無法使用這個目錄，請選擇其他位置。",
        L"Cannot use this folder. Choose another location."};

    void Build() override {
        rows_.Group(Storage);
        for (const bool wallpaper : {false, true}) {
            const auto folder = directory_(wallpaper);
            const bool moving = !folder.pending.empty() && !folder.failed;
            const auto& path = moving ? folder.pending : folder.current;
            const auto leaf = path.filename().wstring();
            const bool inherited = leaf.rfind(wallpaper ? L"Lume-Wallpapers-S-1-" : L"Lume-Data-S-1-",0) == 0;
            const bool standard = leaf.rfind(L"S-1-",0) == 0;
            display_[wallpaper] = inherited || standard ? path.parent_path() : path;
            const auto initial = standard ? display_[wallpaper].parent_path() : display_[wallpaper];
            status_[wallpaper] = folder.failed ? MoveFailed : moving ? Restart : labels::Empty;
            rows_.Disclosure(wallpaper ? labels::Wallpaper : labels::UserData,
                [this, current = folder.current] { error_ = open_(current) ? labels::Empty : OpenFailed; });
            rows_.Action(Change, [this, wallpaper, initial](int) {
                const auto result = change_(wallpaper, initial);
                if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return true;
                error_ = FAILED(result) ? Invalid : labels::Empty;
                if (SUCCEEDED(result)) RebuildAfterCommit();
                return SUCCEEDED(result);
            });
        }
    }

    std::function<Folder(bool)> directory_;
    std::function<bool(const Path&)> open_;
    std::function<HRESULT(bool,const Path&)> change_;
    std::array<Path, 2> display_;
    std::array<labels::Text, 2> status_{};
    labels::Text error_ = labels::Empty;
};
}
