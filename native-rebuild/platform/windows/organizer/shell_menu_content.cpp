#include "platform/windows/organizer/shell_menu_content.h"
#include <oleacc.h>
#include <algorithm>
#include <array>
#include <set>
#include <utility>

namespace lume::platform::windows {
namespace {

std::wstring Lower(std::wstring value) {
    for (auto& character : value)
        if (character >= L'A' && character <= L'Z') character += L'a' - L'A';
    return value;
}

std::wstring ReadText(HMENU menu, UINT position) {
    MENUITEMINFOW item{sizeof(item)};
    item.fMask = MIIM_STRING;
    if (!GetMenuItemInfoW(menu, position, TRUE, &item) || !item.cch || item.cch > 32767) return {};
    std::wstring text(static_cast<std::size_t>(item.cch) + 1, L'\0');
    item.dwTypeData = text.data();
    item.cch = static_cast<UINT>(text.size());
    if (!GetMenuItemInfoW(menu, position, TRUE, &item)) return {};
    text.resize(item.cch);
    return text;
}

std::wstring AccessibleText(ULONG_PTR data) {
    if (!data) return {};
    MSAAMENUINFO accessible{};
    SIZE_T bytes = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(data), &accessible,
        sizeof(accessible), &bytes) || bytes != sizeof(accessible) ||
        accessible.dwMSAASignature != MSAA_MENU_SIG || !accessible.pszWText ||
        !accessible.cchWText || accessible.cchWText > 32767) return {};
    std::wstring text(accessible.cchWText, L'\0');
    const auto expected = text.size() * sizeof(wchar_t);
    if (!ReadProcessMemory(GetCurrentProcess(), accessible.pszWText, text.data(), expected, &bytes) ||
        bytes != expected) return {};
    text.resize(text.find(L'\0') == std::wstring::npos ? text.size() : text.find(L'\0'));
    return text;
}

std::wstring CommandText(IContextMenu* context, UINT command, const ShellMenuContentOptions& options, bool help) {
    if (!context || command < options.shellCommandFirst || command > options.shellCommandLast) return {};
    std::array<wchar_t, 1024> wide{};
    const auto offset = command - options.shellCommandFirst;
    if (SUCCEEDED(context->GetCommandString(offset, help ? GCS_HELPTEXTW : GCS_VERBW, nullptr,
        reinterpret_cast<LPSTR>(wide.data()), static_cast<UINT>(wide.size())))) {
        wide.back() = L'\0';
        if (wide.front()) return wide.data();
    }
    std::array<char, 1024> narrow{};
    if (FAILED(context->GetCommandString(offset, help ? GCS_HELPTEXTA : GCS_VERBA, nullptr,
        narrow.data(), static_cast<UINT>(narrow.size())))) return {};
    narrow.back() = '\0';
    const auto count = MultiByteToWideChar(CP_ACP, 0, narrow.data(), -1, nullptr, 0);
    if (count <= 1) return {};
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    if (!MultiByteToWideChar(CP_ACP, 0, narrow.data(), -1, result.data(), count)) return {};
    result.pop_back();
    return result;
}

bool StartsWithLabel(const std::wstring& text, const wchar_t* prefix) {
    std::wstring normalized;
    for (const auto character : text) {
        if (character == L'\t') break;
        if (character != L'&') normalized += character;
    }
    normalized = Lower(std::move(normalized));
    return normalized.rfind(prefix, 0) == 0;
}

struct Placement {
    unsigned group = 3;
    unsigned order = 0;
};

Placement Classify(const std::wstring& verb, const std::wstring& label, bool submenu) {
    static const std::array<std::pair<const wchar_t*, unsigned>, 12> opening{{
        {L"open", 0}, {L"runas", 10}, {L"runasuser", 11}, {L"opennewwindow", 20},
        {L"opennewtab", 21}, {L"opennewprocess", 22}, {L"explore", 30}, {L"openas", 40},
        {L"edit", 50}, {L"print", 60}, {L"play", 70}, {L"preview", 80}
    }};
    static const std::array<std::pair<const wchar_t*, unsigned>, 10> organizing{{
        {L"cut", 0}, {L"copy", 10}, {L"paste", 20}, {L"pastelink", 21},
        {L"copyaspath", 30}, {L"copypath", 30}, {L"link", 40},
        {L"rename", 60}, {L"delete", 70}, {L"properties", 80}
    }};
    for (const auto& entry : opening) if (verb == entry.first) return {0, entry.second};
    for (const auto& entry : organizing) if (verb == entry.first) return {2, entry.second};
    if (verb == L"sendto") return {3, 100};
    if (submenu) {
        if (StartsWithLabel(label, L"open with") || StartsWithLabel(label, L"打开方式") ||
            StartsWithLabel(label, L"開啟方式")) return {0, 40};
        if (StartsWithLabel(label, L"send to") || StartsWithLabel(label, L"发送到") ||
            StartsWithLabel(label, L"傳送到")) return {3, 100};
    }
    return {};
}

bool ContainsCommand(HMENU menu, UINT command, std::set<HMENU>& visited) {
    if (!menu || !visited.insert(menu).second) return false;
    const auto count = GetMenuItemCount(menu);
    for (int index = 0; index < count; ++index) {
        MENUITEMINFOW item{sizeof(item)};
        item.fMask = MIIM_ID | MIIM_SUBMENU;
        if (!GetMenuItemInfoW(menu, static_cast<UINT>(index), TRUE, &item)) return true;
        if ((!item.hSubMenu && item.wID == command) ||
            (item.hSubMenu && ContainsCommand(item.hSubMenu, command, visited))) return true;
    }
    return false;
}

}

struct ShellMenuContent::State {
    struct Entry {
        MENUITEMINFOW item{sizeof(item)};
        std::wstring label;
        Placement placement;
    };
    HMENU root = nullptr;
    std::vector<HMENU> owned;

    ~State() {
        // Remove, rather than delete, borrowed submenu references. Their
        // original parent remains responsible for their complete lifetime.
        for (const auto menu : owned)
            while (GetMenuItemCount(menu) > 0)
                if (!RemoveMenu(menu, 0, MF_BYPOSITION)) break;
        for (const auto menu : owned) DestroyMenu(menu);
    }

    HMENU Create() {
        const auto menu = CreatePopupMenu();
        if (!menu) return nullptr;
        try { owned.push_back(menu); }
        catch (...) { DestroyMenu(menu); throw; }
        return menu;
    }

    bool Append(HMENU menu, const Entry& entry) {
        auto item = entry.item;
        item.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_DATA |
            MIIM_BITMAP | MIIM_CHECKMARKS;
        if (!entry.label.empty()) {
            item.fMask |= MIIM_STRING;
            item.dwTypeData = const_cast<LPWSTR>(entry.label.c_str());
            item.cch = static_cast<UINT>(entry.label.size());
        }
        return InsertMenuItemW(menu, static_cast<UINT>(GetMenuItemCount(menu)), TRUE, &item) != FALSE;
    }

    bool Separator() {
        return GetMenuItemCount(root) == 0 || AppendMenuW(root, MF_SEPARATOR, 0, nullptr) != FALSE;
    }

    bool Build(HMENU original, IContextMenu* context, const ShellMenuContentOptions& options) {
        if (!IsMenu(original) || !options.showAllCommand || options.showAllLabel.empty() ||
            options.moreActionsLabel.empty() || options.shellCommandFirst > options.shellCommandLast ||
            (options.showAllCommand >= options.shellCommandFirst && options.showAllCommand <= options.shellCommandLast))
            return false;
        std::set<HMENU> visited;
        if (ContainsCommand(original, options.showAllCommand, visited)) return false;
        std::set<UINT> appCommands;
        for (const auto& action : options.appActions) {
            visited.clear();
            if (!action.command || action.label.empty() || action.command == options.showAllCommand ||
                (action.command >= options.shellCommandFirst && action.command <= options.shellCommandLast) ||
                !appCommands.insert(action.command).second || ContainsCommand(original, action.command, visited)) return false;
        }
        std::vector<Entry> entries;
        const auto count = GetMenuItemCount(original);
        for (int index = 0; index < count; ++index) {
            Entry entry;
            entry.item.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_DATA |
                MIIM_BITMAP | MIIM_CHECKMARKS;
            if (!GetMenuItemInfoW(original, static_cast<UINT>(index), TRUE, &entry.item)) return false;
            if (entry.item.fType & MFT_SEPARATOR) continue;
            entry.label = ReadText(original, static_cast<UINT>(index));
            auto verb = Lower(CommandText(context, entry.item.wID, options, false));
            if (entry.item.wID == options.renameCommand && options.renameCommand) verb = L"rename";
            if (entry.label.empty() && (entry.item.fType & MFT_OWNERDRAW))
                entry.label = AccessibleText(entry.item.dwItemData);
            if (entry.label.empty()) {
                entry.label = CommandText(context, entry.item.wID, options, true);
                // Help text can contain whole sentences.
                if (entry.label.size() > 100) entry.label.clear();
            }
            // The full menu retains extensions whose drawing has no readable
            // text. Showing them under a synthetic parent would depend on an
            // extension accepting a different HMENU in its draw callbacks.
            if (entry.label.empty() && (entry.item.fType & MFT_OWNERDRAW)) continue;
            if ((verb == L"copyaspath" || verb == L"copypath") && !options.copyPathLabel.empty())
                entry.label = options.copyPathLabel;
            if (verb == L"link" && !options.createShortcutLabel.empty()) entry.label = options.createShortcutLabel;
            entry.placement = Classify(verb, entry.label, entry.item.hSubMenu != nullptr);
            entries.push_back(std::move(entry));
        }
        if (entries.empty()) return false;
        std::stable_sort(entries.begin(), entries.end(), [](const Entry& first, const Entry& second) {
            return std::pair{first.placement.group, first.placement.order} <
                std::pair{second.placement.group, second.placement.order};
        });
        root = Create();
        if (!root) return false;
        MENUINFO menuStyle{sizeof(menuStyle)};
        menuStyle.fMask = MIM_STYLE;
        if (GetMenuInfo(original, &menuStyle) && !SetMenuInfo(root, &menuStyle)) return false;
        bool anyGroup = false;
        for (unsigned group = 0; group < 3; ++group) {
            if (group == 1) {
                if (options.appActions.empty()) continue;
                if (anyGroup && !Separator()) return false;
                for (const auto& action : options.appActions)
                    if (!AppendMenuW(root, MF_STRING | (action.enabled ? MF_ENABLED : MF_GRAYED),
                        action.command, action.label.c_str())) return false;
                anyGroup = true;
                continue;
            }
            bool started = false;
            for (const auto& entry : entries) {
                if (entry.placement.group != group) continue;
                if (!started && anyGroup && !Separator()) return false;
                started = true;
                anyGroup = true;
                if (!Append(root, entry)) return false;
            }
        }
        if (anyGroup && !Separator()) return false;
        if (!AppendMenuW(root, MF_STRING, options.showAllCommand, options.showAllLabel.c_str())) return false;
        const auto extraCount = std::count_if(entries.begin(), entries.end(),
            [](const Entry& entry) { return entry.placement.group == 3; });
        if (!extraCount) return true;
        if (!Separator()) return false;
        HMENU more = nullptr;
        unsigned kept = 0;
        for (const auto& entry : entries) {
            if (entry.placement.group != 3) continue;
            const bool direct = extraCount <= 6 || entry.placement.order == 100 ||
                (entry.item.hSubMenu && kept < 4);
            if (direct) {
                if (!Append(root, entry)) return false;
                ++kept;
            } else {
                if (!more) more = Create();
                if (!more || !Append(more, entry)) return false;
            }
        }
        return !more || AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(more),
            options.moreActionsLabel.c_str()) != FALSE;
    }
};

ShellMenuContent::ShellMenuContent(HMENU original, IContextMenu* context, const ShellMenuContentOptions& options)
    : original_(original) {
    try {
        auto state = std::make_unique<State>();
        if (state->Build(original, context, options)) state_ = std::move(state);
    } catch (...) {}
}
ShellMenuContent::~ShellMenuContent() = default;
HMENU ShellMenuContent::Menu() const { return state_ ? state_->root : original_; }
bool ShellMenuContent::Grouped() const { return state_ != nullptr; }
HMENU ShellMenuContent::NativePopup(HMENU displayed) const {
    if (state_ && std::find(state_->owned.begin(), state_->owned.end(), displayed) != state_->owned.end())
        return nullptr;
    return displayed;
}

}
