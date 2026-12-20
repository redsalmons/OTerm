import { limited, now, randomToken, sha256Hex, unseal } from "./security.js";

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
let appleKeys; // module-level JWKS cache
let refreshAt = 0;

function decodePart(part) {
  return Uint8Array.from(atob(part.replace(/-/g, "+").replace(/_/g, "/")), c => c.charCodeAt(0));
}

async function appleVerify(env, token, audience) {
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
  if (!appleKeys || now() >= refreshAt) {
    appleKeys = await fetch(APPLE_JWKS_URL).then(r => r.json()).catch(() => null);
    if (!appleKeys?.keys?.length) { appleKeys = undefined; return { error: "jwks_unavailable" }; }
    refreshAt = now() + 3600;
  }
  const jwk = appleKeys.keys.find(k => k.kid === header.kid && k.use === "sig");
  if (!jwk) return { error: "unknown_key" };
  const key = await crypto.subtle.importKey("jwk", jwk,
    { name: "RSASSA-PKCS1-v1_5", hash: "SHA-256" }, false, ["verify"]);
  const data = new TextEncoder().encode(`${parts[0]}.${parts[1]}`);
  if (!(await crypto.subtle.verify("RSASSA-PKCS1-v1_5", key, sig, data)))
    return { error: "bad_signature" };
  if (claims?.iss !== APPLE_ISSUER || claims.aud !== audience ||
      !Number.isFinite(claims.exp) || claims.exp <= now() || typeof claims.sub !== "string" || !claims.sub)
    return { error: "bad_claims" };
  // Apple sends the email only on the very first authorization; it may be
  // absent or a privaterelay address. Accounts never depend on it.
  const verified = claims.email_verified === true || claims.email_verified === "true";
  return { subject: claims.sub, email: verified ? claims.email : null };
}

async function githubVerify(token) {
  const headers = { Authorization: `Bearer ${token}`, "User-Agent": "OTerm",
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
 *   apple:  credential = Sign in with Apple identity token (JWT)
 *   github: credential = access token from GitHub Device Flow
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
  const done = msg => new Response(
    `<!doctype html><meta charset="utf-8"><title>OTerm</title>
     <body style="font-family:system-ui;text-align:center;margin-top:20vh"><h1>${msg}</h1>
     <p>You can close this page and return to OTerm.<br>可以关闭本页，回到 OTerm 客户端。</p>`,
    { headers: { "Content-Type": "text/html; charset=utf-8" } });
  if (!webAuthReady(env)) return done("Sign-in unavailable / 登录不可用");
  const form = await request.formData().catch(() => null);
  const state = form?.get("state"), code = form?.get("code");
  const pending = typeof state === "string" && await env.DB.prepare(
    "SELECT state FROM web_auth WHERE state=? AND created_at>?")
    .bind(state, now() - WEB_AUTH_TTL).first();
  if (!pending || typeof code !== "string" || code.length > 8192)
    return done("Sign-in failed / 登录失败");
  const result = await fetch(`${APPLE_ISSUER}/auth/token`, {
    method: "POST", redirect: "manual",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: new URLSearchParams({
      client_id: env.APPLE_WEB_CLIENT_ID, client_secret: await appleClientSecret(env),
      code, grant_type: "authorization_code" })
  }).catch(() => null);
  const data = result?.ok && await result.json().catch(() => null);
  if (typeof data?.id_token !== "string") return done("Sign-in failed / 登录失败");
  const verified = await appleVerify(env, data.id_token, env.APPLE_WEB_CLIENT_ID);
  if (verified.error) return done("Sign-in failed / 登录失败");
  const accountId = await provisionAccount(env, "apple", verified.subject, verified.email);
  const session = await issueSession(env, accountId);
  await env.DB.prepare("UPDATE web_auth SET token=? WHERE state=?")
    .bind(session.token, state).run();
  return done("Signed in / 登录成功");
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

const donePage = msg => new Response(
  `<!doctype html><meta charset="utf-8"><title>OTerm</title>
   <body style="font-family:system-ui;text-align:center;margin-top:20vh"><h1>${msg}</h1>
   <p>You can close this page and return to OTerm.<br>可以关闭本页，回到 OTerm 客户端。</p>`,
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
  return donePage("Signed in / 登录成功");
}

/** GET /api/v1/auth/github/poll?state= */
export const githubPoll = (env, request) => webPoll(env, request, "github-poll");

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
