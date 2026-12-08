// eatlead - the port's own UI text in the game's five languages (the PC Settings menu). The game
// shows English, French, German, Italian or Spanish from kernel.user_language; the menu follows it.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace eatlead {

enum class Lang : uint8_t { kEnglish, kFrench, kGerman, kItalian, kSpanish, kCount };

// The game's language for an XLanguage value (kernel.user_language, as resolved by the title):
// 3 German, 4 French, 5 Spanish, 6 Italian; anything else is English, as the game does.
Lang LangFromXLanguage(int xlanguage);
const char* LangCode(Lang lang);  // "eng", "fre", "ger", "ita", "spa": the game's folder names

// The text for a key. A language without the key falls back to English; an unknown key comes back
// as the key itself, so a missing string shows up on screen instead of vanishing.
std::string_view Tr(Lang lang, std::string_view key);
bool HasString(std::string_view key);
// Whether every language has a non-empty text for the key.
bool IsComplete(std::string_view key);
std::vector<std::string_view> StringKeys();

// Replaces "{name}" in text with value.
std::string Fill(std::string_view text, std::string_view name, std::string_view value);

}  // namespace eatlead
