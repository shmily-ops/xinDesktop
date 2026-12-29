#include "apps/settings-shell/widgets/location_page.h"
#include "apps/settings-shell/widgets/desktop_widget_controller.h"
#include "core/weather/weather.h"
#include "platform/windows/text_util.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>

namespace lume::remake {
namespace {
using C = ui::PageCommand;
using Json = nlohmann::json;
using labels::Text;
using text::Wide;
C Offset(C first, int index) {
    return static_cast<C>(static_cast<int>(first) + index);
}

constexpr Text quick[]{labels::LocationUnset,
    {L"北京", L"北京", L"Beijing"}, {L"上海", L"上海", L"Shanghai"},
    {L"广州", L"廣州", L"Guangzhou"}, {L"深圳", L"深圳", L"Shenzhen"},
    {L"杭州", L"杭州", L"Hangzhou"}, {L"成都", L"成都", L"Chengdu"},
    {L"武汉", L"武漢", L"Wuhan"}, {L"南京", L"南京", L"Nanjing"},
    {L"郑州", L"鄭州", L"Zhengzhou"}};
constexpr const char* geo[] = {"", "geo-1816670", "geo-1796236", "geo-1809858", "geo-1795565",
    "geo-1808926", "geo-1815286", "geo-1791247", "geo-1799962", "geo-1784658"};
static_assert(std::size(geo) == std::size(quick));

int Preset(const std::string& city) {
    const auto& presets = weather::Cities();
    for (std::size_t i = 0; i < presets.size(); ++i)
        if (city == presets[i].id || city == geo[i+1]) return static_cast<int>(i+1);
    return 0;
}
}

std::wstring LocationPage::DisplayName(const std::string& city, std::string_view language) {
    if (const int preset = Preset(city)) return quick[preset].For(language);
    if (const auto place = weather::NamedLocation(city)) return Wide(place->name);
    return labels::LocationUnset.For(language);
}

// Keep only the city names and validated command indices while this page is open.
struct LocationPage::Locations {
    struct ByName {
        bool operator()(const std::wstring& a, const std::wstring& b) const {
            const int order = CompareStringEx(L"zh-CN", 0, a.c_str(), -1, b.c_str(), -1, nullptr, nullptr, 0);
            return order == CSTR_LESS_THAN || (order == 0 && a < b);
        }
    };
    struct City {
        C whole = C::Invalid;
        std::map<std::wstring, C, ByName> districts;
    };
    struct Province {
        C whole = C::Invalid;
        std::map<std::wstring, City, ByName> cities;
    };
    std::map<std::wstring, Province, ByName> provinces;

    Locations() {
        std::wstring executable(32768, L'\0');
        const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        if (!length || length >= executable.size()) return;
        executable.resize(length);
        const auto file = std::filesystem::path(executable).parent_path() / L"ui/assets/weather/locations.json";
        std::error_code ec;
        if (std::filesystem::file_size(file, ec) > 2 * 1024 * 1024 || ec) return;
        std::ifstream input(file, std::ios::binary);
        if (!input) return;
        const auto data = Json::parse(input, nullptr, false);
        if (!data.is_array() || data.size() > weather::SearchCityCapacity) return;
        for (const auto& row : data) {
            if (!row.is_array() || row.size() != 7 ||
                !std::all_of(row.begin(), row.end(), [](const Json& entry) { return entry.is_string(); })) continue;
            const auto index = weather::SearchCityIndex(row[0].get_ref<const std::string&>());
            const auto province = Wide(row[4].get_ref<const std::string&>());
            if (!index || province.empty()) continue;
            const auto command = Offset(C::WeatherSearchCityFirst, static_cast<int>(*index));
            if (row[6] == "province") {
                provinces[province].whole = command;
                continue;
            }
            const auto city = Wide(row[5].get_ref<const std::string&>());
            if (city.empty()) continue;
            if (row[6] == "city") provinces[province].cities[city].whole = command;
            else if (row[6] == "district") {
                const auto name = Wide(row[1].get_ref<const std::string&>());
                if (!name.empty()) provinces[province].cities[city].districts.emplace(name, command);
            }
        }
    }
};

bool LocationPage::Apply(C command) {
    const bool saved = controller_.SetWeatherCity(command);
    if (saved) {
        locationId_.clear();
        RebuildAfterCommit();
    }
    return saved;
}

void LocationPage::Build() {
    if (!controller_.Prepare(DesktopWidgetComponent::Weather)) { SetError(true); return; }
    const auto city = controller_.WeatherCity();
    const auto tr = [this](Text text) { return text.For(language_); };
    rows_.Group({L"天气和灵动岛共用的位置", L"天氣和動態島共用的位置", L"Location for Weather and Dynamic Island"});
    std::vector<std::wstring> names;
    for (auto label : quick) names.emplace_back(tr(label));
    int selected = Preset(city);
    const auto index = weather::SearchCityIndex(selected ? geo[selected] : city);
    const auto active = index ? Offset(C::WeatherSearchCityFirst, static_cast<int>(*index)) : C::Invalid;
    if (index && !selected) {
        if (const auto place = weather::NamedLocation(city)) {
            selected = static_cast<int>(names.size());
            names.push_back(Wide(place->name));
        }
    }
    // The placeholder describes a new profile; it isn't a city to select.
    const int first = selected ? 1 : 0;
    if (first) names.erase(names.begin());
    rows_.Choice({L"当前位置", L"目前位置", L"Current location"}, std::move(names), selected - first,
        [this, active, first, quickCount = static_cast<int>(std::size(quick))](int choice) {
            choice += first;
            if (choice == 0) { RebuildAfterCommit(); return true; }
            return Apply(choice < quickCount ? Offset(C::WeatherCityBeijing, choice - 1) : active);
        });
    if (!locations_) locations_ = std::make_shared<Locations>();
    const auto& provinces = locations_->provinces;
    if (provinces.empty()) { SetError(true); return; }
    rows_.Group({L"按地区选择", L"依地區選擇", L"Choose by region"});
    if (locationId_ != city) {
        locationId_ = city;
        province_.clear();
        city_.clear();
        if (index) {
            for (const auto& region : provinces) {
                if (region.second.whole == active) province_ = region.first;
                for (const auto& locality : region.second.cities) {
                    const auto& area = locality.second;
                    if (area.whole == active || std::any_of(area.districts.begin(), area.districts.end(),
                        [active](const auto& district) { return district.second == active; })) {
                        province_ = region.first;
                        city_ = locality.first;
                        break;
                    }
                }
                if (!province_.empty()) break;
            }
        }
    }
    // Province and city narrow the list. Only a specific district or a "whole"
    // entry changes the saved preference and requests fresh weather.
    const auto choose = [this, &tr](Text title, Text hint, const auto& choices, const std::wstring& current, bool region) {
        std::vector<std::wstring> values{tr(hint)};
        int chosen = 0;
        for (const auto& entry : choices) {
            if (entry.first == current) chosen = static_cast<int>(values.size());
            values.push_back(entry.first);
        }
        rows_.Choice(title, values, chosen, [this, values, region, locations = locations_](int choice) {
            if (static_cast<std::size_t>(choice) >= values.size()) return false;
            auto& destination = region ? province_ : city_;
            destination = choice > 0 ? values[choice] : L"";
            if (region) {
                city_.clear();
                const auto found = locations->provinces.find(province_);
                if (found != locations->provinces.end() && found->second.cities.size() == 1)
                    city_ = found->second.cities.begin()->first;
            }
            RebuildAfterCommit();
            return true;
        });
    };
    choose({L"省份或地区", L"省份或地區", L"Province or region"},
        {L"选择省份", L"選擇省份", L"Choose a province"}, provinces, province_, true);
    const auto region = provinces.find(province_);
    if (region == provinces.end()) return;
    const auto& cities = region->second.cities;
    if (!cities.empty()) {
        choose({L"城市", L"城市", L"City"}, {L"选择城市", L"選擇城市", L"Choose a city"}, cities, city_, false);
    }
    std::vector<std::wstring> areas{tr({L"选择范围", L"選擇範圍", L"Choose an area"})};
    std::vector<C> commands{C::Invalid};
    const auto add = [&](std::wstring name, C command) {
        if (command == C::Invalid) return;
        areas.push_back(std::move(name));
        commands.push_back(command);
    };
    const auto locality = cities.find(city_);
    if (locality == cities.end()) {
        add(tr({L"全省", L"全省", L"Whole province"}), region->second.whole);
    } else {
        add(tr({L"全市", L"全市", L"Whole city"}), locality->second.whole);
        for (const auto& district : locality->second.districts) add(district.first, district.second);
    }
    if (commands.size() <= 1) return;
    const auto match = std::find(commands.begin(), commands.end(), active);
    const auto chosen = match == commands.end() ? 0 : static_cast<int>(match - commands.begin());
    rows_.Choice({L"区县", L"區縣", L"District or county"}, std::move(areas), chosen,
        [this, commands = std::move(commands)](int choice) {
            if (!choice) { RebuildAfterCommit(); return true; }
            return static_cast<std::size_t>(choice) < commands.size() && Apply(commands[choice]);
        });
}
} // namespace lume::remake
