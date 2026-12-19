-- OTerm Sync Server - D1 (SQLite) schema
-- Apply with: wrangler d1 execute oterm-sync --file=schema.sql

-- Per-namespace bearer-token hash. The raw sync_secret never touches the
-- server; only its SHA-256 is stored for request authentication.
CREATE TABLE IF NOT EXISTS spaces (
  ns          TEXT PRIMARY KEY,            -- 32-char hex namespace id
  secret_hash TEXT NOT NULL,               -- sha256(sync_secret)
  created_at  INTEGER NOT NULL
);

-- Sync objects. name is one of: manifest | devices | settings | keys
CREATE TABLE IF NOT EXISTS objects (
  ns         TEXT NOT NULL,
  name       TEXT NOT NULL,
  body       TEXT NOT NULL,                -- JSON payload (ciphertext for devices/settings)
  updated_at INTEGER NOT NULL,
  PRIMARY KEY (ns, name)
);

-- One-time pairing records: short code -> payload for the claiming device.
CREATE TABLE IF NOT EXISTS pairs (
  code       TEXT PRIMARY KEY,             -- e.g. "K7F2-9QX3"
  payload    TEXT NOT NULL,                -- JSON: {ns, secret, founder_fp, inviter_pubkey}
  expires_at INTEGER NOT NULL
);

-- Brute-force protection for /v1/claim (per source IP).
CREATE TABLE IF NOT EXISTS claim_attempts (
  ip           TEXT PRIMARY KEY,
  window_start INTEGER NOT NULL,
  count        INTEGER NOT NULL DEFAULT 0
);

-- License binding: one signed license id owns at most one namespace.
-- Only the lid hash is stored; the server never sees user identity.
CREATE TABLE IF NOT EXISTS license_spaces (
  lid_hash TEXT PRIMARY KEY,               -- sha256(license lid bytes)
  ns       TEXT NOT NULL,
  bound_at INTEGER NOT NULL
);
