const encoder = new TextEncoder();
const hex = bytes => Array.from(bytes, b => b.toString(16).padStart(2, "0")).join("");
export const randomToken = () => hex(crypto.getRandomValues(new Uint8Array(32)));
export const now = () => Math.floor(Date.now() / 1000);

export async function sha256Hex(data) {
  const bytes = typeof data === "string" ? encoder.encode(data) : data;
  const digest = await crypto.subtle.digest("SHA-256", bytes);
  return hex(new Uint8Array(digest));
}

export async function hmac(secret, text) {
  const key = await crypto.subtle.importKey("raw", encoder.encode(secret),
    { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
  return hex(new Uint8Array(await crypto.subtle.sign("HMAC", key, encoder.encode(text))));
}

// Keep the D1 encryption key outside D1. Bind each ciphertext to its row.
async function storageKey(env) {
  if (!/^[a-f0-9]{64}$/i.test(env.STORAGE_KEY || "")) throw Error("Missing STORAGE_KEY");
  const bytes = Uint8Array.from(env.STORAGE_KEY.match(/../g), b => parseInt(b, 16));
  return crypto.subtle.importKey("raw", bytes, "AES-GCM", false, ["encrypt", "decrypt"]);
}

export async function pairId(env, code) {
  if (!env.STORAGE_KEY) throw Error("Missing STORAGE_KEY");
  return hmac(env.STORAGE_KEY, `pair:${code}`);
}

export async function seal(env, context, text) {
  const iv = crypto.getRandomValues(new Uint8Array(12));
  const cipher = await crypto.subtle.encrypt({
    name: "AES-GCM", iv, additionalData: encoder.encode(context)
  }, await storageKey(env), encoder.encode(text));
  return "v1:" + btoa(String.fromCharCode(...iv, ...new Uint8Array(cipher)));
}

export async function unseal(env, context, text) {
  if (!text.startsWith("v1:")) throw Error("Storage migration required");
  const bytes = Uint8Array.from(atob(text.slice(3)), c => c.charCodeAt(0));
  const plain = await crypto.subtle.decrypt({
    name: "AES-GCM", iv: bytes.slice(0, 12), additionalData: encoder.encode(context)
  }, await storageKey(env), bytes.slice(12));
  return new TextDecoder().decode(plain);
}

export async function limited(env, bucket, limit, seconds) {
  const time = now();
  const row = await env.DB.prepare(`
    INSERT INTO claim_attempts(ip, window_start, count) VALUES (?, ?, 1)
    ON CONFLICT(ip) DO UPDATE SET
      count = CASE WHEN window_start <= ? THEN 1 ELSE count + 1 END,
      window_start = CASE WHEN window_start <= ? THEN excluded.window_start ELSE window_start END
    RETURNING count
  `).bind(bucket, time, time - seconds, time - seconds).first();
  return row.count > limit;
}
