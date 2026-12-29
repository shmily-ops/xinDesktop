#pragma once

#include "apps/settings-shell/settings_text.h"
#include "apps/settings-shell/wallpaper/wallpaper_controller.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <string_view>

namespace lume::remake {

enum class WallpaperTopic : std::uint8_t { All, Nature, City, Anime, Games, Space, Cars, People, Animals, Abstract, Count };

struct ReviewedWallpaper {
    std::string_view id;
    WallpaperTopic topic;
    const wchar_t* title = nullptr;
};
const ReviewedWallpaper* FindReviewedWallpaper(std::string_view id);
std::vector<wallpaper::CatalogItem> ReadIndexedTopic(unsigned topic,
    const wallpaper::CatalogCursor& videos, const wallpaper::CatalogCursor& images);
// First-open discovery covers, in the same order as RCDATA 310..313 in remake.rc.in.
inline constexpr unsigned PanelStarterFlag = 0x80000000u;
inline constexpr int PanelStarterResource = 310;
inline constexpr std::array<std::string_view, 4> PanelStarterIds{
    "static-nature-01285", "static-nature-01196", "static-nature-01787", "static-nature-01607"};
std::array<unsigned, 4> PanelStarterOrder(unsigned seed);
// Static catalog prefix: 0 = shuffled landscapes, 1 = newest, 2 = portraits.
// An unknown catalog revision must use the normal online listing instead.
std::vector<wallpaper::CatalogItem> ReadPanelIndex(const wallpaper::CatalogCursor& images,
    unsigned tab, unsigned seed, std::size_t count);
// A shape hint only for matching IDs with no dimensions in a live listing.
bool IsKnownPortrait(std::string_view id);

inline constexpr labels::Text TopicLabel(WallpaperTopic topic) {
    using Topic = WallpaperTopic;
    switch (topic) {
    case Topic::All:     return {L"精选", L"精選", L"Featured"};
    case Topic::Nature:  return {L"唯美风景", L"唯美風景", L"Nature"};
    case Topic::City:    return {L"城市街景", L"城市街景", L"Cities"};
    case Topic::Anime:   return {L"动漫卡通", L"動漫卡通", L"Anime"};
    case Topic::Games:   return {L"游戏影视", L"遊戲影視", L"Games & TV"};
    case Topic::Space:   return {L"浩瀚星空", L"浩瀚星空", L"Space"};
    case Topic::Cars:    return {L"炫酷跑车", L"炫酷跑車", L"Cars"};
    case Topic::People:  return {L"人物写真", L"人物寫真", L"Portraits"};
    case Topic::Animals: return {L"可爱萌宠", L"可愛萌寵", L"Animals"};
    case Topic::Abstract:return {L"抽象艺术", L"抽象藝術", L"Abstract"};
    default:             return labels::Empty;
    }
}

namespace wallpaper_topics {
constexpr wchar_t Fold(wchar_t c) {
    return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c + L'a' - L'A') : c;
}

// Skip impossible words before substring scans. Collisions only cost an
// extra comparison: the phrase itself always has to match.
constexpr std::uint64_t Letter(wchar_t c) { return 1ull << (c & 63u); }
struct Keyword {
    std::wstring_view text;
    std::uint64_t letters = 0;
    template<std::size_t N> constexpr Keyword(const wchar_t (&word)[N]) : text(word, N - 1) {
        for (const auto c : text) letters |= Letter(c);
    }
};

inline bool Contains(std::wstring_view text, std::wstring_view query) {
    return query.size() <= text.size() &&
        FindStringOrdinal(FIND_FROMSTART, text.data(), static_cast<int>(text.size()),
            query.data(), static_cast<int>(query.size()), TRUE) >= 0;
}
} // namespace wallpaper_topics

// An official ID keeps its reviewed category across languages, page boundaries
// and title corrections. Only imports and new releases need the heuristic.
inline WallpaperTopic TopicOf(const WallpaperItem& item) {
    using Topic = WallpaperTopic;
    const std::string_view id = item.id;
    if (item.official) {
        if (const auto* reviewed = FindReviewedWallpaper(id)) return reviewed->topic;
    }
    constexpr std::array<std::string_view,9> categories{
        "nature","city","anime","games","space","cars","people","animals","abstract"};
    const auto named=std::find(categories.begin(),categories.end(),item.category);
    if(named!=categories.end())return static_cast<Topic>(1+std::distance(categories.begin(),named));
    const auto starts = [id](std::string_view prefix) { return id.substr(0, prefix.size()) == prefix; };
    if (starts("static-demon-slayer-") || starts("static-alchemy-frieren-") ||
        starts("static-anime-")) return Topic::Anime;
    if (starts("static-alchemy-genshin-") || starts("static-alchemy-wuthering-waves-") ||
        starts("static-marvel-")) return Topic::Games;
    if (starts("static-flower-")) return Topic::Nature;
    if (starts("static-car-")) return Topic::Cars;
    if (starts("static-animal-")) return Topic::Animals;

    // The source limits are 512 UTF-8 bytes for titles and 96 ASCII bytes
    // for IDs. Normalize once, on the stack, without retaining a search index.
    std::array<wchar_t, 512 + 96 + 3> text;
    std::size_t size = 0;
    std::uint64_t letters = 0;
    const auto put = [&](wchar_t c) {
        if (size == text.size()) return;
        if (c < 128 && !(c >= L'0' && c <= L'9') && !(c >= L'a' && c <= L'z') && !(c >= L'A' && c <= L'Z'))
            c = L' ';
        c = wallpaper_topics::Fold(c);
        letters |= wallpaper_topics::Letter(c);
        text[size++] = c;
    };
    put(L' ');
    for (const auto c : item.title) put(c);
    put(L' ');
    for (const unsigned char c : id) put(c);
    put(L' ');
    const std::wstring_view words(text.data(), size);
    const auto has = [words, letters](std::initializer_list<wallpaper_topics::Keyword> terms) {
        for (const auto& term : terms)
            if ((letters & term.letters) == term.letters && words.find(term.text) != std::wstring_view::npos) return true;
        return false;
    };

    if (has({L"游戏", L"遊戲", L"原神", L"鸣潮", L"鳴潮", L"崩坏", L"崩壞", L"黑神话", L"黑神話", L"我的世界",
        L" game ", L" gaming ", L"genshin", L"klee ", L" ori ", L"minecraft", L"subnautica",
        L"ghost of tsushima", L"the last of us", L"elden ring", L"zelda", L"hollow knight",
        L" halo ", L"gta5", L"artorias", L"black myth", L"league of legends", L"zenless zone zero"}))
        return Topic::Games;
    if (has({L"动漫", L"動畫", L"动画", L"動漫", L"漫画", L"漫畫", L"卡通", L"芙莉莲", L"芙莉蓮",
        L"初音", L"龙珠", L"龍珠", L"火影", L"海贼王", L"海賊王", L" anime ", L"cartoon", L"comic",
        L"dragon ball", L"pokemon", L"pikachu", L"spirited away", L"ghibli",
        L"miku", L"naruto", L"one piece", L"chainsaw man", L"arcane", L"spongebob"}))
        return Topic::Anime;
    if (starts("static-movie-") || has({L"电影",L"電影",L"影视",L"影視",L"漫威",L"蜘蛛侠",L"蜘蛛俠",
        L"movie",L" film ",L"marvel",L"miles morales",L"spider man",L"spiderman",L"batman",L"star wars"}))
        return Topic::Games;
    if (has({L"跑车",L"跑車",L"汽车",L"汽車",L"赛车",L"賽車",L"保时捷",L"法拉利",L" car ",
        L" cars ",L"supercar",L"porsche",L"ferrari",L"lamborghini",L"mustang"})) return Topic::Cars;
    if (has({L"动物",L"動物",L"萌宠",L"萌寵",L"猫",L"貓",L"狗",L"狐狸",L"老虎",L"熊猫",L"鲸鱼",
        L" animal ",L" pet ",L" cat ",L" dog ",L"kitten",L"puppy",L" fox ",L"tiger",L"panda",L"jellyfish"}))
        return Topic::Animals;
    if (has({L"人物",L"写真",L"寫真",L"人像",L"肖像",L"女孩",L"男孩",L"少女",L"portrait",
        L" girl ",L" boy ",L" woman ",L" man ",L" people "})) return Topic::People;
    if (has({L"星空", L"星云", L"星雲", L"银河", L"銀河", L"黑洞", L"太空", L"宇宙", L"极光", L"極光",
        L"地球", L"星球", L"月亮", L"满月", L"滿月", L" space", L"galaxy", L"galexy", L"universe",
        L"gargantua", L"black hole", L"nebula", L"planet", L" star ", L" stars ", L"starry", L"aurora", L"moon"}))
        return Topic::Space;
    if (has({L"城市", L"都市", L"街", L"地铁", L"地鐵", L"车站", L"車站", L"东京", L"東京", L"上海", L"北京",
        L"咖啡馆", L"咖啡館", L" city", L"street", L"urban", L"skyline", L"tokyo", L"station ", L" cafe "}))
        return Topic::City;
    if (has({L"雨", L"雪", L"冬季", L"冬天", L"雷暴", L" rain ", L"rainy", L"raining", L"rainfall",
        L"snow", L"winter", L"blizzard", L"storm",
        L"森林", L"树林", L"樹林", L"丛林", L"叢林", L"林间", L"林間", L"松林", L"竹林", L"孤树",
        L"孤樹", L"绿草", L"綠草", L"树叶", L"樹葉", L"forest", L"woods", L"woodland", L"jungle", L" tree",
        L"湖", L"海", L"河", L"江", L"溪", L"瀑布", L"水面", L"水岸", L"沙滩", L"沙灘", L"码头", L"碼頭",
        L"船库", L"船庫", L"lake", L"ocean", L" sea ", L"seaside", L"river", L" water", L"beach",
        L"coast", L" dock", L" wave", L"花", L"flower"}))
        return Topic::Nature;
    if (starts("static-nature-") || starts("static-landscape-") ||
        has({L"风景", L"風景", L"山", L"喜马拉雅", L"喜馬拉雅", L"自然", L"峡谷", L"峽谷", L"草原", L"云", L"雲",
            L"日出", L"日落", L"夕阳", L"夕陽", L"樱花", L"櫻花", L"landscape", L"scenery", L"nature", L"mountain",
            L"grass", L"field", L" fuji ", L"cloud", L"sky ", L"sunrise", L"sunset", L"autumn", L"summer", L"sakura"}))
        return Topic::Nature;
    return Topic::Abstract;
}

inline bool WallpaperMatches(const WallpaperItem& item, WallpaperTopic topic, const std::wstring& query) {
    using namespace wallpaper_topics;
    std::wstring_view term = query;
    constexpr std::wstring_view spaces = L" \t\r\n　";
    const auto first = term.find_first_not_of(spaces);
    if (first == term.npos) return topic == WallpaperTopic::All || topic == TopicOf(item);
    term = term.substr(first, term.find_last_not_of(spaces) - first + 1);
    if (topic != WallpaperTopic::All && topic != TopicOf(item)) return false;
    if (Contains(item.title, term) ||
        std::search(item.id.begin(), item.id.end(), term.begin(), term.end(),
            [](unsigned char c, wchar_t q) { return Fold(c) == Fold(q); }) != item.id.end()) return true;
    const auto actual = topic == WallpaperTopic::All ? TopicOf(item) : topic;
    const auto name = TopicLabel(actual);
    return Contains(name.simplified, term) || Contains(name.traditional, term) || Contains(name.english, term);
}

} // namespace lume::remake
