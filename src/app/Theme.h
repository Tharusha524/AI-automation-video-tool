#pragma once

class QApplication;

namespace mf {

void applyDarkTheme(QApplication& app);

namespace theme {
inline constexpr const char* kAccent = "#3d8bfd";
inline constexpr const char* kDanger = "#e5534b";
} // namespace theme

} // namespace mf
