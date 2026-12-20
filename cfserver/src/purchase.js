import { hmac, now } from "./security.js";
import { drainMintQueue, revokeLicense, signerCall } from "./mint.js";

// Access credentials must never follow a redirect or a client-supplied URL.
const IAP_ENDPOINT = "https://oceanterm.freedomsalmon.com/internal/verify-iap";

const reply = (data, status = 200) => Response.json(data, {
  status, headers: { "Cache-Control": "no-store" }
});
const error = (code, status) => reply({ error: code }, status);

async function purchaseToken(env, accountId) {
  const [, account] = await env.DB.batch([
    env.DB.prepare("INSERT OR IGNORE INTO purchase_accounts VALUES (?,?)")
      .bind(accountId, crypto.randomUUID()),
    env.DB.prepare("SELECT account_token FROM purchase_accounts WHERE account_id=?").bind(accountId)
  ]);
  return account.results[0].account_token;
}

export async function purchaseAccount(env, user) {
  if (!user) return error("unauthorized", 401);
  return reply({ account_token: await purchaseToken(env, user.account_id) });
}

// Only the winning INSERT fires the queue trigger, even on concurrent deliveries.
async function record(env, provider, transaction, accountToken, accountId) {
  const owner = await env.DB.prepare("SELECT account_id FROM purchase_accounts WHERE account_token=?")
    .bind(accountToken).first();
  if (!owner || (accountId && accountId !== owner.account_id)) return error("account_mismatch", 403);
  const [insert, existing] = await env.DB.batch([
    env.DB.prepare(`INSERT INTO purchases(provider,transaction_id,account_id,created_at)
      VALUES (?,?,?,?) ON CONFLICT(provider,transaction_id) DO NOTHING`)
      .bind(provider, transaction, owner.account_id, now()),
    env.DB.prepare("SELECT account_id FROM purchases WHERE provider=? AND transaction_id=?")
      .bind(provider, transaction)
  ]);
  if (existing.results[0].account_id !== owner.account_id) return error("transaction_bound", 409);
  // Best-effort mint now; failures stay pending for the cron retry.
  await drainMintQueue(env);
  return reply({ accepted: true, duplicate: !insert.meta.changes });
}

async function apple(env, request, user) {
  if (!user) return error("unauthorized", 401);
  if (!env.SIGNER_ACCESS_ID || !env.SIGNER_ACCESS_SECRET || !env.APPLE_PRODUCT_ID)
    return error("iap_disabled", 503);
  const body = await request.json().catch(() => null);
  if (typeof body?.signedTransaction !== "string" || body.signedTransaction.length > 32768)
    return error("bad_transaction", 400);
  const result = await fetch(IAP_ENDPOINT, {
    method: "POST", redirect: "manual",
    headers: {
      "Content-Type": "application/json",
      "CF-Access-Client-Id": env.SIGNER_ACCESS_ID,
      "CF-Access-Client-Secret": env.SIGNER_ACCESS_SECRET
    },
    body: JSON.stringify({ signedTransaction: body.signedTransaction })
  }).catch(() => null);
  if (!result) return error("signer_unavailable", 503);
  if (result.status !== 200) return error("iap_unverified", result.status === 403 ? 403 : 503);
  const tx = await result.json().catch(() => null);
  if (!tx || typeof tx.appAccountToken !== "string") return error("iap_unverified", 503);
  if (tx.environment !== "Production" || tx.productId !== env.APPLE_PRODUCT_ID ||
      tx.type !== "Non-Consumable" || tx.revocationDate != null || !tx.appAccountToken ||
      typeof tx.originalTransactionId !== "string" || !/^\d+$/.test(tx.originalTransactionId))
    return error("invalid_purchase", 403);
  return record(env, "apple", tx.originalTransactionId, tx.appAccountToken.toLowerCase(), user.account_id);
}

// ---- Creem (Merchant of Record) checkout channel ----

const DONE_URL = "https://oterm-home.freedomsalmon.com/api/v1/iap/done";

/** POST /api/v1/iap/checkout — session-auth: create a Creem checkout bound
 *  to this account's purchase token, return the hosted checkout URL. */
async function creemCheckout(env, user) {
  if (!user) return error("unauthorized", 401);
  if (!env.CREEM_API_KEY || !env.CREEM_PRODUCT_ID) return error("checkout_disabled", 503);
  const bound = await env.DB.prepare(`SELECT l.lid_hash FROM users u
      JOIN licenses l ON l.lid_hash=u.key_lid_hash
      LEFT JOIN revoked_licenses r ON r.lid_hash=l.lid_hash
      WHERE u.account_id=? AND r.lid_hash IS NULL`).bind(user.account_id).first();
  if (bound) return error("already_pro", 409);
  const res = await fetch(`${env.CREEM_API_BASE || "https://api.creem.io"}/v1/checkouts`, {
    method: "POST", redirect: "manual",
    headers: { "x-api-key": env.CREEM_API_KEY, "Content-Type": "application/json" },
    body: JSON.stringify({
      product_id: env.CREEM_PRODUCT_ID,
      request_id: await purchaseToken(env, user.account_id),
      success_url: DONE_URL,
      metadata: { account_id: user.account_id },
    })
  }).catch(() => null);
  const data = res && await res.json().catch(() => null);
  if (!res || res.status !== 200 || typeof data?.checkout_url !== "string")
    return error("checkout_failed", 502);
  return reply({ checkout_url: data.checkout_url });
}

/** POST /api/v1/webhook/creem — deliveries carry
 *  creem-signature: hex HMAC-SHA256(raw body, webhook secret). */
async function creemWebhook(env, request) {
  if (!env.CREEM_WEBHOOK_SECRET || !env.CREEM_PRODUCT_ID) return error("webhook_disabled", 503);
  const signature = request.headers.get("creem-signature") || "";
  if (!/^[a-f0-9]{64}$/.test(signature)) return error("invalid_signature", 403);
  const raw = await request.text();
  const expected = await hmac(env.CREEM_WEBHOOK_SECRET, raw);
  let diff = 0;
  for (let i = 0; i < 64; i++) diff |= expected.charCodeAt(i) ^ signature.charCodeAt(i);
  if (diff !== 0) return error("invalid_signature", 403);
  let event;
  try { event = JSON.parse(raw); } catch { return error("bad_json", 400); }

  if (event?.eventType === "checkout.completed") {
    const co = event.object;
    if (co?.object !== "checkout" || co.status !== "completed" ||
        co.product?.id !== env.CREEM_PRODUCT_ID ||
        co.order?.status !== "paid" || typeof co.order?.id !== "string" ||
        typeof co.request_id !== "string")
      return error("invalid_purchase", 403);
    return record(env, "creem", co.order.id, co.request_id.toLowerCase(),
      co.metadata?.account_id);
  }
  if (event?.eventType === "refund.created") {
    const requestId = event.object?.checkout?.request_id;
    if (typeof requestId !== "string") return reply({ ignored: true });
    const owner = await env.DB.prepare(
      "SELECT account_id FROM purchase_accounts WHERE account_token=?")
      .bind(requestId.toLowerCase()).first();
    if (!owner) return reply({ ignored: true });
    const lic = await env.DB.prepare(
      "SELECT lid_hash FROM licenses WHERE account_id=?").bind(owner.account_id).first();
    if (lic) await revokeLicense(env, lic.lid_hash, `refund:${event.object.id}`);
    return reply({ revoked: !!lic });
  }
  return reply({ ignored: true });
}

/** GET /api/v1/iap/done — post-payment landing page (display only; the
 *  webhook is the source of truth for fulfillment). */
export function iapDone() {
  return new Response(`<!doctype html><html lang="en"><meta charset="utf-8">
<title>OTerm Pro</title><meta name="viewport" content="width=device-width">
<body style="font-family:system-ui;max-width:26em;margin:20vh auto;text-align:center">
<h1>Payment complete / 支付完成</h1>
<p>Your OTerm Pro license is being issued. Return to the app — it will
activate automatically once the account shows Pro.</p>
<p>授权正在签发，请回到 OTerm 客户端，账号显示 Pro 后自动生效。</p>
</body></html>`, { headers: { "Content-Type": "text/html; charset=utf-8" } });
}

/**
 * POST /api/v1/webhook/apple — App Store Server Notifications V2. The signed
 * payload is verified and decoded by the issuer (it holds the Apple root
 * certs); we only act on REFUND for transactions we recorded.
 */
async function appleNotification(env, request) {
  const body = await request.json().catch(() => null);
  if (typeof body?.signedPayload !== "string" || body.signedPayload.length > 65536)
    return error("bad_payload", 400);
  const note = await signerCall(env, "/internal/apple-notification",
    { signedPayload: body.signedPayload });
  if (!note || typeof note.notificationType !== "string") return error("unverified", 403);
  if (note.notificationType !== "REFUND") return reply({ ignored: true });

  const txId = typeof note.originalTransactionId === "string" &&
    /^\d+$/.test(note.originalTransactionId) ? note.originalTransactionId : null;
  if (!txId) return error("unverified", 403);
  const purchase = await env.DB.prepare(
    "SELECT account_id FROM purchases WHERE provider='apple' AND transaction_id=?"
  ).bind(txId).first();
  if (!purchase) return reply({ ignored: true }); // not our transaction
  const lic = await env.DB.prepare(
    "SELECT lid_hash FROM licenses WHERE account_id=?"
  ).bind(purchase.account_id).first();
  if (lic) await revokeLicense(env, lic.lid_hash, `refund:${txId}`);
  return reply({ revoked: !!lic });
}

export async function purchase(env, request, session) {
  const path = new URL(request.url).pathname;
  if (path === "/api/v1/webhook/creem") return creemWebhook(env, request);
  if (path === "/api/v1/webhook/apple") return appleNotification(env, request);
  if (path === "/api/v1/iap/checkout") return creemCheckout(env, await session(env, request));
  return apple(env, request, await session(env, request));
}
