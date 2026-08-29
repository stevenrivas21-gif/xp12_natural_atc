/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef PERSIST_KEYCHAIN_HPP
#define PERSIST_KEYCHAIN_HPP

#include <string>

// The OS credential store, addressed as (service, account) -> secret.
// macOS uses the Keychain, Windows the Credential Manager, Linux a
// permission-restricted file under the plugin's config directory.
//
// The Mistral API key lives here and never in settings.json. get()
// returns an empty string both when there is no entry and when the store
// refuses - callers must treat empty as "no key".
namespace keychain {

bool set(const std::string &service, const std::string &account,
         const std::string &secret);
std::string get(const std::string &service, const std::string &account);
bool erase(const std::string &service, const std::string &account);
bool has(const std::string &service, const std::string &account);

} // namespace keychain

#endif // PERSIST_KEYCHAIN_HPP
