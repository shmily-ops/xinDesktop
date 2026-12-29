#include "apps/settings-shell/mouse/mouse_appearance_controller.h"
#include "apps/settings-shell/mouse/mouse_cursor_packs.h"

#include <windows.h>
#include "vendor/nlohmann/json.hpp"
#include "platform/windows/cursor_size.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cstring>
#include <fstream>
#include <system_error>
#include <utility>

namespace lume::remake::mouse {
namespace {

using detail::CursorPack;

constexpr std::array<const wchar_t*, 17> CursorRoles{
    L"Arrow", L"Help", L"AppStarting", L"Wait", L"Crosshair", L"IBeam",
    L"NWPen", L"No", L"SizeNS", L"SizeWE", L"SizeNWSE", L"SizeNESW",
    L"SizeAll", L"UpArrow", L"Hand", L"Pin", L"Person"
};

const CursorPack* CursorPackFor(Theme theme) {
    const auto index = static_cast<std::size_t>(theme);
    if (index >= detail::CursorPacks.size()) return nullptr;
    return &detail::CursorPacks[index];
}

std::filesystem::path CursorRelativePath(const wchar_t* pattern, const std::wstring& variant) {
    if (!pattern || !*pattern || variant.empty()) return {};
    std::wstring file(pattern);
    const std::wstring token = L"{variant}";
    std::size_t offset = 0;
    while ((offset = file.find(token, offset)) != std::wstring::npos) {
        file.replace(offset, token.size(), variant);
        offset += variant.size();
    }
    return std::filesystem::path(file).make_preferred();
}

constexpr std::array<const wchar_t*, CursorRoles.size() + 2> SnapshotNames{
    L"", L"Arrow", L"Help", L"AppStarting", L"Wait", L"Crosshair", L"IBeam",
    L"NWPen", L"No", L"SizeNS", L"SizeWE", L"SizeNWSE", L"SizeNESW",
    L"SizeAll", L"UpArrow", L"Hand", L"Pin", L"Person", L"CursorBaseSize"
};
constexpr std::size_t LegacySnapshotCount = SnapshotNames.size() - 1;
constexpr unsigned DefaultPointerBaseSize = 64;
constexpr wchar_t PreferredSize[] = L"preferredSize";
constexpr wchar_t MidnightKey[] = L"Software\\LumeRemake\\MouseAppearance\\Midnight";

// The original values 1 and 2 also serve as independent enable bits. Only
// when both are set do we need one extra bit to remember the settings panel.
constexpr unsigned Follower = 1, Buddy = 2, Both = Follower | Buddy, EditFollower = 4;
constexpr std::array Companions{Theme::Midnight, Theme::DeskPet};
constexpr unsigned CompanionBit(Theme theme) {
    return theme == Theme::Midnight ? Follower : theme == Theme::DeskPet ? Buddy : 0;
}

RegistryValue Dword(std::uint32_t value) {
    RegistryValue result;
    result.type = REG_DWORD;
    result.bytes.resize(sizeof(value));
    CopyMemory(result.bytes.data(), &value, sizeof(value));
    return result;
}

bool ReadDword(const RegistryValue& value, std::uint32_t& result) {
    if (value.type != REG_DWORD || value.bytes.size() != sizeof(result)) return false;
    CopyMemory(&result, value.bytes.data(), sizeof(result));
    return true;
}

// Only the registry carries the catalog version. Slots 0–5 kept their
// identity across catalogs.
constexpr std::uint32_t CatCatalogFlag = 1u << 31;

template<class Options> RegistryValue SaveOptions(const Options& options) {
    return Dword(options.Encode() | CatCatalogFlag);
}

template<class Options> Options LoadOptions(std::uint32_t stored) {
    auto options = Options::Decode(stored & ~CatCatalogFlag);
    if (!(stored & CatCatalogFlag) && options.skin >= 6) options.skin = 0;
    return options;
}

bool ReadString(const RegistryValue& value, std::wstring& result) {
    if ((value.type != REG_SZ && value.type != REG_EXPAND_SZ) ||
        value.bytes.size() < sizeof(wchar_t) || value.bytes.size() % sizeof(wchar_t) != 0)
        return false;
    const auto count = value.bytes.size() / sizeof(wchar_t);
    std::wstring text(count, L'\0');
    std::memcpy(text.data(), value.bytes.data(), value.bytes.size());
    if (text.back() != L'\0' || text.find(L'\0') != count - 1) return false;
    text.pop_back();
    result = std::move(text);
    return true;
}

std::wstring MetadataName(const wchar_t* prefix, std::size_t index) {
    return std::wstring(prefix) + std::to_wstring(index);
}

bool SamePath(const std::wstring& left, const std::wstring& right) {
    if (left.size() > INT_MAX || right.size() > INT_MAX) return false;
    return CompareStringOrdinal(left.data(), static_cast<int>(left.size()),
        right.data(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

std::filesystem::path AbsolutePath(const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    auto result = std::filesystem::absolute(path, error);
    return error ? std::filesystem::path{} : result.lexically_normal();
}

bool CopyCursorFile(const std::filesystem::path& source, const std::filesystem::path& destination) {
    std::error_code error;
    if (std::filesystem::equivalent(source, destination, error) && !error) return true;
    error.clear();
    std::filesystem::create_directories(destination.parent_path(), error);
    if (error) return false;

    // Copy to a sibling first so a failed copy cannot truncate an installed cursor.
    static std::atomic<unsigned long long> sequence{0};
    auto temporary = destination;
    temporary += L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++sequence);
    if (!std::filesystem::copy_file(source, temporary, std::filesystem::copy_options::none, error) || error)
        return false;
    if (MoveFileExW(temporary.c_str(), destination.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    // Only the single file created above is removed. No directory tree is traversed.
    std::filesystem::remove(temporary, error);
    return false;
}

} // namespace

bool WindowsCursorRegistry::Read(const std::wstring& key, const std::wstring& name,
    std::optional<RegistryValue>& value) const {
    value.reset();
    HKEY handle = nullptr;
    const auto opened = RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &handle);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) return true;
    if (opened != ERROR_SUCCESS) return false;

    DWORD type = 0;
    DWORD length = 0;
    const wchar_t* valueName = name.empty() ? nullptr : name.c_str();
    auto status = RegQueryValueExW(handle, valueName, nullptr, &type, nullptr, &length);
    if (status == ERROR_FILE_NOT_FOUND) {
        RegCloseKey(handle);
        return true;
    }
    if (status != ERROR_SUCCESS) {
        RegCloseKey(handle);
        return false;
    }

    RegistryValue result;
    result.bytes.resize(length);
    status = RegQueryValueExW(handle, valueName, nullptr, &type,
        result.bytes.empty() ? nullptr : result.bytes.data(), &length);
    RegCloseKey(handle);
    if (status != ERROR_SUCCESS) return false;
    result.type = type;
    result.bytes.resize(length);
    value = std::move(result);
    return true;
}

bool WindowsCursorRegistry::Write(const std::wstring& key, const std::wstring& name,
    const RegistryValue& value) {
    if (value.bytes.size() > MAXDWORD || !EnsureKey(key)) return false;
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_SET_VALUE, &handle) != ERROR_SUCCESS)
        return false;
    const wchar_t* valueName = name.empty() ? nullptr : name.c_str();
    const auto status = RegSetValueExW(handle, valueName, 0, value.type,
        value.bytes.empty() ? nullptr : value.bytes.data(), static_cast<DWORD>(value.bytes.size()));
    RegCloseKey(handle);
    return status == ERROR_SUCCESS;
}

bool WindowsCursorRegistry::Remove(const std::wstring& key, const std::wstring& name) {
    const wchar_t* valueName = name.empty() ? nullptr : name.c_str();
    const auto status = RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), valueName);
    return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

bool WindowsCursorRegistry::EnsureKey(const std::wstring& key) {
    HKEY handle = nullptr;
    const auto status = RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0,
        KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &handle, nullptr);
    if (handle) RegCloseKey(handle);
    return status == ERROR_SUCCESS;
}

bool WindowsCursorRegistry::RemoveTree(const std::wstring& key) {
    const auto status = RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
    return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}

bool WindowsCursorRegistry::RefreshCursors() {
    return SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0) != FALSE;
}

bool WindowsCursorRegistry::ApplySize(unsigned size, std::optional<Theme> theme) {
    const auto* pack = theme ? CursorPackFor(*theme) : nullptr;
    std::vector<platform::windows::CursorSizeMapping> mappings;
    mappings.reserve(CursorRoles.size());
    for (std::size_t i = 0; i < CursorRoles.size(); ++i) {
        const auto* role = CursorRoles[i];
        std::optional<RegistryValue> value;
        std::wstring file;
        if (!Read(L"Control Panel\\Cursors", role, value) ||
            (value && !ReadString(*value, file)))
            return false;
        if (value && value->type == REG_EXPAND_SZ && !file.empty()) {
            const auto length = ExpandEnvironmentStringsW(file.c_str(), nullptr, 0);
            if (!length || length > 32768) return false;
            std::wstring expanded(length, L'\0');
            if (ExpandEnvironmentStringsW(file.c_str(), expanded.data(), length) != length) return false;
            expanded.resize(length - 1);
            file = std::move(expanded);
        }
        // Black Cat inherits non-Arrow files from the original scheme. Other
        // packs can also delegate individual roles to Windows.
        const bool normalize = pack && *pack->roles[i].file && !file.empty();
        mappings.push_back({role, std::filesystem::path(file), normalize});
    }
    return platform::windows::ApplyCursorSize(mappings, size);
}

unsigned WindowsCursorRegistry::CursorSize() const {
    return static_cast<unsigned>(std::max(GetSystemMetrics(SM_CXCURSOR), GetSystemMetrics(SM_CYCURSOR)));
}

MouseAppearanceController::MouseAppearanceController(CursorRegistry& registry,
    std::filesystem::path sourceRoot, std::filesystem::path userCursorRoot,
    std::wstring cursorKey, std::wstring restoreKey, Download download)
    : registry_(registry), sourceRoot_(AbsolutePath(sourceRoot)),
      userCursorRoot_(AbsolutePath(userCursorRoot)), cursorKey_(std::move(cursorKey)),
      restoreKey_(std::move(restoreKey)), download_(std::move(download)) {
    downloadRoot_ = userCursorRoot_ / L"Downloads";
    LoadDownloadCatalog();
    const auto size = PointerBaseSize();
    for (unsigned index = 0; index < available_.size(); ++index)
        available_[index] = HasThemeFiles(static_cast<Theme>(index), size);
}

MouseAppearanceController::~MouseAppearanceController() {
    Shutdown();
}

std::filesystem::path MouseAppearanceController::PreviewImagePath(Theme theme) const {
    if (const auto* host = Host(theme)) return host->PreviewPath();
    if (static_cast<std::size_t>(theme) >= ThemeCount) return {};
    const auto* pack = CursorPackFor(theme);
    const auto name = pack ? std::wstring(pack->directory) : L"black-cat";
    return sourceRoot_.parent_path() / L"cursor-previews" / (name + L".png");
}

void MouseAppearanceController::LoadDownloadCatalog() {
    try {
        std::ifstream input(sourceRoot_.parent_path() / L"cursor-previews" / L"catalog.json");
        if (!input) return;
        const auto catalog = nlohmann::json::parse(input);
        if (catalog.value("schemaVersion", 0) != 1) return;
        for (const auto& item : catalog.at("themes")) {
            platform::windows::cursor::Pack pack{
                item.at("id").get<std::string>(), item.at("url").get<std::string>(),
                item.at("sha256").get<std::string>(), item.at("size").get<std::uint64_t>(),
                item.at("unpackedBytes").get<std::uint64_t>()};
            for (std::size_t themeIndex = 0; themeIndex < ThemeCount; ++themeIndex) {
                const auto theme = static_cast<Theme>(themeIndex);
                if (std::filesystem::path(pack.id) != CursorPackFor(theme)->directory) continue;
                if (pack.sha256.size() != 64 ||
                    pack.sha256.find_first_not_of("0123456789abcdef") != std::string::npos) continue;
                const auto index = static_cast<std::size_t>(theme);
                downloadedRoots_[index] = downloadRoot_ / pack.sha256;
                packs_[index] = std::move(pack);
                break;
            }
        }
    } catch (const std::exception&) {
        // A malformed catalog cannot authorize a transfer.
        packs_ = {};
        downloadedRoots_ = {};
    }
}

void MouseAppearanceController::SetChangedCallback(std::function<void()> changed) {
    changed_ = std::move(changed);
}

bool MouseAppearanceController::ThemeAvailable(Theme theme) const {
    if (theme == Theme::Midnight) return midnight_ && midnightAvailable_;
    if (theme == Theme::DeskPet) return desk_ && deskAvailable_;
    const auto index = static_cast<std::size_t>(theme);
    return index < available_.size() && available_[index];
}

void MouseAppearanceController::CancelDownload() {
    cancelDownload_.store(true);
    if (downloadWorker_.joinable()) downloadWorker_.join();
    downloadingTheme_.reset();
    queuedCompanion_.reset();
    focusAfterDownload_ = true;
    downloadComplete_.store(false);
    downloadResult_.clear();
}

void MouseAppearanceController::Shutdown() {
    CancelDownload();
    if (midnight_) midnight_->Stop();
    if (desk_) desk_->Stop();
    midnight_ = nullptr;
    desk_ = nullptr;
    companionSelection_ = startedCompanions_ = 0;
    memberAccess_ = false;
    editingPointer_ = false;
    changed_ = {};
}

void MouseAppearanceController::AttachMidnight(MidnightHost& host, MidnightHost* desk) {
    midnight_ = &host;
    desk_ = desk;
    std::optional<RegistryValue> value;
    std::uint32_t stored = 0;
    if (registry_.Read(MidnightKey, L"options", value) && value && ReadDword(*value, stored))
        midnightOptions_ = LoadOptions<MidnightOptions>(stored);
    if (registry_.Read(MidnightKey, L"size", value) && value &&
        ReadDword(*value, stored) && stored >= MidnightMinimum && stored <= MidnightMaximum)
        midnightSize_ = stored;
    if (registry_.Read(MidnightKey, L"deskOptions", value) && value && ReadDword(*value, stored))
        deskOptions_ = LoadOptions<DeskOptions>(stored);
    if (registry_.Read(MidnightKey, L"enabled", value) && value && ReadDword(*value, stored) &&
        (stored == Follower || stored == Buddy || stored == Both || stored == (Both | EditFollower)))
        companionSelection_ = stored;
    RestoreCompanions();
}

void MouseAppearanceController::SetMemberAccess(bool allowed) {
    if (memberAccess_ == allowed) return;
    memberAccess_ = allowed;
    if (!midnight_) return;
    if (allowed) {
        RestoreCompanions();
    } else {
        // Keep the user's selection for renewal. Stopping on sign-out must
        // never depend on a registry write or undo an ordinary cursor choice.
        StopCompanions(Both);
        if (queuedCompanion_ && IsCompanion(*queuedCompanion_)) queuedCompanion_.reset();
        if (downloadingTheme_ && IsCompanion(*downloadingTheme_)) {
            const auto pendingPointer = queuedCompanion_;
            CancelDownload();
            if (pendingPointer) BeginDownload(*pendingPointer);
        }
    }
    if (changed_) changed_();
}

void MouseAppearanceController::RestoreCompanions() {
    if (!memberAccess_) return;
    midnightAvailable_ = midnight_->Available();
    deskAvailable_ = desk_ && desk_->Available();
    for (const auto theme : Companions) {
        if (!(companionSelection_ & CompanionBit(theme)) || !Host(theme)) continue;
        // A pointer selected while waiting for account verification takes priority.
        if (theme == Theme::Midnight && downloadingTheme_ && !IsCompanion(*downloadingTheme_)) continue;
        if (ThemeAvailable(theme)) {
            if (!EnableCompanion(theme, false)) DisableCompanions(CompanionBit(theme));
        } else if (downloadingTheme_) {
            queuedCompanion_ = theme;
        } else if (BeginDownload(theme)) {
            // Updated packages have new hashes. Restore the two saved choices
            // independently without stealing focus when a download finishes.
            focusAfterDownload_ = false;
        }
    }
}

void MouseAppearanceController::RequestMidnightPreview() {
    if (midnight_) midnight_->RequestPreview(changed_);
    if (desk_) desk_->RequestPreview(changed_);
}

bool MouseAppearanceController::SetDeskOptions(const DeskOptions& requested, bool resetPosition) {
    error_ = Error::None;
    const auto options = requested.Normalized();
    if (!CompanionEnabled(Theme::DeskPet) || !options.Valid()) {
        error_ = Error::ApplyFailed;
        return false;
    }
    if (!registry_.Write(MidnightKey, L"deskOptions", SaveOptions(options))) {
        error_ = Error::CursorRegistryUnavailable;
        return false;
    }
    if (!desk_->ConfigureDesk(options, resetPosition)) {
        error_ = registry_.Write(MidnightKey, L"deskOptions", SaveOptions(deskOptions_)) ?
            Error::ApplyFailed : Error::RestoreFailed;
        return false;
    }
    deskOptions_ = options;
    return true;
}

bool MouseAppearanceController::ResetSettings(std::optional<Theme> selected) {
    if (selected != ActiveTheme()) return false;
    if (selected == Theme::DeskPet) return SetDeskOptions({}, true);
    if (selected != Theme::Midnight) return SetPointerBaseSize(DefaultPointerBaseSize);
    const auto previous = midnightSize_;
    if (!SetMidnightSize(MidnightDefaultSize)) return false;
    if (SetMidnightOptions({})) return true;
    const auto failure = error_;
    if (SetMidnightSize(previous)) error_ = failure;
    return false;
}

bool MouseAppearanceController::SetMidnightOptions(const MidnightOptions& options) {
    error_ = Error::None;
    if (!CompanionEnabled(Theme::Midnight) || !options.Valid() || !midnight_->Configure(options)) {
        error_ = Error::ApplyFailed;
        return false;
    }
    if (!registry_.Write(MidnightKey, L"options", SaveOptions(options))) {
        midnight_->Configure(midnightOptions_);
        error_ = Error::CursorRegistryUnavailable;
        return false;
    }
    midnightOptions_ = options;
    return true;
}

bool MouseAppearanceController::CompanionEnabled(Theme theme) const {
    return (startedCompanions_ & CompanionBit(theme)) && Host(theme)->Running();
}

bool MouseAppearanceController::SaveCompanions(unsigned selection) {
    if (selection == companionSelection_) return true;
    const bool saved = selection ?
        registry_.EnsureKey(MidnightKey) && registry_.Write(MidnightKey, L"enabled", Dword(selection)) :
        registry_.Remove(MidnightKey, L"enabled");
    if (!saved) {
        error_ = Error::CursorRegistryUnavailable;
        return false;
    }
    companionSelection_ = selection;
    return true;
}

bool MouseAppearanceController::EnableCompanion(Theme theme, bool focus) {
    if (!memberAccess_) return false;
    error_ = Error::None;
    auto* next = Host(theme);
    const bool desk = theme == Theme::DeskPet;
    unsigned selection = companionSelection_ | CompanionBit(theme);
    if ((selection & Both) == Both) {
        const bool editFollower = focus ? !desk :
            companionSelection_ == Follower || (companionSelection_ & EditFollower) != 0;
        selection = editFollower ? Both | EditFollower : Both;
    }
    const auto saveSelection = [&] {
        if (!SaveCompanions(selection)) return false;
        if (focus) editingPointer_ = false;
        return true;
    };
    if (CompanionEnabled(theme)) return saveSelection();
    if (!next || !next->Start(desk ? deskOptions_.size : midnightSize_, changed_) ||
        !(desk ? next->ConfigureDesk(deskOptions_) : next->Configure(midnightOptions_))) {
        if (next) next->Stop();
        error_ = Error::ApplyFailed;
        return false;
    }
    if (!saveSelection()) {
        next->Stop();
        return false;
    }
    startedCompanions_ |= CompanionBit(theme);
    return true;
}

bool MouseAppearanceController::DisableCompanions(unsigned mask) {
    if ((companionSelection_ & mask) && !SaveCompanions(companionSelection_ & Both & ~mask)) return false;
    StopCompanions(mask);
    return true;
}

void MouseAppearanceController::StopCompanions(unsigned mask) {
    for (const auto theme : Companions) {
        if (startedCompanions_ & mask & CompanionBit(theme)) Host(theme)->Stop();
    }
    startedCompanions_ &= ~mask;
}

bool MouseAppearanceController::ToggleCompanion(Theme theme) {
    if (!memberAccess_ || !IsCompanion(theme)) return false;
    if (!CompanionEnabled(theme) && downloadingTheme_ != theme && queuedCompanion_ != theme)
        return SelectTheme(theme);
    error_ = Error::None;
    if (!DisableCompanions(CompanionBit(theme))) return false;
    if (queuedCompanion_ == theme) queuedCompanion_.reset();
    if (downloadingTheme_ == theme) {
        const auto queued = queuedCompanion_;
        CancelDownload();
        if (queued) return BeginDownload(*queued);
    }
    return true;
}

bool MouseAppearanceController::SetMidnightSize(unsigned size) {
    error_ = Error::None;
    if (!CompanionEnabled(Theme::Midnight) || size < MidnightMinimum || size > MidnightMaximum || !midnight_->Resize(size)) {
        error_ = Error::ApplyFailed;
        return false;
    }
    if (!registry_.Write(MidnightKey, L"size", Dword(size))) {
        midnight_->Resize(midnightSize_);
        error_ = Error::CursorRegistryUnavailable;
        return false;
    }
    midnightSize_ = size;
    return true;
}

bool MouseAppearanceController::ReapplySavedSize() {
    const auto active = SystemTheme();
    if (!active) {
        Snapshot current, original;
        if (ReadSnapshot(current) && ReadOriginal(original) && current.size() == SnapshotNames.size()) {
            const auto managed = [this](const std::optional<RegistryValue>& value) {
                std::wstring text;
                if (userCursorRoot_.empty() || !value || value->type != REG_SZ ||
                    !ReadString(*value, text) || text.empty())
                    return false;
                const auto path = AbsolutePath(std::filesystem::path(text));
                if (path.empty()) return false;
                auto part = path.begin();
                for (const auto& expected : userCursorRoot_) {
                    if (part == path.end() || !SamePath(part->wstring(), expected.wstring())) return false;
                    ++part;
                }
                return part != path.end();
            };
            const auto same = [](const std::optional<RegistryValue>& left,
                                 const std::optional<RegistryValue>& right) {
                return left.has_value() == right.has_value() &&
                    (!left || (left->type == right->type && left->bytes == right->bytes));
            };
            // Retired managed schemes can be restored only while Arrow remains
            // managed and every other role is managed or still matches the
            // original snapshot. Preserve any user edit outside our directory.
            bool untouched = managed(current[1].value);
            for (std::size_t index = 2; index <= CursorRoles.size() && untouched; ++index)
                untouched = managed(current[index].value) || same(current[index].value, original[index].value);
            if (untouched) return RestoreOriginal();
            // Only a size-only change leaves all original role paths intact.
            // Do not resize a scheme the user has independently switched to.
            for (std::size_t i = 1; i <= CursorRoles.size(); ++i)
                if (!same(current[i].value, original[i].value)) return true;
        } else {
            return true;
        }
    }
    Snapshot saved;
    const bool hasRestorePoint = ReadOriginal(saved);
    if (!hasRestorePoint && !ReadExplicitPointerBaseSize()) return true;
    const auto size = PointerBaseSize();
    if (!registry_.ApplySize(size, active)) return false;
    if (ReadStoredPointerBaseSize() != size &&
        !registry_.Write(cursorKey_, L"CursorBaseSize", Dword(size))) return false;
    // Migrate a legacy choice once. Never create a partial restore point.
    return !hasRestorePoint || ReadPreferredSize() == size ||
        registry_.Write(restoreKey_, PreferredSize, Dword(size));
}

bool MouseAppearanceController::BeginDownload(Theme theme, unsigned size) {
    if (IsCompanion(theme) && !memberAccess_) return false;
    const auto index = static_cast<std::size_t>(theme);
    auto descriptor = index < packs_.size() ? packs_[index] : std::nullopt;
    if (const auto* host = Host(theme)) descriptor = host->DownloadPack();
    if (!descriptor) {
        error_ = Error::CursorFilesUnavailable;
        return false;
    }
    CancelDownload();
    error_ = Error::None;
    cancelDownload_.store(false);
    downloadPercent_.store(0);
    const auto pack = *descriptor;
    downloadingTheme_ = theme;
    downloadingSize_ = size;
    try {
        downloadWorker_ = std::thread([this, pack] {
            try {
                const auto ensure = download_ ? download_ : platform::windows::cursor::Ensure;
                downloadResult_ = ensure(pack, downloadRoot_,
                    [this] { return cancelDownload_.load(); },
                    [this](std::uint64_t received, std::uint64_t total) {
                        const auto percent = total ? static_cast<unsigned>(received * 100 / total) : 0;
                        if (downloadPercent_.exchange(percent) != percent && changed_) changed_();
                    });
            } catch (const std::exception&) {
                downloadResult_.clear();
            }
            downloadComplete_.store(true);
            if (!cancelDownload_.load() && changed_) changed_();
        });
    } catch (const std::exception&) {
        downloadingTheme_.reset();
        error_ = Error::DownloadFailed;
        return false;
    }
    return true;
}

bool MouseAppearanceController::SelectTheme(Theme theme) {
    if (IsCompanion(theme) && !memberAccess_) return false;
    if (downloadingTheme_ == theme || queuedCompanion_ == theme) return true;
    // Only another pointer supersedes a pointer transfer. Preserve the desk
    // pet even if it was waiting behind the pointer we are replacing.
    if (theme != Theme::DeskPet && downloadingTheme_) {
        if (*downloadingTheme_ == Theme::DeskPet) {
            queuedCompanion_.reset();
        } else {
            const auto queued = queuedCompanion_;
            CancelDownload();
            if (queued && !BeginDownload(*queued)) return false;
        }
    }
    if (IsCompanion(theme)) {
        const auto* host = Host(theme);
        auto& available = theme == Theme::Midnight ? midnightAvailable_ : deskAvailable_;
        available = host && (CompanionEnabled(theme) || host->Available());
        if (available) {
            if (!EnableCompanion(theme)) return false;
            if (downloadingTheme_) focusAfterDownload_ = false;
            return true;
        }
        if (!host || !host->DownloadPack()) {
            error_ = Error::CursorFilesUnavailable;
            return false;
        }
    } else {
        const auto index = static_cast<std::size_t>(theme);
        if (index >= packs_.size()) {
            error_ = Error::ApplyFailed;
            return false;
        }
        std::error_code error;
        if (!packs_[index] || (HasThemeFiles(theme, PointerBaseSize()) &&
            !std::filesystem::is_directory(downloadedRoots_[index], error))) {
            if (!Apply(theme)) return false;
            if (downloadingTheme_) focusAfterDownload_ = false;
            return true;
        }
    }
    if (!downloadingTheme_) return BeginDownload(theme);
    queuedCompanion_ = theme;
    error_ = Error::None;
    return true;
}

void MouseAppearanceController::StartQueuedDownload() {
    if (!queuedCompanion_) return;
    const auto theme = *queuedCompanion_;
    queuedCompanion_.reset();
    const auto previousError = error_;
    const bool focus = !(companionSelection_ & CompanionBit(theme));
    if (BeginDownload(theme)) {
        focusAfterDownload_ = focus;
        error_ = previousError;
    }
}

void MouseAppearanceController::PumpDownload() {
    for (const auto theme : Companions) {
        const auto bit = CompanionBit(theme);
        if ((startedCompanions_ & bit) && !Host(theme)->Running()) {
            if (DisableCompanions(bit)) error_ = Error::ApplyFailed;
        }
    }
    if (!downloadComplete_.load() || !downloadingTheme_) return;
    if (downloadWorker_.joinable()) downloadWorker_.join();
    const auto theme = *downloadingTheme_;
    const auto size = downloadingSize_;
    downloadingTheme_.reset();
    downloadComplete_.store(false);
    if (downloadResult_.empty()) {
        error_ = Error::DownloadFailed;
        StartQueuedDownload();
        return;
    }
    if (IsCompanion(theme)) {
        auto& available = theme == Theme::Midnight ? midnightAvailable_ : deskAvailable_;
        available = Host(theme) && Host(theme)->Available();
        if (available) EnableCompanion(theme, focusAfterDownload_);
        else error_ = Error::DownloadFailed;
        StartQueuedDownload();
        return;
    }
    const auto index = static_cast<std::size_t>(theme);
    downloadedRoots_[index] = std::move(downloadResult_);
    available_[index] = HasThemeFiles(theme, size ? size : PointerBaseSize());
    if (Apply(theme, size) && !focusAfterDownload_ && CompanionEnabled(Theme::DeskPet))
        editingPointer_ = false;
    StartQueuedDownload();
}

bool MouseAppearanceController::ReadSnapshot(Snapshot& snapshot) const {
    snapshot.clear();
    snapshot.reserve(SnapshotNames.size());
    for (const auto* name : SnapshotNames) {
        SnapshotEntry entry;
        entry.name = name;
        if (!registry_.Read(cursorKey_, entry.name, entry.value)) return false;
        snapshot.push_back(std::move(entry));
    }
    return true;
}

bool MouseAppearanceController::SaveOriginal(const Snapshot& snapshot) {
    if (snapshot.size() != SnapshotNames.size() || !registry_.EnsureKey(restoreKey_)) return false;
    for (std::size_t index = 0; index < snapshot.size(); ++index) {
        if (!SaveOriginalEntry(index, snapshot[index])) {
            registry_.RemoveTree(restoreKey_);
            return false;
        }
    }
    // A restore point is valid only after every original value has been saved.
    if (registry_.Write(restoreKey_, L"version", Dword(2))) return true;
    registry_.RemoveTree(restoreKey_);
    return false;
}

bool MouseAppearanceController::SaveOriginalEntry(std::size_t index, const SnapshotEntry& entry) {
    if (index >= SnapshotNames.size() || entry.name != SnapshotNames[index]) return false;
    const auto presentName = MetadataName(L"present-", index);
    const auto typeName = MetadataName(L"type-", index);
    const auto dataName = MetadataName(L"data-", index);
    const bool present = entry.value.has_value();
    if (!registry_.Write(restoreKey_, presentName, Dword(present ? 1u : 0u)) ||
        !registry_.Write(restoreKey_, typeName, Dword(present ? entry.value->type : 0u)))
        return false;
    if (present) {
        RegistryValue data{REG_BINARY, entry.value->bytes};
        return registry_.Write(restoreKey_, dataName, data);
    }
    return registry_.Remove(restoreKey_, dataName);
}

bool MouseAppearanceController::ReadOriginal(Snapshot& snapshot) {
    snapshot.clear();
    std::optional<RegistryValue> version;
    if (!registry_.Read(restoreKey_, L"version", version) || !version) return false;
    std::uint32_t versionNumber = 0;
    if (!ReadDword(*version, versionNumber) || (versionNumber != 1 && versionNumber != 2)) return false;
    const auto count = versionNumber == 1 ? LegacySnapshotCount : SnapshotNames.size();

    snapshot.reserve(SnapshotNames.size());
    for (std::size_t index = 0; index < count; ++index) {
        std::optional<RegistryValue> presentValue, typeValue;
        if (!registry_.Read(restoreKey_, MetadataName(L"present-", index), presentValue) ||
            !registry_.Read(restoreKey_, MetadataName(L"type-", index), typeValue) ||
            !presentValue || !typeValue)
            return false;
        std::uint32_t present = 0, type = 0;
        if (!ReadDword(*presentValue, present) || present > 1 ||
            !ReadDword(*typeValue, type))
            return false;

        SnapshotEntry entry;
        entry.name = SnapshotNames[index];
        if (present) {
            std::optional<RegistryValue> data;
            if (!registry_.Read(restoreKey_, MetadataName(L"data-", index), data) ||
                !data || data->type != REG_BINARY)
                return false;
            entry.value = RegistryValue{type, data->bytes};
        }
        snapshot.push_back(std::move(entry));
    }
    if (versionNumber == 1) {
        SnapshotEntry pointerSize;
        pointerSize.name = L"CursorBaseSize";
        if (!registry_.Read(cursorKey_, pointerSize.name, pointerSize.value)) return false;
        snapshot.push_back(pointerSize);
        if (!SaveOriginalEntry(LegacySnapshotCount, pointerSize) ||
            !registry_.Write(restoreKey_, L"version", Dword(2)))
            return false;
    }
    return true;
}

bool MouseAppearanceController::WriteSnapshot(const Snapshot& snapshot) {
    bool complete = true;
    for (const auto& entry : snapshot) {
        const bool ok = entry.value
            ? registry_.Write(cursorKey_, entry.name, *entry.value)
            : registry_.Remove(cursorKey_, entry.name);
        complete = ok && complete;
    }
    return complete;
}

bool MouseAppearanceController::RemoveOriginal() {
    return registry_.RemoveTree(restoreKey_);
}

std::wstring MouseAppearanceController::CursorSizeVariant(unsigned size) const {
    if (!ValidPointerBaseSize(size)) return {};
    // Each group contains several embedded sizes. Use the smallest group
    // whose largest image covers the requested live cursor size.
    if (size <= 64) return L"32-48-64";
    if (size <= 128) return L"72-96-128";
    return L"256";
}

std::wstring MouseAppearanceController::InstalledPath(Theme theme,
    const std::wstring& file, unsigned size) const {
    if (theme == Theme::BlackCat)
        return (userCursorRoot_ / L"black-cat" / L"black-cat.cur").wstring();
    const auto* pack = CursorPackFor(theme);
    if (!pack) return {};
    const auto variant = CursorSizeVariant(size);
    if (variant.empty()) return {};
    const auto relative = CursorRelativePath(file.c_str(), variant);
    return relative.empty() ? std::wstring{} :
        (userCursorRoot_ / pack->directory / relative).wstring();
}

bool MouseAppearanceController::ValidPointerBaseSize(unsigned size) const {
    return size >= 32 && size <= 256;
}

std::optional<unsigned> MouseAppearanceController::ReadStoredPointerBaseSize() const {
    std::optional<RegistryValue> value;
    if (!registry_.Read(cursorKey_, L"CursorBaseSize", value)) return {};
    if (!value) return {};
    std::uint32_t size = 0;
    if (!ReadDword(*value, size) || size == 0 || size > 256) return {};
    return size;
}

std::optional<unsigned> MouseAppearanceController::ReadExplicitPointerBaseSize() const {
    const auto size = ReadStoredPointerBaseSize();
    return size && ValidPointerBaseSize(*size) ? size : std::nullopt;
}

std::optional<unsigned> MouseAppearanceController::ReadPreferredSize() const {
    std::optional<RegistryValue> value;
    std::uint32_t size = 0;
    if (!registry_.Read(restoreKey_, PreferredSize, value) || !value ||
        !ReadDword(*value, size) || !ValidPointerBaseSize(size)) return {};
    return size;
}

unsigned MouseAppearanceController::PointerBaseSize() const {
    // CursorBaseSize belongs to Windows and can change even with a theme active.
    // Persist the Lume choice alongside (not inside) the original snapshot.
    std::optional<RegistryValue> version;
    if (!registry_.Read(restoreKey_, L"version", version)) return DefaultPointerBaseSize;
    if (version) {
        if (const auto preferred = ReadPreferredSize()) return *preferred;
    }
    // Older builds had no independent preference. Their 32 px default is
    // ambiguous; only a new explicit choice should keep it after an upgrade.
    const auto legacy = ReadExplicitPointerBaseSize();
    if (!legacy || *legacy == 32 || *legacy == DefaultPointerBaseSize) return DefaultPointerBaseSize;
    if (!version) return SystemTheme() ? *legacy : DefaultPointerBaseSize;
    std::optional<RegistryValue> original;
    if (registry_.Read(restoreKey_, MetadataName(L"data-", LegacySnapshotCount), original) &&
        original && original->bytes == Dword(*legacy).bytes) return DefaultPointerBaseSize;
    return *legacy;
}

std::filesystem::path MouseAppearanceController::PreviewCursorPath(Theme theme, unsigned baseSize) const {
    if (!ValidPointerBaseSize(baseSize)) return {};
    const auto* pack = CursorPackFor(theme);
    if (!pack) return {};
    const auto variant = CursorSizeVariant(baseSize);
    const auto& cursor = pack->roles.front();
    const auto root = ThemeSource(theme, baseSize);
    const auto relative = CursorRelativePath(cursor.file, variant);
    if (root.empty() || relative.empty()) return {};
    return root / pack->directory / relative;
}

std::filesystem::path MouseAppearanceController::ThemeSource(Theme theme, unsigned size) const {
    const auto* pack = CursorPackFor(theme);
    if (!pack) return {};
    const auto variant = CursorSizeVariant(size);
    const auto complete = [&](const std::filesystem::path& root) {
        if (root.empty() || variant.empty()) return false;
        bool supplied = false;
        for (const auto& cursor : pack->roles) {
            const auto relative = CursorRelativePath(cursor.file, variant);
            if (relative.empty()) continue;
            supplied = true;
            std::error_code error;
            const auto file = root / pack->directory / relative;
            if (!std::filesystem::is_regular_file(file, error) || error) return false;
        }
        return supplied;
    };
    const auto index = static_cast<std::size_t>(theme);
    if (complete(downloadedRoots_[index])) return downloadedRoots_[index];
    if (complete(sourceRoot_)) return sourceRoot_;
    if (complete(userCursorRoot_)) return userCursorRoot_;
    return {};
}

bool MouseAppearanceController::HasThemeFiles(Theme theme, unsigned size) const {
    return !ThemeSource(theme, size).empty();
}

bool MouseAppearanceController::CopyThemeFiles(Theme theme, unsigned size) {
    if (sourceRoot_.empty() || userCursorRoot_.empty() ||
        !sourceRoot_.is_absolute() || !userCursorRoot_.is_absolute())
        return false;
    std::error_code error;
    const auto* pack = CursorPackFor(theme);
    if (!pack) return false;

    const auto variant = CursorSizeVariant(size);
    const auto sourceRoot = ThemeSource(theme, size);
    if (sourceRoot.empty()) return false;
    const auto sourceFolder = sourceRoot / pack->directory;
    const auto destinationFolder = userCursorRoot_ / pack->directory;
    // Validate the complete pack before replacing any installed file.
    for (const auto& cursor : pack->roles) {
        const auto file = CursorRelativePath(cursor.file, variant);
        if (file.empty()) continue;
        const auto source = sourceFolder / file;
        error.clear();
        if (!std::filesystem::is_regular_file(source, error) || error) return false;
    }
    for (const auto& cursor : pack->roles) {
        const auto file = CursorRelativePath(cursor.file, variant);
        if (file.empty()) continue;
        if (!CopyCursorFile(sourceFolder / file, destinationFolder / file)) return false;
    }
    return true;
}

bool MouseAppearanceController::WriteString(const std::wstring& name, const std::wstring& value) {
    RegistryValue string;
    string.type = REG_SZ;
    string.bytes.resize((value.size() + 1) * sizeof(wchar_t));
    CopyMemory(string.bytes.data(), value.c_str(), string.bytes.size());
    return registry_.Write(cursorKey_, name, string);
}

bool MouseAppearanceController::RollBack(const Snapshot& snapshot) {
    const bool restored = WriteSnapshot(snapshot);
    const bool refreshed = registry_.RefreshCursors();
    const auto size = ReadStoredPointerBaseSize();
    const bool resized = !size || registry_.ApplySize(*size, SystemTheme());
    return restored && refreshed && resized;
}

bool MouseAppearanceController::Apply(Theme theme, unsigned baseSize) {
    error_ = Error::None;
    if (static_cast<std::size_t>(theme) >= ThemeCount) {
        error_ = Error::ApplyFailed;
        return false;
    }
    Snapshot before;
    if (!ReadSnapshot(before)) {
        error_ = Error::CursorRegistryUnavailable;
        return false;
    }
    Snapshot original;
    std::optional<RegistryValue> version;
    if (!registry_.Read(restoreKey_, L"version", version)) {
        error_ = Error::RestorePointUnavailable;
        return false;
    }
    const bool hadRestorePoint = version.has_value();
    // Resolve before SaveOriginal creates the first Lume restore point.
    const auto size = baseSize == 0 ? PointerBaseSize() : baseSize;
    if (!ValidPointerBaseSize(size)) {
        error_ = Error::ApplyFailed;
        return false;
    }
    if (hadRestorePoint && !ReadOriginal(original)) {
        error_ = Error::RestorePointUnavailable;
        return false;
    }
    if (!hadRestorePoint && !SaveOriginal(before)) {
        error_ = Error::RestorePointUnavailable;
        return false;
    }
    if (!hadRestorePoint && !ReadOriginal(original)) {
        if (!hadRestorePoint) RemoveOriginal();
        error_ = Error::RestorePointUnavailable;
        return false;
    }
    if (!CopyThemeFiles(theme, size)) {
        if (!hadRestorePoint) RemoveOriginal();
        error_ = Error::CursorFilesUnavailable;
        return false;
    }
    const auto fail = [&](Error error) {
        const bool restored = RollBack(before);
        if (restored && !hadRestorePoint) RemoveOriginal();
        error_ = restored ? error : Error::RestoreFailed;
        return false;
    };
    if (!WriteSnapshot(original)) {
        return fail(Error::ApplyFailed);
    }
    if (!registry_.Write(cursorKey_, L"CursorBaseSize", Dword(size)))
        return fail(Error::ApplyFailed);

    if (theme == Theme::BlackCat) {
        if (!WriteString(L"Arrow", InstalledPath(theme, L"", size)) ||
            !WriteString(L"", L"Black cat :D")) {
            return fail(Error::ApplyFailed);
        }
    } else {
        const auto* pack = CursorPackFor(theme);
        if (!pack) return fail(Error::ApplyFailed);
        for (const auto& cursor : pack->roles) {
            if (!WriteString(cursor.role, InstalledPath(theme, cursor.file, size))) {
                return fail(Error::ApplyFailed);
            }
        }
        if (!WriteString(L"", pack->schemeName)) {
            return fail(Error::ApplyFailed);
        }
    }

    if (!registry_.RefreshCursors() || !registry_.ApplySize(size, theme)) {
        return fail(Error::RefreshFailed);
    }
    std::optional<RegistryValue> previousSize;
    if (hadRestorePoint && (companionSelection_ & Follower) &&
        !registry_.Read(restoreKey_, PreferredSize, previousSize)) return fail(Error::ApplyFailed);
    if (!registry_.Write(restoreKey_, PreferredSize, Dword(size)))
        return fail(Error::ApplyFailed);
    if (!DisableCompanions(Follower)) {
        const bool restored = !hadRestorePoint || (previousSize ?
            registry_.Write(restoreKey_, PreferredSize, *previousSize) : registry_.Remove(restoreKey_, PreferredSize));
        return fail(restored ? error_ : Error::RestoreFailed);
    }
    editingPointer_ = true;
    return true;
}

bool MouseAppearanceController::SetPointerBaseSize(unsigned baseSize) {
    error_ = Error::None;
    if (!ValidPointerBaseSize(baseSize)) {
        error_ = Error::ApplyFailed;
        return false;
    }
    std::optional<RegistryValue> currentSize;
    if (!registry_.Read(cursorKey_, L"CursorBaseSize", currentSize)) {
        error_ = Error::CursorRegistryUnavailable;
        return false;
    }
    std::uint32_t current = 0;
    if (currentSize && ReadDword(*currentSize, current) && current == baseSize &&
        ReadPreferredSize() == baseSize) {
        if (downloadingTheme_) downloadingSize_ = baseSize;
        return true;
    }

    Snapshot before;
    if (!ReadSnapshot(before)) {
        error_ = Error::CursorRegistryUnavailable;
        return false;
    }
    std::optional<RegistryValue> version;
    if (!registry_.Read(restoreKey_, L"version", version)) {
        error_ = Error::RestorePointUnavailable;
        return false;
    }
    const bool hadRestorePoint = version.has_value();
    Snapshot original;
    if (hadRestorePoint && !ReadOriginal(original)) {
        error_ = Error::RestorePointUnavailable;
        return false;
    }

    const auto active = SystemTheme();
    // Black Cat changes Arrow only. Its other roles retain the original
    // user scheme captured before Lume changed any cursor.
    const auto* pack = active && *active != Theme::BlackCat ? CursorPackFor(*active) : nullptr;
    const bool hasActiveSize = pack && HasThemeFiles(*active, baseSize);
    if (pack && !hasActiveSize && packs_[static_cast<std::size_t>(*active)] &&
        !downloadingTheme_)
        return BeginDownload(*active, baseSize);
    // A pending size-group repair creates its restore point in Apply only
    // after the download succeeds. Denial or cancellation must leave none.
    if (!hadRestorePoint && (!SaveOriginal(before) || !ReadOriginal(original))) {
        RemoveOriginal();
        error_ = Error::RestorePointUnavailable;
        return false;
    }
    if (pack && (hasActiveSize || !downloadingTheme_) && !CopyThemeFiles(*active, baseSize)) {
        if (!hadRestorePoint) RemoveOriginal();
        error_ = Error::CursorFilesUnavailable;
        return false;
    }
    const auto fail = [&] {
        const bool restored = RollBack(before);
        if (restored && !hadRestorePoint) RemoveOriginal();
        error_ = restored ? Error::ApplyFailed : Error::RestoreFailed;
        return false;
    };
    // While the incoming theme downloads, its size can be applied to the
    // currently installed cursor files. The completed theme supplies the
    // matching source group when PumpDownload commits it.
    if (pack && hasActiveSize) {
        for (const auto& cursor : pack->roles)
            if (!WriteString(cursor.role, InstalledPath(*active, cursor.file, baseSize))) return fail();
    }
    if (!registry_.Write(cursorKey_, L"CursorBaseSize", Dword(baseSize))) return fail();
    if (!registry_.RefreshCursors() || !registry_.ApplySize(baseSize, active)) {
        const bool restored = RollBack(before);
        if (restored && !hadRestorePoint) RemoveOriginal();
        error_ = restored ? Error::RefreshFailed : Error::RestoreFailed;
        return false;
    }
    if (!registry_.Write(restoreKey_, PreferredSize, Dword(baseSize))) return fail();
    if (downloadingTheme_) downloadingSize_ = baseSize;
    return true;
}

bool MouseAppearanceController::RestoreOriginal() {
    const bool hadDownload = downloadingTheme_.has_value();
    CancelDownload();
    error_ = Error::None;
    const bool hadCompanions = companionSelection_ != 0;
    if (!DisableCompanions(Both)) return false;
    editingPointer_ = false;
    if ((hadDownload || hadCompanions) && !CanRestoreOriginal()) return true;
    Snapshot before, original;
    if (!ReadSnapshot(before) || !ReadOriginal(original)) {
        error_ = Error::RestorePointUnavailable;
        return false;
    }
    const bool restored = WriteSnapshot(original) && registry_.RefreshCursors();
    const auto size = ReadStoredPointerBaseSize();
    if (!restored || (size && !registry_.ApplySize(*size, std::nullopt))) {
        RollBack(before);
        error_ = Error::RestoreFailed;
        return false;
    }
    if (!RemoveOriginal()) {
        error_ = Error::RestoreFailed;
        return false;
    }
    return true;
}

bool MouseAppearanceController::CanRestoreOriginal() {
    if (companionSelection_) return true;
    Snapshot original;
    return ReadOriginal(original);
}

std::optional<Theme> MouseAppearanceController::ActiveTheme() const {
    if (editingPointer_ && CompanionEnabled(Theme::DeskPet) && !CompanionEnabled(Theme::Midnight)) {
        if (const auto pointer = SystemTheme()) return pointer;
    }
    if ((companionSelection_ & EditFollower) && CompanionEnabled(Theme::Midnight)) return Theme::Midnight;
    if (CompanionEnabled(Theme::DeskPet)) return Theme::DeskPet;
    if (CompanionEnabled(Theme::Midnight)) return Theme::Midnight;
    return SystemTheme();
}

std::optional<Theme> MouseAppearanceController::SystemTheme() const {
    std::optional<RegistryValue> value;
    std::wstring current;
    if (!registry_.Read(cursorKey_, L"Arrow", value) || !value || !ReadString(*value, current))
        return {};
    const auto cat = InstalledPath(Theme::BlackCat, L"", registry_.CursorSize());
    if (SamePath(current, cat)) return Theme::BlackCat;

    // The Windows pointer size can change after a theme was applied.
    const auto arrow = current;
    for (std::size_t themeIndex = 1; themeIndex < ThemeCount; ++themeIndex) {
        const auto theme = static_cast<Theme>(themeIndex);
        const auto* pack = CursorPackFor(theme);
        for (const unsigned size : {32u, 96u, 144u, 256u}) {
            if (size != 32 && theme != Theme::BlackBowTooth) break;
            if (!SamePath(arrow, InstalledPath(theme, pack->roles.front().file, size))) continue;
            bool matches = true;
            for (std::size_t i = 1; i < pack->roles.size(); ++i) {
                const auto& cursor = pack->roles[i];
                if (!registry_.Read(cursorKey_, cursor.role, value) || !value ||
                    !ReadString(*value, current) ||
                    !SamePath(current, InstalledPath(theme, cursor.file, size))) {
                    matches = false;
                    break;
                }
            }
            if (matches) return theme;
        }
    }
    return {};
}

} // namespace lume::remake::mouse
