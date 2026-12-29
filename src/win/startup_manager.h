#pragma once

namespace ak::win {

bool IsStartupEnabled();
bool SetStartupEnabled(bool enabled);
void RefreshStartupPathIfEnabled();

} // namespace ak::win
