# OTerm Sync Protocol — Server SPEC v1

Zero-knowledge encrypted-blob store. The server authenticates requests and
stores JSON blobs per namespace; it never sees plaintext, keys, or user
identity. Any HTTPS service implementing this spec can act as a sync backend
(Cloudflare Worker reference implementation in `src/`; standalone/LAN
implementations may follow).

All endpoints are under `https://<host>/api/v1/...`. All bodies are JSON.
Errors: `{"error": "<code>"}` with appropriate HTTP status.

---

## 1. Concepts

| Term | Meaning |
|---|---|
| `ns` | Namespace id — 32-char lowercase hex. For account spaces it is derived server-side as `SHA256("sync:" + account_id)`. |
| `sync_secret` | Bearer credential (16–128 chars). Grants read/write to the space. For account spaces the server derives it as `HMAC-SHA256(sync_key, "sync:" + account_id)` and hands it out via enrollment (§1.2). |
| `license_key` | Signed license token — gates space creation on hosted deployments (see §1.1). |
| `account_id` | Immutable internal account id (`provider:subject` of the first login, AUTH.md). Login-identity migration relinks `oauth_identities` only — `account_id`, and therefore the sync space, never change. |
| object | Named JSON blob per space: `manifest`, `keys`, `devices`, `settings` |

**Authentication**: every namespaced request carries header

```text
X-OT-Secret: <sync_secret>
```

- The server stores only `SHA256(sync_secret)` per namespace.
- **Bootstrap rule**: the first authenticated request to an unknown `ns`
  registers its secret hash — that caller becomes the space owner.
  This first request MUST also carry a valid license (see §1.1).
- TLS (HTTPS) is required in production; replay/body-tamper protection is
  delegated to TLS.

### 1.1 License-gated registration

All conforming servers — official hosted and self-hosted alike — gate
space creation with a signed license key. The issuer's public key is a
deployment constant (`LICENSE_PUBKEY` in the reference implementation);
private sync is a licensed feature, so the check is identical everywhere.

**License key format**:

```text
payload = binary{ version:u8, lid:8 bytes, feat:u16, issued_days:u32 }
license_key = "OT-" + base32(payload) + "-" + base32(signature)
signature = Ed25519(payload, issuer_private_key)
```

- `lid` is a unique random license id assigned at issue time.
- `feat` is a feature bitmask reserved for product variants.
- `issued_days` is the issue date in days since epoch.
- The private key exists only at the issuer (payment fulfillment). The
  server and clients carry the public key; a leaked server cannot forge
  keys. The same key/signature also unlocks Pro in the app — one
  credential serves both purposes.

**Account binding**: a key may additionally be bound to an account at
mint time. The payload is unchanged — the signature instead covers the
payload concatenated with the account id:

```text
unbound signature = Ed25519(payload, issuer_private_key)
bound signature   = Ed25519(payload || account_id, issuer_private_key)
```

`account_id` is the issuer-known account identifier
(`provider:subject`, e.g. `github:12345`, `apple:000123…`,
`google:1162…`, `microsoft:000f…`) — an opaque
third-party subject id, never an email or other PII. Nothing about the
account is embedded in the key itself.

Verification is two-mode and unambiguous — Ed25519 is deterministic, so
a signature verifies under exactly one message:

1. `verify(sig, payload)`          → ok ⇒ **unbound** key
2. `verify(sig, payload ‖ acct)`   → ok ⇒ key **bound to acct**
3. both fail                        ⇒ invalid key

Verifying a bound key requires knowing its `account_id` first:

- **Servers** resolve it from their own `licenses.account_id` record
  (`lid_hash` lookup — they issued or imported the key).
- **The client** gets it from `GET /api/v1/me` (`id` field) delivered
  together with the key, and persists it alongside the key file for
  offline verification.

An unbound key can be **claimed**: the first authenticated activation
writes the caller's `account_id` into `licenses.account_id` (see
AUTH.md §Activation). Claimed and account-minted keys behave
identically from then on. Rebinding an account-bound key to a different
account is impossible — the signature is fixed; issue a replacement key
instead (and revoke the old `lid`).

**Gate rule**: the first request that would register a secret hash for an
unknown `ns` MUST additionally carry

```text
X-OT-License: <license_key>
```

The server verifies the signature with its configured public key and
enforces **one space per license**: `lid` may be bound to at most one
`ns`. The binding `(SHA256(lid) → ns)` is recorded once space creation
succeeds. Repeating the request with the same `lid` and same `ns` is a
no-op (idempotent retry). After registration the license is not needed —
all subsequent requests authenticate with `sync_secret` alone.

Errors:

- `401 license_required` — no `X-OT-License` on a gated first write
- `403 license_invalid` — malformed key or bad signature
- `409 license_in_use` — `lid` already bound to a different `ns`

The server stores only `SHA256(lid)` and the bound `ns` — no identity,
no plaintext keys.

### 1.2 Account enrollment (hosted deployments)

Account holders never create a `ns`/`secret` themselves — the server
issues them. `GET /api/v1/sync/enroll` with a valid session
(`Authorization: Bearer <session>`):

1. Resolve `account_id` from the session; require a Pro entitlement —
   i.e. a license bound to this account whose Ed25519 signature
   verifies under `LICENSE_PUBKEY` (`payload ‖ account_id`, §1.1).
   A purchase record alone is not sufficient — the license *signature*
   must verify. Else `403 license_required`.
2. Derive `ns` and `secret` deterministically from the account id.
3. Ensure the space exists: insert the `spaces` row if absent; if the
   row exists with a different `secret_hash` (pre-registration squat),
   the account is authoritative for its derived `ns` — rebind it.
4. Respond `{ "ns": "...", "secret": "..." }`.

Every device signed into the same account receives identical
credentials and lands in the same space — no pairing exchange exists.
The secret only gates access to ciphertext blobs; E2E encryption is
unchanged (§3).

Errors: `401 unauthorized` (no/expired session) | `403 license_required`.

## 2. Endpoints

### `GET /api/v1/{ns}/manifest`

Returns the version index object.

```json
{
  "version": 21,
  "objects": {
    "keys":     {"version": 7,  "sha256": "...", "updated_at": 1734567890},
    "devices":  {"version": 15, "sha256": "...", "updated_at": 1734567890},
    "settings": {"version": 4,  "sha256": "...", "updated_at": 1734567890}
  }
}
```

`404 not_found` if the space has no manifest.

### `PUT /api/v1/{ns}/manifest`

Writes the manifest with **optimistic concurrency**.

```text
X-OT-Expected: <int>   current version the writer based this update on
X-OT-Expected: none    only allowed if no manifest exists (first write)
```

- `200 {ok:true}` on success
- `409 version_conflict` if the stored version != expected — client must
  re-pull, re-merge, retry once
- Body ≤ 64 KB; `version` must be a non-negative integer

### `GET /api/v1/{ns}/obj/{name}` / `PUT /api/v1/{ns}/obj/{name}`

Read/write an object. `name ∈ {devices, settings, keys}`.

- PUT body must be valid JSON, ≤ 1 MB.
- `404 not_found` on GET of missing object.

**Write order rule** (clients MUST follow): objects first, manifest last.
Readers therefore always see either a complete old state or a complete new
state.

### `GET /api/v1/sync/enroll`

Account-session only (no `X-OT-Secret`). Returns `{ns, secret}` for the
caller's account space; creates/rebinds the space as needed. See §1.2.
Rate-limited per account.

### `POST /api/v1/sync/reset` — reserved

Account-session only. Deletes all objects of the caller's account
space so the next sync re-founds it. Escape hatch for "every endorsed
device lost, replacement stuck pending" (no member remains to approve).

### `POST /api/v1/rotate` — reserved (v2)

Secret rotation for member removal. Not implemented in v1.

---

## 3. Client protocol summary

### Push (fetch-merge-write)

```text
1. GET manifest                         → compare with local last_manifest
2. GET changed objects                  → merge remote into local (§merge)
3. PUT changed objects                  → upload merged result
4. PUT manifest (X-OT-Expected = old)   → 409 → go to 1 (retry once)
```

The very first write of a new space MUST carry `X-OT-License` (§1.1);
servers ignore it afterwards. Account enrollments (§1.2) create the
`spaces` row directly, so the gate only fires for self-managed spaces.

### Pull

```text
1. GET manifest → if version <= local floor, REJECT (rollback defense)
2. for each object with higher version/different sha256: GET, verify, merge
3. record new local floor = manifest.version
```

### Crypto (client-side only)

- Device identity = one RSA keypair per device (sign PSS + wrap OAEP).
- Every push: fresh random 32-byte key K; data = AES-256-GCM(K, payload);
  K wrapped per member via RSA-OAEP; payload contains sender signature.
- members (`keys` object): entries need self_sig + endorsement sig from a
  valid member; clients verify locally and drop invalid entries.

See `docs/OTERM_SYNC_DESIGN.md` for the full client design.

## 4. Limits

| Item | Limit |
|---|---|
| Object size | 1 MB |
| Manifest size | 64 KB |
| Enroll rate | 20 / account / minute |
| ns format | `^[0-9a-f]{32}$` |
| Secret length | 16–128 chars |
| Spaces per account | 1 (hosted deployments) |
| License key format | `OT-<base32(payload)>-<base32(ed25519 sig)>` |
