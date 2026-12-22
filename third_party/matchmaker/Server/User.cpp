#include "User.h"
#include "Message.h"
#include "Connections.h"
#include "Sender.h"
#include "Utils.h"

User::User(ENetPeer* peer, IConnections* connections) :
    m_peer(peer),
    m_connections(connections)
{
    ChangeState <WatingForVersionState>(this);    
}

User::~User()
{
    // tell connections
}
void User::DisconnectUser(const std::string& reason)
{
    std::cout << "Kick user off: user " << reason << "\n";
    SendInfoMessage(reason);
    ChangeState<KickedOffState>();
    enet_peer_disconnect_later(m_peer, 0);
}

void User::OnMessage(const Message& msg) {
    m_fsm.ReceiveMessage(msg);
}

void User::SendInfoMessage(const std::string& msg) const{
    Message::Make(MessageType::Info, msg).OnData(SendTo(m_peer));
}

bool User::TrySetNameAndLogIn(const std::string& name, const std::string& userData)
{
    // OpenSWOS: an account's token names its player -- the name asked for has to be its own
    // (the game sends it small, the site spells it: SameAccountName).
    if (m_hasAccount && !SameAccountName(name, m_account.name))
    {
        std::cout << "account " << m_account.userId << " (" << m_account.name << ") asked for the name " << name << "\n";
        DisconnectUser("That name is not your account's");
        return false;
    }
    if (!m_hasAccount && m_connections->TokenRequired(m_version))
    {
        DisconnectUser("Log in to your account again: this server needs its token");
        return false;
    }
    if (!m_connections->ClaimName(this, name))
    {
        DisconnectUser("Username already in use");
        return false;
    }
    std::string msg = std::string("User logged in ok, your name is ") + name
        + "\nyour external IP is " + ToReadableString(m_peer->address);
    if(m_localIPs.size()==1)
        msg += "\nyour local IP is " + ToReadableString(m_localIPs[0]) + "\n";
    else
    {
        msg += "\nyour local IPs are ";
        for(auto ip : m_localIPs)
            msg += ToReadableString(ip) + " ";
    }
    SendInfoMessage(msg);
    m_name = name;
    m_data = userData;
    m_country = m_connections->CountryOf(m_peer->address);
    std::cout << ToReadableString(m_peer->address) << " is called " << m_name << "user data length " << m_data.size()<< "\n";
    if (m_hasAccount)
        std::cout << m_name << " is account " << m_account.userId << "\n";
    if (!m_country.empty())
        std::cout << m_name << " connects from " << m_country << "\n";
    Message::Make(MessageType::Login, m_name).OnData(SendTo(Peer()));
    m_connections->BroadcastMessage(Message::Make(MessageType::Info, "Player connected"));
 

    return true;
}

void User::SetToken(const std::string& token)
{
    AccountToken t;
    const TokenCheck c = m_connections->CheckToken(token, t);
    m_hasAccount = c == TokenCheck::Ok;
    if (m_hasAccount)
        m_account = t;
    else
    {
        std::cout << ToReadableString(m_peer->address) << " account token: " << AccountTokens::Text(c) << "\n";
        SendInfoMessage(std::string("Account token: ") + AccountTokens::Text(c));
    }
}

bool User::TrySetLocaIPAddress(const std::string& data)
{
    bool ok = true;
    auto strings = stringSplit(data, ',');
    std::cout << "User has " << strings.size() << " local IP address(es): ";
    m_localIPs.resize(strings.size());
    for (int i = 0; i < strings.size(); i++) {
        ok &= TryParseIPAddress(strings[i], m_localIPs[i]);
        std::cout << ToReadableString(m_localIPs[i]) << ", ";
    }
    std::cout << "\n";
    return ok;
}

bool User::TrySetVersion(const std::string& version)
{
    if (version.length() == 0)
    {
        DisconnectUser("Invalid version");
        return false;
    }

    m_version = version;
    return true;
}


bool User::CreateGame(const std::string& data)
{
    try
    {
        /* OpenSWOS: ">= 2", not "== 2". Upstream's own client
         * (ServerConnection::CreateGame) sends "<min>,<max>," followed by an
         * open-game data blob, and this rejected it -- and a rejected CREATE
         * DISCONNECTS the user, so the client SWOS 2020 ships could not host
         * against this server at all (scripts/matchmaker_interop_test.sh,
         * round 3). The blob -- everything after the second comma, commas and
         * all -- is kept with the game and listed with it (BroadcastOpenGames):
         * SWOS United sends its style and mode there. */
        auto s = stringSplit(data,',');
        if (s.size() < 2)
            throw std::exception();
        int min_players = std::stoi(s[0]);
        int max_players = std::stoi(s[1]);
        std::string blob;
        const size_t c1 = data.find(',');
        const size_t c2 = c1 == std::string::npos ? c1 : data.find(',', c1 + 1);
        if (c2 != std::string::npos)
            blob = data.substr(c2 + 1, 256);    // (a game's description, not a payload)

        if (m_connections->OpenGame(this, min_players, max_players, blob))
        {
            Message::Make(MessageType::Create,Name()).OnData(SendTo(Peer()));
            m_connections->BroadcastMessage(Message::Make(MessageType::Info, "New Game created"));
            m_connections->BroadcastOpenGames();
            return true;
        }
        return false;
    }
    catch (...)
    {
        DisconnectUser("Create game message should be format: <CREATE:M,N> M-min num playes, N-max numplayers");
        return false;
    }
}
void User::Eject(const std::string& data)
{
    m_connections->Eject(this, data);
}

void User::Approve(const std::string& data)
{
    if (m_connections->Approve(this, data))
        Message::Make(MessageType::Approve, data).OnData(SendTo(m_peer));
}
bool User::RequestToJoin(const std::string& data)
{
    auto creatorName = data;
    return m_connections->RequestToJoin(this,creatorName);
}
bool User::LeaveGame(const std::string& data)
{
    data;
    m_connections->RemoveUserFromAnyGames(this);
    return true;
}

bool User::TryStartGame()
{
    return m_connections->StartGame(this);
}