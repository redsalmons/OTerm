import { hmac, limited, now, randomToken, sha256Hex, unseal } from "./security.js";

const reply = (data, status = 200) => Response.json(data, {
  status, headers: { "Cache-Control": "no-store" }
});
const error = (code, status) => reply({ error: code }, status);

export const SESSION_TTL = 86400;

/** Create a session for an account. Returns {token, expires_at}. */
export async function issueSession(env, accountId) {
  const token = randomToken();
  const expires = now() + SESSION_TTL;
  await env.DB.prepare(
    "INSERT INTO sessions(token_hash,account_id,created_at,expires_at) VALUES (?,?,?,?)"
  ).bind(await sha256Hex(token), accountId, now(), expires).run();
  return { token, expires_at: expires };
}

function bearer(request) {
  return /^Bearer ([a-f0-9]{64})$/.exec(request.headers.get("Authorization") || "")?.[1];
}

/** POST /api/v1/auth/logout — drop the current session. */
export async function logout(env, request) {
  const token = bearer(request);
  if (token) {
    await env.DB.prepare("DELETE FROM sessions WHERE token_hash=?")
      .bind(await sha256Hex(token)).run();
  }
  return reply({ ok: true });
}

// ---------- OAuth providers ----------

const APPLE_JWKS_URL = "https://appleid.apple.com/auth/keys";
const APPLE_ISSUER = "https://appleid.apple.com";
const GOOGLE_JWKS_URL = "https://www.googleapis.com/oauth2/v3/certs";
const MICROSOFT_CONSUMER_TID = "9188040d-6c67-4c5b-b112-36a304b66dad";
const oidcJwks = new Map(); // jwksUrl -> {keys, refreshAt}

function decodePart(part) {
  return Uint8Array.from(atob(part.replace(/-/g, "+").replace(/_/g, "/")), c => c.charCodeAt(0));
}

function oidcClaims(token) {
  const parts = token.split(".");
  if (parts.length !== 3) return null;
  try { return JSON.parse(new TextDecoder().decode(decodePart(parts[1]))); }
  catch { return null; }
}

/** Shared OIDC id_token verification: RS256 signature against the
 *  provider JWKS (cached 1h per endpoint), `iss` allowlist, `aud`, `exp`.
 *  Apple, Google and Microsoft all issue OIDC id_tokens — one verifier. */
async function oidcVerify(token, { jwksUrl, issuers, audience }) {
  if (!audience) return { error: "oauth_disabled" };
  const parts = token.split(".");
  if (parts.length !== 3) return { error: "bad_token" };
  let header, claims, sig;
  try {
    const decoder = new TextDecoder();
    header = JSON.parse(decoder.decode(decodePart(parts[0])));
    claims = JSON.parse(decoder.decode(decodePart(parts[1])));
    sig = decodePart(parts[2]);
  } catch { return { error: "bad_token" }; }
  if (header?.alg !== "RS256" || typeof header.kid !== "string") return { error: "bad_token" };
  let cached = oidcJwks.get(jwksUrl);
  if (!cached || now() >= cached.refreshAt) {
    const jwks = await fetch(jwksUrl).then(r => r.json()).catch(() => null);
    if (!jwks?.keys?.length) { oidcJwks.delete(jwksUrl); return { error: "jwks_unavailable" }; }
    cached = { keys: jwks.keys, refreshAt: now() + 3600 };
    oidcJwks.set(jwksUrl, cached);
  }
  const jwk = cached.keys.find(k => k.kid === header.kid && (!k.use || k.use === "sig"));
  if (!jwk) return { error: "unknown_key" };
  const key = await crypto.subtle.importKey("jwk", jwk,
    { name: "RSASSA-PKCS1-v1_5", hash: "SHA-256" }, false, ["verify"]);
  const data = new TextEncoder().encode(`${parts[0]}.${parts[1]}`);
  if (!(await crypto.subtle.verify("RSASSA-PKCS1-v1_5", key, sig, data)))
    return { error: "bad_signature" };
  if (!issuers.includes(claims?.iss) || claims.aud !== audience ||
      !Number.isFinite(claims.exp) || claims.exp <= now() || typeof claims.sub !== "string" || !claims.sub)
    return { error: "bad_claims" };
  return { claims };
}

async function appleVerify(env, token, audience) {
  const verified = await oidcVerify(token, {
    jwksUrl: APPLE_JWKS_URL, issuers: [APPLE_ISSUER], audience });
  if (verified.error) return verified;
  const claims = verified.claims;
  // Apple sends the email only on the very first authorization; it may be
  // absent or a privaterelay address. Accounts never depend on it.
  const verifiedEmail = claims.email_verified === true || claims.email_verified === "true";
  return { subject: claims.sub, email: verifiedEmail ? claims.email : null };
}

async function googleVerify(env, token) {
  const verified = await oidcVerify(token, {
    jwksUrl: GOOGLE_JWKS_URL,
    issuers: ["https://accounts.google.com", "accounts.google.com"],
    audience: env.GOOGLE_CLIENT_ID });
  if (verified.error) return verified;
  const claims = verified.claims;
  return { subject: claims.sub,
           email: claims.email_verified === true ? contactEmail(claims.email) : null };
}

async function microsoftVerify(env, token) {
  // Personal-accounts-only app registration: the tenant id inside the
  // token must be the fixed consumer tenant before we even fetch JWKS.
  const early = oidcClaims(token);
  if (early?.tid !== MICROSOFT_CONSUMER_TID) return { error: "bad_tenant" };
  const verified = await oidcVerify(token, {
    jwksUrl: `https://login.microsoftonline.com/${early.tid}/discovery/v2.0/keys`,
    issuers: [`https://login.microsoftonline.com/${early.tid}/v2.0`],
    audience: env.MICROSOFT_CLIENT_ID });
  if (verified.error) return verified;
  const claims = verified.claims;
  const subject = typeof claims.oid === "string" && claims.oid ? claims.oid : claims.sub;
  // Personal-account emails aren't guaranteed verified; contact only.
  return { subject, email: contactEmail(claims.email || claims.preferred_username) };
}

async function githubVerify(token) {
  const headers = { Authorization: `Bearer ${token}`, "User-Agent": "OceanTerm",
    Accept: "application/vnd.github+json" };
  const get = path => fetch(`https://api.github.com/user${path}`, { headers, redirect: "manual" })
    .then(r => r.ok ? r.json() : null).catch(() => null);
  const [profile, emails] = await Promise.all([get(""), get("/emails")]);
  if (!Number.isSafeInteger(profile?.id)) return { error: "bad_token" };
  const primary = Array.isArray(emails) && emails.find(e => e.primary && e.verified);
  return { subject: String(profile.id), email: primary?.email || null };
}

function contactEmail(value) {
  if (typeof value !== "string") return null;
  const email = value.trim().toLowerCase();
  return email.includes("@") && email.length <= 254 ? email : null;
}

/**
 * POST /api/v1/auth/oauth {provider, credential}
 *   apple:     credential = Sign in with Apple identity token (JWT)
 *   github:    credential = access token from GitHub Device Flow
 *   google|microsoft: credential = OIDC id_token (used by direct/native
 *   integrations; the web flows below bypass this endpoint entirely)
 * The account is "provider:subject" — never an email, which providers may
 * not return at all. First login auto-provisions the account.
 */
export async function oauth(env, request) {
  const ip = request.headers.get("CF-Connecting-IP") || "unknown";
  if (await limited(env, `oauth:${ip}`, 30, 300)) return error("rate_limited", 429);
  const body = await request.json().catch(() => null);
  const provider = body?.provider;
  const cred = body?.credential;
  if (typeof cred !== "string" || cred.length < 8 || cred.length > 16384)
    return error("bad_request", 400);

  let result;
  if (provider === "apple") result = await appleVerify(env, cred, env.APPLE_CLIENT_ID);
  else if (provider === "github") result = await githubVerify(cred);
  else if (provider === "google") result = await googleVerify(env, cred);
  else if (provider === "microsoft") result = await microsoftVerify(env, cred);
  else return error("bad_provider", 400);
  if (result.error) return error(result.error, 403);

  const { subject } = result;
  if (await limited(env, `oauth-user:${await sha256Hex(provider + ":" + subject)}`, 10, 300))
    return error("rate_limited", 429);

  const accountId = await provisionAccount(env, provider, subject, result.email);
  return reply(await issueSession(env, accountId));
}

/** Shared first-login provisioning: insert account + identity, fill a
 *  contact email only when free. Returns "provider:subject". */
async function provisionAccount(env, provider, subject, emailValue) {
  const accountId = `${provider}:${subject}`;
  const email = contactEmail(emailValue);
  const statements = [
    // Emails can collide across providers (same mailbox on GitHub and Apple);
    // they are only contact info, so never let one block account creation.
    env.DB.prepare(`INSERT OR IGNORE INTO users(account_id,verified,created_at)
      VALUES (?,1,?)`).bind(accountId, now()),
    env.DB.prepare(`INSERT OR IGNORE INTO oauth_identities(provider,subject,account_id)
      VALUES (?,?,?)`).bind(provider, subject, accountId),
  ];
  if (email) {
    // Fill in a contact address — only when the account has none and no
    // other account already claimed that address.
    statements.push(env.DB.prepare(
      `UPDATE users SET email_lc=? WHERE account_id=? AND email_lc IS NULL
         AND NOT EXISTS (SELECT 1 FROM users WHERE email_lc=?)`
    ).bind(email, accountId, email));
  }
  await env.DB.batch(statements);
  return accountId;
}

// ---------- Sign in with Apple — web flow (Windows / Linux) ----------
// Browser → appleid.apple.com → form_post callback here → client polls the
// state for its session. Mirrors GitHub Device Flow UX.

const APPLE_WEB_CALLBACK = "https://oterm-home.freedomsalmon.com/api/v1/auth/apple/callback";
const WEB_AUTH_TTL = 600;

const b64url = data => btoa(String.fromCharCode(...new Uint8Array(data)))
  .replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");

/** ES256 client_secret JWT for Apple's token endpoint (max 6 months). */
async function appleClientSecret(env) {
  const der = Uint8Array.from(atob(env.APPLE_WEB_KEY.replace(/-----[^-]+-----|\s/g, "")),
    c => c.charCodeAt(0));
  const key = await crypto.subtle.importKey("pkcs8", der,
    { name: "ECDSA", namedCurve: "P-256" }, false, ["sign"]);
  const enc = s => new TextEncoder().encode(s);
  const header = b64url(enc(JSON.stringify({ alg: "ES256", kid: env.APPLE_KEY_ID, typ: "JWT" })));
  const payload = b64url(enc(JSON.stringify({
    iss: env.APPLE_TEAM_ID, iat: now(), exp: now() + 300,
    aud: "https://appleid.apple.com", sub: env.APPLE_WEB_CLIENT_ID })));
  const sig = await crypto.subtle.sign({ name: "ECDSA", hash: "SHA-256" }, key,
    enc(`${header}.${payload}`));
  return `${header}.${payload}.${b64url(sig)}`;
}

const webAuthReady = env => !!(env.APPLE_WEB_CLIENT_ID && env.APPLE_TEAM_ID &&
  env.APPLE_KEY_ID && env.APPLE_WEB_KEY);

/** POST /api/v1/auth/apple/start → {url, state}; client opens url in a
 *  browser and polls /auth/apple/poll?state=. */
export async function appleStart(env, request) {
  const ip = request.headers.get("CF-Connecting-IP") || "unknown";
  if (await limited(env, `apple-web:${ip}`, 20, 300)) return error("rate_limited", 429);
  if (!webAuthReady(env)) return error("oauth_disabled", 503);
  const state = randomToken();
  await env.DB.batch([
    env.DB.prepare("DELETE FROM web_auth WHERE created_at<?").bind(now() - WEB_AUTH_TTL),
    env.DB.prepare("INSERT INTO web_auth(state,token,created_at) VALUES (?,NULL,?)")
      .bind(state, now())
  ]);
  const url = `${APPLE_ISSUER}/auth/authorize?client_id=${env.APPLE_WEB_CLIENT_ID}` +
    `&redirect_uri=${encodeURIComponent(APPLE_WEB_CALLBACK)}` +
    `&response_type=code&response_mode=form_post&scope=name%20email&state=${state}`;
  return reply({ url, state });
}

/** POST /api/v1/auth/apple/callback — Apple's form_post lands here. The
 *  browser only sees a "close me" page; the session is handed out via poll. */
export async function appleCallback(env, request) {
  if (!webAuthReady(env)) return donePage("Sign-in unavailable / 登录不可用");
  const form = await request.formData().catch(() => null);
  const state = form?.get("state"), code = form?.get("code");
  const pending = typeof state === "string" && await env.DB.prepare(
    "SELECT state FROM web_auth WHERE state=? AND created_at>?")
    .bind(state, now() - WEB_AUTH_TTL).first();
  if (!pending || typeof code !== "string" || code.length > 8192)
    return donePage("Sign-in failed / 登录失败");
  const result = await fetch(`${APPLE_ISSUER}/auth/token`, {
    method: "POST", redirect: "manual",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: new URLSearchParams({
      client_id: env.APPLE_WEB_CLIENT_ID, client_secret: await appleClientSecret(env),
      code, grant_type: "authorization_code" })
  }).catch(() => null);
  const data = result?.ok && await result.json().catch(() => null);
  if (typeof data?.id_token !== "string") return donePage("Sign-in failed / 登录失败");
  const verified = await appleVerify(env, data.id_token, env.APPLE_WEB_CLIENT_ID);
  if (verified.error) return donePage("Sign-in failed / 登录失败");
  const accountId = await provisionAccount(env, "apple", verified.subject, verified.email);
  const session = await issueSession(env, accountId);
  await env.DB.prepare("UPDATE web_auth SET token=? WHERE state=?")
    .bind(session.token, state).run();
  return donePage("Signed in / 登录成功", true);
}

/** Shared poll for the web OAuth flows. {token,expires_at} once the
 *  callback delivered a session; {pending:true} otherwise. Single-use. */
async function webPoll(env, request, bucket) {
  const ip = request.headers.get("CF-Connecting-IP") || "unknown";
  if (await limited(env, `${bucket}:${ip}`, 60, 300)) return error("rate_limited", 429);
  const state = new URL(request.url).searchParams.get("state");
  if (!/^[a-f0-9]{64}$/.test(state || "")) return error("bad_request", 400);
  const row = await env.DB.prepare(
    "SELECT token FROM web_auth WHERE state=? AND created_at>?")
    .bind(state, now() - WEB_AUTH_TTL).first();
  if (!row) return error("expired", 404);
  if (!row.token) return reply({ pending: true });
  await env.DB.prepare("DELETE FROM web_auth WHERE state=?").bind(state).run();
  const account = await env.DB.prepare(
    "SELECT expires_at FROM sessions WHERE token_hash=?")
    .bind(await sha256Hex(row.token)).first();
  return reply({ token: row.token, expires_at: account.expires_at });
}

/** GET /api/v1/auth/apple/poll?state= */
export const applePoll = (env, request) => webPoll(env, request, "apple-poll");

// ---------- Sign in with GitHub — web flow (all platforms) ----------
// Same shape as the Apple web flow: client opens the authorize URL, the
// browser lands on our callback which exchanges the code server-side
// (client_secret stays here), and the client polls for its session.

const GITHUB_WEB_CALLBACK = "https://oterm-home.freedomsalmon.com/api/v1/auth/github/callback";

const githubWebReady = env => !!(env.GITHUB_CLIENT_ID && env.GITHUB_CLIENT_SECRET);

/** Callback landing page. On success the oterm:// scheme bounces the
 *  browser back into the app (LaunchServices on macOS, the registered
 *  protocol handler elsewhere); the link is the manual fallback. */
const donePage = (msg, ok = false) => new Response(
  `<!doctype html><meta charset="utf-8"><title>OceanTerm</title>
   ${ok ? '<meta http-equiv="refresh" content="1;url=oterm://oauth/done">' : ""}
   <body style="font-family:system-ui;text-align:center;margin-top:20vh"><h1>${msg}</h1>
   <p>${ok ? '<a href="oterm://oauth/done">Return to OceanTerm / 返回 OceanTerm</a><br>' : ""}
   You can close this page and return to OceanTerm.<br>可以关闭本页，回到 OceanTerm 客户端。</p>`,
  { headers: { "Content-Type": "text/html; charset=utf-8" } });

/** POST /api/v1/auth/github/start → {url, state} */
export async function githubStart(env, request) {
  const ip = request.headers.get("CF-Connecting-IP") || "unknown";
  if (await limited(env, `github-web:${ip}`, 20, 300)) return error("rate_limited", 429);
  if (!githubWebReady(env)) return error("oauth_disabled", 503);
  const state = randomToken();
  await env.DB.batch([
    env.DB.prepare("DELETE FROM web_auth WHERE created_at<?").bind(now() - WEB_AUTH_TTL),
    env.DB.prepare("INSERT INTO web_auth(state,token,created_at) VALUES (?,NULL,?)")
      .bind(state, now())
  ]);
  const url = "https://github.com/login/oauth/authorize" +
    `?client_id=${env.GITHUB_CLIENT_ID}` +
    `&redirect_uri=${encodeURIComponent(GITHUB_WEB_CALLBACK)}` +
    `&scope=user%3Aemail&state=${state}`;
  return reply({ url, state });
}

/** GET|POST /api/v1/auth/github/callback — GitHub redirects here with
 *  ?code&state. Exchange the code server-side, then hand the session
 *  out through the poll endpoint. */
export async function githubCallback(env, request) {
  if (!githubWebReady(env)) return donePage("Sign-in unavailable / 登录不可用");
  const params = new URL(request.url).searchParams;
  const state = params.get("state"), code = params.get("code");
  const pending = state && await env.DB.prepare(
    "SELECT state FROM web_auth WHERE state=? AND created_at>?")
    .bind(state, now() - WEB_AUTH_TTL).first();
  if (!pending || !code || code.length > 8192)
    return donePage("Sign-in failed / 登录失败");
  const result = await fetch("https://github.com/login/oauth/access_token", {
    method: "POST", redirect: "manual",
    headers: { "Content-Type": "application/x-www-form-urlencoded",
               Accept: "application/json" },
    body: new URLSearchParams({
      client_id: env.GITHUB_CLIENT_ID, client_secret: env.GITHUB_CLIENT_SECRET,
      code })
  }).catch(() => null);
  const data = result?.ok && await result.json().catch(() => null);
  if (typeof data?.access_token !== "string")
    return donePage("Sign-in failed / 登录失败");
  const verified = await githubVerify(data.access_token);
  if (verified.error) return donePage("Sign-in failed / 登录失败");
  const accountId = await provisionAccount(env, "github", verified.subject, verified.email);
  const session = await issueSession(env, accountId);
  await env.DB.prepare("UPDATE web_auth SET token=? WHERE state=?")
    .bind(session.token, state).run();
  return donePage("Signed in / 登录成功", true);
}

/** GET /api/v1/auth/github/poll?state= */
export const githubPoll = (env, request) => webPoll(env, request, "github-poll");

// ---------- Sign in with Google / Microsoft — OIDC web flow ----------
// Same shape as the GitHub web flow, but the code exchange yields an
// OIDC id_token verified by the shared oidcVerify helper. The app
// registration (personal Microsoft accounts only for `microsoft`) and
// the callback URLs live at the providers; secrets stay in the Worker.

const WEB_OIDC = {
  google: {
    authorize: "https://accounts.google.com/o/oauth2/v2/auth",
    token: "https://oauth2.googleapis.com/token",
    callback: "https://oterm-home.freedomsalmon.com/api/v1/auth/google/callback",
    scope: "openid email profile",
    clientId: env => env.GOOGLE_CLIENT_ID,
    secret: env => env.GOOGLE_CLIENT_SECRET,
    verify: googleVerify
  },
  microsoft: {
    authorize: "https://login.microsoftonline.com/consumers/oauth2/v2.0/authorize",
    token: "https://login.microsoftonline.com/consumers/oauth2/v2.0/token",
    callback: "https://oterm-home.freedomsalmon.com/api/v1/auth/microsoft/callback",
    scope: "openid email profile",
    clientId: env => env.MICROSOFT_CLIENT_ID,
    secret: env => env.MICROSOFT_CLIENT_SECRET,
    verify: microsoftVerify
  }
};

const oidcWebReady = (env, cfg) => !!(cfg.clientId(env) && cfg.secret(env));

/** POST /api/v1/auth/{provider}/start → {url, state} */
async function oidcWebStart(env, request, provider) {
  const cfg = WEB_OIDC[provider];
  const ip = request.headers.get("CF-Connecting-IP") || "unknown";
  if (await limited(env, `${provider}-web:${ip}`, 20, 300)) return error("rate_limited", 429);
  if (!oidcWebReady(env, cfg)) return error("oauth_disabled", 503);
  const state = randomToken();
  await env.DB.batch([
    env.DB.prepare("DELETE FROM web_auth WHERE created_at<?").bind(now() - WEB_AUTH_TTL),
    env.DB.prepare("INSERT INTO web_auth(state,token,created_at) VALUES (?,NULL,?)")
      .bind(state, now())
  ]);
  const url = `${cfg.authorize}?client_id=${cfg.clientId(env)}` +
    `&redirect_uri=${encodeURIComponent(cfg.callback)}` +
    `&response_type=code&scope=${encodeURIComponent(cfg.scope)}&state=${state}`;
  return reply({ url, state });
}

/** GET /api/v1/auth/{provider}/callback — provider redirects here with
 *  ?code&state. Server-side exchange → id_token → verify → session. */
async function oidcWebCallback(env, request, provider) {
  const cfg = WEB_OIDC[provider];
  if (!oidcWebReady(env, cfg)) return donePage("Sign-in unavailable / 登录不可用");
  const params = new URL(request.url).searchParams;
  const state = params.get("state"), code = params.get("code");
  const pending = state && await env.DB.prepare(
    "SELECT state FROM web_auth WHERE state=? AND created_at>?")
    .bind(state, now() - WEB_AUTH_TTL).first();
  if (!pending || !code || code.length > 8192)
    return donePage("Sign-in failed / 登录失败");
  const result = await fetch(cfg.token, {
    method: "POST", redirect: "manual",
    headers: { "Content-Type": "application/x-www-form-urlencoded",
               Accept: "application/json" },
    body: new URLSearchParams({
      client_id: cfg.clientId(env), client_secret: cfg.secret(env),
      code, grant_type: "authorization_code", redirect_uri: cfg.callback })
  }).catch(() => null);
  const data = result?.ok && await result.json().catch(() => null);
  if (typeof data?.id_token !== "string")
    return donePage("Sign-in failed / 登录失败");
  const verified = await cfg.verify(env, data.id_token);
  if (verified.error) return donePage("Sign-in failed / 登录失败");
  const accountId = await provisionAccount(env, provider, verified.subject, verified.email);
  const session = await issueSession(env, accountId);
  await env.DB.prepare("UPDATE web_auth SET token=? WHERE state=?")
    .bind(session.token, state).run();
  return donePage("Signed in / 登录成功", true);
}

export const googleStart = (env, request) => oidcWebStart(env, request, "google");
export const googleCallback = (env, request) => oidcWebCallback(env, request, "google");
export const googlePoll = (env, request) => webPoll(env, request, "google-poll");
export const microsoftStart = (env, request) => oidcWebStart(env, request, "microsoft");
export const microsoftCallback = (env, request) => oidcWebCallback(env, request, "microsoft");
export const microsoftPoll = (env, request) => webPoll(env, request, "microsoft-poll");

// ---------- account self-service ----------

/**
 * GET /api/v1/me — account profile + the bound license key (the app needs it
 * for activation/sync; delivered over the authenticated channel).
 */
export async function me(env, user) {
  if (!user) return error("unauthorized", 401);
  const row = await env.DB.prepare(
    `SELECT u.email_lc, u.key_lid_hash, l.key
       FROM users u LEFT JOIN licenses l ON l.lid_hash = u.key_lid_hash
      WHERE u.account_id = ?`
  ).bind(user.account_id).first();
  if (!row) return error("not_found", 404);
  const out = { id: user.account_id, email: row.email_lc, pro: false };
  if (row.key_lid_hash) {
    const revoked = await env.DB.prepare(
      "SELECT 1 FROM revoked_licenses WHERE lid_hash=?"
    ).bind(row.key_lid_hash).first();
    out.pro = !revoked;
    if (!revoked && row.key)
      out.key = await unseal(env, `license:${row.key_lid_hash}`, row.key);
  }
  // Sandbox grants live outside the license ledger; surface a live one so a
  // signed-in test account restores Pro without a StoreKit round-trip. The
  // ticket is recomputed and checked against the stored hash like verify does.
  if (!out.pro && env.SANDBOX_DB) {
    const account = await sha256Hex(user.account_id);
    const { results } = await env.SANDBOX_DB.prepare(
      "SELECT transaction_id, ticket_hash, expires_at FROM sandbox_grants " +
      "WHERE account_hash=? AND revoked=0 AND expires_at>?"
    ).bind(account, now()).all();
    for (const grant of results) {
      const ticket = "SB-" + await hmac(env.STORAGE_KEY, `sandbox:${account}:${grant.transaction_id}`);
      if (await sha256Hex(ticket) === grant.ticket_hash) {
        out.sandbox = { ticket, expires_at: grant.expires_at };
        break;
      }
    }
  }
  return reply(out);
}

/** GET /api/v1/me/devices — activation records for the bound license. */
export async function devices(env, user) {
  if (!user) return error("unauthorized", 401);
  const row = await env.DB.prepare(
    "SELECT key_lid_hash FROM users WHERE account_id=?"
  ).bind(user.account_id).first();
  if (!row?.key_lid_hash) return reply({ devices: [] });
  const rows = await env.DB.prepare(
    "SELECT device_hash, first_seen, last_seen FROM activations WHERE lid_hash=? ORDER BY last_seen DESC"
  ).bind(row.key_lid_hash).all();
  return reply({ devices: rows.results });
}

/**
 * POST /api/v1/me/deactivate {device_id} — remove one activation from the
 * bound license. The caller must know the raw device_id (hashes are
 * never returned in usable form), so a device can only drop itself.
 */
export async function deactivate(env, request, user) {
  if (!user) return error("unauthorized", 401);
  const body = await request.json().catch(() => null);
  if (typeof body?.device_id !== "string" || !body.device_id ||
      body.device_id.length > 128) return error("bad_device", 400);
  const row = await env.DB.prepare(
    "SELECT key_lid_hash FROM users WHERE account_id=?"
  ).bind(user.account_id).first();
  if (!row?.key_lid_hash) return error("no_license", 404);
  const result = await env.DB.prepare(
    "DELETE FROM activations WHERE lid_hash=? AND device_hash=?"
  ).bind(row.key_lid_hash, await sha256Hex(body.device_id)).run();
  if (!result.meta.changes) return error("not_found", 404);
  return reply({ ok: true });
}
