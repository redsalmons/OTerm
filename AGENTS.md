# OceanTerm Agent Notes

## Project map (4 components)

| Component | Local path | Deployed at | Role |
|---|---|---|---|
| OceanTerm client | this repo root | GitHub `redsalmons/OTerm`; DMG / Mac App Store / Windows builds | macOS/Windows/Linux SSH terminal |
| Account + sync service | `cfserver/` in this repo | CF Worker `oterm-sync` → `oterm-home.freedomsalmon.com`; D1 `oterm-sync` (prod) + `oterm-sync-sandbox` | OAuth sign-in, sessions, license binding check, sync-space object store |
| License signer | `/Users/steven/workspace/oterm-licserver` (separate repo) | VPS `45.77.200.205` → `oceanterm.freedomsalmon.com`; systemd `oterm-licserver.service`; own SQLite `licserver.db` | Mints/verifies `OT-` license keys, verifies IAP receipts, tracks device activations. Holds `LIC_PRIVKEY`; reached only via mTLS from cfserver |
| Marketing site | `freedomsalmon/` in this repo (own git repo) | CF Pages → `www.freedomsalmon.com` | Product site + downloads + privacy page, 6 locales |

Deploy commands:

- cfserver: `npx wrangler deploy --config wrangler.production.toml` from `cfserver/` (the checked-in `wrangler.toml` is a template with `database_id = "FILL_ME"` — always pass `--config`).
- Website: `npx wrangler pages deploy . --project-name=freedomsalmon --branch=main` from `freedomsalmon/`.
- Store pkg: `./package_macos_store.sh <build-number>` (profile pinned at `cmake/OceanTerm_Mac_App_Store.provisionprofile`).

Data stores: account/sync data lives in CF D1 `oterm-sync`; license+device-activation records live in the licserver's own `licserver.db` on the VPS — wiping one does NOT clear the other.

## Local sandbox build with native Sign in with Apple

Adhoc/`codesign -s -` signing cannot satisfy `com.apple.developer.applesignin`
(a restricted entitlement) and signing with entitlements but no profile makes
AMFI kill the app at launch (`Code Signature Invalid`). App Store distribution
profiles are also rejected for local execution.

To run `build_sandbox/OceanTerm.app` locally with native Apple sign-in:

1. Development provisioning profile (Mac App Development type, App ID
   `com.oceanterm.app`, device = this Mac's **Provisioning UDID** via
   `system_profiler SPHardwareDataType` — NOT Hardware UUID):
   `/Users/steven/workspace/重要文件/OceanTerm-AppStore/OceanTerm_Dev.provisionprofile`
2. Embed it as `Contents/embedded.provisionprofile`.
3. Sign dylibs, then binary, then bundle with the profile's cert
   `Apple Development: bo yang (MTRBM3Y5J3)` (SHA-1 `73A8786B2CC05E8E819B0DBCB6A91B004276CE9D`;
   keychain has two same-named certs — always use the fingerprint)
   and `--entitlements cmake/OceanTerm.entitlements`.
4. Alternatively pass `OTERM_SANDBOX_PROFILE=<path>` to
   `package_macos_appstore.sh` which does the same automatically.
