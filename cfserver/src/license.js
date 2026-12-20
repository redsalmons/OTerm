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

/**
 * Parse + verify an OT- license key. Returns {lidHash, lid, feat,
 * issuedDays} or null. Layout: OT-<base32(payload)>-<base32(ed25519 sig)>;
 * payload (15 bytes): version:u8 | lid:8B | feat:u16 BE | issued_days:u32 BE.
 */
export async function parseLicenseKey(key, pubHex) {
  if (!pubHex || typeof key !== "string") return null;
  const m = LICENSE_PATTERN.exec(key);
  const payload = m ? base32Decode(m[1]) : null;
  const sig = m ? base32Decode(m[2]) : null;
  if (!(payload && payload.length === 15 && payload[0] === 1 &&
        sig && sig.length === 64 &&
        ed25519.verify(sig, payload, hexToBytes(pubHex)))) return null;
  const lidBytes = payload.subarray(1, 9);
  return {
    lidHash: await sha256Hex(lidBytes),
    lid: Array.from(lidBytes, b => b.toString(16).padStart(2, "0")).join(""),
    feat: (payload[9] << 8) | payload[10],
    issuedDays: (payload[11] << 24) | (payload[12] << 16) | (payload[13] << 8) | payload[14],
  };
}
