# Mercatura Core (MCA)

### Decentralized, scalable, post-quantum digital money.

[![Mainnet](https://img.shields.io/badge/Network-Mainnet_Live-DAA520)](https://explorer.mercaturacore.com/?network=mainnet)
[![Release](https://img.shields.io/github/v/release/Mercatura-Core/Mercatura-Core)](https://github.com/Mercatura-Core/Mercatura-Core/releases)
[![Consensus](https://img.shields.io/badge/Consensus-Proof_of_Work-DAA520)](doc/mainnet-v1.0.0.md)
[![License](https://img.shields.io/badge/License-MIT-blue)](COPYING)

**[Website](https://mercaturacore.com) |
[Downloads](https://github.com/Mercatura-Core/Mercatura-Core/releases) |
[Block Explorer](https://explorer.mercaturacore.com) |
[Discord](https://discord.gg/DJbwa9fRT) |
[X](https://x.com/MercaturaCore) |
[Reddit](https://www.reddit.com/r/Mercatura/)**

---

## What is Mercatura?

Mercatura (MCA) is an independent, open-source proof-of-work cryptocurrency
designed to serve as secure, decentralized, scalable and quantum-resistant
digital money.

Built on the foundations of Bitcoin Core, Mercatura operates its own blockchain,
monetary policy, proof-of-work algorithm, transaction authorization architecture
and peer-to-peer network.

Rather than retrofitting post-quantum cryptography onto an existing monetary
network, Mercatura incorporates native post-quantum transaction ownership
and authenticated post-quantum peer communications from mainnet genesis.

Mercatura is not a token issued on another blockchain. It is an independent
monetary network secured through proof of work and independently validated
by full nodes.

**Mercatura mainnet officially launched on December 1, 2026.**

## Design Philosophy

Mercatura is built around seven fundamental principles:

- **Decentralization:** Permissionless participation in mining, validation
  and network infrastructure.
- **Post-quantum security:** Native post-quantum transaction authorization
  and authenticated peer-to-peer communications.
- **Scalability:** Efficient transaction authorization and predictable
  long-term block capacity growth.
- **Fair distribution:** Proof-of-work monetary issuance without a premine,
  treasury or developer allocation.
- **Accessibility:** Integrated graphical wallet, full-node operation
  and native CPU and GPU mining.
- **Monetary focus:** Prioritizing secure payments, settlement and self-custody
  rather than general-purpose smart contracts and token issuance.
- **Open development:** Public source code, transparent consensus rules
  and independent ecosystem participation.

Mercatura's objective is to remain a specialized monetary network rather
than becoming a general-purpose blockchain computing platform.

Post-quantum cryptography addresses known quantum threats to classical
public-key cryptography. It does not eliminate all implementation,
operational, cryptographic or economic risks.

## Getting Started

**[Download Mercatura Core](https://github.com/Mercatura-Core/Mercatura-Core/releases)**

Official release packages are available for Windows, Linux and macOS.
Consult the release notes for supported architectures, platform requirements,
GPU availability and known issues.

Verify downloaded files against the published checksums.

### Applications

| Application | Description |
| --- | --- |
| `mercatura-qt` | Graphical wallet, full node and native solo miner |
| `mercaturad` | Headless full-node daemon |
| `mercatura-cli` | Command-line RPC client |

Mercatura Core allows users to hold and transfer MCA, independently validate
the blockchain, operate a full node and participate in mining.

New users can begin with the graphical wallet. Confirm the active network,
follow the official bootstrap instructions, allow the node to synchronize
and create secure wallet backups before receiving funds.

## Core Technologies

### Native Post-Quantum Transaction Authorization

Mercatura uses ML-DSA-65 for native transaction ownership and authorization.

ML-DSA is a standardized lattice-based digital signature scheme designed
to resist known attacks from both classical and quantum computers.

Standard Mercatura ownership uses witness version 2. Classical Bitcoin
ECDSA and Schnorr signatures are not native Mercatura ownership mechanisms.

Standard witness-v2 ownership remains permanently supported and is the
default for wallet receiving addresses, change and mining rewards.

### MercaWeave

MercaWeave is Mercatura's native grouped post-quantum transaction
authorization architecture.

Activated from mainnet genesis through witness version 3, MercaWeave
reduces repetitive signature and public-key overhead when spending
eligible outputs belonging to the same authorization group.

MercaWeave improves transaction efficiency without replacing ML-DSA-65
or introducing cross-key signature aggregation. Each independent
authorization group or key authorizes separately.

Grouped ownership is optional. Standard witness-v2 ownership remains
the default.

MercaWeave has specific wallet backup and recovery requirements.

**[Read the MercaWeave Backup and Recovery Guide](doc/mercaweave-backup-recovery.md)**

### MercaHash V2

MercaHash V2 is Mercatura's native memory-intensive proof-of-work algorithm,
active from mainnet genesis.

Its design supports mining through commodity CPU and GPU hardware.

- 16 MiB scratchpad per consensus hashing context.
- Native CPU mining.
- NVIDIA CUDA mining.
- AMD OpenCL mining.
- Combined CPU and GPU mining.

Mining implementations may use additional memory for parallel contexts
and hardware-specific optimizations.

Mercatura encourages accessible mining participation but does not claim
permanent resistance to specialized mining hardware.

### Post-Quantum Peer-to-Peer Communications

Mercatura implements mandatory authenticated post-quantum peer transport
on mainnet.

The PQ-v1 transport architecture uses:

- **ML-KEM-768** for key establishment.
- **ML-DSA-65** for peer authentication.

Mainnet does not permit fallback to classical BIP324 transport.

Transport authentication does not establish the real-world identity
or trustworthiness of a peer operator. Full nodes remain responsible
for independent blockchain validation.

## Mainnet Specifications

| Property | Specification |
| --- | --- |
| Name | Mercatura |
| Ticker | MCA |
| Reference implementation | Mercatura Core |
| Consensus | Proof of Work |
| Mining algorithm | MercaHash V2 |
| PoW scratchpad | 16 MiB per consensus context |
| Target block interval | 150 seconds |
| Difficulty adjustment | Dark Gravity Wave v3 (DGWv3) |
| Difficulty lookback | 24 blocks |
| Mainnet minimum-difficulty exception | None |
| Monetary policy | SP-LT bootstrap and adaptive emission |
| Monetary precision | 2 decimal places |
| Smallest monetary unit | 0.01 MCA |
| Premine | None |
| Treasury allocation | None |
| Developer allocation | None |
| Initial block capacity | 4 MiB |
| Maximum scheduled block capacity | 1 GiB |
| Witness discount | None |
| Standard authorization | ML-DSA-65, witness v2 |
| Grouped authorization | MercaWeave, witness v3 |
| P2P key establishment | ML-KEM-768 |
| P2P authentication | ML-DSA-65 |
| Mainnet address HRP | mca |
| Standard address prefix | mca1z |
| MercaWeave address prefix | mca1r |
| Mainnet P2P port | 27777 |
| Mainnet RPC port | 27776 |
| Genesis timestamp | December 1, 2026, 05:00 UTC |

MercaHash V2, MercaWeave and mandatory post-quantum peer transport
are part of the permanent mainnet launch configuration.

[Complete Mainnet Parameters](doc/mainnet-v1.0.0.md)

## Monetary Policy

Mercatura uses its native SP-LT bootstrap and adaptive emission
architecture.

Monetary issuance is governed by consensus rules rather than
discretionary decisions by a central authority.

New MCA is distributed through proof-of-work mining, without a
protocol-level treasury, founder allocation or developer allocation.

One MCA represents 100 indivisible base units.

## Long-Term Block Capacity

Mercatura follows a deterministic block capacity growth schedule
designed around long-term improvements in network bandwidth and
computing infrastructure.

The initial mainnet block capacity is 4 MiB and doubles every
1,051,200 blocks, approximately five years at the target block interval.

| First block height | Maximum block capacity | Approximate years from genesis |
| ---: | ---: | ---: |
| 0 | 4 MiB | 0 |
| 1,051,200 | 8 MiB | 5 |
| 2,102,400 | 16 MiB | 10 |
| 3,153,600 | 32 MiB | 15 |
| 4,204,800 | 64 MiB | 20 |
| 5,256,000 | 128 MiB | 25 |
| 6,307,200 | 256 MiB | 30 |
| 7,358,400 | 512 MiB | 35 |
| 8,409,600 | 1 GiB | 40 |

The scheduled maximum is 1 GiB.

Witness and non-witness bytes count equally toward the complete
serialized block capacity. Mercatura does not use the Bitcoin
SegWit witness discount.

These limits are consensus ceilings, not mandatory block sizes
or predictions of blockchain usage.

Future scheduled capacities require continued engineering and
operational qualification of propagation, validation, storage
and node resource requirements.

[Detailed Block Capacity Specification](doc/4mib-initial-block-capacity.md)

## Mining Mercatura

Mercatura welcomes individual miners, independent mining software
developers and mining pool operators.

Mining participation is permissionless. Users may mine independently
or participate through third-party mining pools.

### Official Native Mining

Mercatura Core includes a graphical solo-mining interface integrated
directly into the wallet.

Open the Mining tab, select your hardware and explicitly start mining.

Supported modes include:

- CPU mining.
- NVIDIA GPU mining through CUDA.
- AMD GPU mining through OpenCL.
- Combined CPU and GPU mining.

GPU availability depends on the installed drivers, hardware and
Mercatura Core build. Consult the official release notes for
platform-specific availability and known issues.

Mining never starts automatically when the wallet is opened.

Official native solo mining has:

- **0% mining software fee.**
- **0% developer fee.**
- **No mandatory or automatic donations.**

### Independent Mining Software

The following independently developed mining applications support
Mercatura's MercaHash V2 proof-of-work algorithm.

| Software | Hardware | Platforms | Downloads |
| --- | --- | --- | --- |
| Suprminer | NVIDIA / AMD | Linux; see releases for additional platforms | [GitHub Releases](https://github.com/ocminer/suprminer/releases) |
| KoboldPool Miner | CPU / NVIDIA / AMD | Windows / Linux / HiveOS | [GitHub Releases](https://github.com/koboldpool/koboldpool-miner/releases) |
| MercaMiner GPU | NVIDIA / AMD | Windows / Linux | [GitHub Releases](https://github.com/CodeGenesisAI/MercaMiner-GPU-Releases) |

Consult each developer's documentation for current releases,
hardware compatibility, configuration and applicable fees.

### Independent Mining Pools

| Mining Pool | Website |
| --- | --- |
| KoboldPool | [koboldpool.com/mca](https://koboldpool.com/mca/) |
| Suprnova | [mca.suprnova.cc](https://mca.suprnova.cc/index.html) |
| Independent Pool | [62.84.176.247:3361](http://62.84.176.247:3361/) |

Mining pools are independently operated and are not controlled
by Mercatura Core.

Miners are encouraged to distribute their hashrate among
independent pools or participate through solo mining to support
network decentralization.

Pool fees, payout methods and operational policies are determined
by their respective operators.

Third-party software and pool listings are provided for informational
purposes and do not constitute security audits, guarantees or endorsements.

Verify third-party software before use. Never provide wallet private
keys, seeds or passphrases to a mining pool or third-party miner.

The IP-address pool website uses unencrypted HTTP.

### Mining Documentation

- [Native Solo Mining Guide](doc/native-cpu-mining.md)
- [NVIDIA and AMD Mining Documentation](doc/native-gpu-mining.md)
- [JSON-RPC Interface](doc/JSON-RPC-interface.md)
- [Mainnet Mining Statistics](https://explorer.mercaturacore.com/mining?network=mainnet)

Independent mining software and pool developers can integrate with
Mercatura Core through its mining RPC interfaces, including
`getblocktemplate`, `submitblock` and `getmininginfo`.

## Running a Full Node

Independent full nodes are fundamental to Mercatura's decentralization
and network resilience.

Users can operate a full node through Mercatura Core's graphical
application or the headless `mercaturad` daemon.

A full node independently validates blockchain consensus rather
than relying on a third-party service.

Mainnet P2P connections use TCP port 27777.

The v1.0.0 launch configuration starts without DNS or fixed seeds
and requires explicitly configured bootstrap peers. Follow the
current official bootstrap instructions.

Node operators should maintain accurate system clocks, keep
their software updated and follow safe network configuration
practices.

Do not expose the RPC interface directly to the public internet.

### Node Documentation

- [Configuration Guide](doc/mercatura-conf.md)
- [Files and Data Directories](doc/files.md)
- [JSON-RPC Interface](doc/JSON-RPC-interface.md)
- [Full Documentation Index](doc/README.md)
- [Mainnet Network Statistics](https://explorer.mercaturacore.com/network?network=mainnet)

## Wallet Security and Custody

Users are responsible for protecting their wallet files,
private keys and backup material.

Maintain protected, versioned wallet backups and verify that
they can be restored.

Standard witness-v2 addresses remain the default for receiving,
change and mining rewards.

### Important MercaWeave Recovery Notice

MercaWeave grouped ownership has additional backup and recovery
requirements.

Authenticated issued address ranges must be backed up after
issuance and before distributing addresses.

Restoring an outdated wallet backup can cause previously issued
grouped addresses to be repeated and deposits to unknown ranges
to be missed.

A blockchain rescan does not independently discover unknown
grouped address ranges.

Grouped seed-only and descriptor-only recovery are not currently
implemented.

Maintain an independent issuance journal and reconcile it against
authenticated backups before issuing new addresses after restoration.

**Read the complete [MercaWeave Backup and Recovery Guide](doc/mercaweave-backup-recovery.md)
before using grouped addresses.**

Native transaction coordination supports PSBT v0 and fixed DEFAULT
signing, including mixed v2/v3 inputs and independently authorized
groups.

Stateless PSBT finalization establishes authorization against its
supplied snapshot, not live UTXO availability. Normal blockchain
and mempool validation remain necessary.

### Wallet Documentation

- [Wallet Management](doc/managing-wallets.md)
- [Output Descriptors](doc/descriptors.md)
- [Partially Signed Transactions](doc/psbt.md)
- [MercaWeave Backup and Recovery](doc/mercaweave-backup-recovery.md)

## Genesis Block

Mercatura mainnet maintains its own independent blockchain identity.

It does not inherit Bitcoin's transaction history, historical
chainwork or monetary distribution.

| Property | Value |
| --- | --- |
| Genesis timestamp | 2026-12-01 05:00:00 UTC |
| Unix timestamp | 1796101200 |
| Block version | 1 |
| Nonce | 26616 |
| Initial nBits | 0x1f00ffff |

Permanent mainnet genesis block ID (SHA256d):

```text
e10822155d7901d42232ed8a75eff88ab6016a8aac7805d6fa9012ccb952f3e3
```

The SHA256d block identity is distinct from the MercaHash V2
proof-of-work hash.

The nominal genesis OP_RETURN output of 50 MCA is unspendable
and does not enter the genesis UTXO set.

The genesis timestamp is not a consensus-enforced launch lock.

[Complete Genesis and Mainnet Specification](doc/mainnet-v1.0.0.md)

## Development Direction

Mercatura's long-term development remains focused on its role
as decentralized, post-quantum digital money.

Areas of continued development and research include:

- Network stability and security hardening.
- Post-quantum cryptographic review.
- Transaction scalability and MercaWeave improvements.
- Faster transaction settlement and finality research.
- Optional covenant-based wallet and institutional custody protection.
- Wallet usability and recovery improvements.
- Mining and full-node accessibility.
- Merchant and payment integrations.
- Exchange integration.
- Independent ecosystem development.

These research directions do not represent currently deployed
functionality or commitments to specific future consensus changes.

Mercatura prioritizes security, decentralization, thorough testing
and long-term architectural coherence over rushed feature deployment.

## Building from Source

Mercatura Core is developed primarily in C++ and uses CMake
for its build system.

Platform-specific dependencies and toolchains must be configured
before compilation.

| Platform | Build Documentation |
| --- | --- |
| Linux / Unix | [Build Instructions](doc/build-unix.md) |
| Windows | [Build Instructions](doc/build-windows.md) |
| Windows MSVC | [Build Instructions](doc/build-windows-msvc.md) |
| macOS | [Build Instructions](doc/build-osx.md) |
| Dependencies | [Dependency Documentation](doc/dependencies.md) |

The mainnet qualification build preset is available:

```bash
cmake --preset mainnet-qualification
cmake --build build-mainnet-qualification --parallel 2
```

Mainnet release builds require
`MERCATURA_PUBLIC_TESTNET_RELEASE=OFF`.

CUDA and OpenCL availability depends on the configured build
options, dependencies and target hardware.

Successful local compilation does not constitute official
release qualification.

Additional documentation:

- [Release Process](doc/release-process.md)
- [Developer Notes](doc/developer-notes.md)
- [Documentation Index](doc/README.md)

## Public Testnet

Mercatura maintains a separate public testnet for development,
experimentation and infrastructure integration.

Testnet MCA has no monetary value.

| Property | Public Testnet |
| --- | --- |
| Address HRP | tmca |
| P2P port | 27778 |
| RPC port | 27775 |
| MercaHash V2 activation | Block 17,000 |
| 4 MiB capacity activation | Block 8,000 |

The historical public testnet uses MercaHash V1 through block
16,999 and MercaHash V2 from block 17,000.

Mainnet activation does not reset or retroactively modify
testnet history.

Always use separate network data directories and verify the
active network before performing wallet or infrastructure
operations.

[Historical Testnet Documentation](README-testnet-v0.1.4.md) |
[Testnet Explorer](https://explorer.mercaturacore.com/?network=testnet)

## Contributing

Mercatura welcomes contributions from independent developers,
cryptographers, miners, node operators, researchers and
community members.

Contributions may include:

- Source code improvements.
- Security research.
- Consensus and functional testing.
- Mining software development.
- Mining pool infrastructure.
- Wallet improvements.
- Documentation and translations.
- Community education.
- Merchant and payment integrations.

Technical contributions should be accompanied by appropriate
testing and documentation.

Report reproducible non-security issues through the
[GitHub Issue Tracker](https://github.com/Mercatura-Core/Mercatura-Core/issues).

## Security

Security is a fundamental priority for Mercatura.

Potential vulnerabilities involving consensus, cryptography,
wallet security, networking, monetary policy or mining should
be reported privately.

Do not disclose unresolved security vulnerabilities through
public GitHub issues or social channels.

See the [Security Policy](SECURITY.md) for responsible
disclosure instructions.

## Official Links

| Resource | Link |
| --- | --- |
| Website | [mercaturacore.com](https://mercaturacore.com) |
| Block Explorer | [explorer.mercaturacore.com](https://explorer.mercaturacore.com) |
| GitHub | [Mercatura-Core](https://github.com/Mercatura-Core) |
| Official Releases | [GitHub Releases](https://github.com/Mercatura-Core/Mercatura-Core/releases) |
| Discord | [Join the Community](https://discord.gg/DJbwa9fRT) |
| X | [@MercaturaCore](https://x.com/MercaturaCore) |
| Reddit | [r/Mercatura](https://www.reddit.com/r/Mercatura/) |
| BitcoinTalk | [Official Announcement Thread](https://bitcointalk.org/index.php?topic=5595967.0) |

## Acknowledgments

Mercatura extends its gratitude to the Bitcoin Core developers,
open-source contributors, cryptographic researchers and everyone
who has contributed to the foundations upon which Mercatura is built.

We also thank the independent developers, mining pool operators,
node operators, public testnet participants and individual miners
who have helped establish Mercatura's early ecosystem.

We appreciate the community's patience and understanding as we
address launch-era issues and continue improving Mercatura Core.

## License

Mercatura Core is released under the MIT license, with applicable
upstream copyright and third-party license notices retained.

See [COPYING](COPYING) for additional information.

Mercatura Core is derived from Bitcoin Core but implements its
own independent consensus rules, monetary policy, proof of work,
post-quantum authorization and network identity.

Mercatura-specific rules take precedence over inherited Bitcoin
documentation wherever the projects differ.

---

**Mercatura - Decentralized, scalable, post-quantum digital money.**
