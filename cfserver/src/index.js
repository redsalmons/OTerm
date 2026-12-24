/**
 * OTerm Sync Server — Cloudflare Worker + D1
 *
 * Zero-knowledge blob store. The server authenticates requests with a
 * per-namespace secret (stored as SHA-256), enforces object size and
 * manifest versioning, and brokers one-time pairing codes. It cannot
 * read any synchronized data: devices/settings payloads are ciphertext
 * produced and consumed only by clients.
 *
 * API: see SPEC.md
 */

import { limited, now as epoch, pairId, seal, sha256Hex, unseal } from "./security.js";
import { hexToBytes, parseLicenseKey, readLicensePayload } from "./license.js";
import { appleCallback, applePoll, appleStart, deactivate, devices, githubCallback, githubPoll, githubStart, googleCallback, googlePoll, googleStart, issueSession, logout, me, microsoftCallback, microsoftPoll, microsoftStart, oauth } from "./accounts.js";
import { purchase, purchaseAccount, iapDone } from "./purchase.js";
import { drainMintQueue } from "./mint.js";

const JSON_HEADERS = { "Content-Type": "application/json", "Cache-Control": "no-store" };
const MAX_OBJECT_BYTES = 1024 * 1024;        // 1 MB per object
const PAIR_TTL_SECONDS = 600;                // pairing code lifetime
const CLAIM_MAX_PER_MINUTE = 20;             // per-IP claim rate limit
const CODE_ALPHABET = "ABCDEFGHJKMNPQRSTUVWXYZ23456789"; // no 0/O/1/I/L
const OBJECT_NAMES = new Set(["devices", "settings", "keys"]);
const NS_PATTERN = /^[0-9a-f]{32}$/;

function respond(data, status = 200) {
  return new Response(JSON.stringify(data), { status, headers: JSON_HEADERS });
}

function fail(code, status) {
  return respond({ error: code }, status);
}

function getSecret(request) {
  const s = request.headers.get("X-OT-Secret");
  return s && s.length >= 16 && s.length <= 128 ? s : null;
}

/**
 * License gate for space creation (first contact with an unknown ns).
 * Returns the license-id hash on success, or a failure Response.
 */
async function checkLicense(env, request, ns) {
  if (env.sandboxOwner) return env.sandboxOwner;
  if (!env.LICENSE_PUBKEY) return fail("license_required", 401);
  const key = request.headers.get("X-OT-License");
  // Same two-mode verify as /activate: unbound first, then look up the
  // owner account for bound keys (lid_hash → account_id).
  let lic = await parseLicenseKey(key, env.LICENSE_PUBKEY);
  if (!lic) {
    const p = await readLicensePayload(key);
    const owner = p && await env.DB.prepare(
      "SELECT account_id FROM licenses WHERE lid_hash=?").bind(p.lidHash).first();
    if (owner?.account_id)
      lic = await parseLicenseKey(key, env.LICENSE_PUBKEY, owner.account_id);
  }
  if (!lic) {
    return fail(key ? "license_invalid" : "license_required", key ? 403 : 401);
  }
  if (await revoked(env, lic)) return fail("revoked", 403);
  const bound = await env.DB.prepare(
    "SELECT ns FROM license_spaces WHERE lid_hash = ?"
  ).bind(lic.lidHash).first();
  if (bound && bound.ns !== ns) return fail("license_in_use", 409);
  return lic.lidHash;
}

/**
 * Verify the bearer secret for a namespace. Returns null on success or a
 * failure Response. On first contact the hash is registered (namespace
 * bootstrap); a valid signed license is required to create the space.
 */
async function authorize(env, request, ns) {
  const secret = getSecret(request);
  if (!secret) return fail("unauthorized", 401);
  const hash = await sha256Hex(secret);
  const row = await env.DB.prepare(
    "SELECT secret_hash FROM spaces WHERE ns = ?"
  ).bind(ns).first();
  if (row) return row.secret_hash === hash ? null : fail("unauthorized", 401);

  const lidHash = await checkLicense(env, request, ns);
  if (lidHash instanceof Response) return lidHash;

  const now = Math.floor(Date.now() / 1000);
  await env.DB.batch([
    env.DB.prepare(
      "INSERT INTO spaces (ns, secret_hash, created_at) VALUES (?, ?, ?)"
    ).bind(ns, hash, now),
    env.DB.prepare(
      "INSERT OR IGNORE INTO license_spaces (lid_hash, ns, bound_at) VALUES (?, ?, ?)"
    ).bind(lidHash, ns, now),
  ]);
  return null;
}

function randomCode() {
  const bytes = new Uint8Array(8);
  crypto.getRandomValues(bytes);
  let code = "";
  for (const b of bytes) code += CODE_ALPHABET[b % CODE_ALPHABET.length];
  return code.slice(0, 4) + "-" + code.slice(4);
}

async function readObject(env, ns, name) {
  const row = await env.DB.prepare(
    "SELECT body, updated_at FROM objects WHERE ns = ? AND name = ?"
  ).bind(ns, name).first();
  return row || null;
}

async function writeObject(env, ns, name, body) {
  await env.DB.prepare(
    `INSERT INTO objects (ns, name, body, updated_at) VALUES (?, ?, ?, ?)
     ON CONFLICT(ns, name) DO UPDATE SET body = excluded.body, updated_at = excluded.updated_at`
  ).bind(ns, name, body, Math.floor(Date.now() / 1000)).run();
}

// ---------- handlers ----------

async function handleGetManifest(env, request, ns) {
  const row = await readObject(env, ns, "manifest");
  if (!row) return fail("not_found", 404);
  return new Response(row.body, { headers: JSON_HEADERS });
}

async function handlePutManifest(env, request, ns) {
  const body = await request.text();
  if (body.length > 64 * 1024) return fail("too_large", 413);

  let manifest;
  try { manifest = JSON.parse(body); } catch { return fail("bad_json", 400); }
  if (typeof manifest.version !== "number" || manifest.version < 0) {
    return fail("bad_version", 400);
  }

  const expected = request.headers.get("X-OT-Expected");
  if (expected === null) return fail("expected_required", 400);

  const now = Math.floor(Date.now() / 1000);
  let result;
  if (expected === "none") {
    // First write only: fails (0 changes) if a manifest already exists.
    result = await env.DB.prepare(
      `INSERT INTO objects (ns, name, body, updated_at) VALUES (?, 'manifest', ?, ?)
       ON CONFLICT(ns, name) DO NOTHING`
    ).bind(ns, body, now).run();
  } else {
    const expectedVersion = parseInt(expected, 10);
    if (Number.isNaN(expectedVersion)) return fail("bad_expected", 400);
    result = await env.DB.prepare(
      `UPDATE objects SET body = ?, updated_at = ?
       WHERE ns = ? AND name = 'manifest' AND json_extract(body, '$.version') = ?`
    ).bind(body, now, ns, expectedVersion).run();
  }
  if (result.meta.changes === 0) return fail("version_conflict", 409);
  return respond({ ok: true, version: manifest.version });
}

async function handleGetObject(env, request, ns, name) {
  const row = await readObject(env, ns, name);
  if (!row) return fail("not_found", 404);
  return new Response(row.body, { headers: JSON_HEADERS });
}

async function handlePutObject(env, request, ns, name) {
  const body = await request.text();
  if (body.length > MAX_OBJECT_BYTES) return fail("too_large", 413);
  try { JSON.parse(body); } catch { return fail("bad_json", 400); }
  await writeObject(env, ns, name, body);
  return respond({ ok: true });
}

async function handlePair(env, request) {
  let data;
  try { data = await request.json(); } catch { return fail("bad_json", 400); }
  const { ns, payload } = data || {};
  if (typeof ns !== "string" || !NS_PATTERN.test(ns)) return fail("bad_ns", 400);
  if (typeof payload !== "string" || payload.length > 8192) return fail("bad_payload", 400);
  const denied = await authorize(env, request, ns);
  if (denied) return denied;

  const expires = Math.floor(Date.now() / 1000) + PAIR_TTL_SECONDS;
  for (let attempt = 0; attempt < 5; attempt++) {
    const code = randomCode();
    const id = await pairId(env, code);
    const encrypted = await seal(env, `pair:${id}:${expires}`, payload);
    const result = await env.DB.prepare(
      "INSERT OR IGNORE INTO pairs (code, payload, expires_at) VALUES (?, ?, ?)"
    ).bind(id, encrypted, expires).run();
    if (result.meta.changes === 1) {
      return respond({ code, expires_in: PAIR_TTL_SECONDS });
    }
  }
  return fail("retry", 500);
}

async function handleClaim(env, request) {
  const ip = request.headers.get("CF-Connecting-IP") || "unknown";
  if (await limited(env, `claim:${ip}`, CLAIM_MAX_PER_MINUTE, 60)) return fail("rate_limited", 429);

  let data;
  try { data = await request.json(); } catch { return fail("bad_json", 400); }
  const { code } = data || {};
  if (typeof code !== "string" || code.length > 16) return fail("bad_code", 400);

  // Atomic one-time claim: only a live record can be deleted, and only once.
  const id = await pairId(env, code.toUpperCase());
  const row = await env.DB.prepare(
    "DELETE FROM pairs WHERE code = ? AND expires_at > ? RETURNING payload, expires_at"
  ).bind(id, epoch()).first();
  if (!row) return fail("invalid_code", 404);
  return respond({ payload: await unseal(env, `pair:${id}:${row.expires_at}`, row.payload) });
}

// ---------- admin (operator / self-hosted admin, X-Admin-Token) ----------

function timingSafeEq(a, b) {
  const ba = new TextEncoder().encode(a), bb = new TextEncoder().encode(b);
  if (ba.length !== bb.length) return false;
  let diff = 0;
  for (let i = 0; i < ba.length; i++) diff |= ba[i] ^ bb[i];
  return diff === 0;
}

function isAdmin(env, request) {
  const t = request.headers.get("X-Admin-Token");
  return !!(env.ADMIN_TOKEN && typeof t === "string" && timingSafeEq(t, env.ADMIN_TOKEN));
}

const EMAIL_PATTERN = /^[^\s@]+@[^\s@]+\.[^\s@]+$/;
const PBKDF2_ITERATIONS = 600_000;

async function readJson(request) {
  try { return await request.json(); } catch { return null; }
}

/** PBKDF2-SHA256 password hash, stored as "iter$saltHex$hashHex". */
async function hashPassword(password, salt = crypto.getRandomValues(new Uint8Array(16))) {
  const key = await crypto.subtle.importKey(
    "raw", new TextEncoder().encode(password), "PBKDF2", false, ["deriveBits"]);
  const bits = await crypto.subtle.deriveBits(
    { name: "PBKDF2", hash: "SHA-256", iterations: PBKDF2_ITERATIONS, salt }, key, 256);
  const hex = (u8) => Array.from(u8, b => b.toString(16).padStart(2, "0")).join("");
  return { passHash: `${PBKDF2_ITERATIONS}$${hex(salt)}$${hex(new Uint8Array(bits))}`,
           salt: hex(salt) };
}

async function login(env, request) {
  if (env.PRIVATE_LOGIN !== "1") return fail("not_found", 404);
  const ip = request.headers.get("CF-Connecting-IP") || "unknown";
  if (await limited(env, `login:${ip}`, 30, 300)) return fail("rate_limited", 429);
  const body = await readJson(request);
  const email = typeof body?.email === "string" ? body.email.trim().toLowerCase() : "";
  if (!EMAIL_PATTERN.test(email) || email.length > 254 ||
      typeof body.password !== "string" || body.password.length > 1024) return fail("bad_request", 400);
  const accountId = `local:${email}`;
  if (await limited(env, `user:${await sha256Hex(accountId)}`, 5, 300)) return fail("rate_limited", 429);
  const row = await env.DB.prepare("SELECT pass_hash,salt FROM users WHERE account_id=?").bind(accountId).first();
  const { passHash } = await hashPassword(body.password, row?.salt ? hexToBytes(row.salt) : undefined);
  if (!row?.pass_hash || !timingSafeEq(passHash, row.pass_hash)) return fail("unauthorized", 401);
  return respond(await issueSession(env, accountId));
}

async function session(env, request) {
  const token = /^Bearer ([a-f0-9]{64})$/.exec(request.headers.get("Authorization") || "");
  if (!token) return null;
  return env.DB.prepare("SELECT account_id FROM sessions WHERE token_hash=? AND expires_at>?")
    .bind(await sha256Hex(token[1]), epoch()).first();
}

async function revoked(env, lic) {
  return env.DB.prepare("SELECT 1 FROM revoked_licenses WHERE lid_hash=?").bind(lic.lidHash).first();
}

async function activation(env, request, activate) {
  const body = await readJson(request);
  const sess = await session(env, request);
  // Unbound keys verify payload-only; bound keys need the account from our
  // licenses table (lid_hash → account_id), then verify payload‖acct.
  let lic = await parseLicenseKey(body?.key, env.LICENSE_PUBKEY);
  let owner = null;
  if (!lic) {
    const p = await readLicensePayload(body?.key);
    if (p) {
      owner = await env.DB.prepare(
        "SELECT account_id FROM licenses WHERE lid_hash=?").bind(p.lidHash).first();
      if (owner?.account_id)
        lic = await parseLicenseKey(body.key, env.LICENSE_PUBKEY, owner.account_id);
    }
  }
  if (!lic) return fail("license_invalid", 403);
  if (owner === null)
    owner = await env.DB.prepare(
      "SELECT account_id FROM licenses WHERE lid_hash=?").bind(lic.lidHash).first();
  // Authenticated callers may not activate someone else's key.
  if (sess && owner?.account_id && owner.account_id !== sess.account_id)
    return fail("wrong_account", 409);
  if (await revoked(env, lic)) return fail("revoked", 403);
  if (activate) {
    if (typeof body.device_id !== "string" || !body.device_id || body.device_id.length > 128)
      return fail("bad_device", 400);
    await env.DB.prepare(`INSERT INTO activations VALUES (?,?,?,?)
      ON CONFLICT(lid_hash,device_hash) DO UPDATE SET last_seen=excluded.last_seen`)
      .bind(lic.lidHash, await sha256Hex(body.device_id), epoch(), epoch()).run();
    // Claim: unbound key + no recorded owner + session → becomes the
    // caller's key (gift/Console-minted keys bind on first activation).
    if (sess && !owner?.account_id) {
      await env.DB.batch([
        env.DB.prepare(
          "UPDATE licenses SET account_id=? WHERE lid_hash=? AND account_id IS NULL"
        ).bind(sess.account_id, lic.lidHash),
        env.DB.prepare(
          "UPDATE users SET key_lid_hash=? WHERE account_id=? AND key_lid_hash IS NULL"
        ).bind(lic.lidHash, sess.account_id),
      ]);
    }
  }
  return respond({ ok: true, valid: true, bound: lic.bound });
}

/** POST /api/v1/admin/users {email, password?, verified?} — create or fetch a local account. */
async function handleAdminUserCreate(env, request) {
  const body = await readJson(request);
  const emailLc = typeof body?.email === "string" ? body.email.trim().toLowerCase() : "";
  if (!EMAIL_PATTERN.test(emailLc)) return fail("bad_email", 400);
  const accountId = `local:${emailLc}`;
  const now = Math.floor(Date.now() / 1000);
  if (body.password !== undefined && (typeof body.password !== "string" ||
      body.password.length < 12 || body.password.length > 1024)) return fail("bad_password", 400);
  const credentials = body.password ? await hashPassword(body.password) : null;
  await env.DB.prepare(
    "INSERT OR IGNORE INTO users (account_id, email_lc, verified, created_at) VALUES (?, ?, ?, ?)"
  ).bind(accountId, emailLc, body?.verified ? 1 : 0, now).run();
  if (credentials) {
    await env.DB.batch([
      env.DB.prepare("UPDATE users SET pass_hash = ?, salt = ? WHERE account_id = ?")
        .bind(credentials.passHash, credentials.salt, accountId),
      env.DB.prepare("DELETE FROM sessions WHERE account_id=?").bind(accountId)
    ]);
  }
  const row = await env.DB.prepare(
    "SELECT account_id, email_lc, verified, key_lid_hash, created_at FROM users WHERE account_id = ?"
  ).bind(accountId).first();
  return respond(row);
}

/** GET /api/v1/admin/users — list accounts. */
async function handleAdminUserList(env) {
  const rows = await env.DB.prepare(
    "SELECT account_id, email_lc, verified, key_lid_hash, created_at FROM users ORDER BY created_at"
  ).all();
  return respond({ users: rows.results });
}

/**
 * POST /api/v1/admin/keys/import — import issued license(s).
 * Body: {key, dept?} or {keys: [{key, dept?}, ...]} for batch purchases
 * (one order → N keys, e.g. one per department).
 * Returns per-item results: ok | license_invalid | already_imported.
 */
async function handleAdminKeyImport(env, request) {
  const body = await readJson(request);
  const items = Array.isArray(body?.keys) ? body.keys
              : body?.key ? [body] : null;
  if (!items || items.length === 0 || items.length > 200)
    return fail("bad_request", 400);

  const results = [];
  for (const item of items) {
    const lic = await parseLicenseKey(item?.key, env.LICENSE_PUBKEY);
    if (!lic) { results.push({ status: "license_invalid" }); continue; }
    const encrypted = await seal(env, `license:${lic.lidHash}`, item.key);
    const r = await env.DB.prepare(
      "INSERT OR IGNORE INTO licenses (lid_hash, account_id, key, dept, minted_at) VALUES (?, NULL, ?, ?, ?)"
    ).bind(lic.lidHash, encrypted, item?.dept ?? null, lic.issuedDays).run();
    results.push(r.meta.changes === 0
      ? { lid: lic.lid, status: "already_imported" }
      : { lid: lic.lid, lid_hash: lic.lidHash, status: "ok" });
  }
  return respond({ results });
}

/** GET /api/v1/admin/keys — list imported licenses (no raw key material). */
async function handleAdminKeyList(env) {
  const rows = await env.DB.prepare(
    "SELECT lid_hash, account_id, dept, minted_at FROM licenses ORDER BY minted_at"
  ).all();
  return respond({ licenses: rows.results });
}

/**
 * GET /api/v1/admin/keys/export?dept= — export raw keys in the same shape
 * the import endpoint accepts, so a purchased batch can be carried into
 * a private-network deployment as-is.
 */
async function handleAdminKeyExport(env, request) {
  if (!env.EXPORT_TOKEN || env.EXPORT_TOKEN === env.ADMIN_TOKEN ||
      !timingSafeEq(request.headers.get("X-Export-Token") || "", env.EXPORT_TOKEN))
    return fail("export_forbidden", 403);
  const dept = new URL(request.url).searchParams.get("dept");
  const rows = dept
    ? await env.DB.prepare(
        "SELECT lid_hash, key, dept FROM licenses WHERE dept = ? ORDER BY minted_at"
      ).bind(dept).all()
    : await env.DB.prepare(
        "SELECT lid_hash, key, dept FROM licenses ORDER BY minted_at"
      ).all();
  const keys = [];
  for (const row of rows.results) {
    keys.push({ key: await unseal(env, `license:${row.lid_hash}`, row.key), dept: row.dept });
  }
  await env.DB.prepare("INSERT INTO admin_audit(action,source_ip,dept,item_count,created_at) VALUES (?,?,?,?,?)")
    .bind("export", request.headers.get("CF-Connecting-IP") || "unknown", dept, keys.length, epoch()).run();
  return respond({ keys });
}

async function migrateKeys(env) {
  const { results } = await env.DB.prepare("SELECT lid_hash,key FROM licenses WHERE key LIKE 'OT-%' LIMIT 25").all();
  const updates = [];
  for (const row of results) {
    const key = await seal(env, `license:${row.lid_hash}`, row.key);
    updates.push(env.DB.prepare("UPDATE licenses SET key=? WHERE lid_hash=? AND key LIKE 'OT-%'")
      .bind(key, row.lid_hash));
  }
  if (updates.length) await env.DB.batch(updates);
  return respond({ migrated: updates.length });
}

/** POST /api/v1/admin/bind {account, lid|lid_hash} — attach a license to an account. */
async function handleAdminBind(env, request) {
  const body = await readJson(request);
  const accountId = typeof body?.account === "string" && /^[a-z0-9_]+:\S{1,128}$/i.test(body.account)
    ? body.account
    : typeof body?.email === "string" && EMAIL_PATTERN.test(body.email.trim())
      ? `local:${body.email.trim().toLowerCase()}` : null;
  if (!accountId) return fail("bad_account", 400);
  let lidHash = body?.lid_hash;
  if (!lidHash && typeof body?.lid === "string" && /^[0-9a-f]{16}$/i.test(body.lid))
    lidHash = await sha256Hex(hexToBytes(body.lid.toLowerCase()));
  if (typeof lidHash !== "string" || !/^[0-9a-f]{64}$/i.test(lidHash))
    return fail("bad_lid", 400);

  const lic = await env.DB.prepare(
    "SELECT lid_hash FROM licenses WHERE lid_hash = ?"
  ).bind(lidHash.toLowerCase()).first();
  if (!lic) return fail("license_not_found", 404);
  const user = await env.DB.prepare(
    "SELECT account_id FROM users WHERE account_id = ?"
  ).bind(accountId).first();
  if (!user) return fail("user_not_found", 404);

  await env.DB.batch([
    env.DB.prepare("UPDATE users SET key_lid_hash = ? WHERE account_id = ?")
      .bind(lidHash.toLowerCase(), accountId),
    env.DB.prepare("UPDATE licenses SET account_id = ? WHERE lid_hash = ?")
      .bind(accountId, lidHash.toLowerCase()),
  ]);
  return respond({ ok: true, account_id: accountId, lid_hash: lidHash.toLowerCase() });
}

async function lazyCleanup(env) {
  // Cheap probabilistic cleanup of expired pairing records.
  if (Math.random() < 0.05) {
    await env.DB.prepare(
      "DELETE FROM pairs WHERE expires_at <= ?"
    ).bind(Math.floor(Date.now() / 1000)).run();
  }
}

/** Public informational page (landing, privacy). OAuth consent screens link here. */
const page = (title, body) => new Response(
  `<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
   <title>${title} — OceanTerm</title>
   <body style="font-family:system-ui;max-width:42em;margin:4em auto;padding:0 1.5em;line-height:1.65;color:#222">
   ${body}`,
  { headers: { "Content-Type": "text/html; charset=utf-8" } });

const PRIVACY_BODY = `<h1>OceanTerm Privacy Policy</h1>
<p><em>Last updated: December 2026</em></p>
<h2>What we collect</h2>
<ul>
<li><b>Account identity.</b> When you sign in with Apple, GitHub, Google, or
Microsoft we store your email address (and a display name if the provider
sends one) to identify your account. We do not receive your provider
password.</li>
<li><b>Devices and licenses.</b> Device names you register for activation,
and the license/transaction records of purchases.</li>
<li><b>Sync spaces.</b> Terminal-session data you choose to sync between
your devices, plus the minimal metadata needed to route it.</li>
</ul>
<h2>What we do not do</h2>
<p>We do not sell or share personal data with third parties, run ads, or
track usage analytics. Provider sign-in pages are operated by Apple,
GitHub, Google, and Microsoft under their own privacy policies.</p>
<h2>Retention and deletion</h2>
<p>You can deactivate devices and sign out at any time from the app.
Request account deletion by opening an issue on our GitHub project.</p>
<h2>Contact</h2>
<p>github.com/redsalmons/OTerm — open an issue for privacy questions.</p>
<hr>
<h2>OceanTerm 隐私政策</h2>
<p><em>更新日期：2026 年 12 月</em></p>
<h2>我们收集什么</h2>
<ul>
<li><b>账号身份。</b>使用 Apple、GitHub、Google 或 Microsoft 登录时，
我们存储你的邮箱（以及提供者返回的显示名）用于标识账号。
我们不会获得你在提供者处的密码。</li>
<li><b>设备与许可。</b>你为激活注册的设备名，以及购买产生的
许可/交易记录。</li>
<li><b>同步空间。</b>你选择跨设备同步的终端会话数据，以及路由所需的
最少元数据。</li>
</ul>
<h2>我们不做什么</h2>
<p>不出售或与第三方共享个人数据，不投放广告，不做使用行为分析。
各家登录页面由 Apple、GitHub、Google、Microsoft 按其自身隐私政策运营。</p>
<h2>留存与删除</h2>
<p>可随时在应用内停用设备、退出登录。需要删除账号请在我们的
GitHub 项目提交 issue。</p>
<h2>联系我们</h2>
<p>github.com/redsalmons/OTerm —— 隐私问题请提交 issue。</p>`;

export default {
  async fetch(request, env) {
    try {
      const url = new URL(request.url);
      // Public informational pages (OAuth consent screens link here).
      if (request.method === "GET") {
        if (url.pathname === "/") return page("Home",
          `<h1>OceanTerm</h1><p>Terminal session sync across your devices.
           <br>跨设备的终端会话同步。</p>
           <p><a href="/privacy">Privacy Policy / 隐私政策</a></p>`);
        if (url.pathname === "/privacy") return page("Privacy Policy", PRIVACY_BODY);
      }
      // All endpoints live under /api/v1; anything else is not ours.
      const parts = url.pathname.split("/").filter(Boolean); // e.g. ["api","v1",ns,"obj",name]
      if (parts[0] !== "api" || parts[1] !== "v1") return fail("not_found", 404);
      const path = `/${parts.slice(2).join("/")}`;
      const rest = parts.slice(2);
      const method = request.method;

      // Test tickets can only address sync routes in the separate test database.
      // Validate on every request, including previously created namespaces.
      const ticket = request.headers.get("X-OT-License");
      if (ticket?.startsWith("SB-")) {
        if (!env.SANDBOX_DB || !/^SB-[a-f0-9]{64}$/.test(ticket) ||
            !(NS_PATTERN.test(rest[0]) || path === "/pair" || path === "/claim"))
          return fail("license_invalid", 403);
        const grant = await env.SANDBOX_DB.prepare(`SELECT account_hash FROM sandbox_grants
          WHERE ticket_hash=? AND revoked=0 AND expires_at>?`)
          .bind(await sha256Hex(ticket), epoch()).first();
        if (!grant) return fail("license_invalid", 403);
        env = { DB: env.SANDBOX_DB, STORAGE_KEY: env.STORAGE_KEY, sandboxOwner: grant.account_hash };
      }

      if (method === "GET") {
        if (path === "/auth/apple/poll") return await applePoll(env, request);
        if (path === "/auth/github/poll") return await githubPoll(env, request);
        if (path === "/auth/github/callback") return await githubCallback(env, request);
        if (path === "/auth/google/poll") return await googlePoll(env, request);
        if (path === "/auth/google/callback") return await googleCallback(env, request);
        if (path === "/auth/microsoft/poll") return await microsoftPoll(env, request);
        if (path === "/auth/microsoft/callback") return await microsoftCallback(env, request);
        if (path === "/iap/done") return iapDone();
        if (path === "/iap/account")
          return await purchaseAccount(env, await session(env, request));
        if (path === "/me") return await me(env, await session(env, request));
        if (path === "/me/devices")
          return await devices(env, await session(env, request));
      }
      if (method === "POST") {
        if (path === "/auth/login") return await login(env, request);
        if (path === "/auth/oauth") return await oauth(env, request);
        if (path === "/auth/apple/start") return await appleStart(env, request);
        if (path === "/auth/apple/callback") return await appleCallback(env, request);
        if (path === "/auth/github/start") return await githubStart(env, request);
        if (path === "/auth/google/start") return await googleStart(env, request);
        if (path === "/auth/microsoft/start") return await microsoftStart(env, request);
        if (path === "/auth/logout") return await logout(env, request);
        if (path === "/me/deactivate")
          return await deactivate(env, request, await session(env, request));
        if (path === "/activate" || path === "/status")
          return await activation(env, request, path === "/activate");
        if (path === "/webhook/creem" || path === "/iap/verify" ||
            path === "/iap/checkout" || path === "/webhook/apple")
          return await purchase(env, request, session);
        if (path === "/pair") return await handlePair(env, request);
        if (path === "/claim") return await handleClaim(env, request);
      }

      if (rest[0] === "admin") {
        if (env.DISABLE_PUBLIC_ADMIN === "1") return fail("not_found", 404);
        if (!isAdmin(env, request)) return fail("unauthorized", 401);
        if (rest[1] === "users") {
          if (method === "POST") return await handleAdminUserCreate(env, request);
          if (method === "GET") return await handleAdminUserList(env);
        }
        if (rest[1] === "keys") {
          if (rest[2] === "migrate" && method === "POST") return await migrateKeys(env);
          if (rest[2] === "import" && method === "POST")
            return await handleAdminKeyImport(env, request);
          if (rest[2] === "export" && method === "GET")
            return await handleAdminKeyExport(env, request);
          if (!rest[2] && method === "GET") return await handleAdminKeyList(env);
        }
        if (rest[1] === "bind" && method === "POST")
          return await handleAdminBind(env, request);
        return fail("not_found", 404);
      }

      if (rest.length >= 2 && NS_PATTERN.test(rest[0])) {
        const ns = rest[0];
        const denied = await authorize(env, request, ns);
        if (denied) return denied;
        await lazyCleanup(env);

        if (rest[1] === "manifest" && rest.length === 2) {
          if (method === "GET") return await handleGetManifest(env, request, ns);
          if (method === "PUT") return await handlePutManifest(env, request, ns);
        }
        if (rest[1] === "obj" && rest.length === 3 && OBJECT_NAMES.has(rest[2])) {
          if (method === "GET") return await handleGetObject(env, request, ns, rest[2]);
          if (method === "PUT") return await handlePutObject(env, request, ns, rest[2]);
        }
        return fail("not_found", 404);
      }

      return fail("not_found", 404);
    } catch (e) {
      return fail("internal", 500);
    }
  },

  // Periodic cleanup + mint-queue retries (cron trigger)
  async scheduled(event, env) {
    await env.DB.prepare("DELETE FROM claim_attempts WHERE window_start <= ?").bind(epoch() - 300).run();
    await env.DB.prepare("DELETE FROM sessions WHERE expires_at <= ?").bind(epoch()).run();
    await env.DB.prepare(
      "DELETE FROM pairs WHERE expires_at <= ?"
    ).bind(Math.floor(Date.now() / 1000)).run();
    await drainMintQueue(env);
  },
};
