#include "album_names.h"

// icu.h is declared for Windows 10 only, so this file asks for that even in the Windows 7 build: HasIcu() below
// makes sure nothing from it is called where the DLL is missing
#undef _WIN32_WINNT
#undef NTDDI_VERSION
#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000004
#include <windows.h>
#define UCHAR_TYPE wchar_t
#include <icu.h>

#include <memory>

#pragma comment(lib, "icu.lib")

namespace {

// Windows 10 has icu.dll. Windows 7 does not: there, names are only lowercased and tidied, so two editions of an album
// show apart instead of as one. (The Windows 7 build delay-loads it.)
bool HasIcu()
{
    // only the copy in System32: a stray icu.dll beside the app or on PATH must not be picked up
    static const bool found = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) != nullptr;
    return found;
}

template <class Transform>
std::wstring TransformName(const std::wstring& name, Transform transform)
{
    UErrorCode status = U_ZERO_ERROR;
    std::wstring result(name.size(), L'\0');
    int32_t length = transform(result.data(), static_cast<int32_t>(result.size()), &status);
    if (status == U_BUFFER_OVERFLOW_ERROR) {
        result.resize(length);
        status = U_ZERO_ERROR;
        length = transform(result.data(), length, &status);
    }
    if (U_FAILURE(status))
        return name;
    result.resize(length);
    return result;
}

std::wstring NormalizeName(const std::wstring& name)
{
    if (!HasIcu())
        return name;
    UErrorCode status = U_ZERO_ERROR;
    const UNormalizer2* nfkc = unorm2_getNFKCInstance(&status);
    if (U_FAILURE(status))
        return name;
    return TransformName(name, [&](wchar_t* out, int32_t capacity, UErrorCode* error) {
        return unorm2_normalize(nfkc, name.data(), static_cast<int32_t>(name.size()), out, capacity, error);
    });
}

bool IsNameSpace(wchar_t ch)
{
    return (HasIcu() ? u_isUWhiteSpace(ch) != 0 : iswspace(ch) != 0) || (ch >= 0x1c && ch <= 0x1f);
}

std::wstring LowerName(const std::wstring& name)
{
    if (name.empty())
        return {};
    if (!HasIcu()) {
        std::wstring lower = name;
        CharLowerBuffW(&lower[0], static_cast<DWORD>(lower.size()));
        return lower;
    }
    return TransformName(name, [&](wchar_t* out, int32_t capacity, UErrorCode* error) {
        return u_strToLower(out, capacity, name.data(), static_cast<int32_t>(name.size()), "", error);
    });
}

std::wstring FoldName(const std::wstring& name)
{
    std::wstring joined;
    joined.reserve(name.size());
    bool space = false;
    for (wchar_t ch : name) {
        if (IsNameSpace(ch)) {
            space = !joined.empty();
            continue;
        }
        if (space)
            joined.push_back(L' ');
        joined.push_back(ch);
        space = false;
    }
    return LowerName(joined);
}

URegularExpression* ReleaseNotePattern()
{
    // Match engine/names.py, including Python's whitespace and year boundaries.
    static constexpr wchar_t pattern[] =
        LR"([\p{White_Space}\x1c-\x1f]*[(\[][^)\]]*?(?:remaster|deluxe|expanded|ann[i\u0130\u0131]versary|ed[i\u0130\u0131]t[i\u0130\u0131]on|bonus|mono|stereo|(?<![\p{L}\p{N}_])(?:19|20)\d\d(?![\p{L}\p{N}_]))[^)\]]*[)\]])";
    UErrorCode status = U_ZERO_ERROR;
    return uregex_open(pattern, -1, UREGEX_CASE_INSENSITIVE, nullptr, &status);
}

}  // namespace

std::wstring AlbumKey(const std::wstring& album)
{
    if (album.empty())
        return {};
    std::wstring name = NormalizeName(album);
    if (HasIcu() && name.find_first_of(L"([") != std::wstring::npos) {
        thread_local std::unique_ptr<URegularExpression, decltype(&uregex_close)> notes(ReleaseNotePattern(),
                                                                                       uregex_close);
        if (notes) {
            UErrorCode status = U_ZERO_ERROR;
            uregex_setText(notes.get(), name.data(), static_cast<int32_t>(name.size()), &status);
            if (U_SUCCESS(status)) {
                auto stripped = TransformName(name, [&](wchar_t* out, int32_t capacity, UErrorCode* error) {
                    return uregex_replaceAll(notes.get(), L"", 0, out, capacity, error);
                });
                uregex_setText(notes.get(), L"", 0, &status);
                name = std::move(stripped);
            }
        }
    }
    return FoldName(name);
}

std::wstring TrackTitleKey(const std::wstring& title)
{
    return title.empty() ? std::wstring{} : FoldName(NormalizeName(title));
}

std::wstring NormArtistKey(const std::wstring& raw)
{
    const std::wstring name = raw.substr(0, raw.find(L';'));
    std::wstring stripped;
    size_t start = 0;
    for (size_t open = name.find_first_of(L"(["); open != std::wstring::npos;
         open = name.find_first_of(L"([", start)) {
        const size_t close = name.find_first_of(L")]", open + 1);
        if (close == std::wstring::npos)
            break;
        stripped.append(name, start, open - start);
        stripped.push_back(L' ');
        start = close + 1;
    }
    if (start == 0)
        return FoldName(name);
    stripped.append(name, start, std::wstring::npos);
    std::wstring key = FoldName(stripped);
    if (!key.empty())
        return key;

    size_t first = 0, end = name.size();
    while (first < end && IsNameSpace(name[first]))
        ++first;
    while (end > first && IsNameSpace(name[end - 1]))
        --end;
    return LowerName(name.substr(first, end - first));
}
