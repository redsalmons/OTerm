import { ed25519 } from "@noble/curves/ed25519.js";
import { sha256Hex } from "./security.js";

const LICENSE_PATTERN = /^OT-([A-Za-z2-7]+)-([A-Za-z2-7]+)$/;
const B32_ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

function base32Decode(text) {
  let bits = 0, value = 0;
  const out = new Uint8Array(Math.floor(text.length * 5 / 8));
  let i = 0;
  for (const ch of text.toUpperCase()) {
    const idx = B32_ALPHABET.indexOf(ch);
    if (idx === -1) return null;
    value = (value << 5) | idx;
    bits += 5;
    if (bits >= 8) { out[i++] = (value >>> (bits - 8)) & 0xff; bits -= 8; }
  }
  return out.subarray(0, i);
}

export function hexToBytes(hex) {
  const out = new Uint8Array(hex.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(hex.substr(i * 2, 2), 16);
  return out;
}

/** Signed message: payload, or payload ‖ account_id for bound keys. */
function signedMessage(payload, acct) {
  if (!acct) return payload;
  const enc = new TextEncoder().encode(acct);
  const m = new Uint8Array(payload.length + enc.length);
  m.set(payload);
  m.set(enc, payload.length);
  return m;
}

/**
 * Structural parse WITHOUT signature verification (see SPEC.md §1.1) —
 * lets callers look up a bound key's account (lid_hash → account_id)
 * before verifying. Returns {lidHash, lid, feat, issuedDays, payload, sig}
 * or null.
 */
export async function readLicensePayload(key) {
  if (typeof key !== "string") return null;
  const m = LICENSE_PATTERN.exec(key);
  const payload = m ? base32Decode(m[1]) : null;
  const sig = m ? base32Decode(m[2]) : null;
  if (!(payload && payload.length === 15 && payload[0] === 1 &&
        sig && sig.length === 64)) return null;
  const lidBytes = payload.subarray(1, 9);
  return {
    payload,
    sig,
    lidHash: await sha256Hex(lidBytes),
    lid: Array.from(lidBytes, b => b.toString(16).padStart(2, "0")).join(""),
    feat: (payload[9] << 8) | payload[10],
    issuedDays: (payload[11] << 24) | (payload[12] << 16) | (payload[13] << 8) | payload[14],
  };
}

/**
 * Parse + verify an OT- license key. Pass `acct` ("provider:subject") to
 * also accept account-bound keys (signature covers payload‖account_id).
 * Returns {lidHash, lid, feat, issuedDays, bound, acct} or null.
 */
export async function parseLicenseKey(key, pubHex, acct = null) {
  if (!pubHex) return null;
  const p = await readLicensePayload(key);
  if (!p) return null;
  const pub = hexToBytes(pubHex);
  if (ed25519.verify(p.sig, p.payload, pub))
    return { ...p, payload: undefined, sig: undefined, bound: false, acct: null };
  if (acct && ed25519.verify(p.sig, signedMessage(p.payload, acct), pub))
    return { ...p, payload: undefined, sig: undefined, bound: true, acct };
  return null;
}
