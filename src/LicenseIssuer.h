#pragma once

// OTerm license issuer public key (Ed25519, hex). Verifies the signature
// embedded in "OT-..." license keys for: Pro unlock, sync-space creation
// (cfserver/SPEC.md §1.1), and Worker activation. The matching private
// key lives only in the private oterm-licserver repo.
inline constexpr char kLicenseIssuerPubKeyHex[] =
    "e40ef72ecc5bf6afd2feadfdd54e47c23849bc651784d9135967f0c530512d3a";

// Explicitly configure the trusted Worker origin for this distribution.
// Never send a license to a placeholder or an arbitrary pairing URL.
#ifndef OTERM_ACCOUNT_ORIGIN
#define OTERM_ACCOUNT_ORIGIN ""
#endif
inline constexpr char kAccountOrigin[] = OTERM_ACCOUNT_ORIGIN;
