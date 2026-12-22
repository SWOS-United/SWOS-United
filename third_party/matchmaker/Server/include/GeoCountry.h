#pragma once
// OpenSWOS: the country a player connects from, for the lobby's LOC. column.
//
// A player's address is looked up in a MaxMind DB file -- GeoLite2-Country, kept up to date on
// the server by MaxMind's geoipupdate (--geoip FILE; docs/NETPLAY_SETUP.md). The answer is the
// country's ISO 3166-1 code ("DE"), or "" where the file knows none: a private or local
// address, a satellite link, an anonymising service. Nothing else is asked: no second source,
// and an address never leaves this server -- the players are told a code, not an address
// (Connections::BroadcastActiveUsers, COUNTRIES:).
//
// The file is the server's, not the project's: it is not in this repository and must not be
// passed on (MaxMind's GeoLite2 licence). A new one is picked up while the server runs -- its
// modification time is looked at once a minute -- and an answer is kept per address for a day.
//
// Reading needs libmaxminddb (CMakeLists.txt, as wss:// needs OpenSSL): a server built without
// it says so and tells no country, and every game shows what it showed before.
#include <cstdint>
#include <string>
#include <unordered_map>

struct MMDB_s;

class GeoCountry
{
public:
    GeoCountry() = default;
    ~GeoCountry();
    GeoCountry(const GeoCountry&) = delete;
    GeoCountry& operator=(const GeoCountry&) = delete;

    // Can this build read a file at all?
    static bool CanLookup();
    // False, and `why` says it, when the file cannot be read.
    bool Open(const std::string& path, std::string& why);
    bool IsOpen() const { return m_db != nullptr; }
    // The file's own description: its type and the day it was built.
    std::string About() const;
    // Tests: an address of this machine or of a private network is looked up as `ip` instead
    // (--geoip-local), so two games on one machine can be given a country.
    void SetLocalAs(const std::string& ip) { m_localAs = ip; }

    // `ip` as text, IPv4 or IPv6. "" = not known.
    std::string Lookup(const std::string& ip);

private:
    std::string Read(const std::string& ip) const;
    void ReopenIfChanged(uint32_t now);
    void Close();

    MMDB_s* m_db = nullptr;
    std::string m_path, m_localAs;
    int64_t m_stamp = 0;                // the open file's modification time
    uint32_t m_checkedAt = 0;           // when it was last looked at (seconds)
    struct Kept { std::string code; uint32_t at; };
    std::unordered_map<std::string, Kept> m_kept;
};

// An IPv4 address of this machine or a private network (10/8, 172.16/12, 192.168/16, 127/8,
// 169.254/16, 100.64/10): no country to find.
bool IsLocalAddress(const std::string& ip);
