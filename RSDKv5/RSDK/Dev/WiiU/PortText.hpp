#ifndef PORT_TEXT_WIIU_HPP
#define PORT_TEXT_WIIU_HPP

// The GamePad screen's text in the game's language, from tinaut1986's 3DS port (PortText.cpp there): call sites keep
// the English literal (upper case) and Tr looks it up. The language is the one the game uses (SKU::curSKU.language,
// which the game's options menu sets), read on every call, so the screen follows a change made in the game at once.
// Korean and the two Chinese fall back to English: the console's standard font has no glyphs for them.

#if RETRO_USE_GAMEPAD_UI

namespace RSDK
{
namespace Port
{

// The game's language as one of the port's columns: LANGUAGE_EN..LANGUAGE_JP, anything else LANGUAGE_EN.
int TextLanguage();
// The language's own name (ENGLISH, ESPAÑOL, 日本語...).
const char *LanguageName();

// `english` in the game's language; text with no entry comes back unchanged (new text degrades to English).
const char *Tr(const char *english);

} // namespace Port
} // namespace RSDK

#endif

#endif
