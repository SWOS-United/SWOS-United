#pragma once
// OpenSWOS: who a player is, by their account -- the site's word, not the client's.
//
// The site a fork's accounts live at (SWOS United: Clanwirtschaft's api/auth/key) answers a
// log-in with "matchmaker_token": the account's id, its username and when the token ends,
// signed with Ed25519. The game passes it on (TOKEN:, before LOGIN:) and the server checks the
// signature with the PUBLIC key -- which can check and cannot sign, so it may stand in this
// public source (include/project_identity.h PROJECT_MM_TOKEN_KEY; --token-key for another).
//
// The token, base64url without padding:
//   "SWMT" | version 1 | flags (bit 0: supporter) | user id u32 BE | expires u32 BE (Unix time)
//   | name length n | name, n bytes UTF-8 | 64 bytes: Ed25519 over everything before
//
// A token says who logs in; it is not kept and not sent to anyone. Checking needs OpenSSL
// (CMakeLists.txt, as wss:// does): a server built without it says so and knows no accounts.
#include <cstdint>
#include <string>

struct AccountToken
{
    uint32_t userId = 0;
    uint32_t expires = 0;
    uint8_t flags = 0;
    std::string name;       // the account's username, as the site spells it
};

enum class TokenCheck { Ok, NoKey, Malformed, BadSignature, Expired };

class AccountTokens
{
public:
    // 64 hex digits; false (and no key) for anything else.
    bool SetKeyHex(const std::string& hex);
    bool HasKey() const { return m_hasKey; }
    // Can this build check a signature at all?
    static bool CanCheck();
    TokenCheck Check(const std::string& token, uint32_t now, AccountToken& out) const;
    static const char* Text(TokenCheck c);

private:
    unsigned char m_key[32] = {};
    bool m_hasKey = false;
};

// Two names the same but for the case of A-Z: the game sends a name small, the site spells it.
bool SameAccountName(const std::string& a, const std::string& b);
