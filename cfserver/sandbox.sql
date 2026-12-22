-- Apply ONLY to the separate SANDBOX_DB after schema.sql.
CREATE TABLE IF NOT EXISTS sandbox_grants (
  transaction_id TEXT PRIMARY KEY,
  account_hash TEXT,
  ticket_hash TEXT UNIQUE,
  expires_at INTEGER NOT NULL,
  revoked INTEGER NOT NULL DEFAULT 0
);
