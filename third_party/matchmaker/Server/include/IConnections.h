#pragma once
#include <string>
#include <enet/enet.h>
#include "AccountToken.h"

class User;

class IConnections {
public:
	virtual ~IConnections() = default;
	virtual bool VerifyName(const std::string& name) = 0;
	virtual bool VerifyVersion(const std::string& version) = 0;
	// OpenSWOS: accounts (AccountToken.h; Connections.h says what each does).
	virtual TokenCheck CheckToken(const std::string& token, AccountToken& out) const = 0;
	virtual bool TokenRequired(const std::string& version) const = 0;
	virtual bool ClaimName(User* who, const std::string& name) = 0;
	// OpenSWOS: the country a player connects from (GeoCountry.h), "" when not known.
	virtual std::string CountryOf(const ENetAddress& address) = 0;
	virtual void BroadcastMessage(const class Message& m) const = 0;;
	virtual void BroadcastActiveUsers() const = 0;
	virtual void OnUserChangeState(class User*) = 0;
	virtual bool OpenGame(User* creator, int min_players, int max_players, const std::string& data) = 0;
	virtual bool RequestToJoin(User* requestor, const std::string& data) = 0;
	virtual void BroadcastOpenGames() const = 0;
	virtual void RemoveUserFromAnyGames(User* user) = 0;
	virtual void Eject(User* owner, const std::string& other) = 0;
	virtual bool Approve(User* owner, const std::string& other) = 0;
	virtual bool StartGame(User* owner) = 0;
};