import { seal } from "./security.js";
import { parseLicenseKey } from "./license.js";

// The issuer sits behind Cloudflare Access + AOP; only this Worker holds
// the service token, and /admin/* additionally needs SIGNER_ADMIN_TOKEN.
const SIGNER_BASE = "https://oceanterm.freedomsalmon.com";

function signerHeaders(env, admin) {
  const headers = {
    "Content-Type": "application/json",
    "CF-Access-Client-Id": env.SIGNER_ACCESS_ID,
    "CF-Access-Client-Secret": env.SIGNER_ACCESS_SECRET,
  };
  if (admin) headers["X-Admin-Token"] = env.SIGNER_ADMIN_TOKEN;
  return headers;
}

/** POST to the issuer. Credentials never follow redirects. */
export async function signerCall(env, path, body, { admin = false } = {}) {
  if (!env.SIGNER_ACCESS_ID || !env.SIGNER_ACCESS_SECRET ||
      (admin && !env.SIGNER_ADMIN_TOKEN)) return null;
  const res = await fetch(`${SIGNER_BASE}${path}`, {
    method: "POST", redirect: "manual",
    headers: signerHeaders(env, admin),
    body: JSON.stringify(body),
  }).catch(() => null);
  if (!res || res.status !== 200) return null;
  return res.json().catch(() => null);
}

/** Mint one license for an order and bind it to the account. */
async function mintOne(env, job) {
  const result = await signerCall(env, "/admin/mint",
    { note: job.order_id, account_id: job.account_id }, { admin: true });
  if (!result || typeof result.key !== "string") return false;
  // Issuer should have bound the key to the account; accept unbound too
  // (older issuers) — binding is then server-side only.
  const lic = await parseLicenseKey(result.key, env.LICENSE_PUBKEY, job.account_id);
  if (!lic) return false;
  const encrypted = await seal(env, `license:${lic.lidHash}`, result.key);
  const now = Math.floor(Date.now() / 1000);
  // A refund can arrive while waiting for the remote signer. Only a still
  // pending job can publish the returned key, in the same D1 transaction.
  const [, , completed] = await env.DB.batch([
    env.DB.prepare(
      `INSERT OR IGNORE INTO licenses (lid_hash, account_id, key, minted_at)
       SELECT ?,?,?,? FROM mint_queue WHERE id=? AND status='pending'`
    ).bind(lic.lidHash, job.account_id, encrypted, lic.issuedDays, job.id),
    env.DB.prepare(
      `UPDATE users SET key_lid_hash = ? WHERE account_id = ?
       AND (key_lid_hash IS NULL OR key_lid_hash IN (SELECT lid_hash FROM revoked_licenses))
       AND EXISTS (SELECT 1 FROM mint_queue WHERE id=? AND status='pending')`
    ).bind(lic.lidHash, job.account_id, job.id),
    env.DB.prepare(
      "UPDATE mint_queue SET status='done', done_at=? WHERE id=? AND status='pending'"
    ).bind(now, job.id)
  ]);
  return !!completed.meta.changes;
}

/**
 * Drain pending mint jobs: called inline after a purchase (best effort)
 * and from the cron trigger for retries. Failed jobs stay pending.
 */
export async function drainMintQueue(env, limit = 5) {
  const { results: jobs } = await env.DB.prepare(
    "SELECT id, order_id, account_id FROM mint_queue WHERE status='pending' ORDER BY id LIMIT ?"
  ).bind(limit).all();
  for (const job of jobs) await mintOne(env, job);
  return jobs.length;
}

/**
 * Revoke a license at the issuer AND in D1. lidHash must be a 64-hex
 * sha256. Used by the refund webhook; also usable by ops tooling.
 */
export async function revokeLicense(env, lidHash, reason) {
  await env.DB.prepare(
    "INSERT OR IGNORE INTO revoked_licenses(lid_hash, revoked_at) VALUES (?,?)"
  ).bind(lidHash, Math.floor(Date.now() / 1000)).run();
  await signerCall(env, "/admin/revoke",
    { lid_hash: lidHash, reason }, { admin: true });
}
