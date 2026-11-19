// Copyright (c) 2026 The Mercatura Core developers
// Distributed under the MIT software license, see the accompanying file COPYING.

#include <chain.h>
#include <chainparams.h>
#include <coins.h>
#include <common/args.h>
#include <consensus/mercaweave.h>
#include <consensus/consensus.h>
#include <consensus/tx_verify.h>
#include <crypto/common.h>
#include <crypto/mercatura_pqderive.h>
#include <crypto/mercatura_pqkey.h>
#include <policy/policy.h>
#include <script/pqgroup_context.h>
#include <test/util/setup_common.h>
#include <validation.h>
#include <util/strencodings.h>

#include <boost/test/unit_test.hpp>

#include <limits>

namespace {
struct MercaWeaveSetup : BasicTestingSetup {
    MercaWeaveSetup() : BasicTestingSetup(ChainType::REGTEST) {}
};
struct TestnetMercaWeaveSetup : TestingSetup {
    TestnetMercaWeaveSetup() : TestingSetup(ChainType::TESTNET) {}
};
struct MainnetMercaWeaveSetup : TestingSetup {
    MainnetMercaWeaveSetup() : TestingSetup(ChainType::MAIN) {}
};

struct GroupFixture {
    mercaweave::B32 genesis{}, seed{}, nonce0{}, nonce1{};
    mercaweave::KeyPair key;
    CMutableTransaction tx;
    std::vector<CTxOut> spent;
    CCoinsView base;
    CCoinsViewCache coins{&base};

    GroupFixture() : key(seed)
    {
        const auto hash = Params().GetConsensus().hashGenesisBlock;
        std::copy(hash.begin(), hash.end(), genesis.begin());
        nonce1[0] = 1;
        tx.vin.resize(2);
        for (uint32_t i = 0; i < 2; ++i) {
            mercaweave::B32 id{};
            WriteLE32(id.data(), i + 1);
            tx.vin[i].prevout = COutPoint{Txid::FromUint256(uint256{std::span<const unsigned char>{id}}), 0};
            spent.emplace_back(100, mercaweave::Output(genesis, key.pk, i == 0 ? nonce0 : nonce1));
            coins.AddCoin(tx.vin[i].prevout, Coin{CTxOut{spent.back()}, 1, false}, false);
        }
        tx.vout.emplace_back(190, CScript{} << OP_TRUE);
        tx.vin[0].scriptWitness.stack = {mercaweave::Bytes(3309), mercaweave::Bytes(key.pk.begin(), key.pk.end()), mercaweave::Bytes(nonce0.begin(), nonce0.end())};
        tx.vin[1].scriptWitness.stack = {mercaweave::Bytes(nonce1.begin(), nonce1.end()), mercaweave::Bytes(4)};
        // Public deterministic unit-test key/randomness, never wallet entropy.
        mercaweave::Sign(tx, spent, genesis, {std::cref(key)}, [](auto& randomness) { randomness.fill(0); return true; });
    }
};
} // namespace

BOOST_FIXTURE_TEST_SUITE(mercaweave_activation_tests, MercaWeaveSetup)

BOOST_AUTO_TEST_CASE(public_testnet_schedule_and_regtest_boundaries)
{
    for (const auto chain : {ChainType::TESTNET4, ChainType::SIGNET, ChainType::REGTEST}) {
        ArgsManager args;
        const auto params = CreateChainParams(args, chain);
        BOOST_CHECK(!params->GetConsensus().nMercaWeaveHeight);
        BOOST_CHECK(!mercaweave::IsolatedExecution::ForConsensus(params->GetConsensus(), 1'000'000));
    }
    ArgsManager testnet_args;
    const auto testnet = CreateChainParams(testnet_args, ChainType::TESTNET);
    const auto& consensus = testnet->GetConsensus();
    BOOST_CHECK(consensus.nBlockCapacity4MiBHeight == 8'000);
    BOOST_CHECK(consensus.nMercaHashV2Height == 17'000);
    BOOST_CHECK(consensus.nMercaWeaveHeight == 23'000);
    for (const auto height : {20'927, 22'999, 23'000, 23'001, 1'000'000}) {
        const bool active{height >= 23'000};
        BOOST_CHECK_EQUAL(Consensus::MercaWeaveActive(consensus, height), active);
        BOOST_CHECK_EQUAL(bool(mercaweave::IsolatedExecution::ForConsensus(consensus, height)), active);
    }
    CChainParams::RegTestOptions options;
    options.mercaweave_height = 20;
    const auto delayed = CChainParams::RegTest(options);
    BOOST_CHECK(!Consensus::MercaWeaveActive(delayed->GetConsensus(), 19));
    BOOST_CHECK(Consensus::MercaWeaveActive(delayed->GetConsensus(), 20));
    BOOST_CHECK(Consensus::MercaWeaveActive(delayed->GetConsensus(), 21));
    options.mercaweave_height = 0;
    const auto immediate = CChainParams::RegTest(options);
    BOOST_CHECK(Consensus::MercaWeaveActive(immediate->GetConsensus(), 0));
    BOOST_CHECK(!Consensus::MercaWeaveActive(immediate->GetConsensus(), -1));
    options.mercaweave_height = -1;
    BOOST_CHECK_THROW(CChainParams::RegTest(options), std::invalid_argument);
    options.mercaweave_height = std::numeric_limits<int>::max();
    BOOST_CHECK_THROW(CChainParams::RegTest(options), std::invalid_argument);

    ArgsManager forbidden;
    forbidden.ForceSetArg("-mercaweaveheight", "0");
    for (const auto chain : {ChainType::MAIN, ChainType::TESTNET, ChainType::TESTNET4, ChainType::SIGNET}) {
        BOOST_CHECK_THROW(CreateChainParams(forbidden, chain), std::runtime_error);
    }
}

BOOST_FIXTURE_TEST_CASE(mainnet_script_enforcement_from_genesis, MainnetMercaWeaveSetup)
{
    GroupFixture f;
    auto corrupted = f.tx;
    corrupted.vin[0].scriptWitness.stack[0][0] ^= 1;
    const auto valid = MakeTransactionRef(f.tx);
    const auto invalid = MakeTransactionRef(corrupted);
    const auto& genesis = Params().GetConsensus().hashGenesisBlock;
    CBlockIndex index;
    index.phashBlock = &genesis;
    LOCK(cs_main);
    ValidationCache cache{1 << 20, 1 << 20};
    for (const int height : {0, 1, 2, 24, 25}) {
        index.nHeight = height;
        const auto flags = GetBlockScriptFlags(index, *m_node.chainman);
        BOOST_CHECK(flags & SCRIPT_VERIFY_MERCAWEAVE);
        BOOST_REQUIRE(mercaweave::IsolatedExecution::ForConsensus(Params().GetConsensus(), height));
        PrecomputedTransactionData valid_data, invalid_data;
        TxValidationState valid_state, invalid_state;
        BOOST_CHECK_MESSAGE(CheckInputScripts(*valid, valid_state, f.coins, flags, true, true,
                                             valid_data, cache, nullptr, genesis), valid_state.ToString());
        BOOST_CHECK(!CheckInputScripts(*invalid, invalid_state, f.coins, flags, true, true,
                                      invalid_data, cache, nullptr, genesis));
    }
}

BOOST_FIXTURE_TEST_CASE(mainnet_wallet_and_group_vectors, MainnetMercaWeaveSetup)
{
    // Public test seed; expected values independently reproduced with Python
    // hashlib/hmac and canonical wire encoding in Phase 3 evidence.
    mercaweave::B32 master{}, genesis{};
    for (unsigned i{0}; i < master.size(); ++i) master[i] = i;
    const auto& id = Params().GetConsensus().hashGenesisBlock;
    std::copy(id.begin(), id.end(), genesis.begin());
    const auto native_seed = DeriveMercaturaPQChildSeed(master, id, 0, 0, 0);
    BOOST_REQUIRE(native_seed);
    BOOST_CHECK_EQUAL(HexStr(*native_seed), "273172c0056ac6f4d3e74dabff352ea1ea321a0addd34de3505266ea45949564");
    mercaweave::KeyPair native(*native_seed);
    MercaturaPQKeyCommitment native_commitment{};
    BOOST_REQUIRE(ComputeMercaturaPQKeyCommitmentV1(native_commitment, native.pk));
    BOOST_CHECK_EQUAL(HexStr(native_commitment), "5770cbd3ae8852933289b0482ce728113e2ffb1c07a41d4451f345ab48f35629");
    const auto seed = mercaweave::Derive(master, genesis, 0, 0, 0);
    const auto nonce0 = mercaweave::Derive(master, genesis, 0, 0, 0, 0);
    const auto nonce1 = mercaweave::Derive(master, genesis, 0, 0, 0, 1);
    BOOST_CHECK_EQUAL(HexStr(seed), "0cb428f1570d266ce4a7a39d498f3ebdb74e741ae5008b514a99600c55ba2166");
    BOOST_CHECK_EQUAL(HexStr(nonce0), "e5e7a6ea1cfbfe589e667cc1753d8234e13622d1b5bdb589cd289f4e2c8b00eb");
    BOOST_CHECK_EQUAL(HexStr(nonce1), "b2d05ac19e4052c9bab2cb483df3b167095103d0062c1c662240f687c7aea611");
    mercaweave::KeyPair key(seed);
    BOOST_CHECK_EQUAL(HexStr(mercaweave::Commitment(genesis, key.pk, nonce0)), "31c4f38bb14acdf21d466ef15e7dfd00c2e57d1eda4511fcf85b0aba4b0c18de");
    CMutableTransaction tx;
    tx.vin.resize(2);
    std::vector<CTxOut> spent;
    for (unsigned i{0}; i < 2; ++i) {
        tx.vin[i].prevout = COutPoint{Txid::FromUint256(uint256{static_cast<uint8_t>(i + 1)}), 0};
        spent.emplace_back(100, mercaweave::Output(genesis, key.pk, i ? nonce1 : nonce0));
    }
    tx.vin[0].scriptWitness.stack = {mercaweave::Bytes(3309), mercaweave::Bytes(key.pk.begin(), key.pk.end()), mercaweave::Bytes(nonce0.begin(), nonce0.end())};
    tx.vin[1].scriptWitness.stack = {mercaweave::Bytes(nonce1.begin(), nonce1.end()), mercaweave::Bytes(4)};
    tx.vout.emplace_back(190, CScript{} << OP_TRUE);
    const auto map = mercaweave::Reconstruct(tx, spent);
    const auto hashes = mercaweave::TransactionHashes(tx, spent, genesis, map);
    BOOST_CHECK_EQUAL(HexStr(hashes.tx), "d96a014a5bb825cfbcaa7d34a28904eee44fd526fd201369e9d36dcc6a95c2003092eb20c12099ab6779164eb70c3677");
    BOOST_CHECK_EQUAL(HexStr(mercaweave::Digest(genesis, hashes, map.groups[0])), "4f9d078d090b3723b3c5c0ca6495691dc41611f08bdc527f708eb5898d8c884f2bfd8b12564e6d20ba8983602112d5ef");
    mercaweave::Sign(tx, spent, genesis, {std::cref(key)}, [](auto& randomness) { randomness.fill(0); return true; });
    BOOST_CHECK(mercaweave::Verify(tx, spent, genesis).valid);
    auto wrong = genesis;
    wrong[0] ^= 1;
    BOOST_CHECK(!mercaweave::Verify(tx, spent, wrong).valid);
}

BOOST_FIXTURE_TEST_CASE(mainnet_mixed_v2_v3_authorization, MainnetMercaWeaveSetup)
{
    GroupFixture f;
    MercaturaPQKeyCommitment commitment{};
    BOOST_REQUIRE(ComputeMercaturaPQKeyCommitmentV1(commitment, f.key.pk));
    const CScript native = CScript{} << OP_2 << std::vector<unsigned char>(commitment.begin(), commitment.end());
    f.tx.vin.emplace_back(COutPoint{Txid::FromUint256(uint256{3}), 0});
    f.spent.emplace_back(100, native);
    f.coins.AddCoin(f.tx.vin.back().prevout, Coin{CTxOut{f.spent.back()}, 1, false}, false);
    f.tx.vin.back().scriptWitness.stack = {mercaweave::Bytes(3309), mercaweave::Bytes(f.key.pk.begin(), f.key.pk.end())};
    mercaweave::Sign(f.tx, f.spent, f.genesis, {std::cref(f.key)}, [](auto& randomness) { randomness.fill(0); return true; });
    PrecomputedTransactionData data;
    data.Init(f.tx, std::vector<CTxOut>{f.spent}, true);
    const auto& genesis = Params().GetConsensus().hashGenesisBlock;
    MercaturaPQHash384 digest{};
    BOOST_REQUIRE(ComputeMercaturaPQAuthDigestV1(digest, f.tx, 2, genesis, data));
    const auto signature = mercaweave::SignDigest(digest, f.key, mercaweave::B32{}, "Mercatura/PQAuth/v1");
    f.tx.vin[2].scriptWitness.stack[0].assign(signature.begin(), signature.end());
    CBlockIndex index;
    index.phashBlock = &genesis;
    index.nHeight = 1;
    LOCK(cs_main);
    const auto flags = GetBlockScriptFlags(index, *m_node.chainman);
    ValidationCache cache{1 << 20, 1 << 20};
    const auto check = [&] {
        const auto tx = MakeTransactionRef(f.tx);
        PrecomputedTransactionData fresh;
        TxValidationState state;
        return CheckInputScripts(*tx, state, f.coins, flags, true, true, fresh, cache, nullptr, genesis);
    };
    BOOST_CHECK(check());
    f.tx.vin[2].scriptWitness.stack[0][0] ^= 1;
    BOOST_CHECK(!check());
    f.tx.vin[2].scriptWitness.stack[0][0] ^= 1;
    f.tx.vin[0].scriptWitness.stack[0][0] ^= 1;
    BOOST_CHECK(!check());
}

BOOST_FIXTURE_TEST_CASE(public_testnet_script_enforcement, TestnetMercaWeaveSetup)
{
    GroupFixture f;
    auto corrupted = f.tx;
    corrupted.vin[0].scriptWitness.stack[0][0] ^= 1;
    const auto valid = MakeTransactionRef(f.tx);
    const auto invalid = MakeTransactionRef(corrupted);
    const auto& genesis = Params().GetConsensus().hashGenesisBlock;
    CBlockIndex index;
    index.phashBlock = &genesis;
    LOCK(cs_main);
    ValidationCache cache{1 << 20, 1 << 20};
    for (const auto height : {22'999, 23'000, 23'001}) {
        index.nHeight = height;
        const auto flags = GetBlockScriptFlags(index, *m_node.chainman);
        BOOST_CHECK_EQUAL(bool(flags & SCRIPT_VERIFY_MERCAWEAVE), height >= 23'000);
        PrecomputedTransactionData valid_data, invalid_data;
        TxValidationState valid_state, invalid_state;
        BOOST_CHECK_MESSAGE(CheckInputScripts(*valid, valid_state, f.coins, flags, true, true,
                                             valid_data, cache, nullptr, genesis), valid_state.ToString());
        BOOST_CHECK_EQUAL(CheckInputScripts(*invalid, invalid_state, f.coins, flags, true, true,
                                           invalid_data, cache, nullptr, genesis), height < 23'000);
    }
}

BOOST_AUTO_TEST_CASE(unknown_witness_control_and_context_required)
{
    GroupFixture f;
    const auto flags = MANDATORY_SCRIPT_VERIFY_FLAGS | SCRIPT_VERIFY_MERCAWEAVE;
    ScriptError error;
    auto corrupted = f.tx;
    corrupted.vin[0].scriptWitness.stack[0][0] ^= 1;
    // This is the real preactivation anyone-can-spend control. It must not be
    // advertised as MercaWeave authorization by a wallet or coordinator.
    BOOST_CHECK(VerifyScript({}, f.spent[0].scriptPubKey, &corrupted.vin[0].scriptWitness,
                             MANDATORY_SCRIPT_VERIFY_FLAGS, BaseSignatureChecker{}, &error));
    BOOST_CHECK(!VerifyScript({}, f.spent[0].scriptPubKey, &f.tx.vin[0].scriptWitness,
                              flags, BaseSignatureChecker{}, &error));
    BOOST_CHECK(error == SCRIPT_ERR_WITNESS_PROGRAM_MISMATCH);
    BOOST_CHECK(!VerifyScript({}, f.spent[0].scriptPubKey, &f.tx.vin[0].scriptWitness,
                              SCRIPT_VERIFY_MERCAWEAVE, BaseSignatureChecker{}, &error));
    LOCK(cs_main);
    ValidationCache cache{1 << 20, 1 << 20};
    PrecomputedTransactionData native;
    TxValidationState state;
    const auto tx = MakeTransactionRef(f.tx);
    std::vector<CScriptCheck> checks;
    BOOST_REQUIRE(CheckInputScripts(*tx, state, f.coins, flags, true, true, native,
                                   cache, &checks, Params().GetConsensus().hashGenesisBlock));
    BOOST_REQUIRE_EQUAL(checks.size(), 2U);
    BOOST_CHECK(!checks[1]()); // Followers can execute before anchors.
    BOOST_CHECK(!checks[0]());
    BOOST_CHECK_EQUAL(GetTransactionSigOpCost(*tx, f.coins, flags), 6);
    TxValidationState missing;
    BOOST_CHECK(!CheckInputScripts(*tx, missing, f.coins, flags, true, true, native,
                                   cache, nullptr, std::nullopt));
}

BOOST_AUTO_TEST_CASE(poisoned_legacy_cache_cannot_authorize_group)
{
    GroupFixture f;
    f.tx.vin[0].scriptWitness.stack[0][0] ^= 1;
    const auto tx = MakeTransactionRef(f.tx);
    const auto flags = MANDATORY_SCRIPT_VERIFY_FLAGS | SCRIPT_VERIFY_MERCAWEAVE;
    const auto genesis = Params().GetConsensus().hashGenesisBlock;
    LOCK(cs_main);
    ValidationCache cache{1 << 20, 1 << 20};
    auto hasher = cache.ScriptExecutionCacheHasher();
    hasher.Write(UCharCast(tx->GetWitnessHash().begin()), 32);
    hasher.Write(reinterpret_cast<const unsigned char*>(&flags), sizeof(flags));
    const unsigned char present{1};
    hasher.Write(&present, 1).Write(genesis.begin(), 32);
    uint256 cache_key;
    hasher.Finalize(cache_key.begin());
    cache.m_script_execution_cache.insert(cache_key);
    PrecomputedTransactionData native;
    TxValidationState state;
    BOOST_CHECK(!CheckInputScripts(*tx, state, f.coins, flags, true, true, native,
                                  cache, nullptr, genesis));
    BOOST_CHECK(cache.m_script_execution_cache.contains(cache_key, false));
}

BOOST_AUTO_TEST_CASE(malformed_anchors_followers_and_programs)
{
    GroupFixture f;
    const auto flags = MANDATORY_SCRIPT_VERIFY_FLAGS | SCRIPT_VERIFY_MERCAWEAVE;
    const auto genesis = Params().GetConsensus().hashGenesisBlock;
    LOCK(cs_main);
    ValidationCache cache{1 << 20, 1 << 20};
    const auto reject = [&](CMutableTransaction candidate) {
        PrecomputedTransactionData native;
        TxValidationState state;
        return !CheckInputScripts(CTransaction{candidate}, state, f.coins, flags, true,
                                 true, native, cache, nullptr, genesis);
    };
    auto wrong_nonce = f.tx;
    wrong_nonce.vin[1].scriptWitness.stack[0][0] ^= 1;
    BOOST_CHECK(reject(wrong_nonce));
    auto wrong_anchor = f.tx;
    WriteLE32(wrong_anchor.vin[1].scriptWitness.stack[1].data(), 1);
    BOOST_CHECK(reject(wrong_anchor));
    auto wrong_key = f.tx;
    wrong_key.vin[0].scriptWitness.stack[1][0] ^= 1;
    BOOST_CHECK(reject(wrong_key));
    auto wrong_signature = f.tx;
    wrong_signature.vin[0].scriptWitness.stack[0].resize(3308);
    BOOST_CHECK(reject(wrong_signature));
    BOOST_CHECK(GetTransactionSigOpCost(CTransaction{wrong_signature}, f.coins, flags) > MAX_BLOCK_SIGOPS_COST);
    for (const auto length : {2U, 20U, 31U, 33U, 40U}) {
        const auto script = CScript{} << OP_3 << std::vector<unsigned char>(length);
        ScriptError error;
        BOOST_CHECK(!VerifyScript({}, script, &f.tx.vin[0].scriptWitness, flags, BaseSignatureChecker{}, &error));
    }
}

BOOST_AUTO_TEST_CASE(offline_buffer_limit_is_not_a_consensus_rule)
{
    GroupFixture f;
    mercaweave::B32 id{}, program{};
    id[0] = 100;
    program[0] = 1;
    const COutPoint point{Txid::FromUint256(uint256{std::span<const unsigned char>{id}}), 0};
    f.tx.vin.emplace_back(point);
    // Existing permissive future witness semantics are deliberately retained.
    // This case exercises Script, not a claim that a current 4 MiB block fits it.
    f.spent.emplace_back(100, CScript{} << OP_4 << mercaweave::Bytes(program.begin(), program.end()));
    f.coins.AddCoin(point, Coin{CTxOut{f.spent.back()}, 1, false}, false);
    f.tx.vin.back().scriptWitness.stack.emplace_back(MAX_SIZE, 0x55);
    mercaweave::Sign(f.tx, f.spent, f.genesis, {std::cref(f.key)}, [](auto& randomness) { randomness.fill(0); return true; });
    BOOST_CHECK(GetSerializeSize(TX_WITH_WITNESS(f.tx)) > MAX_SIZE);
    LOCK(cs_main);
    ValidationCache cache{1 << 20, 1 << 20};
    PrecomputedTransactionData native;
    TxValidationState state;
    const auto tx = MakeTransactionRef(f.tx);
    const bool accepted = CheckInputScripts(*tx, state, f.coins, MANDATORY_SCRIPT_VERIFY_FLAGS | SCRIPT_VERIFY_MERCAWEAVE,
                                           true, true, native, cache, nullptr, Params().GetConsensus().hashGenesisBlock);
    BOOST_CHECK_MESSAGE(accepted, state.ToString());
    const auto wire = mercaweave::Wire(f.tx);
    BOOST_CHECK_THROW(mercaweave::DecodeTransaction(wire), mercaweave::Failure);
}

BOOST_AUTO_TEST_SUITE_END()
