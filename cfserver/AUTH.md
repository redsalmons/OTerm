# OTerm Accounts & Licensing — merged service design

## Deployment checklist (implemented security controls)

Checkout creation is not implemented. A queued purchase is **not** a
Pro grant. Sync spaces are account-derived (SPEC §1.2 enroll); the old
pairing-code exchange was removed.

1. Apply `schema.sql` before switching Workers. Set `STORAGE_KEY` as a
   Worker secret (32 random bytes encoded as 64 hex digits, independent
   per deployment). Back it up separately from D1. Do not replace it
   without re-encrypting existing rows. Never use the issuer key here.
   The same `STORAGE_KEY` is the HMAC key used to derive account sync
   secrets (SPEC §1.2) — rotating it invalidates all account sync
   credentials.
2. Run `POST /api/v1/admin/keys/migrate` with `X-Admin-Token` until
   `migrated` is zero (25 rows per call). Old backups may still contain
   plaintext. New imports use AES-GCM with row-specific AAD.
   The Worker sees plaintext during processing; this protects D1 at rest,
   not a compromised Worker or an authorized export.
3. Set distinct Worker secrets `ADMIN_TOKEN` and `EXPORT_TOKEN`. Export
   requires both `X-Admin-Token` and `X-Export-Token`. Successful exports
   record source IP, department, count and time in `admin_audit`. This is
   operator-wide access, not a customer purchase/download interface.
4. Only enable `PRIVATE_LOGIN=1` on a private deployment. Admin passwords
   require 12-1024 characters. Resetting a password invalidates sessions.
   Login limits: 30 requests per IP and 5 per normalized email in five
   minutes. Use a trusted ingress for `CF-Connecting-IP`. Enable the
   scheduled cleanup in Wrangler for expired sessions and rate buckets.
5. Build the app with `-DOTERM_ACCOUNT_ORIGIN=https://<trusted-worker-host>`.
   Without this option online activation is disabled; local checks remain.
   `POST /api/v1/activate {key,device_id}` and `POST /api/v1/status {key}` use
   HTTPS. Revocations are checked against `revoked_licenses` in D1;
   the issuer's local revocations are not replicated automatically.

Public entry point: **one CF Worker (`cfserver`) + one D1 database** serving
both sync (SPEC.md) and user management. The issuer private key lives on
**licserver**, which is publicly reachable but accepts only TLS
connections presenting CF's client certificate (mTLS) — unsigned
connections are refused at the TLS handshake, before HTTP.

```
                 ┌─────────────────────────── Cloudflare ───────────────────────────┐
  app ─────────→ │ cfserver Worker                                                  │
                 │   /api/v1/{ns}/manifest /{ns}/obj/*         sync blobs (SPEC.md)      │
                 │   /api/v1/sync/enroll                       account sync credentials  │
                 │   /api/v1/auth/login|logout               OAuth + password login      │
                 │   /api/v1/me /api/v1/me/devices               entitlements & devices      │
                 │   /api/v1/activate /api/v1/status             device bindings (app)       │
                 │   /api/v1/iap/verify                      MAS StoreKit receipts       │
                 │   /api/v1/iap/checkout + /webhook/creem      Creem payment → key         │
                 │ D1: spaces objects license_spaces users sessions licenses          │
                 │     activations                                                 │
                 └───────────────┬──────────────────────────────────────────────────┘
                                 │ HTTPS + Access service token
                                 │ Cloudflare proxy -> origin: per-hostname AOP
                                 │ licserver requires & pins the AOP leaf.
                 ┌───────────────▼──────────────┐
                 │ nginx vhost -> licserver      │  holds LIC_PRIVKEY
                 │   /internal/mint              │  sign OT- key
                 │   /internal/verify-iap        │  verify Apple transactions
                 │ — every path is mTLS-gated;   │
                 │   verify-only shape serves    │
                 │   air-gapped customers        │
                 └───────────────────────────────┘
```

## Roles

- **cfserver** — everything public-facing: sync blobs, sync enrollment,
  accounts, purchase webhook, key delivery, ns binding.
  Verifies `OT-` signatures locally with `LICENSE_PUBKEY`. Never sees
  the issuer private key.
- **licserver** — signing oracle on a public endpoint gated by mTLS:
  `node:https` with `requestCert: true, rejectUnauthorized: true`, CA
  pinned to the dedicated client CA. The proxy presents the AOP certificate.
  Access, not AOP, identifies the calling Worker.
  Two further deployment shapes: `LIC_PRIVKEY` set = full signer;
  unset = verify-only. Without TLS only loopback HTTP is available.
- **app** — holds session token + key locally; Pro state derives from
  the key's local signature check.

## Flows

### Login — two tracks, one users table

**Public track: third-party OAuth** via `POST /api/v1/auth/oauth
{provider, credential}`. First login auto-provisions the account.
Every account is identified by `account_id` = `provider:subject`
(`github:12345`, `apple:001234.…`, `local:user@example.com`) — never by
email. Email is optional contact metadata only.

- `apple`: `credential` is the Sign in with Apple identity token (JWT).
  The Worker fetches `appleid.apple.com/auth/keys` (cached per instance),
  verifies the RS256 signature, `iss`, `aud` (= `APPLE_CLIENT_ID` var)
  and `exp`. Apple sends `email` only on the first authorization (a
  privaterelay address counts); it is stored when present.
- `github`: `credential` is an access token. The Worker fetches `/user`
  and `/user/emails` from GitHub and keeps the primary address when
  verified.
- `google`: `credential` is the OIDC `id_token` (JWT) minted by the
  server-side code exchange in `/auth/google/callback`. JWKS at
  `https://www.googleapis.com/oauth2/v3/certs`, `iss` must be
  `https://accounts.google.com` or `accounts.google.com`, `aud` =
  `GOOGLE_CLIENT_ID`. `email` is stored only when `email_verified` is
  true.
- `microsoft`: `credential` is the OIDC `id_token` (JWT) minted by the
  server-side code exchange in `/auth/microsoft/callback`. JWKS at
  `https://login.microsoftonline.com/{tid}/discovery/v2.0/keys` (tid from
  the token's `tid` claim). The app registration is
  **personal Microsoft accounts only**, so `tid` must equal the consumer
  tenant `9188040d-6c67-4c5b-b112-36a304b66dad` and `iss` must equal
  `https://login.microsoftonline.com/{tid}/v2.0`; `aud` =
  `MICROSOFT_CLIENT_ID`. `subject` is the `oid` claim (globally unique
  across tenants). `email` is stored only when present and containing
  `@` — personal-account emails are not guaranteed verified, so they are
  contact metadata like every other provider.

Apply `schema.sql` before deployment. `oauth_identities` records the
login source — provider + `sub`/`id`/`oid` → account_id. Identities are
never linked by email: the same mailbox on two providers is two
independent accounts.

### Desktop build

Set `-DOTERM_ACCOUNT_ORIGIN=https://<worker-host>` and
`-DOTERM_GITHUB_CLIENT_ID=<public-client-id>` in each CMake build directory
(`build_mac` and `build_x86` for universal packages). Enable Device Flow
on the GitHub OAuth App. No client secret belongs in a desktop build.
For Apple, enable Sign in with Apple on the explicit App ID, regenerate
the distribution profile and set Worker `APPLE_CLIENT_ID` to the bundle ID.
Store packaging copies the capability from the profile. Other builds show
the Apple button only when signed with the same entitlement.

Settings > Account restores the Worker session from Keychain on macOS or
DPAPI on Windows; Linux keeps it in memory. Refresh fetches `/api/v1/me`.
Sign-out clears the local session and account-installed license, not a
separately installed key. Remote logout is best effort if offline.

**Private-network track: password.** OAuth providers are unreachable
from an intranet, so self-hosted deployments keep the password path:
admin sets a default password (`/api/v1/admin/users {email, password}`,
PBKDF2-SHA256 600k → `pass_hash`/`salt`), employees log in with
`POST /api/v1/auth/login {email, password}` → same session issuance.

Same `users`/`sessions` schema for both; `pass_hash` stays NULL on
OAuth-only accounts.

### Purchase → key (two channels, one entitlement)

Both channels land on the same account entitlement — the `OT-` key is
just the delivery artifact. Wherever the user buys, logging in on any
platform unlocks Pro there.

**Channel A — Mac App Store IAP** (required by 3.1.1; no key-entry UI
in MAS builds):

1. MAS app "Upgrade to Pro" → login first → StoreKit sheet.
2. Authenticated `GET /api/v1/iap/account` returns a stable UUID. Pass this
   as StoreKit `appAccountToken`, then POST `{signedTransaction}` (JWS)
   to `/api/v1/iap/verify` with the same bearer session.
3. Configure Worker secrets `SIGNER_ACCESS_ID`, `SIGNER_ACCESS_SECRET` and
   `APPLE_PRODUCT_ID`. The signer uses Apple's official library, production
   environment, online certificate checks, `APPLE_ROOTS` (comma-separated
   DER file paths), `APPLE_BUNDLE_ID` and numeric `APPLE_APP_ID`.
   Only the configured non-consumable with a matching account token and
   no revocation date is accepted. Legacy transactions without a token
   require manual reconciliation. The unique provider/original transaction
   ID and a D1 trigger queue issuance once.
4. A recorded purchase queues `mint_queue`; the Worker drains it inline
   (and the cron retries on failure): `POST <signer>/api/v1/admin/mint` with the
   Access token + `X-Admin-Token` (`SIGNER_ADMIN_TOKEN` secret), then
   seals the key into `licenses` and binds it to the account.
5. The `OT-` key is fetched silently via `/api/v1/me` and used internally —
   never shown to the user.
6. Restore: StoreKit `restoreCompletedTransactions` → same verify path.
7. Refund: Apple App Store Server Notifications V2 → `POST /api/v1/webhook/apple`
   forwards `signedPayload` to the issuer's
   `/internal/apple-notification` (Apple root certs live there), and on
   a verified `REFUND` the bound license is revoked in D1 and at the
   issuer.

**Channel B — website / direct purchase** (Windows, Linux, sideloaded
mac; also covers 3.1.3(b) cross-platform unlocking):

1. Authenticated `POST /api/v1/iap/checkout` ensures the account's
   purchase token, then calls `POST {CREEM_API_BASE}/v1/checkouts` with
   `x-api-key` (secret `CREEM_API_KEY`), `product_id=CREEM_PRODUCT_ID`,
   `request_id` = the purchase token, `success_url` = `/api/v1/iap/done`
   and `metadata.account_id`. The client opens the returned
   `checkout_url` in the system browser. Accounts already holding a live
   license get `already_pro` (409) instead of a second checkout.
2. `POST /api/v1/webhook/creem` verifies `creem-signature` =
   HMAC-SHA256(raw body, `CREEM_WEBHOOK_SECRET` secret). On
   `checkout.completed` it requires a matching `product.id`, `order.status
   = paid` and a known `request_id`, then records the purchase against
   `order.id` (unique + idempotent) and queues minting — same pipeline as
   channel A. On `refund.created` the account's license is revoked.
   Other event types are ignored. `GET /api/v1/iap/done` is the post-
   payment landing page only; the webhook is the source of truth.
3. Sign in with Apple is also available off-Apple platforms via the web
   flow: `POST /api/v1/auth/apple/start` → browser at appleid.apple.com →
   `POST /api/v1/auth/apple/callback` (form_post, server exchanges the
   code with an ES256 client_secret from `APPLE_WEB_KEY`) →
   `GET /api/v1/auth/apple/poll?state=` hands the session to the client.
   Vars: `APPLE_WEB_CLIENT_ID` (Services ID), `APPLE_TEAM_ID`,
   `APPLE_KEY_ID`; secret `APPLE_WEB_KEY` (.p8). States live 10 minutes
   in `web_auth`, single-use.
4. GitHub sign-in uses the same web flow on all platforms:
   `POST /api/v1/auth/github/start` → browser at github.com →
   `GET /api/v1/auth/github/callback` (server exchanges the code with
   `GITHUB_CLIENT_SECRET`) → `GET /api/v1/auth/github/poll?state=`.
   Var: `GITHUB_CLIENT_ID` (OAuth App client id); secret
   `GITHUB_CLIENT_SECRET`. The callback URL must be registered on the
   OAuth App.
5. Google and Microsoft sign-in reuse the identical web-flow shape on
   all platforms — the browser flow, not a per-platform SDK:

   ```
   POST /api/v1/auth/{google|microsoft}/start    → {url, state}
   browser → provider authorize page → our callback
   GET|POST /api/v1/auth/{google|microsoft}/callback
        server-side code exchange (client_secret never leaves Worker)
        → OIDC id_token → shared verify → provisionAccount → session
   GET /api/v1/auth/{google|microsoft}/poll?state= → {token, expires_at}
   ```

   | | google | microsoft |
   |---|---|---|
   | authorize | `accounts.google.com/o/oauth2/v2/auth` | `login.microsoftonline.com/consumers/oauth2/v2.0/authorize` |
   | token | `oauth2.googleapis.com/token` | `login.microsoftonline.com/consumers/oauth2/v2.0/token` |
   | scope | `openid email profile` | `openid email profile` |
   | callback | `/api/v1/auth/google/callback` | `/api/v1/auth/microsoft/callback` |
   | var | `GOOGLE_CLIENT_ID` | `MICROSOFT_CLIENT_ID` |
   | secret | `GOOGLE_CLIENT_SECRET` | `MICROSOFT_CLIENT_SECRET` |

   `apple`, `google` and `microsoft` all verify OIDC id_tokens; share one
   `oidcVerify(env, token, {jwksUrl, issuers, audience})` helper — the
   existing `appleVerify` generalizes to it (JWKS cache, `iss` allowlist,
   `aud`, `exp`). `microsoft` extra check: `tid` must be the consumer
   tenant GUID. Do not copy-paste three signature verifiers.

   States reuse `web_auth` (10 min TTL, single-use) and each provider has
   its own rate-limit bucket (`google-web`, `microsoft-web`, `…-poll`).

   Every successful callback page (apple, github, google, microsoft)
   auto-redirects to `oterm://oauth/done` so the browser bounces the user
   back into the app. The URL carries no data — the session still arrives
   only via `poll`. macOS declares the scheme in Info.plist
   (`CFBundleURLTypes`); Windows self-registers `HKCU\Software\Classes\oterm`
   and Linux writes `~/.local/share/applications/oterm.desktop` +
   `xdg-mime`. Second-instance launches forward the URL to the running
   instance (mailslot on Windows, abstract unix datagram on Linux) which
   just raises the window. Unregistered → the page falls back to
   "close this page" as before.

   Provider availability is a client concern: the account panel shows
   every configured provider button. Google is unreachable from mainland
   China — that is a user-side limitation, the flow still fails safely
   (browser shows the provider's own unreachable page; the poll simply
   expires). Do not hide buttons by geo-IP heuristics on the server.

**Rules keeping this compliant**: MAS build must offer the same
content via IAP (it does — channel A) for outside-purchase unlock to be
allowed under 3.1.3(b); ordering is **login before IAP** so the receipt
binds to the account immediately (no orphaned entitlement when the app
is reinstalled).

**Open**: IAP price parity vs. covering Apple's 15–30% cut; entitlement
`feat` value shared by both channels.

### Login & devices

- `POST /api/v1/auth/login {email, password}` → bearer session token (D1).
- `POST /api/v1/auth/oauth {provider, credential}` → same session token.
- `POST /api/v1/auth/logout` → drops the current session.
- `GET /api/v1/me` → `{id, email, pro, key}` (`id` is `provider:subject`;
  `email` may be null; `key` is the sealed license bound to the account,
  unsealed on delivery; absent when no key is bound).
- `GET /api/v1/me/devices`, `POST /api/v1/me/deactivate {device_id}` —
  self-service device management (no cap; same license shares one sync
  space anyway — sharing an account means sharing its synced config).
- `POST /api/v1/activate {key, device_id}` and `POST /api/v1/status` live on
  **cfserver** now — the app never talks to licserver. Both verify the
  key (see SPEC.md §1.1 for the two-mode bound/unbound signature) and,
  for `/activate`, record the hashed binding in D1 `activations`.
  Verification order:
  1. unbound verify — ok ⇒ legacy/gift key;
  2. else resolve `licenses.account_id` by `lid_hash` and verify
     `payload ‖ account_id` — ok ⇒ account-bound key;
  3. both fail ⇒ `403 license_invalid`.
  When the request also carries a session (`Authorization: Bearer`):
  an owned key activated under a *different* account gets
  `409 wrong_account`; an unbound key with no recorded owner gets
  **claimed** (`licenses.account_id` + `users.key_lid_hash` set) —
  gift/Console-minted keys become bound this way.

### Login-identity migration — relay, not sharing

An account may replace its login identity (e.g. Microsoft → Google),
one at a time. `account_id` is minted from the *first* identity's
`provider:subject` and then treated as an **opaque immutable id** —
it never changes for the account's lifetime.

- `oauth_identities` is the only mutable binding: migration deletes the
  old `(provider, subject)` row and inserts the new one, atomically.
  One row per account ⇒ exactly one active login identity.
- Everything keyed by `account_id` survives untouched: bound license
  signatures, purchases, activations, sessions, and the sync space
  (`ns` derives from `account_id`, SPEC §1.2).
- The migrated-away provider can no longer sign in — its
  `oauth_identities` row is gone and a fresh login under it provisions
  a *new, empty* account.
- Optional hardening: on migration, delete all existing sessions so
  stale devices are forced to re-authenticate.

### Sync space creation (unchanged semantics)

`authorize()` on unknown ns: `X-OT-License` → local Ed25519 verify →
`license_spaces(lid_hash → ns)` insert. Identical for official and
self-hosted deployments.

### Self-hosted / air-gapped (key-only mode)

Accounts are a public-internet convenience — private deployments skip
them entirely and run key-only:

1. Purchase by contract/website → we mint `OT-` key(s) on our licserver
   → delivered as a file/attachment (batch per order, `note` per dept).
2. The customer runs the **same cfserver build** on their intranet —
   optionally with `AUTH_ENABLED=1` and **their own users table**:
   their admin imports purchased keys (`/api/v1/admin/keys/import` —
   accepts `{key, dept}` single or `{keys:[{key, dept}]}` batch, one
   order → N dept keys), creates accounts with default passwords
   (`/api/v1/admin/users {email, password}` — PBKDF2-hashed server-side), and
   binds keys to users (`/api/v1/admin/bind {account, lid|lid_hash}` —
   `account` is the account_id; `email` is still accepted for local
   accounts).
   `GET /api/v1/admin/keys/export[?dept=]` returns the same shape `import`
   accepts, so a purchased batch moves into a private deployment as-is.
   Employees then get the identical login → key → sync UX against the
   customer's own D1; our database never sees their users. Or skip
   auth entirely (`AUTH_ENABLED=0`) and image keys onto devices.
3. Their own cfserver (`AUTH_ENABLED=0`) verifies the same key
   signature with the same `LICENSE_PUBKEY` → space creation works
   offline.
4. Org-wide sharing falls out of `1 key = 1 ns` for free: the key
   holder creates the org's space, every other device joins by pairing
   code — all inside the intranet. Departments with different device
   lists get **one key per department** (batch-minted under one order,
   `note` tagged per dept) — each lid binds its own ns, so configs are
   physically isolated. Per-member identity inside a space lives in the
   E2E member list (device fingerprints endorsed by the inviter); the
   server only sees the lid.
5. Optional verify-only licserver gives them self-hosted activation
   visibility; it cannot mint — signing never leaves our hands.

| | public | air-gapped |
|---|---|---|
| identity | account (oauth or password login) | the key itself |
| key delivery | silent via `/api/v1/me` | pasted / imaged in |
| sync backend | our cfserver | their cfserver, same pubkey |
| device mgmt | self-service `/api/v1/me/devices` | verify-only licserver |
| signing | our licserver (mTLS) | ours too — privkey never leaves |

## D1 additions

```sql
users(account_id PK, email_lc NULL UNIQUE, pass_hash, salt, verified,
      created_at, key_lid_hash NULL)            -- account_id = provider:subject
oauth_identities(provider, subject, account_id, PK(provider, subject))
sessions(token_hash PK, account_id, created_at, expires_at)
licenses(lid_hash PK, account_id, key ENCRYPTED, minted_at)
activations(lid_hash, device_hash, first_seen, last_seen, PK(lid_hash, device_hash))
mint_queue(id PK, order_id, account_id, status, created_at, done_at)  -- retry fallback
```

`license_spaces`, `spaces`, `pairs`, `objects`, `members` unchanged.

## licserver additions

- Switch `node:http` → `node:https` with a small one-off CA:
  `TLS_CERT`/`TLS_KEY` (server cert), `CLIENT_CA` (the CA that issued
  CF's client cert), `requestCert + rejectUnauthorized`.
- `POST /internal/mint {feat, email?}` → `{key, lid}`
- `POST /internal/sign-token {purpose, subject, exp}` → `{token}` —
  generic signed-token capability (issuer key) reserved for future
  signed-URL needs; no current consumer since login moved to OAuth.
- Every path requires the client certificate — `/api/v1/activate`/`status`
  moved to cfserver, so the app's old direct calls are gone. The
  verify-only shape (`/api/v1/*`, no privkey) remains for
  air-gapped customer deployments.

## Cloudflare Access and Authenticated Origin Pulls (AOP)

1. Keep `oceanterm.freedomsalmon.com` proxied. Use Full (strict) with
   an Origin CA or publicly trusted server certificate. Keep external
   HTTPS on 443; if necessary use a hostname-only Origin Rule to select
   the actual listener port. Do not change unrelated hosts.
2. Protect the entire hostname with a self-hosted Access application.
   Use a Service Auth policy allowing only the dedicated Worker service
   token, no bypass. Store its ID and secret using `wrangler secret put
   SIGNER_ACCESS_ID` and `wrangler secret put SIGNER_ACCESS_SECRET`.
   Ordinary HTTPS fetch sends these credentials to the fixed IAP endpoint
   only. Do not use a Workers mTLS binding to a proxied hostname.
3. Under SSL/TLS > Origin Server > Authenticated Origin Pulls, upload
   the dedicated client leaf and its key for **this hostname only**.
   Never upload the client CA private key or the license issuer key.
   The origin nginx vhost (TLS terminator, `ssl_client_certificate` +
   `ssl_verify_client on`) trusts the dedicated CA and pins the leaf
   fingerprint; it proxies to licserver on loopback.
   Cloudflare's shared global AOP certificate is not a substitute.
4. Before enabling payment traffic, test that Access denies requests
   without a service token, direct connections without a client certificate
   fail, and an authorized proxied `/healthz` request returns JSON.
   AOP does not itself restrict which visitors can reach the proxy.

## Open items

- Payment provider + webhook signature scheme (Paddle? LemonSqueezy?)
- OAuth app registration + client IDs:
  - Apple — done (Services ID + web flow for non-MAS builds)
  - GitHub — OAuth App, done
  - Google — Cloud Console OAuth client (web application type), callback
    `https://oterm-home.freedomsalmon.com/api/v1/auth/google/callback`;
    OAuth consent screen verification required to lift the 100-user /
    "unverified app" warning (scopes are non-sensitive: openid, email,
    profile — no security assessment)
  - Microsoft — Entra app registration, account type **personal
    Microsoft accounts only**, callback
    `https://oterm-home.freedomsalmon.com/api/v1/auth/microsoft/callback`;
    no review process
- Account linking: `oauth_identities` already maps N identities → one
  account_id, so linking a second login method to an existing account is
  a future UI feature, not a schema change
- IAP price parity vs covering Apple's 15–30% cut
- Caller client-cert CA + rotation procedure
- `wrangler login` + first real deploy still pending
