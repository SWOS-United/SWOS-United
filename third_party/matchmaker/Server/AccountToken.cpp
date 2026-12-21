// OpenSWOS: the account token's check (include/AccountToken.h).
#include "AccountToken.h"
#include <cstring>
#include <vector>

#ifdef SWOS_MM_ED25519
#include <openssl/evp.h>
#endif

namespace {

bool Base64Url(const std::string& in, std::vector<unsigned char>& out)
{
    uint32_t acc = 0;
    int bits = 0;
    out.clear();
    for (char ch : in) {
        int v;
        if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
        else if (ch == '-') v = 62;
        else if (ch == '_') v = 63;
        else return false;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((unsigned char)(acc >> bits));
        }
    }
    return bits < 6 && (acc & ((1u << bits) - 1)) == 0;    // (no stray digit, no stray bits)
}

uint32_t Be32(const unsigned char* p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

bool Verify(const unsigned char key[32], const unsigned char* msg, size_t len, const unsigned char sig[64])
{
#ifdef SWOS_MM_ED25519
    EVP_PKEY* pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, key, 32);
    if (!pkey)
        return false;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    const bool ok = ctx && EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, pkey) == 1 &&
                    EVP_DigestVerify(ctx, sig, 64, msg, len) == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    return ok;
#else
    (void)key; (void)msg; (void)len; (void)sig;
    return false;
#endif
}

} // namespace

bool AccountTokens::CanCheck()
{
#ifdef SWOS_MM_ED25519
    return true;
#else
    return false;
#endif
}

bool AccountTokens::SetKeyHex(const std::string& hex)
{
    m_hasKey = false;
    if (hex.size() != 64)
        return false;
    unsigned char key[32];
    for (size_t i = 0; i < 64; i++) {
        const char ch = hex[i];
        int v;
        if (ch >= '0' && ch <= '9') v = ch - '0';
        else if (ch >= 'a' && ch <= 'f') v = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') v = ch - 'A' + 10;
        else return false;
        key[i / 2] = (unsigned char)((i & 1) ? (key[i / 2] | v) : (v << 4));
    }
    memcpy(m_key, key, 32);
    m_hasKey = true;
    return true;
}

TokenCheck AccountTokens::Check(const std::string& token, uint32_t now, AccountToken& out) const
{
    enum { FIXED = 15, SIG = 64, TOKEN_MAX = 512 };
    if (!m_hasKey || !CanCheck())
        return TokenCheck::NoKey;
    std::vector<unsigned char> b;
    if (token.size() > TOKEN_MAX || !Base64Url(token, b) || b.size() < FIXED + SIG)
        return TokenCheck::Malformed;
    const size_t n = b[14];
    if (memcmp(b.data(), "SWMT", 4) != 0 || b[4] != 1 || n == 0 || b.size() != FIXED + n + SIG)
        return TokenCheck::Malformed;
    // The signature first: nothing in a token is believed before it holds.
    if (!Verify(m_key, b.data(), FIXED + n, b.data() + FIXED + n))
        return TokenCheck::BadSignature;
    out.flags = b[5];
    out.userId = Be32(b.data() + 6);
    out.expires = Be32(b.data() + 10);
    out.name.assign((const char*)b.data() + FIXED, n);
    if (out.userId == 0)
        return TokenCheck::Malformed;
    if (now >= out.expires)
        return TokenCheck::Expired;
    return TokenCheck::Ok;
}

const char* AccountTokens::Text(TokenCheck c)
{
    switch (c) {
    case TokenCheck::Ok:           return "good";
    case TokenCheck::NoKey:        return "this server checks no account tokens";
    case TokenCheck::Malformed:    return "not an account token";
    case TokenCheck::BadSignature: return "not signed by the site";
    case TokenCheck::Expired:      return "expired";
    }
    return "?";
}

bool SameAccountName(const std::string& a, const std::string& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); i++) {
        unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y)
            return false;
    }
    return true;
}
