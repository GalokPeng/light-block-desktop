#pragma once
namespace lb::performance {
bool preview_uses_qt() noexcept;
void start(wchar_t const* report);
void tick();
}
