/**
 * OTerm license key tool — issuer side.
 *
 *   node tools/keygen.mjs genkey                          → new issuer keypair
 *   node tools/keygen.mjs mint   <privkey-hex>            → one license key
 *   node tools/keygen.mjs verify <pubkey-hex> <key>       → local check
 *
 * The private key signs licenses (keep it in the fulfillment pipeline
 * only). The public key (hex) goes to:
 *   - this server, as env var LICENSE_PUBKEY (wrangler.toml [vars])
 *   - the app, compiled in for Pro unlock verification.
 *
 * Key format: OT-<base32(payload)>-<base32(ed25519 signature)>
 * payload: 15 bytes = version:u8 | lid:8B | feat:u16 BE | issued_days:u32 BE
 */

import { ed25519 } from "@noble/curves/ed25519.js";
import { randomBytes } from "node:crypto";

const B32 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

function base32Encode(buf) {
  let bits = 0, value = 0, out = "";
  for (const b of buf) {
    value = (value << 8) | b;
    bits += 8;
    while (bits >= 5) { out += B32[(value >>> (bits - 5)) & 31]; bits -= 5; }
  }
  if (bits > 0) out += B32[(value << (5 - bits)) & 31];
  return out;
}

function base32Decode(text) {
  let bits = 0, value = 0;
  const out = new Uint8Array(Math.floor(text.length * 5 / 8));
  let i = 0;
  for (const ch of text.toUpperCase()) {
    const idx = B32.indexOf(ch);
    if (idx === -1) return null;
    value = (value << 5) | idx;
    bits += 5;
    if (bits >= 8) { out[i++] = (value >>> (bits - 8)) & 0xff; bits -= 8; }
  }
  return out.subarray(0, i);
}

const hex = (b) => Buffer.from(b).toString("hex");
const unhex = (s) => new Uint8Array(Buffer.from(s, "hex"));

function buildPayload(lid, feat) {
  const p = new Uint8Array(15);
  const v = new DataView(p.buffer);
  p[0] = 1;                                  // version
  p.set(lid, 1);                             // lid: 8 bytes
  v.setUint16(9, feat ?? 1);                 // feat bitmask
  v.setUint32(11, Math.floor(Date.now() / 86400000)); // issued_days
  return p;
}

function mint(privHex) {
  const priv = unhex(privHex);
  const payload = buildPayload(randomBytes(8), 1);
  const sig = ed25519.sign(payload, priv);
  return `OT-${base32Encode(payload)}-${base32Encode(sig)}`;
}

function verify(pubHex, key) {
  const m = /^OT-([A-Za-z2-7]+)-([A-Za-z2-7]+)$/.exec(key || "");
  if (!m) return { ok: false, why: "format" };
  const payload = base32Decode(m[1]);
  const sig = base32Decode(m[2]);
  if (!payload || payload.length !== 15 || payload[0] !== 1 || !sig || sig.length !== 64)
    return { ok: false, why: "payload" };
  if (!ed25519.verify(sig, payload, unhex(pubHex)))
    return { ok: false, why: "signature" };
  const v = new DataView(payload.buffer);
  return { ok: true, lid: hex(payload.subarray(1, 9)), feat: v.getUint16(9), issued_days: v.getUint32(11) };
}

const [cmd, ...args] = process.argv.slice(2);
if (cmd === "genkey") {
  const priv = ed25519.utils.randomSecretKey ? ed25519.utils.randomSecretKey() : randomBytes(32);
  const pub = ed25519.getPublicKey(priv);
  console.log(`LICENSE_PUBKEY=${hex(pub)}`);
  console.error(`private key (keep secret): ${hex(priv)}`);
} else if (cmd === "mint") {
  console.log(mint(args[0]));
} else if (cmd === "verify") {
  console.log(verify(args[0], args[1]));
} else {
  console.error("usage: genkey | mint <privkey-hex> | verify <pubkey-hex> <key>");
  process.exit(1);
}
