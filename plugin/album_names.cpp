#include "album_names.h"

#include <windows.h>
#define UCHAR_TYPE wchar_t
#include <icu.h>

#include <memory>

#pragma comment(lib, "icu.lib")

namespace {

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
    UErrorCode status = U_ZERO_ERROR;
    const UNormalizer2* nfkc = unorm2_getNFKCInstance(&status);
    if (U_FAILURE(status))
        return name;
    return TransformName(name, [&](wchar_t* out, int32_t capacity, UErrorCode* error) {
        return unorm2_normalize(nfkc, name.data(), static_cast<int32_t>(name.size()), out, capacity, error);
    });
}

std::wstring FoldName(const std::wstring& name)
{
    std::wstring joined;
    joined.reserve(name.size());
    bool space = false;
    for (wchar_t ch : name) {
        if (u_isUWhiteSpace(ch) || (ch >= 0x1c && ch <= 0x1f)) {
            space = !joined.empty();
            continue;
        }
        if (space)
            joined.push_back(L' ');
        joined.push_back(ch);
        space = false;
    }
    if (joined.empty())
        return joined;
    return TransformName(joined, [&](wchar_t* out, int32_t capacity, UErrorCode* error) {
        return u_strToLower(out, capacity, joined.data(), static_cast<int32_t>(joined.size()), "", error);
    });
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
    if (name.find_first_of(L"([") != std::wstring::npos) {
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
    std::wstring name = FoldName(raw);
    while (!name.empty() && (name.back() == L')' || name.back() == L']')) {
        size_t open = name.rfind(name.back() == L')' ? L'(' : L'[');
        if (open == std::wstring::npos || open == 0)
            break;
        name.resize(name.find_last_not_of(L' ', open - 1) + 1);
    }
    return name;
}
