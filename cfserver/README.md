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

## Local development

```bash
npm run db:init:local        # create tables in local D1 emulator
npm run dev                  # wrangler dev → http://localhost:8787
```

## Cost

Free tier covers: 100k Worker req/day, D1 100k writes + 5M reads/day.
A sync round-trip is <10 requests and sync data is ~KBs per space — the
free tier is effectively unlimited for this workload.
