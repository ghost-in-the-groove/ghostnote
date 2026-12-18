# 0453. Keep chat keys with the operating system

- Status: Accepted
- Date: 2026-12-16

## Context

A player can use a chat completions endpoint with a key (ADR-0452).
Settings, chat files, crash diagnostics and songs must never contain the
key. A locked store or a desktop without one must still allow a session.

## Decision

Use the facilities already present on each system. A common library such
as QtKeychain would simplify asynchronous access, at the cost of packaging
another library on all systems and checking its fallback modes. We need
only three operations on a single generic password per endpoint.

- Windows uses generic credentials with local-machine persistence for the
  current user. macOS uses a generic Keychain item under Ghostnote Chat.
- Linux uses the Secret Service through libsecret's `/usr/bin/secret-tool`,
  when installed. The absolute path avoids a search. The key travels on
  a pipe, never in arguments or environment variables. No helper is bundled.
- The account is a SHA-256 digest of the complete encoded endpoint, so two
  paths at one service are separate. A failed write keeps the key only
  in memory and reports this to the caller. A failed deletion hides the
  key until exit and reports that deletion could not be confirmed.
- The system calls run in order on one worker that expires when idle.
  Cancelling a turn discards a late lookup. Keys leave this code only in
  the authorization header of a request to the configured endpoint.
  Loopback bypasses proxies, remote addresses must use HTTPS and a redirect
  is refused. Discovery only contacts loopback without credentials.

## Consequences

The key can be used again after a restart only with an available system
store. An endpoint change requires a separate key. Tests supply a session
store and a loopback server, leaving the player's keychain untouched.
