#include <stdio.h>
#include <enet/enet.h>
#include <stdint.h>
#include <chrono>
#include <string>
#include <map>
#include <vector>
#include "StateMachine.h"
#include "Message.h"
#include "Connections.h"
#include "../../../include/project_identity.h"   // PROJECT_MM_TOKEN_KEY
#ifndef PROJECT_MM_TOKEN_KEY
#define PROJECT_MM_TOKEN_KEY ""      // (a fork without accounts)
#endif
#include <cstdlib>
#include "Sender.h"
#include <iostream>
#include "Utils.h"
#include "Relay.h"
#include "TeamDesk.h"
#include "SeedDesk.h"
#include "Recorder.h"
#include "ReportDesk.h"
#include "WebGate.h"
#include "GeoCountry.h"
#include <csignal>
#include <fstream>

// OpenSWOS: a clean stop on SIGINT/SIGTERM, so the relay can close its
// sessions and write their ledger lines. Upstream's loop never ended.
static volatile std::sig_atomic_t g_stop = 0;
static void OnStopSignal(int) { g_stop = 1; }

int main(int argc, char** argv)
{
    EnetInitialiser enetObj;
    // OpenSWOS: unbuffered logging. This server exists to be watched while
    // something else is debugged against it, and std::cout to a pipe is block
    // buffered -- so "the server printed nothing" meant only "the buffer has not
    // filled yet", which is indistinguishable from "the client never connected"
    // and wasted a debugging pass. Every line now appears when it happens.
    std::cout << std::unitbuf;
    // Upstream hardcoded 19602 while its README documented 19601 and "pass a
    // different port as an optional argument". Honour the argument, and keep
    // 19602 as the default so an existing swos-2020 client still finds us.
    //
    // OpenSWOS: and the relay's options (Relay.h). The port stays the first bare
    // number, so `swos-matchmaker 19602` means what it always did.
    int port = 19602;
    RelayOptions relayOptions;
    bool record = false;
    bool websocket = false;
    std::string recordings = "recordings";
    std::string reportsDir;
    std::string ledgerPath;
    std::string teamsFile;
    std::string tlsCert, tlsKey;
    std::string archiveKeyFile;
    int keepArchivedHours = -1, keepUnarchivedHours = -1, keepReportHours = -1;
    // Accounts (AccountToken.h): the site's public key, the project's unless another is given.
    std::string tokenKey = PROJECT_MM_TOKEN_KEY;
    int requireTokenFrom = 0;
    // Countries (GeoCountry.h): the MaxMind DB file, and for tests the address a local one counts as.
    std::string geoFile, geoLocalAs;
    auto usage = [&]() {
        std::cerr << "usage: " << argv[0] << " [port] [--relay] [--netem PROFILE|cycle]"
                     " [--netem-seed N] [--record] [--recordings DIR] [--ledger FILE]\n"
                     "       [--reports DIR] [--websocket [--tls-cert FILE --tls-key FILE]]\n"
                     "       [--teams FILE] [--relay-fallback]\n"
                     "       [--token-key HEX|none] [--require-token COMPAT]\n"
                     "       [--geoip FILE [--geoip-local IP]]\n"
                     "       [--archive-key-file FILE] [--keep-archived-hours N]\n"
                     "       [--keep-unarchived-hours N] [--keep-report-hours N]\n"
                     "  port        UDP, 1-65535, default 19602\n"
                     "  --relay     OpenSWOS pairs play through this server\n"
                     "  --relay-fallback  a pair whose direct connection fails plays through\n"
                     "              this server (off by default: it costs the server their\n"
                     "              traffic both ways)\n"
                     "  --netem     a misbehaving network in the middle of every relayed\n"
                     "              match: a profile (";
        int32_t count = 0;
        const NetemProfile* all = NetemCore_Profiles(&count);
        for (int32_t i = 0; i < count; i++)
            std::cerr << (i ? " " : "") << all[i].name;
        std::cerr << "), or cycle for a different one each match\n"
                     "  --record    players may stream their matches here (TCP, the same port\n"
                     "              number), relayed or peer to peer; both players' frames are\n"
                     "              compared and a desync is reported the moment it happens;\n"
                     "              a full recording is kept as a .SRP\n"
                     "  --recordings  where those go (default: recordings/)\n"
                     "  --archive-key-file  the key an archive (swos.eu) gives when it says it\n"
                     "              holds a recording whole (one line; keep the file private)\n"
                     "  --keep-archived-hours  a recording the archive holds goes N hours after\n"
                     "              it said so; its card stays, and the playback page fetches it\n"
                     "              from the archive (default: kept for good)\n"
                     "  --keep-unarchived-hours  one it never took goes N hours after it was\n"
                     "              written, card and all (default: kept for good)\n"
                     "  --reports   keep the match reports players send after an online match\n"
                     "              (both players' logs and ratings, a zip each) in DIR/<match id>/\n"
                     "  --keep-report-hours  a match's reports go N hours after the last came\n"
                     "              (default: kept for good)\n"
                     "  --teams     more canonical teams than the ones compiled in, one\n"
                     "              \"uuid checksum name\" a line (the team check, TeamDesk.h)\n"
                     "  --token-key  the public key (64 hex digits) a player's account token is\n"
                     "              checked with (default: the project's; none: check none)\n"
                     "  --require-token  from this NETPLAY_COMPAT on, a client of this project\n"
                     "              without a good account token is not let in\n"
                     "  --geoip     a MaxMind DB file (GeoLite2-Country.mmdb): the players are\n"
                     "              told which country each of them connects from\n"
                     "  --geoip-local  tests: an address of this machine or a private network\n"
                     "              is looked up as IP\n"
                     "  --ledger    append a JSON line per relay session, recorded match, desync\n"
                     "              and match report\n"
                     "  --websocket browsers (the web build) connect over WebSocket on TCP, the\n"
                     "              same port number, and any match with one in it is relayed\n"
                     "  --tls-cert  with --tls-key: also wss://, on the same port, for pages\n"
                     "              served over https -- PEM files (certbot's fullchain.pem and\n"
                     "              privkey.pem), re-read within a minute when they change\n";
        return 2;
    };
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--relay-fallback") {
            relayOptions.fallback = true;
        } else if (a == "--relay") {
            relayOptions.enabled = true;
        } else if (a == "--netem" && i + 1 < argc) {
            relayOptions.netem = argv[++i];
            if (relayOptions.netem != "cycle" && relayOptions.netem != "none" &&
                !NetemCore_FindProfile(relayOptions.netem.c_str()))
                return usage();
            if (relayOptions.netem == "none")
                relayOptions.netem.clear();
        } else if (a == "--netem-seed" && i + 1 < argc) {
            relayOptions.netemSeed = (uint32_t)strtoul(argv[++i], nullptr, 0);
        } else if (a == "--record") {
            record = true;
        } else if (a == "--websocket") {
            websocket = true;
        } else if (a == "--reports" && i + 1 < argc) {
            reportsDir = argv[++i];
        } else if (a == "--recordings" && i + 1 < argc) {
            recordings = argv[++i];
        } else if (a == "--tls-cert" && i + 1 < argc) {
            tlsCert = argv[++i];
        } else if (a == "--tls-key" && i + 1 < argc) {
            tlsKey = argv[++i];
        } else if (a == "--teams" && i + 1 < argc) {
            teamsFile = argv[++i];
        } else if (a == "--token-key" && i + 1 < argc) {
            tokenKey = argv[++i];
            if (tokenKey == "none")
                tokenKey.clear();
        } else if (a == "--require-token" && i + 1 < argc) {
            requireTokenFrom = atoi(argv[++i]);
            if (requireTokenFrom <= 0)
                return usage();
        } else if (a == "--geoip" && i + 1 < argc) {
            geoFile = argv[++i];
        } else if (a == "--geoip-local" && i + 1 < argc) {
            geoLocalAs = argv[++i];
        } else if (a == "--ledger" && i + 1 < argc) {
            ledgerPath = argv[++i];
        } else if (a == "--archive-key-file" && i + 1 < argc) {
            archiveKeyFile = argv[++i];
        } else if ((a == "--keep-archived-hours" || a == "--keep-unarchived-hours" ||
                    a == "--keep-report-hours") && i + 1 < argc) {
            char* end = nullptr;
            long h = strtol(argv[++i], &end, 10);
            if (!end || *end || h < 0 || h > 100000)
                return usage();
            (a == "--keep-archived-hours" ? keepArchivedHours
             : a == "--keep-unarchived-hours" ? keepUnarchivedHours : keepReportHours) = (int)h;
        } else {
            int requested = atoi(a.c_str());
            if (requested <= 0 || requested > 65535)
                return usage();
            port = requested;
        }
    }
    if (!relayOptions.netem.empty() && !relayOptions.enabled) {
        std::cerr << "--netem acts on relayed matches: add --relay\n";
        return 2;
    }
    if (tlsCert.empty() != tlsKey.empty()) {
        std::cerr << "--tls-cert and --tls-key go together\n";
        return 2;
    }
    if (!geoLocalAs.empty() && geoFile.empty()) {
        std::cerr << "--geoip-local is for --geoip: add it\n";
        return 2;
    }
    if (!tlsCert.empty() && !websocket) {
        std::cerr << "--tls-cert is for browsers: add --websocket\n";
        return 2;
    }
    relayOptions.web = websocket;
    Connections connections(port);
    Ledger ledger(ledgerPath);
    if (!ledgerPath.empty())
        std::cout << (ledger.IsOpen() ? "ledger: " : "cannot open the ledger ") << ledgerPath << "\n";
    Relay relay(connections.Host(), relayOptions, ledger);
    connections.SetRelay(&relay);
    // The team check answers on the same UDP port as the relay's control packets, so
    // one intercept serves both: the desk first, then the relay (which does nothing
    // unless it is on).
    static TeamDesk* s_teams = nullptr;
    TeamDesk teams(connections.Host(), ledger, teamsFile);
    s_teams = &teams;
    // And the match's random numbers (SeedDesk.h), on the same port the same way.
    static SeedDesk* s_seeds = nullptr;
    SeedDesk seeds(connections.Host(), ledger);
    s_seeds = &seeds;
    connections.SetSeeds(&seeds);
    connections.Host()->intercept = [](ENetHost* host, ENetEvent* event) -> int {
        if (s_teams && s_teams->OnDatagram(host->receivedAddress, host->receivedData, host->receivedDataLength))
            return 1;
        if (s_seeds && s_seeds->OnDatagram(host->receivedAddress, host->receivedData, host->receivedDataLength))
            return 1;
        return Relay::Intercept(host, event);
    };
    AccountTokens tokens;
    if (!tokenKey.empty() && !tokens.SetKeyHex(tokenKey))
    {
        std::cerr << "--token-key: not 64 hex digits\n";
        return 2;
    }
    if (tokens.HasKey() && !AccountTokens::CanCheck())
        std::cout << "accounts: built without OpenSSL -- no account token is checked\n";
    else if (tokens.HasKey())
        std::cout << "accounts: tokens checked" << (requireTokenFrom ? ", needed from compat " + std::to_string(requireTokenFrom) : std::string()) << "\n";
    if (requireTokenFrom && !(tokens.HasKey() && AccountTokens::CanCheck()))
    {
        std::cerr << "--require-token: this server can check no token (no key, or built without OpenSSL)\n";
        return 2;
    }
    connections.SetTokens(&tokens, requireTokenFrom);
    Recorder recorder(record, (uint16_t)port, ledger, recordings);
    {
        std::string key;
        if (!archiveKeyFile.empty())
        {
            std::ifstream in(archiveKeyFile);
            std::getline(in, key);
            while (!key.empty() && (key.back() == '\r' || key.back() == ' ' || key.back() == '\t'))
                key.pop_back();
            if (key.empty() || key.size() > 255)
            {
                std::cerr << "--archive-key-file: no key (one line, 1-255 characters) in "
                          << archiveKeyFile << "\n";
                return 2;
            }
        }
        recorder.SetRetention(key, keepArchivedHours, keepUnarchivedHours);
    }
    // Both take TCP on the port number the game uses for UDP: a browser's WebSocket
    // arrives there, because the browser build sends its datagrams to that port.
    WebGate web(websocket, (uint16_t)port, tlsCert, tlsKey);
    // Countries: a file that cannot be read is said and the server runs without -- a missing
    // country is a flag less in a lobby, not a reason to keep everyone out.
    GeoCountry geo;
    if (!geoFile.empty())
    {
        std::string why;
        if (geo.Open(geoFile, why))
        {
            geo.SetLocalAs(geoLocalAs);
            std::cout << "countries: " << geoFile << " (" << geo.About() << ")"
                      << (geoLocalAs.empty() ? std::string() : ", a local address as " + geoLocalAs) << "\n";
        }
        else
            std::cout << "countries: none -- " << geoFile << ": " << why << "\n";
    }
    connections.SetCountries(&geo, web.Enabled() ? &web : nullptr);
    ReportDesk reports(!reportsDir.empty(), ledger, reportsDir);
    reports.SetKeepHours(keepReportHours);
    TcpGate tcp((uint16_t)port, web.Enabled() ? &web : nullptr, recorder.Enabled() ? &recorder : nullptr,
                reports.Enabled() ? &reports : nullptr);
    std::signal(SIGINT, OnStopSignal);
    std::signal(SIGTERM, OnStopSignal);
#ifndef _WIN32
    // A browser that goes away mid-write must not kill the server: plain sends say
    // MSG_NOSIGNAL, but OpenSSL writes to the socket itself.
    std::signal(SIGPIPE, SIG_IGN);
#endif
    // loop
    bool loop = true;
    std::cout << "SimpleMatchmaking Server running on Port " << port << "\n";
    std::cout.flush();
    while (loop && !g_stop) {
    ENetEvent event;
        connections.Update();
        relay.Update();
        tcp.Update();
        web.Update();
        recorder.Update();
        reports.Update();
        // UDP -- the game's messages and every relayed packet -- wakes the wait at once; TCP
        // (browsers, recording streams, reports) is polled by the Updates above. So the wait
        // is a millisecond only while a TCP connection is open, and otherwise 20: an idle
        // server going round a thousand times a second cost two thirds of a core on an Atom
        // N2800 (online.swos.eu, 2026-10-31), where 50 times a second costs next to nothing.
        const int wait = tcp.Busy() || web.Busy() || recorder.Busy() || reports.Busy() ? 1 : 20;
        while (enet_host_service(connections.Host(), &event, (enet_uint32)wait) > 0)
        {
            switch (event.type) {
            case ENET_EVENT_TYPE_CONNECT:
            { 
                connections.NewConnection(event.peer);                    
                break;
            }
            case ENET_EVENT_TYPE_RECEIVE:
            {
                EnetPacketRAIIGuard guard(event.packet);                
                connections.ReceiveMessage(event.peer, event.packet->data, event.packet->dataLength);  
                break;
            }
            case ENET_EVENT_TYPE_DISCONNECT:
            {
                connections.LostConnection(event.peer);
                break;
            }
            case ENET_EVENT_TYPE_NONE:
                break;
            }
        }
    }

}