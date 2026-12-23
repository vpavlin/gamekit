#pragma once
// gk::rt: real-time multiplayer. This file: addresses, bytes and the wire (UDP, or a simulated
// network in the tests). Nothing here blocks and nothing reads a clock: time is always passed in.
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace gk::rt {

using Bytes = std::vector<uint8_t>;

struct Addr {   // IPv4, host byte order
    uint32_t ip = 0;
    uint16_t port = 0;
    bool ok() const { return ip != 0 && port != 0; }
    bool operator==(const Addr& o) const { return ip == o.ip && port == o.port; }
    bool operator!=(const Addr& o) const { return !(*this == o); }
    bool operator<(const Addr& o) const { return ip != o.ip ? ip < o.ip : port < o.port; }
    std::string str() const;
    // "1.2.3.4:5" or "name:5" (looked up: may block); port defaults to dflt.
    static bool parse(const std::string& s, Addr& out, uint16_t dflt = 0);
    bool isPrivate() const;      // 10/8, 172.16/12, 192.168/16, 100.64/10, 169.254/16, loopback
};

// A packet a relay forwards carries 8 bytes more; both stay under the 1280 every path carries.
constexpr size_t kMaxPacket = 1200;
constexpr uint16_t kRelayPort = 47700;

class Wire {
public:
    virtual ~Wire() = default;
    virtual void send(const Addr& to, const uint8_t* p, size_t n) = 0;
    virtual bool recv(Addr& from, Bytes& out) = 0;       // false: nothing waiting
    virtual std::vector<Addr> locals() const = 0;        // this machine's own addresses, with the bound port
    virtual void wait(int ms) { (void)ms; }              // sleep until a packet or the timeout
};

// port 0: any. nullptr + why when it can't be bound.
std::unique_ptr<Wire> udpWire(uint16_t port, std::string& why);

struct Writer {
    Bytes b;
    Writer& u8(uint8_t v) { b.push_back(v); return *this; }
    Writer& u16(uint16_t v) { return u8((uint8_t)v).u8((uint8_t)(v >> 8)); }
    Writer& u32(uint32_t v) { return u16((uint16_t)v).u16((uint16_t)(v >> 16)); }
    Writer& u64(uint64_t v) { return u32((uint32_t)v).u32((uint32_t)(v >> 32)); }
    Writer& f32(float v) { uint32_t u; std::memcpy(&u, &v, 4); return u32(u); }
    Writer& raw(const void* p, size_t n) { b.insert(b.end(), (const uint8_t*)p, (const uint8_t*)p + n); return *this; }
    Writer& str(const std::string& s, size_t max) { const size_t n = s.size() < max ? s.size() : max; return u8((uint8_t)n).raw(s.data(), n); }
    Writer& addr(const Addr& a) { return u32(a.ip).u16(a.port); }
};
// Reads past the end give zeros and make ok false: check it once, at the end.
struct Reader {
    const uint8_t* p; size_t n, i = 0; bool ok = true;
    Reader(const uint8_t* q, size_t m) : p(q), n(m) {}
    explicit Reader(const Bytes& b) : p(b.data()), n(b.size()) {}
    bool has(size_t k) { if (n - i < k) { ok = false; i = n; return false; } return true; }
    size_t left() const { return n - i; }
    uint8_t u8() { return has(1) ? p[i++] : 0; }
    uint16_t u16() { uint16_t a = u8(); return (uint16_t)(a | u8() << 8); }
    uint32_t u32() { uint32_t a = u16(); return a | (uint32_t)u16() << 16; }
    uint64_t u64() { uint64_t a = u32(); return a | (uint64_t)u32() << 32; }
    float f32() { uint32_t u = u32(); float f; std::memcpy(&f, &u, 4); return f; }
    bool raw(void* out, size_t k) { if (!has(k)) { std::memset(out, 0, k); return false; } std::memcpy(out, p + i, k); i += k; return true; }
    std::string str(size_t max) { size_t k = u8(); if (k > max || !has(k)) { ok = false; return ""; } std::string s((const char*)p + i, k); i += k; return s; }
    Addr addr() { Addr a; a.ip = u32(); a.port = u16(); return a; }
};

// Text people typed that others will see: valid UTF-8, no control or direction characters, at most max bytes.
std::string cleanText(const std::string& s, size_t max);

}
