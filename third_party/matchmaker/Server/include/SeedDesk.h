// OpenSWOS: the match's random numbers (include/seed_proto.h, issue #28).
//
// At the matchmaker's START each of the two players is given a key of his own (MATCH:,
// Connections.cpp). In their lobby each asks with it for the number of the lobby's match
// N; the desk answers SEED_WAIT until both players have asked for the same N, then both
// get the same number -- drawn here, once, and kept, so a lost answer is asked again and
// given again. Nobody can have it before the lobby's setup is fixed: seed_proto.h says why.
//
// Every number drawn is logged with the pairing and how many it has drawn: a player who
// breaks off matches after the kick-off, to draw again, leaves a trail (and a ledger line
// per draw for a later look).
//
// Answered on the matchmaker's own UDP port, after the team check: main.cpp's intercept.
#pragma once

#include <array>
#include <cstdint>
#include <ctime>
#include <map>
#include <string>

#include <enet/enet.h>

#include "Ledger.h"

class SeedDesk
{
public:
    using Key = std::array<uint8_t, 16>;

    SeedDesk(ENetHost* host, Ledger& ledger);

    // A match the matchmaker has started: two fresh keys, one per player (1, 2).
    void NewMatch(const std::string& player1, const std::string& player2, Key& key1, Key& key2);

    // 1 if the datagram was a seed question (and has been answered).
    int OnDatagram(const ENetAddress& from, const uint8_t* data, size_t len);

    static std::string Hex(const Key& key);

private:
    struct Draw { bool asked[2] = {false, false}; bool drawn = false; uint64_t value = 0; uint8_t month = 0; };
    struct Match
    {
        std::string names[2];
        std::time_t lastUsed = 0;
        uint32_t draws = 0;
        std::map<uint32_t, Draw> byNumber;
    };
    struct Who { uint64_t match; int player; };

    void Forget(std::time_t now);
    uint64_t Random64();

    ENetHost* m_host;
    Ledger&   m_ledger;
    std::map<Key, Who> m_keys;
    std::map<uint64_t, Match> m_matches;
    uint64_t m_next = 1;
    std::time_t m_lastSweep = 0;
};
