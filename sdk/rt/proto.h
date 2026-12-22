#pragma once
// gk::rt on the wire, version 1. Every packet starts 'G' 'K' + a type. docs/realtime.md explains it.
#include "wire.h"

namespace gk::rt {

constexpr uint8_t kProto = 1;      // not released yet: may still change
enum : uint8_t {
    // player <-> relay
    kHello = 1,     // cookie8 nonce8, padded to 96        -> kHelloOk. The way to get a cookie, a ping and the load.
    kHelloOk,       // nonce8 cookie8 you:addr proto1 flags1 rooms2 links2 name
    kList,          // cookie8 nonce8 game page1, padded to 1000 -> kRooms
    kRooms,         // nonce8 page1 pages1 n1, n x room
    kHost,          // cookie8 relay:addr key32 sig64 body: {game name info players1 max1 flags1 rtt2}; every 2 s
    kHostOk,        // room8 you:addr status1 (0 ok, else why)
    kJoin,          // cookie8 room8 nonce8 n1 n x addr    -> kJoinOk, and kPeer to the host
    kJoinOk,        // nonce8 status1 link4 key32 n1 n x addr (the host's)
    kPeer,          // link4 n1 n x addr (the player's): send to them, so both NATs open
    kData,          // link4 payload                        -> the link's other end
    kGone,          // link4: no such link (any more)
    kBye,           // cookie8 what1 (0 link, 1 room) id8
    kCheck,         // cookie8 nonce8 port2                 -> kProbe to that port, from a new port
    kProbe,         // nonce8
    kOthers,        // cookie8 nonce8, padded to 200     -> kOthersOk
    kOthersOk,      // nonce8 n1 n x addr: other relays that answered this one lately (a hint, like an advert)
    // player <-> player, straight or as kData's payload
    kInit = 32,     // cid4 eph32, padded to 96
    kResp,          // cid4 sid4 eph32 tag16
    kSealed,        // id4 seq4 ciphertext
};
enum : uint8_t { kOk = 0, kFull = 1, kNoRoom = 2, kNotAllowed = 3, kBadSig = 4, kOldProto = 5 };
enum : uint8_t { kRoomPrivate = 1, kRoomOpen = 2 };     // private: joined by code, not listed
enum : uint8_t { kRelayAllowlist = 1 };

inline Writer packet(uint8_t type) { Writer w; w.u8('G').u8('K').u8(type); return w; }
inline uint8_t typeOf(const Bytes& b) { return b.size() >= 3 && b[0] == 'G' && b[1] == 'K' ? b[2] : 0; }

constexpr char kAdSig[] = "gk-rt-ad-1";      // signed in front of a host's ad, so the signature means nothing else
constexpr size_t kGameMax = 24, kNameMax = 32, kInfoMax = 40;

// A room is its host's key and the game: nobody else can hold its id, and a player checks the key a
// relay hands out against the id it was given.
uint64_t roomId(const uint8_t key[32], const std::string& game);

}
