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

const JSON_HEADERS = { "Content-Type": "application/json" };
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

async function sha256Hex(text) {
  const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(text));
  return Array.from(new Uint8Array(digest), b => b.toString(16).padStart(2, "0")).join("");
}

function getSecret(request) {
  const s = request.headers.get("X-OT-Secret");
  return s && s.length >= 16 && s.length <= 128 ? s : null;
}

/**
 * Verify the bearer secret for a namespace. On first contact the hash is
 * registered (namespace bootstrap); afterwards it must match.
 */
async function authorize(env, ns, secret) {
  if (!secret) return false;
  const hash = await sha256Hex(secret);
  const row = await env.DB.prepare(
    "SELECT secret_hash FROM spaces WHERE ns = ?"
  ).bind(ns).first();
  if (!row) {
    await env.DB.prepare(
      "INSERT INTO spaces (ns, secret_hash, created_at) VALUES (?, ?, ?)"
    ).bind(ns, hash, Math.floor(Date.now() / 1000)).run();
    return true;
  }
  return row.secret_hash === hash;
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
  if (!(await authorize(env, ns, getSecret(request)))) return fail("unauthorized", 401);

  const expires = Math.floor(Date.now() / 1000) + PAIR_TTL_SECONDS;
  for (let attempt = 0; attempt < 5; attempt++) {
    const code = randomCode();
    const result = await env.DB.prepare(
      "INSERT OR IGNORE INTO pairs (code, payload, expires_at) VALUES (?, ?, ?)"
    ).bind(code, payload, expires).run();
    if (result.meta.changes === 1) {
      return respond({ code, expires_in: PAIR_TTL_SECONDS });
    }
  }
  return fail("retry", 500);
}

async function claimRateLimited(env, ip) {
  const now = Math.floor(Date.now() / 1000);
  const row = await env.DB.prepare(
    "SELECT window_start, count FROM claim_attempts WHERE ip = ?"
  ).bind(ip).first();
  if (!row) {
    await env.DB.prepare(
      "INSERT INTO claim_attempts (ip, window_start, count) VALUES (?, ?, 1)"
    ).bind(ip, now).run();
    return false;
  }
  if (now - row.window_start >= 60) {
    await env.DB.prepare(
      "UPDATE claim_attempts SET window_start = ?, count = 1 WHERE ip = ?"
    ).bind(now, ip).run();
    return false;
  }
  if (row.count >= CLAIM_MAX_PER_MINUTE) return true;
  await env.DB.prepare(
    "UPDATE claim_attempts SET count = count + 1 WHERE ip = ?"
  ).bind(ip).run();
  return false;
}

async function handleClaim(env, request) {
  const ip = request.headers.get("CF-Connecting-IP") || "unknown";
  if (await claimRateLimited(env, ip)) return fail("rate_limited", 429);

  let data;
  try { data = await request.json(); } catch { return fail("bad_json", 400); }
  const { code } = data || {};
  if (typeof code !== "string" || code.length > 16) return fail("bad_code", 400);

  // Atomic one-time claim: only a live record can be deleted, and only once.
  const row = await env.DB.prepare(
    "DELETE FROM pairs WHERE code = ? AND expires_at > ? RETURNING payload"
  ).bind(code.toUpperCase(), Math.floor(Date.now() / 1000)).first();
  if (!row) return fail("invalid_code", 404);
  return respond({ payload: row.payload });
}

async function lazyCleanup(env) {
  // Cheap probabilistic cleanup of expired pairing records.
  if (Math.random() < 0.05) {
    await env.DB.prepare(
      "DELETE FROM pairs WHERE expires_at <= ?"
    ).bind(Math.floor(Date.now() / 1000)).run();
  }
}

export default {
  async fetch(request, env) {
    try {
      const url = new URL(request.url);
      const parts = url.pathname.split("/").filter(Boolean); // e.g. ["v1", ns, "obj", name]
      const method = request.method;

      if (parts[0] === "v1" && parts[1] === "pair" && method === "POST") {
        return await handlePair(env, request);
      }
      if (parts[0] === "v1" && parts[1] === "claim" && method === "POST") {
        return await handleClaim(env, request);
      }

      if (parts[0] === "v1" && parts.length >= 3 && NS_PATTERN.test(parts[1])) {
        const ns = parts[1];
        const secret = getSecret(request);
        if (!(await authorize(env, ns, secret))) return fail("unauthorized", 401);
        await lazyCleanup(env);

        if (parts[2] === "manifest" && parts.length === 3) {
          if (method === "GET") return await handleGetManifest(env, request, ns);
          if (method === "PUT") return await handlePutManifest(env, request, ns);
        }
        if (parts[2] === "obj" && parts.length === 4 && OBJECT_NAMES.has(parts[3])) {
          if (method === "GET") return await handleGetObject(env, request, ns, parts[3]);
          if (method === "PUT") return await handlePutObject(env, request, ns, parts[3]);
        }
        return fail("not_found", 404);
      }

      return fail("not_found", 404);
    } catch (e) {
      return fail("internal", 500);
    }
  },

  // Periodic cleanup (optional cron trigger)
  async scheduled(event, env) {
    await env.DB.prepare(
      "DELETE FROM pairs WHERE expires_at <= ?"
    ).bind(Math.floor(Date.now() / 1000)).run();
  },
};
