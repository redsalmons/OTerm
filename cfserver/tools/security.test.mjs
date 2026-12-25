import assert from "node:assert/strict";
import { createHash, createHmac, generateKeyPairSync, randomBytes, sign } from "node:crypto";
import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";
import test from "node:test";
import { ed25519 } from "@noble/curves/ed25519.js";
import { build } from "esbuild";
import { Miniflare, convertV4MiniflareOptions } from "miniflare";

test("account and sync security on an isolated Worker and D1", async t => {
  const seed = randomBytes(32);
  const apple = generateKeyPairSync("rsa", { modulusLength: 2048 });
  const license = execFileSync(process.execPath, ["tools/keygen.mjs", "mint", seed.toString("hex")],
    { encoding: "utf8" }).match(/OT-[A-Z2-7-]+/)[0];
  const bindings = {
    APPLE_CLIENT_ID: "test.app",
    LICENSE_PUBKEY: Buffer.from(ed25519.getPublicKey(seed)).toString("hex"),
    STORAGE_KEY: randomBytes(32).toString("hex"), PRIVATE_LOGIN: "1",
    ADMIN_TOKEN: "local-admin", EXPORT_TOKEN: "local-export",
    APPLE_PRODUCT_ID: "com.oceanterm.pro.lifetime", SIGNER_ACCESS_ID: "test-id", SIGNER_ACCESS_SECRET: "test-secret",
    SIGNER_ADMIN_TOKEN: "mock-admin",
    APPLE_WEB_CLIENT_ID: "com.test.web", APPLE_TEAM_ID: "TEAM42", APPLE_KEY_ID: "KID42",
    APPLE_WEB_KEY: generateKeyPairSync("ec", { namedCurve: "P-256" })
      .privateKey.export({ format: "pem", type: "pkcs8" }),
    CREEM_API_KEY: "creem-test-key", CREEM_WEBHOOK_SECRET: "whsec",
    CREEM_PRODUCT_ID: "prod_test", CREEM_API_BASE: "https://test-api.creem.io",
    GOOGLE_CLIENT_ID: "g-test.apps.example", GOOGLE_CLIENT_SECRET: "g-secret",
    MICROSOFT_CLIENT_ID: "m-client-id", MICROSOFT_CLIENT_SECRET: "m-secret"
  };
  const MS_TID = "9188040d-6c67-4c5b-b112-36a304b66dad";
  const script = await build({ entryPoints: ["src/index.js"], bundle: true, format: "esm", write: false });
  let token;
  let redirect = true;
  let environment = "Production";
  let productId = "com.oceanterm.pro.lifetime";
  let productType = "Non-Consumable";
  let appleId = "123";
  let issuedKey;
  let creemRequest;
  let webIdToken;
  const webOidcToken = {};
  const mf = new Miniflare(convertV4MiniflareOptions({
    modules: true, script: script.outputFiles[0].text, d1Databases: ["DB", "SANDBOX_DB"], bindings,
    compatibilityDate: "2025-01-01",
    outboundService: async request => {
      if (request.url === "https://appleid.apple.com/auth/keys")
        return Response.json({ keys: [{ ...apple.publicKey.export({ format: "jwk" }), kid: "test", use: "sig" }] });
      if (request.url === "https://api.github.com/user") return Response.json({ id: 123 });
      if (request.url === "https://api.github.com/user/emails")
        return Response.json([{ primary: true, verified: true, email: "github@example.org" }]);
      if (request.url === "https://test-api.creem.io/v1/checkouts") {
        assert.equal(request.headers.get("x-api-key"), bindings.CREEM_API_KEY);
        const body = await request.json();
        creemRequest = body;
        return Response.json({ id: "ch_test", checkout_url: "https://checkout.creem.io/ch_test" });
      }
      if (request.url === "https://appleid.apple.com/auth/token") {
        const form = await request.text();
        assert.match(form, /client_id=com\.test\.web/);
        assert.match(form, /grant_type=authorization_code/);
        return Response.json({ id_token: webIdToken });
      }
      if (request.url === "https://www.googleapis.com/oauth2/v3/certs")
        return Response.json({ keys: [{ ...apple.publicKey.export({ format: "jwk" }), kid: "test", use: "sig" }] });
      if (request.url === `https://login.microsoftonline.com/${MS_TID}/discovery/v2.0/keys`)
        return Response.json({ keys: [{ ...apple.publicKey.export({ format: "jwk" }), kid: "test", use: "sig" }] });
      if (request.url === "https://oauth2.googleapis.com/token") {
        const form = await request.text();
        assert.match(form, /client_id=g-test\.apps\.example/);
        assert.match(form, /redirect_uri=.*auth%2Fgoogle%2Fcallback/);
        return Response.json({ id_token: webOidcToken.google });
      }
      if (request.url === "https://login.microsoftonline.com/consumers/oauth2/v2.0/token") {
        const form = await request.text();
        assert.match(form, /client_id=m-client-id/);
        assert.match(form, /grant_type=authorization_code/);
        return Response.json({ id_token: webOidcToken.microsoft });
      }
      if (request.url.endsWith("/admin/mint")) {
        const job = await request.json();
        return job.note === `apple:${appleId}` && issuedKey ? Response.json({ key: issuedKey }) :
          new Response(null, { status: 503 });
      }
      if (request.url.endsWith("/admin/revoke")) return Response.json({ ok: true });
      if (request.url.endsWith("/internal/apple-notification"))
        return Response.json({ notificationType: "REFUND", originalTransactionId: appleId,
          productId, environment });
      assert.equal(request.url, "https://oceanterm.freedomsalmon.com/internal/verify-iap");
      assert.equal(request.headers.get("CF-Access-Client-Id"), bindings.SIGNER_ACCESS_ID);
      assert.equal(request.headers.get("CF-Access-Client-Secret"), bindings.SIGNER_ACCESS_SECRET);
      assert.equal(request.headers.get("Authorization"), null);
      if (redirect) return Response.redirect("https://login.example.org/");
      return Response.json({
        originalTransactionId: appleId, appAccountToken: token, type: productType,
        productId, environment
      });
    }
  }));
  t.after(() => mf.dispose());
  const db = await mf.getD1Database("DB");
  const sandbox = await mf.getD1Database("SANDBOX_DB");
  const sql = readFileSync("schema.sql", "utf8").replace(/^--.*$/gm, "");
  for (const statement of sql.split(/;\s*(?=CREATE|$)/).filter(s => s.trim())) {
    await db.prepare(statement).run();
    await sandbox.prepare(statement).run();
  }
  await sandbox.prepare(readFileSync("sandbox.sql", "utf8")).run();
  const query = sql => db.prepare(sql).first();
  const call = async (path, body, headers = {}, status = 200) => {
    const res = await mf.dispatchFetch("https://worker.test" + path, {
      method: body ? "POST" : "GET", headers, body: body ? JSON.stringify(body) : undefined
    });
    if (res.status === 500) throw Error(await res.text());
    const data = await res.json();
    assert.equal(res.status, status, `${path}: ${res.status} ${data.error || ""}`);
    return data;
  };
  const admin = { "X-Admin-Token": bindings.ADMIN_TOKEN };
  const appleToken = extra => {
    const encode = o => Buffer.from(JSON.stringify(o)).toString("base64url");
    const payload = { iss: "https://appleid.apple.com", aud: bindings.APPLE_CLIENT_ID,
      exp: Math.floor(Date.now() / 1000) + 300, sub: "test-user", ...extra };
    const data = `${encode({ alg: "RS256", kid: "test" })}.${encode(payload)}`;
    return { provider: "apple", credential: data + "." +
      sign("sha256", Buffer.from(data), apple.privateKey).toString("base64url") };
  };
  const oauth = async body => {
    const login = await call("/api/v1/auth/oauth", body);
    return { Authorization: `Bearer ${login.token}` };
  };
  const github = await oauth({ provider: "github", credential: "test-credential" });
  const me0 = await call("/api/v1/me", null, github);
  assert.equal(me0.id, "github:123");
  assert.equal(me0.email, "github@example.org");
  await call("/api/v1/auth/logout", {}, github);
  await call("/api/v1/me", null, github, 401);
  // Same email on another provider is a separate account — never linked.
  const other = await oauth(appleToken({ email: "github@example.org", email_verified: true }));
  assert.equal((await call("/api/v1/me", null, other)).id, "apple:test-user");
  // Email is optional: a provider that returns none still gets an account.
  const noMail = await oauth(appleToken({ sub: "no-mail", email_verified: false }));
  const meNoMail = await call("/api/v1/me", null, noMail);
  assert.equal(meNoMail.id, "apple:no-mail");
  assert.equal(meNoMail.email, null);
  await oauth(appleToken({ email: "apple@example.org", email_verified: "true" }));
  const repeat = await oauth(appleToken({}));
  assert.equal((await call("/api/v1/me", null, repeat)).email, "apple@example.org");
  await call("/api/v1/auth/oauth", appleToken({ exp: 1 }), {}, 403);

  // ---- Sign in with Apple: web flow (Windows/Linux) ----
  webIdToken = appleToken({ aud: bindings.APPLE_WEB_CLIENT_ID,
    email: "web@example.org", email_verified: "true" }).credential;
  const { url, state } = await call("/api/v1/auth/apple/start", {});
  assert.match(url, new RegExp(`^https://appleid\\.apple\\.com/auth/authorize\\?client_id=${bindings.APPLE_WEB_CLIENT_ID}`));
  assert.match(url, /response_mode=form_post/);
  const poll = s => mf.dispatchFetch(
    `https://worker.test/api/v1/auth/apple/poll?state=${s}`).then(r => r.json());
  assert.equal((await poll(state)).pending, true);
  await mf.dispatchFetch("https://worker.test/api/v1/auth/apple/callback", {
    method: "POST", headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: `state=${"0".repeat(64)}&code=abc` }).then(r => r.text())
    .then(t => assert.match(t, /failed/));
  const cb = await mf.dispatchFetch("https://worker.test/api/v1/auth/apple/callback", {
    method: "POST", headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: `state=${state}&code=abc` });
  assert.match(await cb.text(), /Signed in/);
  const webSession = await poll(state);
  assert.match(webSession.token, /^[a-f0-9]{64}$/);
  assert.equal((await call("/api/v1/me", null,
    { Authorization: `Bearer ${webSession.token}` })).id, "apple:test-user");
  assert.equal((await poll(state)).error, "expired");

  // ---- Sign in with Google / Microsoft: OIDC web flow ----
  const oidcToken = (aud, extra) => {
    const encode = o => Buffer.from(JSON.stringify(o)).toString("base64url");
    const payload = { exp: Math.floor(Date.now() / 1000) + 300, aud, ...extra };
    const data = `${encode({ alg: "RS256", kid: "test" })}.${encode(payload)}`;
    return data + "." + sign("sha256", Buffer.from(data), apple.privateKey).toString("base64url");
  };
  const googleToken = oidcToken(bindings.GOOGLE_CLIENT_ID, {
    iss: "https://accounts.google.com", sub: "g-1",
    email: "g@example.org", email_verified: true });
  const msToken = oidcToken(bindings.MICROSOFT_CLIENT_ID, {
    iss: `https://login.microsoftonline.com/${MS_TID}/v2.0`, tid: MS_TID,
    sub: "m-sub", oid: "m-oid", preferred_username: "ms@example.org" });
  const msBadTenant = oidcToken(bindings.MICROSOFT_CLIENT_ID, {
    iss: "https://login.microsoftonline.com/00000000-0000-0000-0000-000000000001/v2.0",
    tid: "00000000-0000-0000-0000-000000000001", sub: "bad", oid: "bad" });
  // Direct token exchange shares the same verifier as the web callback.
  const gDirect = await oauth({ provider: "google", credential: googleToken });
  assert.equal((await call("/api/v1/me", null, gDirect)).id, "google:g-1");
  await call("/api/v1/auth/oauth", { provider: "microsoft", credential: msBadTenant }, {}, 403);

  webOidcToken.google = googleToken;
  const gStart = await call("/api/v1/auth/google/start", {});
  assert.match(gStart.url, new RegExp(
    `^https://accounts\\.google\\.com/o/oauth2/v2/auth\\?client_id=${bindings.GOOGLE_CLIENT_ID.replaceAll(".", "\\.")}`));
  const gPoll = s => mf.dispatchFetch(
    `https://worker.test/api/v1/auth/google/poll?state=${s}`).then(r => r.json());
  assert.equal((await gPoll(gStart.state)).pending, true);
  const gCb = await mf.dispatchFetch(
    `https://worker.test/api/v1/auth/google/callback?state=${gStart.state}&code=abc`);
  const gCbText = await gCb.text();
  assert.match(gCbText, /Signed in/);
  assert.match(gCbText, /oterm:\/\/oauth\/done/);
  const gSession = await gPoll(gStart.state);
  const gMe = await call("/api/v1/me", null, { Authorization: `Bearer ${gSession.token}` });
  assert.equal(gMe.id, "google:g-1");
  assert.equal(gMe.email, "g@example.org");

  webOidcToken.microsoft = msBadTenant;
  const mStart = await call("/api/v1/auth/microsoft/start", {});
  assert.match(mStart.url, /^https:\/\/login\.microsoftonline\.com\/consumers\/oauth2\/v2\.0\/authorize/);
  const mPoll = s => mf.dispatchFetch(
    `https://worker.test/api/v1/auth/microsoft/poll?state=${s}`).then(r => r.json());
  // Wrong tenant: callback fails but the state stays pending for a retry.
  const badCb = await mf.dispatchFetch(
    `https://worker.test/api/v1/auth/microsoft/callback?state=${mStart.state}&code=abc`);
  assert.match(await badCb.text(), /failed/);
  assert.equal((await mPoll(mStart.state)).pending, true);
  webOidcToken.microsoft = msToken;
  const mCb = await mf.dispatchFetch(
    `https://worker.test/api/v1/auth/microsoft/callback?state=${mStart.state}&code=abc`);
  const mCbText = await mCb.text();
  assert.match(mCbText, /Signed in/);
  assert.match(mCbText, /oterm:\/\/oauth\/done/);
  const mSession = await mPoll(mStart.state);
  const mMe = await call("/api/v1/me", null, { Authorization: `Bearer ${mSession.token}` });
  assert.equal(mMe.id, "microsoft:m-oid");
  assert.equal(mMe.email, "ms@example.org");
  const exporter = { ...admin, "X-Export-Token": bindings.EXPORT_TOKEN };
  const { results } = await call("/api/v1/admin/keys/import", { key: license }, admin);
  assert.equal(results[0].status, "ok");
  await call("/api/v1/admin/bind", { account: "apple:test-user", lid: results[0].lid }, admin);
  assert.equal((await call("/api/v1/me", null, repeat)).key, license);
  assert.match((await query("SELECT key FROM licenses")).key, /^v1:/);
  await call("/api/v1/admin/keys/export", null, admin, 403);
  assert.equal((await call("/api/v1/admin/keys/export", null, exporter)).keys[0].key, license);
  assert.equal((await query("SELECT item_count FROM admin_audit")).item_count, 1);
  await db.prepare("UPDATE licenses SET key=?").bind(license).run();
  assert.equal((await call("/api/v1/admin/keys/migrate", {}, admin)).migrated, 1);
  assert.equal((await call("/api/v1/admin/keys/migrate", {}, admin)).migrated, 0);
  await call("/api/v1/activate", { key: license, device_id: "first" });
  await call("/api/v1/status", { key: "bad" }, {}, 403);
  // Account enrollment: signature-gated, deterministic {ns, secret}.
  await call("/api/v1/sync/enroll", null, {}, 401);       // no session
  const unlicensed = await oauth({ provider: "github", credential: "test-credential" });
  await call("/api/v1/sync/enroll", null, unlicensed, 403); // no bound license
  const enroll = await call("/api/v1/sync/enroll", null, repeat);
  const ns = createHash("sha256")
    .update("sync:apple:test-user").digest("hex").slice(0, 32);
  assert.equal(enroll.ns, ns);
  assert.match(enroll.secret, /^[0-9a-f]{64}$/);
  // The issued secret authenticates the space; a wrong one is rejected.
  const space = { "X-OT-Secret": enroll.secret };
  await call(`/api/v1/${ns}/manifest`, null, space, 404);
  await call(`/api/v1/${ns}/manifest`, null,
    { "X-OT-Secret": "wrong-secret-value" }, 401);
  // Squatter rebind: foreign registration is overwritten on next enroll.
  await db.prepare("UPDATE spaces SET secret_hash=? WHERE ns=?")
    .bind("f".repeat(64), ns).run();
  const enroll2 = await call("/api/v1/sync/enroll", null, repeat);
  assert.equal(enroll2.secret, enroll.secret);
  await call(`/api/v1/${ns}/manifest`, null, space, 404); // auth restored

  const account = async email => {
    const body = { email, password: "temporary-passphrase" };
    await call("/api/v1/admin/users", body, admin);
    const login = await call("/api/v1/auth/login", body);
    const auth = { Authorization: `Bearer ${login.token}` };
    token = (await call("/api/v1/iap/account", null, auth)).account_token;
    return auth;
  };
  const auth = await account("a@example.org");
  const tx = { signedTransaction: "verified-by-mock" };
  await call("/api/v1/iap/verify", tx, auth, 503);
  assert.equal((await query("SELECT COUNT(*) n FROM mint_queue")).n, 0);
  redirect = false;
  productId = "com.oceanterm.pro";
  assert.equal((await call("/api/v1/iap/verify", tx, auth, 403)).error, "invalid_purchase");
  productId = "com.oceanterm.pro.lifetime";
  productType = "Consumable";
  assert.equal((await call("/api/v1/iap/verify", tx, auth, 403)).error, "invalid_purchase");
  productType = "Non-Consumable";
  environment = "Xcode";
  await call("/api/v1/iap/verify", tx, auth, 403);
  environment = "Sandbox";
  await call("/api/v1/iap/verify", tx, other, 403);
  const grant = await call("/api/v1/iap/verify", tx, auth);
  assert.match(grant.ticket, /^SB-[a-f0-9]{64}$/);
  assert.deepEqual(await call("/api/v1/iap/verify", tx, auth), grant);
  assert.equal((await call("/api/v1/me", null, auth)).pro, false);
  assert.equal((await query("SELECT COUNT(*) n FROM mint_queue")).n, 0);
  // Sandbox enroll: ticket alone issues credentials into SANDBOX_DB.
  const testHeaders = { "X-OT-License": grant.ticket };
  const sbEnroll = await call("/api/v1/sync/enroll", null, testHeaders);
  assert.match(sbEnroll.secret, /^[0-9a-f]{64}$/);
  assert.equal(await query(`SELECT * FROM spaces WHERE ns='${sbEnroll.ns}'`), null);
  const sbSpace = { "X-OT-Secret": sbEnroll.secret, "X-OT-License": grant.ticket };
  await call(`/api/v1/${sbEnroll.ns}/manifest`, null, sbSpace, 404);
  await sandbox.prepare("UPDATE sandbox_grants SET expires_at=0").run();
  await call("/api/v1/sync/enroll", null, testHeaders, 403);
  await call("/api/v1/iap/verify", tx, auth, 403);
  await sandbox.prepare("UPDATE sandbox_grants SET expires_at=?").bind(grant.expires_at).run();
  environment = "Production";
  await call("/api/v1/iap/verify", tx, auth);
  assert.equal((await call("/api/v1/iap/verify", tx, auth)).duplicate, true);
  environment = "Sandbox";
  await call("/api/v1/webhook/apple", { signedPayload: "mock" });
  await call("/api/v1/sync/enroll", null, testHeaders, 403);
  await call("/api/v1/iap/verify", tx, auth, 403);
  assert.equal((await query("SELECT COUNT(*) n FROM mint_queue WHERE status='pending'")).n, 1);
  environment = "Production";
  const second = await account("b@example.org");
  await call("/api/v1/iap/verify", tx, auth, 403);
  await call("/api/v1/iap/verify", tx, second, 409);

  // ---- Creem checkout channel ----
  await call("/api/v1/iap/checkout", {}, {}, 401);
  const { checkout_url } = await call("/api/v1/iap/checkout", {}, second);
  assert.equal(checkout_url, "https://checkout.creem.io/ch_test");
  assert.equal(creemRequest.request_id, token);
  assert.equal(creemRequest.product_id, "prod_test");
  assert.equal(creemRequest.metadata.account_id, "local:b@example.org");
  // Account already holding a live license cannot check out again.
  await call("/api/v1/iap/checkout", {}, repeat, 409);
  const done = await mf.dispatchFetch("https://worker.test/api/v1/iap/done");
  assert.equal(done.status, 200);
  assert.match(await done.text(), /Payment complete/);

  // checkout.completed webhook: signed raw-body HMAC, idempotent.
  const event = { id: "evt_1", eventType: "checkout.completed", object: {
    id: "ch_test", object: "checkout", request_id: token, status: "completed",
    product: { id: "prod_test" }, order: { id: "ord_1", status: "paid" },
    metadata: { account_id: "local:b@example.org" }
  } };
  const signEvent = body => createHmac("sha256", bindings.CREEM_WEBHOOK_SECRET)
    .update(JSON.stringify(body)).digest("hex");
  const headers = { "creem-signature": signEvent(event) };
  await call("/api/v1/webhook/creem", event, {}, 403);
  await call("/api/v1/webhook/creem", { ...event, changed: true }, headers, 403);
  await call("/api/v1/webhook/creem", event, { "creem-signature": signEvent({ other: 1 }) }, 403);
  await call("/api/v1/webhook/creem", event, headers);
  assert.equal((await call("/api/v1/webhook/creem", event, headers)).duplicate, true);
  assert.equal((await query("SELECT provider FROM purchases WHERE transaction_id='ord_1'")).provider, "creem");
  // refund.created on an unknown token is ignored; on ours it revokes.
  const refund = id => ({ id: "ref_1", eventType: "refund.created", object: {
    id: "ref_1", checkout: { request_id: id } } });
  const unknown = refund("0".repeat(36));
  assert.equal((await call("/api/v1/webhook/creem", unknown,
    { "creem-signature": signEvent(unknown) })).ignored, true);
  const ours = refund(token);
  assert.equal((await call("/api/v1/webhook/creem", ours,
    { "creem-signature": signEvent(ours) })).revoked, false); // mint still pending → no license yet
  assert.equal((await query("SELECT COUNT(*) n FROM mint_queue")).n, 2);
  token = (await call("/api/v1/iap/account", null, auth)).account_token;
  await call("/api/v1/webhook/apple", { signedPayload: "mock" });
  assert.equal((await query("SELECT status FROM mint_queue WHERE order_id='apple:123'")).status, "refunded");
  await call("/api/v1/iap/verify", tx, auth, 403);
  appleId = "456";
  issuedKey = execFileSync(process.execPath, ["tools/keygen.mjs", "mint", seed.toString("hex")],
    { encoding: "utf8" }).match(/OT-[A-Z2-7-]+/)[0];
  await call("/api/v1/iap/verify", tx, auth);
  assert.equal((await call("/api/v1/me", null, auth)).key, issuedKey);
  await call("/api/v1/webhook/apple", { signedPayload: "mock" });
  assert.equal((await call("/api/v1/me", null, auth)).pro, false);
  appleId = "789";
  issuedKey = execFileSync(process.execPath, ["tools/keygen.mjs", "mint", seed.toString("hex")],
    { encoding: "utf8" }).match(/OT-[A-Z2-7-]+/)[0];
  await call("/api/v1/iap/verify", tx, auth);
  assert.equal((await call("/api/v1/me", null, auth)).key, issuedKey);
  for (let i = 0; i < 6; ++i)
    await call("/api/v1/auth/login", { email: "c@example.org", password: "invalid" }, {}, i < 5 ? 401 : 429);
  for (let i = 0; i < 23; ++i)
    await call("/api/v1/auth/login", {}, {}, i < 22 ? 400 : 429);
  await mf.setOptions(convertV4MiniflareOptions({
    modules: true, script: script.outputFiles[0].text,
    compatibilityDate: "2025-01-01", bindings: { ...bindings, DISABLE_PUBLIC_ADMIN: "1" }
  }));
  await call("/api/v1/admin/users", null, admin, 404);
  await call("/api/v1/admin/keys/export", null, exporter, 404);
  await call("/api/v1/admin/bind", {}, admin, 404);
});
