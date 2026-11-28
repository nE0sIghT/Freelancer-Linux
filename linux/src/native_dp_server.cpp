#include <unknwn.h>
#include <dplay8.h>
#include <mmsystem.h>

#include "native_dp_udp.h"
#include "portable_utf16.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iterator>
#include <limits>
#include <memory>
#include <thread>
#include <unordered_map>

namespace
{
    using namespace DPNet;

    FGuid ToWireGuid(const GUID& guid)
    {
        FGuid result{guid.Data1, guid.Data2, guid.Data3, {}};
        std::copy(std::begin(guid.Data4), std::end(guid.Data4), std::begin(result.Data4));
        return result;
    }

    FAppDesc ToWireDesc(const DPN_APPLICATION_DESC& desc)
    {
        FAppDesc result;
        result.Flags = desc.dwFlags;
        result.MaxPlayers = desc.dwMaxPlayers;
        if (desc.pwszSessionName)
            result.SessionName = PortableUtf16::Encode(desc.pwszSessionName);
        if (desc.pwszPassword)
            result.Password = PortableUtf16::Encode(desc.pwszPassword);
        result.Application = ToWireGuid(desc.guidApplication);
        result.Instance = ToWireGuid(desc.guidInstance);
        if (desc.pvApplicationReservedData && desc.dwApplicationReservedDataSize)
        {
            const auto* data = static_cast<const std::uint8_t*>(desc.pvApplicationReservedData);
            result.ApplicationReserved.assign(data, data + desc.dwApplicationReservedDataSize);
        }
        return result;
    }

    struct ReleaseAddress
    {
        void operator()(IDirectPlay8Address* value) const { value->Release(); }
    };

    HRESULT MakeAddress(const FAddress& endpoint, IDirectPlay8Address** output)
    {
        *output = nullptr;
        void* value = nullptr;
        const HRESULT created = CoCreateInstance(CLSID_DirectPlay8Address, nullptr, CLSCTX_INPROC_SERVER,
                                                  IID_IDirectPlay8Address, &value);
        if (FAILED(created))
            return created;
        std::unique_ptr<IDirectPlay8Address, ReleaseAddress> address(
            static_cast<IDirectPlay8Address*>(value));
        const auto url = endpoint.Url();
        std::wstring wide(url.begin(), url.end());
        const HRESULT parsed = address->BuildFromURLW(wide.data());
        if (SUCCEEDED(parsed))
            *output = address.release();
        return parsed;
    }

    class NativeDpServer final : public IDirectPlay8Server, private IServerEvents
    {
    public:
        HRESULT QueryInterface(REFIID id, void** output) override
        {
            if (!output)
                return E_POINTER;
            *output = nullptr;
            if (id != IID_IUnknown && id != IID_IDirectPlay8Server)
                return E_NOINTERFACE;
            *output = static_cast<IDirectPlay8Server*>(this);
            AddRef();
            return S_OK;
        }

        ULONG AddRef() override { return ++References; }

        ULONG Release() override
        {
            const ULONG remaining = --References;
            if (!remaining)
                delete this;
            return remaining;
        }

        HRESULT Initialize(void* context, PFNDPNMESSAGEHANDLER callback, DWORD) override
        {
            if (!callback)
                return E_POINTER;
            if (Callback)
                return DPNERR_ALREADYINITIALIZED;
            Context = context;
            Callback = callback;
            return S_OK;
        }

        HRESULT Host(const DPN_APPLICATION_DESC* desc, IDirectPlay8Address** devices, DWORD deviceCount,
                     const DPN_SECURITY_DESC*, const DPN_SECURITY_CREDENTIALS*, void*, DWORD) override try
        {
            if (!Callback)
                return DPNERR_UNINITIALIZED;
            if (Session)
                return DPNERR_ALREADYCONNECTED;
            if (!desc || !devices || deviceCount != 1 || !devices[0])
                return E_INVALIDARG;
            GUID provider{};
            if (FAILED(devices[0]->GetSP(&provider)) || provider != CLSID_DP8SP_TCPIP)
                return DPNERR_ADDRESSING;
            DWORD port = 2302, size = sizeof(port), type = DPNA_DATATYPE_DWORD;
            const HRESULT portStatus = devices[0]->GetComponentByName(L"port", &port, &size, &type);
            if ((portStatus != DPNERR_DOESNOTEXIST && FAILED(portStatus)) ||
                type != DPNA_DATATYPE_DWORD || size != sizeof(port) || port > UINT16_MAX)
                return DPNERR_ADDRESSING;

            auto config = ToWireDesc(*desc);
            auto session = std::make_unique<FServer>(Socket, static_cast<IServerEvents&>(*this));
            if (!Socket.Open(static_cast<std::uint16_t>(port)))
                return DPNERR_ADDRESSING;
            const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
            if (!session->Host(config, timeGetTime(), static_cast<std::uint64_t>(seed)))
            {
                Socket.Close();
                return DPNERR_NOTREADY;
            }
            Session = std::move(session);
            return S_OK;
        }
        catch (const std::bad_alloc&)
        {
            Socket.Close();
            return E_OUTOFMEMORY;
        }

        HRESULT SetApplicationDesc(const DPN_APPLICATION_DESC* desc, DWORD) override
        {
            if (!desc)
                return E_POINTER;
            if (Session)
                Session->SetApplicationDesc(ToWireDesc(*desc));
            return S_OK;
        }

        HRESULT GetLocalHostAddresses(IDirectPlay8Address** output, DWORD* count, DWORD) override
        {
            if (!count)
                return E_POINTER;
            if (!Session)
                return DPNERR_NOTHOST;
            if (*count < 1)
            {
                *count = 1;
                return DPNERR_BUFFERTOOSMALL;
            }
            if (!output)
                return E_POINTER;
            const auto status = MakeAddress(FAddress::Ipv4(0, 0, 0, 0, Socket.BoundPort()), output);
            *count = SUCCEEDED(status) ? 1 : 0;
            return status;
        }

        HRESULT GetClientAddress(DPNID player, IDirectPlay8Address** output, DWORD) override
        {
            if (!output)
                return E_POINTER;
            FAddress address;
            if (!Session || !Session->GetPlayerAddress(player, address))
                return DPNERR_INVALIDPLAYER;
            return MakeAddress(address, output);
        }

        HRESULT SendTo(DPNID player, const DPN_BUFFER_DESC* buffers, DWORD count, DWORD,
                       void* context, DPNHANDLE* operation, DWORD flags) override
        {
            if (!Session)
                return DPNERR_NOTHOST;
            if (!buffers || count != 1 || !buffers[0].pBufferData || !buffers[0].dwBufferSize)
                return E_INVALIDARG;
            if (flags & DPNSEND_SYNC)
                return E_NOTIMPL;
            std::uint64_t handle = 0;
            if (!Session->SendTo(player, buffers[0].pBufferData, buffers[0].dwBufferSize,
                                 flags, context, &handle, timeGetTime()))
                return DPNERR_INVALIDPLAYER;
            if (operation)
                *operation = static_cast<DPNHANDLE>(handle);
            return DPNSUCCESS_PENDING;
        }

        HRESULT DestroyClient(DPNID player, const void* data, DWORD size, DWORD) override
        {
            if (!Session)
                return DPNERR_NOTHOST;
            return Session->DestroyClient(player, static_cast<const std::uint8_t*>(data), size, timeGetTime())
                ? S_OK : DPNERR_INVALIDPLAYER;
        }

        HRESULT GetSendQueueInfo(DPNID player, DWORD* messages, DWORD* bytes, DWORD) override
        {
            if (!messages || !bytes)
                return E_POINTER;
            if (!Session || !Session->GetSendQueueInfo(player, *messages, *bytes))
                return DPNERR_INVALIDPLAYER;
            return S_OK;
        }

        HRESULT GetConnectionInfo(DPNID player, DPN_CONNECTION_INFO* info, DWORD) override
        {
            if (!info)
                return E_POINTER;
            if (info->dwSize != sizeof(*info))
                return E_INVALIDARG;
            const auto* stats = Session ? Session->GetLinkStats(player) : nullptr;
            if (!stats)
                return DPNERR_INVALIDPLAYER;
            *info = {};
            info->dwSize = sizeof(*info);
            info->dwRoundTripLatencyMS = stats->RttMs;
            info->dwMessagesReceived = Count(stats->MessagesReceived);
            info->dwPacketsRetried = Count(stats->FramesRetried);
            info->dwPacketsDropped = Count(stats->FramesDropped);
            return S_OK;
        }

        HRESULT ReturnBuffer(DPNHANDLE handle, DWORD) override
        {
            return Buffers.erase(handle) ? S_OK : DPNERR_INVALIDHANDLE;
        }

        HRESULT Close(DWORD flags) override
        {
            if (Session)
            {
                Session->Close(timeGetTime());
                if (!(flags & DPNCLOSE_IMMEDIATE))
                {
                    const auto limit = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
                    while (!Session->IsIdle() && std::chrono::steady_clock::now() < limit)
                    {
                        Pump();
                        if (!Session->IsIdle())
                            std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    }
                }
                Session.reset();
                Socket.Close();
            }
            return S_OK;
        }

        void Pump()
        {
            if (!Session)
                return;
            const auto now = timeGetTime();
            Socket.Drain([&](const FAddress& from, const std::uint8_t* bytes, std::size_t size) {
                Session->OnDatagram(from, bytes, size, now);
            });
            Session->Tick(now);
        }

        HRESULT EnumServiceProviders(const GUID*, const GUID*, DPN_SERVICE_PROVIDER_INFO*, DWORD*, DWORD*, DWORD) override { return E_NOTIMPL; }
        HRESULT CancelAsyncOperation(DPNHANDLE, DWORD) override { return E_NOTIMPL; }
        HRESULT GetApplicationDesc(DPN_APPLICATION_DESC*, DWORD*, DWORD) override { return E_NOTIMPL; }
        HRESULT SetServerInfo(const DPN_PLAYER_INFO*, void*, DPNHANDLE*, DWORD) override { return E_NOTIMPL; }
        HRESULT GetClientInfo(DPNID, DPN_PLAYER_INFO*, DWORD*, DWORD) override { return E_NOTIMPL; }
        HRESULT CreateGroup(const DPN_GROUP_INFO*, void*, void*, DPNHANDLE*, DWORD) override { return E_NOTIMPL; }
        HRESULT DestroyGroup(DPNID, void*, DPNHANDLE*, DWORD) override { return E_NOTIMPL; }
        HRESULT AddPlayerToGroup(DPNID, DPNID, void*, DPNHANDLE*, DWORD) override { return E_NOTIMPL; }
        HRESULT RemovePlayerFromGroup(DPNID, DPNID, void*, DPNHANDLE*, DWORD) override { return E_NOTIMPL; }
        HRESULT SetGroupInfo(DPNID, DPN_GROUP_INFO*, void*, DPNHANDLE*, DWORD) override { return E_NOTIMPL; }
        HRESULT GetGroupInfo(DPNID, DPN_GROUP_INFO*, DWORD*, DWORD) override { return E_NOTIMPL; }
        HRESULT EnumPlayersAndGroups(DPNID*, DWORD*, DWORD) override { return E_NOTIMPL; }
        HRESULT EnumGroupMembers(DPNID, DPNID*, DWORD*, DWORD) override { return E_NOTIMPL; }
        HRESULT GetPlayerContext(DPNID, void**, DWORD) override { return E_NOTIMPL; }
        HRESULT GetGroupContext(DPNID, void**, DWORD) override { return E_NOTIMPL; }
        HRESULT GetCaps(DPN_CAPS*, DWORD) override { return E_NOTIMPL; }
        HRESULT SetCaps(const DPN_CAPS*, DWORD) override { return E_NOTIMPL; }
        HRESULT SetSPCaps(const GUID*, const DPN_SP_CAPS*, DWORD) override { return E_NOTIMPL; }
        HRESULT GetSPCaps(const GUID*, DPN_SP_CAPS*, DWORD) override { return E_NOTIMPL; }
        HRESULT RegisterLobby(DPNHANDLE, IDirectPlay8LobbiedApplication*, DWORD) override { return E_NOTIMPL; }

    private:
        static DWORD Count(std::uint64_t value)
        {
            return static_cast<DWORD>(std::min<std::uint64_t>(value, std::numeric_limits<DWORD>::max()));
        }

        bool ServerEnumQuery(const FAddress& from, const FBytes& input, FBytes& response) override
        {
            IDirectPlay8Address* address = nullptr;
            if (FAILED(MakeAddress(from, &address)))
                return false;
            const std::unique_ptr<IDirectPlay8Address, ReleaseAddress> sender(address);
            DPNMSG_ENUM_HOSTS_QUERY message{};
            message.dwSize = sizeof(message);
            message.pAddressSender = sender.get();
            message.pvReceivedData = const_cast<std::uint8_t*>(input.data());
            message.dwReceivedDataSize = static_cast<DWORD>(input.size());
            message.dwMaxResponseDataSize = 1024;
            if (FAILED(Callback(Context, DPN_MSGID_ENUM_HOSTS_QUERY, &message)))
                return false;
            if (message.pvResponseData && message.dwResponseDataSize)
            {
                if (message.dwResponseDataSize > message.dwMaxResponseDataSize)
                    return false;
                const auto* data = static_cast<const std::uint8_t*>(message.pvResponseData);
                response.assign(data, data + message.dwResponseDataSize);
            }
            return true;
        }

        bool ServerIndicateConnect(const FAddress& from, const FPlayerConnectInfo& info,
                                   void*& player, FBytes& reply) override
        {
            IDirectPlay8Address* address = nullptr;
            if (FAILED(MakeAddress(from, &address)))
                return false;
            const std::unique_ptr<IDirectPlay8Address, ReleaseAddress> sender(address);
            DPNMSG_INDICATE_CONNECT message{};
            message.dwSize = sizeof(message);
            message.pAddressPlayer = sender.get();
            message.pvUserConnectData = const_cast<std::uint8_t*>(info.ConnectData.data());
            message.dwUserConnectDataSize = static_cast<DWORD>(info.ConnectData.size());
            const HRESULT result = Callback(Context, DPN_MSGID_INDICATE_CONNECT, &message);
            player = message.pvPlayerContext;
            if (message.pvReplyData && message.dwReplyDataSize)
            {
                const auto* data = static_cast<const std::uint8_t*>(message.pvReplyData);
                reply.assign(data, data + message.dwReplyDataSize);
            }
            return SUCCEEDED(result);
        }

        void ServerIndicatedConnectAborted(void* player) override
        {
            DPNMSG_INDICATED_CONNECT_ABORTED message{sizeof(message), player};
            Callback(Context, DPN_MSGID_INDICATED_CONNECT_ABORTED, &message);
        }

        void ServerCreatePlayer(std::uint32_t id, void* player) override
        {
            DPNMSG_CREATE_PLAYER message{sizeof(message), id, player};
            Callback(Context, DPN_MSGID_CREATE_PLAYER, &message);
        }

        void ServerDestroyPlayer(std::uint32_t id, void* player, std::uint32_t reason) override
        {
            DPNMSG_DESTROY_PLAYER message{sizeof(message), id, player, reason};
            Callback(Context, DPN_MSGID_DESTROY_PLAYER, &message);
        }

        void ServerReceive(std::uint32_t id, void* player, FBytes&& data) override
        {
            do { ++NextBuffer; } while (!NextBuffer || Buffers.count(NextBuffer));
            const auto handle = NextBuffer;
            auto& held = Buffers.emplace(handle, std::move(data)).first->second;
            DPNMSG_RECEIVE message{sizeof(message), id, player, held.data(),
                                   static_cast<DWORD>(held.size()), handle, 0};
            if (Callback(Context, DPN_MSGID_RECEIVE, &message) != DPNSUCCESS_PENDING)
                Buffers.erase(handle);
        }

        void ServerSendComplete(std::uint64_t handle, void* context, bool ok, std::uint32_t time) override
        {
            DPNMSG_SEND_COMPLETE message{};
            message.dwSize = sizeof(message);
            message.hAsyncOp = static_cast<DPNHANDLE>(handle);
            message.pvUserContext = context;
            message.hResultCode = ok ? S_OK : E_FAIL;
            message.dwSendTime = time;
            Callback(Context, DPN_MSGID_SEND_COMPLETE, &message);
        }

        std::atomic<ULONG> References{1};
        fl_port::UdpTransport Socket;
        std::unique_ptr<FServer> Session;
        std::unordered_map<DPNHANDLE, FBytes> Buffers;
        DPNHANDLE NextBuffer = 0;
        PFNDPNMESSAGEHANDLER Callback = nullptr;
        void* Context = nullptr;
    };
}

namespace fl_port
{
    HRESULT create_directplay_server(REFIID iid, void** output)
    {
        auto server = std::make_unique<NativeDpServer>();
        const HRESULT result = server->QueryInterface(iid, output);
        if (SUCCEEDED(result))
            server.release()->Release();
        return result;
    }

    void pump_directplay_server(IDirectPlay8Server* server)
    {
        if (auto* native = dynamic_cast<NativeDpServer*>(server))
            native->Pump();
    }
}
