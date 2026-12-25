# OceanTerm Agent Notes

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
