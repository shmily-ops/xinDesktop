// Painting, layout and page-navigation methods split out of settings-shell main.cpp.
#include "apps/settings-shell/settings_shell_impl.h"

namespace lume::remake::settings_shell_detail {

void SettingsShell::PaintNavigationSelection(float height, float sidebar) {
        float top = 0, rowHeight = 0;
        bool visible = false;
        std::size_t index = 0;
        for (const auto* item : navigation_.Visible()) {
            if (item->page == Section(navigation_.Current()) || item->page == navigation_.Current()) {
                rowHeight = NavigationRowHeight(height);
                top = NavigationRowTop(index,height);
                visible = true;
                break;
            }
            ++index;
        }
        const auto duration = animationsEnabled_ ? MotionValue::Duration(210) : MotionValue::Duration(0);
        const auto retarget = [&](MotionValue& motion, float value) {
            if (motion.Initialized() && motion.Target() != value)
                motion.Snap(motion.Value(lastNavigationFrame_));
            motion.Retarget(value, frameTime_, duration);
        };
        if (visible) {
            retarget(navigationTop_, top);
            retarget(navigationHeight_, rowHeight);
        }
        retarget(navigationOpacity_, visible ? 1.f : 0.f);
        lastNavigationFrame_ = frameTime_;
        const float opacity = navigationOpacity_.Value(frameTime_);
        if (opacity <= 0.f) return;
        auto color = active_ ? Palette{}.selected : D2D1::ColorF(0xD8D7DA);
        color.a *= opacity;
        const float y = navigationTop_.Value(frameTime_);
        ui_.target->PushAxisAlignedClip(
            D2D1::RectF(0.f, SearchTop + SearchHeight + 6.f, sidebar, height - 6.f),
            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        ui_.FillRoundRect(10.f, y, sidebar - 10.f, y + navigationHeight_.Value(frameTime_), 8.f, color);
        ui_.target->PopAxisAlignedClip();
    }

void SettingsShell::PaintToolbar(float sidebar, float width) {
        const Palette palette;
        const float left = sidebar + 10.0f;
        const float top = 8.0f;
        const float right = sidebar + 82.0f;
        const float bottom = 42.0f;
        ui_.FillRoundRect(left, top + 1.0f, right, bottom + 1.5f, 17.0f,
            D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.045f));
        ui_.FillRoundRect(left, top, right, bottom, 17.0f, D2D1::ColorF(0xF5F5F7));
        ui_.DrawRoundRect(left + 0.5f, top + 0.5f, right - 0.5f, bottom - 0.5f, 16.5f,
            D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.06f));
        ui_.FillRect(sidebar + 45.5f, top + 9.0f, sidebar + 46.5f, bottom - 9.0f, palette.divider);
        ui_.DrawChevron(sidebar + 28.0f, 25.0f, true, navigation_.CanGoBack(), palette);
        ui_.DrawChevron(sidebar + 64.0f, 25.0f, false, navigation_.CanGoForward(), palette);
        if (navigation_.Current() == Page::General) return;
        const auto title = PageTitle(navigation_.Current());
        // A long settings page can leave an error at the end of the list off screen.
        const auto error = *nameEditor_.Error().simplified ? nameEditor_.Error() :
            (activePage_ ? activePage_->Error() : labels::Empty);
        const float titleBottom = *error.simplified ? 31.f : ToolbarHeight;
        ui_.Text(Tr(title), ui_.title.Get(), sidebar + 94.0f, 0.0f,
            width - ContentPadding, titleBottom, palette.text);
        if (*error.simplified) ui_.Text(Tr(error), ui_.note.Get(), sidebar + 94.f, 29.f,
            width - ContentPadding, ToolbarHeight, D2D1::ColorF(0xC6342B));
    }

float SettingsShell::PageHeight() const {
        RECT client{};
        GetClientRect(hwnd_, &client);
        return client.bottom * 96.0f / Dpi();
    }

lume::remake::PageBounds SettingsShell::Bounds() const {
        RECT client{};
        GetClientRect(hwnd_, &client);
        if (activePage_ == &wallpaperPage_) return {0.f, client.right * 96.f / Dpi() - SidebarDip(), PageHeight(), pageScroll_};
        return {SidebarDip() + 21.f, client.right * 96.f / Dpi() - 20.5f, PageHeight(), pageScroll_};
    }

void SettingsShell::RefreshPage() {
        pageScroll_ = std::clamp(pageScroll_, 0.f, MaxPageScroll());
        nameEditor_.Layout(Bounds(), searchFont_, searchLineHeight_);
        SyncWallpaperQuery();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

float SettingsShell::MaterialEntryTop() const {
        const float errorHeight = ApplicationSettingsErrorMessage().empty() ? 0.f : 24.f;
        return GeneralOptionsBottom + errorHeight + GeneralGroupGap + GeneralHeadingHeight;
    }

float SettingsShell::UserDataEntryTop() const {
        return MaterialEntryTop() + GeneralDetailRowHeight + GeneralGroupGap + GeneralHeadingHeight;
    }

float SettingsShell::MaxPageScroll() const {
        float bottom = 0.0f;
        if (activePage_) bottom = activePage_->Bottom(Bounds());
        if (navigation_.Current() == Page::General) bottom = UserDataEntryTop() + GeneralDetailRowHeight;
        if (navigation_.Current() == Page::About) bottom = AboutSystemRowsTop + 2 * AboutRowHeight;
        return std::max(0.0f, bottom + 12.0f - PageHeight());
    }

int SettingsShell::ContentRowAt(float x, float y) const {
        if (y < ToolbarHeight) return -1;
        y += pageScroll_;
        RECT client{};
        GetClientRect(hwnd_, &client);
        const float right = client.right * 96.0f / Dpi() - 20.5f;
        if (x < SidebarDip() + 21.0f || x > right) return -1;
        if (navigation_.Current() == Page::General) {
            if (y >= GeneralRowsTop && y < GeneralRowsTop + GeneralRowHeight)
                return static_cast<int>((y - GeneralRowsTop) / GeneralRowHeight);
            if (applicationSettings_ && !applicationSettingsBusy_ &&
                lume::remake::HitGroupReset(right, GeneralOptionsHeadingTop, textRenderingLanguage_, x, y)) return 3;
            if (y >= GeneralOptionsTop && y < GeneralOptionsTop + GeneralPreferenceRowHeight) return 4;
            if (y >= GeneralStartupTop && y < GeneralStartupTop + GeneralStartupHeight) return 5;
            if (y >= GeneralLocationTop && y < GeneralOptionsBottom) return 6;
            const float entry = MaterialEntryTop();
            if (y >= entry && y < entry + GeneralDetailRowHeight) return 7;
            const float data = UserDataEntryTop();
            if (y >= data && y < data + GeneralDetailRowHeight) return 8;
            return -1;
        }
        return -1;
    }

void SettingsShell::OpenLanguageMenu() {
        if (languagePopupOpen_ || !applicationSettings_ || applicationSettingsBusy_) return;
        FinishPageTransition();
        UpdateWindow(hwnd_);
        const auto bounds = Bounds();
        RECT anchor{DipToPixelInt(bounds.right - 145.f, Dpi()),
            DipToPixelInt(GeneralOptionsTop - pageScroll_, Dpi()),
            DipToPixelInt(bounds.right, Dpi()),
            DipToPixelInt(GeneralOptionsTop + GeneralPreferenceRowHeight - pageScroll_, Dpi())};
        MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
        std::vector<std::wstring> options;
        int selected = 0;
        for (std::size_t index = 0; index < LanguageNames.size(); ++index) {
            options.emplace_back(LanguageNames[index]);
            if (applicationSettingsPreferences_.language == LanguageCodes[index])
                selected = static_cast<int>(index);
        }
        languagePopupOpen_ = true;
        const int selection = lume::remake::TrackChoiceMenu(hwnd_, anchor, options, selected, textRenderingLanguage_);
        languagePopupOpen_ = false;
        if (IsWindow(hwnd_) && navigation_.Current() == Page::General &&
            selection >= 0 && selection < static_cast<int>(LanguageCodes.size()))
            SetLanguage(LanguageCodes[static_cast<std::size_t>(selection)]);
    }

void SettingsShell::SetLanguage(const char* language) {
        if (!applicationSettings_ || applicationSettingsBusy_ || !language) return;
        lume::ui::ApplicationSettingsPageCommand command;
        command.action = lume::ui::ApplicationSettingsAction::Language;
        command.language = language;
        languagePopupOpen_ = false;
        focusedRow_ = -1;
        applicationSettings_->HandlePage(command, hwnd_);
        RefreshApplicationSettings();
    }

void SettingsShell::SetAutostart(bool enabled) {
        if (!applicationSettings_ || applicationSettingsBusy_) return;
        if (!startupUpgradeError.empty()) {
            startupUpgradeError = lume::remake::PrepareStartupUpgrade(
                lume::platform::windows::ApplicationSettingsExecutablePath(), enabled).error;
            if (!startupUpgradeError.empty()) {
                InvalidateRect(hwnd_, nullptr, FALSE);
                return;
            }
        }
        lume::ui::ApplicationSettingsPageCommand command;
        command.action = lume::ui::ApplicationSettingsAction::Autostart;
        command.flag = enabled;
        applicationSettings_->HandlePage(command, hwnd_);
        RefreshApplicationSettings();
    }

bool SettingsShell::SavePerformance(const lume::remake::PerformancePage::Settings& settings) {
        if (!applicationSettings_ || applicationSettingsBusy_ || applicationSettings_->HasWork()) return false;
        lume::ui::ApplicationSettingsPageCommand command;
        command.action = lume::ui::ApplicationSettingsAction::PerformanceSettings;
        command.performanceSettings = settings;
        if (!applicationSettings_->HandlePage(command, hwnd_) || !applicationSettings_->HasWork()) return false;
        applicationSettingsBusy_ = savingPerformance_ = true;
        performancePage_.SetStatus(true);
        return true;
    }

std::wstring SettingsShell::LanguageName() const {
        for (std::size_t index = 0; index < LanguageCodes.size(); ++index) {
            if (applicationSettingsPreferences_.language == LanguageCodes[index])
                return LanguageNames[index];
        }
        return LanguageNames[0];
    }

std::wstring SettingsShell::ApplicationSettingsErrorMessage() const {
        if (!startupUpgradeError.empty()) return Tr(labels::StartupMigrationFailed);
        if (applicationSettingsError_.empty() && startupDisabled_ && applicationSettingsPreferences_.autostart)
            return Tr(labels::StartupDisabled);
        if (applicationSettingsError_.empty() || applicationSettingsError_ == "cancelled") return {};
        if (applicationSettingsError_ == "autostart-conflict")
            return Tr(labels::StartupConflict);
        if (applicationSettingsError_ == "autostart-other-installation")
            return Tr(labels::StartupOtherInstallation);
        if (applicationSettingsError_ == "autostart-read")
            return Tr(labels::StartupReadFailed);
        if (applicationSettingsError_ == "autostart-rollback" || applicationSettingsError_ == "autostart-write")
            return Tr(labels::StartupSaveFailed);
        if (applicationSettingsError_ == "autostart-command")
            return Tr(labels::StartupPathFailed);
        if (applicationSettingsError_ == "preferences-save")
            return Tr(labels::SettingsSaveFailed);
        if (applicationSettingsError_ == "language-invalid")
            return Tr(labels::InvalidLanguage);
        if (applicationSettingsError_ == "busy") return Tr(labels::SettingsBusy);
        return Tr(labels::SettingsUnavailable);
    }

void SettingsShell::StartNameEdit(float center, const std::wstring& value, lume::remake::InlineNameEditor::Save save) {
        FinishPageTransition();
        pageScroll_ = std::clamp(pageScroll_, std::max(0.f, center + 20.f - PageHeight()),
            std::max(0.f, center - ToolbarHeight - 20.f));
        if (!nameEditor_.Begin(hwnd_, center, value, std::move(save), Bounds(), searchFont_, searchLineHeight_, layered_)) {
            if (activePage_) activePage_->SetError(true);
        }
    }

void SettingsShell::EditIslandNumber(float center, int current, int low, int high, lume::remake::SettingsRows::Commit commit) {
        FinishPageTransition();
        const auto value = std::to_wstring(current);
        const auto range = std::to_wstring(low) + L"–" + std::to_wstring(high);
        numericError_ = std::wstring(Tr({L"请输入整数：", L"請輸入整數：", L"Enter a whole number: "})) + range;
        const auto save = [this,current,low,high,commit=std::move(commit)](const std::wstring& text) -> labels::Text {
            const auto message = numericError_.c_str();
            const labels::Text invalid{message, message, message};
            if (text.empty() || text.size()>4 || text.find_first_not_of(L"0123456789")!=std::wstring::npos) return invalid;
            const int next = std::stoi(text);
            if (next < low || next > high) return invalid;
            if (next == current) return labels::Empty;
            if (!commit(next)) return labels::SettingsSaveFailed;
            islandFeaturesPage_.Refresh(textRenderingLanguage_);
            RefreshPage();
            return labels::Empty;
        };
        pageScroll_=std::clamp(pageScroll_,std::max(0.f,center+20.f-PageHeight()),std::max(0.f,center-ToolbarHeight-20.f));
        if (!nameEditor_.Begin(hwnd_,center,value,save,Bounds(),searchFont_,searchLineHeight_,layered_,true))
            islandFeaturesPage_.SetError(true);
    }

void SettingsShell::EditOrganizerName(float center) {
        const auto state = desktopWidgets_.State(Widget::Organizer);
        const auto id = state.value("selectedCollectionId", "");
        const auto original = state.value("title", "");
        if (id.empty()) return;
        StartNameEdit(center, lume::text::Wide(original), [this, id, original](const std::wstring& value) {
            try {
                const auto title = lume::organizer::SanitizeTitle(lume::text::Utf8(value));
                if (!title) return labels::InvalidOrganizerName;
                if (!desktopWidgets_.RenameOrganizer(id, original, lume::text::Wide(*title)))
                    return labels::SettingsSaveFailed;
            } catch (...) { return labels::InvalidOrganizerName; }
            if (activePage_) activePage_->Refresh(textRenderingLanguage_);
            return labels::Empty;
        });
    }

void SettingsShell::ActivateContentRow(int row) {
        if (row < 0) return;
        if (navigation_.Current() == Page::General) {
            if (row == 0) SelectItem(Page::About);
            else if (row == 3) {
                if (!applicationSettings_ || applicationSettingsBusy_ || applicationSettings_->HasWork()) return;
                applicationSettings_->HandlePage({lume::ui::ApplicationSettingsAction::ResetLanguageAndAutostart}, hwnd_);
                RefreshApplicationSettings();
            } else if (row == 4) OpenLanguageMenu();
            else if (row == 5) SetAutostart(!applicationSettingsPreferences_.autostart);
            else if (row == 6) SelectItem(Page::Location);
            else if (row == 7) SelectItem(Page::Materials);
            else if (row == 8) SelectItem(Page::UserData);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

bool SettingsShell::HandleContentKey(WPARAM key) {
        if (wallpaperSearchEdit_) {
            if (key == VK_ESCAPE && !wallpaperPage_.Query().empty()) {
                SetWindowTextW(wallpaperSearchEdit_, L"");
                return true;
            }
            if (key == VK_TAB && (GetKeyState(VK_SHIFT) & 0x8000) && !(GetKeyState(VK_CONTROL) & 0x8000)) {
                SetFocus(wallpaperSearchEdit_);
                return true;
            }
        }
        if (activePage_ == &wallpaperPage_ && (key == VK_ESCAPE || key == VK_BACK)) {
            if (wallpaperPage_.DismissOverlay()) {
                RefreshPage();
                return true;
            }
            ExitWallpaper();
            return true;
        }
        if ((activePage_ == &islandWidgetsPage_ || activePage_ == &wallpaperSettingsPage_) &&
            activePage_->Dragging() && key != VK_ESCAPE)
            return true;
        if (key != VK_ESCAPE) FinishPageTransition();
        if (activePage_ != &wallpaperPage_ && !languagePopupOpen_ && (key == VK_NEXT || key == VK_PRIOR) && MaxPageScroll() > 0) {
            pageScroll_ = key == VK_NEXT ? MaxPageScroll() : 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return true;
        }
        if (activePage_) {
            if (key == VK_ESCAPE && !activePage_->Dragging() && Section(navigation_.Current()) != navigation_.Current()) {
                GoBack();
                return true;
            }
            if (!activePage_->Key(hwnd_, Bounds(), key, pageScroll_)) return false;
            RefreshPage();
            return true;
        }
        const int count = navigation_.Current() == Page::General ? 9 : 0;
        if (key == VK_ESCAPE && Section(navigation_.Current()) != navigation_.Current() && focusedRow_ < 0) {
            GoBack();
        } else if (navigation_.Current() == Page::About) {
            return false;
        } else if (key == VK_ESCAPE && focusedRow_ >= 0) {
            focusedRow_ = -1;
        } else if (key == VK_DOWN || key == VK_UP || key == VK_TAB) {
            const bool reverse = key == VK_UP || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0);
            if (count) {
                focusedRow_ = reverse ? (focusedRow_ <= 0 ? count - 1 : focusedRow_ - 1) : (focusedRow_ + 1) % count;
                // Rows 1 and 2 were the online updater and release notes.
                if (focusedRow_ == 1 || focusedRow_ == 2) focusedRow_ = reverse ? 0 : 3;
            }
            if (navigation_.Current() == Page::General) {
                const float tops[]{GeneralRowsTop, GeneralRowsTop + GeneralRowHeight,
                    GeneralRowsTop + GeneralRowHeight, GeneralOptionsHeadingTop,
                    GeneralOptionsTop, GeneralStartupTop, GeneralLocationTop, MaterialEntryTop(), UserDataEntryTop()};
                const float top = tops[focusedRow_];
                const float height = focusedRow_ == 3 ? 25.f :
                    focusedRow_ >= 7 ? GeneralDetailRowHeight : GeneralPreferenceRowHeight;
                const float above = top - ToolbarHeight - 6.f;
                const float below = top + height + 10.f - PageHeight();
                pageScroll_ = focusedRow_ == 0 ? 0.f :
                    std::clamp(std::min(above, std::max(pageScroll_, below)), 0.f, MaxPageScroll());
            }
        } else if ((key == VK_RETURN || key == VK_SPACE) && focusedRow_ >= 0) {
            ActivateContentRow(focusedRow_);
        } else return false;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }

void SettingsShell::PaintFocus(int index, float left, float top, float right, float bottom) {
        if (focusedRow_ == index && GetFocus() == hwnd_)
            ui_.DrawRoundRect(left + 1, top + 1, right - 1, bottom - 1, 10, Palette{}.selected, 1.5f);
    }

void SettingsShell::PaintGeneral(float left, float right) {
        const Palette palette;
        const float cx = (left + right) / 2;
        const auto card = D2D1::ColorF(0xF7F7F7);
        ui_.FillRoundRect(left, GeneralTop, right, GeneralTop + GeneralHeroHeight, 11, card);
        DrawGeneralIcon(ui_.target.Get(), GeneralIcon::Gear, cx - 22, GeneralTop + 12, 44);
        ui_.Text(Tr(labels::General), ui_.hero.Get(), left, GeneralTop + 60, right, GeneralTop + 88, palette.text);
        ui_.Text(Tr(labels::GeneralDescription), ui_.noteCentered.Get(),
            left + 30, GeneralTop + 85, right - 30, GeneralTop + 117, D2D1::ColorF(0x000000, 0.5f));

        const float aboutBottom = GeneralRowsTop + GeneralRowHeight;
        ui_.FillRoundRect(left, GeneralRowsTop, right, aboutBottom, 11, card);
        const float aboutCenter = GeneralRowsTop + GeneralRowHeight / 2;
        DrawGeneralIcon(ui_.target.Get(), GeneralIcon::Computer, left + 10, aboutCenter - 11, 22);
        ui_.Text(Tr(GeneralTitles[0]), ui_.body.Get(), left + 42, GeneralRowsTop, right - 32, aboutBottom, palette.text);
        ui_.Disclosure(right, aboutCenter);
        PaintFocus(0, left, GeneralRowsTop, right, aboutBottom);

        lume::remake::PaintGroupHeading(ui_, labels::Preferences, left + 2, right, GeneralOptionsHeadingTop,
            textRenderingLanguage_, true, focusedRow_ == 3 && GetFocus() == hwnd_,
            applicationSettings_ && !applicationSettingsBusy_);

        ui_.FillRoundRect(left, GeneralOptionsTop, right, GeneralOptionsBottom, 11.0f, card);
        ui_.Text(Tr(labels::Language), ui_.body.Get(), left + 10.0f, GeneralOptionsTop,
            right - 150.0f, GeneralOptionsTop + GeneralPreferenceRowHeight,
            applicationSettingsBusy_ ? palette.secondary : palette.text);
        const float languagePillRight = right - 10.0f;
        const float languagePillLeft = languagePillRight - 120.0f;
        const float languagePillTop = GeneralOptionsTop + (GeneralPreferenceRowHeight - 25.f) / 2;
        ui_.FillRoundRect(languagePillLeft, languagePillTop, languagePillRight,
            languagePillTop + 25.0f, 8.0f, D2D1::ColorF(0xE9E9EB));
        ui_.Text(LanguageName().c_str(), ui_.detail.Get(), languagePillLeft + 8.0f,
            languagePillTop, languagePillRight - 23.0f, languagePillTop + 25.0f,
            applicationSettingsBusy_ ? palette.secondary : palette.text);
        ui_.DrawChevron(languagePillRight - 12.0f, languagePillTop + 12.5f, false,
            !applicationSettingsBusy_, palette);
        PaintFocus(4, left, GeneralOptionsTop, right,
            GeneralOptionsTop + GeneralPreferenceRowHeight);

        ui_.Divider(left, GeneralStartupTop, right);
        ui_.Text(Tr(labels::Startup), ui_.body.Get(), left + 10.0f, GeneralStartupTop,
            right - 60.0f, GeneralStartupTop + GeneralStartupHeight,
            applicationSettingsBusy_ ? palette.secondary : palette.text);
        ui_.Toggle(right, GeneralStartupTop + GeneralStartupHeight / 2,
            applicationSettingsPreferences_.autostart, applicationSettingsBusy_, 0x1001);
        PaintFocus(5, left, GeneralStartupTop, right,
            GeneralStartupTop + GeneralStartupHeight);

        ui_.Divider(left, GeneralLocationTop, right);
        ui_.Text(Tr(labels::Location), ui_.body.Get(), left + 10.f, GeneralLocationTop,
            left + 125.f, GeneralOptionsBottom, palette.text);
        const auto place = lume::remake::LocationPage::DisplayName(desktopWidgets_.WeatherCity(), textRenderingLanguage_);
        ui_.Text(place.c_str(), ui_.detail.Get(), left + 130.f, GeneralLocationTop, right - 30.f,
            GeneralOptionsBottom, palette.secondary);
        ui_.Disclosure(right, GeneralLocationTop + GeneralPreferenceRowHeight / 2);
        PaintFocus(6, left, GeneralLocationTop, right, GeneralOptionsBottom);

        const auto error = ApplicationSettingsErrorMessage();
        if (!error.empty()) {
            ui_.Text(error.c_str(), ui_.note.Get(), left + 2.0f,
                GeneralOptionsBottom + 3.0f, right - 2.0f,
                GeneralOptionsBottom + 24.0f, D2D1::ColorF(0xC6342B));
        }
        const auto detail = [&](int row, float entry, labels::Text heading, labels::Text title) {
            const float bottom = entry + GeneralDetailRowHeight;
            lume::remake::PaintGroupHeading(ui_, heading, left + 2, right, entry - GeneralHeadingHeight,
                textRenderingLanguage_, false, false);
            ui_.FillRoundRect(left, entry, right, bottom, 11, card);
            ui_.Text(Tr(title), ui_.body.Get(), left + 10, entry, right - 32, bottom, palette.text);
            ui_.Disclosure(right, (entry + bottom) / 2);
            PaintFocus(row, left, entry, right, bottom);
        };
        detail(7, MaterialEntryTop(), labels::Materials, labels::Materials);
        detail(8, UserDataEntryTop(), labels::UserSettings, labels::UserData);
    }

void SettingsShell::PaintAboutRow(const wchar_t* label, const std::wstring& value, float left, float top, float right) {
        const Palette palette;
        ui_.Text(label, ui_.body.Get(), left + 10.0f, top,
            left + 116.0f, top + AboutRowHeight, palette.text);
        const std::wstring displayValue = value.empty() ? L"—" : value;
        ui_.Text(displayValue.c_str(), ui_.detail.Get(), left + 114.0f, top,
            right - 10.0f, top + AboutRowHeight, palette.secondary);
    }

void SettingsShell::PaintAbout(float left, float right) {
        const Palette palette;
        const float centerX = (left + right) * 0.5f;
        const auto card = D2D1::ColorF(0xF7F7F8);
        ui_.FillRoundRect(left, GeneralTop, right, GeneralTop + AboutDeviceCardHeight,
            11.0f, card);
        DrawGeneralIcon(ui_.target.Get(), GeneralIcon::Computer,
            centerX - AboutComputerIconSize / 2, GeneralTop + (AboutDeviceCardHeight - AboutComputerIconSize) / 2,
            AboutComputerIconSize);

        ui_.FillRoundRect(left, AboutDeviceRowsTop, right,
            AboutDeviceRowsTop + 4.0f * AboutRowHeight, 11.0f, card);
        PaintAboutRow(Tr(labels::DeviceName), aboutInfo_.computer, left, AboutDeviceRowsTop, right);
        ui_.Divider(left, AboutDeviceRowsTop + AboutRowHeight, right);
        PaintAboutRow(Tr(labels::Processor), aboutInfo_.cpu, left,
            AboutDeviceRowsTop + AboutRowHeight, right);
        ui_.Divider(left, AboutDeviceRowsTop + 2.0f * AboutRowHeight, right);
        PaintAboutRow(Tr(labels::Memory), aboutInfo_.ram, left,
            AboutDeviceRowsTop + 2.0f * AboutRowHeight, right);
        ui_.Divider(left, AboutDeviceRowsTop + 3.0f * AboutRowHeight, right);
        PaintAboutRow(Tr(labels::Graphics), aboutInfo_.gpu, left,
            AboutDeviceRowsTop + 3.0f * AboutRowHeight, right);

        ui_.Text(Tr(labels::System), ui_.semibold.Get(), left + 2.0f, AboutSystemHeadingTop,
            right - 2.0f, AboutSystemRowsTop, palette.text);
        ui_.FillRoundRect(left, AboutSystemRowsTop, right,
            AboutSystemRowsTop + 2.0f * AboutRowHeight, 11.0f, card);
        PaintAboutRow(Tr(labels::WindowsVersion), aboutInfo_.windows, left, AboutSystemRowsTop, right);
        ui_.Divider(left, AboutSystemRowsTop + AboutRowHeight, right);
        PaintAboutRow(Tr(labels::BuildNumber), aboutInfo_.build, left,
            AboutSystemRowsTop + AboutRowHeight, right);
    }

void SettingsShell::PaintPage(float width, float sidebar) {
        const float left = sidebar + 21.0f, right = width - 20.5f;
        if (right <= left) return;
        if (activePage_ == &wallpaperSettingsPage_) {
            const auto destination = wallpaperWindow_.DestinationWidth();
            const float target = destination ? destination * 96.f / Dpi() : width;
            wallpaperSettingsPage_.SetCoverViewport(target - SidebarWidthFor(target) - 41.5f,
                wallpaperPage_.Parked() ? &wallpaperPage_.Covers() : nullptr);
        }
        if (activePage_) activePage_->Paint(ui_, Bounds(), GetFocus() == hwnd_);
        else if (navigation_.Current() == Page::General) PaintGeneral(left, right);
        else if (navigation_.Current() == Page::About) PaintAbout(left, right);
    }

void SettingsShell::UseSystemCorners() {
        nameEditor_.Cancel();
        searchSurface_.OnMessage(searchEdit_, WM_SHOWWINDOW, FALSE);
        if (wallpaperSearchEdit_) wallpaperSearchSurface_.OnMessage(wallpaperSearchEdit_, WM_SHOWWINDOW, FALSE);
        ResetRenderTarget();
        const auto style = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, style & ~WS_EX_LAYERED);
        layered_ = false;
        const auto preference = DWMWCP_ROUND;
        DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof(preference));
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

void SettingsShell::FinishPageTransition() {
        pageTransition_.Snap(1.f);
        outgoingPage_.Reset();
    }

void SettingsShell::RefreshMotionPreference() {
        BOOL enabled = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
        animationsEnabled_ = enabled != FALSE;
        if (activePage_) activePage_->SetAnimationsEnabled(animationsEnabled_);
        if (!animationsEnabled_) {
            tour_.Snap();
            wallpaperWindow_.Finish(hwnd_);
            FinishPageTransition();
            navigationTop_.Snap(navigationTop_.Target());
            navigationHeight_.Snap(navigationHeight_.Target());
            navigationOpacity_.Snap(navigationOpacity_.Target());
            if (activePage_) activePage_->SnapAnimations();
        }
    }

ComPtr<ID2D1Bitmap> SettingsShell::CapturePage(float fromTop) {
        if (tour_.Active() || !animationsEnabled_ || !layered_ || !IsWindowVisible(hwnd_) ||
            IsIconic(hwnd_) || !ui_.target || !surface_.Pixels()) return {};
        const UINT dpi = Dpi();
        const int left = DipToPixelInt(SidebarDip(), dpi);
        const int top = DipToPixelInt(fromTop, dpi);
        const int width = static_cast<int>(surface_.Width()) - left;
        const int height = static_cast<int>(surface_.Height()) - top;
        if (width <= 0 || height <= 0) return {};
        const auto properties = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            static_cast<float>(dpi), static_cast<float>(dpi));
        const auto* pixels = surface_.Pixels() + static_cast<std::size_t>(top) * surface_.Width() + left;
        ComPtr<ID2D1Bitmap> image;
        if (FAILED(ui_.target->CreateBitmap(
                D2D1::SizeU(static_cast<UINT>(width), static_cast<UINT>(height)),
                pixels, surface_.Width() * 4, properties, image.GetAddressOf()))) return {};
        return image;
    }

void SettingsShell::StartPageTransition(int direction) {
        pageTransition_.Snap(1.f);
        outgoingPage_ = CapturePage(ToolbarHeight);
        if (!outgoingPage_) return;
        pageDirection_ = direction < 0 ? -1.f : 1.f;
        pageTransition_.Snap(0.f);
        pageTransition_.Retarget(1.f, MotionValue::Clock::now(), MotionValue::Duration(240));
    }

void SettingsShell::UpdateAnimationTimer() {
        const bool moving = IsWindowVisible(hwnd_) && !IsIconic(hwnd_) && animationsEnabled_ &&
            (tour_.Moving(frameTime_) || wallpaperWindow_.Moving() || pageTransition_.Active(frameTime_) || navigationTop_.Active(frameTime_) ||
             navigationHeight_.Active(frameTime_) || navigationOpacity_.Active(frameTime_) ||
             windowButtonHover_.Active(frameTime_) || ui_.HasAnimations(frameTime_) ||
             (activePage_ && activePage_->HasAnimations(frameTime_)));
        if (moving && !animationTimerRunning_) {
            // Step on the window's display vblank instead of a drifting 15 ms
            // timer: 60/120/144 Hz screens each get one aligned frame, and a
            // frame that takes too long never stacks up two extra ticks.
            animationClock_.Start(hwnd_, AnimationFrameMessage);
            animationTimerRunning_ = true;
        }
        if (!moving && animationTimerRunning_) {
            animationClock_.Pause();
            animationTimerRunning_ = false;
        }
    }

void SettingsShell::Paint() {
        RECT client{};
        GetClientRect(hwnd_, &client);
        if (client.right <= 0 || client.bottom <= 0) return;
        const UINT dpi = Dpi();
        if ((layered_ && !surface_.EnsureSize(client.right, client.bottom)) ||
            FAILED(ui_.EnsureRenderTarget(hwnd_, dpi, surface_.Dc()))) {
            if (layered_) UseSystemCorners();
            return;
        }
        const D2D1_SIZE_F size = ui_.target->GetSize();
        const float width = size.width;
        const float height = size.height;
        const float sidebar = SidebarDip();
        const Palette palette;
        frameTime_ = MotionValue::Clock::now();
        ui_.BeginFrame(frameTime_, animationsEnabled_, static_cast<std::uint64_t>(navigation_.Current()) + 1);

        D2D1_RECT_F destination{};
        if (tour_.Active() && activePage_!=&wallpaperPage_ && tour_.Current()!=Page::Guide) {
            // Keep space below the highlighted control. At the end of a short page
            // the card can flip above it instead. Re-evaluate on resize and reflow.
            const auto r = TourTarget();
            const float top = r.top+pageScroll_;
            const float extent = r.bottom-r.top;
            const float clearance = Tour::CardHeight(height)+32;
            float desired = std::clamp(top-89.f,0.f,MaxPageScroll());
            if (top-desired+extent+clearance > height && top-desired < clearance) {
                // A compact page can need extra room for the callout even when
                // its ordinary content does not scroll. EndTour restores the limit.
                desired = top >= clearance ? top-clearance : top+extent+clearance-height;
            }
            destination = r;
            destination.top = top-desired;
            destination.bottom = destination.top+extent;
            pageScroll_ = tourScrollFrom_+(desired-tourScrollFrom_)*tour_.Progress(frameTime_);
        }
        ui_.target->BeginDraw();
        ui_.target->Clear(palette.page);
        PaintSettings(width, height, sidebar, palette);
        // Draw hints with the same font fallback and DPI as the page labels.
        // Non-layered windows still use the EDIT's native cue banner.
        const bool sidebarCue = layered_ && searchSurface_.ShowCue(searchEdit_);
        const bool wallpaperCue = layered_ && wallpaperSearchSurface_.ShowCue(wallpaperSearchEdit_);
        const auto cueColor = D2D1::ColorF(0x5E6066);
        ui_.target->SetTransform(D2D1::Matrix3x2F::Identity());
        const auto drawSearchText = [&](HWND edit, const wchar_t* value, D2D1_COLOR_F color) {
            RECT text{};
            SendMessageW(edit, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&text));
            MapWindowPoints(edit, hwnd_, reinterpret_cast<POINT*>(&text), 2);
            const float unit = 96.f / dpi;
            ui_.Text(value, ui_.body.Get(), text.left * unit, text.top * unit, text.right * unit, text.bottom * unit, color);
        };
        if (sidebarCue || (tour_.Active() && !IsWindowVisible(searchEdit_)))
            drawSearchText(searchEdit_, Tr(labels::Search), cueColor);
        if (wallpaperCue || (tour_.Active() && wallpaperSearchEdit_ && !IsWindowVisible(wallpaperSearchEdit_))) {
            const auto& query = wallpaperPage_.Query();
            const bool hint = wallpaperCue || query.empty();
            drawSearchText(wallpaperSearchEdit_, hint ? Tr(labels::wall::Search) : query.c_str(), hint ? cueColor : palette.text);
        }
        if (tour_.Active()) {
            if (activePage_==&wallpaperPage_) destination = TourTarget();
            tour_.Paint(ui_,textRenderingLanguage_,width,height,sidebar,destination,PreviewOnly(),frameTime_);
        }
        if (noticeOpen_) ui_.FillRect(0,0,width,height,D2D1::ColorF(0x11141B,.215f));

        const HRESULT result = ui_.target->EndDraw();
        ui_.EndFrame();
        if (!pageTransition_.Active(frameTime_)) outgoingPage_.Reset();
        if (result == D2DERR_RECREATE_TARGET) {
            ResetRenderTarget();
            InvalidateRect(hwnd_, nullptr, FALSE);
        } else if (layered_) {
            if (FAILED(result)) { UseSystemCorners(); return; }
            searchSurface_.Draw(searchEdit_, surface_.Dc(), surface_.Pixels(), client.right, client.bottom, sidebarCue);
            nameEditor_.Composite(surface_.Dc(), surface_.Pixels(), client.right, client.bottom);
            if (wallpaperSearchEdit_)
                wallpaperSearchSurface_.Draw(wallpaperSearchEdit_, surface_.Dc(), surface_.Pixels(), client.right, client.bottom, wallpaperCue);
            if (!IsZoomed(hwnd_)) windowCorners_.Apply(surface_.Pixels(), client.right, client.bottom, dpi);
            if (!surface_.PresentFrame(hwnd_)) UseSystemCorners();
        }
        UpdateAnimationTimer();
    }

void SettingsShell::RefreshClockWeather() {
        if(!timeWidget_.NeedsWeather())return;
        const auto reading=desktopWidgets_.IslandWeather();
        lume::clock::Weather value;
        value.available=reading.available;value.failed=reading.failed;value.hasRange=reading.hasRange;
        value.isDay=reading.isDay;value.temperature=reading.temperature;value.low=reading.low;value.high=reading.high;
        value.city=reading.city;value.condition=reading.condition;
        timeWidget_.SetWeather(std::move(value));
    }

void SettingsShell::RequestLocation() {
        if (!desktopWidgets_.WeatherCity().empty()) return;
        locationNotice_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

bool SettingsShell::HitLocationNotice(float x, float y) const {
        if (!locationNotice_) return false;
        const auto b = Bounds();
        return x >= b.left && x <= b.right && y >= b.height - 65 && y < b.height - 16;
    }

void SettingsShell::PaintLocationNotice(const Palette& palette) {
        const auto b = Bounds();
        const float y = b.height - 40, button = b.right - 132;
        ui_.FillRoundRect(b.left, y - 24, b.right, y + 24, 12, D2D1::ColorF(0xEFF5FF));
        ui_.DrawRoundRect(b.left, y - 24, b.right, y + 24, 12, D2D1::ColorF(0xCCDFFF));
        ui_.Text(Tr(labels::LocationHint), ui_.body.Get(), b.left + 12, y - 18, button - 5, y + 18, palette.text);
        ui_.FillRoundRect(button, y - 14, b.right - 36, y + 14, 8, palette.selected);
        ui_.Text(Tr(labels::ChooseLocation), ui_.centered.Get(), button, y - 14, b.right - 36, y + 14, palette.white);
        ui_.SetBrush(palette.secondary);
        for (float d : {-4.f, 4.f})
            ui_.target->DrawLine({b.right - 22, y - d}, {b.right - 14, y + d}, ui_.brush.Get(), 1.5f);
    }

void SettingsShell::PaintSettings(float width, float height, float sidebar, const Palette& palette) {
        ui_.FillRect(0.0f, 0.0f, sidebar, height, palette.sidebar);
        ui_.FillRect(sidebar - 0.5f, 0.0f, sidebar + 0.5f, height, palette.divider);
        PaintWindowButtons();
        ui_.FillRoundRect(10.0f, SearchTop - 1.0f, sidebar - 10.0f, SearchTop + SearchHeight,
            14.5f, palette.search);
        if (searchFocused_)
            ui_.DrawRoundRect(8.5f, SearchTop - 1.5f, sidebar - 8.5f, SearchTop + SearchHeight + 1.5f,
                15.5f, D2D1::ColorF(0x3478F6, 0.58f), 2.5f);
        DrawSearchIcon(17.0f, SearchTop + 7.0f);
        const float navigationHeight = height;
        PaintNavigationSelection(navigationHeight, sidebar);
        PaintNavigation(navigationHeight, sidebar);
        if (navigation_.Current()==Page::Guide) return;
        if (activePage_ == &wallpaperPage_) {
            ui_.target->PushAxisAlignedClip(D2D1::RectF(sidebar, 0, width, height), D2D1_ANTIALIAS_MODE_ALIASED);
            wallpaperPage_.SetViewport(sidebar, wallpaperWindow_.Moving());
            wallpaperPage_.Paint(ui_, Bounds(), GetFocus() == hwnd_);
            ui_.target->SetTransform(D2D1::Matrix3x2F::Identity());
            ui_.target->PopAxisAlignedClip();
            return;
        }
        PaintToolbar(sidebar, width);
        ui_.target->PushAxisAlignedClip(D2D1::RectF(sidebar, ToolbarHeight, width, height),
            D2D1_ANTIALIAS_MODE_ALIASED);
        const float progress = pageTransition_.Value(frameTime_);
        const float travel = width - sidebar;
        if (outgoingPage_ && progress < 1.f) {
            const auto outgoingSize = outgoingPage_->GetSize();
            const float x = sidebar - pageDirection_ * travel * progress;
            ui_.target->DrawBitmap(outgoingPage_.Get(),
                D2D1::RectF(x, ToolbarHeight, x + outgoingSize.width, ToolbarHeight + outgoingSize.height));
        }
        const float incoming = outgoingPage_ ? pageDirection_ * travel * (1.f - progress) : 0.f;
        ui_.target->SetTransform(D2D1::Matrix3x2F::Translation(incoming, 0.f));
        ui_.FillRect(sidebar, ToolbarHeight, width, height, palette.page);
        ui_.target->SetTransform(D2D1::Matrix3x2F::Translation(incoming, -pageScroll_));
        PaintPage(width, sidebar);
        nameEditor_.Paint(ui_, Bounds());
        ui_.target->SetTransform(D2D1::Matrix3x2F::Identity());
        ui_.target->PopAxisAlignedClip();
        if (locationNotice_) PaintLocationNotice(palette);

    }

LRESULT SettingsShell::HitTest(LONG screenX, LONG screenY) const {
        POINT point{screenX, screenY};
        ScreenToClient(hwnd_, &point);
        RECT client{};
        GetClientRect(hwnd_, &client);
        const UINT dpi = Dpi();
        if (!IsZoomed(hwnd_)) {
            // The continuous curve clips most of the old 6 x 6 DIP resize targets.
            const LONG corner = DipToPixelInt(15.0f, dpi);
            const LONG border = DipToPixelInt(6.0f, dpi);
            if (point.y < corner && point.x < corner) return HTTOPLEFT;
            if (point.y < corner && point.x >= client.right - corner) return HTTOPRIGHT;
            if (point.y >= client.bottom - corner && point.x < corner) return HTBOTTOMLEFT;
            if (point.y >= client.bottom - corner && point.x >= client.right - corner) return HTBOTTOMRIGHT;
            if (point.x < border) return HTLEFT;
            if (point.x >= client.right - border) return HTRIGHT;
            if (point.y < border) return HTTOP;
            if (point.y >= client.bottom - border) return HTBOTTOM;
        }
        const float dipX = static_cast<float>(point.x) * 96.0f / static_cast<float>(dpi);
        const float dipY = static_cast<float>(point.y) * 96.0f / static_cast<float>(dpi);
        if (tour_.Active() && tour_.Hit(dipX,dipY)!=Tour::Action::None) return HTCLIENT;
        if (activePage_ == &wallpaperPage_) {
            if (HitWallpaperSearch(dipX, dipY)) return HTCLIENT;
            if (dipY < ToolbarHeight && dipX >= 86.f && !wallpaperPage_.Hit(Bounds(), dipX - SidebarDip(), dipY)) return HTCAPTION;
            return HTCLIENT;
        }
        const float sidebar = SidebarDip();
        if (dipY < ToolbarHeight && dipX >= sidebar + 14.0f && dipX <= sidebar + 80.0f)
            return HTCLIENT;
        if (dipY < 42.0f && dipX < 86.0f) return HTCLIENT;
        if (dipY < ToolbarHeight) return HTCAPTION;
        return HTCLIENT;
    }

void SettingsShell::OnClick(int x, int y) {
        const UINT dpi = Dpi();
        const float dipX = static_cast<float>(x) * 96.0f / static_cast<float>(dpi);
        const float dipY = static_cast<float>(y) * 96.0f / static_cast<float>(dpi);
        if (tour_.Active() && !(dipY<=42.f && dipX<86.f)) {
            TourClick(dipX,dipY);
            return;
        }
        if (nameEditor_.Click(dipX, dipY)) return;
        if (HitLocationNotice(dipX, dipY)) {
            locationNotice_ = false;
            if (dipX < Bounds().right - 33) SelectItem(Page::Location);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        locationNotice_ = false;
        if (HitWallpaperSearch(dipX, dipY)) {
            SetFocus(wallpaperSearchEdit_);
            return;
        }
        SetFocus(hwnd_);
        focusedRow_ = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
        const float sidebar = SidebarDip();
        if (activePage_ == &wallpaperPage_ && dipX < sidebar) wallpaperPage_.DismissOverlay();
        if (dipY <= 42.0f && dipX < 86.0f) {
            if (dipX < 38.0f) {
                SendMessageW(hwnd_, WM_CLOSE, 0, 0);
            } else if (dipX < 62.0f) {
                ShowWindow(hwnd_, SW_MINIMIZE);
            } else {
                ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
            }
            return;
        }
        if (activePage_ == &wallpaperPage_ && dipX >= sidebar) {
            wallpaperPage_.Click(hwnd_, Bounds(), dipX - sidebar, dipY);
            RefreshPage();
            return;
        }
        if (dipY >= 10.0f && dipY <= 40.0f &&
            dipX >= sidebar + 14.0f && dipX <= sidebar + 80.0f) {
            if (dipX < sidebar + 46.0f) GoBack();
            else GoForward();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }

        if (dipX >= sidebar) {
            FinishPageTransition();
            if (activePage_) {
                activePage_->Click(hwnd_, Bounds(), dipX, dipY);
                RefreshPage();
                return;
            }
            ActivateContentRow(ContentRowAt(dipX, dipY));
            return;
        }
        if (dipY < SearchTop + SearchHeight + 6.0f) return;
        if (const auto item=SidebarItemAt(dipY)) SelectItem(*item);
    }

void SettingsShell::SelectItem(Page page) {
        if (page == Page::Guide) { StartTour(); return; }
        if (tour_.Active() && tour_.Current()!=page) EndTour(false);
        const auto previous = navigation_.Current();
        if (!navigation_.Visit(page)) return;
        if (Section(page) == Page::Wallpaper && Section(previous) != Page::Wallpaper)
            wallpaperReturn_ = previous == Page::Guide ? Page::General : previous;
        int direction = 1;
        if (Section(previous) != Section(page))
            direction = static_cast<int>(Section(page)) > static_cast<int>(Section(previous)) ? 1 : -1;
        else if (page == Section(previous)) direction = -1;
        ShowPage(direction);
    }

void SettingsShell::GoBack() { if (navigation_.Back()) ShowPage(-1); }

void SettingsShell::GoForward() { if (navigation_.Forward()) ShowPage(1); }

void SettingsShell::ExitWallpaper() {
        if (navigation_.CanGoBack()) GoBack();
        else SelectItem(Section(wallpaperReturn_) == Page::Island && !island_.Enabled() ? Page::Island : wallpaperReturn_);
    }

void SettingsShell::SyncIslandFeatures(bool visible) {
        if (activePage_ != &islandFeaturesPage_ || visible == islandFeaturesVisible_) return;
        islandFeaturesVisible_ = visible;
        island_.SetFeaturesVisible(visible);
        if (visible) islandFeaturesPage_.Refresh(textRenderingLanguage_);
        else { nameEditor_.Cancel(); islandFeaturesPage_.Hide(); }
    }

void SettingsShell::SyncTodoVisibility(bool visible) {
        if (activePage_ != &todoPage_ || visible == todoPage_.Visible()) return;
        if (visible) {
            todoPage_.Show(hwnd_);
            todoPage_.Refresh(textRenderingLanguage_);
        } else todoPage_.Hide();
    }

void SettingsShell::WarmWallpaper() {
        if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)) return;
        const auto size=wallpaperWindow_.GallerySize(hwnd_);
        const float unit=96.f/Dpi(), width=size.cx*unit;
        wallpaperPage_.Warm(hwnd_,WallpaperImageMessage,
            {0,width-SidebarWidthFor(width),size.cy*unit,0},textRenderingLanguage_);
    }

void SettingsShell::SyncWallpaperVisibility(bool visible) {
        // The gallery and its settings share one local library projection.
        // Keep covers only while switching between these two pages.
        if (activePage_ == &wallpaperSettingsPage_) {
            if (visible) {
                if (!wallpaperPage_.Parked()) wallpaper_.Open(true);
                wallpaperSettingsPage_.DataChanged();
            } else {
                if (wallpaperPage_.Parked()) wallpaperPage_.Hide();
                else wallpaper_.Close();
            }
            return;
        }
        if (activePage_ != &wallpaperPage_) {
            if (!visible) wallpaperPage_.Hide();
            return;
        }
        if (visible) wallpaperPage_.Show(hwnd_, WallpaperImageMessage, navigation_.Current() == Page::WallpaperPreview);
        else wallpaperPage_.Hide();
        if (visible && wallpaperPage_.SearchVisible()) CreateWallpaperSearch();
        else ReleaseWallpaperSearch();
    }

void SettingsShell::ShowPage(int direction) {
        locationNotice_ = false;
        nameEditor_.Cancel();
        const bool gallery = Section(navigation_.Current()) == Page::Wallpaper;
        if (gallery || activePage_ == &wallpaperPage_) FinishPageTransition();
        else StartPageTransition(direction);
        SyncIslandFeatures(false);
        if (activePage_ == &todoPage_) todoPage_.Hide();
        const bool wallpaperSettings = navigation_.Current() == Page::WallpaperSettings;
        if (activePage_ == &wallpaperPage_ && !gallery) {
            ReleaseWallpaperSearch();
            if (wallpaperSettings) wallpaperPage_.Park();
            else wallpaperPage_.Hide();
        }
        if (activePage_ == &wallpaperSettingsPage_ && !gallery && !wallpaperSettings) {
            if (wallpaperPage_.Parked()) wallpaperPage_.Hide();
            else wallpaper_.Close();
        }
        if (activePage_ && activePage_ != &wallpaperPage_) activePage_->Leave(hwnd_);
        activePage_ = nullptr;
        pageScroll_ = 0.0f;
        if (gallery) {
            if (!wallpaperPage_.Parked()) WarmWallpaper();
            activePage_ = &wallpaperPage_;
            SyncWallpaperVisibility(IsWindowVisible(hwnd_) && !IsIconic(hwnd_));
        }
        if (navigation_.Current() == Page::WallpaperSettings) {
            activePage_ = &wallpaperSettingsPage_;
            SyncWallpaperVisibility(IsWindowVisible(hwnd_) && !IsIconic(hwnd_));
        }
        if (navigation_.Current() == Page::Island) activePage_ = &islandPage_;
        if (navigation_.Current() == Page::IslandWidgets) activePage_ = &islandWidgetsPage_;
        if (navigation_.Current() == Page::IslandFeatures) {
            activePage_ = &islandFeaturesPage_;
            SyncIslandFeatures(IsWindowVisible(hwnd_) && !IsIconic(hwnd_));
        }
        if (navigation_.Current() == Page::Materials) activePage_ = &materialPage_;
        if (navigation_.Current() == Page::UserData) activePage_ = &userStoragePage_;
        if (navigation_.Current() == Page::Location) activePage_ = &locationPage_;
        if (navigation_.Current() == Page::Performance) activePage_ = &performancePage_;
        if (navigation_.Current() == Page::Taskbar) activePage_ = &taskbarPage_;
        if (navigation_.Current() == Page::Dock) activePage_ = &dockPage_;
        if (navigation_.Current() == Page::DesktopIcons && desktopIconsPage_)
            activePage_ = desktopIconsPage_.get();
        if (navigation_.Current() == Page::DesktopWidgets) activePage_ = &desktopWidgetCatalogPage_;
        if (navigation_.Current() == Page::Todos) {
            activePage_ = &todoPage_;
            if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) todoPage_.Show(hwnd_);
        }
        if (const auto widget = WidgetForPage(navigation_.Current())) {
            if (*widget == Widget::Time) activePage_ = &timeWidgetPage_;
            else {
                auto& page = widgetPages_[static_cast<size_t>(*widget)];
                if (!page) page = std::make_unique<lume::remake::DesktopWidgetPage>(
                    *widget, desktopWidgets_, materialSettings_,
                    [this](float center) { EditOrganizerName(center); },
                    [this] { SelectItem(Page::Location); });
                activePage_ = page.get();
            }
        }
        if (activePage_) {
            activePage_->SetAnimationsEnabled(animationsEnabled_);
            activePage_->Refresh(textRenderingLanguage_);
        }
        if (gallery) PositionWallpaperSearch();
        if (navigation_.Current() == Page::About) aboutInfo_ = lume::remake::ReadAboutInfo();
        wallpaperWindow_.Set(hwnd_, gallery || activePage_ == &todoPage_, animationsEnabled_);
        pageScroll_ = std::min(pageScroll_, MaxPageScroll());
        focusedRow_ = -1;
        languagePopupOpen_ = false;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

LRESULT CALLBACK SettingsShell::SearchSubclass(HWND edit, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR subclassId, DWORD_PTR data) {
        auto* self = reinterpret_cast<SettingsShell*>(data);
        const bool wallpaper = subclassId == WallpaperSearchId;
        auto& surface = wallpaper ? self->wallpaperSearchSurface_ : self->searchSurface_;
        if (message == WM_KEYDOWN && !surface.Composing()) {
            if (SearchShortcut(wParam)) {
                self->FocusSearch();
                return 0;
            }
            if (wParam == VK_TAB && self->wallpaperSearchEdit_ && !(GetKeyState(VK_CONTROL) & 0x8000)) {
                const bool reverse = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                SetFocus(self->tour_.Active() ? self->hwnd_ : wallpaper ? (reverse ? self->searchEdit_ : self->hwnd_) :
                    (reverse ? self->hwnd_ : self->wallpaperSearchEdit_));
                return 0;
            }
            if (wParam == VK_ESCAPE && (wallpaper || !self->searchText_.empty())) {
                SetWindowTextW(edit, L"");
                if (wallpaper) SetFocus(self->hwnd_);
                return 0;
            }
            if (wParam == VK_RETURN) {
                if (!wallpaper && self->navigation_.Visible().size() == 1)
                    self->SelectItem(self->navigation_.Visible().front()->page);
                SetFocus(self->hwnd_);
                return 0;
            }
        }
        // TranslateMessage can already have posted the character to the
        // original EDIT before a navigation key transfers focus.
        if (message == WM_CHAR && !surface.Composing() && (wallpaper || self->wallpaperSearchEdit_) &&
            (wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == VK_TAB || wParam == 6)) return 0;
        if (message == WM_NCDESTROY) RemoveWindowSubclass(edit, SearchSubclass, subclassId);
        const auto result = DefSubclassProc(edit, message, wParam, lParam);
        surface.OnMessage(edit, message, wParam, self->layered_);
        return result;
    }

void SettingsShell::ResetRenderTarget() {
        if (activePage_ && activePage_->Dragging()) activePage_->Cancel(hwnd_);
        animationClock_.Pause();
        animationTimerRunning_ = false;
        FinishPageTransition();
        navigationTop_ = MotionValue{};
        navigationHeight_ = MotionValue{};
        navigationOpacity_ = MotionValue{};
        if (activePage_) activePage_->ReleaseGraphics();
        ui_.Reset();
        surface_.Release();
    }

void SettingsShell::ScrollAtCursor(short wheelDelta, POINT cursor) {
        ScreenToClient(hwnd_, &cursor);
        if (static_cast<float>(cursor.x) * 96.0f / static_cast<float>(Dpi()) >= SidebarDip()) {
            languagePopupOpen_ = false;
            if (activePage_ == &wallpaperSettingsPage_) {
                const float unit = 96.f / Dpi();
                if (wallpaperSettingsPage_.Wheel(Bounds(), cursor.x * unit, cursor.y * unit, wheelDelta)) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    return;
                }
            }
            const float delta = -static_cast<float>(wheelDelta) / WHEEL_DELTA * 64;
            if (activePage_ == &wallpaperPage_) wallpaperPage_.Wheel(delta, MaxPageScroll());
            else pageScroll_ = std::clamp(pageScroll_ + delta, 0.0f, MaxPageScroll());
            if (activePage_ == &todoPage_) {
                const float unit = 96.f / static_cast<float>(Dpi());
                todoPage_.Hover(Bounds(), cursor.x * unit, cursor.y * unit);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        RECT client{};
        GetClientRect(hwnd_, &client);
        const float height = static_cast<float>(client.bottom - client.top) * 96.0f / static_cast<float>(Dpi());
        const float rowHeight = NavigationRowHeight(height);
        const float total = static_cast<float>(navigation_.Visible().size()) * rowHeight + 3*NavigationGap(height);
        const float maxScroll = std::max(0.0f, total - (height - NavigationStart() - 8.0f));
        sidebarScroll_ = std::clamp(sidebarScroll_ -
            static_cast<float>(wheelDelta) / WHEEL_DELTA * rowHeight * 2.0f, 0.0f, maxScroll);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}  // namespace lume::remake::settings_shell_detail
