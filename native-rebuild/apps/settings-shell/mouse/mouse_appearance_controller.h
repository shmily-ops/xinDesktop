#pragma once

#include "platform/windows/cursor_theme_download.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace lume::remake::mouse {

enum class Theme {
    BlackCat,
    BlackBowTooth,
    BoldCartoonPixel,
    AnimatedDrawn,
    Lightning,
    NeonTrail,
    NuclearGlow,
    CurvyChrome,
    Bubbles,
    Water,
    GreenGee,
    PurpleGlowing,
    HandDrawn,
    GlowingRgb,
    Obsidian,
    LightningPlasma,
    InternalCombustion,
    Hacker,
    Count,
    // A companion is not a Windows cursor pack. Keep its ID outside the catalog.
    Midnight,
    DeskPet
};

inline constexpr std::size_t ThemeCount = static_cast<std::size_t>(Theme::Count);
inline constexpr bool IsCompanion(Theme theme) {
    return theme == Theme::Midnight || theme == Theme::DeskPet;
}

enum class Error {
    None,
    CursorFilesUnavailable,
    CursorRegistryUnavailable,
    RestorePointUnavailable,
    ApplyFailed,
    RefreshFailed,
    RestoreFailed,
    DownloadFailed
};

struct RegistryValue {
    std::uint32_t type = 0;
    std::vector<std::uint8_t> bytes;
};

class CursorRegistry {
public:
    virtual ~CursorRegistry() = default;
    virtual bool Read(const std::wstring& key, const std::wstring& name,
        std::optional<RegistryValue>& value) const = 0;
    virtual bool Write(const std::wstring& key, const std::wstring& name,
        const RegistryValue& value) = 0;
    virtual bool Remove(const std::wstring& key, const std::wstring& name) = 0;
    virtual bool EnsureKey(const std::wstring& key) = 0;
    virtual bool RemoveTree(const std::wstring& key) = 0;
    virtual bool RefreshCursors() = 0;
    // Only files supplied by this theme get visual normalization. A size-only
    // change or restoration of the user's original scheme has no Lume theme.
    virtual bool ApplySize(unsigned, std::optional<Theme>) = 0;
    virtual unsigned CursorSize() const = 0;
};

class WindowsCursorRegistry final : public CursorRegistry {
public:
    bool Read(const std::wstring& key, const std::wstring& name,
        std::optional<RegistryValue>& value) const override;
    bool Write(const std::wstring& key, const std::wstring& name,
        const RegistryValue& value) override;
    bool Remove(const std::wstring& key, const std::wstring& name) override;
    bool EnsureKey(const std::wstring& key) override;
    bool RemoveTree(const std::wstring& key) override;
    bool RefreshCursors() override;
    bool ApplySize(unsigned size, std::optional<Theme> theme) override;
    unsigned CursorSize() const override;
};

inline constexpr int MidnightMinimum = 36;
inline constexpr int MidnightMaximum = 150;
inline constexpr unsigned MidnightDefaultSize = 80;
inline constexpr unsigned CatSkinCount = 16;
inline constexpr unsigned CatToyCount = 6;

struct MidnightOptions {
    unsigned opacity = 100, volume = 50, toy = 1, skin = 0;
    bool hidePointer = true, showDot = true, hideTyping = true, naps = true, sounds = true;

    bool Valid() const {
        return opacity >= 30 && opacity <= 100 && volume >= 5 && volume <= 100 && toy < CatToyCount && skin < CatSkinCount;
    }
    // Stable wire format shared with the downloadable companion. Keep defaults
    // and the order of existing skins compatible with saved selections.
    std::uint32_t Encode() const {
        return opacity | (volume << 7) | (toy << 14) | (hidePointer << 20) | (showDot << 21) |
            (hideTyping << 22) | (naps << 23) | (sounds << 24) | (skin << 25);
    }
    static MidnightOptions Decode(std::uint32_t bits) {
        MidnightOptions result{bits & 127u, (bits >> 7) & 127u, (bits >> 14) & 63u, bits >> 25,
            (bits & (1u << 20)) != 0, (bits & (1u << 21)) != 0, (bits & (1u << 22)) != 0,
            (bits & (1u << 23)) != 0, (bits & (1u << 24)) != 0};
        return result.Valid() ? result : MidnightOptions{};
    }
};

// Desk settings are independent of the pointer follower. Size lives in the
// same preference so a group reset can be applied and rolled back as one edit.
struct DeskOptions {
    unsigned size = 240, skin = 0, opacity = 100, mode = 0, corner = 0;
    bool locked = false, fade = false, hideFullscreen = true, animateSwap = true, showKeyNames = true;
    unsigned toy = 1;
    bool naps = true;

    static constexpr unsigned MinSize = 128, MaxSize = 480;
    // Preserve the wire layout for older helpers, but ignore retired controls
    // both when loading preferences and when receiving a settings edit.
    DeskOptions Normalized() const {
        auto result = *this;
        // A previously inactive keyboard preference must not reveal typed keys on migration.
        result.showKeyNames = mode == 0 && showKeyNames;
        result.mode = 0;
        result.opacity = 100;
        result.corner = 0;
        result.locked = false;
        return result;
    }
    bool Valid() const {
        return size >= MinSize && size <= MaxSize && skin < CatSkinCount && opacity >= 30 &&
            opacity <= 100 && mode < 3 && corner < 4 && toy < CatToyCount;
    }
    // WM_APP + 0x43: keep the original low 30 bits. Bit 34 distinguishes an
    // explicit "no naps, no toy" from an older shell's missing preferences.
    std::uint64_t Wire() const {
        return Pack(opacity) | (std::uint64_t{Activity()} << 30) | (1ull << 34);
    }
    std::uint32_t Encode() const {
        // Persist one DWORD. The retired opacity field only ever accepted
        // 30..100; the previous shell normalizes it to 100 before validation.
        return Pack(naps && toy == 1 ? opacity : ActivityTag | Activity());
    }
    static DeskOptions Decode(std::uint32_t bits) {
        DeskOptions result{bits & 511u, (bits >> 9) & 15u, (bits >> 13) & 127u,
            (bits >> 20) & 3u, (bits >> 22) & 3u, (bits & (1u << 24)) != 0,
            (bits & (1u << 25)) != 0, (bits & (1u << 26)) != 0, (bits & (1u << 27)) != 0,
            // Legacy bit 28 hid all hints; bit 29 opted in to visible key names.
            (bits & (1u << 28)) == 0 && (bits & (1u << 29)) != 0};
        if ((result.opacity & ActivityTag) == ActivityTag && (result.opacity & 7u) < CatToyCount) {
            result.toy = result.opacity & 7u;
            result.naps = (result.opacity & 8u) != 0;
        }
        result = result.Normalized();
        return result.Valid() && (bits >> 30) == 0 ? result : DeskOptions{};
    }

private:
    static constexpr unsigned ActivityTag = 0x70u;
    unsigned Activity() const { return toy | (naps ? 8u : 0u); }
    std::uint32_t Pack(unsigned opacityField) const {
        return size | (skin << 9) | (opacityField << 13) | (mode << 20) | (corner << 22) |
            (locked << 24) | (fade << 25) | (hideFullscreen << 26) | (animateSwap << 27) |
            (showKeyNames ? (1u << 29) : (1u << 28));
    }
};

class MidnightHost {
public:
    virtual ~MidnightHost() = default;
    virtual std::filesystem::path PreviewPath() const = 0;
    virtual void RequestPreview(const std::function<void()>&) {}
    virtual std::optional<platform::windows::cursor::Pack> DownloadPack() const { return {}; }
    virtual bool Available() const { return true; }
    virtual bool Configure(const MidnightOptions& options) = 0;
    virtual bool ConfigureDesk(const DeskOptions&, bool = false) { return false; }
    virtual bool Start(unsigned size, std::function<void()> exited) = 0;
    virtual bool Running() const = 0;
    virtual bool Resize(unsigned size) = 0;
    virtual void Stop() = 0;
};

class MouseAppearanceController final {
public:
    using Download = std::function<std::filesystem::path(
        const platform::windows::cursor::Pack&, const std::filesystem::path&,
        const platform::windows::cursor::Cancelled&, const platform::windows::cursor::Progress&)>;
    MouseAppearanceController(CursorRegistry& registry, std::filesystem::path sourceRoot,
        std::filesystem::path userCursorRoot,
        std::wstring cursorKey = L"Control Panel\\Cursors",
        std::wstring restoreKey = L"Software\\LumeRemake\\MouseAppearance\\Original",
        Download download = {});
    ~MouseAppearanceController();

    unsigned PointerBaseSize() const;
    bool SelectTheme(Theme theme);
    void SetMemberAccess(bool allowed);
    bool MemberAccess() const { return memberAccess_; }
    bool CompanionEnabled(Theme theme) const;
    bool ToggleCompanion(Theme theme);
    void SetChangedCallback(std::function<void()> changed);
    void PumpDownload();
    void Shutdown();
    bool ReapplySavedSize();
    void AttachMidnight(MidnightHost& host, MidnightHost* desk = nullptr);
    void RequestMidnightPreview();
    const DeskOptions& DeskSettings() const { return deskOptions_; }
    bool SetDeskOptions(const DeskOptions& options, bool resetPosition = false);
    const MidnightOptions& Options() const { return midnightOptions_; }
    bool SetMidnightOptions(const MidnightOptions& options);
    bool ResetSettings(std::optional<Theme> selected);
    unsigned MidnightSize() const { return midnightSize_; }
    bool SetMidnightSize(unsigned size);
    bool ThemeAvailable(Theme theme) const;
    std::optional<Theme> DownloadingTheme() const { return downloadingTheme_; }
    std::optional<Theme> QueuedCompanion() const { return queuedCompanion_; }
    unsigned DownloadPercent() const { return downloadPercent_.load(); }
    std::filesystem::path PreviewImagePath(Theme theme) const;
    bool Apply(Theme theme, unsigned baseSize = 0);
    bool SetPointerBaseSize(unsigned baseSize);
    std::filesystem::path PreviewCursorPath(Theme theme, unsigned baseSize) const;
    bool RestoreOriginal();
    bool CanRestoreOriginal();
    // The Windows scheme and the panel being edited can differ while the desk pet runs.
    std::optional<Theme> SystemTheme() const;
    std::optional<Theme> ActiveTheme() const;
    Error LastError() const { return error_; }

private:
    void RestoreCompanions();
    void StopCompanions(unsigned mask);
    bool EnableCompanion(Theme theme, bool focus = true);
    bool SaveCompanions(unsigned selection);
    bool DisableCompanions(unsigned mask);
    void StartQueuedDownload();
    MidnightHost* Host(Theme theme) const {
        return theme == Theme::Midnight ? midnight_ : theme == Theme::DeskPet ? desk_ : nullptr;
    }
    MidnightHost* midnight_ = nullptr;
    MidnightHost* desk_ = nullptr;
    DeskOptions deskOptions_;
    bool deskAvailable_ = false;
    MidnightOptions midnightOptions_;
    bool midnightAvailable_ = false;
    unsigned midnightSize_ = MidnightDefaultSize;
    // Saved selection survives an offline start; started tracks live hosts only.
    unsigned companionSelection_ = 0;
    unsigned startedCompanions_ = 0;
    bool memberAccess_ = false;
    bool editingPointer_ = false;
    // One worker serves the two independent selections: desk pet and pointer (including Midnight).
    std::optional<Theme> queuedCompanion_;
    bool focusAfterDownload_ = true;
    struct SnapshotEntry {
        std::wstring name;
        std::optional<RegistryValue> value;
    };
    using Snapshot = std::vector<SnapshotEntry>;

    bool ReadSnapshot(Snapshot& snapshot) const;
    bool SaveOriginal(const Snapshot& snapshot);
    bool SaveOriginalEntry(std::size_t index, const SnapshotEntry& entry);
    bool ReadOriginal(Snapshot& snapshot);
    bool ValidPointerBaseSize(unsigned size) const;
    std::optional<unsigned> ReadStoredPointerBaseSize() const;
    std::optional<unsigned> ReadExplicitPointerBaseSize() const;
    std::optional<unsigned> ReadPreferredSize() const;
    bool WriteSnapshot(const Snapshot& snapshot);
    bool RemoveOriginal();
    bool CopyThemeFiles(Theme theme, unsigned size);
    bool HasThemeFiles(Theme theme, unsigned size) const;
    std::filesystem::path ThemeSource(Theme theme, unsigned size) const;
    void LoadDownloadCatalog();
    bool BeginDownload(Theme theme, unsigned size = 0);
    void CancelDownload();
    std::wstring InstalledPath(Theme theme, const std::wstring& file, unsigned size) const;
    std::wstring CursorSizeVariant(unsigned size) const;
    bool WriteString(const std::wstring& name, const std::wstring& value);
    bool RollBack(const Snapshot& snapshot);

    CursorRegistry& registry_;
    std::filesystem::path sourceRoot_;
    std::filesystem::path userCursorRoot_;
    std::wstring cursorKey_;
    std::wstring restoreKey_;
    Error error_ = Error::None;
    std::array<std::optional<platform::windows::cursor::Pack>, ThemeCount> packs_;
    std::array<std::filesystem::path, ThemeCount> downloadedRoots_;
    std::array<bool, ThemeCount> available_{};
    std::filesystem::path downloadRoot_;
    std::function<void()> changed_;
    Download download_;
    std::thread downloadWorker_;
    std::atomic<bool> cancelDownload_{false};
    std::atomic<bool> downloadComplete_{false};
    std::atomic<unsigned> downloadPercent_{0};
    std::optional<Theme> downloadingTheme_;
    unsigned downloadingSize_ = 0;
    std::filesystem::path downloadResult_;
};

} // namespace lume::remake::mouse
