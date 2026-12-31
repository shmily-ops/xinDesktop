#include "apps/settings-shell/widgets/desktop_widget_controller.h"
#include "apps/settings-shell/widgets/desktop_widget_store.h"
#include "apps/settings-shell/widgets/desktop_music_widget.h"
#include "apps/settings-shell/material/material_settings.h"
#include "apps/shell/almanac_session.h"
#include "apps/shell/calendar_session.h"
#include "apps/shell/countdown_session.h"
#include "apps/shell/island_adapter.h"
#include "apps/shell/moments_session.h"
#include "apps/shell/organizer_session.h"
#include "apps/shell/performance_session.h"
#include "apps/shell/pomodoro_session.h"
#include "apps/shell/spectrum_session.h"
#include "apps/shell/today_todo_session.h"
#include "apps/shell/weather_session.h"
#include "apps/shell/widget_instances.h"
#include "apps/shell/widget_style_access.h"
#include "core/todo/todo_time.h"
#include "platform/windows/calendar/todo_sheet_window.h"
#include "platform/windows/widget_ui/foreground_lease.h"
#include "platform/windows/dynamic_island/system_media_session.h"
#include "platform/windows/reminder/local_reminder_runtime.h"
#include "platform/windows/text_util.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <type_traits>

namespace lume::remake {
namespace {
namespace win = platform::windows;
namespace scope = win::glass_scope;
namespace fs = std::filesystem;
using Widget = DesktopWidgetComponent;
using C = ui::PageCommand;
using Json = nlohmann::json;
using Reply = std::optional<std::wstring>;
template<class T> using Group = shell::WidgetInstances<T>;
template<class T> using Instances = std::unique_ptr<Group<T>>;

Json Decode(const std::wstring& message) {
    auto state = Json::parse(message.begin(), message.end(), nullptr, false);
    return state.is_object() ? std::move(state) : Json::object();
}

bool Accepted(const Reply& reply) {
    if (!reply) return false;
    const auto state = Decode(*reply);
    return !state.empty() && state.value("error", "").empty() &&
        (state.value("result", "") != "applied" || state.value("saved", false));
}

struct Binding {
    C enable{}, disable{};
    std::function<Reply(C)> apply;
    std::function<std::wstring()> state;
    std::function<uint32_t()> glassScope;
    std::function<void()> stop;
    bool enabled = false, running = false;
};
} // namespace

struct DesktopWidgetController::Impl {
    explicit Impl(DesktopWidgetController& controller) : host(controller) {}
    DesktopWidgetController& host;
    DesktopWidgetOptions options;
    std::map<Widget, Binding> bindings;
    std::set<Widget> deferred;
    bool todosUnavailable = false;
    std::shared_ptr<shell::TodoSession> todos;
    win::LocalSettingsFileStore files;
    std::unique_ptr<win::LocalReminderRuntime> reminders;
    Instances<shell::CalendarSession> calendars;
    Instances<shell::WeatherSession> weather;
    Instances<shell::PerformanceSession> performance;
    Instances<shell::AlmanacSession> almanac;
    Instances<shell::CountdownSession> countdown;
    Instances<shell::PomodoroSession> pomodoro;
    Instances<shell::MomentsSession> moments;
    Instances<shell::SpectrumSession> spectrum;
    Instances<DesktopMusicWidget> tracks;
    std::unique_ptr<shell::TodayTodoSession> checklist;
    std::unique_ptr<shell::OrganizerSession> organizer;
    std::unique_ptr<win::SystemMediaSession> media;
    win::TodoSheetWindow editor;
    bool weatherRequested = false, islandWeather = false, clockWeather = false, closing = false;
    bool updatingMusic = false;
    bool haveLastMusic = false;
    music::MusicSnapshot lastMusic;
    win::MusicDesktopCapabilities lastMusicCapabilities;
    std::wstring lastMusicLyric;
    ULONGLONG lastMusicAt = 0;
    std::string weatherCity;

    ~Impl() {
        closing = true;
        if (media && options.owner) KillTimer(options.owner, MusicTimer);
        if (reminders) reminders->Shutdown();
        editor.Close(false);
        if (todos) todos->SetChanged({});
        for (auto& pair : bindings) if (pair.second.stop) pair.second.stop();
    }

    void Open(Widget kind) {
        if (!closing && options.openSettings) options.openSettings(kind);
    }

    void Changed(Widget kind) {
        if (closing) return;
        const auto found = bindings.find(kind);
        if (found == bindings.end() || !found->second.state) return;
        auto& entry = found->second;
        const auto state = Decode(entry.state());
        const auto& settings = state.contains("calendar") ? state.at("calendar") : state;
        entry.enabled = settings.value("enabled", false);
        entry.running = settings.value("running", false);
        if (kind == Widget::Weather && weatherRequested) RefreshWeather();
        if (kind == Widget::Music && entry.running != static_cast<bool>(media)) {
            if (entry.running) {
                media = std::make_unique<win::SystemMediaSession>();
                if (options.musicChangedMessage) media->Watch(options.owner, options.musicChangedMessage);
                if (options.owner) SetTimer(options.owner, MusicTimer, 100, nullptr);
                UpdateMusic();
            } else {
                if (options.owner) KillTimer(options.owner, MusicTimer);
                media.reset();
            }
        }
        if (options.changed) options.changed(kind);
    }

    auto Notify(Widget kind) {
        return [this, kind](const std::wstring&, bool attention) {
            Changed(kind);
            if (attention) Open(kind);
        };
    }

    template<class T>
    bool Attach(T& widget, Widget kind, C enable, C disable) {
        auto& entry = bindings[kind];
        entry.enable = enable;
        entry.disable = disable;
        entry.state = [&widget] { return widget.State(); };
        entry.stop = [&widget] { widget.Shutdown(); };
        entry.glassScope = [&widget] { return widget.SelectedGlassScope(); };
        entry.apply = [&widget](C command) { return widget.HandlePage(command); };
        const bool ok = widget.Restore();
        Changed(kind);
        return ok;
    }

    template<class T>
    bool AttachGroup(Instances<T>& group, const std::string& path, Widget kind,
                     C first, C enable, C disable, uint32_t glass) {
        auto make = [this, &group, kind](std::string file, typename T::Notify notify) {
            auto open = [this, &group, kind, file] {
                group->Show(file);
                Open(kind);
            };
            if constexpr (std::is_same_v<T, shell::CalendarSession>) {
                auto session = std::make_unique<T>(options.instance, file, notify, open, todos,
                    shell::CalendarSession::Styles::WithoutTodoBoard);
                session->SetWeatherConsumer([this](bool) { SyncWeather(); });
                return session;
            } else if constexpr (std::is_same_v<T, shell::WeatherSession>) {
                auto session = std::make_unique<T>(options.instance, file, notify, open);
                session->ExcludeHourlyCurve();
                session->SetManualLocationOnly(options.openLocation);
                session->SetLocationHint(options.locationHint);
                // The primary instance is constructed first. Adopt the first
                // saved manual city, including an old secondary-only choice.
                const auto& saved = session->Snapshot().city;
                if (weatherCity.empty() && saved != "auto") weatherCity = saved;
                if (group) session->SetFallbackCity(weatherCity, true);
                return session;
            } else if constexpr (std::is_same_v<T, shell::CountdownSession>) {
                auto session = std::make_unique<T>(options.instance, file, notify, open);
                session->SetEditor([this](HWND owner, const countdown::Event& event, auto save) {
                    EditCountdown(owner, event, std::move(save));
                });
                return session;
            } else if constexpr (std::is_same_v<T, DesktopMusicWidget>) {
                auto session = std::make_unique<T>(options.instance, file, notify, open,
                    [this](const ui::MusicPageCommand& command) { ControlMusic(command); });
                session->SetMembership(host.member_, host.requestMembership_);
                return session;
            } else {
                return std::make_unique<T>(options.instance, file, notify, open);
            }
        };
        const auto enabled = [](const T& session) {
            if constexpr (std::is_same_v<T, shell::SpectrumSession> || std::is_same_v<T, shell::WeatherSession>)
                return session.Snapshot().window.enabled;
            else if constexpr (std::is_same_v<T, DesktopMusicWidget>) return session.Enabled();
            else return session.Snapshot().enabled;
        };
        group = std::make_unique<Group<T>>(path, first, enable, Notify(kind), make, enabled);
        group->SetOwner([this] { return options.owner; });
        if (glass) group->SetGlassKind(glass,
            [this](uint32_t id) { return !options.materials || options.materials->SaveCornerRadius(id, {}); },
            [this, kind] { Changed(kind); });
        group->SetCreateFailureHandler([this, kind] { Open(kind); });
        return Attach(*group, kind, enable, disable);
    }

    void CopyCorner(uint32_t from, uint32_t to) {
        if (!options.materials) return;
        const float radius = options.materials->CornerRadius(from, -1.f);
        options.materials->SaveCornerRadius(to, radius < 0 ? std::nullopt : std::optional<float>(radius));
    }

    void SyncReminders() {
        if (closing) return;
        if (reminders) { reminders->Refresh(); return; }
        const auto data = todos->Read();
        if (std::none_of(data.tasks.begin(), data.tasks.end(), [](const auto& task) {
            return !task.deletedAt && !task.completed && task.reminderAt.has_value();
        })) return;
        win::LocalReminderPorts ports;
        ports.read = [this] { return todos->Read(); };
        ports.time = &todos->Time();
        ports.now = win::WindowsLocalTime::NowMillis;
        ports.refreshTime = [this] { todos->RefreshTime(); };
        ports.openTask = [this](const std::string& id) {
            return Prepare(Widget::Calendar) && (*calendars)->OpenTodo(id);
        };
        reminders = std::make_unique<win::LocalReminderRuntime>(options.instance, files,
            todos->BaseDirectory() + "/local/reminder-ledger.json", std::move(ports));
        if (!reminders->Start()) reminders.reset();
    }

    void EnsureTodos() {
        if (todos) return;
        // A session without a storage path is read-only. Do not let a temporary
        // source failure create a new database that would win on the next boot.
        todos = std::make_shared<shell::TodoSession>(todosUnavailable ? std::string{} : Path(Widget::Calendar));
        todos->SetChanged([this] {
            if (closing) return;
            if (calendars) calendars->ForEach([](auto& session) { session.RefreshTodos(); });
            if (checklist) checklist->Refresh();
            SyncReminders();
            // The standalone task page may be open with no widget bindings.
            if (options.changed) options.changed(Widget::TodayTodo);
        });
        SyncReminders();
    }

    std::string Path(Widget kind) const {
        for (const auto& file : WidgetFiles)
            if (file.component == kind) return (fs::u8path(options.directory) / file.filename).u8string();
        return {};
    }

    bool Prepare(Widget kind) {
        if (closing || kind == Widget::Time || deferred.count(kind)) return false;
        if (bindings.count(kind)) return static_cast<bool>(bindings.at(kind).state);
        const auto path = Path(kind);
        if (path.empty()) return false;
        const auto open = [this, kind] { Open(kind); };
        const auto changed = [this, kind] { Changed(kind); };
        switch (kind) {
        case Widget::Calendar:
            EnsureTodos();
            return AttachGroup(calendars, path, kind, C::CalendarInstanceFirst, C::CalendarEnable,
                C::CalendarDisable, scope::Calendar);
        case Widget::Weather: {
            const bool ok = AttachGroup(weather, path, kind, C::WeatherInstanceFirst, C::WeatherEnable,
                C::WeatherDisable, scope::Weather);
            return SyncWeatherCity() && ok;
        }
        case Widget::TodayTodo:
            EnsureTodos();
            checklist = std::make_unique<shell::TodayTodoSession>(options.instance, path, Notify(kind), open, todos->Port());
            checklist->SetGlassHandlers([this](uint32_t from, uint32_t to) { CopyCorner(from, to); }, changed);
            return Attach(*checklist, kind, C::TodayTodoEnable, C::TodayTodoDisable);
        case Widget::Almanac:
            return AttachGroup(almanac, path, kind, C::AlmanacInstanceFirst, C::AlmanacEnable,
                C::AlmanacDisable, scope::Almanac);
        case Widget::Performance:
            return AttachGroup(performance, path, kind, C::PerformanceInstanceFirst, C::PerformanceEnable,
                C::PerformanceDisable, scope::Performance);
        case Widget::Music:
            return AttachGroup(tracks, path, kind, C::MusicWidgetInstanceFirst, C::MusicWidgetEnable,
                C::MusicWidgetDisable, scope::Music);
        case Widget::Spectrum:
            return AttachGroup(spectrum, path, kind, C::SpectrumInstanceFirst, C::SpectrumEnable,
                C::SpectrumDisable, scope::None);
        case Widget::Pomodoro:
            return AttachGroup(pomodoro, path, kind, C::PomodoroInstanceFirst, C::PomodoroEnable,
                C::PomodoroDisable, scope::Pomodoro);
        case Widget::Moments:
            return AttachGroup(moments, path, kind, C::MomentsInstanceFirst, C::MomentsEnable,
                C::MomentsDisable, scope::Moments);
        case Widget::Countdown:
            return AttachGroup(countdown, path, kind, C::CountdownInstanceFirst, C::CountdownEnable,
                C::CountdownDisable, scope::Countdown);
        case Widget::Organizer: {
            organizer = std::make_unique<shell::OrganizerSession>(options.instance, path, Notify(kind), open,
                nullptr, shell::OrganizerSession::OpenTarget{}, shell::OrganizerSession::DragTargets{}, options.automaticDesktop,
                std::vector<std::wstring>{}, shell::OrganizerSession::ShellContextMenu{}, 100);
            organizer->SetGlassHandlers([this](uint32_t to) { CopyCorner(scope::Organizer, to); }, changed);
            organizer->SetItemRenamedHandler(options.remapDock);
            organizer->SetItemDestinationHandler(options.addToDock);
            organizer->SetIconSettingsHandler(options.openOrganizerIconSettings);
            return Attach(*organizer, kind, C::OrganizerEnable, C::OrganizerDisable);
        }
        default: return false;
        }
    }

    bool SyncWeatherCity() {
        if (!weather) return false;
        auto& primary = *weather->operator->();
        if (primary.Snapshot().city != "auto") weatherCity = primary.Snapshot().city;
        bool ok = true;
        weather->ForEach([&](auto& session) {
            ok &= session.SetFallbackCity(weatherCity, &session != &primary);
        });
        return ok;
    }

    void SyncWeather() {
        if (closing) return;
        weatherRequested = islandWeather||clockWeather;
        if (calendars) calendars->ForEach([this](auto& session) { weatherRequested |= session.WeatherRequested(); });
        if (!weather && weatherRequested && !Prepare(Widget::Weather)) return;
        if (weather) (*weather)->SetSharedConsumer(weatherRequested);
        if (weatherRequested && weather) RefreshWeather();
    }

    void RefreshWeather() {
        if (!calendars) return;
        const auto reading = shell::IslandWeather((*weather)->Reading());
        win::CalendarWeather value;
        value.available = reading.available;
        value.failed = reading.failed;
        value.isDay = reading.isDay;
        value.hasRange = reading.hasRange;
        value.temperature = reading.temperature;
        value.low = reading.low;
        value.high = reading.high;
        value.code = reading.code;
        value.condition = reading.condition;
        calendars->ForEach([&](auto& session) { session.SetWeather(value); });
    }

    void ControlMusic(const ui::MusicPageCommand& command) {
        if (closing || !media) return;
        const auto current = media->Snapshot();
        if (!current || !current->available || current->id != command.id || current->session != command.session) return;
        if (command.action == ui::MusicAction::Seek && current->canSeek && current->positionKnown &&
            std::isfinite(command.position) && command.position >= 0 &&
            std::isfinite(current->duration) && current->duration > 0) {
            media->Seek(current->session, current->id, std::min(command.position, current->duration));
        } else if (current->canToggle && (command.action == ui::MusicAction::Toggle ||
                   command.action == ui::MusicAction::Play || command.action == ui::MusicAction::Pause)) {
            const bool play = command.action == ui::MusicAction::Toggle ? !current->playing :
                              command.action == ui::MusicAction::Play;
            if (play != current->playing) media->SetPlaying(current->session, current->id, play);
        } else if (command.action == ui::MusicAction::Previous && current->canPrevious) {
            media->Control(dynamic_island::Action::Previous, command.session, command.id);
        } else if (command.action == ui::MusicAction::Next && current->canNext) {
            media->Control(dynamic_island::Action::Next, command.session, command.id);
        }
        UpdateMusic();
    }

    void UpdateMusic() {
        if (closing || !media || !tracks || updatingMusic) return;
        updatingMusic = true;
        struct Reset { bool& flag; ~Reset() { flag = false; } } reset{updatingMusic};
        auto current = media->Snapshot();
        std::wstring lyric;
        if (current && current->lyrics && current->positionKnown && !current->percentage) {
            const dynamic_island::LyricCue* active = nullptr;
            for (const auto& cue : *current->lyrics) {
                if (cue.start > current->position + .15) break;
                active = &cue;
            }
            if (active) {
                const double end = active->end > active->start ? active->end : active->start + 8;
                if (current->position <= end + 3) lyric = active->text;
            }
        }
        music::MusicSnapshot shown;
        win::MusicDesktopCapabilities capabilities;
        const bool valid = current && current->available && !current->id.empty() && current->id.size() <= 128;
        if (valid) {
            music::Track track;
            track.id = current->id;
            track.title = text::Utf8(current->title);
            track.artist = text::Utf8(current->artist);
            track.artwork = current->artwork;
            if (std::isfinite(current->duration) && current->duration > 0) track.duration = current->duration;
            shown.session = current->session;
            shown.current = track;
            shown.playing = current->playing;
            shown.status = current->playing ? music::PlaybackStatus::Playing : music::PlaybackStatus::Paused;
            capabilities.positionKnown = current->positionKnown && std::isfinite(current->position) && current->position >= 0;
            if (capabilities.positionKnown) shown.position = current->position;
            capabilities.canSeek = current->canSeek;
            capabilities.percentage = current->percentage;
            capabilities.canToggle = current->canToggle;
            capabilities.canPrevious = current->canPrevious;
            capabilities.canNext = current->canNext;
            lastMusic = shown;
            lastMusicCapabilities = capabilities;
            lastMusicLyric = lyric;
            lastMusicAt = GetTickCount64();
            haveLastMusic = true;
        } else if (haveLastMusic && GetTickCount64() - lastMusicAt <= 1500) {
            // SMTC can briefly drop a session while a player pauses. Keep the
            // last frame instead of flashing the widget empty and losing art.
            shown = lastMusic;
            capabilities = lastMusicCapabilities;
            lyric = lastMusicLyric;
        } else {
            haveLastMusic = false;
        }
        tracks->ForEach([&](auto& session) {
            if (session.Running()) session.Update(shown, lyric, capabilities);
        });
    }

    void EditCountdown(HWND owner, const countdown::Event& event, std::function<bool(std::string,int)> save) {
        if (closing) return;
        if (editor.IsOpen()) { platform::windows::ForegroundLease::TakeForeground(editor.Handle()); return; }
        RECT anchor{};
        if (!owner || !GetWindowRect(owner, &anchor)) return;
        EnsureTodos();
        const auto now = win::WindowsLocalTime::NowMillis();
        const auto& time = todos->Time();
        const auto local = time.ToLocal(now);
        if (!local) return;
        const auto day = event.date > 0 ? calendar::AddDays({1970,1,1}, event.date) :
            std::optional<calendar::Date>(local->date);
        if (!day) return;
        const auto schedule = todo::DefaultSchedule(*day, now, time);
        if (!schedule) return;
        todo::TaskView existing;
        existing.id = "lume-countdown-widget";
        existing.title = event.title;
        existing.schedule = *schedule;
        existing.day = *day;
        todo::Command seed;
        seed.type = todo::CommandType::Update;
        seed.id = existing.id;
        calendar::Preferences appearance;
        appearance.ActiveAppearance().material = calendar::Material::FrostedGlass;
        editor.Open(options.instance, owner, anchor, GetDpiForWindow(owner), appearance, time, seed, now, existing,
            [this, existing, save = std::move(save)](const todo::Command& command) {
                todo::CommandResult result;
                result.error = todo::Error::WriteFailed;
                if (closing || command.type != todo::CommandType::Update) return result;
                auto target = *existing.day;
                if (command.patch.schedule) {
                    const auto date = todos->Time().ToLocal(command.patch.schedule->startAt);
                    if (!date) return result;
                    target = date->date;
                }
                const auto days = calendar::DaysSinceUnixEpoch(target);
                if (days > 0 && save(command.patch.title.value_or(existing.title), days)) {
                    result.ok = result.changed = result.committed = true;
                    result.error = todo::Error::None;
                }
                return result;
            }, {}, win::WindowsLocalTime::NowMillis, win::TodoSheetWindow::Mode::Countdown);
    }

    bool Apply(Widget kind, C command) {
        if (!Prepare(kind)) return false;
        if (kind == Widget::Weather && (command == C::WeatherCityAuto ||
            (command >= C::WeatherCityBeijing && command <= C::WeatherCityZhengzhou) ||
            (command >= C::WeatherSearchCityFirst && command <= C::WeatherSearchCityLast))) {
            if (command == C::WeatherCityAuto) return false;
            const bool saved = Accepted((*weather)->HandlePage(command));
            const bool synced = saved && SyncWeatherCity();
            Changed(kind);
            return synced;
        }
        const bool neededWeather = weatherRequested;
        Reply reply;
        if (kind == Widget::Performance && command == C::PerformanceColor)
            reply = performance->Selected().EditColor(options.owner);
        else if (kind == Widget::Spectrum && command == C::SpectrumColor)
            reply = spectrum->Selected().EditColor(options.owner);
        else if (kind == Widget::Pomodoro && command == C::PomodoroColor)
            reply = pomodoro->Selected().EditColor(options.owner);
        else if (kind == Widget::TodayTodo && command == C::TodayTodoColor)
            reply = checklist->EditColor(options.owner);
        else if (kind == Widget::TodayTodo && command == C::TodayTodoTextColor)
            reply = checklist->EditTextColor(options.owner);
        else if (kind == Widget::Organizer && command == C::OrganizerTextColor)
            reply = organizer->EditTextColor(options.owner);
        else reply = bindings.at(kind).apply(command);
        Changed(kind);
        const bool ok = Accepted(reply);
        if (ok && weatherCity.empty() && options.requestLocation &&
            (command == C::WeatherEnable || (kind == Widget::Calendar && !neededWeather && weatherRequested)))
            options.requestLocation();
        return ok;
    }
};

DesktopWidgetController::DesktopWidgetController() = default;
DesktopWidgetController::~DesktopWidgetController() = default;

bool DesktopWidgetController::Initialize(DesktopWidgetOptions options) {
    Shutdown();
    if (!options.instance || !IsWindow(options.owner)) return false;
    try {
        const auto root = fs::u8path(options.directory);
        std::set<Widget> deferred;
        bool todosUnavailable = false;
        if (!InitializeWidgetStore(root, fs::u8path(options.legacyDirectory), &deferred,
                                   options.legacyUnavailable, &todosUnavailable)) return false;
        impl_ = std::make_unique<Impl>(*this);
        impl_->todosUnavailable = todosUnavailable;
        impl_->deferred = std::move(deferred);
        impl_->options = std::move(options);
        if (!todosUnavailable && (fs::exists(root / "todo-data/local/todo-data.json") ||
            fs::exists(root / "todo-data/local/todo-data.json.bak"))) impl_->EnsureTodos();
        // No media, weather, shell integration or todo database on a clean
        // profile until the user actually opens or enables the widget.
        bool restored = true;
        for (const auto& entry : fs::directory_iterator(root)) {
            const auto name = entry.path().filename().u8string();
            for (const auto& file : WidgetFiles) {
                if (!impl_->deferred.count(file.component) && name.rfind(file.filename, 0) == 0 && !Ready(file.component))
                    restored &= Prepare(file.component);
            }
        }
        return restored;
    } catch (const std::exception&) {
        return false;
    }
}

void DesktopWidgetController::Shutdown() { impl_.reset(); }

void DesktopWidgetController::SetMembership(bool member, std::function<void()> requestMembership) {
    member_ = member;
    requestMembership_ = std::move(requestMembership);
    if (impl_ && impl_->tracks)
        impl_->tracks->ForEach([this](auto& session) { session.SetMembership(member_, requestMembership_); });
}

bool DesktopWidgetController::MemberMusicStyle(C command) {
    return (command == C::MusicStyleVinyl && shell::MemberMusicStyle(2)) ||
           (command == C::MusicStyleVinylCompact && shell::MemberMusicStyle(3));
}

bool DesktopWidgetController::BlockedMusicStyle(C command) const {
    if (member_ || !MemberMusicStyle(command)) return false;
    if (const auto request = requestMembership_) request();
    return true;
}

std::string DesktopWidgetController::WeatherCity() const {
    return impl_ ? impl_->weatherCity : std::string{};
}

bool DesktopWidgetController::SetWeatherCity(C command) {
    return Apply(Widget::Weather, command);
}

void DesktopWidgetController::SetWeatherHint(std::wstring hint) {
    if (!impl_) return;
    impl_->options.locationHint = std::move(hint);
    if (impl_->weather) impl_->weather->ForEach([&](auto& session) {
        session.SetLocationHint(impl_->options.locationHint);
    });
}

void DesktopWidgetController::SetIslandWeatherActive(bool active) {
    if (!impl_ || impl_->islandWeather == active) return;
    impl_->islandWeather = active;
    impl_->SyncWeather();
    if (active && impl_->options.changed) impl_->options.changed(Widget::Weather);
}
void DesktopWidgetController::SetClockWeatherActive(bool active) {
    if(!impl_||impl_->clockWeather==active)return;
    impl_->clockWeather=active;
    impl_->SyncWeather();
}

dynamic_island::Weather DesktopWidgetController::IslandWeather() const {
    if (!impl_ || !impl_->weather || impl_->weatherCity.empty()) return {};
    return shell::IslandWeather((*impl_->weather)->Reading());
}

std::uint64_t DesktopWidgetController::IslandWeatherObservedAt() const {
    if (!impl_ || !impl_->weather || impl_->weatherCity.empty()) return 0;
    const auto reading = (*impl_->weather)->Reading();
    if (!reading.snapshot) return 0;
    const auto observed = std::min(reading.snapshot->updatedAt,reading.snapshot->validAt);
    return observed > 0 ? static_cast<std::uint64_t>(observed) : 0;
}

std::shared_ptr<shell::TodoSession> DesktopWidgetController::SharedTodos() {
    if (!impl_ || impl_->closing || impl_->todosUnavailable) return {};
    try {
        impl_->EnsureTodos();
        return impl_->todos;
    } catch (const std::exception&) { return {}; }
}

win::CalendarTodoPort DesktopWidgetController::TodoPort() {
    if (!impl_ || impl_->closing) return {};
    try {
        impl_->EnsureTodos();
        return impl_->todos->Port();
    } catch (const std::exception&) { return {}; }
}

bool DesktopWidgetController::OpenTask(calendar::Date day, const std::string& id, int quadrant,
                                       std::optional<int> startMinute, std::optional<RECT> trigger) {
    if (!impl_ || impl_->closing) return false;
    if (impl_->editor.IsOpen()) {
        platform::windows::ForegroundLease::TakeForeground(impl_->editor.Handle());
        return false;
    }
    const auto owner = impl_->options.owner;
    RECT anchor{};
    if (!IsWindow(owner) || !GetWindowRect(owner, &anchor)) return false;
    if (id.empty() && (!calendar::IsValidDate(day) || !todo::ValidQuadrant(quadrant))) return false;
    const auto port = TodoPort();
    if (!port.time || !port.read || !port.now || !port.dispatch) return false;
    const auto snapshot = port.read();
    if (!snapshot.writable) return false;
    const auto now = port.now();
    todo::Command seed;
    seed.scope = snapshot.scope;
    std::optional<todo::TaskView> existing;
    if (id.empty()) {
        if (startMinute) {
            if (*startMinute < 0 || *startMinute >= 1440) return false;
            const auto start = todo::ResolveLocal({day, *startMinute / 60, *startMinute % 60}, *port.time);
            if (!start) return false;
            seed.patch.schedule = todo::Schedule{*start, *start + 3600000};
            if (!todo::ValidSchedule(*seed.patch.schedule, *port.time)) return false;
        } else seed.patch.schedule = todo::DefaultSchedule(day, now, *port.time);
        if (!seed.patch.schedule) return false;
        seed.patch.quadrant = quadrant;
    } else {
        // Calendar projections share the stored series ID; never move the
        // original to the selected occurrence just by opening the editor.
        const auto found = std::find_if(snapshot.tasks.begin(), snapshot.tasks.end(),
            [&](const auto& task) { return task.id == id && !task.deletedAt && !task.projected; });
        if (found == snapshot.tasks.end()) return false;
        seed.type = todo::CommandType::Update;
        seed.id = id;
        existing = *found;
    }
    return impl_->editor.Open(impl_->options.instance, owner, anchor, GetDpiForWindow(owner), {},
        *port.time, std::move(seed), now, std::move(existing), port.dispatch, {}, port.now,
        win::TodoSheetWindow::Mode::Task, {}, startMinute.has_value(), trigger);
}

bool DesktopWidgetController::Prepare(Widget kind) {
    try { return impl_ && impl_->Prepare(kind); }
    catch (const std::exception&) { return false; }
}

bool DesktopWidgetController::Ready(Widget kind) const {
    return impl_ && impl_->bindings.count(kind) && impl_->bindings.at(kind).state;
}

bool DesktopWidgetController::Enabled(Widget kind) const {
    return Ready(kind) && impl_->bindings.at(kind).enabled;
}

bool DesktopWidgetController::Running() const {
    if (impl_) for (const auto& pair : impl_->bindings) if (pair.second.running) return true;
    return false;
}

bool DesktopWidgetController::Apply(Widget kind, C command) {
    if (kind == Widget::Music && BlockedMusicStyle(command)) return false;
    return impl_ && impl_->Apply(kind, command);
}

bool DesktopWidgetController::Toggle(Widget kind, bool enabled) {
    if (!Prepare(kind)) return false;
    const auto& entry = impl_->bindings.at(kind);
    return Apply(kind, enabled ? entry.enable : entry.disable) && Enabled(kind) == enabled;
}

bool DesktopWidgetController::Add(Widget kind, C style) {
    if (kind == Widget::Music && BlockedMusicStyle(style)) return false;
    if (!Prepare(kind)) return false;
    const auto add = [style](auto& group) {
        return group && group->Add([style](auto& session) {
            if (style == C::Ready) return true;
            using Session = std::decay_t<decltype(session)>;
            if constexpr (std::is_same_v<Session,shell::CalendarSession> ||
                std::is_same_v<Session,shell::MomentsSession> || std::is_same_v<Session,shell::CountdownSession>)
                return Accepted(session.HandlePage(style,nullptr));
            else return Accepted(session.HandlePage(style));
        });
    };
    bool ok = false;
    switch (kind) {
    case Widget::Calendar: ok = add(impl_->calendars); break;
    case Widget::Weather: ok = add(impl_->weather); break;
    case Widget::Almanac: ok = add(impl_->almanac); break;
    case Widget::Performance: ok = add(impl_->performance); break;
    case Widget::Music: ok = add(impl_->tracks); break;
    case Widget::Spectrum: ok = add(impl_->spectrum); break;
    case Widget::Pomodoro: ok = add(impl_->pomodoro); break;
    case Widget::Moments: ok = add(impl_->moments); break;
    case Widget::Countdown: ok = add(impl_->countdown); break;
    case Widget::TodayTodo: ok = impl_->checklist->Add(); break;
    case Widget::Organizer: ok = impl_->organizer->Add(); break;
    default: break;
    }
    impl_->Changed(kind);
    if (ok && kind == Widget::Weather && impl_->weatherCity.empty() && impl_->options.requestLocation)
        impl_->options.requestLocation();
    return ok;
}

bool DesktopWidgetController::SetMusicMaterial(std::string material) {
    if (!Prepare(Widget::Music)) return false;
    const bool ok = Accepted(impl_->tracks->Selected().SetMaterial(std::move(material)));
    impl_->Changed(Widget::Music);
    return ok;
}

bool DesktopWidgetController::SetMusicScale(int scale) {
    if (!Prepare(Widget::Music)) return false;
    const bool ok = Accepted(impl_->tracks->Selected().SetScale(scale));
    impl_->Changed(Widget::Music);
    return ok;
}

bool DesktopWidgetController::SelectMusicInstance(int index) {
    if (!Prepare(Widget::Music) || index < 1 || static_cast<size_t>(index) > impl_->tracks->InstanceCount()) return false;
    return Apply(Widget::Music, static_cast<C>(static_cast<int>(C::MusicWidgetInstanceFirst) + index - 1));
}

bool DesktopWidgetController::RenameOrganizer(const std::string& collectionId, const std::string& originalTitle,
                                              std::wstring_view newTitle) {
    // A tab can change or be renamed while the settings editor is open. Never
    // resolve the edit by ordinal, or recreate a session for a stale callback.
    if (!Ready(Widget::Organizer) || impl_->closing || collectionId.empty()) return false;
    const auto current = State(Widget::Organizer);
    if (current.value("selectedCollectionId", "") != collectionId ||
        current.value("title", "") != originalTitle || current.value("loadStatus", "") == "failed") return false;
    const auto title = text::Utf8(newTitle);
    if (title == originalTitle) return true;
    const bool ok = Accepted(impl_->organizer->RenameFromPage({collectionId, title}));
    impl_->Changed(Widget::Organizer);
    return ok;
}

uint32_t DesktopWidgetController::GlassScope(Widget kind) const {
    return Ready(kind) ? impl_->bindings.at(kind).glassScope() : scope::None;
}

Json DesktopWidgetController::State(Widget kind) const {
    return Ready(kind) ? Decode(impl_->bindings.at(kind).state()) : Json::object();
}

bool DesktopWidgetController::RemapItemPaths(const std::string& from, const std::string& to) {
    return !impl_ || !impl_->organizer || impl_->organizer->RemapItemPaths(from, to);
}

void DesktopWidgetController::UpdateMusic() {
    if (impl_) impl_->UpdateMusic();
}
} // namespace lume::remake
