#include "wire.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>

namespace gk::rt {

std::string Addr::str() const { char b[32]; std::snprintf(b, sizeof b, "%u.%u.%u.%u:%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255, port); return b; }

bool Addr::isPrivate() const {
    return ip >> 24 == 10 || ip >> 20 == (172u << 4 | 1) || ip >> 16 == (192u << 8 | 168) || ip >> 22 == (100u << 2 | 1) || ip >> 16 == (169u << 8 | 254) || ip >> 24 == 127;
}

bool Addr::parse(const std::string& s, Addr& out, uint16_t dflt) {
    std::string h = s; uint16_t port = dflt;
    const size_t c = s.rfind(':');
    if (c != std::string::npos) { const long p = std::strtol(s.c_str() + c + 1, nullptr, 10); if (p < 1 || p > 65535) return false; port = (uint16_t)p; h = s.substr(0, c); }
    if (h.empty() || !port) return false;
    in_addr n; if (inet_pton(AF_INET, h.c_str(), &n) == 1) { out.ip = ntohl(n.s_addr); out.port = port; return out.ok(); }
    addrinfo hints{}, *r = nullptr; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(h.c_str(), nullptr, &hints, &r) != 0 || !r) return false;
    out.ip = ntohl(((sockaddr_in*)r->ai_addr)->sin_addr.s_addr); out.port = port; freeaddrinfo(r);
    return out.ok();
}

namespace {
class Udp : public Wire {
public:
    int fd; uint16_t port;
    Udp(int f, uint16_t p) : fd(f), port(p) {}
    ~Udp() override { ::close(fd); }
    void send(const Addr& to, const uint8_t* p, size_t n) override {
        sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(to.ip); a.sin_port = htons(to.port);
        (void)!::sendto(fd, p, n, 0, (sockaddr*)&a, sizeof a);   // a lost packet is the network's business
    }
    bool recv(Addr& from, Bytes& out) override {
        uint8_t b[2048]; sockaddr_in a{}; socklen_t l = sizeof a;
        for (int i = 0; i < 8; i++) {   // an ICMP error from an earlier send shows up here: skip it
            const ssize_t n = ::recvfrom(fd, b, sizeof b, 0, (sockaddr*)&a, &l);
            if (n >= 0) { from.ip = ntohl(a.sin_addr.s_addr); from.port = ntohs(a.sin_port); out.assign(b, b + n); return true; }
            if (errno == EAGAIN || errno == EWOULDBLOCK) return false;
        }
        return false;
    }
    std::vector<Addr> locals() const override {
        std::vector<Addr> v; ifaddrs* l = nullptr;
        if (getifaddrs(&l) != 0) return v;
        for (ifaddrs* i = l; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && !(i->ifa_flags & IFF_LOOPBACK)) {
                Addr a; a.ip = ntohl(((sockaddr_in*)i->ifa_addr)->sin_addr.s_addr); a.port = port; v.push_back(a);
            }
        freeifaddrs(l); return v;
    }
    void wait(int ms) override { pollfd p{fd, POLLIN, 0}; ::poll(&p, 1, ms); }
};
}

std::unique_ptr<Wire> udpWire(uint16_t port, std::string& why) {
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { why = "no socket"; return nullptr; }
    ::fcntl(fd, F_SETFL, O_NONBLOCK); ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    int on = 1, big = 1 << 20; ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big); ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &big, sizeof big);
    int tos = 0xB8; ::setsockopt(fd, IPPROTO_IP, IP_TOS, &tos, sizeof tos);   // expedited: Wi-Fi puts it ahead of downloads
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_ANY); socklen_t l = sizeof a;
    if (::bind(fd, (sockaddr*)&a, sizeof a) != 0) { why = "UDP port " + std::to_string(port) + " is in use"; ::close(fd); return nullptr; }
    ::getsockname(fd, (sockaddr*)&a, &l);
    return std::make_unique<Udp>(fd, ntohs(a.sin_port));
}

std::string cleanText(const std::string& s, size_t max) {
    std::string o; size_t i = 0;
    while (i < s.size()) {
        const uint8_t c = (uint8_t)s[i]; const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        bool good = n > 0 && i + n <= s.size(); uint32_t u = n == 1 ? c : c & (0xFF >> (n + 1));
        for (size_t k = 1; good && k < n; k++) { const uint8_t d = (uint8_t)s[i + k]; if ((d & 0xC0) != 0x80) good = false; u = u << 6 | (d & 0x3F); }
        if (good && ((n == 3 && u < 0x800) || (n == 4 && (u < 0x10000 || u > 0x10FFFF)) || (u >= 0xD800 && u < 0xE000))) good = false;
        if (!good) { i++; continue; }
        const bool bad = u < 32 || (u >= 0x7F && u < 0xA0) || (u >= 0x200B && u <= 0x200F) || (u >= 0x2028 && u <= 0x202E) || (u >= 0x2066 && u <= 0x2069) || u == 0xFEFF;
        if (!bad) { if (o.size() + n > max) break; o.append(s, i, n); }
        i += n;
    }
    const size_t a = o.find_first_not_of(' '), b = o.find_last_not_of(' ');
    return a == std::string::npos ? "" : o.substr(a, b - a + 1);
}

}
