# OTerm Sync Protocol — Server SPEC v1

Zero-knowledge encrypted-blob store. The server authenticates requests and
stores JSON blobs per namespace; it never sees plaintext, keys, or user
identity. Any HTTPS service implementing this spec can act as a sync backend
(Cloudflare Worker reference implementation in `src/`; standalone/LAN
implementations may follow).

All endpoints are under `https://<host>/v1/...`. All bodies are JSON.
Errors: `{"error": "<code>"}` with appropriate HTTP status.

---

## 1. Concepts

| Term | Meaning |
|---|---|
| `ns` | Namespace id — 32-char lowercase hex (16 random bytes). Identifies a sync space. |
| `sync_secret` | Bearer credential — random string (16–128 chars). Grants read/write to the space. |
| object | Named JSON blob per space: `manifest`, `keys`, `devices`, `settings` |
| pairing code | One-time short code (`XXXX-XXXX`) exchanged for a pairing payload |

**Authentication**: every namespaced request carries header

```text
X-OT-Secret: <sync_secret>
```

- The server stores only `SHA256(sync_secret)` per namespace.
- **Bootstrap rule**: the first authenticated request to an unknown `ns`
  registers its secret hash — that caller becomes the space owner.
- TLS (HTTPS) is required in production; replay/body-tamper protection is
  delegated to TLS.

## 2. Endpoints

### `GET /v1/{ns}/manifest`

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

### `PUT /v1/{ns}/manifest`

Writes the manifest with **optimistic concurrency**.

```text
X-OT-Expected: <int>   current version the writer based this update on
X-OT-Expected: none    only allowed if no manifest exists (first write)
```

- `200 {ok:true}` on success
- `409 version_conflict` if the stored version != expected — client must
  re-pull, re-merge, retry once
- Body ≤ 64 KB; `version` must be a non-negative integer

### `GET /v1/{ns}/obj/{name}` / `PUT /v1/{ns}/obj/{name}`

Read/write an object. `name ∈ {devices, settings, keys}`.

- PUT body must be valid JSON, ≤ 1 MB.
- `404 not_found` on GET of missing object.

**Write order rule** (clients MUST follow): objects first, manifest last.
Readers therefore always see either a complete old state or a complete new
state.

### `POST /v1/pair`

Creates a one-time pairing code. Requires `X-OT-Secret` for `{ns}`.

```json
Request:  { "ns": "<32-hex>", "payload": "<client-defined string, ≤8KB>" }
Response: { "code": "K7F2-9QX3", "expires_in": 600 }
```

The `payload` is opaque to the server. Clients SHOULD put
`{ns, secret, founder_fp, inviter_pubkey}` inside (see §4).

### `POST /v1/claim`

Exchanges a pairing code for its payload. Unauthenticated (the code is the
credential); rate-limited per IP (20/min).

```json
Request:  { "code": "K7F2-9QX3" }
Response: { "payload": "..." }
Errors:   404 invalid_code  |  429 rate_limited
```

Claim is atomic: a live record can be claimed exactly once; expired records
are rejected.

### `POST /v1/rotate` — reserved (v2)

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

## 4. Pairing payload format (client convention)

```json
{
  "ns": "<32-hex>",
  "secret": "<sync_secret>",
  "founder_fp": "<sha256(founder pubkey)[:16] hex>",
  "inviter_pubkey": "<rsa public key, base64/PEM>",
  "server": "https://oterm-sync.example.workers.dev"
}
```

## 5. Limits

| Item | Limit |
|---|---|
| Object size | 1 MB |
| Manifest size | 64 KB |
| Pairing payload | 8 KB |
| Pairing code TTL | 600 s, one-time |
| Claim rate | 20 / IP / minute |
| ns format | `^[0-9a-f]{32}$` |
| Secret length | 16–128 chars |
