#include <unknwn.h>   // IID_IUnknown
#include <dplay8.h>   // IDirectPlay8Client + DPNMSG_* / DPNA_* / DPNSUCCESS_* vocabulary

#include "native_dp_udp.h"

#include "portable_utf16.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <netdb.h>
#include <mmsystem.h> // timeGetTime: the same ms clock CDPClient uses

namespace {

bool GuidEqual(const GUID& a, const GUID& b) {
    return a.Data1 == b.Data1 && a.Data2 == b.Data2 && a.Data3 == b.Data3 &&
           std::memcmp(a.Data4, b.Data4, 8) == 0;
}

DPNet::FGuid ToFGuid(const GUID& g) {
    DPNet::FGuid f;
    f.Data1 = g.Data1;
    f.Data2 = g.Data2;
    f.Data3 = g.Data3;
    std::memcpy(f.Data4, g.Data4, 8);
    return f;
}
GUID FromFGuid(const DPNet::FGuid& f) {
    GUID g{};
    g.Data1 = f.Data1;
    g.Data2 = f.Data2;
    g.Data3 = f.Data3;
    std::memcpy(g.Data4, f.Data4, 8);
    return g;
}

constexpr std::uint16_t DefaultDirectPlayPort = 2302;
constexpr std::uint16_t DefaultFreelancerPort = 14041;

bool AddressToEndpoint(IDirectPlay8Address* address, DPNet::FAddress& out, bool allowBroadcast) {
    DWORD port = DefaultDirectPlayPort, size = sizeof(port), type = DPNA_DATATYPE_DWORD;
    const HRESULT portStatus = address->GetComponentByName(L"port", &port, &size, &type);
    if ((FAILED(portStatus) && portStatus != DPNERR_DOESNOTEXIST) ||
        type != DPNA_DATATYPE_DWORD || size != sizeof(port) || !port || port > UINT16_MAX)
        return false;
    const auto udpPort = static_cast<std::uint16_t>(port);

    wchar_t host[256]{};
    size = sizeof(host);
    const HRESULT hostStatus = address->GetComponentByName(L"hostname", host, &size, &type);
    if (hostStatus == DPNERR_DOESNOTEXIST && allowBroadcast) {
        out = DPNet::FAddress::Ipv4(255, 255, 255, 255, udpPort);
        return true;
    }
    if (FAILED(hostStatus) || type != DPNA_DATATYPE_STRING || size > sizeof(host) ||
        size < sizeof(wchar_t) || size % sizeof(wchar_t) != 0 ||
        host[size / sizeof(wchar_t) - 1] || !host[0])
        return false;
    const std::wstring_view wide(host);
    if (std::any_of(wide.begin(), wide.end(), [](wchar_t c) { return c < 0 || c > 127; }))
        return false;
    const std::string name(wide.begin(), wide.end());
    sockaddr_in numeric{};
    if (inet_pton(AF_INET, name.c_str(), &numeric.sin_addr) != 1) {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* addresses = nullptr;
        if (getaddrinfo(name.c_str(), nullptr, &hints, &addresses) != 0)
            return false;
        std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> resolved(addresses, freeaddrinfo);
        numeric = *reinterpret_cast<const sockaddr_in*>(addresses->ai_addr);
    }
    out = {};
    out.Port = udpPort;
    std::memcpy(out.Ip.data(), &numeric.sin_addr, sizeof(numeric.sin_addr));
    return true;
}

bool Reached(std::uint32_t now, std::uint32_t deadline) {
    return static_cast<std::int32_t>(now - deadline) >= 0;
}

struct ReleaseAddress {
    void operator()(IDirectPlay8Address* address) const { address->Release(); }
};

class NativeDP8Client final : public IDirectPlay8Client, private DPNet::IClientEvents {
public:
    // ---- IUnknown --------------------------------------------------------
    HRESULT QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        *ppvObject = nullptr;
        if (GuidEqual(riid, IID_IUnknown) || GuidEqual(riid, IID_IDirectPlay8Client)) {
            *ppvObject = static_cast<IDirectPlay8Client*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG AddRef() override { return ++Refs_; }
    ULONG Release() override {
        const ULONG n = --Refs_;
        if (n == 0) delete this;
        return n;
    }

    // ---- IDirectPlay8Client ---------------------------------------------
    HRESULT Initialize(PVOID pvUserContext, PFNDPNMESSAGEHANDLER pfn, DWORD dwFlags) override {
        if (!pfn) return DPNERR_INVALIDPOINTER;
        if (MsgHandler_) return DPNERR_ALREADYINITIALIZED;
        (void)dwFlags;
        UserContext_ = pvUserContext;
        MsgHandler_ = pfn;
        return S_OK;
    }

    HRESULT EnumServiceProviders(const GUID*, const GUID*, DPN_SERVICE_PROVIDER_INFO*,
                                 PDWORD, PDWORD, DWORD) override { return E_NOTIMPL; }

    HRESULT EnumHosts(PDPN_APPLICATION_DESC desc, IDirectPlay8Address* host,
                      IDirectPlay8Address*, PVOID input, DWORD inputSize, DWORD count,
                      DWORD retry, DWORD timeout, PVOID context, DPNHANDLE* handle,
                      DWORD flags) override {
        if (!desc || !handle || (inputSize && !input)) return E_INVALIDARG;
        if (flags & DPNENUMHOSTS_SYNC) return E_NOTIMPL;
        if (!MsgHandler_) return DPNERR_UNINITIALIZED;

        EnumSchedule schedule;
        schedule.Target = DPNet::FAddress::Ipv4(255, 255, 255, 255, DefaultDirectPlayPort);
        if (host && !AddressToEndpoint(host, schedule.Target, true))
            return DPNERR_ADDRESSING;
        schedule.Broadcast = schedule.Target ==
            DPNet::FAddress::Ipv4(255, 255, 255, 255, DefaultDirectPlayPort);
        schedule.App = ToFGuid(desc->guidApplication);
        if (inputSize) {
            const auto* data = static_cast<const uint8_t*>(input);
            schedule.Data.assign(data, data + inputSize);
        }
        schedule.UserContext = context;
        schedule.Remaining = count ? count : 1;
        schedule.Interval = retry ? std::min(retry, DWORD(0x7fffffff)) : 1000;
        schedule.ResponseTime = timeout ? std::min(timeout, DWORD(0x7fffffff)) : schedule.Interval;
        schedule.NextSend = Now();
        if (!OpenSocket()) return DPNERR_ADDRESSING;
        *handle = NextHandle();
        Enums_.emplace(*handle, std::move(schedule));
        return DPNSUCCESS_PENDING;
    }

    HRESULT CancelAsyncOperation(DPNHANDLE handle, DWORD flags) override {
        if (flags & (DPNCANCEL_ENUM | DPNCANCEL_ALL_OPERATIONS)) {
            while (!Enums_.empty())
                StopEnum(Enums_.begin()->first, DPNERR_ABORTED);
        } else if (Enums_.count(handle)) {
            StopEnum(handle, DPNERR_ABORTED);
        }
        if ((flags & (DPNCANCEL_CONNECT | DPNCANCEL_ALL_OPERATIONS)) || handle == ConnectHandle_)
            CancelConnect();
        return S_OK;
    }

    HRESULT Connect(const DPN_APPLICATION_DESC* pdnAppDesc, IDirectPlay8Address* pHostAddr,
                    IDirectPlay8Address*, const DPN_SECURITY_DESC*,
                    const DPN_SECURITY_CREDENTIALS*, const void* pvUserConnectData,
                    DWORD dwUserConnectDataSize, void*, DPNHANDLE* phAsyncHandle,
                    DWORD) override {
        if (!pdnAppDesc || !pHostAddr || !phAsyncHandle || (dwUserConnectDataSize && !pvUserConnectData))
            return E_INVALIDARG;
        if (!MsgHandler_) return DPNERR_UNINITIALIZED;
        if (ConnectHandle_ || Client_->GetState() == DPNet::FClient::EState::Connected)
            return DPNERR_ALREADYCONNECTED;
        DPNet::FAddress host;
        if (!AddressToEndpoint(pHostAddr, host, false))
            return DPNERR_ADDRESSING;

        DPNet::FConnectRequest request;
        request.Application = ToFGuid(pdnAppDesc->guidApplication);
        request.Instance = ToFGuid(pdnAppDesc->guidInstance);
        request.bHasPassword = pdnAppDesc->pwszPassword && *pdnAppDesc->pwszPassword;
        if (request.bHasPassword)
            request.Password = PortableUtf16::Encode(pdnAppDesc->pwszPassword);
        if (dwUserConnectDataSize) {
            const auto* data = static_cast<const uint8_t*>(pvUserConnectData);
            request.ConnectData.assign(data, data + dwUserConnectDataSize);
        }
        if (!OpenSocket()) return DPNERR_ADDRESSING;
        if (Client_->GetState() != DPNet::FClient::EState::Idle)
            ResetClient();
        const auto sessionId = std::random_device{}();
        ConnectHandle_ = NextHandle();
        *phAsyncHandle = ConnectHandle_;
        if (!Client_->Connect(host, request, sessionId ? sessionId : 1, Now())) {
            ConnectHandle_ = 0;
            *phAsyncHandle = 0;
            return DPNERR_NOTREADY;
        }
        return DPNSUCCESS_PENDING;
    }

    HRESULT Send(const DPN_BUFFER_DESC* prgBufferDesc, DWORD cBufferDesc, DWORD dwTimeOut,
                 void* context, DPNHANDLE* phAsyncHandle, DWORD dwFlags) override {
        if (dwFlags & DPNSEND_SYNC) return E_NOTIMPL;
        if (!prgBufferDesc || !cBufferDesc) return DPNERR_INVALIDPOINTER;
        (void)dwTimeOut;
        std::vector<uint8_t> data;
        for (DWORD i = 0; i < cBufferDesc; ++i) {
            if (!prgBufferDesc[i].pBufferData) return DPNERR_INVALIDPOINTER;
            data.insert(data.end(), prgBufferDesc[i].pBufferData,
                        prgBufferDesc[i].pBufferData + prgBufferDesc[i].dwBufferSize);
        }
        uint64_t handle = 0;
        if (!Client_->Send(data.data(), data.size(), dwFlags, context, &handle, Now()))
            return DPNERR_NOCONNECTION;
        if (phAsyncHandle) *phAsyncHandle = static_cast<DPNHANDLE>(handle);
        return DPNSUCCESS_PENDING;
    }

    HRESULT GetSendQueueInfo(DWORD* messages, DWORD* bytes, DWORD) override {
        if (!messages && !bytes) return E_POINTER;
        DWORD messageCount = 0, byteCount = 0;
        Client_->GetSendQueueInfo(messageCount, byteCount);
        if (messages) *messages = messageCount;
        if (bytes) *bytes = byteCount;
        return S_OK;
    }

    HRESULT GetApplicationDesc(DPN_APPLICATION_DESC*, DWORD*, DWORD) override { return DPNERR_UNSUPPORTED; }
    HRESULT SetClientInfo(const DPN_PLAYER_INFO*, PVOID, DPNHANDLE*, DWORD) override { return DPNERR_UNSUPPORTED; }
    HRESULT GetServerInfo(DPN_PLAYER_INFO*, DWORD*, DWORD) override { return DPNERR_UNSUPPORTED; }
    HRESULT GetServerAddress(IDirectPlay8Address**, DWORD) override { return DPNERR_UNSUPPORTED; }

    HRESULT Close(DWORD flags) override {
        CancelAsyncOperation(0, DPNCANCEL_ALL_OPERATIONS);
        Closing_ = true;
        Client_->Close(Now());
        if (!(flags & DPNCLOSE_IMMEDIATE)) {
            using Clock = std::chrono::steady_clock;
            const auto limit = Clock::now() + std::chrono::milliseconds(100);
            while (Client_->GetState() == DPNet::FClient::EState::Connected && Clock::now() < limit) {
                Pump();
                if (Client_->GetState() == DPNet::FClient::EState::Connected)
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        Transport_.Close();
        ResetClient();
        Closing_ = false;
        return S_OK;
    }

    HRESULT ReturnBuffer(DPNHANDLE handle, DWORD) override {
        return ReceiveBuffers_.erase(handle) ? S_OK : DPNERR_INVALIDHANDLE;
    }

    HRESULT GetCaps(DPN_CAPS* pdpCaps, DWORD) override {
        if (!pdpCaps) return DPNERR_INVALIDPOINTER;
        pdpCaps->dwSize = sizeof(DPN_CAPS); // game passes a zeroed struct and ignores contents
        return S_OK;
    }
    HRESULT SetCaps(const DPN_CAPS*, DWORD) override { return S_OK; }
    HRESULT SetSPCaps(const GUID*, const DPN_SP_CAPS*, DWORD) override { return DPNERR_UNSUPPORTED; }
    HRESULT GetSPCaps(const GUID*, DPN_SP_CAPS*, DWORD) override { return DPNERR_UNSUPPORTED; }

    // Feeds CDPClient's m_dwRoundTripTime and the per-receive ConnInfo read.
    HRESULT GetConnectionInfo(DPN_CONNECTION_INFO* pdpConnectionInfo, DWORD) override {
        if (!pdpConnectionInfo) return DPNERR_INVALIDPOINTER;
        if (Client_->GetState() != DPNet::FClient::EState::Connected)
            return DPNERR_NOCONNECTION;
        const auto& stats = Client_->GetLinkStats();
        *pdpConnectionInfo = {};
        pdpConnectionInfo->dwSize = sizeof(DPN_CONNECTION_INFO);
        pdpConnectionInfo->dwRoundTripLatencyMS = stats.RttMs;
        pdpConnectionInfo->dwPacketsRetried = static_cast<DWORD>(std::min<uint64_t>(stats.FramesRetried, UINT32_MAX));
        pdpConnectionInfo->dwPacketsDropped = static_cast<DWORD>(std::min<uint64_t>(stats.FramesDropped, UINT32_MAX));
        pdpConnectionInfo->dwMessagesReceived = static_cast<DWORD>(std::min<uint64_t>(stats.MessagesReceived, UINT32_MAX));
        return S_OK;
    }

    HRESULT RegisterLobby(DPNHANDLE, IDirectPlay8LobbiedApplication*, DWORD) override {
        // No lobby: succeed quietly so the game's lobby probe stays inert.
        return S_OK;
    }

    // ---- DPNet::IClientEvents (synchronous, from Pump/OnDatagram) --------

    void ClientEnumResponse(const DPNet::FAddress& From, const DPNet::FEnumResponse& Response,
                            uint32_t RoundTripMs) override {
        const auto query = std::find_if(Queries_.begin(), Queries_.end(), [&](auto entry) {
            return entry.first == Response.EnumPayload;
        });
        if (query == Queries_.end()) return;
        const auto schedule = Enums_.find(query->second);
        if (schedule == Enums_.end()) return;

        void* address = nullptr;
        if (FAILED(CoCreateInstance(CLSID_DirectPlay8Address, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IDirectPlay8Address, &address)))
            return;
        const std::unique_ptr<IDirectPlay8Address, ReleaseAddress> sender(
            static_cast<IDirectPlay8Address*>(address));
        const auto url = From.Url();
        std::wstring wide(url.begin(), url.end());
        if (FAILED(sender->BuildFromURLW(wide.data()))) return;
        std::wstring name = PortableUtf16::Decode(Response.SessionName);
        DPN_APPLICATION_DESC desc{};
        desc.dwSize = sizeof(desc);
        desc.dwFlags = Response.Flags | DPNSESSION_CLIENT_SERVER;
        desc.guidApplication = FromFGuid(Response.Application);
        desc.guidInstance = FromFGuid(Response.Instance);
        desc.dwMaxPlayers = Response.MaxPlayers;
        desc.dwCurrentPlayers = Response.CurrentPlayers;
        desc.pwszSessionName = name.data();

        DPNMSG_ENUM_HOSTS_RESPONSE msg{};
        msg.dwSize = sizeof(msg);
        msg.pAddressSender = sender.get();
        msg.pAddressDevice = nullptr;
        msg.pApplicationDescription = &desc;
        msg.pvResponseData = Response.UserData.empty() ? nullptr : const_cast<uint8_t*>(Response.UserData.data());
        msg.dwResponseDataSize = static_cast<DWORD>(Response.UserData.size());
        msg.pvUserContext = schedule->second.UserContext;
        msg.dwRoundTripLatencyMS = RoundTripMs;
        Invoke(DPN_MSGID_ENUM_HOSTS_RESPONSE, &msg);
    }

    void ClientConnectComplete(uint32_t Result, const DPNet::FBytes&) override {
        DispatchConnectResult(Result);
    }

    void ClientReceive(DPNet::FBytes&& data) override {
        if (Closing_ || data.empty()) return;
        do { ++NextBufferHandle_; } while (!NextBufferHandle_ || ReceiveBuffers_.count(NextBufferHandle_));
        const auto handle = NextBufferHandle_;
        auto& held = ReceiveBuffers_.emplace(handle, std::move(data)).first->second;
        DPNMSG_RECEIVE message{sizeof(message), 0, nullptr, held.data(),
                               static_cast<DWORD>(held.size()), handle, 0};
        if (Invoke(DPN_MSGID_RECEIVE, &message) != DPNSUCCESS_PENDING)
            ReceiveBuffers_.erase(handle);
    }

    void ClientSendComplete(uint64_t handle, void* context, bool ok, uint32_t time) override {
        DPNMSG_SEND_COMPLETE message{};
        message.dwSize = sizeof(message);
        message.hAsyncOp = static_cast<DPNHANDLE>(handle);
        message.pvUserContext = context;
        message.hResultCode = ok ? S_OK : E_FAIL;
        message.dwSendTime = time;
        Invoke(DPN_MSGID_SEND_COMPLETE, &message);
    }

    void ClientTerminated(bool byHost, const DPNet::FBytes& data, DPNet::ECloseReason) override {
        if (Closing_) return;
        DPNMSG_TERMINATE_SESSION message{};
        message.dwSize = sizeof(message);
        message.hResultCode = byHost ? DPNERR_HOSTTERMINATEDSESSION : DPNERR_CONNECTIONLOST;
        message.pvTerminateData = const_cast<uint8_t*>(data.data());
        message.dwTerminateDataSize = static_cast<DWORD>(data.size());
        Invoke(DPN_MSGID_TERMINATE_SESSION, &message);
    }

public:
    void Pump() {
        const auto now = Now();
        for (auto it = Enums_.begin(); it != Enums_.end();) {
            const auto current = it++;
            const auto handle = current->first;
            auto& schedule = current->second;
            if (schedule.Remaining && Reached(now, schedule.NextSend)) {
                SendEnum(handle, schedule, schedule.Target, now);
                if (schedule.Broadcast) {
                    auto target = schedule.Target;
                    target.Port = DefaultFreelancerPort;
                    SendEnum(handle, schedule, target, now);
                }
                if (schedule.Remaining != UINT32_MAX) --schedule.Remaining;
                schedule.NextSend = now + (schedule.Remaining ? schedule.Interval : schedule.ResponseTime);
            } else if (!schedule.Remaining && Reached(now, schedule.NextSend)) {
                StopEnum(handle, S_OK);
            }
        }
        Transport_.Drain([this, now](const DPNet::FAddress& from, const uint8_t* data, std::size_t size) {
            Client_->OnDatagram(from, data, size, now);
        });
        Client_->Tick(now);
    }

    void SetSourcePort(uint16_t port) { SourcePort_ = port; }

private:
    struct EnumSchedule {
        DPNet::FAddress Target;
        DPNet::FGuid App{};
        DPNet::FBytes Data;
        void* UserContext = nullptr;
        uint32_t Remaining = 0;
        uint32_t Interval = 0;
        uint32_t ResponseTime = 0;
        uint32_t NextSend = 0;
        bool Broadcast = false;
    };

    static uint32_t Now() { return timeGetTime(); }

    bool OpenSocket() { return Transport_.BoundPort() || Transport_.Open(SourcePort_); }

    DPNHANDLE NextHandle() {
        do { ++NextHandle_; } while (!NextHandle_ || Enums_.count(NextHandle_) || ConnectHandle_ == NextHandle_);
        return NextHandle_;
    }

    void ResetClient() {
        Client_ = CreateSession();
        Queries_.clear();
    }

    std::unique_ptr<DPNet::FClient> CreateSession() {
        return std::make_unique<DPNet::FClient>(Transport_, static_cast<DPNet::IClientEvents&>(*this));
    }

    void SendEnum(DPNHANDLE handle, const EnumSchedule& schedule, const DPNet::FAddress& target, uint32_t now) {
        const auto payload = Client_->EnumHosts(target, schedule.App.IsZero() ? nullptr : &schedule.App,
                                                schedule.Data, now);
        Queries_.emplace_back(payload, handle);
        if (Queries_.size() > 64) Queries_.pop_front();
    }

    HRESULT Invoke(DWORD id, void* data) {
        return MsgHandler_ ? MsgHandler_(UserContext_, id, data) : DPNERR_UNINITIALIZED;
    }

    void DispatchConnectResult(uint32_t result) {
        const auto handle = ConnectHandle_;
        if (!handle || Closing_) return;
        ConnectHandle_ = 0;
        DPNMSG_CONNECT_COMPLETE message{};
        message.dwSize = sizeof(message);
        message.hResultCode = static_cast<HRESULT>(result);
        message.hAsyncOp = handle;
        Invoke(DPN_MSGID_CONNECT_COMPLETE, &message);
        Complete(handle, nullptr, message.hResultCode);
    }

    void CancelConnect() {
        if (!ConnectHandle_) return;
        DispatchConnectResult(DPNERR_ABORTED);
        Client_->Close(Now());
        ResetClient();
    }

    void StopEnum(DPNHANDLE handle, HRESULT result) {
        const auto found = Enums_.find(handle);
        if (found == Enums_.end()) return;
        void* context = found->second.UserContext;
        Enums_.erase(found);
        std::erase_if(Queries_, [&](auto entry) { return entry.second == handle; });
        Complete(handle, context, result);
    }

    void Complete(DPNHANDLE handle, void* context, HRESULT result) {
        DPNMSG_ASYNC_OP_COMPLETE complete{};
        complete.dwSize = sizeof(complete);
        complete.hAsyncOp = handle;
        complete.pvUserContext = context;
        complete.hResultCode = result;
        Invoke(DPN_MSGID_ASYNC_OP_COMPLETE, &complete);
    }

    std::atomic<ULONG> Refs_{1};
    PFNDPNMESSAGEHANDLER MsgHandler_ = nullptr;
    void* UserContext_ = nullptr;
    fl_port::UdpTransport Transport_;
    uint16_t SourcePort_ = 0;
    std::unique_ptr<DPNet::FClient> Client_ = CreateSession();
    std::map<DPNHANDLE, EnumSchedule> Enums_;
    std::deque<std::pair<std::uint16_t, DPNHANDLE>> Queries_;
    bool Closing_ = false;
    DPNHANDLE ConnectHandle_ = 0;
    uint32_t NextHandle_ = 0;
    DPNHANDLE NextBufferHandle_ = 0;
    std::map<DPNHANDLE, DPNet::FBytes> ReceiveBuffers_;
};

} // anonymous namespace

namespace fl_port {

HRESULT create_directplay_client(REFIID iid, void** output) {
    if (!output) return E_POINTER;
    *output = nullptr;
    if (!GuidEqual(iid, IID_IUnknown) && !GuidEqual(iid, IID_IDirectPlay8Client))
        return E_NOINTERFACE;
    std::unique_ptr<NativeDP8Client> object(new (std::nothrow) NativeDP8Client());
    if (!object) return E_OUTOFMEMORY;
    *output = static_cast<IDirectPlay8Client*>(object.release()); // refcount starts at 1
    return S_OK;
}

void pump_directplay_client(IDirectPlay8Client* client) {
    if (auto* native = dynamic_cast<NativeDP8Client*>(client))
        native->Pump();
}

void set_directplay_client_source_port(IDirectPlay8Client* client, unsigned long port) {
    if (port <= UINT16_MAX) {
        if (auto* native = dynamic_cast<NativeDP8Client*>(client))
            native->SetSourcePort(static_cast<uint16_t>(port));
    }
}

} // namespace fl_port
