# OTerm Sync Server

Zero-knowledge encrypted-blob store for OTerm config sync.
Reference implementation: Cloudflare Worker + D1. See `SPEC.md` for the
protocol — the same endpoints can be reimplemented on any HTTPS host or LAN.

## Deploy (one-time, ~15 min)

```bash
npm install                  # installs wrangler
npx wrangler login           # Cloudflare account (free tier is enough)

npm run db:create            # prints database_id → paste into wrangler.toml
npm run db:init              # create tables

# Set LICENSE_PUBKEY in wrangler.toml to the issuer's Ed25519 public key
# (hex). For a dev deployment: node tools/keygen.mjs genkey
# Space creation requires a signed license — see SPEC.md §1.1.

npm run deploy               # → https://oterm-sync.<account>.workers.dev
```

Point the client (Settings → Sync → server address) at that URL.
Binding a custom domain is optional; the `workers.dev` URL works as-is.

## Secrets

Never committed — set with `npx wrangler secret put <NAME>` or in a
local `.dev.vars` (gitignored):

| Secret | Purpose |
|---|---|
| `STORAGE_KEY` | 64-hex AES-GCM key; encrypts pairing payloads and stored license keys in D1 |
| `ADMIN_TOKEN` | `X-Admin-Token` for `/admin/*` |
| `EXPORT_TOKEN` | `X-Export-Token` for `/admin/keys/export` (must differ from `ADMIN_TOKEN`) |
| `SIGNER_ACCESS_ID` / `SIGNER_ACCESS_SECRET` | Cloudflare Access service token for the license issuer |
| `SIGNER_ADMIN_TOKEN` | `X-Admin-Token` accepted by the issuer's `/admin/mint`/`/admin/revoke` |
| `CREEM_API_KEY` / `CREEM_WEBHOOK_SECRET` | enables `/api/v1/iap/checkout` + `/api/v1/webhook/creem` (with `CREEM_PRODUCT_ID`/`CREEM_API_BASE` vars) |
| `APPLE_WEB_KEY` | .p8 for Sign in with Apple web flow (with `APPLE_WEB_CLIENT_ID`/`APPLE_TEAM_ID`/`APPLE_KEY_ID` vars) |

Non-secret configuration lives in `wrangler.toml` `[vars]`
(`LICENSE_PUBKEY`, `APPLE_CLIENT_ID`, `APPLE_PRODUCT_ID`,
`PRIVATE_LOGIN`). Identifiers for the Cloudflare Access application —
app/policy/token UUIDs — are deployment inventory, not secrets, but are
kept out of this public repo anyway; the Worker only needs the token's
ID+secret above. See `AUTH.md` for the full model.

## Local development

```bash
npm run db:init:local        # create tables in local D1 emulator
npm run dev                  # wrangler dev → http://localhost:8787
```

## Cost

Free tier covers: 100k Worker req/day, D1 100k writes + 5M reads/day.
A sync round-trip is <10 requests and sync data is ~KBs per space — the
free tier is effectively unlimited for this workload.
