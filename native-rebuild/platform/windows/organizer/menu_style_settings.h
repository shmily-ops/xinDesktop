#pragma once
#include "platform/windows/organizer/menu_style.h"
#include <string>

namespace lume::platform::windows {

// Reads and writes the small JSON profile used by the settings page and by
// dock_session when it builds a running-app context menu.
bool ReadMenuStyle(const std::string& absoluteFilePath, MenuStyleOptions& out);
bool WriteMenuStyle(const std::string& absoluteFilePath, const MenuStyleOptions& value);

class MenuStyleSettings final {
public:
    bool Initialize(const std::string& absoluteFilePath);
    bool Available() const { return !path_.empty(); }
    const MenuStyleOptions& Values() const { return values_; }
    bool Save(const MenuStyleOptions& next);

private:
    MenuStyleOptions values_ = DefaultMenuStyle;
    std::string path_;
};

}
