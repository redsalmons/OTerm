"""Validate a Mac App Store profile and generate only the required entitlements."""
import datetime
import hashlib
import pathlib
import plistlib
import re
import subprocess
import sys


def prepare(profile_path, identity, bundle_id, template_path, output_path):
    profile = plistlib.loads(subprocess.check_output(
        ["security", "cms", "-D", "-i", profile_path]))
    if "OSX" not in profile.get("Platform", []):
        raise ValueError("A macOS provisioning profile is required")
    entitlements = profile["Entitlements"]
    application_id = entitlements["com.apple.application-identifier"]
    prefix = profile["ApplicationIdentifierPrefix"][0]
    if application_id != f"{prefix}.{bundle_id}":
        raise ValueError(f"Profile must match the explicit bundle ID {bundle_id}")
    if profile["ExpirationDate"] <= datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None):
        raise ValueError("Provisioning profile has expired")
    if (profile.get("ProvisionedDevices") or profile.get("ProvisionsAllDevices")
            or entitlements.get("get-task-allow")
            or entitlements.get("com.apple.security.get-task-allow")):
        raise ValueError("Use a Mac App Store distribution profile, not development or Developer ID")

    identities = subprocess.check_output(
        ["security", "find-identity", "-v", "-p", "codesigning"], text=True)
    matches = [(sha, name) for sha, name in re.findall(r'([A-F0-9]{40}) "([^"]+)"', identities)
               if identity in (sha, name)]
    if len(matches) != 1:
        raise ValueError("Signing identity must match one valid identity by full name or SHA-1")
    sha, name = matches[0]
    if not name.startswith(("Apple Distribution:", "3rd Party Mac Developer Application:")):
        raise ValueError("An App Store application distribution certificate is required")
    if sha not in {hashlib.sha1(cert).hexdigest().upper() for cert in profile["DeveloperCertificates"]}:
        raise ValueError("Signing certificate is not included in the provisioning profile")

    requested = plistlib.loads(pathlib.Path(template_path).read_bytes())
    if "Default" in entitlements.get("com.apple.developer.applesignin", []):
        requested["com.apple.developer.applesignin"] = ["Default"]
    requested["keychain-access-groups"] = [application_id]
    requested["com.apple.application-identifier"] = application_id
    requested["com.apple.developer.team-identifier"] = entitlements["com.apple.developer.team-identifier"]
    pathlib.Path(output_path).write_bytes(plistlib.dumps(requested))
    print(f"Validated Mac App Store profile for {bundle_id}")


if __name__ == "__main__":
    try:
        prepare(*sys.argv[1:])
    except (KeyError, ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"Profile validation failed: {error}")
