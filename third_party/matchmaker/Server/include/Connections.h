#pragma once
#include "UserMap.h"
#include "IConnections.h"
#include <string>
#include "Utils.h"
#include "Game.h"

class User;
class Message;
class Relay;
class SeedDesk;
class GeoCountry;
class WebGate;

class Connections : public IConnections
{
public:
    Connections(uint16_t port);
    void NewConnection(ENetPeer* peer);
    void LostConnection(ENetPeer* peer);
    void ReceiveMessage(ENetPeer* peer, const unsigned char* data, size_t len);
    void Update();
    bool VerifyName(const std::string& name) override ;
    bool VerifyVersion(const std::string& version) override;
    void OnUserChangeState(class User*) override;
    ENetHost* Host() { return m_host.get(); }
    // OpenSWOS: the relay, when the server runs one (Relay.h). StartGame makes a
    // session for an OpenSWOS pair and hands each player its token.
    void SetRelay(Relay* relay) { m_relay = relay; }
    // OpenSWOS: the match's random numbers (SeedDesk.h): StartGame gives each player his key.
    void SetSeeds(SeedDesk* seeds) { m_seeds = seeds; }
    // OpenSWOS: accounts (AccountToken.h). With a key a client's TOKEN: is checked; from
    // requireFrom on (a NETPLAY_COMPAT; 0 never) an OpenSWOS client without a good one is
    // not let in -- older ones play on as they did, among themselves (PlayKey).
    void SetTokens(const AccountTokens* tokens, int requireFrom) { m_tokens = tokens; m_requireTokenFrom = requireFrom; }
    // OpenSWOS: countries (GeoCountry.h). A browser's player reaches the server from this
    // machine (WebGate.h): the gate says which address its browser has.
    void SetCountries(GeoCountry* geo, const WebGate* web) { m_geo = geo; m_web = web; }
    std::string CountryOf(const ENetAddress& address) override;
    TokenCheck CheckToken(const std::string& token, AccountToken& out) const override;
    bool TokenRequired(const std::string& version) const override;
    // May `who` (about to log in) have this name? A name is one player's. An account's
    // player takes it from one without an account, who is sent off: the name is the
    // account's, whoever came first. Between two with or two without, the first keeps it.
    bool ClaimName(User* who, const std::string& name) override;
    void BroadcastMessage(const class Message& m) const override;
    void BroadcastActiveUsers() const override;
    void BroadcastOpenGames() const override;
    bool OpenGame(User* creator, int min_players, int max_players, const std::string& data) override;
    bool RequestToJoin(User* requestor, const std::string& data) override;
    void RemoveUserFromAnyGames(User* user) override;
    void Eject(User* owner, const std::string& other) override;
    bool Approve(User* owner, const std::string& other) override;
    bool StartGame(User* owner) override;
private:
    User* UserByName(const std::string& name);
    std::vector<Game> m_games;
    std::vector<User*> ActivePlayers() const;
    ENetAddress address;
    ENetHostPtr m_host;
    UserMap m_users;
    Relay* m_relay = nullptr;
    SeedDesk* m_seeds = nullptr;
    const AccountTokens* m_tokens = nullptr;
    int m_requireTokenFrom = 0;
    GeoCountry* m_geo = nullptr;
    const WebGate* m_web = nullptr;

};