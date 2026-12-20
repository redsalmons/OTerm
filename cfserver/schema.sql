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

-- One-time pairing records: keyed code digest -> AES-GCM envelope.
CREATE TABLE IF NOT EXISTS pairs (
  code       TEXT PRIMARY KEY,
  payload    TEXT NOT NULL,
  expires_at INTEGER NOT NULL
);

-- Brute-force protection for /api/v1/claim (per source IP).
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

-- Accounts (see AUTH.md). account_id is the sole identity: "provider:subject"
-- (github:12345, apple:..., local:user@example.com). Email is only an
-- optional contact field; pass_hash/salt are for self-hosted password login.
CREATE TABLE IF NOT EXISTS users (
  account_id   TEXT PRIMARY KEY,           -- provider:subject
  email_lc     TEXT UNIQUE,                -- optional contact email (may be NULL)
  pass_hash    TEXT,
  salt         TEXT,
  verified     INTEGER NOT NULL DEFAULT 0,
  created_at   INTEGER NOT NULL,
  key_lid_hash TEXT                        -- bound license
);

CREATE TABLE IF NOT EXISTS oauth_identities (
  provider   TEXT NOT NULL,
  subject    TEXT NOT NULL,
  account_id TEXT NOT NULL REFERENCES users(account_id),
  PRIMARY KEY(provider, subject)
);

CREATE TABLE IF NOT EXISTS sessions (
  token_hash TEXT PRIMARY KEY,             -- sha256(bearer token)
  account_id TEXT NOT NULL,
  created_at INTEGER NOT NULL,
  expires_at INTEGER NOT NULL
);

-- Licenses issued by our signer, or imported by a self-hosted admin.
CREATE TABLE IF NOT EXISTS licenses (
  lid_hash   TEXT PRIMARY KEY,             -- sha256(license lid bytes)
  account_id TEXT,                         -- bound account (NULL = unbound)
  key        TEXT NOT NULL,                -- v1: AES-GCM envelope
  dept       TEXT,                         -- self-hosted: org/dept tag
  minted_at  INTEGER NOT NULL
);

-- Activation bookkeeping (no cap — devices sharing a license share its
-- sync space anyway; kept for visibility/self-service).
CREATE TABLE IF NOT EXISTS activations (
  lid_hash    TEXT NOT NULL,
  device_hash TEXT NOT NULL,
  first_seen  INTEGER NOT NULL,
  last_seen   INTEGER NOT NULL,
  PRIMARY KEY (lid_hash, device_hash)
);

-- Retry queue for license minting when the signer is unreachable.
CREATE TABLE IF NOT EXISTS mint_queue (
  id         INTEGER PRIMARY KEY AUTOINCREMENT,
  order_id   TEXT,
  account_id TEXT NOT NULL,
  status     TEXT NOT NULL DEFAULT 'pending',
  created_at INTEGER NOT NULL,
  done_at    INTEGER
);

CREATE TABLE IF NOT EXISTS admin_audit (
  id INTEGER PRIMARY KEY,
  action TEXT NOT NULL,
  source_ip TEXT NOT NULL,
  dept TEXT,
  item_count INTEGER NOT NULL,
  created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS revoked_licenses (
  lid_hash TEXT PRIMARY KEY,
  revoked_at INTEGER NOT NULL
);

-- Server-generated UUID supplied to StoreKit as appAccountToken.
CREATE TABLE IF NOT EXISTS purchase_accounts (
  account_id TEXT PRIMARY KEY REFERENCES users(account_id),
  account_token TEXT NOT NULL UNIQUE
);

CREATE TABLE IF NOT EXISTS purchases (
  provider TEXT NOT NULL,
  transaction_id TEXT NOT NULL,
  account_id TEXT NOT NULL REFERENCES users(account_id),
  created_at INTEGER NOT NULL,
  PRIMARY KEY(provider, transaction_id)
);

CREATE TRIGGER IF NOT EXISTS queue_verified_purchase
AFTER INSERT ON purchases BEGIN
  INSERT INTO mint_queue(order_id, account_id, created_at)
  VALUES (NEW.provider || ':' || NEW.transaction_id, NEW.account_id, NEW.created_at);
END;

-- Short-lived state for browser-based OAuth flows (Apple web sign-in).
-- state is unguessable; token is filled by the provider callback and
-- consumed by a single poll.
CREATE TABLE IF NOT EXISTS web_auth (
  state      TEXT PRIMARY KEY,
  token      TEXT,
  created_at INTEGER NOT NULL
);
