#pragma once

#include "dpnet_session.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

namespace fl_port
{
    // DPNet is pumped by the thread that owns the DirectPlay interface.
    class UdpTransport final : public DPNet::ITransport
    {
    public:
        UdpTransport() = default;
        UdpTransport(const UdpTransport&) = delete;
        UdpTransport& operator=(const UdpTransport&) = delete;
        ~UdpTransport() override { Close(); }

        bool Open(std::uint16_t requestedPort)
        {
            Close();
            Fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_UDP);
            if (Fd < 0)
                return false;

            sockaddr_in local{};
            local.sin_family = AF_INET;
            local.sin_port = htons(requestedPort);
            const int enabled = 1;
            socklen_t size = sizeof(local);
            if (setsockopt(Fd, SOL_SOCKET, SO_BROADCAST, &enabled, sizeof(enabled)) != 0 ||
                bind(Fd, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0 ||
                getsockname(Fd, reinterpret_cast<sockaddr*>(&local), &size) != 0)
            {
                Close();
                return false;
            }
            Port = ntohs(local.sin_port);
            return true;
        }

        void Close()
        {
            if (Fd >= 0)
                close(Fd);
            Fd = -1;
            Port = 0;
        }

        std::uint16_t BoundPort() const { return Port; }

        void SendTo(const DPNet::FAddress& to, const std::uint8_t* data, std::size_t size) override
        {
            if (Fd < 0 || to.Family != 4)
                return;

            sockaddr_in remote{};
            remote.sin_family = AF_INET;
            remote.sin_port = htons(to.Port);
            std::memcpy(&remote.sin_addr, to.Ip.data(), sizeof(remote.sin_addr));
            ssize_t sent;
            do
            {
                sent = sendto(Fd, data, size, 0, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote));
            }
            while (sent < 0 && errno == EINTR);
            // A dropped datagram is handled by DPNet's normal retransmission policy.
        }

        template <typename HandleDatagram>
        void Drain(HandleDatagram&& handle)
        {
            std::uint8_t buffer[65535];
            // Leave time for the game tick and timer processing with queued traffic.
            for (unsigned i = 0; Fd >= 0 && i < 128; ++i)
            {
                sockaddr_in remote{};
                socklen_t size = sizeof(remote);
                const ssize_t received = recvfrom(Fd, buffer, sizeof(buffer), 0,
                                                   reinterpret_cast<sockaddr*>(&remote), &size);
                if (received < 0)
                {
                    if (errno == EINTR)
                        continue;
                    break;
                }
                DPNet::FAddress sender{};
                std::memcpy(sender.Ip.data(), &remote.sin_addr, sizeof(remote.sin_addr));
                sender.Port = ntohs(remote.sin_port);
                handle(sender, buffer, static_cast<std::size_t>(received));
            }
        }

    private:
        int Fd = -1;
        std::uint16_t Port = 0;
    };
}
