#pragma once
#include <string>
#include <windows.h>

enum class AuthStatus {
    Pending,
    Authenticated,
    Failed,
    Expired
};

class Auth {
public:
    static Auth& get();

    void init();
    void startAuthFlow();

    bool isAuthenticated() const;
    bool isPending() const;
    AuthStatus getStatus() const { return m_status; }

    const std::string& getToken() const { return m_token; }
    const std::string& getUsername() const { return m_username; }

    void setTemporarilyDisabled(bool v) { m_temporarilyDisabled = v; }
    bool isTemporarilyDisabled() const { return m_temporarilyDisabled; }

    // Returns true when auth should block execution (not yet done and not disabled)
    bool shouldBlock() const;

private:
    Auth() = default;

    AuthStatus m_status = AuthStatus::Pending;
    std::string m_token;
    std::string m_username;
    bool m_temporarilyDisabled = false;

    // "/api/v1/app-auth/generate"
    bool requestToken();
    // "/api/v1/app-auth/status"
    bool pollStatus();
};
