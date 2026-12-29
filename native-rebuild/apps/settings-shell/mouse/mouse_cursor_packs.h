#pragma once

#include "apps/settings-shell/mouse/mouse_appearance_controller.h"

#include <array>
#include <string_view>

namespace lume::remake::mouse::detail {

struct CursorRoleFile {
    const wchar_t* role;
    const wchar_t* file;
};

struct CursorPack {
    const wchar_t* directory;
    const wchar_t* schemeName;
    std::array<CursorRoleFile, 17> roles;
};

// New packs use the role names from the source .crs, keeping CUR/ANI bytes intact.
// Black Bow keeps its existing size-group layout.
inline constexpr std::array<CursorPack, ThemeCount> CursorPacks{{
    {L"black-cat", L"Black cat :D", {{
        {L"Arrow", L"black-cat.cur"},
        {L"Help", L""},
        {L"AppStarting", L""},
        {L"Wait", L""},
        {L"Crosshair", L""},
        {L"IBeam", L""},
        {L"NWPen", L""},
        {L"No", L""},
        {L"SizeNS", L""},
        {L"SizeWE", L""},
        {L"SizeNWSE", L""},
        {L"SizeNESW", L""},
        {L"SizeAll", L""},
        {L"UpArrow", L""},
        {L"Hand", L""},
        {L"Pin", L""},
        {L"Person", L""}
    }}},
    {L"black-bow", L"Black Bow tooth", {{
        {L"Arrow", L"{variant}/Black Bow tooth - normal select_{variant}.ani"},
        {L"Help", L"{variant}/help select_{variant}.ani"},
        {L"AppStarting", L"{variant}/working in background_{variant}.ani"},
        {L"Wait", L"{variant}/Black Bow tooth - busy_{variant}.ani"},
        {L"Crosshair", L"{variant}/Black Bow tooth - precision select_{variant}.ani"},
        {L"IBeam", L"{variant}/text select_{variant}.ani"},
        {L"NWPen", L"{variant}/Black Bow tooth - handwritting_{variant}.ani"},
        {L"No", L"{variant}/unavailable_{variant}.ani"},
        {L"SizeNS", L"{variant}/vertical resize_{variant}.ani"},
        {L"SizeWE", L"{variant}/horizontal resize_{variant}.ani"},
        {L"SizeNWSE", L"{variant}/diagonal resize 1_{variant}.ani"},
        {L"SizeNESW", L"{variant}/diagonal resize 2_{variant}.ani"},
        {L"SizeAll", L"{variant}/Black Bow tooth - move_{variant}.ani"},
        {L"UpArrow", L"{variant}/Black Bow tooth - alternate select_{variant}.ani"},
        {L"Hand", L"{variant}/Black Bow tooth - link select_{variant}.ani"},
        {L"Pin", L"{variant}/location select_{variant}.ani"},
        {L"Person", L"{variant}/person select_{variant}.ani"}
    }}},
    {L"bold-cartoon-pixel", L"Bold Cartoon Pixel Set", {{
        {L"Arrow", L"Bold Cartoon Pixel Cursor.cur"},
        {L"Help", L"Help.cur"},
        {L"AppStarting", L"256/AppStarting_256.ani"},
        {L"Wait", L"256/Wait_256.ani"},
        {L"Crosshair", L"Bold Cartoon Pixel - Precision.cur"},
        {L"IBeam", L"Text.cur"},
        {L"NWPen", L"pencil.cur"},
        {L"No", L"NotAllowed.cur"},
        {L"SizeNS", L"NSResize.cur"},
        {L"SizeWE", L"EWResize.cur"},
        {L"SizeNWSE", L"NWResize.cur"},
        {L"SizeNESW", L"NEResize.cur"},
        {L"SizeAll", L"Move.cur"},
        {L"UpArrow", L"Alternate.cur"},
        {L"Hand", L"Bold Cartoon Pixel - Link.cur"},
        {L"Pin", L""},
        {L"Person", L""}
    }}},
    {L"animated-drawn", L"Animated Drawn Cursor Set", {{
        {L"Arrow", L"256/Animated Drawn Set - Pointer_256.ani"},
        {L"Help", L""},
        {L"AppStarting", L"256/Wait_256.ani"},
        {L"Wait", L""},
        {L"Crosshair", L""},
        {L"IBeam", L"256/Type_256.ani"},
        {L"NWPen", L""},
        {L"No", L"256/Unavaliable_256.ani"},
        {L"SizeNS", L""},
        {L"SizeWE", L""},
        {L"SizeNWSE", L""},
        {L"SizeNESW", L""},
        {L"SizeAll", L""},
        {L"UpArrow", L""},
        {L"Hand", L"256/Animated Drawn Set - Link_256.ani"},
        {L"Pin", L""},
        {L"Person", L""}
    }}},
    {L"lightning-1", L"Lightning", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L"Pin.ani"},
        {L"Person", L"Person.ani"}
    }}},
    {L"the-green-and-blue-trailing-neon", L"The Green and Blue Trailing Neon", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L"Pin.ani"},
        {L"Person", L"Person.ani"}
    }}},
    {L"the-green-glowing-nuclear", L"The Green Glowing Nuclear", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L"Pin.ani"},
        {L"Person", L"Person.ani"}
    }}},
    {L"curvy-chrome", L"Curvy Chrome", {{
        {L"Arrow", L"Arrow.cur"},
        {L"Help", L"Help.cur"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.cur"},
        {L"IBeam", L"IBeam.cur"},
        {L"NWPen", L"NWPen.cur"},
        {L"No", L"No.cur"},
        {L"SizeNS", L"SizeNS.cur"},
        {L"SizeWE", L"SizeWE.cur"},
        {L"SizeNWSE", L"SizeNWSE.cur"},
        {L"SizeNESW", L"SizeNESW.cur"},
        {L"SizeAll", L"SizeAll.cur"},
        {L"UpArrow", L"UpArrow.cur"},
        {L"Hand", L"Hand.cur"},
        {L"Pin", L""},
        {L"Person", L""}
    }}},
    {L"bubbles", L"Bubbles", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L"Pin.ani"},
        {L"Person", L"Person.ani"}
    }}},
    {L"water-5", L"Water", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L"Pin.ani"},
        {L"Person", L"Person.ani"}
    }}},
    {L"green-gee-indeed", L"Green Gee Indeed", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L"Pin.ani"},
        {L"Person", L"Person.ani"}
    }}},
    {L"purple-glowing", L"Purple Glowing", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L"Pin.ani"},
        {L"Person", L"Person.ani"}
    }}},
    {L"hand-drawn-4", L"Hand Drawn", {{
        {L"Arrow", L"Arrow.cur"},
        {L"Help", L"Help.cur"},
        {L"AppStarting", L"AppStarting.cur"},
        {L"Wait", L"Wait.cur"},
        {L"Crosshair", L"Crosshair.cur"},
        {L"IBeam", L"IBeam.cur"},
        {L"NWPen", L"NWPen.cur"},
        {L"No", L"No.cur"},
        {L"SizeNS", L"SizeNS.cur"},
        {L"SizeWE", L"SizeWE.cur"},
        {L"SizeNWSE", L"SizeNWSE.cur"},
        {L"SizeNESW", L"SizeNESW.cur"},
        {L"SizeAll", L"SizeAll.cur"},
        {L"UpArrow", L"UpArrow.cur"},
        {L"Hand", L"Hand.cur"},
        {L"Pin", L"Pin.cur"},
        {L"Person", L"Person.cur"}
    }}},
    {L"glowing-rgb", L"Glowing RGB", {{
        {L"Arrow", L"Arrow.cur"},
        {L"Help", L"Help.cur"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.cur"},
        {L"IBeam", L"IBeam.cur"},
        {L"NWPen", L"NWPen.cur"},
        {L"No", L"No.cur"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.cur"},
        {L"Hand", L"Hand.cur"},
        {L"Pin", L""},
        {L"Person", L""}
    }}},
    {L"obsidian-8jan2016", L"Obsidian", {{
        {L"Arrow", L"Arrow.cur"},
        {L"Help", L"Help.cur"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.cur"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.cur"},
        {L"SizeNS", L"SizeNS.cur"},
        {L"SizeWE", L"SizeWE.cur"},
        {L"SizeNWSE", L"SizeNWSE.cur"},
        {L"SizeNESW", L"SizeNESW.cur"},
        {L"SizeAll", L"SizeAll.cur"},
        {L"UpArrow", L"UpArrow.cur"},
        {L"Hand", L"Hand.cur"},
        {L"Pin", L""},
        {L"Person", L""}
    }}},
    {L"lightning-plasma", L"Lightning Plasma", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L""},
        {L"Person", L""}
    }}},
    {L"internal-combustion-animated", L"Internal Combustion (Animated Fire)", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.ani"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.ani"},
        {L"SizeWE", L"SizeWE.ani"},
        {L"SizeNWSE", L"SizeNWSE.ani"},
        {L"SizeNESW", L"SizeNESW.ani"},
        {L"SizeAll", L"SizeAll.ani"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.ani"},
        {L"Pin", L""},
        {L"Person", L""}
    }}},
    {L"hacker", L"Hacker", {{
        {L"Arrow", L"Arrow.ani"},
        {L"Help", L"Help.ani"},
        {L"AppStarting", L"AppStarting.ani"},
        {L"Wait", L"Wait.ani"},
        {L"Crosshair", L"Crosshair.ani"},
        {L"IBeam", L"IBeam.ani"},
        {L"NWPen", L"NWPen.cur"},
        {L"No", L"No.ani"},
        {L"SizeNS", L"SizeNS.cur"},
        {L"SizeWE", L"SizeWE.cur"},
        {L"SizeNWSE", L"SizeNWSE.cur"},
        {L"SizeNESW", L"SizeNESW.cur"},
        {L"SizeAll", L"SizeAll.cur"},
        {L"UpArrow", L"UpArrow.ani"},
        {L"Hand", L"Hand.cur"},
        {L"Pin", L"Pin.cur"},
        {L"Person", L"Person.cur"}
    }}},
}};

constexpr bool CursorPacksValid() {
    constexpr std::array<std::wstring_view, 17> roles{
        L"Arrow", L"Help", L"AppStarting", L"Wait", L"Crosshair", L"IBeam",
        L"NWPen", L"No", L"SizeNS", L"SizeWE", L"SizeNWSE", L"SizeNESW",
        L"SizeAll", L"UpArrow", L"Hand", L"Pin", L"Person"
    };
    for (std::size_t index = 0; index < CursorPacks.size(); ++index) {
        const auto& pack = CursorPacks[index];
        if (!pack.directory || !*pack.directory || !pack.schemeName || !*pack.schemeName ||
            !pack.roles.front().file || !*pack.roles.front().file) return false;
        for (std::size_t earlier = 0; earlier < index; ++earlier)
            if (std::wstring_view(pack.directory) == CursorPacks[earlier].directory) return false;
        for (std::size_t role = 0; role < roles.size(); ++role)
            if (!pack.roles[role].role || !pack.roles[role].file ||
                std::wstring_view(pack.roles[role].role) != roles[role]) return false;
    }
    return true;
}

static_assert(CursorPacksValid(), "Cursor theme definitions require unique ids and all 17 roles");

} // namespace lume::remake::mouse::detail
