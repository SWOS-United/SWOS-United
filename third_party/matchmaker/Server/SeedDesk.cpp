// OpenSWOS: the match's random numbers. SeedDesk.h says what it is for.
#include "SeedDesk.h"

#include <cstring>
#include <iostream>
#include <random>
#include <sstream>

#include "seed_proto.h"

namespace
{
    // A pairing's keys are kept a day after their last use: a lobby plays one rematch
    // after another for as long as the two like, and a day covers any evening of it.
    const std::time_t kKeepSeconds = 24 * 60 * 60;

    std::string Address(const ENetAddress& a)
    {
        char ip[64] = "?";
        enet_address_get_host_ip(&a, ip, sizeof ip);
        return std::string(ip) + ":" + std::to_string(a.port);
    }

    std::random_device& Device()
    {
        static std::random_device device;
        return device;
    }
}

SeedDesk::SeedDesk(ENetHost* host, Ledger& ledger) : m_host(host), m_ledger(ledger) {}

std::string SeedDesk::Hex(const Key& key)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (uint8_t b : key)
    {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

uint64_t SeedDesk::Random64()
{
    return (uint64_t)Device()() << 32 | (uint64_t)Device()();
}

void SeedDesk::NewMatch(const std::string& player1, const std::string& player2, Key& key1, Key& key2)
{
    const std::time_t now = std::time(nullptr);
    Forget(now);
    for (Key* key : {&key1, &key2})
        do
        {
            for (size_t i = 0; i < key->size(); i += 4)
            {
                const uint32_t r = Device()();
                for (size_t b = 0; b < 4; b++)
                    (*key)[i + b] = (uint8_t)(r >> (8 * b));
            }
        } while (m_keys.count(*key));
    const uint64_t id = m_next++;
    Match& m = m_matches[id];
    m.names[0] = player1;
    m.names[1] = player2;
    m.lastUsed = now;
    m_keys[key1] = Who{id, 1};
    m_keys[key2] = Who{id, 2};
}

void SeedDesk::Forget(std::time_t now)
{
    if (now - m_lastSweep < 600)
        return;
    m_lastSweep = now;
    for (auto it = m_keys.begin(); it != m_keys.end();)
    {
        auto m = m_matches.find(it->second.match);
        if (m == m_matches.end() || now - m->second.lastUsed > kKeepSeconds)
            it = m_keys.erase(it);
        else
            ++it;
    }
    for (auto it = m_matches.begin(); it != m_matches.end();)
        if (now - it->second.lastUsed > kKeepSeconds)
            it = m_matches.erase(it);
        else
            ++it;
}

int SeedDesk::OnDatagram(const ENetAddress& from, const uint8_t* data, size_t len)
{
    SeedMsg q;
    if (len != SEED_LEN || SeedMsg_Read(data, (int32_t)len, &q) != 0 || q.type != SEED_ASK)
        return 0;

    SeedMsg a = q;
    a.value = 0;
    a.month = 0;
    Key key;
    memcpy(key.data(), q.key, key.size());
    auto who = m_keys.find(key);
    auto match = who == m_keys.end() ? m_matches.end() : m_matches.find(who->second.match);
    if (match == m_matches.end() || q.match == 0)
    {
        a.type = SEED_UNKNOWN;
        std::cout << "[seed] " << Address(from) << ": a key this server does not know\n";
    }
    else
    {
        Match& m = match->second;
        Draw& d = m.byNumber[q.match];
        const std::time_t now = std::time(nullptr);
        m.lastUsed = now;
        d.asked[who->second.player - 1] = true;
        if (d.asked[0] && d.asked[1] && !d.drawn)
        {
            d.drawn = true;
            d.value = Random64();
            std::tm utc{};
#ifdef _WIN32
            gmtime_s(&utc, &now);
#else
            gmtime_r(&now, &utc);
#endif
            d.month = (uint8_t)(utc.tm_mon + 1);
            m.draws++;
            // The value itself is not logged: a log is read by more eyes than the two players'.
            std::cout << "[seed] " << m.names[0] << " vs " << m.names[1] << ": match " << q.match
                      << " drawn (" << m.draws << (m.draws == 1 ? " draw" : " draws") << " for this pairing)\n";
            std::ostringstream json;
            json << "{\"type\":\"seed\",\"at\":\"" << ServerTime::WallClock() << "\",\"p1\":\"" << m.names[0]
                 << "\",\"p2\":\"" << m.names[1] << "\",\"match\":" << q.match << ",\"draws\":" << m.draws << "}";
            m_ledger.Write(json.str());
        }
        if (d.drawn)
        {
            a.type = SEED_GIVEN;
            a.value = d.value;
            a.month = d.month;
        }
        else
            a.type = SEED_WAIT;
    }

    uint8_t out[SEED_LEN];
    ENetBuffer buffer;
    buffer.data = out;
    buffer.dataLength = (size_t)SeedMsg_Write(out, &a);
    enet_socket_send(m_host->socket, &from, &buffer, 1);
    return 1;
}
