// Copyright (c) 2010 Satoshi Nakamoto
// Copyright (c) 2009-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <kernel/chainparams.h>

#include <chainparamsseeds.h>
#include <consensus/amount.h>
#include <consensus/merkle.h>
#include <consensus/params.h>
#include <crypto/hex_base.h>
#include <hash.h>
#include <kernel/messagestartchars.h>
#include <primitives/block.h>
#include <primitives/transaction.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <uint256.h>
#include <util/chaintype.h>
#include <util/log.h>
#include <util/strencodings.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <limits>
#include <stdexcept>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <span>
#include <utility>

using namespace util::hex_literals;

static CBlock CreateGenesisBlock(const char* pszTimestamp, const CScript& genesisOutputScript, uint32_t nTime, uint32_t nNonce, uint32_t nBits, int32_t nVersion, const CAmount& genesisReward)
{
    CMutableTransaction txNew;
    txNew.version = 1;
    txNew.vin.resize(1);
    txNew.vout.resize(1);
    txNew.vin[0].scriptSig = CScript() << 486604799 << CScriptNum(4) << std::vector<unsigned char>((const unsigned char*)pszTimestamp, (const unsigned char*)pszTimestamp + strlen(pszTimestamp));
    txNew.vout[0].nValue = genesisReward;
    txNew.vout[0].scriptPubKey = genesisOutputScript;

    CBlock genesis;
    genesis.nTime    = nTime;
    genesis.nBits    = nBits;
    genesis.nNonce   = nNonce;
    genesis.nVersion = nVersion;
    genesis.vtx.push_back(MakeTransactionRef(std::move(txNew)));
    genesis.hashPrevBlock.SetNull();
    genesis.hashMerkleRoot = BlockMerkleRoot(genesis);
    return genesis;
}

/**
 * Build a Mercatura genesis block with an unspendable output.
 *
 * The genesis coinbase output is intentionally unspendable.
 */
static CBlock CreateGenesisBlock(const char* pszTimestamp, const char* pszOutput, uint32_t nTime, uint32_t nNonce, uint32_t nBits, int32_t nVersion, const CAmount& genesisReward)
{
    const CScript genesisOutputScript = CScript() << OP_RETURN
        << std::vector<unsigned char>((const unsigned char*)pszOutput,
                                      (const unsigned char*)pszOutput + strlen(pszOutput));
    return CreateGenesisBlock(pszTimestamp, genesisOutputScript, nTime, nNonce, nBits, nVersion, genesisReward);
}

static CBlock CreateGenesisBlock(uint32_t nTime, uint32_t nNonce, uint32_t nBits, int32_t nVersion, const CAmount& genesisReward)
{
    return CreateGenesisBlock(
        "Mercatura development genesis v0.1",
        "Mercatura development genesis v0.1",
        nTime,
        nNonce,
        nBits,
        nVersion,
        genesisReward);
}

/**
 * Main network on which people trade goods and services.
 */
class CMainParams : public CChainParams {
public:
    CMainParams() {
        m_chain_type = ChainType::MAIN;
        consensus.nMercaHashV2Height = 0;
        consensus.nMercaWeaveHeight = 0;
        consensus.nInitialBlockCapacityBytes = MERCATURA_INITIAL_BLOCK_CAPACITY_BYTES;
        consensus.nWitnessResourceHeight = 0;
        consensus.nBlockUndoHeight = 0;
        consensus.signet_blocks = false;
        consensus.signet_challenge.clear();
        // Mercatura has no inherited Bitcoin historical script exceptions.
        consensus.BIP34Height = 1; // Active from the first post-genesis block.
        consensus.BIP34Hash = uint256{};
        consensus.BIP65Height = 1; // Active from the first post-genesis block.
        consensus.BIP66Height = 1; // Active from the first post-genesis block.
        consensus.CSVHeight = 1; // Active from the first post-genesis block.
        consensus.SegwitHeight = 0; // Active from genesis.
        consensus.MinBIP9WarningHeight = 0;
        consensus.powLimit = uint256{"000fffff00000000000000000000000000000000000000000000000000000000"};
        consensus.nPowTargetSpacing = 150; // 2.5 minutes
        consensus.nBIP94TimewarpInterval = 2016;
        consensus.nVersionBitsWarningPeriod = 2016;
        consensus.nDGWPastBlocks = 24;
        consensus.nDGWTargetTimespan = 3600;
        consensus.nDGWMinTimespan = 1200;
        consensus.nDGWMaxTimespan = 10800;
        consensus.fPowAllowMinDifficultyBlocks = false;
        consensus.enforce_BIP94 = false;
        consensus.fPowNoRetargeting = false;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = Consensus::BIP9Deployment::NEVER_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].threshold = 1815; // 90%
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].period = 2016;

        // Deployment of Taproot (BIPs 340-342)
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].bit = 2;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nStartTime = Consensus::BIP9Deployment::ALWAYS_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].min_activation_height = 0;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].threshold = 1815; // 90%
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].period = 2016;

        consensus.nMinimumChainWork = uint256{};
        consensus.defaultAssumeValid = uint256{};
        /**
         * The message start string is designed to be unlikely to occur in normal data.
         * The characters are rarely used upper ASCII, not valid as UTF-8, and produce
         * a large 32-bit integer with any alignment.
         */
        pchMessageStart[0] = 0xbd;
        pchMessageStart[1] = 0xa0;
        pchMessageStart[2] = 0xe3;
        pchMessageStart[3] = 0xfd;
        nDefaultPort = 27777;
        nPruneAfterHeight = 100000;
        m_assumed_blockchain_size = 0;
        m_assumed_chain_state_size = 0;

        // Permanent CPU-verified MercaHash V2 mainnet genesis and phrase.
        // The nominal 50 MCA OP_RETURN output is intentionally unspendable.
        genesis = CreateGenesisBlock(
            "012b30242c31233b612b20336d1360",
            "012b30242c31233b612b20336d1360",
            1796101200,
            26616,
            0x1f00ffff,
            1,
            50 * COIN);
        consensus.hashGenesisBlock = genesis.GetHash();
        assert(consensus.hashGenesisBlock == uint256{"e10822155d7901d42232ed8a75eff88ab6016a8aac7805d6fa9012ccb952f3e3"});
        assert(genesis.hashMerkleRoot == uint256{"b0c99eda385fbc3314f2e877cb2a563ad9d22d6dd18f80fac9653c2f65a8caa6"});

        // Mainnet bootstraps from fixed seeds without DNS seeds.
        vSeeds.clear();
        vFixedSeeds = {
            // Malaysia: 187.127.96.11:27777
            0x01, 0x04, 0xbb, 0x7f, 0x60, 0x0b, 0x6c, 0x81,
            // US: 2.25.183.215:27777
            0x01, 0x04, 0x02, 0x19, 0xb7, 0xd7, 0x6c, 0x81,
        };

        base58Prefixes[PUBKEY_ADDRESS] = std::vector<unsigned char>(1,50);
        base58Prefixes[SCRIPT_ADDRESS] = std::vector<unsigned char>(1,63);
        base58Prefixes[SECRET_KEY] =     std::vector<unsigned char>(1,176);
        base58Prefixes[EXT_PUBLIC_KEY] = {0x04, 0x88, 0xB2, 0x1E};
        base58Prefixes[EXT_SECRET_KEY] = {0x04, 0x88, 0xAD, 0xE4};

        bech32_hrp = "mca";

        fDefaultConsistencyChecks = false;
        m_is_mockable_chain = false;

        m_assumeutxo_data = {};

        chainTxData = ChainTxData{
            0,
            0,
            0,
        };

        // Generated by headerssync-params.py on 2026-02-25.
        m_headers_sync_params = HeadersSyncParams{
            .commitment_period = 641,
            .redownload_buffer_size = 15218, // 15218/641 = ~23.7 commitments
        };
    }
};

/**
 * Testnet (v3): public test network which is reset from time to time.
 */
class CTestNetParams : public CChainParams {
public:
    CTestNetParams() {
        m_chain_type = ChainType::TESTNET;
        consensus.nBlockCapacity4MiBHeight = 8'000;
        consensus.nMercaHashV2Height = 17'000;
        consensus.nMercaWeaveHeight = 23'000;
        consensus.signet_blocks = false;
        consensus.signet_challenge.clear();
        // Mercatura has no inherited Bitcoin historical script exceptions.
        consensus.BIP34Height = 1; // Active from the first post-genesis block.
        consensus.BIP34Hash = uint256{};
        consensus.BIP65Height = 1; // Active from the first post-genesis block.
        consensus.BIP66Height = 1; // Active from the first post-genesis block.
        consensus.CSVHeight = 1; // Active from the first post-genesis block.
        consensus.SegwitHeight = 0; // Active from genesis.
        consensus.MinBIP9WarningHeight = 0;
        consensus.powLimit = uint256{"003fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"}; // Public-testnet minimum-difficulty ceiling.
        consensus.nPowTargetSpacing = 150; // 2.5 minutes
        consensus.nBIP94TimewarpInterval = 2016;
        consensus.nVersionBitsWarningPeriod = 2016;
        consensus.nDGWPastBlocks = 24;
        consensus.nDGWTargetTimespan = 3600;
        consensus.nDGWMinTimespan = 1200;
        consensus.nDGWMaxTimespan = 10800;
        consensus.fPowAllowMinDifficultyBlocks = true;
        consensus.nMinDifficultyDisableHeight = 500;
        consensus.nMinDifficultyDGWFixHeight = -1;
        consensus.enforce_BIP94 = false;
        consensus.fPowNoRetargeting = false;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = Consensus::BIP9Deployment::NEVER_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].threshold = 1512; // 75%
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].period = 2016;

        // Deployment of Taproot (BIPs 340-342)
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].bit = 2;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nStartTime = Consensus::BIP9Deployment::ALWAYS_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].min_activation_height = 0;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].threshold = 1512; // 75%
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].period = 2016;

        consensus.nMinimumChainWork = uint256{};
        consensus.defaultAssumeValid = uint256{};

        pchMessageStart[0] = 0xd7;
        pchMessageStart[1] = 0xdb;
        pchMessageStart[2] = 0xee;
        pchMessageStart[3] = 0xa4;
        nDefaultPort = 27778;
        nPruneAfterHeight = 1000;
        m_assumed_blockchain_size = 0;
        m_assumed_chain_state_size = 0;

        genesis = CreateGenesisBlock(
            "Mercatura public testnet genesis 2026-10-07",
            "Mercatura public testnet genesis 2026-10-07",
            1791352800,
            57,
            0x1f19bda3,
            1,
            50 * COIN);
        consensus.hashGenesisBlock = genesis.GetHash();
        assert(consensus.hashGenesisBlock == uint256{"b3fc707c9a89dc45d1cf6a837284b22ad2b6fd41b99af601079db9dcbeff6920"});
        assert(genesis.hashMerkleRoot == uint256{"972c60904ed9f8acb6d426befd54796d2c925ced977692a749a8350928dd47bc"});

        // Public testnet starts without DNS or fixed seeds.
        // Initial bootstrap uses manual addnode/connect configuration.
        vFixedSeeds.clear();
        vSeeds.clear();

        base58Prefixes[PUBKEY_ADDRESS] = std::vector<unsigned char>(1,111);
        base58Prefixes[SCRIPT_ADDRESS] = std::vector<unsigned char>(1,196);
        base58Prefixes[SECRET_KEY] =     std::vector<unsigned char>(1,239);
        base58Prefixes[EXT_PUBLIC_KEY] = {0x04, 0x35, 0x87, 0xCF};
        base58Prefixes[EXT_SECRET_KEY] = {0x04, 0x35, 0x83, 0x94};

        bech32_hrp = "tmca";

        fDefaultConsistencyChecks = false;
        m_is_mockable_chain = false;

        m_assumeutxo_data = {};

        chainTxData = ChainTxData{
            0,
            0,
            0,
        };

        // Generated by headerssync-params.py on 2026-02-25.
        m_headers_sync_params = HeadersSyncParams{
            .commitment_period = 673,
            .redownload_buffer_size = 14460, // 14460/673 = ~21.5 commitments
        };
    }
};

/**
 * Testnet (v4): public test network which is reset from time to time.
 */
class CTestNet4Params : public CChainParams {
public:
    CTestNet4Params() {
        m_chain_type = ChainType::TESTNET4;
        consensus.signet_blocks = false;
        consensus.signet_challenge.clear();
        consensus.BIP34Height = 1;
        consensus.BIP34Hash = uint256{};
        consensus.BIP65Height = 1;
        consensus.BIP66Height = 1;
        consensus.CSVHeight = 1;
        consensus.SegwitHeight = 1;
        consensus.MinBIP9WarningHeight = 0;
        consensus.powLimit = uint256{"7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"}; // Temporary MercaHash development ceiling.
        consensus.nPowTargetSpacing = 150; // 2.5 minutes
        consensus.nBIP94TimewarpInterval = 2016;
        consensus.nVersionBitsWarningPeriod = 2016;
        consensus.nDGWPastBlocks = 24;
        consensus.nDGWTargetTimespan = 3600;
        consensus.nDGWMinTimespan = 1200;
        consensus.nDGWMaxTimespan = 10800;
        consensus.fPowAllowMinDifficultyBlocks = true;
        consensus.enforce_BIP94 = true;
        consensus.fPowNoRetargeting = false;

        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = Consensus::BIP9Deployment::NEVER_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].threshold = 1512; // 75%
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].period = 2016;

        // Deployment of Taproot (BIPs 340-342)
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].bit = 2;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nStartTime = Consensus::BIP9Deployment::ALWAYS_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].threshold = 1512; // 75%
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].period = 2016;

        consensus.nMinimumChainWork = uint256{"0000000000000000000000000000000000000000000009a0fe15d0177d086304"};
        consensus.defaultAssumeValid = uint256{"0000000002368b1e4ee27e2e85676ae6f9f9e69579b29093e9a82c170bf7cf8a"}; // 123613

        pchMessageStart[0] = 0x1c;
        pchMessageStart[1] = 0x16;
        pchMessageStart[2] = 0x3f;
        pchMessageStart[3] = 0x28;
        nDefaultPort = 48333;
        nPruneAfterHeight = 1000;
        m_assumed_blockchain_size = 31;
        m_assumed_chain_state_size = 2;

        genesis = CreateGenesisBlock(1714777860, 0, 0x207fffff, 1, 50 * COIN);
        consensus.hashGenesisBlock = genesis.GetHash();
        assert(consensus.hashGenesisBlock == uint256{"e7a0a75ae8ed70b08b209b3ef37a33c5075a70483833eb092de535f5a7022651"});
        assert(genesis.hashMerkleRoot == uint256{"578a273795e1fc0877ccc7a91c15854d82ad0eb7b9d3f2c2ff93f8749e9bb127"});

        vFixedSeeds.clear();
        vSeeds.clear();
        // nodes with support for servicebits filtering should be at the top
        vSeeds.emplace_back("seed.testnet4.bitcoin.sprovoost.nl."); // Sjors Provoost
        vSeeds.emplace_back("seed.testnet4.wiz.biz."); // Jason Maurice

        base58Prefixes[PUBKEY_ADDRESS] = std::vector<unsigned char>(1,111);
        base58Prefixes[SCRIPT_ADDRESS] = std::vector<unsigned char>(1,196);
        base58Prefixes[SECRET_KEY] =     std::vector<unsigned char>(1,239);
        base58Prefixes[EXT_PUBLIC_KEY] = {0x04, 0x35, 0x87, 0xCF};
        base58Prefixes[EXT_SECRET_KEY] = {0x04, 0x35, 0x83, 0x94};

        bech32_hrp = "tb";

        vFixedSeeds = std::vector<uint8_t>(std::begin(chainparams_seed_testnet4), std::end(chainparams_seed_testnet4));

        fDefaultConsistencyChecks = false;
        m_is_mockable_chain = false;

        m_assumeutxo_data = {
            {
                .height = 90'000,
                .hash_serialized = AssumeutxoHash{uint256{"784fb5e98241de66fdd429f4392155c9e7db5c017148e66e8fdbc95746f8b9b5"}},
                .m_chain_tx_count = 11347043,
                .blockhash = uint256{std::array<unsigned char, 32>{0x3b, 0xbe, 0x2d, 0xdf, 0xc2, 0x9f, 0xb9, 0x91, 0x71, 0x45, 0x81, 0x6a, 0x2f, 0x1d, 0x53, 0xac, 0xdf, 0xfb, 0xcc, 0xd6, 0x0d, 0x0e, 0x02, 0xda, 0xbc, 0xe8, 0xeb, 0x02, 0x00, 0x00, 0x00, 0x00}},
            },
            {
                .height = 120'000,
                .hash_serialized = AssumeutxoHash{uint256{"10b05d05ad468d0971162e1b222a4aa66caca89da2bb2a93f8f37fb29c4794b0"}},
                .m_chain_tx_count = 14141057,
                .blockhash = uint256{std::array<unsigned char, 32>{0xc8, 0x1d, 0xe0, 0xbc, 0x9c, 0xcd, 0x9e, 0xc3, 0xd5, 0x72, 0xe7, 0xd3, 0x27, 0xce, 0x94, 0xa8, 0x5b, 0xc3, 0x81, 0x49, 0x79, 0xc5, 0xb3, 0x51, 0x7e, 0x31, 0xd2, 0x0b, 0x00, 0x00, 0x00, 0x00}},
            }
        };

        chainTxData = ChainTxData{
            // Data from RPC: getchaintxstats 4096 0000000002368b1e4ee27e2e85676ae6f9f9e69579b29093e9a82c170bf7cf8a
            .nTime    = 1772013387,
            .tx_count = 14191421,
            .dTxRate  = 0.01848579579528412,
        };

        // Generated by headerssync-params.py on 2026-02-25.
        m_headers_sync_params = HeadersSyncParams{
            .commitment_period = 606,
            .redownload_buffer_size = 16092, // 16092/606 = ~26.6 commitments
        };
    }
};

/**
 * Signet: test network with an additional consensus parameter (see BIP325).
 */
class SigNetParams : public CChainParams {
public:
    explicit SigNetParams(const SigNetOptions& options)
    {
        std::vector<uint8_t> bin;
        vFixedSeeds.clear();
        vSeeds.clear();

        if (!options.challenge) {
            // Mercatura private Signet authority: native witness-v2
            // PQ Authorization v1 using the dedicated ML-DSA-65
            // authority key commitment.
            bin = "5220a61fde7ab59366186f3270da2f342cd7d05ea76b11c885d6711d55c2ae21a997"_hex_v_u8;

            consensus.nMinimumChainWork = uint256{};
            consensus.defaultAssumeValid = uint256{};
            m_assumed_blockchain_size = 0;
            m_assumed_chain_state_size = 0;
            chainTxData = ChainTxData{
                0,
                0,
                0,
            };

        } else {
            bin = *options.challenge;
            consensus.nMinimumChainWork = uint256{};
            consensus.defaultAssumeValid = uint256{};
            m_assumed_blockchain_size = 0;
            m_assumed_chain_state_size = 0;
            chainTxData = ChainTxData{
                0,
                0,
                0,
            };
            LogInfo("Signet with challenge %s", HexStr(bin));
        }

        if (options.seeds) {
            vSeeds = *options.seeds;
        }

        m_chain_type = ChainType::SIGNET;
        consensus.signet_blocks = true;
        consensus.signet_challenge.assign(bin.begin(), bin.end());
        consensus.BIP34Height = 1;
        consensus.BIP34Hash = uint256{};
        consensus.BIP65Height = 1;
        consensus.BIP66Height = 1;
        consensus.CSVHeight = 1;
        consensus.SegwitHeight = 0; // Active from genesis.
        consensus.nPowTargetSpacing = 150; // 2.5 minutes
        consensus.nBIP94TimewarpInterval = 2016;
        consensus.nVersionBitsWarningPeriod = 2016;
        consensus.nDGWPastBlocks = 24;
        consensus.nDGWTargetTimespan = 3600;
        consensus.nDGWMinTimespan = 1200;
        consensus.nDGWMaxTimespan = 10800;
        consensus.fPowAllowMinDifficultyBlocks = false;
        consensus.enforce_BIP94 = false;
        consensus.fPowNoRetargeting = false;
        consensus.MinBIP9WarningHeight = 0;
        consensus.powLimit = uint256{"7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"}; // Temporary MercaHash development ceiling.
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = Consensus::BIP9Deployment::NEVER_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].threshold = 1815; // 90%
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].period = 2016;

        // Activation of Taproot (BIPs 340-342)
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].bit = 2;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nStartTime = Consensus::BIP9Deployment::ALWAYS_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].threshold = 1815; // 90%
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].period = 2016;

        if (!options.challenge) {
            pchMessageStart[0] = 0xce;
            pchMessageStart[1] = 0xfa;
            pchMessageStart[2] = 0x22;
            pchMessageStart[3] = 0xd1;
        } else {
            // Preserve unique message-start bytes for custom Signet challenges.
            HashWriter h{};
            h << consensus.signet_challenge;
            uint256 hash = h.GetHash();
            std::copy_n(hash.begin(), 4, pchMessageStart.begin());
        }

        nDefaultPort = 27779;
        nPruneAfterHeight = 1000;

        genesis = CreateGenesisBlock(
            "Mercatura private signet genesis v0.1",
            "Mercatura private signet genesis v0.1",
            1788566400,
            1,
            0x207fffff,
            1,
            50 * COIN);
        consensus.hashGenesisBlock = genesis.GetHash();
        assert(consensus.hashGenesisBlock == uint256{"eebe2b23469b0d91056cc9240387ba7ee601ce138160da3c508142e039e1f36b"});
        assert(genesis.hashMerkleRoot == uint256{"b750c920894b9f96090f1d5de2ccfe46a1a0745ad19d46633956c4192d156cca"});

        m_assumeutxo_data = {};

        base58Prefixes[PUBKEY_ADDRESS] = std::vector<unsigned char>(1,111);
        base58Prefixes[SCRIPT_ADDRESS] = std::vector<unsigned char>(1,196);
        base58Prefixes[SECRET_KEY] =     std::vector<unsigned char>(1,239);
        base58Prefixes[EXT_PUBLIC_KEY] = {0x04, 0x35, 0x87, 0xCF};
        base58Prefixes[EXT_SECRET_KEY] = {0x04, 0x35, 0x83, 0x94};

        bech32_hrp = "tmca";

        fDefaultConsistencyChecks = false;
        m_is_mockable_chain = false;

        // Generated by headerssync-params.py on 2026-02-25.
        m_headers_sync_params = HeadersSyncParams{
            .commitment_period = 620,
            .redownload_buffer_size = 15724, // 15724/620 = ~25.4 commitments
        };
    }
};

/**
 * Regression test: intended for private networks only. Has minimal difficulty to ensure that
 * blocks can be found instantly.
 */
class CRegTestParams : public CChainParams
{
public:
    explicit CRegTestParams(const RegTestOptions& opts)
    {
        if (opts.mercahash_v2_height && (*opts.mercahash_v2_height < 0 || *opts.mercahash_v2_height == std::numeric_limits<int>::max()))
            throw std::invalid_argument{"Invalid regtest MercaHash V2 activation height"};
        consensus.nMercaHashV2Height = opts.mercahash_v2_height;
        if (opts.mercaweave_height && (*opts.mercaweave_height < 0 || *opts.mercaweave_height == std::numeric_limits<int>::max()))
            throw std::invalid_argument{"Invalid regtest MercaWeave activation height"};
        consensus.nMercaWeaveHeight = opts.mercaweave_height;
        if (opts.mining_stress && opts.mercahash_v2_height != 0)
            throw std::runtime_error{"-regtestminingstress requires -mercahashv2height=0 and a separate datadir"};
        m_chain_type = ChainType::REGTEST;
        consensus.nInitialBlockCapacityBytes = MERCATURA_INITIAL_BLOCK_CAPACITY_BYTES;
        consensus.nBlockUndoHeight = opts.block_undo_height;
        consensus.signet_blocks = false;
        consensus.signet_challenge.clear();
        consensus.BIP34Height = 1; // Always active unless overridden
        consensus.BIP34Hash = uint256();
        consensus.BIP65Height = 1;  // Always active unless overridden
        consensus.BIP66Height = 1;  // Always active unless overridden
        consensus.CSVHeight = 1;    // Always active unless overridden
        consensus.SegwitHeight = 0; // Always active unless overridden
        consensus.MinBIP9WarningHeight = 0;
        consensus.powLimit = uint256{"7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
        consensus.nPowTargetSpacing = 150; // 2.5 minutes
        consensus.nBIP94TimewarpInterval = 144;
        consensus.nVersionBitsWarningPeriod = 144;
        consensus.nDGWPastBlocks = 24;
        consensus.nDGWTargetTimespan = 3600;
        consensus.nDGWMinTimespan = 1200;
        consensus.nDGWMaxTimespan = 10800;
        consensus.fPowAllowMinDifficultyBlocks = true;
        consensus.enforce_BIP94 = opts.enforce_bip94;
        consensus.fPowNoRetargeting = true;

        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].bit = 28;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nStartTime = 0;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].threshold = 108; // 75%
        consensus.vDeployments[Consensus::DEPLOYMENT_TESTDUMMY].period = 144; // Faster than normal for regtest (144 instead of 2016)

        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].bit = 2;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nStartTime = Consensus::BIP9Deployment::ALWAYS_ACTIVE;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].nTimeout = Consensus::BIP9Deployment::NO_TIMEOUT;
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].min_activation_height = 0; // No activation delay
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].threshold = 108; // 75%
        consensus.vDeployments[Consensus::DEPLOYMENT_TAPROOT].period = 144;

        consensus.nMinimumChainWork = uint256{};
        consensus.defaultAssumeValid = uint256{};

        pchMessageStart[0] = 0xfc;
        pchMessageStart[1] = 0xc1;
        pchMessageStart[2] = 0xb7;
        pchMessageStart[3] = 0xdc;
        nDefaultPort = 27780;
        nPruneAfterHeight = opts.fastprune ? 100 : 1000;
        m_assumed_blockchain_size = 0;
        m_assumed_chain_state_size = 0;

        for (const auto& [dep, height] : opts.activation_heights) {
            switch (dep) {
            case Consensus::BuriedDeployment::DEPLOYMENT_SEGWIT:
                consensus.SegwitHeight = int{height};
                break;
            case Consensus::BuriedDeployment::DEPLOYMENT_HEIGHTINCB:
                consensus.BIP34Height = int{height};
                break;
            case Consensus::BuriedDeployment::DEPLOYMENT_DERSIG:
                consensus.BIP66Height = int{height};
                break;
            case Consensus::BuriedDeployment::DEPLOYMENT_CLTV:
                consensus.BIP65Height = int{height};
                break;
            case Consensus::BuriedDeployment::DEPLOYMENT_CSV:
                consensus.CSVHeight = int{height};
                break;
            }
        }

        for (const auto& [deployment_pos, version_bits_params] : opts.version_bits_parameters) {
            consensus.vDeployments[deployment_pos].nStartTime = version_bits_params.start_time;
            consensus.vDeployments[deployment_pos].nTimeout = version_bits_params.timeout;
            consensus.vDeployments[deployment_pos].min_activation_height = version_bits_params.min_activation_height;
        }

        genesis = CreateGenesisBlock(
            "Mercatura regtest genesis v0.1",
            "Mercatura regtest genesis v0.1",
            1788566400,
            opts.mining_stress ? 7935 : opts.mercahash_v2_height == 0 ? 5 : 1,
            opts.mining_stress ? 0x1f0fffff : 0x207fffff,
            1,
            50 * COIN);
        consensus.hashGenesisBlock = genesis.GetHash();
        assert(consensus.hashGenesisBlock == (opts.mining_stress
            ? uint256{"9336d4e8d61fa82a08386748ac6c1020e200a3e9f0ce303253a1ea3322686802"}
            : opts.mercahash_v2_height == 0
            ? uint256{"f7086cc3933445280f0e03607dc8b1199a010111f161f11a0c86e0a6f76a9ffe"}
            : uint256{"8e2308efb3a16b126e69444329cc0ed81bea0596e99db1032ccd750e7028f685"}));
        assert(genesis.hashMerkleRoot == uint256{"f72f87b6fde6ba17583954c5c0ffec58909e4f49752ea7f125e4ecaf488ab83c"});

        vFixedSeeds.clear(); //!< Regtest mode doesn't have any fixed seeds.
        vSeeds.clear();

        fDefaultConsistencyChecks = true;
        m_is_mockable_chain = true;

        m_assumeutxo_data = {
            {   // For use by unit tests
                .height = 110,
                .hash_serialized = AssumeutxoHash{uint256{"4016f03e76f4de1e1b3c4970e4ad7b92c784d983ef6d1c4f0e06d59046da459d"}},
                .m_chain_tx_count = 111,
                .blockhash = uint256{std::array<unsigned char, 32>{0xf2, 0x2b, 0x66, 0x7d, 0x20, 0xba, 0x60, 0x0a, 0xed, 0xdc, 0xbc, 0x62, 0xed, 0x2d, 0xe7, 0xf7, 0x94, 0xdc, 0x9e, 0xad, 0xc4, 0x9a, 0x88, 0xfa, 0x79, 0x05, 0xbc, 0x01, 0x7c, 0x6a, 0x3c, 0xa9}},
            },
            {
                // For use by fuzz target src/test/fuzz/utxo_snapshot.cpp
                .height = 200,
                .hash_serialized = AssumeutxoHash{uint256{"64cfad77e81e7202c3d4317d203ac2966a0192e35ebc8616f86ef5db2a1b2de4"}},
                .m_chain_tx_count = 201,
                .blockhash = uint256{std::array<unsigned char, 32>{0xed, 0xed, 0x57, 0x83, 0xaf, 0x86, 0xc1, 0x38, 0xb7, 0xf9, 0x15, 0xfa, 0x1a, 0x4a, 0xbf, 0x4c, 0x34, 0xc8, 0xf1, 0xdd, 0x5b, 0x1c, 0x8b, 0xdf, 0xf3, 0xc0, 0xf1, 0x2c, 0xd8, 0xec, 0x8e, 0x69}},
            },
            {
                // For use by test/functional/feature_assumeutxo.py and test/functional/tool_bitcoin_chainstate.py
                .height = 299,
                .hash_serialized = AssumeutxoHash{uint256{"3107f9526723c6861e03083a1ef98e0c589609482be75645430561f98f281609"}},
                .m_chain_tx_count = 334,
                .blockhash = uint256{std::array<unsigned char, 32>{0xa4, 0x0b, 0x1b, 0x18, 0xfe, 0x2e, 0x71, 0x59, 0x14, 0x73, 0x65, 0x4d, 0xaf, 0xf9, 0xe9, 0x70, 0x43, 0xbe, 0xab, 0xb1, 0xd7, 0x72, 0x11, 0x55, 0xfc, 0xd1, 0xde, 0x64, 0xb9, 0xdf, 0x0c, 0x33}},
            },
        };

        chainTxData = ChainTxData{
            .nTime = 0,
            .tx_count = 0,
            .dTxRate = 0.001, // Set a non-zero rate to make it testable
        };

        base58Prefixes[PUBKEY_ADDRESS] = std::vector<unsigned char>(1,111);
        base58Prefixes[SCRIPT_ADDRESS] = std::vector<unsigned char>(1,196);
        base58Prefixes[SECRET_KEY] =     std::vector<unsigned char>(1,239);
        base58Prefixes[EXT_PUBLIC_KEY] = {0x04, 0x35, 0x87, 0xCF};
        base58Prefixes[EXT_SECRET_KEY] = {0x04, 0x35, 0x83, 0x94};

        bech32_hrp = "mcrt";

        // Copied from Testnet4.
        m_headers_sync_params = HeadersSyncParams{
            .commitment_period = 275,
            .redownload_buffer_size = 7017, // 7017/275 = ~25.5 commitments
        };
    }
};

std::unique_ptr<const CChainParams> CChainParams::SigNet(const SigNetOptions& options)
{
    return std::make_unique<const SigNetParams>(options);
}

std::unique_ptr<const CChainParams> CChainParams::RegTest(const RegTestOptions& options)
{
    return std::make_unique<const CRegTestParams>(options);
}

std::unique_ptr<const CChainParams> CChainParams::Main()
{
    return std::make_unique<const CMainParams>();
}

std::unique_ptr<const CChainParams> CChainParams::TestNet()
{
    return std::make_unique<const CTestNetParams>();
}

std::unique_ptr<const CChainParams> CChainParams::TestNet4()
{
    return std::make_unique<const CTestNet4Params>();
}

std::vector<int> CChainParams::GetAvailableSnapshotHeights() const
{
    std::vector<int> heights;
    heights.reserve(m_assumeutxo_data.size());

    for (const auto& data : m_assumeutxo_data) {
        heights.emplace_back(data.height);
    }
    return heights;
}

std::optional<ChainType> GetNetworkForMagic(const MessageStartChars& message)
{
    const auto mainnet_msg = CChainParams::Main()->MessageStart();
    const auto testnet_msg = CChainParams::TestNet()->MessageStart();
    const auto testnet4_msg = CChainParams::TestNet4()->MessageStart();
    const auto regtest_msg = CChainParams::RegTest({})->MessageStart();
    const auto signet_msg = CChainParams::SigNet({})->MessageStart();

    if (std::ranges::equal(message, mainnet_msg)) {
        return ChainType::MAIN;
    } else if (std::ranges::equal(message, testnet_msg)) {
        return ChainType::TESTNET;
    } else if (std::ranges::equal(message, testnet4_msg)) {
        return ChainType::TESTNET4;
    } else if (std::ranges::equal(message, regtest_msg)) {
        return ChainType::REGTEST;
    } else if (std::ranges::equal(message, signet_msg)) {
        return ChainType::SIGNET;
    }
    return std::nullopt;
}
