#!/usr/bin/env bash
# One-shot deploy: create D1 if needed -> write database_id -> init schema
# -> deploy. Requires wrangler auth (`wrangler login` or CF_API_TOKEN).
set -euo pipefail
cd "$(dirname "$0")/.."

DB_NAME="oterm-sync"
TOML="wrangler.toml"

if ! npx wrangler whoami >/dev/null 2>&1; then
  echo "not authenticated - run: npx wrangler login   (or set CF_API_TOKEN)" >&2
  exit 1
fi

# 1. database_id: reuse from wrangler.toml, else create the D1 and parse it
DB_ID=$(grep -oP 'database_id\s*=\s*"\K[0-9a-f-]+' "$TOML" || true)
if [ -z "$DB_ID" ]; then
  echo "creating D1 database: $DB_NAME"
  OUT=$(npx wrangler d1 create "$DB_NAME")
  echo "$OUT"
  DB_ID=$(echo "$OUT" | grep -oP 'database_id\s*=\s*"\K[0-9a-f-]+' || true)
  [ -n "$DB_ID" ] || DB_ID=$(echo "$OUT" | grep -oP '"database_id":\s*"\K[0-9a-f-]+' || true)
  [ -n "$DB_ID" ] || DB_ID=$(echo "$OUT" | grep -oP '[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}' | head -1)
  [ -n "$DB_ID" ] || { echo "could not parse database_id from wrangler output" >&2; exit 1; }
  sed -i '' "s/database_id = \".*\"/database_id = \"$DB_ID\"/" "$TOML"
  echo "wrote database_id=$DB_ID into $TOML"
else
  echo "reusing database_id=$DB_ID"
fi

# 2. license gate sanity: refuse to deploy an unconfigured public key
grep -q 'LICENSE_PUBKEY = "FILL_ME"' "$TOML" && {
  echo "LICENSE_PUBKEY is still FILL_ME - set the issuer public key first" >&2
  exit 1
}

# 3. schema + deploy
npx wrangler d1 execute "$DB_NAME" --remote --file=schema.sql
npx wrangler deploy
