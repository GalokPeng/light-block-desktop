#pragma once
namespace lb::organizer {
// Includes built-in shell entries and external shortcuts. Allow recovery of older oversized files.
inline constexpr int entry_limit=16384;
inline constexpr int token_limit=entry_limit*27+2048;
}
