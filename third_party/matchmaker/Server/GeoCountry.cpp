// OpenSWOS: the country a player connects from (include/GeoCountry.h).
#include "GeoCountry.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iostream>
#include <sys/stat.h>

#ifdef SWOS_MM_GEOIP
#include <maxminddb.h>
#endif

namespace {
const uint32_t kKeepSeconds = 24 * 60 * 60;     // an answer, per address
const uint32_t kCheckSeconds = 60;              // how often the file's time is looked at
const size_t kKeepMost = 20000;                 // addresses kept; past it all are dropped

int64_t StampOf(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (int64_t)st.st_mtime : 0;
}
}

bool IsLocalAddress(const std::string& ip)
{
    unsigned a = 0, b = 0, c = 0, d = 0;
    char tail = 0;
    if (sscanf(ip.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4)
        return ip == "::1";
    return a == 10 || a == 127 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) ||
           (a == 169 && b == 254) || (a == 100 && b >= 64 && b <= 127);
}

GeoCountry::~GeoCountry()
{
    Close();
}

bool GeoCountry::CanLookup()
{
#ifdef SWOS_MM_GEOIP
    return true;
#else
    return false;
#endif
}

void GeoCountry::Close()
{
#ifdef SWOS_MM_GEOIP
    if (m_db)
    {
        MMDB_close(m_db);
        delete m_db;
    }
#endif
    m_db = nullptr;
}

bool GeoCountry::Open(const std::string& path, std::string& why)
{
#ifdef SWOS_MM_GEOIP
    MMDB_s* db = new MMDB_s;
    const int rc = MMDB_open(path.c_str(), MMDB_MODE_MMAP, db);
    if (rc != MMDB_SUCCESS)
    {
        why = MMDB_strerror(rc);
        delete db;
        return false;
    }
    Close();
    m_db = db;
    m_path = path;
    m_stamp = StampOf(path);
    m_checkedAt = (uint32_t)time(nullptr);
    m_kept.clear();
    return true;
#else
    (void)path;
    why = "built without libmaxminddb";
    return false;
#endif
}

std::string GeoCountry::About() const
{
#ifdef SWOS_MM_GEOIP
    if (m_db)
    {
        const time_t built = (time_t)m_db->metadata.build_epoch;
        char day[16] = "";
        if (const struct tm* t = gmtime(&built))
            strftime(day, sizeof day, "%Y-%m-%d", t);
        return std::string(m_db->metadata.database_type ? m_db->metadata.database_type : "?") + " of " + day;
    }
#endif
    return "";
}

// A file that geoipupdate has replaced (it renames a new one into place) is opened in the old
// one's stead; one that cannot be opened leaves the old one in use.
void GeoCountry::ReopenIfChanged(uint32_t now)
{
    if (!m_db || now - m_checkedAt < kCheckSeconds)
        return;
    m_checkedAt = now;
    const int64_t stamp = StampOf(m_path);
    if (!stamp || stamp == m_stamp)
        return;
    std::string why;
    const std::string path = m_path;
    if (Open(path, why))
        std::cout << "countries: " << path << " is new: " << About() << "\n";
    else
    {
        m_stamp = stamp;        // (not asked again until it changes once more)
        std::cout << "countries: the new " << path << " cannot be read (" << why << "): the old one stays\n";
    }
}

std::string GeoCountry::Read(const std::string& ip) const
{
#ifdef SWOS_MM_GEOIP
    int gai = 0, err = MMDB_SUCCESS;
    MMDB_lookup_result_s r = MMDB_lookup_string(m_db, ip.c_str(), &gai, &err);
    if (gai != 0 || err != MMDB_SUCCESS || !r.found_entry)
        return "";
    MMDB_entry_data_s data;
    if (MMDB_get_value(&r.entry, &data, "country", "iso_code", NULL) != MMDB_SUCCESS ||
        !data.has_data || data.type != MMDB_DATA_TYPE_UTF8_STRING || data.data_size != 2)
        return "";
    std::string code(data.utf8_string, 2);
    for (char& ch : code)
    {
        if (ch >= 'a' && ch <= 'z')
            ch = (char)(ch - 'a' + 'A');
        if (ch < 'A' || ch > 'Z')
            return "";
    }
    return code;
#else
    (void)ip;
    return "";
#endif
}

std::string GeoCountry::Lookup(const std::string& ip)
{
    if (!m_db)
        return "";
    const uint32_t now = (uint32_t)time(nullptr);
    ReopenIfChanged(now);
    const std::string& asked = (!m_localAs.empty() && IsLocalAddress(ip)) ? m_localAs : ip;
    auto it = m_kept.find(asked);
    if (it != m_kept.end() && now - it->second.at < kKeepSeconds)
        return it->second.code;
    if (m_kept.size() >= kKeepMost)
        m_kept.clear();
    const std::string code = Read(asked);
    m_kept[asked] = Kept{ code, now };
    return code;
}
