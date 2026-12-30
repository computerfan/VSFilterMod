/*
 *	Copyright (C) 2003-2006 Gabest
 *	http://www.gabest.org
 *
 *  This Program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2, or (at your option)
 *  any later version.
 *
 *  This Program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with GNU Make; see the file COPYING.  If not, write to
 *  the Free Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
 *  http://www.gnu.org/copyleft/gpl.html
 *
 */

#include "stdafx.h"
#include <algorithm>
#include "STS.h"
#ifdef VMOD_CSRI
#include "../libass-vmod/Utf8.h"
#ifndef _WIN32
#include <sys/stat.h>
#endif
#endif
#ifndef VMOD_PORTABLE
#include <atlbase.h>
#include <atlconv.h>
#include <atlstr.h>

#include "RealTextParser.h"
#endif

#include "Limits.h"
#include "EffectRandom.h"
#include "PackedLines.h"
#include <fstream>

static long revcolor(long c)
{
    return ((c & 0xff0000) >> 16) + (c & 0xff00) + ((c & 0xff) << 16);
}

// gathered from http://www.netwave.or.jp/~shikai/shikai/shcolor.htm

struct htmlcolor
{
    const TCHAR* name;
    DWORD color;
} hmtlcolors[] =
{
    {_T("white"), 0xffffff},
    {_T("whitesmoke"), 0xf5f5f5},
    {_T("ghostwhite"), 0xf8f8ff},
    {_T("snow"), 0xfffafa},
    {_T("gainsboro"), 0xdcdcdc},
    {_T("lightgrey"), 0xd3d3d3},
    {_T("silver"), 0xc0c0c0},
    {_T("darkgray"), 0xa9a9a9},
    {_T("gray"), 0x808080},
    {_T("dimgray"), 0x696969},
    {_T("lightslategray"), 0x778899},
    {_T("slategray"), 0x708090},
    {_T("darkslategray"), 0x2f4f4f},
    {_T("black"), 0x000000},

    {_T("azure"), 0xf0ffff},
    {_T("aliceblue"), 0xf0f8ff},
    {_T("mintcream"), 0xf5fffa},
    {_T("honeydew"), 0xf0fff0},
    {_T("lightcyan"), 0xe0ffff},
    {_T("paleturqoise"), 0xafeeee},
    {_T("powderblue"), 0xb0e0e6},
    {_T("lightblue"), 0xadd8ed},
    {_T("lightsteelblue"), 0xb0c4de},
    {_T("skyblue"), 0x87ceeb},
    {_T("lightskyblue"), 0x87cefa},
    {_T("cyan"), 0x00ffff},
    {_T("aqua"), 0x00ff80},
    {_T("deepskyblue"), 0x00bfff},
    {_T("aquamarine"), 0x7fffd4},
    {_T("turquoise"), 0x40e0d0},
    {_T("darkturquoise"), 0x00ced1},
    {_T("lightseagreen"), 0x20b2aa},
    {_T("mediumturquoise"), 0x40e0dd},
    {_T("mediumaquamarine"), 0x66cdaa},
    {_T("cadetblue"), 0x5f9ea0},
    {_T("teal"), 0x008080},
    {_T("darkcyan"), 0x008b8b},
    {_T("comflowerblue"), 0x6495ed},
    {_T("dodgerblue"), 0x1e90ff},
    {_T("steelblue"), 0x4682b4},
    {_T("royalblue"), 0x4169e1},
    {_T("blue"), 0x0000ff},
    {_T("mediumblue"), 0x0000cd},
    {_T("mediumslateblue"), 0x7b68ee},
    {_T("slateblue"), 0x6a5acd},
    {_T("darkslateblue"), 0x483d8b},
    {_T("darkblue"), 0x00008b},
    {_T("midnightblue"), 0x191970},
    {_T("navy"), 0x000080},

    {_T("palegreen"), 0x98fb98},
    {_T("lightgreen"), 0x90ee90},
    {_T("mediumspringgreen"), 0x00fa9a},
    {_T("springgreen"), 0x00ff7f},
    {_T("chartreuse"), 0x7fff00},
    {_T("lawngreen"), 0x7cfc00},
    {_T("lime"), 0x00ff00},
    {_T("limegreen"), 0x32cd32},
    {_T("greenyellow"), 0xadff2f},
    {_T("yellowgreen"), 0x9acd32},
    {_T("darkseagreen"), 0x8fbc8f},
    {_T("mediumseagreen"), 0x3cb371},
    {_T("seagreen"), 0x2e8b57},
    {_T("olivedrab"), 0x6b8e23},
    {_T("forestgreen"), 0x228b22},
    {_T("green"), 0x008000},
    {_T("darkkhaki"), 0xbdb76b},
    {_T("olive"), 0x808000},
    {_T("darkolivegreen"), 0x556b2f},
    {_T("darkgreen"), 0x006400},

    {_T("floralwhite"), 0xfffaf0},
    {_T("seashell"), 0xfff5ee},
    {_T("ivory"), 0xfffff0},
    {_T("beige"), 0xf5f5dc},
    {_T("cornsilk"), 0xfff8dc},
    {_T("lemonchiffon"), 0xfffacd},
    {_T("lightyellow"), 0xffffe0},
    {_T("lightgoldenrodyellow"), 0xfafad2},
    {_T("papayawhip"), 0xffefd5},
    {_T("blanchedalmond"), 0xffedcd},
    {_T("palegoldenrod"), 0xeee8aa},
    {_T("khaki"), 0xf0eb8c},
    {_T("bisque"), 0xffe4c4},
    {_T("moccasin"), 0xffe4b5},
    {_T("navajowhite"), 0xffdead},
    {_T("peachpuff"), 0xffdab9},
    {_T("yellow"), 0xffff00},
    {_T("gold"), 0xffd700},
    {_T("wheat"), 0xf5deb3},
    {_T("orange"), 0xffa500},
    {_T("darkorange"), 0xff8c00},

    {_T("oldlace"), 0xfdf5e6},
    {_T("linen"), 0xfaf0e6},
    {_T("antiquewhite"), 0xfaebd7},
    {_T("lightsalmon"), 0xffa07a},
    {_T("darksalmon"), 0xe9967a},
    {_T("salmon"), 0xfa8072},
    {_T("lightcoral"), 0xf08080},
    {_T("indianred"), 0xcd5c5c},
    {_T("coral"), 0xff7f50},
    {_T("tomato"), 0xff6347},
    {_T("orangered"), 0xff4500},
    {_T("red"), 0xff0000},
    {_T("crimson"), 0xdc143c},
    {_T("firebrick"), 0xb22222},
    {_T("maroon"), 0x800000},
    {_T("darkred"), 0x8b0000},

    {_T("lavender"), 0xe6e6fe},
    {_T("lavenderblush"), 0xfff0f5},
    {_T("mistyrose"), 0xffe4e1},
    {_T("thistle"), 0xd8bfd8},
    {_T("pink"), 0xffc0cb},
    {_T("lightpink"), 0xffb6c1},
    {_T("palevioletred"), 0xdb7093},
    {_T("hotpink"), 0xff69b4},
    {_T("fuchsia"), 0xff00ee},
    {_T("magenta"), 0xff00ff},
    {_T("mediumvioletred"), 0xc71585},
    {_T("deeppink"), 0xff1493},
    {_T("plum"), 0xdda0dd},
    {_T("violet"), 0xee82ee},
    {_T("orchid"), 0xda70d6},
    {_T("mediumorchid"), 0xba55d3},
    {_T("mediumpurple"), 0x9370db},
    {_T("purple"), 0x9370db},
    {_T("blueviolet"), 0x8a2be2},
    {_T("darkviolet"), 0x9400d3},
    {_T("darkorchid"), 0x9932cc},

    {_T("tan"), 0xd2b48c},
    {_T("burlywood"), 0xdeb887},
    {_T("sandybrown"), 0xf4a460},
    {_T("peru"), 0xcd853f},
    {_T("goldenrod"), 0xdaa520},
    {_T("darkgoldenrod"), 0xb8860b},
    {_T("chocolate"), 0xd2691e},
    {_T("rosybrown"), 0xbc8f8f},
    {_T("sienna"), 0xa0522d},
    {_T("saddlebrown"), 0x8b4513},
    {_T("brown"), 0xa52a2a},
};

CHtmlColorMap::CHtmlColorMap()
{
    for(ptrdiff_t i = 0; i < countof(hmtlcolors); i++)
        SetAt(hmtlcolors[i].name, hmtlcolors[i].color);
}

CHtmlColorMap g_colors;

// (000000 is black, as Masaiki reads it since xy-VSFilter 74f64ea; it was taken for a number that could not be read)
COLORREF ParseHtmlColor(CStringW value)
{
    value.TrimLeft(L'#');
    DWORD rgb;
    if(!g_colors.Lookup(CString(value), rgb))
    {
        wchar_t* end;
        rgb = wcstol(value, &end, 16);
        if(end == value.GetString()) rgb = 0xffffff;
    }
    return RGB(rgb >> 16, rgb >> 8, rgb);
}

//

#ifndef VMOD_PORTABLE
BYTE CharSetList[] =
{
    ANSI_CHARSET,
    DEFAULT_CHARSET,
    SYMBOL_CHARSET,
    SHIFTJIS_CHARSET,
    HANGEUL_CHARSET,
    HANGUL_CHARSET,
    GB2312_CHARSET,
    CHINESEBIG5_CHARSET,
    OEM_CHARSET,
    JOHAB_CHARSET,
    HEBREW_CHARSET,
    ARABIC_CHARSET,
    GREEK_CHARSET,
    TURKISH_CHARSET,
    VIETNAMESE_CHARSET,
    THAI_CHARSET,
    EASTEUROPE_CHARSET,
    RUSSIAN_CHARSET,
    MAC_CHARSET,
    BALTIC_CHARSET
};

TCHAR* CharSetNames[] =
{
    _T("ANSI"),
    _T("DEFAULT"),
    _T("SYMBOL"),
    _T("SHIFTJIS"),
    _T("HANGEUL"),
    _T("HANGUL"),
    _T("GB2312"),
    _T("CHINESEBIG5"),
    _T("OEM"),
    _T("JOHAB"),
    _T("HEBREW"),
    _T("ARABIC"),
    _T("GREEK"),
    _T("TURKISH"),
    _T("VIETNAMESE"),
    _T("THAI"),
    _T("EASTEUROPE"),
    _T("RUSSIAN"),
    _T("MAC"),
    _T("BALTIC"),
};

int CharSetLen = countof(CharSetList);

//

static DWORD CharSetToCodePage(DWORD dwCharSet)
{
    CHARSETINFO cs = {0};
    ::TranslateCharsetInfo((DWORD *)dwCharSet, &cs, TCI_SRCCHARSET);
    return cs.ciACP;
}

// The code page of a font's name in a file that is not Unicode: that of the style's character set where it names one
static DWORD FontNameCodePage(int styleCharSet, int CharSet)
{
    return CharSetToCodePage(styleCharSet > SYMBOL_CHARSET ? styleCharSet : CharSet);
}

#else
static DWORD CharSetToCodePage(int set) { return vsfm::CodePage(set); }
static DWORD FontNameCodePage(int set,int fallback) { return vsfm::CodePage(set>2 ? set : fallback); }
#ifndef _WIN32
static bool IsDBCSLeadByteEx(unsigned page,BYTE c) { return vsfm::LeadByte(page,c); }
#endif
#endif

int FindChar(CStringW str, WCHAR c, int pos, bool fUnicode, int CharSet)
{
    if(fUnicode) return(str.Find(c, pos));

    int fStyleMod = 0;

    DWORD cp = CharSetToCodePage(CharSet);
    int OrgCharSet = CharSet;

    for(size_t i = 0, j = str.GetLength(), k; i < j; i++)
    {
        WCHAR c2 = str[i];

        if(IsDBCSLeadByteEx(cp, (BYTE)c2)) i++;
        else if(i >= pos)
        {
            if(c2 == c) return(i);
        }

        if(c2 == '{') fStyleMod++;
        else if(fStyleMod > 0)
        {
            if(c2 == '}') fStyleMod--;
            else if(c2 == 'e' && i >= 3 && i < j - 1 && str.Mid(i - 2, 3) == L"\\fe")
            {
                CharSet = 0;
                for(k = i + 1; _istdigit(str[k]); k++) CharSet = CharSet * 10 + (str[k] - '0');
                if(k == i + 1) CharSet = OrgCharSet;

                cp = CharSetToCodePage(CharSet);
            }
        }
    }

    return(-1);
}
/*
int FindChar(CStringA str, char c, int pos, bool fUnicode, int CharSet)
{
    ASSERT(!fUnicode);

    return(FindChar(AToW(str), c, pos, false, CharSet));
}
*/
#ifndef VMOD_PORTABLE
static CStringW ToMBCS(CStringW str, DWORD CharSet)
{
    CStringW ret;

    DWORD cp = CharSetToCodePage(CharSet);

    for(ptrdiff_t i = 0, j = str.GetLength(); i < j; i++)
    {
        WCHAR wc = str.GetAt(i);
        char c[8];

        int len;
        if((len = WideCharToMultiByte(cp, 0, &wc, 1, c, 8, NULL, NULL)) > 0)
        {
            for(ptrdiff_t k = 0; k < len; k++)
                ret += (WCHAR)(BYTE)c[k];
        }
        else
        {
            ret += '?';
        }
    }

    return(ret);
}

static CStringW UnicodeSSAToMBCS(CStringW str, DWORD CharSet)
{
    CStringW ret;

    int OrgCharSet = CharSet;

    for(ptrdiff_t j = 0; j < str.GetLength();)
    {
        j = str.Find('{', j);
        if(j >= 0)
        {
            ret += ToMBCS(str.Left(j), CharSet);
            str = str.Mid(j);

            j = str.Find('}');
            if(j < 0)
            {
                ret += ToMBCS(str, CharSet);
                break;
            }
            else
            {
                int k = str.Find(L"\\fe");
                if(k >= 0 && k < j)
                {
                    CharSet = 0;
                    int l = k + 3;
                    for(; _istdigit(str[l]); l++) CharSet = CharSet * 10 + (str[l] - '0');
                    if(l == k + 3) CharSet = OrgCharSet;
                }

                j++;

                ret += ToMBCS(str.Left(j), OrgCharSet);
                str = str.Mid(j);
                j = 0;
            }
        }
        else
        {
            ret += ToMBCS(str, CharSet);
            break;
        }
    }

    return(ret);
}

static CStringW ToUnicode(CStringW str, DWORD CharSet)
{
    CStringW ret;

    DWORD cp = CharSetToCodePage(CharSet);

    for(ptrdiff_t i = 0, j = str.GetLength(); i < j; i++)
    {
        WCHAR wc = str.GetAt(i);
        char c = wc & 0xff;

        if(IsDBCSLeadByteEx(cp, (BYTE)wc))
        {
            i++;

            if(i < j)
            {
                char cc[2];
                cc[0] = c;
                cc[1] = (char)str.GetAt(i);

                MultiByteToWideChar(cp, 0, cc, 2, &wc, 1);
            }
        }
        else
        {
            MultiByteToWideChar(cp, 0, &c, 1, &wc, 1);
        }

        ret += wc;
    }

    return(ret);
}

#else
static CStringW ToUnicode(const CStringW& str, DWORD CharSet)
{
    return CStringW(vsfm::LegacyText(str,str.GetLength(),CharSetToCodePage(CharSet)));
}
#endif

static CStringW MBCSSSAToUnicode(CStringW str, int CharSet)
{
    CStringW ret;

    int OrgCharSet = CharSet;

    for(ptrdiff_t j = 0; j < str.GetLength();)
    {
        j = FindChar(str, '{', 0, false, CharSet);

        if(j >= 0)
        {
            ret += ToUnicode(str.Left(j), CharSet);
            str = str.Mid(j);

            j = FindChar(str, '}', 0, false, CharSet);

            if(j < 0)
            {
                ret += ToUnicode(str, CharSet);
                break;
            }
            else
            {
                int k = str.Find(L"\\fe");
                if(k >= 0 && k < j)
                {
                    CharSet = 0;
                    int l = k + 3;
                    for(; _istdigit(str[l]); l++) CharSet = CharSet * 10 + (str[l] - '0');
                    if(l == k + 3) CharSet = OrgCharSet;
                }

                j++;

                ret += ToUnicode(str.Left(j), OrgCharSet);
                str = str.Mid(j);
                j = 0;
            }
        }
        else
        {
            ret += ToUnicode(str, CharSet);
            break;
        }
    }

    return(ret);
}

CStringW RemoveSSATags(CStringW str, bool fUnicode, int CharSet)
{
    str.Replace(L"{\\i1}", L"<i>");
    str.Replace(L"{\\i}", L"</i>");

    for(ptrdiff_t i = 0, j; i < str.GetLength();)
    {
        if((i = FindChar(str, '{', i, fUnicode, CharSet)) < 0) break;
        if((j = FindChar(str, '}', i, fUnicode, CharSet)) < 0) break;
        str.Delete(i, j - i + 1);
    }

    str.Replace(L"\\N", L"\n");
    str.Replace(L"\\n", L"\n");
    str.Replace(L"\\h", L" ");

    return(str);
}

//

static CStringW SubRipper2SSA(CStringW str, int CharSet)
{
    str.Replace(L"<i>", L"{\\i1}");
    str.Replace(L"</i>", L"{\\i}");
    str.Replace(L"<b>", L"{\\b1}");
    str.Replace(L"</b>", L"{\\b}");
    str.Replace(L"<u>", L"{\\u1}");
    str.Replace(L"</u>", L"{\\u}");

    return(str);
}

// "00:00:01,000 --> 00:00:05,000", the milliseconds of either may be missing
static bool ParseSubRipTiming(const CStringW& line, int& start, int& end)
{
    WCHAR sep;
    int hh1, mm1, ss1, ms1 = 0, hh2, mm2, ss2, ms2 = 0;
    int c = swscanf(line, L"%d%lc%d%lc%d%lc%d --> %d%lc%d%lc%d%lc%d",
                    &hh1, &sep, &mm1, &sep, &ss1, &sep, &ms1,
                    &hh2, &sep, &mm2, &sep, &ss2, &sep, &ms2);
    if(c < 12)
    {
        ms1 = ms2 = 0;
        c = swscanf(line, L"%d%lc%d%lc%d --> %d%lc%d%lc%d%lc%d",
                    &hh1, &sep, &mm1, &sep, &ss1,
                    &hh2, &sep, &mm2, &sep, &ss2, &sep, &ms2);
        if(c < 10) return false;
    }

    const LONGLONG from = ((hh1 * 60LL + mm1) * 60 + ss1) * 1000 + ms1, to = ((hh2 * 60LL + mm2) * 60 + ss2) * 1000 + ms2;
    if(from < INT_MIN || from > INT_MAX || to < INT_MIN || to > INT_MAX) return false;
    start = (int)from;
    end = (int)to;
    return true;
}

// A caption goes on until the next line with a time. The numbers before that line belong to it, and all else is text, also a
// blank line or a number (as Masaiki reads it since xy-VSFilter 74f64ea).
static bool OpenSubRipper(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    CStringW line, text;
    int start = 0, end = 0;
    bool open = false;             // there is a caption, from start to end, whose text is being gathered
    bool blank = true;             // nothing but blank lines and numbers since the last blank line
    int number = -1, direct = -1;  // where in the text the numbers behind a blank line begin; the one on the line before this
    while(file->ReadString(line))
    {
        line.Trim();

        int from, to;
        if(line.Find(L"-->") > 0 && ParseSubRipTiming(line, from, to))
        {
            if(number >= 0) text.Truncate(number);
            else if(direct >= 0) text.Truncate(direct);
            if(open) ret.Add(SubRipper2SSA(text, CharSet), file->IsUnicode(), start, end);
            text.Empty();
            start = from;
            end = to;
            open = true;
            blank = false;
            number = direct = -1;
            continue;
        }

        direct = -1;
        if(line.IsEmpty()) blank = true;
        else if(line.SpanIncluding(L"0123456789") == line)
        {
            if(blank && number < 0) number = text.GetLength();
            else if(!blank && !text.IsEmpty()) direct = text.GetLength(); // (the first line of a text is no number)
        }
        else
        {
            if(!open) return false; // might be another format
            blank = false;
            number = -1;
        }

        if(open) text += line + L'\n';
    }

    if(number >= 0) text.Truncate(number); // the number of a caption that is not there
    if(open) ret.Add(SubRipper2SSA(text, CharSet), file->IsUnicode(), start, end);

    return(ret.GetCount() > 0);
}

static bool OpenOldSubRipper(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    CStringW buff;
    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty()) continue;

        for(ptrdiff_t i = 0; i < buff.GetLength(); i++)
        {
            if((i = FindChar(buff, '|', i, file->IsUnicode(), CharSet)) < 0) break;
            buff.SetAt(i, '\n');
        }

        int hh1, mm1, ss1, hh2, mm2, ss2;
        int c = swscanf(buff, L"{%d:%d:%d}{%d:%d:%d}", &hh1, &mm1, &ss1, &hh2, &mm2, &ss2);

        if(c == 6)
        {
            ret.Add(
                buff.Mid(buff.Find('}', buff.Find('}') + 1) + 1),
                file->IsUnicode(),
                (((hh1 * 60 + mm1) * 60) + ss1) * 1000,
                (((hh2 * 60 + mm2) * 60) + ss2) * 1000);
        }
        else if(c != EOF) // might be another format
        {
            return(false);
        }
    }

    return(ret.GetCount() > 0);
}

#ifndef VMOD_PORTABLE
static bool OpenSubViewer(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    STSStyle def;
    CStringW font, color, size;
    bool fBold = false, fItalic = false, fStriked = false, fUnderline = false;

    CStringW buff;
    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty()) continue;

        if(buff[0] == '[')
        {
            // a tag without its ']' ends the line's tags (int: Find gives -1 for none)
            for(int i = 0; i < buff.GetLength() && buff[i] == '[';)
            {
                int j = buff.Find(']', ++i);
                if(j < i) break;

                CStringW tag = buff.Mid(i, j - i);
                tag.Trim();
                tag.MakeLower();

                i += j - i;

                j = buff.Find('[', ++i);
                if(j < 0) j = buff.GetLength();

                CStringW param = buff.Mid(i, j - i);
                param.Trim(L" \\t,");

                i = j;

                if(tag == L"font")
                    font = def.fontName.CompareNoCase(WToT(param)) ? param : L"";
                else if(tag == L"colf")
                    color = def.colors[0] != wcstol(param.Mid(2), 0, 16) ? param : L"";
                else if(tag == L"size")
                    size = def.fontSize != wcstol(param, 0, 10) ? param : L"";
                else if(tag == L"style")
                {
                    if(param.Find(L"no") >= 0)
                    {
                        fBold = fItalic = fStriked = fUnderline = false;
                    }
                    else
                    {
                        fBold = def.fontWeight < FW_BOLD && param.Find(L"bd") >= 0;
                        fItalic = def.fItalic && param.Find(L"it") >= 0;
                        fStriked = def.fStrikeOut && param.Find(L"st") >= 0;
                        fUnderline = def.fUnderline && param.Find(L"ud") >= 0;
                    }
                }
            }

            continue;
        }

        WCHAR sep;
        int hh1, mm1, ss1, hs1, hh2, mm2, ss2, hs2;
        int c = swscanf(buff, L"%d:%d:%d%c%d,%d:%d:%d%c%d\n",
                        &hh1, &mm1, &ss1, &sep, &hs1, &hh2, &mm2, &ss2, &sep, &hs2);

        if(c == 10)
        {
            CStringW str;
            file->ReadString(str);

            str.Replace(L"[br]", L"\\N");

            CStringW prefix;
            if(!font.IsEmpty()) prefix += L"\\fn" + font;
            if(!color.IsEmpty()) prefix += L"\\c" + color;
            if(!size.IsEmpty()) prefix += L"\\fs" + size;
            if(fBold) prefix += L"\\b1";
            if(fItalic) prefix += L"\\i1";
            if(fStriked) prefix += L"\\s1";
            if(fUnderline) prefix += L"\\u1";
            if(!prefix.IsEmpty()) str = L"{" + prefix + L"}" + str;

            ret.Add(str,
                    file->IsUnicode(),
                    (((hh1 * 60 + mm1) * 60) + ss1) * 1000 + hs1 * 10,
                    (((hh2 * 60 + mm2) * 60) + ss2) * 1000 + hs2 * 10);
        }
        else if(c != EOF) // might be another format
        {
            return(false);
        }
    }

    return(ret.GetCount() > 0);
}

#endif

static STSStyle* GetMicroDVDStyle(CString str, int CharSet)
{
    STSStyle* ret = DNew STSStyle();
    if(!ret) return(NULL);

    for(ptrdiff_t i = 0, len = str.GetLength(); i < len; i++)
    {
        int j = str.Find('{', i);
        if(j < 0) j = len;

        if(j >= len) break;

        int k = str.Find('}', j);
        if(k < 0) k = len;

        CString code = str.Mid(j, k - j);
        if(code.GetLength() > 2) code.SetAt(1, (TCHAR)towlower(code[1]));

        if(!_tcsnicmp(code, _T("{c:$"), 4))
        {
            _stscanf(code, _T("{c:$%x"), &ret->colors[0]);
        }
        else if(!_tcsnicmp(code, _T("{f:"), 3))
        {
            ret->fontName = code.Mid(3);
        }
        else if(!_tcsnicmp(code, _T("{s:"), 3))
        {
            float f;
            if(1 == _stscanf(code, _T("{s:%f"), &f))
                ret->fontSize = f;
        }
        else if(!_tcsnicmp(code, _T("{h:"), 3))
        {
            _stscanf(code, _T("{h:%d"), &ret->charSet);
        }
        else if(!_tcsnicmp(code, _T("{y:"), 3))
        {
            code.MakeLower();
            if(code.Find('b') >= 0) ret->fontWeight = FW_BOLD;
            if(code.Find('i') >= 0) ret->fItalic = true;
            if(code.Find('u') >= 0) ret->fUnderline = true;
            if(code.Find('s') >= 0) ret->fStrikeOut = true;
        }
        else if(!_tcsnicmp(code, _T("{p:"), 3))
        {
            int p;
            _stscanf(code, _T("{p:%d"), &p);
            ret->scrAlignment = (p == 0) ? 8 : 2;
        }

        i = k;
    }

    return(ret);
}

static CStringW MicroDVD2SSA(CStringW str, bool fUnicode, int CharSet)
{
    CStringW ret;

    enum {COLOR = 0, FONTNAME, FONTSIZE, FONTCHARSET, BOLD, ITALIC, UNDERLINE, STRIKEOUT};
    bool fRestore[8];
    int fRestoreLen = 8;
    memset(fRestore, 0, sizeof(bool)*fRestoreLen);

    for(ptrdiff_t pos = 0, eol; pos < str.GetLength(); pos++)
    {
        if((eol = FindChar(str, '|', pos, fUnicode, CharSet)) < 0) eol = str.GetLength();

        CStringW line = str.Mid(pos, eol - pos);

        pos = eol;

        for(ptrdiff_t i = 0, j, k, len = line.GetLength(); i < len; i++)
        {
            if((j = FindChar(line, '{', i, fUnicode, CharSet)) < 0) j = str.GetLength();

            ret += line.Mid(i, j - i);

            if(j >= len) break;

            if((k = FindChar(line, '}', j, fUnicode, CharSet)) < 0) k = len;

            {
                CStringW code = line.Mid(j, k - j);

                if(!wcsnicmp(code, L"{c:$", 4))
                {
                    fRestore[COLOR] = (iswupper(code[1]) == 0);
                    code.MakeLower();

                    int color;
                    swscanf(code, L"{c:$%x", &color);
                    code.Format(L"{\\c&H%x&}", color);
                    ret += code;
                }
                else if(!wcsnicmp(code, L"{f:", 3))
                {
                    fRestore[FONTNAME] = (iswupper(code[1]) == 0);

                    code.Format(L"{\\fn%s}", code.Mid(3));
                    ret += code;
                }
                else if(!wcsnicmp(code, L"{s:", 3))
                {
                    fRestore[FONTSIZE] = (iswupper(code[1]) == 0);
                    code.MakeLower();

                    float size;
                    swscanf(code, L"{s:%f", &size);
                    code.Format(L"{\\fs%f}", size);
                    ret += code;
                }
                else if(!wcsnicmp(code, L"{h:", 3))
                {
                    fRestore[COLOR] = (_istupper(code[1]) == 0);
                    code.MakeLower();

                    int CharSet;
                    swscanf(code, L"{h:%d", &CharSet);
                    code.Format(L"{\\fe%d}", CharSet);
                    ret += code;
                }
                else if(!wcsnicmp(code, L"{y:", 3))
                {
                    bool f = (_istupper(code[1]) == 0);

                    code.MakeLower();

                    ret += '{';
                    if(code.Find('b') >= 0)
                    {
                        ret += L"\\b1";
                        fRestore[BOLD] = f;
                    }
                    if(code.Find('i') >= 0)
                    {
                        ret += L"\\i1";
                        fRestore[ITALIC] = f;
                    }
                    if(code.Find('u') >= 0)
                    {
                        ret += L"\\u1";
                        fRestore[UNDERLINE] = f;
                    }
                    if(code.Find('s') >= 0)
                    {
                        ret += L"\\s1";
                        fRestore[STRIKEOUT] = f;
                    }
                    ret += '}';
                }
                else if(!wcsnicmp(code, L"{o:", 3))
                {
                    code.MakeLower();

                    int x, y;
                    TCHAR c;
                    swscanf(code, L"{o:%d%c%d", &x, &c, &y);
                    code.Format(L"{\\move(%d,%d,0,0,0,0)}", x, y);
                    ret += code;
                }
                else ret += code;
            }

            i = k;
        }

        if(pos >= str.GetLength()) break;

        for(ptrdiff_t i = 0; i < fRestoreLen; i++)
        {
            if(fRestore[i])
            {
                switch(i)
                {
                case COLOR:
                    ret += L"{\\c}";
                    break;
                case FONTNAME:
                    ret += L"{\\fn}";
                    break;
                case FONTSIZE:
                    ret += L"{\\fs}";
                    break;
                case FONTCHARSET:
                    ret += L"{\\fe}";
                    break;
                case BOLD:
                    ret += L"{\\b}";
                    break;
                case ITALIC:
                    ret += L"{\\i}";
                    break;
                case UNDERLINE:
                    ret += L"{\\u}";
                    break;
                case STRIKEOUT:
                    ret += L"{\\s}";
                    break;
                default:
                    break;
                }
            }
        }

        memset(fRestore, 0, sizeof(bool)*fRestoreLen);

        ret += L"\\N";
    }

    return(ret);
}

static bool OpenMicroDVD(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    bool fCheck = false, fCheck2 = false;

    CString style(_T("Default"));

    CStringW buff;
    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty()) continue;

        int start=0, end=0;
        int c = swscanf(buff, L"{%d}{%d}", &start, &end);

        if(c != 2)
        {
            c = swscanf(buff, L"{%d}{}", &start) + 1;
            end = start + 60;
            fCheck = true;
        }

        if(c != 2)
        {
            int i;
            if(buff.Find('{') == 0 && (i = buff.Find('}')) > 1 && i < buff.GetLength())
            {
                if(STSStyle* s = GetMicroDVDStyle(file->Text(buff.Mid(i + 1), CharSetToCodePage(CharSet)), CharSet))
                {
                    style = buff.Mid(1, i - 1);
                    style.MakeUpper();
                    if(style.GetLength())
                    {
                        CString str = style.Mid(1);
                        str.MakeLower();
                        style = style.Left(1) + str;
                    }
                    ret.AddStyle(style, s);
                    CharSet = s->charSet;
                    continue;
                }
            }
        }

        if(c == 2)
        {
            if(fCheck2 && ret.GetCount())
            {
                STSEntry& stse = ret[ret.GetCount()-1];
                stse.end = min(stse.end, start);
                fCheck2 = false;
            }

            ret.Add(
                MicroDVD2SSA(buff.Mid(buff.Find('}', buff.Find('}') + 1) + 1), file->IsUnicode(), CharSet),
                file->IsUnicode(),
                start, end,
                style);

            if(fCheck)
            {
                fCheck = false;
                fCheck2 = true;
            }
        }
        else if(c != EOF) // might be another format
        {
            return(false);
        }
    }

    return(ret.GetCount() > 0);
}

static void ReplaceNoCase(CStringW& str, CStringW from, CStringW to)
{
    CStringW lstr = str;
    lstr.MakeLower();

    int i = 0, k = lstr.Find(from);
    if(k < 0) return;

    CStringW out;
    out.Preallocate(str.GetLength());
    for(; k >= 0; k = lstr.Find(from, i))
    {
        out.Append((LPCWSTR)str + i, k - i);
        out += to;
        i = k + from.GetLength();
    }
    out.Append((LPCWSTR)str + i, str.GetLength() - i);
    str = out;
}

static CStringW SMI2SSA(CStringW str, int CharSet)
{
    ReplaceNoCase(str, L"&nbsp;", L" ");
    ReplaceNoCase(str, L"&quot;", L"\"");
    ReplaceNoCase(str, L"<br>", L"\\N");
    ReplaceNoCase(str, L"<i>", L"{\\i1}");
    ReplaceNoCase(str, L"</i>", L"{\\i}");
    ReplaceNoCase(str, L"<b>", L"{\\b1}");
    ReplaceNoCase(str, L"</b>", L"{\\b}");

    CStringW lstr = str;
    lstr.MakeLower();

    // maven@maven.de
    // now parse line: out is the text without its tags, and with the colours they give
    CStringW out;
    int i = 0;
    for(const int j = str.GetLength(); i < j;)
    {
        int k;
        if((k = lstr.Find('<', i)) < 0) break;

        int l = 1;
        for(; k + l < j && lstr[k+l] != '>'; l++);
        l++;

        out.Append((LPCWSTR)str + i, k - i);

// Modified by Cookie Monster
        if(!wcsncmp((LPCWSTR)lstr + k, L"<font ", 6))
        {
            CStringW args = lstr.Mid(k + 6, l - 6);	// delete "<font "
            CStringW arg;

            args.Remove('\"');
            args.Remove('#');	// may include 2 * " + #

            for(int at = 0;;)
            {
                while(at < args.GetLength() && iswspace(args[at])) at++;
                int to = at;
                while(to < args.GetLength() && args[to] != L' ' && args[to] != L'\t' && args[to] != L'>') to++;
                arg = args.Mid(at, to - at);
                at = to;

                if(arg.IsEmpty())
                    break;
                if(arg.Find(L"color=") == 0)
                {
                    arg = arg.Mid(6);	// delete "color="
                    if(arg.IsEmpty())
                        continue;

                    arg.Format(L"%06x", ParseHtmlColor(arg)); // (COLORREF and ASS both have blue first)
                    out += CStringW(L"{\\c&H") + arg + L"&}";
                }
            }
        }
        else if(!wcsncmp((LPCWSTR)lstr + k, L"</font>", 7))
        {
            out += L"{\\c}";
        }

        i = min(k + l, j);
    }
    if(i < str.GetLength()) out.Append((LPCWSTR)str + i, str.GetLength() - i);

    return(out);
}

static bool OpenSami(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    CStringW buff, caption;

    ULONGLONG pos = file->GetPosition();

    bool fSAMI = false;

    while(file->ReadString(buff) && !fSAMI)
    {
        // The format probe visits every line of ASS files too.
        if(buff.Find(L'<') >= 0 && buff.MakeUpper().Find(L"<SAMI>") >= 0) fSAMI = true;
    }

    if(!fSAMI) return(false);

    file->Seek(pos, 0);

    bool fComment = false;

    int start_time = 0;
    bool fSync = false; // what comes before the first SYNC is the file's head, no caption (from Masaiki/xy-VSFilter@1572d42a)

    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty()) continue;

        CStringW ubuff = buff;
        ubuff.MakeUpper();

        if(ubuff.Find(L"<!--") >= 0 || ubuff.Find(L"<TITLE>") >= 0)
            fComment = true;

        if(!fComment)
        {
            int i;

            if((i = ubuff.Find(L"<SYNC START=")) >= 0)
            {
                int time = 0;

                for(i += 12; i < ubuff.GetLength(); i++) // after the tag, wherever on the line it is
                {
                    if(ubuff[i] != '>' && ubuff[i] != 'M')
                    {
                        if(iswdigit(ubuff[i]))
                        {
                            time *= 10;
                            time += ubuff[i] - 0x30;
                        }
                    }
                    else break;
                }

                if(fSync)
                    ret.Add(
                        SMI2SSA(caption, CharSet),
                        file->IsUnicode(),
                        start_time, time);

                fSync = true;
                start_time = time;
                caption.Empty();
            }

            caption += buff;
        }

        if(ubuff.Find(L"-->") >= 0 || ubuff.Find(L"</TITLE>") >= 0)
            fComment = false;
    }

    if(fSync)
        ret.Add(
            SMI2SSA(caption, CharSet),
            file->IsUnicode(),
            start_time, MAXLONG);

    return(true);
}

#ifndef VMOD_PORTABLE
static bool OpenVPlayer(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    CStringW buff;
    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty()) continue;

        for(ptrdiff_t i = 0; i < buff.GetLength(); i++)
        {
            if((i = FindChar(buff, '|', i, file->IsUnicode(), CharSet)) < 0) break;
            buff.SetAt(i, '\n');
        }

        int hh, mm, ss;
        int c = swscanf(buff, L"%d:%d:%d:", &hh, &mm, &ss);

        if(c == 3)
        {
            CStringW str = buff.Mid(buff.Find(':', buff.Find(':', buff.Find(':') + 1) + 1) + 1);
            ret.Add(str,
                    file->IsUnicode(),
                    (((hh * 60 + mm) * 60) + ss) * 1000,
                    (((hh * 60 + mm) * 60) + ss) * 1000 + 1000 + 50 * str.GetLength());
        }
        else if(c != EOF) // might be another format
        {
            return(false);
        }
    }

    return(ret.GetCount() > 0);
}
#endif

// The Encoding of a style, or of \fe, as the character set to ask Windows for. libass reads -1 as "find the direction
// of the text yourself", so scripts have it; Windows keeps a set in a byte, where -1 would be a set of its own (255, OEM)
// that few fonts have, and another font would be drawn. A negative number asks for any set.
// After xy-VSFilter: Oneric's pinterf/xy-VSFilter@1028971, pull request 46 there.
int FontCharSet(int encoding)
{
    return encoding < 0 ? DEFAULT_CHARSET : encoding;
}

CStringW GetStr(CStringW& buff, char sep = ',') //throw(...)
{
    buff.TrimLeft();

    int pos = buff.Find(sep);
    if(pos < 0)
    {
        pos = buff.GetLength();
        if(pos < 1) throw 1;
    }

    CStringW ret = buff.Left(pos);
    if(pos < buff.GetLength()) buff.Delete(0, pos + 1);

    return(ret);
}

// what swscanf's %d (%x) makes of a sign and at most 9 decimal (7 hex) digits, which cannot overflow, followed by
// nothing or by a character that is no digit in any script; false for anything else, which is left to swscanf
static bool PlainInt(const wchar_t* s, bool hex, int& ret)
{
    bool neg = false;
    if(*s == L'+' || *s == L'-') neg = *s++ == L'-';
    if(hex && s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) return false;
    int v = 0, n = 0;
    for(;; s++, n++)
    {
        int d;
        if(*s >= L'0' && *s <= L'9') d = *s - L'0';
        else if(hex && *s >= L'a' && *s <= L'f') d = *s - L'a' + 10;
        else if(hex && *s >= L'A' && *s <= L'F') d = *s - L'A' + 10;
        else break;
        if(n == (hex ? 7 : 9)) return false;
        v = v * (hex ? 16 : 10) + d;
    }
    if(n == 0 || *s >= 0x80) return false;
    ret = neg ? -v : v;
    return true;
}

int GetInt(CStringW& buff, char sep = ',') //throw(...)
{
    CStringW str;

    str = GetStr(buff, sep);

    {
        const wchar_t* s = str;
        const bool hex = str.GetLength() > 2 && ((s[0] == L'&' && (s[1] == L'h' || s[1] == L'H'))
                                                 || (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')));
        int ret;
        if(PlainInt(hex ? s + 2 : s, hex, ret)) return ret;
    }

    str.MakeLower();

    CStringW fmtstr = str.GetLength() > 2 && (str.Left(2) == L"&h" || str.Left(2) == L"0x")
                      ? str = str.Mid(2), L"%x"
                              : L"%d";

    int ret;
    if(swscanf(str, fmtstr, &ret) != 1) throw 1;

    return(ret);
}

double GetFloat(CStringW& buff, char sep = ',') //throw(...)
{
    CStringW str;

    str = GetStr(buff, sep);
    str.MakeLower();

    float ret;
    if(swscanf(str, L"%f", &ret) != 1) throw 1;

    return(vsfm::Bounded(ret));
}

static bool LoadFont(CString& font, CSimpleTextSubtitle& script)
{
    int len = font.GetLength();

    CAutoVectorPtr<BYTE> pData;
    if(len == 0 || (len & 3) == 1 || !pData.Allocate(len))
        return(false);

    const TCHAR* s = font;
    const TCHAR* e = s + len;
    for(BYTE* p = pData; s < e; s++, p++) *p = *s - 33;

    for(ptrdiff_t i = 0, j = 0, k = len&~3; i < k; i += 4, j += 3)
    {
        pData[j+0] = ((pData[i+0] & 63) << 2) | ((pData[i+1] >> 4) & 3);
        pData[j+1] = ((pData[i+1] & 15) << 4) | ((pData[i+2] >> 2) & 15);
        pData[j+2] = ((pData[i+2] & 3) << 6) | ((pData[i+3] >> 0) & 63);
    }

    int datalen = (len&~3) * 3 / 4;

    if((len & 3) == 2)
    {
        pData[datalen++] = ((pData[(len&~3)+0] & 63) << 2) | ((pData[(len&~3)+1] >> 4) & 3);
    }
    else if((len & 3) == 3)
    {
        pData[datalen++] = ((pData[(len&~3)+0] & 63) << 2) | ((pData[(len&~3)+1] >> 4) & 3);
        pData[datalen++] = ((pData[(len&~3)+1] & 15) << 4) | ((pData[(len&~3)+2] >> 2) & 15);
    }

    if(script.m_useAssText)
    {
        const BYTE* data = pData;
        script.m_assFonts.emplace_back("embedded" + std::to_string(script.m_assFonts.size()) + ".ttf",
                                       std::make_shared<std::vector<BYTE>>(data, data + datalen));
        return true;
    }
#ifdef VMOD_PORTABLE
    return false;
#else
    HANDLE hFont = INVALID_HANDLE_VALUE;

    if(HMODULE hModule = LoadLibrary(_T("GDI32.DLL")))
    {
        typedef HANDLE(WINAPI * PAddFontMemResourceEx)(IN PVOID, IN DWORD, IN PVOID , IN DWORD*);
        if(PAddFontMemResourceEx f = (PAddFontMemResourceEx)GetProcAddress(hModule, "AddFontMemResourceEx"))
        {
            DWORD cFonts;
            hFont = f(pData, datalen, NULL, &cFonts);
        }

        FreeLibrary(hModule);
    }

    if(hFont == INVALID_HANDLE_VALUE)
    {
        TCHAR path[_MAX_PATH];
        GetTempPath(_MAX_PATH, path);

        DWORD chksum = 0;
        for(ptrdiff_t i = 0, j = datalen >> 2; i < j; i++)
            chksum += ((DWORD*)(BYTE*)pData)[i];

        CString fn;
        fn.Format(_T("%sfont%08x.ttf"), path, chksum);

        CFileStatus	fs;
        if(!CFileGetStatus(fn, fs))
        {
            CFile f;
            if(f.Open(fn, CFile::modeCreate | CFile::modeWrite | CFile::typeBinary | CFile::shareDenyNone))
            {
                f.Write(pData, datalen);
                f.Close();
            }
        }

        AddFontResource(fn);
    }

    return(true);
#endif
}

static bool LoadUUEFont(CTextFile* file, CSimpleTextSubtitle& script)
{
    CString s, font;
    while(file->ReadString(s))
    {
        s.Trim();
        if(s.IsEmpty()) break;
        if(s[0] == '[') // check for some standatr blocks
        {
            if(s.Find(_T("[Script Info]")) == 0) break;
            if(s.Find(_T("[V4+ Styles]")) == 0) break;
            if(s.Find(_T("[V4 Styles]")) == 0) break;
            if(s.Find(_T("[Events]")) == 0) break;
            if(s.Find(_T("[Fonts]")) == 0) break;
            if(s.Find(_T("[Graphics]")) == 0) break;
        }
        if(s.Find(_T("fontname:")) == 0)
        {
            LoadFont(font, script);
            font.Empty();
            continue;
        }

        font += s;
    }

    if(!font.IsEmpty())
        LoadFont(font, script);

    return(true);
}

#ifdef _VSMOD

void CSimpleTextSubtitle::KeepImage(const MOD_PNGIMAGE& image)
{
    const int height = image.height;
    std::shared_ptr<png_bytep> rows(image.pointer, [height](png_bytep* p) {
        for(int y = 0; y < height; ++y) free(p[y]);
        free(p);
    });
    m_pixels.push_back(rows);
    mod_images.Add(image);
}

bool CSimpleTextSubtitle::LoadEfile(CString& img, CString m_fn)
{
    int len = img.GetLength();

    CAutoVectorPtr<BYTE> pData;
    if(len == 0 || (len & 3) == 1 || !pData.Allocate(len))
        return(false);

    const TCHAR* s = img;
    const TCHAR* e = s + len;
    for(BYTE* p = pData; s < e; s++, p++) *p = *s - 33;

    for(ptrdiff_t i = 0, j = 0, k = len&~3; i < k; i += 4, j += 3)
    {
        pData[j+0] = ((pData[i+0] & 63) << 2) | ((pData[i+1] >> 4) & 3);
        pData[j+1] = ((pData[i+1] & 15) << 4) | ((pData[i+2] >> 2) & 15);
        pData[j+2] = ((pData[i+2] & 3) << 6) | ((pData[i+3] >> 0) & 63);
    }

    int datalen = (len&~3) * 3 / 4;

    if((len & 3) == 2)
    {
        pData[datalen++] = ((pData[(len&~3)+0] & 63) << 2) | ((pData[(len&~3)+1] >> 4) & 3);
    }
    else if((len & 3) == 3)
    {
        pData[datalen++] = ((pData[(len&~3)+0] & 63) << 2) | ((pData[(len&~3)+1] >> 4) & 3);
        pData[datalen++] = ((pData[(len&~3)+1] & 15) << 4) | ((pData[(len&~3)+2] >> 2) & 15);
    }

    // load png image, while there is room for it
    MOD_PNGIMAGE t_temp;
    if(t_temp.initImage((const BYTE*)pData, datalen, m_fn, PictureRoom())) // save path
    {
        KeepImage(t_temp);
    }
    return(true);
}


bool CSimpleTextSubtitle::LoadUUEFile(CTextFile* file, CString m_fn)
{
    CString s, img;
    while(file->ReadString(s))
    {
        s.Trim();
        if(s.IsEmpty()) break;
        if(s[0] == '[') // check for some standatr blocks
        {
            if(s.Find(_T("[Script Info]")) == 0) break;
            if(s.Find(_T("[V4+ Styles]")) == 0) break;
            if(s.Find(_T("[V4 Styles]")) == 0) break;
            if(s.Find(_T("[Events]")) == 0) break;
            if(s.Find(_T("[Fonts]")) == 0) break;
            if(s.Find(_T("[Graphics]")) == 0) break;
        }
        // next file
        if(s.Find(_T("filename:")) == 0)
        {
            LoadEfile(img, m_fn);
            m_fn = s.Mid(10);
            img.Empty();
            continue;
        }

        img += s;
    }

    if(!img.IsEmpty())
        LoadEfile(img, m_fn);

    return(true);
}
#endif

// The fields of a "Dialogue:" line, which is given from behind its colon on and is left with its text. version: the
// script's "ScriptType" (4 SSA, 5 ASS, 6 ASS2). Throws, as GetInt does, where a field is missing.
static void DialogueFields(CStringW& buff, int version, int& layer, int& start, int& end,
                           CString& Style, CString& Actor, CRect& marginRect, CString& Effect)
{
    int hh1, mm1, ss1, ms1_div10, hh2, mm2, ss2, ms2_div10;

    if(version <= 4)
    {
        GetStr(buff, '=');    /* Marked = */
        GetInt(buff);
    }
    if(version >= 5)layer = GetInt(buff);
    hh1 = GetInt(buff, ':');
    mm1 = GetInt(buff, ':');
    ss1 = GetInt(buff, '.');
    ms1_div10 = GetInt(buff);
    hh2 = GetInt(buff, ':');
    mm2 = GetInt(buff, ':');
    ss2 = GetInt(buff, '.');
    ms2_div10 = GetInt(buff);
    Style = WToT(GetStr(buff));
    Actor = WToT(GetStr(buff));
    marginRect.left = GetInt(buff);
    marginRect.right = GetInt(buff);
    marginRect.top = marginRect.bottom = GetInt(buff);
    if(version >= 6)marginRect.bottom = GetInt(buff);
    Effect = WToT(GetStr(buff));

    int len = min(Effect.GetLength(), buff.GetLength());
    if(Effect.Left(len) == WToT(buff.Left(len))) Effect.Empty();

    Style.TrimLeft('*');
    if(!Style.CompareNoCase(_T("Default"))) Style = _T("Default");

    start = (((hh1 * 60 + mm1) * 60) + ss1) * 1000 + ms1_div10 * 10;
    end = (((hh2 * 60 + mm2) * 60) + ss2) * 1000 + ms2_div10 * 10;
}

// ASS v4+ has a fixed prefix. Read its fields without repeatedly moving
// the whole text to remove a field. Noncanonical numbers, missing fields
// and unusual whitespace remain with DialogueFields above.
static bool ReadDialogue(const CStringW& line, CSimpleTextSubtitle& ret, int& place)
{
    const wchar_t* p = (LPCWSTR)line + 9;
    auto skip = [&]() { while(*p == ' ' || *p == '\t') ++p; };
    auto number = [&](int& n, wchar_t end)
    {
        skip();
        const bool neg = *p == '-';
        if(neg) ++p;
        if(*p < '0' || *p > '9') return false;
        n = 0;
        do
        {
            if(n > 9999999) return false;
            n = n*10 + *p++ - '0';
        } while(*p >= '0' && *p <= '9');
        if(neg) n = -n;
        return *p++ == end;
    };
    auto time = [&](int& ms)
    {
        int h,m,s,c;
        if(!number(h,':') || !number(m,':') || !number(s,'.') || !number(c,',') ||
           (unsigned)h >= 596 || (unsigned)m >= 60 || (unsigned)s >= 60 || (unsigned)c >= 100) return false;
        ms = ((h*60+m)*60+s)*1000+c*10;
        return true;
    };
    auto field = [&](CString& value)
    {
        skip();
        if(*p != ',' && iswspace(*p)) return false;
        const wchar_t* end = wcschr(p, ',');
        if(!end) return false;
        if(end > p) value = WToT(CStringW(p,(int)(end-p)));
        p = end + 1;
        return true;
    };
    int layer, start, end;
    CString style, actor, effect;
    CRect margin;
    int left, right, top;
    if(!number(layer,',') || !time(start) || !time(end) || !field(style) || !field(actor) ||
       !number(left,',') || !number(right,',') || !number(top,',') ||
       !field(effect)) return false;
    margin.SetRect(left,top,right,top);
    CStringW text(p);
    if(!effect.IsEmpty())
    {
        const int len = min(effect.GetLength(),text.GetLength());
        if(effect.Left(len) == WToT(text.Left(len))) effect.Empty();
    }
    style.TrimLeft('*');
    if(!style.CompareNoCase(_T("Default"))) style = _T("Default");
    ret.Add(text, true, start, end, style, actor, effect, margin, layer, place < INT_MAX ? place++ : INT_MAX);
    return true;
}

static bool OpenSubStationAlpha(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    bool fRet = false;

    int version = 3, sver = 3;
    int dialogues = 0; // the Dialogue lines read so far
    const DWORD names = CharSetToCodePage(CharSet); // what the names in a file that is not Unicode are written in

    CStringW buff;
    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty() || buff.GetAt(0) == ';') continue;

        // Legacy scripts need file->Text to decode style names, actors and effects.
        if(version == 5 && file->IsUnicode() && !wcsncmp(buff,L"Dialogue:",9) &&
           ReadDialogue(buff,ret,dialogues)) continue;

        CStringW entry;

//		try {
        entry = GetStr(buff, ':');
//	}
//		catch(...) {continue;}

        if(entry.Left(5) == L"vmoe ")
        {
            // the script's own tags: "vmoe tag NAME: ...", "vmoe formula NAME [PASS]: ..."
            if(!ret.m_made) ret.m_made = std::make_shared<vsfm::made::Library>();
            ret.m_made->Add((LPCSTR)CW2A(entry, CP_UTF8), (LPCSTR)CW2A(buff, CP_UTF8));
            continue;
        }

        entry.MakeLower();

        // these say nothing when they are empty
        if(buff.IsEmpty() && (entry == L"collisions" || entry == L"scaledborderandshadow" || entry == L"videofps"
                              || entry == L"vmoeass" || entry == L"ycbcr matrix" || entry == L"filename"))
            continue;

        if(entry == L"[script info]")
        {
            fRet = true;
        }
        else if(entry == L"playresx")
        {
            try
            {
                ret.m_dstScreenSize.cx = GetInt(buff);
            }
            catch(...)
            {
                ret.m_dstScreenSize = CSize(0, 0);
                return(false);
            }

            if(ret.m_dstScreenSize.cy <= 0)
            {
                ret.m_dstScreenSize.cy = (ret.m_dstScreenSize.cx == 1280)
                                         ? 1024
                                         : ret.m_dstScreenSize.cx * 3 / 4;
            }
        }
        else if(entry == L"playresy")
        {
            try
            {
                ret.m_dstScreenSize.cy = GetInt(buff);
            }
            catch(...)
            {
                ret.m_dstScreenSize = CSize(0, 0);
                return(false);
            }

            if(ret.m_dstScreenSize.cx <= 0)
            {
                ret.m_dstScreenSize.cx = (ret.m_dstScreenSize.cy == 1024)
                                         ? 1280
                                         : ret.m_dstScreenSize.cy * 4 / 3;
            }
        }
        // from libass/libass#641; a value that is no number is as good as none
        else if(entry == L"layoutresx" || entry == L"layoutresy")
        {
            int n = 0;
            if(swscanf(buff, L"%d", &n) != 1 || n < 0) n = 0;
            (entry == L"layoutresx" ? ret.m_layoutRes.cx : ret.m_layoutRes.cy) = n;
        }
#ifdef _VSMOD
#endif
        else if(entry == L"wrapstyle")
        {
            try
            {
                ret.m_defaultWrapStyle = GetInt(buff);
            }
            catch(...)
            {
                ret.m_defaultWrapStyle = 1;
                return(false);
            }
        }
        else if(entry == L"scripttype")
        {
            if(buff.GetLength() >= 4 && !buff.Right(4).CompareNoCase(L"4.00")) version = sver = 4;
            else if(buff.GetLength() >= 5 && !buff.Right(5).CompareNoCase(L"4.00+")) version = sver = 5;
            else if(buff.GetLength() >= 6 && !buff.Right(6).CompareNoCase(L"4.00++")) version = sver = 6;
            ret.m_lineVer = version;
        }
        else if(entry == L"collisions")
        {
            buff = GetStr(buff);
            buff.MakeLower();
            ret.m_collisions = buff.Find(L"reverse") >= 0 ? 1 : 0;
        }
        else if(entry == L"scaledborderandshadow")
        {
            buff = GetStr(buff);
            buff.MakeLower();
            ret.m_fScaledBAS = buff.Find(L"yes") >= 0;
        }
        else if(entry == L"videofps")
        {
            float fps = 0;
            if(swscanf(GetStr(buff), L"%f", &fps) == 1 && fps >= 1 && fps <= 1000)
                ret.m_dVideoFPS = fps;
        }
        else if(entry == L"vmoeass")
        {
            int major = 0, minor = 0;
            if(swscanf(GetStr(buff), L"%d.%d", &major, &minor) >= 1 && major >= 1 && minor >= 0)
            {
                ret.m_vmoeMajor = major;
                ret.m_vmoeMinor = minor;
            }
        }
        else if (entry == L"ycbcr matrix")
        {
            buff = GetStr(buff);
            buff.MakeLower();
            ret.m_fYCbCrNone = buff.Left(4) == L"none";
            if (ret.m_fYCbCrNone)
            {
                ret.m_eYCbCrMatrix = CSimpleTextSubtitle::YCbCrMatrix_AUTO;
                ret.m_eYCbCrRange = CSimpleTextSubtitle::YCbCrRange_AUTO;
            }
            else if (buff.Left(6) == L"tv.601")
            {
                ret.m_eYCbCrMatrix = CSimpleTextSubtitle::YCbCrMatrix_BT601;
                ret.m_eYCbCrRange = CSimpleTextSubtitle::YCbCrRange_TV;
            }
            else if (buff.Left(6) == L"tv.709")
            {
                ret.m_eYCbCrMatrix = CSimpleTextSubtitle::YCbCrMatrix_BT709;
                ret.m_eYCbCrRange = CSimpleTextSubtitle::YCbCrRange_TV;
            }
            else if (buff.Left(7) == L"tv.2020")
            {
                ret.m_eYCbCrMatrix = CSimpleTextSubtitle::YCbCrMatrix_BT2020;
                ret.m_eYCbCrRange = CSimpleTextSubtitle::YCbCrRange_TV;
            }
            else if (buff.Left(6) == L"pc.601")
            {
                ret.m_eYCbCrMatrix = CSimpleTextSubtitle::YCbCrMatrix_BT601;
                ret.m_eYCbCrRange = CSimpleTextSubtitle::YCbCrRange_PC;
            }
            else if (buff.Left(6) == L"pc.709")
            {
                ret.m_eYCbCrMatrix = CSimpleTextSubtitle::YCbCrMatrix_BT709;
                ret.m_eYCbCrRange = CSimpleTextSubtitle::YCbCrRange_PC;
            }
            else if (buff.Left(7) == L"pc.2020")
            {
                ret.m_eYCbCrMatrix = CSimpleTextSubtitle::YCbCrMatrix_BT2020;
                ret.m_eYCbCrRange = CSimpleTextSubtitle::YCbCrRange_PC;
            }
        }
        else if(entry == L"[v4 styles]")
        {
            fRet = true;
            sver = 4;
        }
        else if(entry == L"[v4+ styles]")
        {
            fRet = true;
            sver = 5;
        }
        else if(entry == L"[v4++ styles]")
        {
            fRet = true;
            sver = 6;
        }
        else if(entry == L"style")
        {
            STSStyle* style = DNew STSStyle;
            if(!style) return(false);

            try
            {
                CString StyleName;
                int alpha;

                StyleName = file->Text(GetStr(buff), names);
                const CStringW fontName = GetStr(buff);
                style->fontSize = GetFloat(buff);
                for(ptrdiff_t i = 0; i < 4; i++) style->colors[i] = (COLORREF)GetInt(buff);
                style->fontWeight = !!GetInt(buff) ? FW_BOLD : FW_NORMAL;
                style->fItalic = !!GetInt(buff);
                if(sver >= 5)	style->fUnderline = !!GetInt(buff);
                if(sver >= 5)	style->fStrikeOut = !!GetInt(buff);
                if(sver >= 5)	style->fontScaleX = GetFloat(buff);
                if(sver >= 5)	style->fontScaleY = GetFloat(buff);
                if(sver >= 5)	style->fontSpacing = GetFloat(buff);
                if(sver >= 5)	style->fontAngleZ = GetFloat(buff);
                if(sver >= 4)	style->borderStyle = GetInt(buff);
                style->outlineWidthX = style->outlineWidthY = GetFloat(buff);
                style->shadowDepthX = style->shadowDepthY = GetFloat(buff);
                style->scrAlignment = GetInt(buff);
                style->marginRect.left = GetInt(buff);
                style->marginRect.right = GetInt(buff);
                style->marginRect.top = style->marginRect.bottom = GetInt(buff);
                if(sver >= 6)	style->marginRect.bottom = GetInt(buff);
                if(sver <= 4)	alpha = GetInt(buff);
                style->charSet = FontCharSet(GetInt(buff));
                style->fontName = file->Text(fontName, FontNameCodePage(style->charSet, CharSet));
                if(sver >= 6)	style->relativeTo = GetInt(buff);

                if(sver <= 4)	style->colors[2] = style->colors[3]; // style->colors[2] is used for drawing the outline
                if(sver <= 4)	alpha = max(min(alpha, 0xff), 0);
                if(sver <= 4)
                {
                    for(ptrdiff_t i = 0; i < 3; i++) style->alpha[i] = alpha;
                    style->alpha[3] = 0x80;
                }
                if(sver >= 5)	for(ptrdiff_t i = 0; i < 4; i++)
                    {
                        style->alpha[i] = (BYTE)(style->colors[i] >> 24);
                        style->colors[i] &= 0xffffff;
                    }
                if(sver >= 5)	style->fontScaleX = max(style->fontScaleX, 0);
                if(sver >= 5)	style->fontScaleY = max(style->fontScaleY, 0);
#ifndef _VSMOD // patch f002. negative fontspacing at style
                if(sver >= 5)	style->fontSpacing = max(style->fontSpacing, 0);
#endif
                style->fontAngleX = style->fontAngleY = 0;
                style->borderStyle = style->borderStyle == 1 ? 0 : style->borderStyle == 3 ? 1 : 0;
                style->outlineWidthX = max(style->outlineWidthX, 0);
                style->outlineWidthY = max(style->outlineWidthY, 0);
                style->shadowDepthX = max(style->shadowDepthX, 0);
                style->shadowDepthY = max(style->shadowDepthY, 0);
                if(sver <= 4)	style->scrAlignment = (style->scrAlignment & 4) ? ((style->scrAlignment & 3) + 6) // top
                                                          : (style->scrAlignment & 8) ? ((style->scrAlignment & 3) + 3) // mid
                                                          : (style->scrAlignment & 3); // bottom

#if defined(_VSMOD)
                //set initial value for gradient
                for (int i = 0; i < 4; ++i)
                {
                    style->mod_grad.alphas[i] = style->alpha[i];
                    style->mod_grad.colors[i] = style->colors[i];

                    COLORREF revClr = revcolor(style->colors[i]);
                    for (int j = 0; j < 4; ++j)
                    {
                        style->mod_grad.alpha[i][j] = style->alpha[i];
                        style->mod_grad.color[i][j] = revClr;
                    }
                }
#endif

                StyleName.TrimLeft('*');

                ret.AddStyle(StyleName, style);
            }
            catch(...)
            {
                delete style;
                return(false);
            }
        }
        else if(entry == L"[events]")
        {
            fRet = true;
        }
        else if(entry == _T("dialogue"))
        {
            try
            {
                int layer = 0, start = 0, end = 0;
                CString Style, Actor, Effect;
                CRect marginRect;
                DialogueFields(buff, version, layer, start, end, Style, Actor, marginRect, Effect);
                Style = file->Text(Style, names);
                Actor = file->Text(Actor, names);
                Effect = file->Text(Effect, names);

                // its place is its count among the Dialogue lines of the file, as a Matroska muxer numbers them,
                // whether or not the lines above it are kept
                ret.Add(buff, file->IsUnicode(), start, end, Style, Actor, Effect, marginRect, layer, dialogues < INT_MAX ? dialogues++ : INT_MAX);
            }
            catch(...)
            {
                return(false);
            }
        }
        else if(entry == L"fontname")
        {
            LoadUUEFont(file, ret);
        }
#ifdef _VSMOD // load png graphic from text resources
        else if(entry == L"filename")
        {
            ret.LoadUUEFile(file, file->Text(GetStr(buff), CharSetToCodePage(CharSet)));
        }
#ifndef VMOD_PORTABLE
        else if (entry == L"update details")
        {
            if (buff.IsEmpty()) continue;
            std::vector<TCHAR> tmp(MAX_PATH);
            size_t buflen = GetModuleFileName(0, tmp.data(), MAX_PATH);
            CString tmpstr = tmp.data();
            tmpstr.MakeLower();
            int lastSlash = tmpstr.ReverseFind(TEXT('\\'));
            if (lastSlash > 0)
                tmpstr = tmpstr.Mid(lastSlash);
            if (tmpstr.Find(TEXT("aegisub")) >= 0)
            {
                CString resPath = GetStr(buff).Trim();
                if (resPath.GetLength() > 0 && resPath[resPath.GetLength() - 1] != TEXT('\\'))
                    resPath += '\\';
                ret.m_resPath = resPath;
            }
        }
#endif

#endif
    }

    if(fRet) ret.m_sver = sver;
    return(fRet);
}

#ifndef VMOD_PORTABLE
static bool OpenXombieSub(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    float version = 0;

//	CMapStringToPtr stylemap;

    CStringW buff;
    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty() || buff.GetAt(0) == ';') continue;

        CStringW entry;

//		try {
        entry = GetStr(buff, '=');
//	}
//		catch(...) {continue;}

        entry.MakeLower();

        if(entry == L"version")
        {
            version = (float)GetFloat(buff);
        }
        else if(entry == L"screenhorizontal")
        {
            try
            {
                ret.m_dstScreenSize.cx = GetInt(buff);
            }
            catch(...)
            {
                ret.m_dstScreenSize = CSize(0, 0);
                return(false);
            }

            if(ret.m_dstScreenSize.cy <= 0)
            {
                ret.m_dstScreenSize.cy = (ret.m_dstScreenSize.cx == 1280)
                                         ? 1024
                                         : ret.m_dstScreenSize.cx * 3 / 4;
            }
        }
        else if(entry == L"screenvertical")
        {
            try
            {
                ret.m_dstScreenSize.cy = GetInt(buff);
            }
            catch(...)
            {
                ret.m_dstScreenSize = CSize(0, 0);
                return(false);
            }

            if(ret.m_dstScreenSize.cx <= 0)
            {
                ret.m_dstScreenSize.cx = (ret.m_dstScreenSize.cy == 1024)
                                         ? 1280
                                         : ret.m_dstScreenSize.cy * 4 / 3;
            }
        }
        else if(entry == L"style")
        {
            STSStyle* style = DNew STSStyle;
            if(!style) return(false);

            try
            {
                CString StyleName;

                StyleName = file->Text(GetStr(buff), CharSetToCodePage(CharSet)) + _T("_");
                StyleName += file->Text(GetStr(buff), CharSetToCodePage(CharSet));
                const CStringW fontName = GetStr(buff);
                style->fontSize = GetFloat(buff);
                for(ptrdiff_t i = 0; i < 4; i++) style->colors[i] = (COLORREF)GetInt(buff);
                for(ptrdiff_t i = 0; i < 4; i++) style->alpha[i] = GetInt(buff);
                style->fontWeight = !!GetInt(buff) ? FW_BOLD : FW_NORMAL;
                style->fItalic = !!GetInt(buff);
                style->fUnderline = !!GetInt(buff);
                style->fStrikeOut = !!GetInt(buff);
                style->fBlur = !!GetInt(buff);
                style->fontScaleX = GetFloat(buff);
                style->fontScaleY = GetFloat(buff);
                style->fontSpacing = GetFloat(buff);
                style->fontAngleX = GetFloat(buff);
                style->fontAngleY = GetFloat(buff);
                style->fontAngleZ = GetFloat(buff);
                style->borderStyle = GetInt(buff);
                style->outlineWidthX = style->outlineWidthY = GetFloat(buff);
                style->shadowDepthX = style->shadowDepthY = GetFloat(buff);
                style->scrAlignment = GetInt(buff);
                style->marginRect.left = GetInt(buff);
                style->marginRect.right = GetInt(buff);
                style->marginRect.top = style->marginRect.bottom = GetInt(buff);
                style->charSet = FontCharSet(GetInt(buff));
                style->fontName = file->Text(fontName, FontNameCodePage(style->charSet, CharSet));

                style->fontScaleX = max(style->fontScaleX, 0);
                style->fontScaleY = max(style->fontScaleY, 0);
                style->fontSpacing = max(style->fontSpacing, 0);
                style->borderStyle = style->borderStyle == 1 ? 0 : style->borderStyle == 3 ? 1 : 0;
                style->outlineWidthX = max(style->outlineWidthX, 0);
                style->outlineWidthY = max(style->outlineWidthY, 0);
                style->shadowDepthX = max(style->shadowDepthX, 0);
                style->shadowDepthY = max(style->shadowDepthY, 0);

                ret.AddStyle(StyleName, style);
            }
            catch(...)
            {
                delete style;
                return(false);
            }
        }
        else if(entry == L"line")
        {
            try
            {
                CString id;
                int hh1, mm1, ss1, ms1, hh2, mm2, ss2, ms2, layer = 0;
                CString Style, Actor;
                CRect marginRect;

                if(GetStr(buff) != L"D") continue;
                id = GetStr(buff);
                layer = GetInt(buff);
                hh1 = GetInt(buff, ':');
                mm1 = GetInt(buff, ':');
                ss1 = GetInt(buff, '.');
                ms1 = GetInt(buff);
                hh2 = GetInt(buff, ':');
                mm2 = GetInt(buff, ':');
                ss2 = GetInt(buff, '.');
                ms2 = GetInt(buff);
                Style = file->Text(GetStr(buff), CharSetToCodePage(CharSet)) + _T("_");
                Style += file->Text(GetStr(buff), CharSetToCodePage(CharSet));
                Actor = file->Text(GetStr(buff), CharSetToCodePage(CharSet));
                marginRect.left = GetInt(buff);
                marginRect.right = GetInt(buff);
                marginRect.top = marginRect.bottom = GetInt(buff);

                Style.TrimLeft('*');
                if(!Style.CompareNoCase(_T("Default"))) Style = _T("Default");

                ret.Add(buff,
                        file->IsUnicode(),
                        (((hh1 * 60 + mm1) * 60) + ss1) * 1000 + ms1,
                        (((hh2 * 60 + mm2) * 60) + ss2) * 1000 + ms2,
                        Style, Actor, _T(""),
                        marginRect,
                        layer);
            }
            catch(...)
            {
                return(false);
            }
        }
        else if(entry == L"fontname")
        {
            LoadUUEFont(file, ret);
        }
#ifdef _VSMOD // load png graphic from text resources
        else if(entry == L"filename")
        {
            ret.LoadUUEFile(file, file->Text(GetStr(buff), CharSetToCodePage(CharSet)));
        }
#endif
    }

    return(ret.GetCount() > 0);
}

#include "USFSubtitles.h"

static bool OpenUSF(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    CString str;
    while(file->ReadString(str))
    {
        if(str.Find(_T("USFSubtitles")) >= 0)
        {
            CUSFSubtitles usf;
            if(usf.Read(file->GetFilePath()) && usf.ConvertToSTS(ret))
                return(true);

            break;
        }
    }

    return(false);
}

#endif

static CStringW MPL22SSA(CStringW str)
{
#ifdef VMOD_PORTABLE
    CStringW out;
    for(int at=0; at<str.GetLength();)
    {
        int end=str.Find('|',at);
        if(end<0) end=str.GetLength();
        const auto line=str.Mid(at,end-at);
        if(at) out+=L"\\N";
        out+=!line.IsEmpty() && line[0]=='/' ? L"{\\i1}"+line.Mid(1)+L"{\\i0}" : line;
        at=end+1;
    }
    return out;
#else
    CAtlList<CStringW> sl;
    Explode(str, sl, '|');
    POSITION pos = sl.GetHeadPosition();
    while(pos)
    {
        CStringW& s = sl.GetNext(pos);
        if(s[0] == '/')
        {
            s = L"{\\i1}" + s.Mid(1) + L"{\\i0}";
        }
    }
    str = Implode(sl, '\n');
    str.Replace(L"\n", L"\\N");
    return str;
#endif
}

static bool OpenMPL2(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    CStringW buff;
    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty()) continue;

        int start, end;
        int c = swscanf(buff, L"[%d][%d]", &start, &end);

        if(c == 2)
        {
            ret.Add(
                MPL22SSA(buff.Mid(buff.Find(']', buff.Find(']') + 1) + 1)),
                file->IsUnicode(),
                start * 100, end * 100);
        }
        else if(c != EOF) // might be another format
        {
            return(false);
        }
    }

    return(ret.GetCount() > 0);
}

#ifndef VMOD_PORTABLE
typedef bool (*STSOpenFunct)(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet);

static bool OpenRealText(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet);

typedef struct
{
    STSOpenFunct open;
    tmode mode;
    exttype type;
} OpenFunctStruct;

static OpenFunctStruct OpenFuncts[] =
{
    OpenSubRipper, TIME, EXTSRT,
    OpenOldSubRipper, TIME, EXTSRT,
    OpenSubViewer, TIME, EXTSUB,
    OpenMicroDVD, FRAME, EXTSSA,
    OpenSami, TIME, EXTSMI,
    OpenVPlayer, TIME, EXTSRT,
    OpenSubStationAlpha, TIME, EXTSSA,
    OpenXombieSub, TIME, EXTXSS,
    OpenUSF, TIME, EXTUSF,
    OpenMPL2, TIME, EXTSRT,
    OpenRealText, TIME, EXTRT,
};

static int nOpenFuncts = countof(OpenFuncts);

//
#endif

CSimpleTextSubtitle::CSimpleTextSubtitle()
{
    m_mode = TIME;
    m_dstScreenSize = CSize(0, 0);
    m_layoutRes = CSize(0, 0);
    m_defaultWrapStyle = 0;
    m_collisions = 0;
    m_fScaledBAS = false;
    m_encoding = CTextFile::ASCII;
    m_lcid = 0;
    m_ePARCompensationType = EPCTDisabled;
    m_dPARCompensation = 1.0;
    m_eYCbCrMatrix = YCbCrMatrix_AUTO;
    m_eYCbCrRange = YCbCrRange_AUTO;
    m_fYCbCrNone = false;
    m_sver = 3;
    m_dVideoFPS = 0;
    m_vmoeMajor = m_vmoeMinor = 0;
    m_lineVer = 3;
    m_unpacked = 0;
    m_packAhead = 0;
    m_packTold = 0;
    m_opening = false;

#ifdef _VSMOD
#ifdef INDEXING
    ind_size = 0;
#endif
#endif
}

CSimpleTextSubtitle::~CSimpleTextSubtitle()
{
    Empty();
}
/*
CSimpleTextSubtitle::CSimpleTextSubtitle(CSimpleTextSubtitle& sts)
{
    *this = sts;
}

CSimpleTextSubtitle& CSimpleTextSubtitle::operator = (CSimpleTextSubtitle& sts)
{
    Empty();

    m_name = sts.m_name;
    m_mode = sts.m_mode;
    m_dstScreenSize = sts.m_dstScreenSize;
    m_layoutRes = sts.m_layoutRes;
    m_defaultWrapStyle = sts.m_defaultWrapStyle;
    m_collisions = sts.m_collisions;
    m_fScaledBAS = sts.m_fScaledBAS;
    m_fSSA = sts.m_fSSA;
    m_fUsingAutoGeneratedDefaultStyle = sts.m_fUsingAutoGeneratedDefaultStyle;
    CopyStyles(sts.m_styles);
    m_segments.Copy(sts.m_segments);
    Copy(sts);

    return(*this);
}
*/

void CSimpleTextSubtitle::Copy(CSimpleTextSubtitle& sts)
{
    Empty();

#ifdef _VSMOD
#endif

    m_name = sts.m_name;
    m_lcid = sts.m_lcid;
    m_mode = sts.m_mode;
    m_path = sts.m_path;
    m_exttype = sts.m_exttype;
    m_dstScreenSize = sts.m_dstScreenSize;
    m_layoutRes = sts.m_layoutRes;
    m_defaultWrapStyle = sts.m_defaultWrapStyle;
    m_collisions = sts.m_collisions;
    m_fScaledBAS = sts.m_fScaledBAS;
    m_encoding = sts.m_encoding;
    m_sver = sts.m_sver;
    m_lineVer = sts.m_lineVer;
    m_unpacked = sts.m_unpacked;
    m_packAhead = sts.m_packAhead;
    m_packTold = sts.m_packTold;
    m_made = sts.m_made;
    m_vmoeMajor = sts.m_vmoeMajor;
    m_vmoeMinor = sts.m_vmoeMinor;
    m_dVideoFPS = sts.m_dVideoFPS;
    m_eYCbCrMatrix = sts.m_eYCbCrMatrix;
    m_eYCbCrRange = sts.m_eYCbCrRange;
    m_fYCbCrNone = sts.m_fYCbCrNone;
    m_ePARCompensationType = sts.m_ePARCompensationType;
    m_dPARCompensation = sts.m_dPARCompensation;
#ifdef _VSMOD
    m_assFonts = sts.m_assFonts;
    m_assFamily = sts.m_assFamily;
    m_resPath = sts.m_resPath;
    m_pixels = sts.m_pixels;
    mod_images.Copy(sts.mod_images); // (a picture once loaded stays: both read the same pixels)
#endif
    m_fUsingAutoGeneratedDefaultStyle = sts.m_fUsingAutoGeneratedDefaultStyle;
    CopyStyles(sts.m_styles);
    m_segments.Copy(sts.m_segments);
    CAtlArray<STSEntry>::Copy(sts);
}

void CSimpleTextSubtitle::Append(CSimpleTextSubtitle& sts, int timeoff)
{
    if(timeoff < 0)
    {
        timeoff = GetCount() > 0 ? GetAt(GetCount() - 1).end : 0;
    }

    for(ptrdiff_t i = 0, j = GetCount(); i < j; i++)
    {
        if(GetAt(i).start > timeoff)
        {
            RemoveAt(i, j - i);
            break;
        }
    }

    CopyStyles(sts.m_styles, true);

    for(ptrdiff_t i = 0, j = sts.GetCount(); i < j; i++)
    {
        STSEntry stse = sts.GetAt(i);
        stse.start += timeoff;
        stse.end += timeoff;
        stse.readorder += GetCount();
        CAtlArray<STSEntry>::Add(stse);
    }

    CreateSegments();
}

void CSTSStyleMap::Free()
{
    POSITION pos = GetStartPosition();
    while(pos)
    {
        CString key;
        STSStyle* val;
        GetNextAssoc(pos, key, val);
        delete val;
    }

    RemoveAll();
}

bool CSimpleTextSubtitle::CopyStyles(const CSTSStyleMap& styles, bool fAppend)
{
    if(!fAppend) m_styles.Free();

    POSITION pos = styles.GetStartPosition();
    while(pos)
    {
        CString key;
        STSStyle* val;
        styles.GetNextAssoc(pos, key, val);

        STSStyle* s = DNew STSStyle;
        if(!s) return(false);

        *s = *val;

        AddStyle(key, s);
    }

    return(true);
}

void CSimpleTextSubtitle::Empty()
{
    mod_images.RemoveAll();
    m_pixels.clear();
    m_assFonts.clear();
    m_made.reset();
    m_sver = 3;
    m_lineVer = 3;
    m_packTold = 0;
    m_packNotice.Empty();
    m_dstScreenSize = CSize(0, 0);
    m_layoutRes = CSize(0, 0);
    m_styles.Free();
    m_renamed.RemoveAll();
    m_segments.RemoveAll();
    RemoveAll();

#ifdef _VSMOD // indexing
#ifdef INDEXING
    if(ind_size>0)
    {
        delete ind_time;
        delete ind_pos;
    }
#endif
#endif
}
static bool SegmentCompStart(const STSSegment& segment, REFERENCE_TIME start)
{
    return (segment.start < start);
}
// A packed line: the lines it holds are added where it stands, in their order, and they keep their distance from its
// start. (In a script nobody has retimed that changes nothing. A Matroska file that is delayed, cut or joined moves
// the packed line's time alone, and the lines inside follow.) A line that cannot be opened is left out, and the user
// is told once of each reason.
void CSimpleTextSubtitle::AddPacked(const CStringW& str, int start, int readorder)
{
    struct Line
    {
        CStringW text;
        CString style, actor, effect;
        CRect margin;
        int layer, start, end;
        int place; // its place in the script, where a ReadOrder line has said one; else -1
    };

    std::string method;
    vsfm::pack::Result why = vsfm::pack::kNoMemory;
    const size_t held = GetCount();
    try
    {
        std::string piece;
        const unsigned long long room = m_unpacked < vsfm::kMostUnpacked ? vsfm::kMostUnpacked - m_unpacked : 0;
        why = vsfm::pack::Open(str, str.GetLength(), room, piece, method);
        if(why == vsfm::pack::kOpened)
        {
            m_unpacked += piece.size();

            CStringW all;
            if(const int bytes = (int)piece.size())
            {
#ifndef VMOD_PORTABLE
                const int n = MultiByteToWideChar(CP_UTF8, 0, piece.data(), bytes, NULL, 0);
                MultiByteToWideChar(CP_UTF8, 0, piece.data(), bytes, all.GetBuffer(n), n);
                all.ReleaseBuffer(n);
#else
                std::wstring decoded;
                if(!vsfm::FromUtf8(piece.data(), bytes, decoded)) throw std::invalid_argument("packed UTF-8");
                all = CStringW(std::move(decoded));
#endif

            }
            std::string().swap(piece);

            // A piece gathers the lines of a stretch of time from wherever they stand in the script. A line
            // "ReadOrder: n" gives the place n to the line below it, and every line after that has the next number, of
            // whatever kind it is; the lines above the first of them stand where the packed line stands.
            std::vector<Line> lines;
            long long first = LLONG_MAX, place = -1;
            bool wrong = false;
            const wchar_t* const text = all;
            const int length = all.GetLength();
            for(int at = 0, to; at < length && !wrong; at = to + 1)
            {
                for(to = at; to < length && text[to] != L'\n'; to++) {}
                CStringW buff = all.Mid(at, to - at).Trim();
                if(buff.GetLength() >= 10 && !_wcsnicmp(buff, L"ReadOrder:", 10))
                {
                    const wchar_t* p = (LPCWSTR)buff + 10;
                    while(*p == L' ' || *p == L'\t') p++;
                    long long n = 0;
                    int digits = 0;
                    for(; *p >= L'0' && *p <= L'9' && digits < 10; p++, digits++) n = n * 10 + (*p - L'0');
                    // (the line is trimmed: one to ten digits, and nothing behind them)
                    if(!digits || p != (LPCWSTR)buff + buff.GetLength() || n > INT_MAX) wrong = true;
                    place = n;
                    continue;
                }
                const long long here = place;
                if(place >= 0) place++;
                if(buff.GetLength() < 10 || _wcsnicmp(buff, L"Dialogue:", 9)) continue;
                if(here > INT_MAX)
                {
                    wrong = true;
                    break;
                }
                buff.Delete(0, 9);
                buff.TrimLeft();
                try
                {
                    Line l;
                    l.layer = 0;
                    // the script's lines are read by its ScriptType; where that is not told, by what the line itself shows
                    const int version = m_lineVer > 3 ? m_lineVer : !_wcsnicmp(buff, L"Marked", 6) ? 4 : 5;
                    DialogueFields(buff, version, l.layer, l.start, l.end, l.style, l.actor, l.margin, l.effect);
                    if(vsfm::pack::Is(buff.Trim(), buff.GetLength())) continue; // a packed line inside one is not opened
                    l.text = buff;
                    l.place = (int)here;
                    if(l.start < first) first = l.start;
                    lines.push_back(l);
                }
                catch(int) {} // a field is missing: not a line
            }
            all.Empty();
            if(wrong) // a ReadOrder line without a number it may have: nothing of the piece is taken
            {
                lines.clear();
                why = vsfm::pack::kDamaged;
            }

            const long long shift = lines.empty() ? 0 : start - first;
            for(size_t i = 0; i < lines.size(); i++)
            {
                const Line& l = lines[i];
                const long long s = l.start + shift, e = l.end + shift;
                if(s < INT_MIN || e > INT_MAX) continue;
                Add(l.text, true, (int)s, (int)e, l.style, l.actor, l.effect, l.margin, l.layer, l.place < 0 ? readorder : l.place);
            }
        }
    }
    catch(...) // no memory for so many lines: those added by then stay
    {
        why = vsfm::pack::kNoMemory;
    }
    m_packAhead -= (long long)(GetCount() - held);

    if(why == vsfm::pack::kOpened || (m_packTold & (1 << why))) return;
    m_packTold |= 1 << why;
    CString s;
    if(why == vsfm::pack::kNotKnown)
        s.Format(_T("Packed lines are left out: this filter does not open the method \"%s\". "), (LPCTSTR)CString(CA2T(method.c_str())));
    else
        s = why == vsfm::pack::kTooBig ? _T("Packed lines are left out: one of them opens to more than 64 MiB. ")
          : why == vsfm::pack::kNoRoom ? _T("Packed lines are left out: together they open to more than this filter takes. ")
          : why == vsfm::pack::kTooTight ? _T("Packed lines are left out: one of them opens to more than 256 times its size. ")
          : why == vsfm::pack::kNoMemory ? _T("Packed lines are left out: there is not enough memory for them. ")
          : _T("Packed lines are left out: their data is damaged. ");
    m_packNotice += s;
    // (a script being opened tells all it has to tell at the end)
    if(!m_opening && m_warning_callback)
    {
        m_warning_callback(m_packNotice);
        m_packNotice.Empty();
    }
}

void CSimpleTextSubtitle::Add(CStringW str, bool fUnicode, int start, int end, CString style, CString actor, CString effect, CRect marginRect, int layer, int readorder)
{
    if(str.Trim().IsEmpty()) return;
    if(vsfm::pack::Is(str, str.GetLength()))
    {
        // (in a file a packed line counts as one line of the script, as it does in a Matroska track)
        const int count = readorder < 0 ? Standing() : readorder;
        if(readorder < 0) m_packAhead++;
        AddPacked(str, start, count);
        return;
    }
    if(start > end) return;

    str.Remove('\r');
    str.Replace(L"\n", L"\\N");
    if(style.IsEmpty()) style = _T("Default");
    style.TrimLeft('*');

    STSEntry sub;
    sub.str = str;
    sub.fUnicode = fUnicode;
    sub.style = style;
    sub.actor = actor;
    sub.effect = effect;
    sub.marginRect = marginRect;
    sub.layer = layer;
    sub.start = start;
    sub.end = end;
    sub.readorder = readorder < 0 ? Standing() : readorder;

    int n = (int)CAtlArray<STSEntry>::GetCount();
    
    // Entries with a null duration don't belong to any segments since
    // they are not to be rendered. We choose not to skip them completely
    // so that they are not lost when saving a subtitle file from MPC-HC
    // and so that one can change the timings of such entries using the
    // Subresync bar if necessary.
    if (start == end) {
        return;
    }

    // While a file is read its lines are only gathered: Open makes the segments of them all when it has read the
    // last one (CreateSegments), so keeping them line by line until then is work thrown away.
    if (m_opening) {
        CAtlArray<STSEntry>::Add(sub);
        return;
    }

    size_t segmentsCount = m_segments.GetCount();

    if (segmentsCount == 0) { // First segment
        n = (int)CAtlArray<STSEntry>::Add(sub);
        STSSegment stss(start, end);
        stss.subs.Add(n);
        m_segments.Add(stss);
    }
    else {
        STSSegment* segmentsStart = m_segments.GetData();
        STSSegment* segmentsEnd = segmentsStart + segmentsCount;
        STSSegment* segment = std::lower_bound(segmentsStart, segmentsEnd, start, SegmentCompStart);

        n = (int)CAtlArray<STSEntry>::Add(sub);

        size_t i = segment - segmentsStart;
        if (i > 0 && m_segments[i - 1].end > start) {
            // The beginning of i-1th segment isn't modified
            // by the new entry so separate it in two segments
            STSSegment stss(m_segments[i - 1].start, start);
            stss.subs.Copy(m_segments[i - 1].subs);
            m_segments[i - 1].start = start;
            m_segments.InsertAt(i - 1, stss);
        }
        else if (i < segmentsCount && start < m_segments[i].start) {
            // The new entry doesn't start in an existing segment.
            // It might even not overlap with any segment at all
            STSSegment stss(start, min(end, m_segments[i].start));
            stss.subs.Add(n);
            m_segments.InsertAt(i, stss);
            i++;
}

        REFERENCE_TIME lastEnd = _I64_MAX;
        for (; i < m_segments.GetCount() && m_segments[i].start < end; i++) {
            STSSegment& s = m_segments[i];

            if (lastEnd < s.start) {
                // There is a gap between the segments overlapped by
                // the new entry so we have to create a new one
                STSSegment stss(lastEnd, s.start);
                stss.subs.Add(n);
                lastEnd = s.start; // s might not point on the right segment after inserting so do the modification now
                m_segments.InsertAt(i, stss);
            }
            else {
                if (end < s.end) {
                    // The end of current segment isn't modified
                    // by the new entry so separate it in two segments
                    STSSegment stss(end, s.end);
                    stss.subs.Copy(s.subs);
                    s.end = end; // s might not point on the right segment after inserting so do the modification now
                    m_segments.InsertAt(i + 1, stss);
                }

                // The array might have been reallocated so create a new reference
                STSSegment& sAdd = m_segments[i];

                // Add the entry to the current segment now that we are you it belongs to it
                size_t entriesCount = sAdd.subs.GetCount();
                // Take a shortcut when possible
                if (!entriesCount || sub.readorder >= GetAt(sAdd.subs[entriesCount - 1]).readorder) {
                    sAdd.subs.Add(n);
                }
                else {
                    // before the first entry with a later place, found by halving: the lines of packed lines come
                    // in any order, and a segment may hold thousands
                    size_t lo = 0, hi = entriesCount;
                    while (lo < hi) {
                        const size_t mid = lo + (hi - lo) / 2;
                        if (sub.readorder < GetAt(sAdd.subs[mid]).readorder) hi = mid;
                        else lo = mid + 1;
                    }
                    sAdd.subs.InsertAt(lo, n);
                }

                lastEnd = sAdd.end;
            }
        }

        if (end > m_segments[i - 1].end) {
            // The new entry ends after the last overlapping segment.
            // It might even not overlap with any segment at all
            STSSegment stss(max(start, m_segments[i - 1].end), end);
            stss.subs.Add(n);
            m_segments.InsertAt(i, stss);
        }
    }
}

#ifdef _VSMOD
#ifdef INDEXING
void CSimpleTextSubtitle::MakeIndex(int SizeOfSegment)
{
    int cnt = m_segments.GetCount();
    if (SizeOfSegment==0) // autosize
    {
        // 100000 lines == 1300 segments
        // TODO: make gooood =D
        if(cnt<100)
        {
            SizeOfSegment = (cnt==0) ? 1 : cnt;
        }
        else if (cnt<1000)
        {
            SizeOfSegment = cnt / 50;
        }
        else
        {
            SizeOfSegment = cnt / 100;
        }
    }

    ind_size = cnt / SizeOfSegment;
    
    ind_time = new DWORD[ind_size];
    ind_pos = new DWORD[ind_size];

    for(auto i = 0; i<ind_size; i++)
    {
        auto pos = i * SizeOfSegment;
        ind_time[i] = m_segments[pos].start;
        ind_pos[i] = pos;
    }
}
#endif
#endif

STSStyle* CSimpleTextSubtitle::CreateDefaultStyle(int CharSet)
{
    CString def(_T("Default"));

    STSStyle* ret = NULL;

    if(!m_styles.Lookup(def, ret))
    {
        STSStyle* style = DNew STSStyle();
        style->charSet = CharSet;
        AddStyle(def, style);
        m_styles.Lookup(def, ret);

        m_fUsingAutoGeneratedDefaultStyle = true;
    }
    else
    {
        m_fUsingAutoGeneratedDefaultStyle = false;
    }

    return ret;
}

// lines whose style the script does not have take the style Default; returns what to tell the user of it, or nothing
CString CSimpleTextSubtitle::ChangeUnknownStylesToDefault()
{
    CAtlMap<CString, STSStyle*, CStringElementTraits<CString> > unknown;
    CString unknown_styles;

    for(ptrdiff_t i = 0; i < GetCount(); i++)
    {
        STSEntry& stse = GetAt(i);

        STSStyle* val;
        if(!m_styles.Lookup(stse.style, val))
        {
            if(!unknown.Lookup(stse.style, val))
            {
                if(stse.style != _T("Default"))
                {
                    if(!unknown_styles.IsEmpty())
                    {
                        unknown_styles += _T(", ");
                    }
                    unknown_styles += stse.style;
                }

                unknown[stse.style] = NULL;
            }

            stse.style = _T("Default");
        }
    }

    CString msg;
    if(!unknown_styles.IsEmpty())
        msg.Format(_T("Unknown subtitle styles were replaced with \"Default\": %s"), unknown_styles);
    return msg;
}

void CSimpleTextSubtitle::AddStyle(CString name, STSStyle* style)
{
    int i, j;

    if(name.IsEmpty()) name = _T("Default");

    STSStyle* val;
    if(m_styles.Lookup(name, val))
    {
        if(*val == *style)
        {
            delete style;
            return;
        }

        int len = name.GetLength();

        for(i = len; i > 0 && _istdigit(name[i-1]); i--);

        int idx = 1;

        CString name2 = name;

        if(i < len && _stscanf(name.Right(len - i), _T("%d"), &idx) == 1)
        {
            name2 = name.Left(i);
        }

        idx++;
        int last;
        if(m_renamed.Lookup(name, last)) idx = max(idx, last + 1); // (those before are taken)

        CString name3;
        do
        {
            name3.Format(_T("%s%d"), name2, idx);
            idx++;
        }
        while(m_styles.Lookup(name3));
        m_renamed[name] = idx - 1;

        m_styles.RemoveKey(name);
        m_styles[name3] = val;

        for(i = 0, j = GetCount(); i < j; i++)
        {
            STSEntry& stse = GetAt(i);
            if(stse.style == name) stse.style = name3;
        }
    }

    m_styles[name] = style;
}

bool CSimpleTextSubtitle::SetDefaultStyle(STSStyle& s)
{
    STSStyle* val;
    if(!m_styles.Lookup(_T("Default"), val)) return false;
    *val = s;
    m_fUsingAutoGeneratedDefaultStyle = false;
    return true;
}

bool CSimpleTextSubtitle::GetDefaultStyle(STSStyle& s)
{
    STSStyle* val;
    if(!m_styles.Lookup(_T("Default"), val)) return false;
    s = *val;
    return true;
}

void CSimpleTextSubtitle::ConvertToTimeBased(double fps)
{
    if(m_mode == TIME) return;

    for(ptrdiff_t i = 0, j = GetCount(); i < j; i++)
    {
        STSEntry& stse = (*this)[i];
        stse.start = int(1.0 * stse.start * 1000 / fps + 0.5);
        stse.end = int(1.0 * stse.end * 1000 / fps + 0.5);
    }

    m_mode = TIME;

    CreateSegments();
}

void CSimpleTextSubtitle::ConvertToFrameBased(double fps)
{
    if(m_mode == FRAME) return;

    for(ptrdiff_t i = 0, j = GetCount(); i < j; i++)
    {
        STSEntry& stse = (*this)[i];
        stse.start = int(1.0 * stse.start * fps / 1000 + 0.5);
        stse.end = int(1.0 * stse.end * fps / 1000 + 0.5);
    }

    m_mode = FRAME;

    CreateSegments();
}

int CSimpleTextSubtitle::SearchSub(int t, double fps)
{
    int i = 0, j = GetCount() - 1, ret = -1;

    if(j >= 0 && t >= TranslateStart(j, fps))
    {
        return(j);
    }

    while(i < j)
    {
        int mid = (i + j) >> 1;

        int midt = TranslateStart(mid, fps);

        if(t == midt)
        {
            while(mid > 0 && t == TranslateStart(mid - 1, fps)) mid--;
            ret = mid;
            break;
        }
        else if(t < midt)
        {
            ret = -1;
            if(j == mid) mid--;
            j = mid;
        }
        else if(t > midt)
        {
            ret = mid;
            if(i == mid) mid++;
            i = mid;
        }
    }

    return(ret);
}

const STSSegment* CSimpleTextSubtitle::SearchSubs(int t, double fps, /*[out]*/ int* iSegment, int* nSegments)
{
    int i = 0, j = m_segments.GetCount() - 1, ret = -1;

    if(nSegments) *nSegments = j + 1;

    // last segment
    if(j >= 0 && t >= TranslateSegmentStart(j, fps) && t < TranslateSegmentEnd(j, fps))
    {
        if(iSegment) *iSegment = j;
        return(&m_segments[j]);
    }

    // after last segment
    if(j >= 0 && t >= TranslateSegmentEnd(j, fps))
    {
        if(iSegment) *iSegment = j + 1;
        return(NULL);
    }

    // before first segment
    if(j > 0 && t < TranslateSegmentStart(i, fps))
    {
        if(iSegment) *iSegment = -1;
        return(NULL);
    }

#ifdef _VSMOD
#ifdef INDEXING
    // find bounds
    // is this nya?
    for(ptrdiff_t k = 0; k < ind_size; k++)
    {
        if(ind_time[k]>t)
        {
            if(k==0) break;
            i = ind_pos[k-1];
            j = ind_pos[k];
            break;
        }
    }
#endif
#endif

    while(i < j)
    {
        int mid = (i + j) >> 1;

        int midt = TranslateSegmentStart(mid, fps);

        if(t == midt)
        {
            ret = mid;
            break;
        }
        else if(t < midt)
        {
            ret = -1;
            if(j == mid) mid--;
            j = mid;
        }
        else if(t > midt)
        {
            ret = mid;
            if(i == mid) mid++;
            i = mid;
        }
    }

    if(0 <= ret && ret < m_segments.GetCount())
    {
        if(iSegment) *iSegment = ret;
    }

    if(0 <= ret && ret < m_segments.GetCount()
       && m_segments[ret].subs.GetCount() > 0
       && TranslateSegmentStart(ret, fps) <= t && t < TranslateSegmentEnd(ret, fps))
    {
        return(&m_segments[ret]);
    }

    return(NULL);
}

int CSimpleTextSubtitle::TranslateStart(int i, double fps)
{
    return(i < 0 || GetCount() <= i ? -1 :
           m_mode == TIME ? GetAt(i).start :
           m_mode == FRAME ? (int)(GetAt(i).start * 1000 / fps) :
           0);
}

int CSimpleTextSubtitle::TranslateEnd(int i, double fps)
{
    return(i < 0 || GetCount() <= i ? -1 :
           m_mode == TIME ? GetAt(i).end :
           m_mode == FRAME ? (int)(GetAt(i).end * 1000 / fps) :
           0);
}

int CSimpleTextSubtitle::TranslateSegmentStart(int i, double fps)
{
    return(i < 0 || m_segments.GetCount() <= i ? -1 :
           m_mode == TIME ? m_segments[i].start :
           m_mode == FRAME ? (int)(m_segments[i].start * 1000 / fps) :
           0);
}

int CSimpleTextSubtitle::TranslateSegmentEnd(int i, double fps)
{
    return(i < 0 || m_segments.GetCount() <= i ? -1 :
           m_mode == TIME ? m_segments[i].end :
           m_mode == FRAME ? (int)(m_segments[i].end * 1000 / fps) :
           0);
}

STSStyle* CSimpleTextSubtitle::GetStyle(int i)
{
    CString def = _T("Default");

    STSStyle* style = NULL;
    m_styles.Lookup(GetAt(i).style, style);

    STSStyle* defstyle = NULL;
    m_styles.Lookup(def, defstyle);

    if(!style)
    {
        style = defstyle;
    }

    ASSERT(style);

    return style;
}

bool CSimpleTextSubtitle::GetStyle(int i, STSStyle& stss)
{
    CString def = _T("Default");

    STSStyle* style = NULL;
    m_styles.Lookup(GetAt(i).style, style);

    STSStyle* defstyle = NULL;
    m_styles.Lookup(def, defstyle);

    if(!style)
    {
        if(!defstyle)
        {
            defstyle = CreateDefaultStyle(DEFAULT_CHARSET);
        }

        style = defstyle;
    }

    if(!style)
    {
        ASSERT(0);
        return false;
    }

    stss = *style;
    if(stss.relativeTo == 2 && defstyle)
        stss.relativeTo = defstyle->relativeTo;

    return true;
}

int CSimpleTextSubtitle::GetCharSet(int i)
{
    STSStyle stss;
    GetStyle(i, stss);
    return(stss.charSet);
}

bool CSimpleTextSubtitle::IsEntryUnicode(int i)
{
    return(GetAt(i).fUnicode);
}

#ifndef VMOD_PORTABLE
void CSimpleTextSubtitle::ConvertUnicode(int i, bool fUnicode)
{
    STSEntry& stse = GetAt(i);

    if(stse.fUnicode ^ fUnicode)
    {
        int CharSet = GetCharSet(i);

        stse.str = fUnicode
                   ? MBCSSSAToUnicode(stse.str, CharSet)
                   : UnicodeSSAToMBCS(stse.str, CharSet);

        stse.fUnicode = fUnicode;
    }
}

CStringA CSimpleTextSubtitle::GetStrA(int i, bool fSSA)
{
    return(WToA(GetStrWA(i, fSSA)));
}
#endif

CStringW CSimpleTextSubtitle::GetStrW(int i, bool fSSA)
{
    bool fUnicode = IsEntryUnicode(i);
    int CharSet = GetCharSet(i);

    CStringW str = GetAt(i).str;

    if(!fUnicode)
        str = MBCSSSAToUnicode(str, CharSet);

    if(!fSSA)
        str = RemoveSSATags(str, fUnicode, CharSet);

    return(str);
}

#ifndef VMOD_PORTABLE
CStringW CSimpleTextSubtitle::GetStrWA(int i, bool fSSA)
{
    bool fUnicode = IsEntryUnicode(i);
    int CharSet = GetCharSet(i);

    CStringW str = GetAt(i).str;

    if(fUnicode)
        str = UnicodeSSAToMBCS(str, CharSet);

    if(!fSSA)
        str = RemoveSSATags(str, fUnicode, CharSet);

    return(str);
}

void CSimpleTextSubtitle::SetStr(int i, CStringA str, bool fUnicode)
{
    SetStr(i, AToW(str), false);
}

void CSimpleTextSubtitle::SetStr(int i, CStringW str, bool fUnicode)
{
    STSEntry& stse = GetAt(i);

    str.Replace(L"\n", L"\\N");

    if(stse.fUnicode && !fUnicode) stse.str = MBCSSSAToUnicode(str, GetCharSet(i));
    else if(!stse.fUnicode && fUnicode) stse.str = UnicodeSSAToMBCS(str, GetCharSet(i));
    else stse.str = str;
}
#endif

static int comp1(const void* a, const void* b)
{
    int ret = ((STSEntry*)a)->start - ((STSEntry*)b)->start;
    if(ret == 0) ret = ((STSEntry*)a)->layer - ((STSEntry*)b)->layer;
    if(ret == 0) ret = ((STSEntry*)a)->readorder - ((STSEntry*)b)->readorder;
    return(ret);
}

static int comp2(const void* a, const void* b)
{
    return(((STSEntry*)a)->readorder - ((STSEntry*)b)->readorder);
}

void CSimpleTextSubtitle::Sort(bool fRestoreReadorder)
{
#ifndef VMOD_PORTABLE
    qsort(GetData(), GetCount(), sizeof(STSEntry), !fRestoreReadorder ? comp1 : comp2);
#else
    if(GetCount()>1)
        std::stable_sort(GetData(),GetData()+GetCount(),[=](const STSEntry& a,const STSEntry& b) {
            if(!fRestoreReadorder && a.start!=b.start) return a.start<b.start;
            if(!fRestoreReadorder && a.layer!=b.layer) return a.layer<b.layer;
            return a.readorder<b.readorder;
        });
#endif

    CreateSegments();
}

void CSimpleTextSubtitle::CreateSegments()
{
    m_segments.RemoveAll();

    int i, j;

    CAtlArray<int> breakpoints;
    if(GetCount() > 512) breakpoints.SetCount(0, (int)min(GetCount()*2, (size_t)INT_MAX));

    for(i = 0; i < GetCount(); i++)
    {
        STSEntry& stse = GetAt(i);
        breakpoints.Add(stse.start);
        breakpoints.Add(stse.end);
    }

    if(!breakpoints.IsEmpty())
        std::sort(breakpoints.GetData(), breakpoints.GetData() + breakpoints.GetCount());

    int* ptr = breakpoints.GetData(), prev = ptr ? *ptr : NULL;

    for(i = breakpoints.GetCount(); i > 0; i--, ptr++)
    {
        if(*ptr != prev)
        {
            m_segments.Add(STSSegment(prev, *ptr));
            prev = *ptr;
        }
    }

    // the segments an entry is seen in: from the first that starts at or after it (the segments are in order) to the last
    // that ends with it or before
    const int nseg = (int)m_segments.GetCount();
    auto first = [&](int start)
    {
        int lo = 0, hi = nseg;
        while(lo < hi)
        {
            const int mid = (lo + hi) >> 1;
            if(m_segments[mid].start < start) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    };
    // how many entries each holds, so that its list is made once, as long as it has to be. Entries past kMostPlaces are
    // not shown
    std::vector<int> count(nseg + 1, 0);
    std::vector<int> starts(GetCount());
    long long places = 0;
    int shown = 0;
    for(; shown < (int)GetCount(); shown++)
    {
        const STSEntry& stse = GetAt(shown);
        const int from = first(stse.start), to = max(from, first(stse.end)); // (every end is a border between two)
        if((places += to - from) > vsfm::kMostPlaces) break;
        starts[shown] = from;
        count[from]++;
        count[to]--;
    }
    for(i = 0, j = 0; i < nseg; i++)
    {
        j += count[i];
        if(j) m_segments[i].subs.SetCount(0, j); // (none yet: the first one makes room for j)
    }
    for(i = 0; i < shown; i++)
    {
        const STSEntry& stse = GetAt(i);
        for(j = starts[i]; j < nseg && m_segments[j].end <= stse.end; j++)
            m_segments[j].subs.Add(i);
    }

    OnChanged();
    /*
    for(i = 0, j = m_segments.GetCount(); i < j; i++)
    {
        STSSegment& stss = m_segments[i];

        TRACE(_T("%d - %d"), stss.start, stss.end);

        for(ptrdiff_t k = 0, l = stss.subs.GetCount(); k < l; k++)
        {
            TRACE(_T(", %d"), stss.subs[k]);
        }

        TRACE(_T("\n"));
    }
    */
}

#ifndef VMOD_PORTABLE
bool CSimpleTextSubtitle::Open(CString fn, int CharSet, CString name)
{
    Empty();

    CWebTextFile f;
    if(!f.Open(fn)) return(false);

    fn.Replace('\\', '/');
    if(name.IsEmpty())
    {
        name = fn.Left(fn.ReverseFind('.'));
        name = name.Mid(name.ReverseFind('/') + 1);
        int len = name.GetLength();
        int pos = name.ReverseFind('.') + 1;
        if ((len - pos) > 1)
            name = name.Mid(pos);
    }

    return(Open(&f, CharSet, name));
}

static int CountLines(CTextFile* f, ULONGLONG from, ULONGLONG to)
{
    int n = 0;
    CString s;
    f->Seek(from, 0);
    while(f->ReadString(s) && f->GetPosition() < to) n++;
    return(n);
}


bool CSimpleTextSubtitle::Open(CTextFile* f, int CharSet, CString name)
{
    Empty();

    struct Opening
    {
        bool& on;
        Opening(bool& b) : on(b) { on = true; }
        ~Opening() { on = false; }
    } opening(m_opening);

    ULONGLONG pos = f->GetPosition();

    for(ptrdiff_t i = 0; i < nOpenFuncts; i++)
    {
        bool opened = false;
        if(OpenFuncts[i].open == OpenSubStationAlpha && f->GetLength() > (1<<20))
            SetCount(0, (int)min(f->GetLength()/160, 65536ULL));
        try { opened = OpenFuncts[i].open(f, *this, CharSet); }
        catch(...) {} // a value missing where there must be one
        if(!opened /*|| !GetCount()*/)
        {
            if(GetCount() > 0)
            {
                int n = CountLines(f, pos, f->GetPosition());
                CString s;
                s.Format(_T("Syntax error at line %d!"), n + 1);
                // told as a warning, with no box to close first: the player goes on meanwhile
                OutputDebugString(_T("VSFilterMod: ") + s + _T("\n"));
                if(m_warning_callback) m_warning_callback(s);
                Empty();
                break;
            }

            f->Seek(pos, 0);
            Empty();
            continue;
        }

        m_name = name;
        m_exttype = OpenFuncts[i].type;
        m_mode = OpenFuncts[i].mode;
        m_encoding = f->GetEncoding();
        m_path = f->GetFilePath();

//		Sort();
        CreateSegments();
#ifdef _VSMOD // indexing
#ifdef INDEXING
        MakeIndex(0);
#endif
#endif
        CWebTextFile f2;
        if(f->IsMemory())
        {
            // Relative images in a memory script used to resolve beside
            // the temporary file. Retain the same directory.
            TCHAR dir[MAX_PATH];
            DWORD len = GetTempPath(MAX_PATH, dir);
            if(len && len < MAX_PATH) m_path = dir;
        }
        else if(f2.Open(f->GetFilePath() + _T(".style")))
        {
            try { OpenSubStationAlpha(&f2, *this, CharSet); }
            catch(...) {}
        }

        CreateDefaultStyle(CharSet);

        CString notice = ChangeUnknownStylesToDefault();
        notice += m_packNotice;
        m_packNotice.Empty();
        if(m_vmoeMajor > kVmoeMajor)
        {
            CString msg;
            msg.Format(_T("This script uses VmoeASS %d.%d, newer than this filter's %d.%d: some of it may look wrong. "),
                       m_vmoeMajor, m_vmoeMinor, kVmoeMajor, kVmoeMinor);
            notice = msg + notice;
        }
#ifdef _VSMOD
        // the script's own tags that are off for a mistake in their code
        if(m_made)
        {
            const std::vector<std::string> errors = m_made->Errors();
            for(size_t k = 0; k < errors.size(); k++) notice += CString(CA2W(errors[k].c_str(), CP_UTF8)) + _T(". ");
        }
#endif
        // told together to whoever opened the script (the DirectShow filter's tray icon), not in a message box for each
        // style, which held up playback (from Masaiki's fork of VSFilterMod, 576d3299)
        if(!notice.IsEmpty() && m_warning_callback) m_warning_callback(notice);

        if(m_dstScreenSize == CSize(0, 0)) m_dstScreenSize = CSize(384, 288);

        OnOpened();

        return(true);
    }

    return(false);
}

bool CSimpleTextSubtitle::Open(BYTE* data, int len, int CharSet, CString name)
{
    TCHAR path[_MAX_PATH];
    if(!GetTempPath(_MAX_PATH, path)) return(false);

    TCHAR fn[_MAX_PATH];
    if(!GetTempFileName(path, _T("vs"), 0, fn)) return(false);

    FILE* tmp = _tfopen(fn, _T("wb"));
    if(!tmp) return(false);

    int i = 0;
    for(; i <= (len - 1024); i += 1024) fwrite(&data[i], 1024, 1, tmp);
    if(len > i) fwrite(&data[i], len - i, 1, tmp);

    fclose(tmp);

    bool fRet = Open(fn, CharSet, name);

    _tremove(fn);

    return(fRet);
}

bool CSimpleTextSubtitle::SaveAs(CString fn, exttype et, double fps, CTextFile::enc e)
{
    if(fn.Mid(fn.ReverseFind('.') + 1).CompareNoCase(exttypestr[et]))
    {
        if(fn[fn.GetLength()-1] != '.') fn += _T(".");
        fn += exttypestr[et];
    }

    CTextFile f;
    if(!f.Save(fn, e))
        return(false);

    if(et == EXTSMI)
    {
        CString str;

        str += _T("<SAMI>\n<HEAD>\n");
        str += _T("<STYLE TYPE=\"text/css\">\n");
        str += _T("<!--\n");
        str += _T("P {margin-left: 16pt; margin-right: 16pt; margin-bottom: 16pt; margin-top: 16pt;\n");
        str += _T("   text-align: center; font-size: 18pt; font-family: arial; font-weight: bold; color: #f0f0f0;}\n");
        str += _T(".UNKNOWNCC {Name:Unknown; lang:en-US; SAMIType:CC;}\n");
        str += _T("-->\n");
        str += _T("</STYLE>\n");
        str += _T("</HEAD>\n");
        str += _T("\n");
        str += _T("<BODY>\n");

        f.WriteString(str);
    }
    else if(et == EXTSSA || et == EXTASS)
    {
        CString str;

        str  = _T("[Script Info]\n");
        str += (et == EXTSSA) ? _T("; This is a Sub Station Alpha v4 script.\n") : _T("; This is an Advanced Sub Station Alpha v4+ script.\n");
        str += _T("; For Sub Station Alpha info and downloads,\n");
        str += _T("; go to http://www.eswat.demon.co.uk/\n");
        str += _T("; or email kotus@eswat.demon.co.uk\n");
        str += _T("; \n");
        if(et == EXTASS)
        {
            str += _T("; Advanced Sub Station Alpha script format developed by #Anime-Fansubs@EfNET\n");
            str += _T("; http://www.anime-fansubs.org\n");
            str += _T("; \n");
            str += _T("; For additional info and downloads go to http://gabest.org/\n");
            str += _T("; or email gabest@freemail.hu\n");
            str += _T("; \n");
        }
        str += _T("; Note: This file was saved by Subresync.\n");
        str += _T("; \n");
        str += (et == EXTSSA) ? _T("ScriptType: v4.00\n") : _T("ScriptType: v4.00+\n");
        str += (m_collisions == 0) ? _T("Collisions: Normal\n") : _T("Collisions: Reverse\n");
        if(et == EXTASS && m_fScaledBAS) str += _T("ScaledBorderAndShadow: Yes\n");
        str += _T("PlayResX: %d\n");
        str += _T("PlayResY: %d\n");
        str += _T("Timer: 100.0000\n");
        str += _T("\n");
        str += (et == EXTSSA)
               ? _T("[V4 Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, TertiaryColour, BackColour, Bold, Italic, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, AlphaLevel, Encoding\n")
               : _T("[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n");

        CString str2;
        str2.Format(str, m_dstScreenSize.cx, m_dstScreenSize.cy);
        if(m_layoutRes.cx > 0 && m_layoutRes.cy > 0)
        {
            CString layout;
            layout.Format(_T("LayoutResX: %d\nLayoutResY: %d\n"), m_layoutRes.cx, m_layoutRes.cy);
            str2.Replace(_T("Timer: 100.0000\n"), layout + _T("Timer: 100.0000\n"));
        }
        f.WriteString(str2);

        str  = (et == EXTSSA)
               ? _T("Style: %s,%s,%d,&H%06x,&H%06x,&H%06x,&H%06x,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n")
               : _T("Style: %s,%s,%d,&H%08x,&H%08x,&H%08x,&H%08x,%d,%d,%d,%d,%d,%d,%d,%.2f,%d,%d,%d,%d,%d,%d,%d,%d\n");

        POSITION pos = m_styles.GetStartPosition();
        while(pos)
        {
            CString key;
            STSStyle* s;
            m_styles.GetNextAssoc(pos, key, s);

            if(et == EXTSSA)
            {
                CString str2;
                str2.Format(str, key,
                            s->fontName, (int)s->fontSize,
                            s->colors[0] & 0xffffff,
                            s->colors[1] & 0xffffff,
                            s->colors[2] & 0xffffff,
                            s->colors[3] & 0xffffff,
                            s->fontWeight > FW_NORMAL ? -1 : 0, s->fItalic ? -1 : 0,
                            s->borderStyle == 0 ? 1 : s->borderStyle == 1 ? 3 : 0,
                            (int)s->outlineWidthY, (int)s->shadowDepthY,
                            s->scrAlignment <= 3 ? s->scrAlignment : s->scrAlignment <= 6 ? ((s->scrAlignment - 3) | 8) : s->scrAlignment <= 9 ? ((s->scrAlignment - 6) | 4) : 2,
                            s->marginRect.left, s->marginRect.right, (s->marginRect.top + s->marginRect.bottom) / 2,
                            s->alpha[0],
                            s->charSet);
                f.WriteString(str2);
            }
            else
            {
                CString str2;
                str2.Format(str, key,
                            s->fontName, (int)s->fontSize,
                            (s->colors[0] & 0xffffff) | (s->alpha[0] << 24),
                            (s->colors[1] & 0xffffff) | (s->alpha[1] << 24),
                            (s->colors[2] & 0xffffff) | (s->alpha[2] << 24),
                            (s->colors[3] & 0xffffff) | (s->alpha[3] << 24),
                            s->fontWeight > FW_NORMAL ? -1 : 0,
                            s->fItalic ? -1 : 0, s->fUnderline ? -1 : 0, s->fStrikeOut ? -1 : 0,
                            (int)s->fontScaleX, (int)s->fontScaleY,
                            (int)s->fontSpacing, (float)s->fontAngleZ,
                            s->borderStyle == 0 ? 1 : s->borderStyle == 1 ? 3 : 0,
                            (int)s->outlineWidthY, (int)s->shadowDepthY,
                            s->scrAlignment,
                            s->marginRect.left, s->marginRect.right, (s->marginRect.top + s->marginRect.bottom) / 2,
                            s->charSet);
                f.WriteString(str2);
            }
        }

        if(GetCount() > 0)
        {
            str  = _T("\n");
            str += _T("[Events]\n");
            str += (et == EXTSSA)
                   ? _T("Format: Marked, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n")
                   : _T("Format: Layer, Start, End, Style, Actor, MarginL, MarginR, MarginV, Effect, Text\n");
            f.WriteString(str);
        }
    }

    CStringW fmt =
        et == EXTSRT ? L"%d\n%02d:%02d:%02d,%03d --> %02d:%02d:%02d,%03d\n%s\n\n" :
        et == EXTSUB ? L"{%d}{%d}%s\n" :
        et == EXTSMI ? L"<SYNC Start=%d><P Class=UNKNOWNCC>\n%s\n<SYNC Start=%d><P Class=UNKNOWNCC>&nbsp;\n" :
        et == EXTPSB ? L"{%d:%02d:%02d}{%d:%02d:%02d}%s\n" :
        et == EXTSSA ? L"Dialogue: Marked=0,%d:%02d:%02d.%02d,%d:%02d:%02d.%02d,%s,%s,%04d,%04d,%04d,%s,%s\n" :
        et == EXTASS ? L"Dialogue: %d,%d:%02d:%02d.%02d,%d:%02d:%02d.%02d,%s,%s,%04d,%04d,%04d,%s,%s\n" :
        L"";
//	Sort(true);

    for(ptrdiff_t i = 0, j = GetCount(), k = 0; i < j; i++)
    {
        STSEntry& stse = GetAt(i);

        int t1 = TranslateStart(i, fps);
        if(t1 < 0)
        {
            k++;
            continue;
        }

        int t2 = TranslateEnd(i, fps);

        int hh1 = (t1 / 60 / 60 / 1000);
        int mm1 = (t1 / 60 / 1000) % 60;
        int ss1 = (t1 / 1000) % 60;
        int ms1 = (t1) % 1000;
        int hh2 = (t2 / 60 / 60 / 1000);
        int mm2 = (t2 / 60 / 1000) % 60;
        int ss2 = (t2 / 1000) % 60;
        int ms2 = (t2) % 1000;

        CStringW str = f.IsUnicode()
                       ? GetStrW(i, et == EXTSSA || et == EXTASS)
                       : GetStrWA(i, et == EXTSSA || et == EXTASS);

        CStringW str2;

        if(et == EXTSRT)
        {
            str2.Format(fmt, i - k + 1, hh1, mm1, ss1, ms1, hh2, mm2, ss2, ms2, str);
        }
        else if(et == EXTSUB)
        {
            str.Replace('\n', '|');
            str2.Format(fmt, int(t1 * fps / 1000), int(t2 * fps / 1000), str);
        }
        else if(et == EXTSMI)
        {
            str.Replace(L"\n", L"<br>");
            str2.Format(fmt, t1, str, t2);
        }
        else if(et == EXTPSB)
        {
            str.Replace('\n', '|');
            str2.Format(fmt, hh1, mm1, ss1, hh2, mm2, ss2, str);
        }
        else if(et == EXTSSA)
        {
            str.Replace(L"\n", L"\\N");
            str2.Format(fmt,
                        hh1, mm1, ss1, ms1 / 10,
                        hh2, mm2, ss2, ms2 / 10,
                        TToW(stse.style), TToW(stse.actor),
                        stse.marginRect.left, stse.marginRect.right, (stse.marginRect.top + stse.marginRect.bottom) / 2,
                        TToW(stse.effect), str);
        }
        else if(et == EXTASS)
        {
            str.Replace(L"\n", L"\\N");
            str2.Format(fmt,
                        stse.layer,
                        hh1, mm1, ss1, ms1 / 10,
                        hh2, mm2, ss2, ms2 / 10,
                        TToW(stse.style), TToW(stse.actor),
                        stse.marginRect.left, stse.marginRect.right, (stse.marginRect.top + stse.marginRect.bottom) / 2,
                        TToW(stse.effect), str);
        }

        f.WriteString(str2);
    }

//	Sort();

    if(et == EXTSMI)
    {
        f.WriteString(_T("</BODY>\n</SAMI>\n"));
    }

    STSStyle* s;
    if(!m_fUsingAutoGeneratedDefaultStyle && m_styles.Lookup(_T("Default"), s) && et != EXTSSA && et != EXTASS)
    {
        CTextFile f;
        if(!f.Save(fn + _T(".style"), e))
            return(false);

        CString str, str2;

        str += _T("ScriptType: v4.00+\n");
        str += _T("PlayResX: %d\n");
        str += _T("PlayResY: %d\n");
        str += _T("\n");
        str += _T("[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n");
        str2.Format(str, m_dstScreenSize.cx, m_dstScreenSize.cy);
        f.WriteString(str2);

        str  = _T("Style: Default,%s,%d,&H%08x,&H%08x,&H%08x,&H%08x,%d,%d,%d,%d,%d,%d,%d,%.2f,%d,%d,%d,%d,%d,%d,%d,%d\n");
        str2.Format(str,
                    s->fontName, (int)s->fontSize,
                    (s->colors[0] & 0xffffff) | (s->alpha[0] << 24),
                    (s->colors[1] & 0xffffff) | (s->alpha[1] << 24),
                    (s->colors[2] & 0xffffff) | (s->alpha[2] << 24),
                    (s->colors[3] & 0xffffff) | (s->alpha[3] << 24),
                    s->fontWeight > FW_NORMAL ? -1 : 0,
                    s->fItalic ? -1 : 0, s->fUnderline ? -1 : 0, s->fStrikeOut ? -1 : 0,
                    (int)s->fontScaleX, (int)s->fontScaleY,
                    (int)s->fontSpacing, (float)s->fontAngleZ,
                    s->borderStyle == 0 ? 1 : s->borderStyle == 1 ? 3 : 0,
                    (int)s->outlineWidthY, (int)s->shadowDepthY,
                    s->scrAlignment,
                    s->marginRect.left, s->marginRect.right, (s->marginRect.top + s->marginRect.bottom) / 2,
                    s->charSet);
        f.WriteString(str2);
    }

    return(true);
}

////////////////////////////////////////////////////////////////////
#else
bool CSimpleTextSubtitle::Open(CTextFile* f, int CharSet, CString name)
{
    Empty();
    m_mode = TIME;
    m_name = name;
    m_exttype = EXTSSA;
    m_encoding = f->IsUnicode() ? CTextFile::UTF8 : CTextFile::ASCII;
    m_opening = true;
    struct End { bool& opening; ~End() { opening=false; } } end{m_opening};
    const size_t start=f->GetPosition();
    CStringW first;
    while(f->ReadString(first) && first.Trim().IsEmpty()) {}
    f->Seek(start,0);
    // Select the shared plain-text readers by their opening delimiter.
    // ASS remains the fallback for headers, comments and packed scripts.
    int a,b;
    if(swscanf(first,L"[%d][%d]",&a,&b)==2)
    {
        if(!OpenMPL2(f,*this,CharSet)) return false;
    }
    else if(first.GetLength() && first[0]=='{')
    {
        if(first.Find(':')>=0 && first.Find(':')<first.Find('}'))
        {
            if(!OpenOldSubRipper(f,*this,CharSet)) return false;
        }
        else
        {
            m_mode=FRAME;
            if(!OpenMicroDVD(f,*this,CharSet)) return false;
        }
    }
    else if(first.GetLength() && first[0]=='<')
    {
        if(!OpenSami(f,*this,CharSet)) return false;
    }
    else if(first.GetLength() && first[0]>='0' && first[0]<='9')
    {
        if(!OpenSubRipper(f,*this,CharSet)) return false;
    }
    else if(!OpenSubStationAlpha(f,*this,CharSet)) return false;
    CreateSegments();
    CreateDefaultStyle(CharSet);
    CString notice = ChangeUnknownStylesToDefault();
    notice += m_packNotice;
    if(m_made)
        for(const auto& msg : m_made->Errors()) notice += CA2T(msg.c_str()) + L". ";
    if(!notice.IsEmpty() && m_warning_callback) m_warning_callback(notice);
    if(m_dstScreenSize == CSize(0,0)) m_dstScreenSize = CSize(384,288);
    OnOpened();
    return true;
}
#endif

STSStyle::STSStyle()
{
    SetDefault();
}

#ifdef _VSMOD
STSStyle::STSStyle(STSStyle& s)
{
    SetDefault();
    mod_CopyStyleFrom(s);
}
#endif

void STSStyle::SetDefault()
{
    marginRect = CRect(20, 20, 20, 20);
    scrAlignment = 2;
    borderStyle = 0;
    outlineWidthX = outlineWidthY = 2;
    shadowDepthX = shadowDepthY = 3;
    colors[0] = 0x00ffffff;
    colors[1] = 0x0000ffff;
    colors[2] = 0x00000000;
    colors[3] = 0x00000000;
    alpha[0] = 0x00;
    alpha[1] = 0x00;
    alpha[2] = 0x00;
    alpha[3] = 0x80;
    charSet = DEFAULT_CHARSET;
    fontName = _T("Arial");
    fontSize = 18;
    fontScaleX = fontScaleY = 100;
    fontSpacing = 0;
    fontWeight = FW_BOLD;
    fItalic = false;
    fUnderline = false;
    fStrikeOut = false;
    fBlur = beReach = 0;
    fGaussianBlurX = fGaussianBlurY = 0;
    fontShiftX = fontShiftY = fontAngleZ = fontAngleX = fontAngleY = 0;
    relativeTo = 2;
#ifdef _VSMOD
    // patch m001. Vertical fontspacing
    mod_verticalSpace = 0;
    // vpatch v002. Horizontal fontspacing
    mod_horizontalSpace = 0;
    // patch m002. Z-coord
    mod_z = 0;
    // patch m003. random text points
    mod_rand.clear();
    // patch m004. gradient colors
    mod_grad.clear();
    // patch m007. symbol rotating
    mod_fontOrient = 0;
    mod_vert = 0;
    mod_emboldenX = mod_emboldenY = 0;
    // vpatch v001. Orthogonal 2D projection
    mod_ortho = false;
    // vpatch v003. blending mode
    mod_blendMode = BLEND_NORMAL;

#endif
}

bool STSStyle::operator == (STSStyle& s)
{
    return(marginRect == s.marginRect
           && scrAlignment == s.scrAlignment
           && borderStyle == s.borderStyle
           && outlineWidthX == s.outlineWidthX
           && outlineWidthY == s.outlineWidthY
           && shadowDepthX == s.shadowDepthX
           && shadowDepthY == s.shadowDepthY
           && *((int*)&colors[0]) == *((int*)&s.colors[0])
           && *((int*)&colors[1]) == *((int*)&s.colors[1])
           && *((int*)&colors[2]) == *((int*)&s.colors[2])
           && *((int*)&colors[3]) == *((int*)&s.colors[3])
           && alpha[0] == s.alpha[0]
           && alpha[1] == s.alpha[1]
           && alpha[2] == s.alpha[2]
           && alpha[3] == s.alpha[3]
           && fBlur == s.fBlur
           && beReach == s.beReach
           && fGaussianBlurX == s.fGaussianBlurX
           && fGaussianBlurY == s.fGaussianBlurY
           && relativeTo == s.relativeTo
#ifdef _VSMOD
           // patch m001. Vertical fontspacing
           && mod_verticalSpace == s.mod_verticalSpace
           // vpatch v002. Horizontal fontspacing
           && mod_horizontalSpace == s.mod_horizontalSpace
           // patch m002. Z-coord
           && mod_z == s.mod_z
           // patch m003. random text points
           && mod_rand == s.mod_rand
           // patch m004. gradient colors
           && mod_grad == s.mod_grad
           // patch m007. symbol rotating
           && mod_fontOrient == s.mod_fontOrient
           && mod_vert == s.mod_vert
           && mod_emboldenX == s.mod_emboldenX
           && mod_emboldenY == s.mod_emboldenY
           // patch m008. distort
           && mod_distort == s.mod_distort
           // patch m011. jitter
           && mod_jitter == s.mod_jitter
            // vpatch v001. Orthogonal 2D projection
           && mod_ortho == s.mod_ortho
            // vpatch v003. blending mode
           && mod_blendMode == s.mod_blendMode

#endif
           && IsFontStyleEqual(s));
}

bool STSStyle::IsFontStyleEqual(STSStyle& s)
{
    return(
              charSet == s.charSet
              && fontName == s.fontName
              && fontSize == s.fontSize
              && fontScaleX == s.fontScaleX
              && fontScaleY == s.fontScaleY
              && fontSpacing == s.fontSpacing
              && fontWeight == s.fontWeight
              && fItalic == s.fItalic
              && fUnderline == s.fUnderline
              && fStrikeOut == s.fStrikeOut
              && fontAngleZ == s.fontAngleZ
              && fontAngleX == s.fontAngleX
              && fontAngleY == s.fontAngleY
              // patch f001. fax fay patch (many instances at line)
              && fontShiftX == s.fontShiftX
              && fontShiftY == s.fontShiftY);
}

#ifdef _VSMOD
void STSStyle::mod_CopyStyleFrom(STSStyle& s)
{
    marginRect = s.marginRect;
    scrAlignment = s.scrAlignment;
    borderStyle = s.borderStyle;
    outlineWidthX = s.outlineWidthX;
    outlineWidthY = s.outlineWidthY;
    shadowDepthX = s.shadowDepthX;
    shadowDepthY = s.shadowDepthY;
    *((int*)&colors[0]) = *((int*)&s.colors[0]);
    *((int*)&colors[1]) = *((int*)&s.colors[1]);
    *((int*)&colors[2]) = *((int*)&s.colors[2]);
    *((int*)&colors[3]) = *((int*)&s.colors[3]);
    alpha[0] = s.alpha[0];
    alpha[1] = s.alpha[1];
    alpha[2] = s.alpha[2];
    alpha[3] = s.alpha[3];
    fBlur = s.fBlur;
    beReach = s.beReach;
    fGaussianBlurX = s.fGaussianBlurX;
    fGaussianBlurY = s.fGaussianBlurY;
    relativeTo = s.relativeTo;

    //patch m001. Vertical fontspacing
    mod_verticalSpace = s.mod_verticalSpace;
    // vpatch v002. Horizontal fontspacing
    mod_horizontalSpace = s.mod_horizontalSpace;
    //patch m002. Z-coord
    mod_z = s.mod_z;
    //patch m003. random text points
    mod_rand = s.mod_rand;
    //patch m004. gradient colors
    mod_grad = s.mod_grad;
    // patch m007. symbol rotating
    mod_fontOrient = s.mod_fontOrient;
    mod_vert = s.mod_vert;
    mod_emboldenX = s.mod_emboldenX;
    mod_emboldenY = s.mod_emboldenY;
    // patch m008. distort
    mod_distort = s.mod_distort;
    // patch m011. jitter
    mod_jitter = s.mod_jitter;
    // vpatch v001. Orthogonal 2D projection
    mod_ortho = s.mod_ortho;
    // vpatch v003. blending mode
    mod_blendMode = s.mod_blendMode;
    // font
    charSet = s.charSet;
    fontName = s.fontName;
    fontSize = s.fontSize;
    fontScaleX = s.fontScaleX;
    fontScaleY = s.fontScaleY;
    fontSpacing = s.fontSpacing;
    fontWeight = s.fontWeight;
    fItalic = s.fItalic;
    fUnderline = s.fUnderline;
    fStrikeOut = s.fStrikeOut;
    fontAngleZ = s.fontAngleZ;
    fontAngleX = s.fontAngleX;
    fontAngleY = s.fontAngleY;
    // patch f001. fax fay patch (many instances at line)
    fontShiftX = s.fontShiftX;
    fontShiftY = s.fontShiftY;
}

void STSStyle::operator = (STSStyle& s)
{
    mod_CopyStyleFrom(s);
}
#endif

#ifndef VMOD_PORTABLE
// The screen's pixels per inch, for font sizes in points. Asked for once: getting the screen DC takes longer than
// the rest of making a word's font, and the value stays the same while the program runs.
static int ScreenDpiY()
{
    static const int dpi = []
    {
        HDC hDC = GetDC(0);
        const int d = GetDeviceCaps(hDC, LOGPIXELSY);
        ReleaseDC(0, hDC);
        return d;
    }();
    return dpi;
}

void STSStyle::operator = (LOGFONT& lf)
{
    charSet = lf.lfCharSet;
    fontName = lf.lfFaceName;
    fontSize = -MulDiv(lf.lfHeight, 72, ScreenDpiY());
//	fontAngleZ = (float)(1.0*lf.lfEscapement/10);
    fontWeight = lf.lfWeight;
    fItalic = !!lf.lfItalic;
    fUnderline = !!lf.lfUnderline;
    fStrikeOut = !!lf.lfStrikeOut;
}

LOGFONTA& operator <<= (LOGFONTA& lfa, STSStyle& s)
{
    lfa.lfCharSet = s.charSet;
    strncpy_s(lfa.lfFaceName, LF_FACESIZE, CStringA(s.fontName), _TRUNCATE);
    lfa.lfHeight = -MulDiv((int)(s.fontSize + 0.5), ScreenDpiY(), 72);
    lfa.lfWeight = s.fontWeight;
    lfa.lfItalic = s.fItalic ? -1 : 0;
    lfa.lfUnderline = s.fUnderline ? -1 : 0;
    lfa.lfStrikeOut = s.fStrikeOut ? -1 : 0;
    return(lfa);
}

LOGFONTW& operator <<= (LOGFONTW& lfw, STSStyle& s)
{
    lfw.lfCharSet = s.charSet;
    wcsncpy_s(lfw.lfFaceName, LF_FACESIZE, CStringW(s.fontName), _TRUNCATE);
    lfw.lfHeight = -MulDiv((int)(s.fontSize + 0.5), ScreenDpiY(), 72);
    lfw.lfWeight = s.fontWeight;
    lfw.lfItalic = s.fItalic ? -1 : 0;
    lfw.lfUnderline = s.fUnderline ? -1 : 0;
    lfw.lfStrikeOut = s.fStrikeOut ? -1 : 0;
    return(lfw);
}

CString& operator <<= (CString& style, STSStyle& s)
{
    style.Format(_T("%d;%d;%d;%d;%d;%d;%f;%f;%f;%f;0x%06x;0x%06x;0x%06x;0x%06x;0x%02x;0x%02x;0x%02x;0x%02x;%d;%s;%f;%f;%f;%f;%d;%d;%d;%d;%f;%f;%f;%f;%f;%f;%d"),
                 s.marginRect.left, s.marginRect.right, s.marginRect.top, s.marginRect.bottom,
                 s.scrAlignment, s.borderStyle,
                 s.outlineWidthX, s.outlineWidthY, s.shadowDepthX, s.shadowDepthY,
                 s.colors[0], s.colors[1], s.colors[2], s.colors[3],
                 s.alpha[0], s.alpha[1], s.alpha[2], s.alpha[3],
                 s.charSet,
                 s.fontName, s.fontSize,
                 s.fontScaleX, s.fontScaleY,
                 s.fontSpacing, s.fontWeight,
                 (int)s.fItalic, (int)s.fUnderline, (int)s.fStrikeOut, s.fBlur, s.fGaussianBlurX, s.fGaussianBlurY,
                 s.fontAngleZ, s.fontAngleX, s.fontAngleY,
                 s.relativeTo);

    return(style);
}

STSStyle& operator <<= (STSStyle& s, CString& style)
{
    s.SetDefault();

    try
    {
        CStringW str = TToW(style);
        if(str.Find(';') >= 0)
        {
            s.marginRect.left = GetInt(str, ';');
            s.marginRect.right = GetInt(str, ';');
            s.marginRect.top = GetInt(str, ';');
            s.marginRect.bottom = GetInt(str, ';');
            s.scrAlignment = GetInt(str, ';');
            s.borderStyle = GetInt(str, ';');
            s.outlineWidthX = GetFloat(str, ';');
            s.outlineWidthY = GetFloat(str, ';');
            s.shadowDepthX = GetFloat(str, ';');
            s.shadowDepthY = GetFloat(str, ';');
            for(ptrdiff_t i = 0; i < 4; i++) s.colors[i] = (COLORREF)GetInt(str, ';');
            for(ptrdiff_t i = 0; i < 4; i++) s.alpha[i] = GetInt(str, ';');
            s.charSet = GetInt(str, ';');
            s.fontName = WToT(GetStr(str, ';'));
            s.fontSize = GetFloat(str, ';');
            s.fontScaleX = GetFloat(str, ';');
            s.fontScaleY = GetFloat(str, ';');
            s.fontSpacing = GetFloat(str, ';');
            s.fontWeight = GetInt(str, ';');
            s.fItalic = !!GetInt(str, ';');
            s.fUnderline = !!GetInt(str, ';');
            s.fStrikeOut = !!GetInt(str, ';');
            s.fBlur = GetFloat(str, ';');
            s.fGaussianBlurX = GetFloat(str, ';');
            s.fGaussianBlurY = GetFloat(str, ';');
            s.fontAngleZ = GetFloat(str, ';');
            s.fontAngleX = GetFloat(str, ';');
            s.fontAngleY = GetFloat(str, ';');
            s.relativeTo = GetInt(str, ';');
        }
    }
    catch(...)
    {
        s.SetDefault();
    }

    return(s);
}

static bool OpenRealText(CTextFile* file, CSimpleTextSubtitle& ret, int CharSet)
{
    wstring szFile;

    CStringW buff;
    while(file->ReadString(buff))
    {
        buff.Trim();
        if(buff.IsEmpty()) continue;

        szFile += CStringW(_T("\n")) + buff.GetBuffer();
    }

    CRealTextParser RealTextParser;
    if(!RealTextParser.ParseRealText(szFile))
        return false;

    CRealTextParser::Subtitles crRealText = RealTextParser.GetParsedSubtitles();

    for(map<pair<int, int>, wstring>::const_iterator i = crRealText.m_mapLines.begin();
        i != crRealText.m_mapLines.end();
        ++i)
    {
        ret.Add(
            SubRipper2SSA(i->second.c_str(), CharSet),
            file->IsUnicode(),
            i->first.first,
            i->first.second);
    }

//	std::wofstream wofsOut(L"c:/zzz.srt");
//	RealTextParser.OutputSRT(wofsOut);

    return(ret.GetCount() > 0);
}
#endif

#ifdef _VSMOD // patch m003. random text points
bool MOD_RANDOM::operator == (MOD_RANDOM& mr)
{
    return (X == mr.X
            && Y == mr.Y
            && Z == mr.Z
            && Seed == mr.Seed);
}

void MOD_RANDOM::clear()
{
    X = 0;
    Y = 0;
    Z = 0;
    Seed = 0;
}
#endif

#ifdef _VSMOD // patch m004. gradient colors
#include <png.h> // patch m010. png background

MOD_PNGIMAGE::MOD_PNGIMAGE()
{
    width = 0;
    height = 0;

    xoffset = 0;
    yoffset = 0;

    setTransform(0, 100, 100);
    vidx = vidy = 1;

    pointer = NULL;
    solid = clear = false;
}

// read embedded graphics: as far as the data goes, and no further (a picture that says it is longer is not loaded)
struct PngSource
{
    const BYTE* at;
    const BYTE* end;
};

static void png_default_read_edata(png_structp png_ptr, png_bytep data, png_size_t length)
{
    PngSource* src = (PngSource*)png_get_io_ptr(png_ptr);
    if(!src || length > (size_t)(src->end - src->at))
        png_error(png_ptr, "the picture ends early");
    memcpy(data, src->at, length);
    src->at += length;
}

bool MOD_PNGIMAGE::operator == (MOD_PNGIMAGE& png)
{
    return(filename == png.filename
           && xoffset == png.xoffset
           && yoffset == png.yoffset
           && angle == png.angle
           && xscale == png.xscale
           && yscale == png.yscale
           && vidx == png.vidx
           && vidy == png.vidy);
}

void MOD_PNGIMAGE::setTransform(double a, double sx, double sy)
{
    angle = (float)a;
    xscale = (float)sx;
    yscale = (float)sy;
    cosa = (float)cos(a * 3.14159265358979323846 / 180.0);
    sina = (float)sin(a * 3.14159265358979323846 / 180.0);
}

// reads the picture and lets go of png_ptr, whether the picture could be read or not
bool MOD_PNGIMAGE::processData(png_structp png_ptr, double room)
{
    png_uint_32 color_type;
    png_uint_32 bit_depth;

    png_infop info_ptr;

    /* initialize stuff */
    info_ptr = png_create_info_struct(png_ptr);
    if(!info_ptr)
    {
        png_destroy_read_struct(&png_ptr, NULL, NULL);
        return false;
    }

    // the rows read so far, let go of when the picture turns out to be broken
    png_bytep* volatile rows = NULL;
    volatile png_uint_32 nrows = 0;
    if(setjmp(png_jmpbuf(png_ptr)))
    {
        if(rows)
        {
            for(png_uint_32 y = 0; y < nrows; y++) free(rows[y]);
            free(rows);
        }
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return false;
    }

    png_set_sig_bytes(png_ptr, 8);

    png_read_info(png_ptr, info_ptr);

    const png_uint_32 w = png_get_image_width(png_ptr, info_ptr), h = png_get_image_height(png_ptr, info_ptr);
    color_type = png_get_color_type(png_ptr, info_ptr);
    bit_depth = png_get_bit_depth(png_ptr, info_ptr);
    if(w == 0 || h == 0 || (double)w * h > vsfm::kMostPicture) png_error(png_ptr, "the picture is too big");

    // palette
    if(color_type == PNG_COLOR_TYPE_PALETTE)
        png_set_palette_to_rgb(png_ptr);

    // expand to 8 bits
    if(color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
        png_set_expand_gray_1_2_4_to_8(png_ptr);

    if(png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS))
        png_set_tRNS_to_alpha(png_ptr);

    // Strip 16 bit depth files to 8 bit depth
    if(bit_depth == 16)
        png_set_strip_16(png_ptr);

    // ARGB -> RGBA
//	if (color_type == PNG_COLOR_TYPE_RGB_ALPHA)
//        png_set_swap_alpha(png_ptr);

    // grayscale -> RGB
    if(color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png_ptr);

    png_set_interlace_handling(png_ptr);
    png_read_update_info(png_ptr, info_ptr);

    /* read file */
    const png_size_t rowbytes = png_get_rowbytes(png_ptr, info_ptr);
    if(rowbytes < w || (double)rowbytes * h > room) png_error(png_ptr, "no room for the picture");
    rows = (png_bytep*)calloc(h, sizeof(png_bytep));
    if(!rows) png_error(png_ptr, "no room for the picture");
    nrows = h;
    for(png_uint_32 y = 0; y < h; y++)
        if(!(rows[y] = (png_byte*)malloc(rowbytes))) png_error(png_ptr, "no room for the picture");

    png_read_image(png_ptr, rows);
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);

    width = (int)w;
    height = (int)h;
    bpp = (int)(rowbytes / w);
    pointer = rows;
    int least = 255, most = bpp == 4 ? 0 : 255;
    if(bpp == 4)
        for(int y = 0; y < height && (least == 255 || most == 0); y++)
            for(int x = 0; x < width; x++)
            {
                const int a = rows[y][4 * x + 3];
                least = min(least, a);
                most = max(most, a);
            }
    solid = least == 255;
    clear = most == 0;
    return true;
}

#if !defined(VMOD_PORTABLE) || defined(VMOD_CSRI)
bool MOD_PNGIMAGE::initImage(CString m_fn, double room)
{
    if((m_fn == filename) && (pointer != NULL)) return true; // already loaded

    char header[8];	// 8 is the maximum size that can be check
    png_structp png_ptr;

    filename = m_fn;

#ifndef VMOD_PORTABLE
    FILE *fp = _wfopen(CT2WEX<>(m_fn, CP_THREAD_ACP), L"rb");
#elif defined(_WIN32)
    FILE *fp = _wfopen(m_fn, L"rb");
#else
    const auto path = vsfm::Utf8String(m_fn, m_fn.GetLength());
    struct stat st;
    if(stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
    FILE *fp = fopen(path.c_str(), "rb");
#endif
    bool retVal = false;
    do
    {
        if (!fp) // File could not be opened for reading
            break;

        if (fread(header, 1, 8, fp) != 8 || png_sig_cmp((png_bytep)header, 0, 8)) // File is not recognized as a PNG file
            break;

        png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
        if (!png_ptr) // png_create_read_struct failed
            break;

        png_init_io(png_ptr, fp);
        retVal = processData(png_ptr, room);
    } while (false);
    if (fp)
        fclose(fp);
    return retVal;
}
#endif

bool MOD_PNGIMAGE::initImage(const BYTE* data, size_t len, CString m_fn, double room)
{
    if((m_fn == filename) && (pointer != NULL)) return true; // already loaded
    if(data == NULL || len < 8) return false; // not loaded

    png_structp png_ptr;

    filename = m_fn;

    if(png_sig_cmp((png_bytep)data, 0, 8)) return false;  // File is not recognized as a PNG file

    png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if(!png_ptr) return false;  // png_create_read_struct failed

    PngSource src = {data + 8, data + len};
    png_set_read_fn(png_ptr, &src, &png_default_read_edata);
    return processData(png_ptr, room);
}

void MOD_PNGIMAGE::freeImage()
{
    if(pointer == NULL) return;
    for(int y = 0; y < height; y++) free(pointer[y]);
    free(pointer);
    pointer = NULL;
}

MOD_GRADIENT::MOD_GRADIENT()
{
    clear();
}

bool MOD_GRADIENT::operator == (MOD_GRADIENT& mg)
{
    return (color[0][0] == mg.color[0][0] // T.T
            && color[1][0] == mg.color[1][0]
            && color[2][0] == mg.color[2][0]
            && color[3][0] == mg.color[3][0]
            && color[0][1] == mg.color[0][1]
            && color[1][1] == mg.color[1][1]
            && color[2][1] == mg.color[2][1]
            && color[3][1] == mg.color[3][1]
            && color[0][2] == mg.color[0][2]
            && color[1][2] == mg.color[1][2]
            && color[2][2] == mg.color[2][2]
            && color[3][2] == mg.color[3][2]
            && color[0][3] == mg.color[0][3]
            && color[1][3] == mg.color[1][3]
            && color[2][3] == mg.color[2][3]
            && color[3][3] == mg.color[3][3]
            && alpha[0][0] == mg.alpha[0][0]
            && alpha[1][0] == mg.alpha[1][0]
            && alpha[2][0] == mg.alpha[2][0]
            && alpha[3][0] == mg.alpha[3][0]
            && alpha[0][1] == mg.alpha[0][1]
            && alpha[1][1] == mg.alpha[1][1]
            && alpha[2][1] == mg.alpha[2][1]
            && alpha[3][1] == mg.alpha[3][1]
            && alpha[0][2] == mg.alpha[0][2]
            && alpha[1][2] == mg.alpha[1][2]
            && alpha[2][2] == mg.alpha[2][2]
            && alpha[3][2] == mg.alpha[3][2]
            && alpha[0][3] == mg.alpha[0][3]
            && alpha[1][3] == mg.alpha[1][3]
            && alpha[2][3] == mg.alpha[2][3]
            && alpha[3][3] == mg.alpha[3][3]
            && mode[0] == mg.mode[0]
            && mode[1] == mg.mode[1]
            && mode[2] == mg.mode[2]
            && mode[3] == mg.mode[3]
            && b_images[0] == mg.b_images[0]
            && b_images[1] == mg.b_images[1]
            && b_images[2] == mg.b_images[2]
            && b_images[3] == mg.b_images[3]
            && noise[0] == mg.noise[0]
            && noise[1] == mg.noise[1]
            && noise[2] == mg.noise[2]
            && noise[3] == mg.noise[3]
            && glass == mg.glass
            && glassHi == mg.glassHi
            && glassBevel == mg.glassBevel && glassBody == mg.glassBody && glassAngle == mg.glassAngle
            && !memcmp(hdr, mg.hdr, sizeof(hdr)) && !memcmp(vhdr, mg.vhdr, sizeof(vhdr))
            && bloomR == mg.bloomR && bloomK == mg.bloomK && bloomFall == mg.bloomFall && bloomLv == mg.bloomLv
            && raysL == mg.raysL && raysK == mg.raysK && raysEdge == mg.raysEdge && raysX == mg.raysX && raysY == mg.raysY
            && raysPt == mg.raysPt && dither == mg.dither
            && (borders == mg.borders || (borders && mg.borders && *borders == *mg.borders))
            && (!borders || borderAlpha == mg.borderAlpha)
            && (made == mg.made || (made && mg.made && made->from == mg.made->from && made->uses == mg.made->uses))
            && maskOn == mg.maskOn && (!maskOn || (mask == mg.mask && maskLo == mg.maskLo && maskHi == mg.maskHi
                    && maskGamma == mg.maskGamma && maskChan == mg.maskChan && matteName == mg.matteName
                    && matteChan == mg.matteChan && matteCard == mg.matteCard)));
}

MOD_NOISE::MOD_NOISE()
{
    scale = 48;
    speed = 0.5f;
    warp = 0;
    contrast = 1;
    stretch = 100;
    offset = 0;
    z = 0;
    octaves = 3;
    seed = 0;
    screen = 0;
    type = 0;
    nstops = 2;
    stops[0] = 0xFF000000;
    stops[1] = 0xFFFFFFFF;
    for(int k = 2; k < 8; k++) stops[k] = 0;
    setAngle(0);
}

void MOD_NOISE::setAngle(double a)
{
    angle = (float)a;
    cosa = (float)cos(a * 3.14159265358979323846 / 180.0);
    sina = (float)sin(a * 3.14159265358979323846 / 180.0);
}

bool MOD_NOISE::operator == (MOD_NOISE& n)
{
    if(!(scale == n.scale && speed == n.speed && warp == n.warp && contrast == n.contrast && angle == n.angle
            && stretch == n.stretch && offset == n.offset && z == n.z && octaves == n.octaves && seed == n.seed
            && screen == n.screen && type == n.type && nstops == n.nstops))
        return false;
    for(int k = 0; k < nstops; k++)
        if(stops[k] != n.stops[k]) return false;
    return true;
}

// ---- sampling shared by \Nimg and \Nnoise
#include "NoiseShared.h"

// colour stops, evenly spaced over 0..1 (clamped); 0xAARRGGBB with AA = opacity
static DWORD stopColor(const MOD_NOISE& n, double t)
{
    if(n.nstops <= 1) return n.nstops ? n.stops[0] : 0xFFFFFFFF;
    if(t < 0) t = 0; else if(t > 1) t = 1;
    const double k = t * (n.nstops - 1);
    int k0 = (int)k; if(k0 > n.nstops - 2) k0 = n.nstops - 2;
    const DWORD w = (DWORD)((k - k0) * 256), iw = 256 - w;
    const DWORD a = n.stops[k0], b = n.stops[k0 + 1];
    const DWORD rb = (((a & 0x00FF00FF) * iw + (b & 0x00FF00FF) * w) >> 8) & 0x00FF00FF;
    const DWORD ag = ((((a >> 8) & 0x00FF00FF) * iw + ((b >> 8) & 0x00FF00FF) * w) >> 8) & 0x00FF00FF;
    return rb | ag << 8;
}

static double fbm3(double x, double y, double z, int octaves)
{
    double sum = 0, amp = 1, norm = 0;
    for(int o = 0; o < octaves; o++)
    {
        sum += amp * pnoise3(x, y, z);
        norm += amp;
        x = x * 2.03 + 17.1; y = y * 2.03 + 3.7; z = z * 1.6 + 5.3;
        amp *= 0.5;
    }
    return sum / norm;
}

// bilinear, wrapping in both directions; rows are stored bottom-up
// seam: at the seam of a repeated image its first column and its last row stand alone; else they are mixed with those on the
// other side
static void sampleWrap(const MOD_PNGIMAGE& im, double u, double v, bool seam, DWORD ch[4])
{
    const int W = im.width, H = im.height, bpp = im.bpp;
    const double flx = floor(u), fly = floor(v);
    const int wx = (int)((u - flx) * 256), wy = (int)((v - fly) * 256);
    int x0 = (int)fmod(flx, (double)W); if(x0 < 0) x0 += W;
    int y0 = (int)fmod(fly, (double)H); if(y0 < 0) y0 += H;
    if(x0 < 0 || x0 >= W) x0 = 0; // u or v is no number
    if(y0 < 0 || y0 >= H) y0 = 0;
    const int x1 = x0 + 1 < W ? x0 + 1 : 0;
    const int y1 = y0 + 1 < H ? y0 + 1 : seam ? y0 : 0;
    if(seam && wx && !x1) x0 = 0;
    const BYTE* r0 = im.pointer[H - 1 - y0];
    const BYTE* r1 = im.pointer[H - 1 - y1];
    const BYTE* p00 = r0 + x0 * bpp; const BYTE* p01 = r0 + x1 * bpp;
    const BYTE* p10 = r1 + x0 * bpp; const BYTE* p11 = r1 + x1 * bpp;
    ch[3] = 0xFF;
    const int nch = bpp == 4 ? 4 : 3;
    for(int c = 0; c < nch; c++)
    {
        const DWORD top = p00[c] * (256 - wx) + p01[c] * wx;
        const DWORD bot = p10[c] * (256 - wx) + p11[c] * wx;
        ch[c] = (top * (256 - wy) + bot * wy) >> 16;
    }
}

// value of a noise field at (dx, dy) from its centre, about 0..1; dz moves along time (decorrelated copies)
static double noiseField(const MOD_NOISE& n, double dx, double dy, double dz)
{
    const double st = fabs(n.stretch) > 0.01 ? n.stretch / 100.0 : 0.0001;
    const double px = (dx * n.cosa + dy * n.sina) / st - n.offset;
    const double py = -dx * n.sina + dy * n.cosa;
    const double sc = n.scale > 0.5 ? n.scale : 0.5;
    if(n.type == 2)
    {
        // stripe across the turned x axis; warp wobbles its edge, speed slides it
        double pos = px / sc - n.z;
        if(n.warp != 0)
            pos += n.warp * 0.35 * fbm3(px / (sc * 3) + n.seed * 1.37, py / (sc * 3) + n.seed * 0.71, n.z * 0.5 + dz, 2);
        return pos + 0.5;
    }
    double x = px / sc + n.seed * 17.137, y = py / sc + n.seed * 7.913;
    const double z = n.z + n.seed * 3.271 + dz;
    if(n.warp != 0)
    {
        const double qx = fbm3(x + 1.7, y + 9.2, z, 2);
        const double qy = fbm3(x + 8.3, y + 2.8, z + 1.9, 2);
        x += n.warp * qx;
        y += n.warp * qy;
    }
    const double f = fbm3(x, y, z, n.octaves);
    return n.type == 1 ? 1 - fabs(f) * 2.4 : f * 0.9 + 0.5;
}

// (from Masaiki's VSFilterMod, 3189c701)
void MOD_GRADIENT::begin(int i, DWORD plain, BYTE level)
{
    if(mode[i] == 1) return;
    mode[i] = 1;
    for(int j = 0; j < 4; j++)
    {
        color[i][j] = revcolor(plain);
        alpha[i][j] = level;
        vhdr[i][j] = 0;
    }
}

// whether a fill has this one transparency (0: opaque, 255: not to be seen) all over; plain: that of its plain colour. (from
// Masaiki's VSFilterMod, 3189c701 and 35318367)
bool MOD_GRADIENT::allAt(int fill, DWORD plain, BYTE level) const
{
    if(mode[fill] == 1)
    {
        const BYTE* a = alpha[fill];
        return a[0] == level && a[1] == level && a[2] == level && a[3] == level;
    }
    if(mode[fill] == 2 && b_images[fill].pointer)
    {
        if(plain >= 255 || b_images[fill].clear) return level == 255;
        return b_images[fill].solid && plain == level;
    }
    return plain == level;
}

bool MOD_GRADIENT::isMade(int fill) const
{
    for(size_t k = 0; made && k < made->uses.size(); k++)
        if(made->uses[k].tag->on == vsfm::made::Tag::Fill && made->uses[k].tag->fill == fill) return true;
    return false;
}

bool MOD_GRADIENT::wantsFace() const
{
    for(int i = 0; i < 4; i++)
        if(mode[i] == 3 && noise[i].screen == 2) return true;
    if(maskOn == 1 && mask.screen == 2) return true;
    for(size_t k = 0; made && k < made->uses.size(); k++)
        if(made->uses[k].tag->OnLetters()) return true;
    return false;
}

bool MOD_GRADIENT::madeHoles() const
{
    for(size_t k = 0; made && k < made->uses.size(); k++)
    {
        const vsfm::made::Tag& t = *made->uses[k].tag;
        const vsfm::made::Program* const p = t.on == vsfm::made::Tag::Fill && t.fill == 0 ? t.Code(t.passes.size()) : NULL;
        if(p && !p->opaque) return true;
    }
    return false;
}

void MOD_GRADIENT::clear()
{
    made.reset();
    memset(sizes, 0, sizeof(sizes));
    borders.reset();
    borderAlpha = 0;
    memset(&color, 0, sizeof(color));
    memset(&colors, 0, sizeof(colors));
    memset(&alpha, 0, sizeof(alpha));
    memset(&alphas, 0, sizeof(alphas));
    memset(&mode, 0, sizeof(mode));
    colors[0] = 0x00ffffff;
    colors[1] = 0x0000ffff;
    alphas[3] = 0x80;
    width = 0;
    height = 0;
    inkHeight = 0;
    xoffset = 0;
    yoffset = 0;
    subpixx = 0;
    subpixy = 0;
    fadalpha = 0xFF;
    clipDiff = 0;
    scrLeft = 0;
    scrBottom = 0;
    midX = midY = 0;
    glass = 40;
    glassHi = 0.5f;
    glassBevel = 0;
    glassBody = 0;
    glassAngle = 50;
    for(int i = 0; i < 4; i++)
    {
        hdr[i] = 1;
        for(int j = 0; j < 4; j++) vhdr[i][j] = 0;
    }
    bloomR = 2.5f;
    bloomK = 1.6f;
    bloomFall = 1.0f;
    bloomLv = 5;
    raysL = 0.5f;
    raysK = 0;
    raysEdge = 2;
    raysX = raysY = 0;
    raysPt = 0;
    mask = MOD_NOISE();
    mask.scale = 60;
    mask.speed = 0.6f;
    mask.warp = 0.8f;
    mask.screen = 1;
    maskLo = 0.3f;
    maskHi = 0.7f;
    maskGamma = 1;
    maskChan = 0;
    maskOn = 0;
    matteName = 0;
    matteChan = 0;
    matteCard = false;
    matteBits = NULL;
    matteW = matteH = 0;
    matteDepth = NULL;
    matteUnder = false;
    matteOwn = NULL;
    matteFrom[0] = matteFrom[1] = 0;
    dither = 0;
    face = NULL;
}

#include <math.h>
// A fill's plain colour as the surface has it: red and blue the other way round, and the fill's opacity under the
// line's fade, as a fill that has no gradient beside it gets it (CLine::PaintBody and its fellows)
static DWORD PlainFill(COLORREF colour, DWORD alpha, int fade)
{
    DWORD a = alpha & 0xff;
    if(fade > 0) a += MulDiv(fade, 0xff - a, 0xff);
    return (DWORD)revcolor(colour & 0xffffff) | (0xff - (a < 0xff ? a : 0xff)) << 24;
}

// a span of one noise colour, as getmixcolor would give its pixels (HasAVX2 has to be asked before). What has no
// coverage is not written
void MOD_GRADIENT::noiseRow(int tx, int ty, int i, int count, const BYTE* coverage, DWORD* out)
{
    const MOD_NOISE& n = noise[i];
    vsfm::NoiseSpan span = { 0, 0, n.cosa, n.sina, n.stretch, n.offset, n.scale, (double)n.seed, n.z, n.warp, n.contrast, n.octaves, n.type };
    basecoords(tx + xoffset, ty, n.screen, span.u, span.v);
    double t[256];
    int r = 0;
    while(count - r >= 4)
    {
        const int part = min(count - r, 256) & ~3;
        const double u = span.u;
        span.u = u + r;
        vsfm::NoiseLevels(span, part, coverage + 2 * r, t, true);
        span.u = u;
#if defined(_M_X64) && !defined(VMOD_SIMDE)
        if(n.nstops >= 2 && n.nstops <= 8)
        {
            vsfm::NoiseColours(t,part,coverage+2*r,n.stops,n.nstops-1,255-(alphas[i]&255),255-fadalpha,out+r);
            r += part;
            continue;
        }
#endif
        for(int j = 0; j < part; j++)
        {
            const BYTE* a = coverage + 2 * (r + (j & ~3));
            if(!(a[0] | a[2] | a[4] | a[6])) { j |= 3; continue; }
            const DWORD c = stopColor(n, t[j]);
            out[r + j] = div_255_fast(div_255_fast((c >> 24) * (0xff - (alphas[i] & 0xff))) * (0xff - fadalpha)) << 24 | (c & 0x00ffffff);
        }
        r += part;
    }
    for(; r < count; r++)
        if(coverage[2 * r]) out[r] = getmixcolor(tx + r, ty, i);
}

// the same for a gradient that packedGradient allows
void MOD_GRADIENT::gradientRow(int tx, int ty, int i, int count, const BYTE* coverage, DWORD* out)
{
    vsfm::GradientSpan span = { (double)ty / height, 0, width };
    span.fade = fadalpha;
    for(int k = 0; k < 4; k++)
    {
        for(int j = 0; j < 3; j++) span.corner[j][k] = (color[i][k] >> (8 * j)) & 255;
        span.corner[3][k] = alpha[i][k];
    }
    BYTE redo[64];
    int r = 0;
    while(count - r >= 4)
    {
        const int part = min(count - r, 256) & ~3;
        span.begin = tx + xoffset + r;
        vsfm::GradientColours(span, part, coverage + 2 * r, (unsigned*)out + r, redo);
        for(int j = 0; j < part; j++)
            if((redo[j / 4] >> (j & 3) & 1) && coverage[2 * (r + j)]) out[r + j] = getmixcolor(tx + r + j, ty, i);
        r += part;
    }
    for(; r < count; r++)
        if(coverage[2 * r]) out[r] = getmixcolor(tx + r, ty, i);
}

// a gradient's channel between its four corners, x from the left and y from the bottom. Corners that are the same stay what
// they are. (from Masaiki's VSFilterMod, 3189c701)
#pragma float_control(precise, on, push)
static __declspec(noinline) DWORD CornerMix(int tl, int tr, int bl, int br, double x, double y)
{
    const double top = tl + (tr - tl) * x, bottom = bl + (br - bl) * x;
    return (DWORD)(bottom + (top - bottom) * y) & 0xff;
}
#pragma float_control(pop)

DWORD MOD_GRADIENT::getmixcolor(int tx, int ty, int i) // too slow T.T
{
    DWORD colorb = 0;
    tx += xoffset;
    // gradient
    if(mode[i] == 1)
    {
        double x = (double)tx / (double)width;
        double y = (double)ty / (double)height;
        for(int j = 0; j < 3; j++)
            colorb |= CornerMix(color[i][0] >> (8 * j) & 0xff, color[i][1] >> (8 * j) & 0xff,
                                color[i][2] >> (8 * j) & 0xff, color[i][3] >> (8 * j) & 0xff, x, y) << (8 * j);
        const DWORD al = CornerMix(alpha[i][0], alpha[i][1], alpha[i][2], alpha[i][3], x, y);
        return colorb | Of255((0xff - al) * (0xff - fadalpha)) << 24;
    }
    // png background
    if(mode[i] == 2)
    {
        const MOD_PNGIMAGE& im = b_images[i];
        if(im.width <= 0 || im.height <= 0 || !im.pointer)
            return PlainFill(colors[i], alphas[i], fadalpha);
        // from the bottom left corner of the glyph's bitmap, and with the glyph between two pixels. Rows count up here and
        // the parts of a pixel down. A picture at rest lies on whole pixels and stays sharp
        double u = tx - subpixx / 8.0, v = ty + clipDiff + subpixy / 8.0, cx = width / 2.0, cy;
        const bool turned = im.angle != 0 || im.xscale != 100 || im.yscale != 100 || im.vidx != 1 || im.vidy != 1;
        if(turned)
        {
            const double vx = im.vidx > 0 ? im.vidx : 1, vy = im.vidy > 0 ? im.vidy : 1;
            // in script pixels, from the centres of the frame's, and laid from the bottom left corner that the glyph's
            // bitmap would have at the script's own size: its margin is whole pixels at any size
            const double h = vy == 1 ? height : (((int)(inkHeight / vy) + 14) >> 3) + 1;
            u = (u + 0.5) / vx - 0.5;
            v = h - 0.5 - (height - 0.5 - v) / vy;
            cx /= vx;
            cy = h / 2;
            const double dx = u - cx, dy = v - cy;
            const double sx = fabs(im.xscale) > 0.01 ? im.xscale / 100.0 : 0.0001;
            const double sy = fabs(im.yscale) > 0.01 ? im.yscale / 100.0 : 0.0001;
            u = (dx * im.cosa + dy * im.sina) / sx + cx;
            v = (-dx * im.sina + dy * im.cosa) / sy + cy;
        }
        DWORD ch[4];
        // (one pixel for one, a seam is as in Masaiki's VSFilterMod, 35318367)
        sampleWrap(im, u + im.xoffset, v + im.yoffset, !turned, ch);
        // (by the opacity of the fill the picture is on, wherever in the line it was set. From Masaiki's fork of
        // VSFilterMod, d7e24cb6)
        const DWORD al = Of255(ch[3] * (PlainFill(0, alphas[i], fadalpha) >> 24));
        return al << 24 | ch[0] << 16 | ch[1] << 8 | ch[2];
    }
    // procedural fill
    if(mode[i] == 3)
    {
        const MOD_NOISE& n = noise[i];
        double u, v;
        basecoords(tx, ty, n.screen, u, v);
        double t = noiseField(n, u, v, 0);
        t = (t - 0.5) * n.contrast + 0.5;
        const DWORD c = stopColor(n, t);
        const DWORD al = div_255_fast(div_255_fast((c >> 24) * (0xff - (alphas[i] & 0xff))) * (0xff - fadalpha));
        return al << 24 | (c & 0x00FFFFFF);
    }
    // usual color: the other fill of the two (the letters sung or those to come) has a gradient, an image or noise
    return PlainFill(colors[i], alphas[i], fadalpha);
}

// the same for \dither, in floats: what a colour has between two levels is not lost. An image is read as above
void MOD_GRADIENT::mixfine(int tx, int ty, int i, float c[4])
{
    if(mode[i] == 1)
    {
        const double x = (double)(tx + xoffset) / (double)width, y = (double)ty / (double)height;
        const double part[4] = { (1 - x) * y, x * y, (1 - y) * (1 - x), x * (1 - y) };
        double v[4] = { 0, 0, 0, 0 };
        for(int k = 0; k < 4; k++)
        {
            for(int j = 0; j < 3; j++) v[j] += ((color[i][k] >> (8 * j)) & 0xff) * part[k];
            v[3] += (0xff - alpha[i][k]) * part[k];
        }
        v[3] *= (0xff - fadalpha) / 255.0;
        for(int j = 0; j < 4; j++) c[j] = (float)(v[j] < 0 ? 0 : v[j] < 255 ? v[j] : 255);
        return;
    }
    if(mode[i] == 3 && noise[i].nstops > 1)
    {
        const MOD_NOISE& n = noise[i];
        double u, v;
        basecoords(tx + xoffset, ty, n.screen, u, v);
        double t = (noiseField(n, u, v, 0) - 0.5) * n.contrast + 0.5;
        t = (t > 0 ? t < 1 ? t : 1 : 0) * (n.nstops - 1);
        const int k = (int)t < n.nstops - 2 ? (int)t : n.nstops - 2;
        for(int j = 0; j < 4; j++)
        {
            const int a = (n.stops[k] >> (8 * j)) & 0xff, b = (n.stops[k + 1] >> (8 * j)) & 0xff;
            c[j] = (float)(a + (b - a) * (t - k));
        }
        c[3] *= (0xff - (alphas[i] & 0xff)) * (0xff - fadalpha) / 65025.0f;
        return;
    }
    const DWORD p = getmixcolor(tx, ty, i);
    for(int j = 0; j < 4; j++) c[j] = (float)((p >> (8 * j)) & 0xff);
}

// \mask: a matte through levels (black point, white point, gamma) scales the opacity. The matte is the layer of a
// group, read at this pixel of the frame (maskOn 2), or a noise field of the tag's own (maskOn 1, the form with
// numbers alone). With matteChan 5, or maskChan 1, the red, green and blue channels are each scaled by a value of
// their own instead (exact for add and screen layers)
bool MOD_GRADIENT::matte(int tx, int ty, double t[3])
{
    if(maskOn == 2) return groupMatte(scrLeft + tx + xoffset, scrBottom - (ty + clipDiff), t);
    double u, v;
    basecoords(tx + xoffset, ty, mask.screen, u, v);
    if(maskChan == 0)
    {
        t[0] = maskLevel(noiseField(mask, u, v, 0));
        return false;
    }
    for(int k = 0; k < 3; k++) t[k] = maskLevel(noiseField(mask, u, v, 13.7 * (k + 1)));
    return true;
}

double MOD_GRADIENT::maskLevel(double t) const
{
    const double span = fabs(maskHi - maskLo) < 0.0001 ? (maskHi >= maskLo ? 0.0001 : -0.0001) : maskHi - maskLo;
    const double gam = maskGamma > 0.01 ? 1.0 / maskGamma : 100.0;
    t = (t - maskLo) / span;
    return t <= 0 ? 0 : t >= 1 ? 1 : gam == 1 ? t : pow(t, gam);
}

bool MOD_GRADIENT::groupMatte(int sx, int sy, double t[3]) const
{
    if(matteChan > 5)
    {
        t[0] = depthMatte(sx, sy);
        return false;
    }
    // a layer holds its colours times its coverage, with what it lets through above them; outside it, and
    // where no group has the name now, the matte is clear
    double ch[4];
    if(matteCard && matteOwn) cardMatte(sx, sy, ch);
    else
    {
        const DWORD g = matteBits && sx >= 0 && sy >= 0 && sx < matteW && sy < matteH ? matteBits[(size_t)sy * matteW + sx] : 0xFF000000;
        for(int k = 0; k < 3; k++) ch[k] = ((g >> (16 - 8 * k)) & 0xFF) / 255.0;
        ch[3] = (255 - (g >> 24)) / 255.0;
    }
    if(matteChan == 5)
    {
        for(int k = 0; k < 3; k++) t[k] = maskLevel(ch[k]);
        return true;
    }
    t[0] = maskLevel(matteChan == 1 ? 0.3 * ch[0] + 0.59 * ch[1] + 0.11 * ch[2]
                     : matteChan >= 2 && matteChan <= 4 ? ch[matteChan - 2] : ch[3]);
    return false;
}

DWORD MOD_GRADIENT::applymask(DWORD c, int tx, int ty)
{
    if(!(c >> 24)) return c;
    double t[3];
    if(!matte(tx, ty, t)) return ((((c >> 24) * (DWORD)(t[0] * 256)) >> 8) << 24) | (c & 0x00FFFFFF);
    DWORD out = c & 0xFF000000;
    for(int k = 0; k < 3; k++) out |= ((((c >> (8 * (2 - k))) & 0xFF) * (DWORD)(t[k] * 256)) >> 8) << (8 * (2 - k));
    return out;
}

void MOD_GRADIENT::maskfine(float c[4], int tx, int ty)
{
    if(!(c[3] > 0)) return;
    double t[3];
    if(!matte(tx, ty, t)) c[3] = (float)(c[3] * t[0]);
    else for(int k = 0; k < 3; k++) c[2 - k] = (float)(c[2 - k] * t[k]);
}

// where a pixel lies in the pattern of a fill or a matte: 0 from the middle of the word, 1 on the screen, 2 on the glyphs
// before they are scaled and turned (as 0 where the way back to them is not known). tx already includes the clip offset;
// ty counts rows up from the bottom of the clipped overlay.
void MOD_GRADIENT::basecoords(int tx, int ty, int screen, double& u, double& v)
{
    if(screen == 2 && face)
    {
        face->At(tx, height - 1 - (ty + clipDiff), u, v);
        v = -v;
    }
    else if(screen == 1)
    {
        u = scrLeft + tx;
        v = scrBottom - (ty + clipDiff);
    }
    else
    {
        // the outline's own box, not the bitmap's: that has whole pixels, and its middle jumps when the word grows, turns
        // or moves slowly. The pixel taken off keeps the pattern of a word that covers whole pixels where it always was
        u = scrLeft + tx - midX - 1;
        v = midY - (scrBottom - (ty + clipDiff));
    }
}
#endif

#ifdef _VSMOD // patch m008. distort
MOD_DISTORT::MOD_DISTORT()
{
    enabled = false;
    pointsx[0] = 1;
    pointsy[0] = 0;
    pointsx[1] = 1;
    pointsy[1] = 1;
    pointsx[2] = 0;
    pointsy[2] = 1;
}

bool MOD_DISTORT::operator == (MOD_DISTORT& md)
{
    return(enabled == md.enabled
           && pointsx[0] == md.pointsx[0]
           && pointsx[1] == md.pointsx[1]
           && pointsx[2] == md.pointsx[2]
           && pointsy[0] == md.pointsy[0]
           && pointsy[1] == md.pointsy[1]
           && pointsy[2] == md.pointsy[2]);
}
#endif

#ifdef _VSMOD // patch m011. jitter
MOD_JITTER::MOD_JITTER()
{
    seed = 0;
    offset = CRect(0, 0, 0, 0);
    period = 1;
    scaleX = scaleY = 1;
    enabled = false;
}

bool MOD_JITTER::operator == (MOD_JITTER& mj)
{
    return(seed == mj.seed
           && offset == mj.offset
           && scaleX == mj.scaleX && scaleY == mj.scaleY
           && period == mj.period);
}

CPoint MOD_JITTER::getOffset(REFERENCE_TIME rt)
{
    if(!enabled) return CPoint(0, 0);
    if(period == 0) period = 1;
    vsfm::EffectRandom offsets((uint32_t)(seed + rt / period) * 100u);
    int xamp = (offset.left + offset.right);
    int xoffset = (xamp != 0) ? ((offsets.next() % xamp) - offset.left) : 0;

    int yamp = (offset.bottom + offset.top);
    int yoffset = (yamp != 0) ? ((offsets.next() % yamp) - offset.top) : 0;

    return CPoint((int)(xoffset * scaleX), (int)(yoffset * scaleY));
}
#endif
