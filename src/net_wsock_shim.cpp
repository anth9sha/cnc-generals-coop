#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <MinHook.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstring>
#include <vector>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

// Steam transport hooks implemented in net_steam.cpp
bool SteamNet_IsActive();
uint32_t SteamNet_GetVirtualLocalIpHostOrder();
bool SteamNet_SendUdp(uint32_t destIpHost, uint16_t destPortHost, const char* data, int len);
bool SteamNet_HasPendingUdp(uint16_t localPortHost);
bool SteamNet_PollUdp(uint16_t localPortHost, char* outBuf, int maxLen, int& outLen, uint32_t& outSrcIpHost, uint16_t& outSrcPortHost);
bool SteamNet_SendCoopMeta(const void* data, int len);
bool SteamNet_PollCoopMeta(std::vector<uint8_t>& outPacket);

static SOCKET(WSAAPI* g_origSocket)(int, int, int) = nullptr;
static int(WSAAPI* g_origBind)(SOCKET, const struct sockaddr*, int) = nullptr;
static int(WSAAPI* g_origSendTo)(SOCKET, const char*, int, int, const struct sockaddr*, int) = nullptr;
static int(WSAAPI* g_origRecvFrom)(SOCKET, char*, int, int, struct sockaddr*, int*) = nullptr;
static int(WSAAPI* g_origSelect)(int, fd_set*, fd_set*, fd_set*, const struct timeval*) = nullptr;
static struct hostent*(WSAAPI* g_origGetHostByName)(const char*) = nullptr;
static uint32_t(__thiscall* g_origGetLanIP)(void*) = nullptr;

static struct {
    SOCKET sock;
    uint16_t portHost;
} g_boundUdp[16];
static int g_boundUdpCount = 0;

// Discovered real LAN/Radmin peers for sideband UDP delivery (port 8091)
static uint32_t g_seenLanPeers[16] = {};
static int g_seenLanPeerCount = 0;
static SOCKET g_sidebandSock = INVALID_SOCKET;
static constexpr uint16_t kCoopSidebandPort = 8091;

static CRITICAL_SECTION g_sockCs;
static bool g_sockCsInit = false;

static void TrackUdpSocket(SOCKET s, uint16_t portHost) {
    EnterCriticalSection(&g_sockCs);
    for (int i = 0; i < g_boundUdpCount; ++i) {
        if (g_boundUdp[i].sock == s) {
            g_boundUdp[i].portHost = portHost;
            LeaveCriticalSection(&g_sockCs);
            return;
        }
    }
    if (g_boundUdpCount < 16) {
        g_boundUdp[g_boundUdpCount++] = {s, portHost};
    }
    LeaveCriticalSection(&g_sockCs);
}

static uint16_t GetTrackedPort(SOCKET s) {
    EnterCriticalSection(&g_sockCs);
    for (int i = 0; i < g_boundUdpCount; ++i) {
        if (g_boundUdp[i].sock == s) {
            uint16_t p = g_boundUdp[i].portHost;
            LeaveCriticalSection(&g_sockCs);
            return p;
        }
    }
    LeaveCriticalSection(&g_sockCs);
    return 0;
}

static void RecordSeenLanPeer(uint32_t ipHost) {
    if (ipHost == 0 || ipHost == 0xFFFFFFFFu || (ipHost & 0xFFu) == 0xFFu) return;
    if (g_coopConfig.virtualLocalIp != 0 && ipHost == g_coopConfig.virtualLocalIp) return;
    EnterCriticalSection(&g_sockCs);
    for (int i = 0; i < g_seenLanPeerCount; ++i) {
        if (g_seenLanPeers[i] == ipHost) {
            LeaveCriticalSection(&g_sockCs);
            return;
        }
    }
    if (g_seenLanPeerCount < 16) {
        g_seenLanPeers[g_seenLanPeerCount++] = ipHost;
    }
    LeaveCriticalSection(&g_sockCs);
}

static bool EnsureSidebandSocketLocked() {
    if (g_sidebandSock != INVALID_SOCKET) return true;
    SOCKET s = g_origSocket ? g_origSocket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)
                            : ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return false;

    BOOL bcast = TRUE;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));
    BOOL reuse = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
    u_long nonBlock = 1;
    ioctlsocket(s, FIONBIO, &nonBlock);
    BOOL connReset = FALSE;
    DWORD bytesRet = 0;
    WSAIoctl(s, SIO_UDP_CONNRESET, &connReset, sizeof(connReset), nullptr, 0, &bytesRet, nullptr, nullptr);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kCoopSidebandPort);
    if (g_coopConfig.netMode == CoopNetMode::LocalTestShim && g_coopConfig.virtualLocalIp != 0) {
        addr.sin_addr.s_addr = htonl(g_coopConfig.virtualLocalIp);
    } else {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    }

    int rc = g_origBind ? g_origBind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr))
                        : ::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (rc != 0) {
        CoopLog("CoopSideband: bind port %u failed (err=%d)", kCoopSidebandPort, WSAGetLastError());
        closesocket(s);
        return false;
    }
    g_sidebandSock = s;
    CoopLog("CoopSideband: bound UDP port %u (ip=0x%08X)",
            kCoopSidebandPort, ntohl(addr.sin_addr.s_addr));
    return true;
}

bool CoopSideband_SendToAll(const void* data, int len) {
    if (!data || len <= 0 || len > 1400) return false;
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive()) {
        return SteamNet_SendCoopMeta(data, len);
    }
    if (!g_sockCsInit) return false;
    EnterCriticalSection(&g_sockCs);
    if (!EnsureSidebandSocketLocked()) {
        LeaveCriticalSection(&g_sockCs);
        return false;
    }

    auto fnSend = g_origSendTo ? g_origSendTo : ::sendto;
    bool sentAny = false;

    if (g_coopConfig.netMode == CoopNetMode::LocalTestShim && g_coopConfig.peerCount > 0) {
        for (int i = 0; i < g_coopConfig.peerCount; ++i) {
            if (g_coopConfig.peerIps[i] == g_coopConfig.virtualLocalIp) continue;
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_port = htons(kCoopSidebandPort);
            dst.sin_addr.s_addr = htonl(g_coopConfig.peerIps[i]);
            fnSend(g_sidebandSock, reinterpret_cast<const char*>(data), len, 0,
                   reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
            sentAny = true;
        }
    } else {
        // Send to every discovered LAN/Radmin peer + subnet broadcast
        for (int i = 0; i < g_seenLanPeerCount; ++i) {
            sockaddr_in dst{};
            dst.sin_family = AF_INET;
            dst.sin_port = htons(kCoopSidebandPort);
            dst.sin_addr.s_addr = htonl(g_seenLanPeers[i]);
            fnSend(g_sidebandSock, reinterpret_cast<const char*>(data), len, 0,
                   reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
            sentAny = true;
        }
        sockaddr_in bcast{};
        bcast.sin_family = AF_INET;
        bcast.sin_port = htons(kCoopSidebandPort);
        bcast.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        fnSend(g_sidebandSock, reinterpret_cast<const char*>(data), len, 0,
               reinterpret_cast<const sockaddr*>(&bcast), sizeof(bcast));
        sentAny = true;
    }

    LeaveCriticalSection(&g_sockCs);
    return sentAny;
}

bool CoopSideband_Poll(std::vector<uint8_t>& outPacket, uint32_t& outSenderIpHost) {
    outSenderIpHost = 0;
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive()) {
        return SteamNet_PollCoopMeta(outPacket);
    }
    if (!g_sockCsInit) return false;
    EnterCriticalSection(&g_sockCs);
    if (!EnsureSidebandSocketLocked()) {
        LeaveCriticalSection(&g_sockCs);
        return false;
    }
    auto fnRecv = g_origRecvFrom ? g_origRecvFrom : ::recvfrom;
    uint8_t buf[1500];
    sockaddr_in from{};
    int fromLen = sizeof(from);
    int rc = fnRecv(g_sidebandSock, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                    reinterpret_cast<sockaddr*>(&from), &fromLen);
    LeaveCriticalSection(&g_sockCs);
    if (rc > 0) {
        uint32_t srcIp = ntohl(from.sin_addr.s_addr);
        if (g_coopConfig.virtualLocalIp != 0 && srcIp == g_coopConfig.virtualLocalIp) {
            return false; // ignore own loopback/broadcast echo
        }
        outSenderIpHost = srcIp;
        outPacket.assign(buf, buf + rc);
        return true;
    }
    return false;
}

static SOCKET WSAAPI Hook_socket(int af, int type, int protocol) {
    SOCKET s = g_origSocket(af, type, protocol);
    if (s != INVALID_SOCKET && type == SOCK_DGRAM) {
        BOOL newBehavior = FALSE;
        DWORD bytesReturned = 0;
        WSAIoctl(s, SIO_UDP_CONNRESET, &newBehavior, sizeof(newBehavior), nullptr, 0, &bytesReturned, nullptr, nullptr);
    }
    return s;
}

static bool IsGeneralsGamePort(uint16_t portHost) {
    return portHost == 8086 || portHost == 8088;
}

static int WSAAPI Hook_bind(SOCKET s, const struct sockaddr* addr, int namelen) {
    if (addr && namelen >= static_cast<int>(sizeof(sockaddr_in)) && addr->sa_family == AF_INET) {
        const auto* in = reinterpret_cast<const sockaddr_in*>(addr);
        uint16_t portHost = ntohs(in->sin_port);
        uint32_t ipHost = ntohl(in->sin_addr.s_addr);

        if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive() && IsGeneralsGamePort(portHost)) {
            sockaddr_in local = *in;
            local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            local.sin_port = 0;
            int rc = g_origBind(s, reinterpret_cast<const sockaddr*>(&local), sizeof(local));
            if (rc == 0) {
                TrackUdpSocket(s, portHost);
                CoopLog("WinsockShim(Steam): bound logical port %u (ip=0x%08X)", portHost, ipHost);
            }
            return rc;
        }
        if (g_coopConfig.netMode == CoopNetMode::LocalTestShim && g_coopConfig.virtualLocalIp != 0 && IsGeneralsGamePort(portHost)) {
            sockaddr_in local = *in;
            local.sin_addr.s_addr = htonl(g_coopConfig.virtualLocalIp);
            int rc = g_origBind(s, reinterpret_cast<const sockaddr*>(&local), sizeof(local));
            TrackUdpSocket(s, portHost);
            CoopLog("WinsockShim(LocalTest): bind ip=0x%08X port=%u -> rc=%d err=%d",
                    g_coopConfig.virtualLocalIp, portHost, rc, rc == 0 ? 0 : WSAGetLastError());
            return rc;
        }
    }
    return g_origBind(s, addr, namelen);
}

static int WSAAPI Hook_sendto(SOCKET s, const char* buf, int len, int flags, const struct sockaddr* to, int tolen) {
    if (to && tolen >= static_cast<int>(sizeof(sockaddr_in)) && to->sa_family == AF_INET) {
        const auto* in = reinterpret_cast<const sockaddr_in*>(to);
        uint32_t destIp = ntohl(in->sin_addr.s_addr);
        uint16_t destPort = ntohs(in->sin_port);
        RecordSeenLanPeer(destIp);

        if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive() && IsGeneralsGamePort(destPort)) {
            if (SteamNet_SendUdp(destIp, destPort, buf, len)) {
                return len;
            }
        }
        if (g_coopConfig.netMode == CoopNetMode::LocalTestShim && g_coopConfig.virtualLocalIp != 0 && IsGeneralsGamePort(destPort)) {
            if (destIp == 0xFFFFFFFFu || (destIp & 0x000000FFu) == 0xFFu) {
                for (int i = 0; i < g_coopConfig.peerCount; ++i) {
                    if (g_coopConfig.peerIps[i] == g_coopConfig.virtualLocalIp) continue;
                    sockaddr_in peer = *in;
                    peer.sin_addr.s_addr = htonl(g_coopConfig.peerIps[i]);
                    g_origSendTo(s, buf, len, flags, reinterpret_cast<const sockaddr*>(&peer), sizeof(peer));
                }
                return len;
            }
        }
    }
    return g_origSendTo(s, buf, len, flags, to, tolen);
}

static int WSAAPI Hook_recvfrom(SOCKET s, char* buf, int len, int flags, struct sockaddr* from, int* fromlen) {
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive()) {
        uint16_t portHost = GetTrackedPort(s);
        if (portHost != 0) {
            int outLen = 0;
            uint32_t srcIp = 0;
            uint16_t srcPort = 0;
            if (SteamNet_PollUdp(portHost, buf, len, outLen, srcIp, srcPort)) {
                if (from && fromlen && *fromlen >= static_cast<int>(sizeof(sockaddr_in))) {
                    auto* in = reinterpret_cast<sockaddr_in*>(from);
                    std::memset(in, 0, sizeof(sockaddr_in));
                    in->sin_family = AF_INET;
                    in->sin_addr.s_addr = htonl(srcIp);
                    in->sin_port = htons(srcPort);
                    *fromlen = sizeof(sockaddr_in);
                }
                return outLen;
            }
            WSASetLastError(WSAEWOULDBLOCK);
            return SOCKET_ERROR;
        }
    }
    int rc = g_origRecvFrom(s, buf, len, flags, from, fromlen);
    if (rc > 0 && from && fromlen && *fromlen >= static_cast<int>(sizeof(sockaddr_in)) && from->sa_family == AF_INET) {
        const auto* in = reinterpret_cast<const sockaddr_in*>(from);
        RecordSeenLanPeer(ntohl(in->sin_addr.s_addr));
    }
    return rc;
}

static int WSAAPI Hook_select(int nfds, fd_set* readfds, fd_set* writefds, fd_set* exceptfds, const struct timeval* timeout) {
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive() && readfds && readfds->fd_count > 0) {
        fd_set readySet;
        FD_ZERO(&readySet);
        int readyCount = 0;
        for (u_int i = 0; i < readfds->fd_count; ++i) {
            SOCKET s = readfds->fd_array[i];
            uint16_t port = GetTrackedPort(s);
            if (port != 0 && SteamNet_HasPendingUdp(port)) {
                FD_SET(s, &readySet);
                readyCount++;
            }
        }
        if (readyCount > 0) {
            *readfds = readySet;
            if (writefds) FD_ZERO(writefds);
            if (exceptfds) FD_ZERO(exceptfds);
            return readyCount;
        }
    }
    return g_origSelect(nfds, readfds, writefds, exceptfds, timeout);
}

static struct hostent* WSAAPI Hook_gethostbyname(const char* name) {
    struct hostent* real = g_origGetHostByName(name);
    uint32_t virtIp = 0;
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive()) {
        virtIp = SteamNet_GetVirtualLocalIpHostOrder();
    } else if (g_coopConfig.netMode == CoopNetMode::LocalTestShim) {
        virtIp = g_coopConfig.virtualLocalIp;
    }
    if (virtIp != 0) {
        static struct hostent fakeHost;
        static char fakeName[128] = "generals-coop";
        static char* fakeAliases[1] = {nullptr};
        static uint32_t fakeAddr;
        static char* fakeAddrList[2] = {reinterpret_cast<char*>(&fakeAddr), nullptr};
        fakeAddr = htonl(virtIp);
        fakeHost.h_name = fakeName;
        fakeHost.h_aliases = fakeAliases;
        fakeHost.h_addrtype = AF_INET;
        fakeHost.h_length = 4;
        fakeHost.h_addr_list = fakeAddrList;
        return &fakeHost;
    }
    return real;
}

static uint32_t __fastcall Hook_OptionPrefs_GetLanIP(void* self, void* /*edx*/) {
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive()) {
        uint32_t vip = SteamNet_GetVirtualLocalIpHostOrder();
        if (vip != 0) {
            static uint32_t lastLoggedVip = 0;
            if (lastLoggedVip != vip) {
                lastLoggedVip = vip;
                CoopLog("WinsockShim(Steam): Overriding OptionPreferences::getLANIPAddress -> %u.%u.%u.%u (0x%08X)",
                        (vip >> 24) & 0xFF, (vip >> 16) & 0xFF, (vip >> 8) & 0xFF, vip & 0xFF, vip);
            }
            return vip;
        }
    } else if (g_coopConfig.netMode == CoopNetMode::LocalTestShim && g_coopConfig.virtualLocalIp != 0) {
        return g_coopConfig.virtualLocalIp;
    }
    return g_origGetLanIP ? g_origGetLanIP(self) : 0;
}

bool InstallWinsockShim() {
    if (!g_sockCsInit) {
        InitializeCriticalSection(&g_sockCs);
        g_sockCsInit = true;
    }
    MH_STATUS s1 = MH_CreateHookApi(L"wsock32.dll", "socket",
                     reinterpret_cast<LPVOID>(Hook_socket),
                     reinterpret_cast<LPVOID*>(&g_origSocket));
    MH_STATUS s2 = MH_CreateHookApi(L"wsock32.dll", "bind",
                     reinterpret_cast<LPVOID>(Hook_bind),
                     reinterpret_cast<LPVOID*>(&g_origBind));
    MH_STATUS s3 = MH_CreateHookApi(L"wsock32.dll", "sendto",
                     reinterpret_cast<LPVOID>(Hook_sendto),
                     reinterpret_cast<LPVOID*>(&g_origSendTo));
    MH_STATUS s4 = MH_CreateHookApi(L"wsock32.dll", "recvfrom",
                     reinterpret_cast<LPVOID>(Hook_recvfrom),
                     reinterpret_cast<LPVOID*>(&g_origRecvFrom));
    MH_STATUS s5 = MH_CreateHookApi(L"wsock32.dll", "gethostbyname",
                     reinterpret_cast<LPVOID>(Hook_gethostbyname),
                     reinterpret_cast<LPVOID*>(&g_origGetHostByName));
    MH_STATUS s6 = MH_CreateHookApi(L"wsock32.dll", "select",
                     reinterpret_cast<LPVOID>(Hook_select),
                     reinterpret_cast<LPVOID*>(&g_origSelect));
    MH_STATUS s7 = MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_OptionPrefs_GetLanIP),
                     reinterpret_cast<LPVOID>(Hook_OptionPrefs_GetLanIP),
                     reinterpret_cast<LPVOID*>(&g_origGetLanIP));
    CoopLog("WinsockShim installed (netMode=%d, statuses=%d,%d,%d,%d,%d,%d,%d)",
            static_cast<int>(g_coopConfig.netMode), (int)s1, (int)s2, (int)s3, (int)s4, (int)s5, (int)s6, (int)s7);
    return true;
}
