# Mercatura Core Documentation

Mercatura Core is the reference full-node and wallet implementation for
Mercatura (MCA).

Mercatura is a proof-of-work cryptocurrency derived from Bitcoin Core and
adapted around Mercatura-specific consensus, mining, monetary, scaling, and
post-quantum authorization rules.

The v1.0.0 source contains the permanent mainnet identity and height-zero V2/
MercaWeave activations. Final private CI and publication are separate release
gates. See [mainnet parameters](mainnet-v1.0.0.md) and the
[current release procedure](release-process.md).

## Running

The primary Mercatura Core executables are:

- `mercatura-qt` — graphical wallet and node interface
- `mercaturad` — headless full node
- `mercatura-cli` — command-line RPC client

Use the built-in help provided by these executables for authoritative runtime
options and RPC arguments.

## Building

The current primary reviewed build documentation is:

- [Unix / Linux Build Notes](build-unix.md)
- [Windows Build Notes](build-windows.md)
- [Windows MSVC Build Notes](build-windows-msvc.md)
- [macOS Build Notes](build-osx.md)
- [Dependencies](dependencies.md)

Additional inherited platform build documents remain in the repository for
upstream reference but have not all received the same Mercatura-specific
documentation review.

## Configuration and Runtime

- [`mercatura.conf` Configuration](mercatura-conf.md)
- [Files and Data Directories](files.md)
- [JSON-RPC Interface](JSON-RPC-interface.md)

## Wallet and Transactions

- [MercaWeave Backup and Recovery Safety](mercaweave-backup-recovery.md)
- [Mercatura Wallet Management](managing-wallets.md)
- [Output Descriptors in Mercatura Core](descriptors.md)
- [Partially Signed Transactions in Mercatura Core](psbt.md)

Normal Mercatura ownership defaults to witness-v2 ML-DSA-65. Optional MercaWeave
witness-v3 ownership is active from mainnet genesis.

Classical Bitcoin ECDSA/Schnorr ownership documentation should not be assumed
to apply to Mercatura.

## Development

- [PQ P2P source audit and integration plan](design/mercatura-pq-audit.md)
- [PQ P2P Transport v1 specification (conditional isolated Stage A approval)](design/mercatura-pq-transport-v1.md)
- [PQ checkpoint validation and outstanding security gates](design/mercatura-pq-validation.md)
- [Experimental PQ P2P Stage A operation and implementation](design/mercatura-pq-stagea.md)
- [Stage A validation evidence and remaining gates](design/mercatura-pq-stagea-validation.md)

The repository [README](/README.md) contains the primary project overview,
development status, and consensus summary.

The source tree also contains inherited Bitcoin Core developer, design, test,
networking, and historical documentation. These materials remain useful for
upstream architecture and provenance, but Mercatura-specific behavior and
documentation take precedence wherever the projects differ.

## Release Status

See [Mercatura Core v1.0.0 Qualification Notes](release-notes.md).

Historical upstream release notes under `doc/release-notes/` are retained for
implementation history and are not Mercatura release announcements.

## Security

Do not disclose unresolved security vulnerabilities through public issues or
community channels.

See the repository [Security Policy](/SECURITY.md) for private vulnerability
reporting instructions.

## Bug Reports

Reproducible technical bugs may be reported through the Mercatura GitHub issue
tracker.

## License

Mercatura Core retains applicable upstream open-source licensing and attribution.
See the repository license files for details.
