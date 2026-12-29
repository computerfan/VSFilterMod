#pragma once
#include <string>

namespace vsfm {
// A legacy ASS file can mix code pages. Preserve each source byte in a
// wchar_t until the parser has matched a line to its style and \fe tags.
bool DecodeFile(const void* data, size_t bytes, bool detect, std::wstring& out, bool& unicode);
unsigned CodePage(int charset);
bool LeadByte(unsigned page, unsigned char byte);
std::wstring LegacyText(const wchar_t* s, int n, unsigned page);
} // namespace vsfm
