#pragma once

namespace lume::wallpaper {

// Bundled factory wallpaper (森雪) installed into a fresh profile by the
// packaging defaults. The pending marker is consumed once by the wallpaper
// actor so stopping or replacing the wallpaper later is never overridden.
inline constexpr char BuiltinForestSnowId[] = "builtin-forest-snow";
inline constexpr char DefaultWallpaperPendingFile[] = "default-wallpaper-pending.json";

}  // namespace lume::wallpaper
