// DirectInput 8.0 mouse provider for the native i686 bring-up (port-side).
//
// Implements the vendored unchanged SDK declarations (third_party/mingw-w64
// include/dinput.h; Wine-project notices preserved in-file, LGPL-2.1-or-later)
// for the call sites the actual client uses (src/freelancer/Client/
// input_manager.cpp): DirectInput8Create, IDirectInput8A::CreateDevice
// (GUID_SysMouse), SetDataFormat(&c_dfDIMouse2),
// SetCooperativeLevel, SetProperty/GetProperty (DIPROP_BUFFERSIZE),
// Acquire/Unacquire, Poll, GetDeviceState(0x14, DIMOUSESTATE2) and
// GetDeviceData (DIDEVICEOBJECTDATA ring with DIGDD_PEEK, DIERR_MOREDATA and
// DI_BUFFEROVERFLOW reporting).
//
// The state source is the SAME SDL3 stream the window pump reads: win32_user
// .cpp's event pump calls win32_dinput_note_event() once per SDL mouse event
// (single consumption; the provider never polls SDL itself). Relative axes use
// SDL's xrel/yrel (motion.x/y are absolute cursor positions and must not
// enter relative DirectInput deltas). Wheel deltas are published in WHEEL_DELTA
// (120) units per notch, matching the Win32 WM_MOUSEWHEEL contract and the
// client's kWheelScale = 1/120 conversion. dwTimeStamp domain: milliseconds
// since SDL init (SDL_GetTicks), same domain as facade MSG.time.
//
// Each IDirectInputDevice8A object owns its acquired/hwnd/buffer/deltas state:
// two live instances cannot claim each other's ownership. The window pump
// feeds every live instance; only instances that are acquired (and whose
// window still is the facade foreground for reads) observe/use the state.
// Unacquire drops the pending queue and delta accumulation (retail does not
// preserve polling state across acquire cycles; the client additionally
// clears its own event list in UnacquireAndFlush).
//
// Operations this provider does not model fail explicitly (DIERR_UNSUPPORTED /
// DIERR_INVALIDPARAM / DIERR_DEVICENOTREG); nothing fakes success. COM object
// memory is owned by the provider; Release() at refcount 0 deletes.
//
// DIPROP pseudo-GUIDs: the unchanged header's C++ trick
// `(*(const GUID *)(1))` cannot be evaluated on a demand-paged host, so the
// port wrapper (linux/include/dinput.h) rebinds MAKEDIPROP to a constexpr
// table whose GUIDs carry the numeric property id in Data1 (others zero).
// This is the DEFINITION the port uses for the trick, uniformly in every TU
// that includes the wrapper (facade consumers and this provider compare with
// IsEqualGUID against the same table; nothing here relies on observing the
// upstream literal's behaviour).

#include "linux_port/win32_dinput_glue.h"
#include "linux_port/win32_compat.h"
#include "linux_port/win32_dx_macros.h"
#include "linux_port/win32_user.h"
#include "dinput.h"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <deque>
#include <new>

// ---------------------------------------------------------------------------
// c_dfDIMouse2: the SDK header declares `extern const DIDATAFORMAT c_dfDIMouse2`
// (retail pulls the initialized object from dinput8.lib). The port supplies it.
// ---------------------------------------------------------------------------
extern const DIDATAFORMAT c_dfDIMouse2;
namespace {
DIOBJECTDATAFORMAT k_di_mouse_items[] = {
    {&GUID_XAxis, DIMOFS_X, DIDFT_AXIS | DIDFT_ANYINSTANCE, 0},
    {&GUID_YAxis, DIMOFS_Y, DIDFT_AXIS | DIDFT_ANYINSTANCE, 0},
    {&GUID_ZAxis, DIMOFS_Z, DIDFT_AXIS | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0},
    {&GUID_Button, DIMOFS_BUTTON0, DIDFT_BUTTON | DIDFT_ANYINSTANCE, 0},
    {&GUID_Button, DIMOFS_BUTTON1, DIDFT_BUTTON | DIDFT_ANYINSTANCE, 0},
    {&GUID_Button, DIMOFS_BUTTON2, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0},
    {&GUID_Button, DIMOFS_BUTTON3, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0},
    {&GUID_Button, DIMOFS_BUTTON4, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0},
    {&GUID_Button, DIMOFS_BUTTON5, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0},
    {&GUID_Button, DIMOFS_BUTTON6, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0},
    {&GUID_Button, DIMOFS_BUTTON7, DIDFT_BUTTON | DIDFT_ANYINSTANCE | DIDFT_OPTIONAL, 0},
};
} // anonymous namespace
const DIDATAFORMAT c_dfDIMouse2 = {
    (DWORD)sizeof(DIDATAFORMAT),
    (DWORD)sizeof(DIOBJECTDATAFORMAT),
    DIDF_RELAXIS,
    (DWORD)sizeof(DIMOUSESTATE2),
    (DWORD)(sizeof(k_di_mouse_items) / sizeof(k_di_mouse_items[0])),
    k_di_mouse_items,
};

// ---------------------------------------------------------------------------
// Provider-owned live instance registry (for the pump hook).
// ---------------------------------------------------------------------------
namespace {
// Live-device registry: base-class pointers, downcast where the concrete
// type is needed (adding bases via a later re-declaration is ill-formed).
static std::deque<IDirectInputDevice8A*> g_live_devices;
void di_add(IDirectInputDevice8A* d) {
    g_live_devices.push_back(d);
}
void di_remove(IDirectInputDevice8A* d) {
    for (auto it = g_live_devices.begin(); it != g_live_devices.end(); ++it) {
        if (*it == d) {
            g_live_devices.erase(it);
            return;
        }
    }
}

// The IID of IUnknown (olecom.h constant; the vendored ole2.h set does not
// define it, so the port states it explicitly here).
constexpr GUID k_iid_iunknown = {0x00000000u, 0x0000u, 0x0000u,
                                 {0xC0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
                                  0x00u, 0x46u}};
} // anonymous namespace

// ---------------------------------------------------------------------------
// SysMouse device: own COM interface + own state.
// ---------------------------------------------------------------------------
struct SysMouse : public IDirectInputDevice8A {
    ULONG refs = 1;

    // per-device device state
    bool acquired = false;
    bool exclusive = false;
    HWND hwnd = nullptr;
    DWORD buffersize = 0;
    std::deque<DIDEVICEOBJECTDATA> buffer;
    bool overflowed = false; // DI_BUFFEROVERFLOW condition, reported once
    long dx = 0, dy = 0, dz = 0;
    BYTE buttons[8] = {0};
    DWORD seq = 0;

    void push_record(DWORD ofs, DWORD data) {
        DIDEVICEOBJECTDATA rec{};
        rec.dwOfs = ofs;
        rec.dwData = data;
        rec.dwTimeStamp = (DWORD)SDL_GetTicks();
        rec.dwSequence = ++seq;
        rec.uAppData = 0;
        buffer.push_back(rec);
        while (buffersize != 0 && buffer.size() > buffersize) {
            buffer.pop_front(); // newest kept; a dropped record is an overflow
            overflowed = true;  // reported via DI_BUFFEROVERFLOW (S_FALSE)
        }
    }

    bool live() const {
        return acquired && hwnd != nullptr && hwnd == GetForegroundWindow();
    }

    // --- IUnknown ----------------------------------------------------------
    HRESULT QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        *ppvObject = nullptr;
        const bool self_ok = IsEqualGUID(riid, IID_IDirectInputDevice8A);
        const bool unk_ok = IsEqualGUID(riid, k_iid_iunknown);
        if (!self_ok && !unk_ok) {
            if (ppvObject)
                *ppvObject = nullptr;
            return DIERR_NOINTERFACE;
        }
        if (ppvObject) {
            // The interface facet handed out is the very COM object; the
            // borrowed reference is matched by the caller's Release().
            *ppvObject = (void*)this;
            (void)AddRef();
        }
        return DI_OK;
    }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override {
        if (refs == 0)
            return 0;
        const ULONG left = --refs;
        if (left == 0) {
            Unacquire();
            di_remove(this);
            delete this;
        }
        return left;
    }

    // --- core operations ---------------------------------------------------
    HRESULT GetCapabilities(LPDIDEVCAPS lpDIDevCaps) override {
        (void)lpDIDevCaps;
        return DIERR_UNSUPPORTED;
    }
    HRESULT EnumObjects(LPDIENUMDEVICEOBJECTSCALLBACKA lpCallback, LPVOID pvRef,
                        DWORD dwFlags) override {
        (void)lpCallback;
        (void)pvRef;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT GetProperty(REFGUID rguidProp, LPDIPROPHEADER pdiph) override {
        if (!pdiph)
            return DIERR_INVALIDPARAM; // pointer validated first
        if (!IsEqualGUID(rguidProp, DIPROP_BUFFERSIZE))
            return DIERR_UNSUPPORTED; // ids beyond DIPROP_BUFFERSIZE unmodelled
        // Validate BEFORE touching payload memory: a DIPROPDWORD buffer is
        // header (0x10) + one dword (4); anything else is malformed input.
        if (pdiph->dwSize != (DWORD)sizeof(DIPROPDWORD) ||
            pdiph->dwHeaderSize != (DWORD)sizeof(DIPROPHEADER) ||
            pdiph->dwObj != 0 || pdiph->dwHow != DIPH_DEVICE)
            return DIERR_INVALIDPARAM;
        DWORD* payload =
            (DWORD*)((BYTE*)pdiph + pdiph->dwHeaderSize); // == +0x10 validated
        *payload = buffersize;
        return DI_OK;
    }
    HRESULT SetProperty(REFGUID rguidProp, LPCDIPROPHEADER pdiph) override {
        if (!pdiph)
            return DIERR_INVALIDPARAM; // pointer validated first
        if (!IsEqualGUID(rguidProp, DIPROP_BUFFERSIZE))
            return DIERR_UNSUPPORTED;
        if (pdiph->dwSize != (DWORD)sizeof(DIPROPDWORD) ||
            pdiph->dwHeaderSize != (DWORD)sizeof(DIPROPHEADER) ||
            pdiph->dwObj != 0 || pdiph->dwHow != DIPH_DEVICE)
            return DIERR_INVALIDPARAM;
        const DWORD* payload =
            (const DWORD*)((const BYTE*)pdiph + pdiph->dwHeaderSize);
        buffersize = *payload;
        // Resizing the ring drops from the front immediately.
        while (buffersize != 0 && buffer.size() > buffersize) {
            buffer.pop_front();
            overflowed = true;
        }
        return DI_OK;
    }
    HRESULT Acquire() override {
        if (!exclusive)
            return DIERR_NOTEXCLUSIVEACQUIRED;
        if (acquired && live())
            return DI_OK; // idempotent while foreground is held
        if (acquired)
            Unacquire(); // foreground left: release the actual relative mode
        if (hwnd != GetForegroundWindow())
            return DIERR_INPUTLOST; // retryable focus loss
        if (!IsWindow(hwnd) || hwnd == GetDesktopWindow()) return DIERR_INVALIDPARAM;
        if (exclusive && !SDL_SetWindowRelativeMouseMode(
                reinterpret_cast<SDL_Window*>(hwnd), true))
            return DIERR_GENERIC;
        acquired = true;
        return DI_OK;
    }
    HRESULT Unacquire() override {
        acquired = false;
        bool anotherOwner = false;
        for (auto* base : g_live_devices) {
            auto* other = static_cast<SysMouse*>(base);
            if (other != this && other->acquired && other->exclusive && other->hwnd == hwnd)
                anotherOwner = true;
        }
        if (exclusive && !anotherOwner && IsWindow(hwnd) && hwnd != GetDesktopWindow())
            SDL_SetWindowRelativeMouseMode(reinterpret_cast<SDL_Window*>(hwnd), false);
        // A polling cycle boundary: pending data does not survive it.
        buffer.clear();
        dx = dy = dz = 0;
        overflowed = false;
        return DI_OK;
    }
    HRESULT GetDeviceState(DWORD cbData, LPVOID lpvData) override {
        if (!lpvData || cbData < (DWORD)sizeof(DIMOUSESTATE2))
            return DIERR_INVALIDPARAM; // validate output before writing
        if (!live())
            return DIERR_INPUTLOST;
        DIMOUSESTATE2* st = (DIMOUSESTATE2*)lpvData;
        st->lX = (LONG)dx;
        st->lY = (LONG)dy;
        st->lZ = (LONG)dz;
        for (int i = 0; i < 8; ++i)
            st->rgbButtons[i] = buttons[i];
        dx = dy = dz = 0; // relative deltas are consumed by the read
        return DI_OK;
    }
    HRESULT GetDeviceData(DWORD cbObjectData, LPDIDEVICEOBJECTDATA rgdod,
                          LPDWORD pdwInOut, DWORD dwFlags) override {
        if (!pdwInOut || cbObjectData < (DWORD)sizeof(DIDEVICEOBJECTDATA))
            return DIERR_INVALIDPARAM;
        if ((dwFlags & ~DIGDD_PEEK) != 0u)
            return DIERR_INVALIDPARAM; // only PEEK is defined/accepted
        if (!live())
            return DIERR_INPUTLOST;
        const bool peek = (dwFlags & DIGDD_PEEK) != 0u;
        const DWORD total = (DWORD)buffer.size();
        if (!rgdod) {
            // Query form: report availability without touching data.
            *pdwInOut = total;
            return DI_OK;
        }
        const DWORD req = *pdwInOut;
        if (req == 0) {
            if (total == 0)
                return DI_OK;
            *pdwInOut = 0;
            return DIERR_MOREDATA; // data present but nothing requested
        }
        const DWORD take = total < req ? total : req;
        auto it = buffer.begin();
        for (DWORD i = 0; i < take; ++i)
            *rgdod++ = buffer[(size_t)i];
        if (!peek)
            for (DWORD i = 0; i < take; ++i)
                buffer.pop_front();
        *pdwInOut = take;
        if (overflowed) {
            overflowed = false;
            return DI_BUFFEROVERFLOW; // S_FALSE: data read, records were dropped
        }
        return DI_OK; // remaining buffered items are returned on later calls
    }
    HRESULT SetDataFormat(LPCDIDATAFORMAT lpdf) override {
        if (!lpdf || lpdf->dwSize != sizeof(DIDATAFORMAT) ||
            lpdf->dwObjSize != sizeof(DIOBJECTDATAFORMAT) ||
            lpdf->dwDataSize != sizeof(DIMOUSESTATE2) ||
            lpdf->dwFlags != DIDF_RELAXIS ||
            lpdf->dwNumObjs != c_dfDIMouse2.dwNumObjs || !lpdf->rgodf)
            return DIERR_INVALIDPARAM;
        for (DWORD i = 0; i < lpdf->dwNumObjs; ++i) {
            const auto& actual = lpdf->rgodf[i];
            const auto& expected = c_dfDIMouse2.rgodf[i];
            if (!actual.pguid || !IsEqualGUID(*actual.pguid, *expected.pguid) ||
                actual.dwOfs != expected.dwOfs || actual.dwType != expected.dwType ||
                actual.dwFlags != expected.dwFlags)
                return DIERR_INVALIDPARAM;
        }
        return DI_OK;
    }

    HRESULT SetEventNotification(HANDLE hEvent) override {
        (void)hEvent;
        return DIERR_UNSUPPORTED;
    }
    HRESULT SetCooperativeLevel(HWND hwnd_, DWORD dwFlags) override {
        hwnd = hwnd_;
        exclusive = (dwFlags & DISCL_EXCLUSIVE) != 0;
        if (!exclusive)
            acquired = false;
        return DI_OK;
    }
    HRESULT GetObjectInfo(LPDIDEVICEOBJECTINSTANCEA pdidoi, DWORD dwObj,
                          DWORD dwHow) override {
        (void)pdidoi;
        (void)dwObj;
        (void)dwHow;
        return DIERR_UNSUPPORTED;
    }
    HRESULT GetDeviceInfo(LPDIDEVICEINSTANCEA pdidi) override {
        (void)pdidi;
        return DIERR_UNSUPPORTED;
    }
    HRESULT RunControlPanel(HWND hwndOwner, DWORD dwFlags) override {
        (void)hwndOwner;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT Initialize(HINSTANCE hinst, DWORD dwVersion, REFGUID rguid) override {
        (void)hinst;
        (void)dwVersion;
        (void)rguid;
        return DI_OK; // initialized at CreateDevice
    }

    // --- force-feedback / file / semantics families: explicit failures ------
    HRESULT CreateEffect(REFGUID rguid, LPCDIEFFECT lpeff,
                         LPDIRECTINPUTEFFECT* ppdeff, LPUNKNOWN punkOuter) override {
        (void)rguid;
        (void)lpeff;
        (void)ppdeff;
        (void)punkOuter;
        return DIERR_UNSUPPORTED;
    }
    HRESULT EnumEffects(LPDIENUMEFFECTSCALLBACKA lpCallback, LPVOID pvRef,
                        DWORD dwEffType) override {
        (void)lpCallback;
        (void)pvRef;
        (void)dwEffType;
        return DIERR_UNSUPPORTED;
    }
    HRESULT GetEffectInfo(LPDIEFFECTINFOA pdei, REFGUID rguid) override {
        (void)pdei;
        (void)rguid;
        return DIERR_UNSUPPORTED;
    }
    HRESULT GetForceFeedbackState(LPDWORD pdwOut) override {
        if (pdwOut)
            *pdwOut = 0; // a mouse has no force feedback state
        return DI_OK;
    }
    HRESULT SendForceFeedbackCommand(DWORD dwFlags) override {
        (void)dwFlags;
        return DIERR_UNSUPPORTED; // no effects exist on this device
    }
    HRESULT EnumCreatedEffectObjects(LPDIENUMCREATEDEFFECTOBJECTSCALLBACK lpCallback,
                                     LPVOID pvRef, DWORD fl) override {
        (void)lpCallback;
        (void)pvRef;
        (void)fl;
        return DI_OK; // zero created effects: accurate for a mouse
    }
    HRESULT Escape(LPDIEFFESCAPE pesc) override {
        (void)pesc;
        return DIERR_UNSUPPORTED;
    }
    HRESULT Poll() override {
        return live() ? DI_OK : DIERR_NOTACQUIRED;
    }
    HRESULT SendDeviceData(DWORD cbObjectData, LPCDIDEVICEOBJECTDATA rgdod,
                           LPDWORD pdwInOut, DWORD fl) override {
        (void)cbObjectData;
        (void)rgdod;
        (void)pdwInOut;
        (void)fl;
        return DIERR_UNSUPPORTED;
    }
    HRESULT EnumEffectsInFile(LPCSTR lpszFileName, LPDIENUMEFFECTSINFILECALLBACK pec,
                              LPVOID pvRef, DWORD dwFlags) override {
        (void)lpszFileName;
        (void)pec;
        (void)pvRef;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT WriteEffectToFile(LPCSTR lpszFileName, DWORD dwEntries,
                              LPDIFILEEFFECT rgDiFileEft, DWORD dwFlags) override {
        (void)lpszFileName;
        (void)dwEntries;
        (void)rgDiFileEft;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT BuildActionMap(LPDIACTIONFORMATA lpdiaf, LPCSTR lpszUserName,
                           DWORD dwFlags) override {
        (void)lpdiaf;
        (void)lpszUserName;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT SetActionMap(LPDIACTIONFORMATA lpdiaf, LPCSTR lpszUserName,
                         DWORD dwFlags) override {
        (void)lpdiaf;
        (void)lpszUserName;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT GetImageInfo(LPDIDEVICEIMAGEINFOHEADERA lpdiDevImageInfoHeader) override {
        (void)lpdiDevImageInfoHeader;
        return DIERR_UNSUPPORTED;
    }

  public:
    void note_event(const SDL_Event* ev) {
        switch (ev->type) {
        case SDL_EVENT_MOUSE_MOTION:
            // RELATIVE axes: xrel/yrel (motion.x/y is absolute and must not
            // feed DirectInput deltas).
            dx += (long)ev->motion.xrel;
            dy += (long)ev->motion.yrel;
            if (live()) {
                if (ev->motion.xrel != 0.f)
                    push_record(DIMOFS_X, (DWORD)(int)ev->motion.xrel);
                if (ev->motion.yrel != 0.f)
                    push_record(DIMOFS_Y, (DWORD)(int)ev->motion.yrel);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            unsigned idx = 0;
            switch (ev->button.button) {
            case SDL_BUTTON_LEFT:   idx = 0; break;
            case SDL_BUTTON_RIGHT:  idx = 1; break;
            case SDL_BUTTON_MIDDLE: idx = 2; break;
            default:               return;
            }
            const bool down = (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            buttons[idx] = down ? 0xff : 0x00;
            if (live())
                push_record(DIMOFS_BUTTON0 + idx, down ? 0xffu : 0x00u);
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            const long notches =
                (long)(ev->wheel.y < 0.f ? ev->wheel.y - 0.5f : ev->wheel.y + 0.5f);
            dz += notches * 120; // WHEEL_DELTA units (client divides by 120)
            if (live() && notches != 0)
                push_record(DIMOFS_Z, (DWORD)(int)(notches * 120));
            break;
        }
        default:
            break;
        }
    }
};

namespace {

// ---------------------------------------------------------------------------
// IDirectInput8A factory: owns its GUID-registered instances' registry entry
// only through their CreateDevice/Release pairing.
// ---------------------------------------------------------------------------
struct Factory8 : public IDirectInput8A {
    Factory8* self_ = this;
    ULONG refs = 1;

    HRESULT QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        *ppvObject = nullptr;
        const bool self_ok = IsEqualGUID(riid, IID_IDirectInput8A);
        const bool unk_ok = IsEqualGUID(riid, k_iid_iunknown);
        if (!self_ok && !unk_ok) {
            if (ppvObject)
                *ppvObject = nullptr;
            return DIERR_NOINTERFACE;
        }
        if (ppvObject) {
            *ppvObject = (void*)this;
            (void)AddRef();
        }
        return DI_OK;
    }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override {
        if (refs == 0)
            return 0;
        const ULONG left = --refs;
        if (left == 0)
            delete this;
        return left;
    }
    HRESULT CreateDevice(REFGUID rguid, LPDIRECTINPUTDEVICE8A* lplpDirectInputDevice,
                         LPUNKNOWN pUnkOuter) override {
        if (!lplpDirectInputDevice) return E_POINTER;
        *lplpDirectInputDevice = nullptr;
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        if (!IsEqualGUID(rguid, GUID_SysMouse))
            return DIERR_DEVICENOTREG;
        SysMouse* dev = new (std::nothrow) SysMouse;
        if (!dev)
            return DIERR_OUTOFMEMORY;
        if (!lplpDirectInputDevice) {
            dev->Release(); // refs reaches 0: deletes and unregisters
            return DI_OK;
        }
        di_add(dev);
        *lplpDirectInputDevice = dev;
        return DI_OK;
    }
    HRESULT EnumDevices(DWORD dwDevType, LPDIENUMDEVICESCALLBACKA lpCallback, LPVOID pvRef,
                        DWORD dwFlags) override {
        (void)dwDevType;
        (void)lpCallback;
        (void)pvRef;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT GetDeviceStatus(REFGUID rguidInstance) override {
        return IsEqualGUID(rguidInstance, GUID_SysMouse) ? DI_OK
                                                         : DIERR_DEVICENOTREG;
    }
    HRESULT RunControlPanel(HWND hwndOwner, DWORD dwFlags) override {
        (void)hwndOwner;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT Initialize(HINSTANCE hinst, DWORD dwVersion) override {
        (void)hinst;
        (void)dwVersion;
        return DI_OK;
    }
    HRESULT FindDevice(REFGUID rguid, LPCSTR pszName, LPGUID pguidInstance) override {
        (void)rguid;
        (void)pszName;
        if (!pguidInstance)
            return DIERR_INVALIDPARAM;
        *pguidInstance = GUID_SysMouse;
        return DI_OK;
    }
    HRESULT EnumDevicesBySemantics(LPCSTR ptszUserName, LPDIACTIONFORMATA lpdiActionFormat,
                                   LPDIENUMDEVICESBYSEMANTICSCBA lpCallback, LPVOID pvRef,
                                   DWORD dwFlags) override {
        (void)ptszUserName;
        (void)lpdiActionFormat;
        (void)lpCallback;
        (void)pvRef;
        (void)dwFlags;
        return DIERR_UNSUPPORTED;
    }
    HRESULT ConfigureDevices(LPDICONFIGUREDEVICESCALLBACK lpdiCallback,
                             LPDICONFIGUREDEVICESPARAMSA lpdiCDParams, DWORD dwFlags,
                             LPVOID pvRefData) override {
        (void)lpdiCallback;
        (void)lpdiCDParams;
        (void)dwFlags;
        (void)pvRefData;
        return DIERR_UNSUPPORTED;
    }
};

} // anonymous namespace

// Pump hook: feed one SDL mouse event to every live SysMouse instance.
extern "C" void win32_dinput_note_event(const SDL_Event* ev) {
    for (auto* base : g_live_devices)
        static_cast<SysMouse*>(base)->note_event(ev);
}

// DirectInput8Create: the retail entry point from dinput8.lib.
HRESULT WINAPI DirectInput8Create(HINSTANCE hinst, DWORD dwVersion, REFIID riid,
                                  LPVOID* lplpDirectInput, LPUNKNOWN punkOuter) {
    (void)hinst;
    if (!lplpDirectInput) return E_POINTER;
    *lplpDirectInput = nullptr;
    if (punkOuter) return CLASS_E_NOAGGREGATION;
    if (dwVersion != 0x0800)
        return DIERR_OLDDIRECTINPUTVERSION;
    if (!IsEqualGUID(riid, IID_IDirectInput8A))
        return DIERR_INVALIDPARAM;
    Factory8* f = new (std::nothrow) Factory8;
    if (!f)
        return DIERR_OUTOFMEMORY;
    if (lplpDirectInput)
        *lplpDirectInput = f;
    else
        f->Release();
    return DI_OK;
}
