// Native DirectPlay address storage used by DALib and the TCP/IP provider.
#include <unknwn.h>
#include <dplay8.h>

#include <algorithm>
#include <atomic>
#include <codecvt>
#include <cstdint>
#include <cstring>
#include <locale>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

bool GuidEqual(const GUID& a, const GUID& b) {
    return a.Data1 == b.Data1 && a.Data2 == b.Data2 && a.Data3 == b.Data3 &&
           std::memcmp(a.Data4, b.Data4, 8) == 0;
}

int HexValue(wchar_t c) {
    if (c >= L'0' && c <= L'9') return static_cast<int>(c - L'0');
    if (c >= L'a' && c <= L'f') return static_cast<int>(c - L'a') + 10;
    if (c >= L'A' && c <= L'F') return static_cast<int>(c - L'A') + 10;
    return -1;
}

// "{XXXXXXXX-XXXX-...}" or the bare form (BuildFromURL percent-decodes %7B/%7D
// to literal braces first).
bool ParseGuidText(std::wstring_view s, GUID& out) {
    if (s.size() >= 2 && s.front() == L'{' && s.back() == L'}') {
        s.remove_prefix(1);
        s.remove_suffix(1);
    }
    if (s.size() != 36) return false;
    const wchar_t* p = s.data();
    size_t i = 0;
    const auto take = [&](size_t count, unsigned long long& value) {
        value = 0;
        for (size_t k = 0; k < count; ++k) {
            const int h = HexValue(p[i]);
            if (h < 0) return false;
            value = value * 16 + static_cast<unsigned long long>(h);
            ++i;
        }
        return true;
    };
    const auto sep = [&](wchar_t c) {
        if (p[i] != c) return false;
        ++i;
        return true;
    };
    unsigned long long v = 0;
    unsigned char* tail = out.Data4;
    if (!take(8, v)) return false;
    out.Data1 = static_cast<DWORD>(v);
    if (!sep(L'-') || !take(4, v)) return false;
    out.Data2 = static_cast<WORD>(v);
    if (!sep(L'-') || !take(4, v)) return false;
    out.Data3 = static_cast<WORD>(v);
    if (!sep(L'-')) return false;
    for (int k = 0; k < 2; ++k) {
        if (!take(2, v)) return false;
        tail[k] = static_cast<unsigned char>(v);
    }
    if (!sep(L'-')) return false;
    for (int k = 2; k < 8; ++k) {
        if (!take(2, v)) return false;
        tail[k] = static_cast<unsigned char>(v);
    }
    return i == s.size();
}

std::wstring FormatGuidText(const GUID& g) {
    static const wchar_t kHex[] = L"0123456789ABCDEF";
    std::wstring s;
    const auto put = [&](unsigned long long v, int digits) {
        for (int k = digits - 1; k >= 0; --k) s.push_back(kHex[(v >> (4 * k)) & 0xF]);
    };
    put(g.Data1, 8);
    s.push_back(L'-');
    put(g.Data2, 4);
    s.push_back(L'-');
    put(g.Data3, 4);
    s.push_back(L'-');
    for (int k = 0; k < 2; ++k) put(g.Data4[k], 2);
    s.push_back(L'-');
    for (int k = 2; k < 8; ++k) put(g.Data4[k], 2);
    return s;
}

bool CiEquals(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        wchar_t x = a[i], y = b[i];
        if (x >= L'A' && x <= L'Z') x = static_cast<wchar_t>(x + (L'a' - L'A'));
        if (y >= L'A' && y <= L'Z') y = static_cast<wchar_t>(y + (L'a' - L'A'));
        if (x != y) return false;
    }
    return true;
}

// The characters reserved in URL values, plus '%' itself (escape introducer).
bool IsReservedValueChar(wchar_t c) {
    switch (c) {
    case L'&': case L'/': case L'@': case L'#': case L':': case L'?':
    case L'=': case L';': case L'%':
        return true;
    default:
        return false;
    }
}

void EncodeValueChar(std::wstring& out, wchar_t c) {
    static const wchar_t kHex[] = L"0123456789ABCDEF";
    if (c < L' ' || IsReservedValueChar(c)) {
        out.push_back(L'%');
        out.push_back(kHex[(static_cast<unsigned>(c) >> 4) & 0xF]);
        out.push_back(kHex[static_cast<unsigned>(c) & 0xF]);
    } else {
        out.push_back(c);
    }
}

// Percent-decodes "%XX" to code-unit values 0..255; a '%' not followed by two
// hex digits is a format error.
bool PercentDecode(const std::wstring& in, std::wstring& out) {
    out.clear();
    for (size_t i = 0; i < in.size();) {
        if (in[i] == L'%') {
            if (i + 2 >= in.size()) return false;
            const int hi = HexValue(in[i + 1]);
            const int lo = HexValue(in[i + 2]);
            if (hi < 0 || lo < 0) return false;
            out.push_back(static_cast<wchar_t>(hi * 16 + lo));
            i += 3;
        } else {
            out.push_back(in[i++]);
        }
    }
    return true;
}

struct Component {
    std::wstring name;                    // matched case-insensitively
    DWORD type = DPNA_DATATYPE_STRING;
    std::wstring text;                    // DPNA_DATATYPE_STRING
    std::vector<unsigned char> blob;      // DWORD(4) / GUID(16) / BINARY
};

size_t ValueBytes(const Component& c) {
    return c.type == DPNA_DATATYPE_STRING ? (c.text.size() + 1) * sizeof(WCHAR)
                                          : c.blob.size();
}

class NativeDpAddress final : public IDirectPlay8Address {
public:
    HRESULT QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        *ppvObject = nullptr;
        if (GuidEqual(riid, IID_IUnknown) || GuidEqual(riid, IID_IDirectPlay8Address)) {
            *ppvObject = static_cast<IDirectPlay8Address*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG AddRef() override { return ++refs_; }

    ULONG Release() override {
        const ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }

    HRESULT Clear() override {
        components_.clear();
        hasSp_ = false;
        sp_ = {};
        userData_.clear();
        hasUserData_ = false;
        return S_OK;
    }

    HRESULT BuildFromURLW(WCHAR* pwszSourceURL) override try {
        if (!pwszSourceURL) return DPNERR_INVALIDPOINTER;
        std::vector<Component> components;
        GUID sp = {};
        bool hasSp = false;
        std::vector<unsigned char> userData;
        bool hasUserData = false;
        // "It erases the contents of the object": parse into temporaries,
        // leave the object cleared on failure, commit only on success.
        if (!ParseUrl(pwszSourceURL, components, sp, hasSp, userData, hasUserData)) {
            Clear();
            return DPNERR_INVALIDURL;
        }
        components_.swap(components);
        sp_ = sp;
        hasSp_ = hasSp;
        userData_ = std::move(userData);
        hasUserData_ = hasUserData;
        return S_OK;
    } catch (const std::bad_alloc&) {
        return DPNERR_OUTOFMEMORY;
    }

    HRESULT BuildFromURLA(CHAR* pszSourceURL) override try {
        if (!pszSourceURL) return DPNERR_INVALIDPOINTER;
        std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
        std::wstring wide = converter.from_bytes(pszSourceURL);
        return BuildFromURLW(wide.data());
    } catch (const std::range_error&) {
        Clear();
        return DPNERR_INVALIDURL;
    } catch (const std::bad_alloc&) {
        return DPNERR_OUTOFMEMORY;
    }

    HRESULT Duplicate(IDirectPlay8Address** ppdpaNewAddress) override try {
        if (!ppdpaNewAddress) return DPNERR_INVALIDPOINTER;
        *ppdpaNewAddress = nullptr;
        std::unique_ptr<NativeDpAddress> copy(new (std::nothrow) NativeDpAddress());
        if (!copy) return DPNERR_OUTOFMEMORY;
        copy->components_ = components_;
        copy->sp_ = sp_;
        copy->hasSp_ = hasSp_;
        copy->userData_ = userData_;
        copy->hasUserData_ = hasUserData_;
        *ppdpaNewAddress = copy.release(); // fresh objects start at refcount 1
        return S_OK;
    } catch (const std::bad_alloc&) {
        return DPNERR_OUTOFMEMORY;
    }

    HRESULT SetEqual(IDirectPlay8Address* pdpaAddress) override try {
        if (!pdpaAddress) return DPNERR_INVALIDPOINTER;
        const auto* other = dynamic_cast<const NativeDpAddress*>(pdpaAddress);
        if (!other) return DPNERR_INVALIDOBJECT;
        auto components = other->components_;
        auto userData = other->userData_;
        components_.swap(components);
        userData_.swap(userData);
        sp_ = other->sp_;
        hasSp_ = other->hasSp_;
        hasUserData_ = other->hasUserData_;
        return S_OK;
    } catch (const std::bad_alloc&) {
        return DPNERR_OUTOFMEMORY;
    }

    HRESULT IsEqual(IDirectPlay8Address* pdpaAddress) override {
        if (!pdpaAddress) return DPNERR_INVALIDPOINTER;
        const auto* other = dynamic_cast<const NativeDpAddress*>(pdpaAddress);
        if (!other) return DPNERR_INVALIDOBJECT;
        if (hasSp_ != other->hasSp_ || (hasSp_ && !GuidEqual(sp_, other->sp_)) ||
            hasUserData_ != other->hasUserData_ || userData_ != other->userData_ ||
            components_.size() != other->components_.size()) {
            return DPNSUCCESS_NOTEQUAL;
        }
        for (const auto& component : components_) {
            const auto match = std::find_if(other->components_.begin(), other->components_.end(),
                [&](const Component& peer) { return CiEquals(component.name, peer.name); });
            if (match == other->components_.end() || component.type != match->type ||
                component.text != match->text || component.blob != match->blob) {
                return DPNSUCCESS_NOTEQUAL;
            }
        }
        return DPNSUCCESS_EQUAL;
    }

    HRESULT GetURLW(WCHAR* pwszURL, PDWORD pdwNumChars) override try {
        if (!pdwNumChars) return DPNERR_INVALIDPOINTER;
        return WriteUrl(RenderUrl(), pwszURL, pdwNumChars);
    } catch (const std::bad_alloc&) {
        return DPNERR_OUTOFMEMORY;
    }

    HRESULT GetURLA(CHAR* pszURL, PDWORD pdwNumChars) override try {
        if (!pdwNumChars) return DPNERR_INVALIDPOINTER;
        std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
        return WriteUrl(converter.to_bytes(RenderUrl()), pszURL, pdwNumChars);
    } catch (const std::range_error&) {
        return DPNERR_INVALIDURL;
    } catch (const std::bad_alloc&) {
        return DPNERR_OUTOFMEMORY;
    }

    HRESULT GetSP(GUID* pguidSP) override {
        if (!pguidSP) return DPNERR_INVALIDPOINTER;
        if (!hasSp_) return DPNERR_DOESNOTEXIST;
        *pguidSP = sp_;
        return S_OK;
    }

    HRESULT SetSP(const GUID* pguidSP) override {
        if (!pguidSP) return DPNERR_INVALIDPOINTER;
        sp_ = *pguidSP;
        hasSp_ = true;
        return S_OK;
    }

    HRESULT GetUserData(LPVOID pvUserData, PDWORD pdwBufferSize) override {
        if (!pdwBufferSize) return DPNERR_INVALIDPOINTER;
        if (!hasUserData_) return DPNERR_DOESNOTEXIST;
        const DWORD needed = static_cast<DWORD>(userData_.size());
        if (!pvUserData) {
            if (*pdwBufferSize != 0) return DPNERR_INVALIDPOINTER;
            *pdwBufferSize = needed;
            return DPNERR_BUFFERTOOSMALL; // documented size query
        }
        if (*pdwBufferSize < needed) {
            *pdwBufferSize = needed;
            return DPNERR_BUFFERTOOSMALL;
        }
        if (needed > 0) std::memcpy(pvUserData, userData_.data(), needed);
        *pdwBufferSize = needed;
        return S_OK;
    }

    HRESULT SetUserData(const void* pvUserData, DWORD dwDataSize) override try {
        if (!pvUserData) return DPNERR_INVALIDPOINTER;
        if (dwDataSize == 0) return DPNERR_INVALIDPARAM;
        const unsigned char* p = static_cast<const unsigned char*>(pvUserData);
        userData_.assign(p, p + dwDataSize);
        hasUserData_ = true;
        return S_OK;
    } catch (const std::bad_alloc&) {
        return DPNERR_OUTOFMEMORY;
    }

    HRESULT GetNumComponents(PDWORD pdwNumComponents) override {
        if (!pdwNumComponents) return DPNERR_INVALIDPOINTER;
        *pdwNumComponents = static_cast<DWORD>(components_.size());
        return S_OK;
    }

    HRESULT GetComponentByName(const WCHAR* pwszName, LPVOID pvBuffer,
                               PDWORD pdwBufferSize, PDWORD pdwDataType) override {
        if (!pwszName || !pdwBufferSize || !pdwDataType) return DPNERR_INVALIDPOINTER;
        for (const Component& c : components_) {
            if (CiEquals(c.name, pwszName)) return WriteValue(c, pvBuffer, pdwBufferSize, pdwDataType);
        }
        // Missing key: buffer, *pdwBufferSize and *pdwDataType are left
        // untouched so seeded defaults survive.
        return DPNERR_DOESNOTEXIST;
    }

    HRESULT GetComponentByIndex(DWORD dwComponentID, WCHAR* pwszName, PDWORD pdwNameLen,
                                void* pvBuffer, PDWORD pdwBufferSize,
                                PDWORD pdwDataType) override {
        if (!pdwNameLen || !pdwBufferSize || !pdwDataType) return DPNERR_INVALIDPOINTER;
        if (dwComponentID >= static_cast<DWORD>(components_.size())) {
            return DPNERR_INVALIDPARAM; // documented range [0, GetNumComponents())
        }
        const Component& c = components_[dwComponentID];
        const size_t neededNameChars = c.name.size() + 1; // characters including NUL
        if (!pwszName && *pdwNameLen != 0) return DPNERR_INVALIDPOINTER;
        if (*pdwNameLen < neededNameChars) {
            *pdwNameLen = static_cast<DWORD>(neededNameChars);
            return DPNERR_BUFFERTOOSMALL; // required name size reported, nothing written
        }
        const HRESULT hr = WriteValue(c, pvBuffer, pdwBufferSize, pdwDataType);
        if (FAILED(hr)) return hr; // required value size reported, nothing written
        std::memcpy(pwszName, c.name.data(), c.name.size() * sizeof(WCHAR));
        pwszName[c.name.size()] = L'\0';
        *pdwNameLen = static_cast<DWORD>(neededNameChars);
        return S_OK;
    }

    HRESULT AddComponent(const WCHAR* pwszName, const void* lpvData,
                         DWORD dwDataSize, DWORD dwDataType) override try {
        if (!pwszName || !lpvData) return DPNERR_INVALIDPOINTER;
        if (dwDataSize == 0 || pwszName[0] == L'\0') return DPNERR_INVALIDPARAM;

        // "provider" is the SP slot (SetSP equivalence), never a list item.
        if (CiEquals(pwszName, L"provider")) {
            if (dwDataType != DPNA_DATATYPE_GUID || dwDataSize != sizeof(GUID)) {
                return DPNERR_INVALIDPARAM;
            }
            std::memcpy(&sp_, lpvData, sizeof(sp_));
            hasSp_ = true;
            return S_OK;
        }

        Component c;
        c.name = pwszName;
        const unsigned char* bytes = static_cast<const unsigned char*>(lpvData);
        switch (dwDataType) {
        case DPNA_DATATYPE_STRING: {
            if ((dwDataSize % sizeof(WCHAR)) != 0 || dwDataSize < sizeof(WCHAR)) {
                return DPNERR_INVALIDPARAM;
            }
            const auto units = dwDataSize / sizeof(WCHAR);
            c.text.resize(units);
            std::memcpy(c.text.data(), lpvData, dwDataSize);
            const WCHAR* w = c.text.data();
            if (w[units - 1] != L'\0') return DPNERR_INVALIDPARAM;  // must include NUL
            for (size_t i = 0; i + 1 < units; ++i) {
                if (w[i] == L'\0') return DPNERR_INVALIDPARAM;      // embedded NUL
            }
            c.type = DPNA_DATATYPE_STRING;
            c.text.pop_back();
            break;
        }
        case DPNA_DATATYPE_STRING_ANSI: {
            const char* a = static_cast<const char*>(lpvData);
            if (a[dwDataSize - 1] != '\0') return DPNERR_INVALIDPARAM;
            c.type = DPNA_DATATYPE_STRING; // getters report STRING per the SDK docs
            if (std::memchr(a, '\0', dwDataSize - 1)) return DPNERR_INVALIDPARAM;
            std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
            c.text = converter.from_bytes(a, a + dwDataSize - 1);
            break;
        }
        case DPNA_DATATYPE_DWORD:
            if (dwDataSize != sizeof(DWORD)) return DPNERR_INVALIDPARAM;
            c.type = DPNA_DATATYPE_DWORD;
            c.blob.assign(bytes, bytes + sizeof(DWORD));
            break;
        case DPNA_DATATYPE_GUID:
            if (dwDataSize != sizeof(GUID)) return DPNERR_INVALIDPARAM;
            c.type = DPNA_DATATYPE_GUID;
            c.blob.assign(bytes, bytes + sizeof(GUID));
            break;
        case DPNA_DATATYPE_BINARY:
            c.type = DPNA_DATATYPE_BINARY;
            c.blob.assign(bytes, bytes + dwDataSize);
            break;
        default:
            return DPNERR_INVALIDPARAM;
        }

        ReplaceOrAppend(components_, std::move(c));
        return S_OK;
    } catch (const std::range_error&) {
        return DPNERR_INVALIDPARAM;
    } catch (const std::bad_alloc&) {
        return DPNERR_OUTOFMEMORY;
    }

    // Legacy address conversion and device selection are unused by DALib.
    HRESULT GetDevice(GUID* pDevGuid) override {
        (void)pDevGuid;
        return DPNERR_UNSUPPORTED;
    }
    HRESULT SetDevice(const GUID* devGuid) override {
        (void)devGuid;
        return DPNERR_UNSUPPORTED;
    }
    HRESULT BuildFromDirectPlay4Address(LPVOID pvAddress, DWORD dwDataSize) override {
        (void)pvAddress;
        (void)dwDataSize;
        return DPNERR_UNSUPPORTED;
    }

private:
    static HRESULT WriteValue(const Component& c, void* buf, PDWORD size, PDWORD type) {
        const size_t needed = ValueBytes(c);
        if (!buf && *size != 0) return DPNERR_INVALIDPOINTER;
        if (*size < needed) {
            *size = static_cast<DWORD>(needed);
            return DPNERR_BUFFERTOOSMALL; // required size reported, no partial write
        }
        if (buf) {
            if (c.type == DPNA_DATATYPE_STRING) {
                std::memcpy(buf, c.text.c_str(), needed);
            } else if (!c.blob.empty()) {
                std::memcpy(buf, c.blob.data(), c.blob.size());
            }
        }
        *size = static_cast<DWORD>(needed);
        *type = c.type;
        return S_OK;
    }

    std::wstring RenderUrl() const {
        std::wstring url = L"x-directplay:/";
        if (hasSp_) {
            url += L"provider=%7B"; // escaped-brace GUID, canonical generator form
            url += FormatGuidText(sp_);
            url += L"%7D";
        }
        for (size_t i = 0; i < components_.size(); ++i) {
            if (hasSp_ || i != 0) url.push_back(L';');
            const Component& c = components_[i];
            for (wchar_t ch : c.name) EncodeValueChar(url, ch);
            url.push_back(L'=');
            switch (c.type) {
            case DPNA_DATATYPE_DWORD: {
                DWORD v = 0;
                std::memcpy(&v, c.blob.data(), sizeof(DWORD));
                url += std::to_wstring(v);
                break;
            }
            case DPNA_DATATYPE_GUID: {
                GUID g = {};
                std::memcpy(&g, c.blob.data(), sizeof(GUID));
                url += L"%7B";
                url += FormatGuidText(g);
                url += L"%7D";
                break;
            }
            case DPNA_DATATYPE_STRING:
                for (wchar_t ch : c.text) EncodeValueChar(url, ch);
                break;
            default:
                for (unsigned char b : c.blob) EncodeValueChar(url, static_cast<wchar_t>(b));
                break;
            }
        }
        if (hasUserData_) {
            url.push_back(L'#');
            for (wchar_t ch : userData_) EncodeValueChar(url, ch);
        }
        return url;
    }

    template <typename CharT>
    static HRESULT WriteUrl(const std::basic_string<CharT>& url, CharT* buffer, PDWORD numChars) {
        const DWORD needed = static_cast<DWORD>(url.size() + 1); // chars incl. NUL
        if (!buffer) {
            if (*numChars != 0) return DPNERR_INVALIDPOINTER;
            *numChars = needed;
            return DPNERR_BUFFERTOOSMALL; // documented size query
        }
        if (*numChars < needed) {
            *numChars = needed;
            return DPNERR_BUFFERTOOSMALL;
        }
        std::copy_n(url.c_str(), needed, buffer);
        *numChars = needed;
        return S_OK;
    }

    static void ReplaceOrAppend(std::vector<Component>& components, Component&& c) {
        for (Component& existing : components) {
            if (CiEquals(existing.name, c.name)) {
                existing = std::move(c);
                return;
            }
        }
        components.push_back(std::move(c));
    }

    static bool ParseUrl(const std::wstring& url, std::vector<Component>& outComponents,
                         GUID& outSp, bool& outHasSp, std::vector<unsigned char>& outUserData,
                         bool& outHasUserData) {
        static const wchar_t kHeader[] = L"x-directplay:/";
        constexpr size_t kHeaderLen = sizeof(kHeader) / sizeof(wchar_t) - 1;
        outHasSp = false;
        outHasUserData = false;
        if (url.size() < kHeaderLen || !CiEquals(url.substr(0, kHeaderLen), kHeader)) {
            return false;
        }
        if (url.find(L"://") != std::wstring::npos) return false; // documented invalid form
        std::wstring data = url.substr(kHeaderLen);

        // Split off the user data at the first raw '#'; a '#' inside a value
        // arrives percent-encoded.
        std::wstring rawUserData;
        const size_t hash = data.find(L'#');
        if (hash != std::wstring::npos) {
            rawUserData = data.substr(hash + 1);
            data.erase(hash);
        }

        // Segments split on raw ';'; raw '=' separates key from value.
        size_t pos = 0;
        bool first = true;
        while (!data.empty()) {
            const size_t end = data.find(L';', pos);
            std::wstring segment = data.substr(pos, end == std::wstring::npos
                                                          ? std::wstring::npos
                                                          : end - pos);
            pos = end == std::wstring::npos ? data.size() : end + 1;
            if (segment.empty()) return false;
            const size_t eq = segment.find(L'=');
            if (eq == std::wstring::npos || eq == 0) return false;
            std::wstring key, value;
            if (!PercentDecode(segment.substr(0, eq), key) ||
                !PercentDecode(segment.substr(eq + 1), value) || key.empty() ||
                key.find(L'\0') != std::wstring::npos || value.find(L'\0') != std::wstring::npos) {
                return false;
            }
            if (CiEquals(key, L"provider")) {
                if (!first) return false; // provider must be the first element
                GUID g = {};
                if (!ParseGuidText(value, g)) return false;
                outSp = g;
                outHasSp = true;
            } else {
                Component c;
                c.name = std::move(key);
                if (CiEquals(c.name, L"port")) {
                    if (value.empty() || value.size() > 10) return false;
                    unsigned long long v = 0;
                    for (wchar_t ch : value) {
                        if (ch < L'0' || ch > L'9') return false;
                        v = v * 10 + static_cast<unsigned long long>(ch - L'0');
                        if (v > 0xFFFFFFFFull) return false;
                    }
                    c.type = DPNA_DATATYPE_DWORD;
                    const DWORD dword = static_cast<DWORD>(v);
                    c.blob.assign(reinterpret_cast<const unsigned char*>(&dword),
                                  reinterpret_cast<const unsigned char*>(&dword) + sizeof(DWORD));
                } else {
                    c.type = DPNA_DATATYPE_STRING;
                    c.text = std::move(value);
                }
                ReplaceOrAppend(outComponents, std::move(c));
            }
            first = false;
            if (pos >= data.size()) break;
        }

        if (hash != std::wstring::npos) {
            std::wstring decoded;
            if (!PercentDecode(rawUserData, decoded)) return false;
            for (wchar_t c : decoded) {
                if (c < 0 || c > 0xff) return false;
                outUserData.push_back(static_cast<unsigned char>(c));
            }
            outHasUserData = true; // an empty tail after '#' counts as present-but-empty
        }
        return true;
    }

    std::atomic<ULONG> refs_{1}; // creation owns the initial reference
    std::vector<Component> components_;
    GUID sp_ = {};
    bool hasSp_ = false;
    std::vector<unsigned char> userData_;
    bool hasUserData_ = false;
};

} // namespace

namespace fl_port {

HRESULT create_directplay_address(REFIID iid, void** output) {
    if (!output) return E_POINTER;
    *output = nullptr;
    if (!GuidEqual(iid, IID_IUnknown) && !GuidEqual(iid, IID_IDirectPlay8Address)) {
        return E_NOINTERFACE; // IID_IDirectPlay8AddressIP and others: unused by the port
    }
    std::unique_ptr<NativeDpAddress> object(new (std::nothrow) NativeDpAddress());
    if (!object) return E_OUTOFMEMORY;
    *output = static_cast<IDirectPlay8Address*>(object.release()); // refcount starts at 1
    return S_OK;
}

} // namespace fl_port
