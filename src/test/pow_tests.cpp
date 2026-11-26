// Copyright (c) 2015-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chain.h>
#include <chainparams.h>
#include <crypto/mercahash.h>
#include <pow.h>
#include <script/script.h>
#include <streams.h>
#include <test/util/common.h>
#include <test/util/random.h>
#include <test/util/setup_common.h>
#include <util/chaintype.h>
#include <util/strencodings.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <limits>
#include <span>
#include <string>
#include <vector>

BOOST_FIXTURE_TEST_SUITE(pow_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(mercahash_pow_diagnostics)
{
    const auto params{CreateChainParams(*m_node.args, ChainType::REGTEST)};
    auto consensus{params->GetConsensus()};
    CBlockHeader header{params->GenesisBlock()};
    std::vector<unsigned char> serialized_header;
    VectorWriter{serialized_header, 0, header};
    PoWHashContext context;
    PoWCheckDiagnostics diagnostics;

    const bool observed{CheckProofOfWork(header, consensus, context, 0, &diagnostics)};
    BOOST_CHECK(observed == CheckProofOfWork(header, consensus, context, 0));
    BOOST_REQUIRE(diagnostics.hash.has_value());
    BOOST_REQUIRE(diagnostics.hashed_header.has_value());
    BOOST_CHECK(HexStr(*diagnostics.hashed_header) == HexStr(serialized_header));
    BOOST_CHECK(diagnostics.version == mercahash::Version::V1);
    BOOST_CHECK(diagnostics.candidate_height == 0);
    BOOST_CHECK(!diagnostics.activation_height);
    BOOST_CHECK(diagnostics.pow_limit == consensus.powLimit);
    BOOST_CHECK_EQUAL(diagnostics.bits, header.nBits);
    BOOST_CHECK_EQUAL(diagnostics.hashes_before, 0U);
    BOOST_CHECK_EQUAL(diagnostics.hashes_after, 1U);
    BOOST_CHECK_EQUAL(diagnostics.scratchpad_bytes, mercahash::V1_SCRATCHPAD_BYTES);
    BOOST_CHECK(!diagnostics.simulated);
    BOOST_CHECK(CheckProofOfWorkImpl(*diagnostics.hash, diagnostics.bits, consensus) == observed);

    // Formatting must preserve the original solve even if the candidate has
    // since changed, and must not perform another hash.
    ++header.nNonce;
    const auto count{context.HashesComputed()};
    const auto description{DescribePoWCheck(header, diagnostics)};
    BOOST_CHECK(description.find("hashed_header=" + HexStr(serialized_header)) != std::string::npos);
    BOOST_CHECK(description.find("pow_hash=" + diagnostics.hash->GetHex()) != std::string::npos);
    BOOST_CHECK_EQUAL(context.HashesComputed(), count);

    // An early failure must clear old hash/version data rather than report a
    // previous candidate's successful check as the rejected candidate's hash.
    consensus.nMercaHashV2Height = 0;
    BOOST_CHECK(!CheckProofOfWork(header, consensus, context, std::nullopt, &diagnostics));
    BOOST_CHECK(!diagnostics.hash);
    BOOST_CHECK(!diagnostics.hashed_header);
    BOOST_CHECK(!diagnostics.version);
    BOOST_CHECK(diagnostics.activation_height == 0);
    BOOST_CHECK_EQUAL(context.HashesComputed(), count);
    BOOST_CHECK(DescribePoWCheck(header, diagnostics).find("pow_hash=not-computed") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(public_testnet_mercahash_v2_17000)
{
    const auto testnet{CreateChainParams(*m_node.args, ChainType::TESTNET)};
    const auto& consensus{testnet->GetConsensus()};
    BOOST_REQUIRE(consensus.nMercaHashV2Height.has_value());
    BOOST_CHECK_EQUAL(*consensus.nMercaHashV2Height, 17'000);
    BOOST_CHECK_EQUAL(testnet->GenesisBlock().GetHash().GetHex(),
                      "b3fc707c9a89dc45d1cf6a837284b22ad2b6fd41b99af601079db9dcbeff6920");
    BOOST_REQUIRE(consensus.nBlockCapacity4MiBHeight.has_value());
    BOOST_CHECK_EQUAL(*consensus.nBlockCapacity4MiBHeight, 8'000);
    BOOST_CHECK_EQUAL(consensus.nPowTargetSpacing, 150);
    for (const int64_t height : {0, 16'998, 16'999}) {
        BOOST_CHECK(GetPoWVersion(consensus, height) == mercahash::Version::V1);
    }
    for (const int64_t height : {17'000, 17'001, 1'000'000, std::numeric_limits<int>::max()}) {
        BOOST_CHECK(GetPoWVersion(consensus, height) == mercahash::Version::V2);
    }
    // Activation changes the hash dispatcher, never the difficulty calculation.
    auto v1_params{consensus};
    v1_params.nMercaHashV2Height.reset();
    for (const int candidate_height : {16'999, 17'000, 17'001}) {
        std::array<CBlockIndex, 25> history;
        for (size_t i = 0; i < history.size(); ++i) {
            history[i].nHeight = candidate_height - history.size() + i;
            history[i].nBits = 0x1c0ffff0;
            history[i].nTime = 1'700'000'000 + i * consensus.nPowTargetSpacing;
            history[i].pprev = i ? &history[i - 1] : nullptr;
        }
        CBlockHeader next;
        next.nTime = history.back().nTime + consensus.nPowTargetSpacing;
        BOOST_CHECK_EQUAL(GetNextWorkRequired(&history.back(), &next, consensus), 0x1c0ffff0U);
        BOOST_CHECK_EQUAL(GetNextWorkRequired(&history.back(), &next, consensus),
                          GetNextWorkRequired(&history.back(), &next, v1_params));
    }
    for (const auto chain : {ChainType::SIGNET, ChainType::TESTNET4, ChainType::REGTEST}) {
        const auto other{CreateChainParams(*m_node.args, chain)};
        BOOST_CHECK(!other->GetConsensus().nMercaHashV2Height.has_value());
    }
}

static std::vector<CBlockIndex> BuildDGWChain(
    int count,
    uint32_t nbits,
    int64_t start_time,
    int64_t spacing)
{
    std::vector<CBlockIndex> blocks(count);

    for (int i = 0; i < count; ++i) {
        blocks[i].pprev = i == 0 ? nullptr : &blocks[i - 1];
        blocks[i].nHeight = i;
        blocks[i].nTime = start_time + i * spacing;
        blocks[i].nBits = nbits;
    }

    return blocks;
}

BOOST_AUTO_TEST_CASE(dgw_parameters)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    BOOST_CHECK_EQUAL(consensus.nPowTargetSpacing, 150);
    BOOST_CHECK_EQUAL(consensus.nDGWPastBlocks, 24);
    BOOST_CHECK_EQUAL(consensus.nDGWTargetTimespan, 3600);
    BOOST_CHECK_EQUAL(consensus.nDGWMinTimespan, 1200);
    BOOST_CHECK_EQUAL(consensus.nDGWMaxTimespan, 10800);
}

BOOST_AUTO_TEST_CASE(dgw_startup_holds_launch_difficulty)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    auto blocks = BuildDGWChain(
        24,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    CBlockHeader next_block;
    next_block.nTime =
        blocks.back().GetBlockTime() + consensus.nPowTargetSpacing;

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(&blocks.back(), &next_block, consensus),
        START_BITS);
}

BOOST_AUTO_TEST_CASE(permanent_mainnet_startup_window)
{
    const auto main = CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main->GetConsensus();
    // Target/timestamp simulation only; no block mining or PoW shortcut.
    for (const auto& [spacing, expected25] : {
             std::pair{1, 0x1e555500U},
             std::pair{150, 0x1f00ffffU},
             std::pair{1000, 0x1f02fffdU}}) {
        auto blocks = BuildDGWChain(25, main->GenesisBlock().nBits,
                                    main->GenesisBlock().nTime, spacing);
        for (int parent = 0; parent < 24; ++parent) {
            CBlockHeader next;
            next.nTime = blocks[parent].nTime + spacing;
            BOOST_CHECK_EQUAL(GetNextWorkRequired(&blocks[parent], &next, consensus), 0x1f00ffffU);
        }
        CBlockHeader next;
        next.nTime = blocks.back().nTime + spacing;
        BOOST_CHECK_EQUAL(GetNextWorkRequired(&blocks.back(), &next, consensus), expected25);
    }
}

BOOST_AUTO_TEST_CASE(dgw_first_activation_nominal_spacing)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    // Height 24 is the newest of the first complete 24-target DGW
    // window. Elapsed time is measured from height 24 back to height 0,
    // giving exactly 24 * 150 = 3600 seconds.
    auto blocks = BuildDGWChain(
        25,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    CBlockHeader next_block;
    next_block.nTime =
        blocks.back().GetBlockTime() + consensus.nPowTargetSpacing;

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(&blocks.back(), &next_block, consensus),
        START_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_nominal_spacing_has_no_systematic_drift)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    // Every possible full DGW window in this synthetic chain contains
    // exactly 24 intervals of 150 seconds and 24 identical targets.
    auto blocks = BuildDGWChain(
        100,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    for (size_t height = 24; height < blocks.size(); ++height) {
        CBlockHeader next_block;
        next_block.nTime =
            blocks[height].GetBlockTime() +
            consensus.nPowTargetSpacing;

        BOOST_CHECK_EQUAL(
            GetNextWorkRequired(
                &blocks[height],
                &next_block,
                consensus),
            START_BITS);
    }
}

BOOST_AUTO_TEST_CASE(dgw_averages_24_targets_excluding_time_anchor)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};
    constexpr uint32_t ANCHOR_BITS{0x1c07fff8U};

    auto blocks = BuildDGWChain(
        25,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    // Height 0 supplies only the H-24 timestamp endpoint. Its difficulty
    // must not participate in the 24-target average of heights 24..1.
    blocks[0].nBits = ANCHOR_BITS;

    CBlockHeader next_block;
    next_block.nTime =
        blocks.back().GetBlockTime() +
        consensus.nPowTargetSpacing;

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(
            &blocks.back(),
            &next_block,
            consensus),
        START_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_lower_timespan_clamp)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    auto blocks = BuildDGWChain(
        25,
        START_BITS,
        1'700'000'000,
        1);

    CBlockHeader next_block;
    next_block.nTime = blocks.back().GetBlockTime() + 1;

    // Actual window span is below 1200 seconds, so the locked lower
    // clamp applies: target * 1200 / 3600 == target / 3.
    constexpr uint32_t EXPECTED_BITS{0x1c055550U};

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(&blocks.back(), &next_block, consensus),
        EXPECTED_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_lower_timespan_boundary)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};
    constexpr uint32_t CLAMPED_BITS{0x1c055550U};
    constexpr uint32_t ABOVE_CLAMP_BITS{0x1c055673U};

    const auto calculate_next_work = [&](int64_t final_time_adjustment) {
        // 25 blocks at 50-second spacing give an exact H to H-24
        // timespan of 1200 seconds.
        auto blocks = BuildDGWChain(
            25,
            START_BITS,
            1'700'000'000,
            50);

        blocks.back().nTime += final_time_adjustment;

        CBlockHeader next_block;
        next_block.nTime =
            blocks.back().GetBlockTime() +
            consensus.nPowTargetSpacing;

        return GetNextWorkRequired(
            &blocks.back(),
            &next_block,
            consensus);
    };

    // 1199 seconds is below the lower bound and must clamp to 1200.
    BOOST_CHECK_EQUAL(
        calculate_next_work(-1),
        CLAMPED_BITS);

    // Exactly 1200 seconds is the lower-boundary value itself.
    BOOST_CHECK_EQUAL(
        calculate_next_work(0),
        CLAMPED_BITS);

    // 1201 seconds is above the lower bound and must not be clamped.
    BOOST_CHECK_EQUAL(
        calculate_next_work(1),
        ABOVE_CLAMP_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_upper_timespan_clamp)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    auto blocks = BuildDGWChain(
        25,
        START_BITS,
        1'700'000'000,
        1000);

    CBlockHeader next_block;
    next_block.nTime = blocks.back().GetBlockTime() + 1000;

    // Actual window span exceeds 10800 seconds, so the locked upper
    // clamp applies: target * 10800 / 3600 == target * 3.
    constexpr uint32_t EXPECTED_BITS{0x1c2fffd0U};

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(&blocks.back(), &next_block, consensus),
        EXPECTED_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_upper_timespan_boundary)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};
    constexpr uint32_t BELOW_CLAMP_BITS{0x1c2ffeacU};
    constexpr uint32_t CLAMPED_BITS{0x1c2fffd0U};

    const auto calculate_next_work = [&](int64_t final_time_adjustment) {
        // 25 blocks at 450-second spacing give an exact H to H-24
        // timespan of 10800 seconds.
        auto blocks = BuildDGWChain(
            25,
            START_BITS,
            1'700'000'000,
            450);

        blocks.back().nTime += final_time_adjustment;

        CBlockHeader next_block;
        next_block.nTime =
            blocks.back().GetBlockTime() +
            consensus.nPowTargetSpacing;

        return GetNextWorkRequired(
            &blocks.back(),
            &next_block,
            consensus);
    };

    // 10799 seconds is below the upper bound and must not be clamped.
    BOOST_CHECK_EQUAL(
        calculate_next_work(-1),
        BELOW_CLAMP_BITS);

    // Exactly 10800 seconds is the upper-boundary value itself.
    BOOST_CHECK_EQUAL(
        calculate_next_work(0),
        CLAMPED_BITS);

    // 10801 seconds is above the upper bound and must clamp to 10800.
    BOOST_CHECK_EQUAL(
        calculate_next_work(1),
        CLAMPED_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_alternating_fast_slow_timestamps)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};
    constexpr uint32_t EXPECTED_BITS{0x1c133320U};

    auto blocks = BuildDGWChain(
        25,
        START_BITS,
        1'700'000'000,
        0);

    // Construct exactly 24 historical intervals alternating between
    // 60-second fast blocks and 300-second slow blocks.
    //
    // There are 12 of each:
    //
    //     12 * 60 + 12 * 300 = 4320 seconds
    //
    // This remains inside the 1200..10800 DGW clamp range, so with
    // identical historical targets the exact expected target is:
    //
    //     START_TARGET * 4320 / 3600
    //       = START_TARGET * 6 / 5
    //
    // whose canonical compact representation is 0x1c133320.
    for (int i = 1; i <= 24; ++i) {
        const int64_t interval =
            (i % 2 == 1) ? 60 : 300;

        blocks[i].nTime =
            blocks[i - 1].GetBlockTime() + interval;
    }

    CBlockHeader next_block;
    next_block.nTime =
        blocks.back().GetBlockTime() +
        consensus.nPowTargetSpacing;

    BOOST_CHECK_EQUAL(
        blocks.back().GetBlockTime() -
            blocks.front().GetBlockTime(),
        4320);

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(
            &blocks.back(),
            &next_block,
            consensus),
        EXPECTED_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_historical_averaging_recurrence)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t TARGET_A{0x1c0ffff0U};
    constexpr uint32_t TARGET_B{0x1c07fff8U};

    auto blocks = BuildDGWChain(
        25,
        TARGET_A,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    // Alternate two targets across the 24-block DGW window.
    // The newest block (height 24) uses TARGET_A.
    for (int i = 1; i <= 24; ++i) {
        blocks[i].nBits = (i % 2 == 0) ? TARGET_A : TARGET_B;
    }

    // Height 0 is the timestamp anchor immediately before the 24
    // averaged targets at heights 1..24. Set H - (H-24) to exactly
    // the locked 3600-second timespan so this vector isolates only
    // the established DGWv3 averaging recurrence.
    blocks[0].nTime =
        blocks.back().GetBlockTime() - consensus.nDGWTargetTimespan;

    CBlockHeader next_block;
    next_block.nTime =
        blocks.back().GetBlockTime() + consensus.nPowTargetSpacing;

    // This hard-coded result locks DGWv3's established recurrence:
    //
    //     avg = (previous_avg * count + target) / (count + 1)
    //
    // It intentionally differs from a conventional arithmetic mean.
    constexpr uint32_t EXPECTED_BITS{0x1c0c28e9U};

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(&blocks.back(), &next_block, consensus),
        EXPECTED_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_mixed_targets_nonuniform_timestamps)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    constexpr uint32_t TARGET_A{0x1c0ffff0U};
    constexpr uint32_t TARGET_B{0x1c07fff8U};
    constexpr uint32_t TARGET_C{0x1c03fffcU};

    // Independent reference for the exact established DGW recurrence
    // over the mixed 24-target history below at a 3600-second window.
    constexpr uint32_t EXPECTED_AVERAGED_BITS{0x1c09998fU};

    // Applying the independently constructed 4200-second history to the
    // same exact averaged target gives this canonical compact target.
    constexpr uint32_t EXPECTED_MIXED_BITS{0x1c0b3327U};

    auto blocks = BuildDGWChain(
        25,
        TARGET_A,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    // Heights 1..24 are the 24 DGW target samples. Use three distinct
    // target levels in a repeating deterministic pattern.
    for (int i = 1; i <= 24; ++i) {
        switch (i % 3) {
        case 0:
            blocks[i].nBits = TARGET_A;
            break;
        case 1:
            blocks[i].nBits = TARGET_B;
            break;
        default:
            blocks[i].nBits = TARGET_C;
            break;
        }
    }

    CBlockHeader next_block;
    next_block.nTime =
        blocks.back().GetBlockTime() +
        consensus.nPowTargetSpacing;

    // First isolate and lock the mixed-target averaging result with an
    // exact nominal 3600-second H..H-24 timestamp span.
    BOOST_CHECK_EQUAL(
        blocks.back().GetBlockTime() -
            blocks.front().GetBlockTime(),
        3600);

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(
            &blocks.back(),
            &next_block,
            consensus),
        EXPECTED_AVERAGED_BITS);

    // Now use a deliberately nonuniform four-interval pattern:
    //
    //     60 + 240 + 120 + 280 = 700 seconds
    //
    // repeated six times:
    //
    //     6 * 700 = 4200 seconds.
    //
    // This remains strictly inside the 1200..10800 clamp range.
    constexpr std::array<int64_t, 4> INTERVALS{
        60,
        240,
        120,
        280,
    };

    for (int i = 1; i <= 24; ++i) {
        blocks[i].nTime =
            blocks[i - 1].GetBlockTime() +
            INTERVALS[(i - 1) % INTERVALS.size()];
    }

    next_block.nTime =
        blocks.back().GetBlockTime() +
        consensus.nPowTargetSpacing;

    BOOST_CHECK_EQUAL(
        blocks.back().GetBlockTime() -
            blocks.front().GetBlockTime(),
        4200);

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(
            &blocks.back(),
            &next_block,
            consensus),
        EXPECTED_MIXED_BITS);
}

BOOST_AUTO_TEST_CASE(dgw_pow_limit_ceiling)
{
    const auto main_params =
        CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main_params->GetConsensus();

    // The permanent mainnet ceiling has a canonical compact representation.
    constexpr uint32_t POW_LIMIT_BITS{0x1f0fffffU};

    auto blocks = BuildDGWChain(
        25,
        POW_LIMIT_BITS,
        1'700'000'000,
        1000);

    CBlockHeader next_block;
    next_block.nTime = blocks.back().GetBlockTime() + 1000;

    // The 24,000-second historical span exceeds the 10,800-second
    // maximum. The 3x adjustment would make the target easier than
    // powLimit, so DGW must cap it back to powLimit.
    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(&blocks.back(), &next_block, consensus),
        POW_LIMIT_BITS);
}

// Independent Python arbitrary-precision reference vectors from mercatura_dgw.py.
// Synthetic indices exercise real mainnet DGW without performing nonce search.
BOOST_AUTO_TEST_CASE(dgw_permanent_mainnet_rolling_history)
{
    const auto main = CreateChainParams(*m_node.args, ChainType::MAIN);
    const auto& consensus = main->GetConsensus();
    const std::array<uint32_t, 50> expected{
        0x1f00ffffU,
        0x1f00ffffU,
        0x1f00f8e2U,
        0x1f00f13cU,
        0x1f00e951U,
        0x1f00e129U,
        0x1f00d8c8U,
        0x1f00d033U,
        0x1f00c772U,
        0x1f00be89U,
        0x1f00b580U,
        0x1f00ac5dU,
        0x1f00a328U,
        0x1f0099e9U,
        0x1f0090a7U,
        0x1f00876aU,
        0x1e7e3b4aU,
        0x1e752203U,
        0x1e6c270fU,
        0x1e6352e8U,
        0x1e5aae03U,
        0x1e5240c5U,
        0x1e4a1376U,
        0x1e422e39U,
        0x1e3a98f9U,
        0x1e335b61U,
        0x1e30882aU,
        0x1e338cfdU,
        0x1e362ae3U,
        0x1e38590dU,
        0x1e3a2343U,
        0x1e3b9585U,
        0x1e3cbbc7U,
        0x1e3da1f0U,
        0x1e3e53f6U,
        0x1e3edddcU,
        0x1e3f4bc2U,
        0x1e3fa9eaU,
        0x1e4004bcU,
        0x1e4068dfU,
        0x1e40e33bU,
        0x1e4180fdU,
        0x1e424fb4U,
        0x1e435d55U,
        0x1e44b84cU,
        0x1e466f8fU,
        0x1e4892b7U,
        0x1e4b3217U,
        0x1e4e5edaU,
        0x1e522b23U,
    };
    auto blocks = BuildDGWChain(75, main->GenesisBlock().nBits, main->GenesisBlock().nTime, 150);
    for (size_t height = 25; height < blocks.size(); ++height) {
        const int spacing = height == 25 ? 150 : height <= 50 ? 50 :
                                                                200;
        blocks[height].nTime = blocks[height - 1].nTime + spacing;
        CBlockHeader next;
        next.nTime = blocks[height].nTime;
        const auto bits = GetNextWorkRequired(&blocks[height - 1], &next, consensus);
        BOOST_CHECK_EQUAL(bits, expected[height - 25]);
        blocks[height].nBits = bits;
    }
    BOOST_CHECK(blocks[49].nBits < blocks[25].nBits);
    BOOST_CHECK(blocks[74].nBits > blocks[50].nBits);
}

BOOST_AUTO_TEST_CASE(dgw_scaling_avoids_uint256_overflow)
{
    const auto main = CreateChainParams(*m_node.args, ChainType::MAIN);
    auto synthetic = main->GetConsensus();
    // Test-only arithmetic ceiling: production mainnet parameters stay intact.
    synthetic.powLimit = uint256{"ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};
    auto blocks = BuildDGWChain(25, 0x2100ffffU, 1'700'000'000, 450);
    CBlockHeader next;
    next.nTime = blocks.back().nTime + 450;
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&blocks.back(), &next, synthetic), 0x2100ffffU);
    blocks.back().nTime = blocks.front().nTime + 1200;
    BOOST_CHECK_EQUAL(GetNextWorkRequired(&blocks.back(), &next, synthetic), 0x20555500U);
}

BOOST_AUTO_TEST_CASE(min_difficulty_delay_rule)
{
    const auto test_params =
        CreateChainParams(*m_node.args, ChainType::TESTNET);
    auto consensus = test_params->GetConsensus();

    // Mercatura public testnet enables the delayed minimum-difficulty
    // exception for recovery when early public-testnet hashpower is sparse.
    BOOST_CHECK(consensus.fPowAllowMinDifficultyBlocks);
    BOOST_CHECK_EQUAL(consensus.nMinDifficultyDGWFixHeight, -1);

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    auto blocks = BuildDGWChain(
        25,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    CBlockHeader exactly_two_spacings;
    exactly_two_spacings.nTime =
        blocks.back().GetBlockTime() +
        consensus.nPowTargetSpacing * 2;

    // Exactly 300 seconds does not trigger the exception because the
    // consensus rule uses a strict greater-than comparison.
    constexpr uint32_t NORMAL_DGW_BITS{START_BITS};

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(
            &blocks.back(),
            &exactly_two_spacings,
            consensus),
        NORMAL_DGW_BITS);

    CBlockHeader delayed;
    delayed.nTime =
        blocks.back().GetBlockTime() +
        consensus.nPowTargetSpacing * 2 + 1;

    const uint32_t pow_limit_bits =
        UintToArith256(consensus.powLimit).GetCompact();

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(&blocks.back(), &delayed, consensus),
        pow_limit_bits);
}

BOOST_AUTO_TEST_CASE(min_difficulty_timeout_removal_activation)
{
    const auto test_params =
        CreateChainParams(*m_node.args, ChainType::TESTNET);
    const auto& consensus = test_params->GetConsensus();

    BOOST_REQUIRE(consensus.fPowAllowMinDifficultyBlocks);
    BOOST_REQUIRE_EQUAL(consensus.nMinDifficultyDisableHeight, 500);
    BOOST_REQUIRE_EQUAL(consensus.nMinDifficultyDGWFixHeight, -1);

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    const uint32_t pow_limit_bits =
        UintToArith256(consensus.powLimit).GetCompact();

    const auto next_bits = [&](int candidate_height, int64_t delay) {
        auto blocks = BuildDGWChain(
            25, START_BITS, 1'700'000'000,
            consensus.nPowTargetSpacing);

        const int offset =
            candidate_height - (blocks.back().nHeight + 1);

        for (auto& block : blocks) {
            block.nHeight += offset;
        }

        CBlockHeader candidate;
        candidate.nTime = blocks.back().GetBlockTime() + delay;

        return GetNextWorkRequired(
            &blocks.back(), &candidate, consensus);
    };

    // Height 499: exactly 300 seconds uses normal DGW.
    BOOST_CHECK_EQUAL(next_bits(499, 300), START_BITS);

    // Height 499: 301 seconds still triggers minimum difficulty.
    BOOST_CHECK_EQUAL(next_bits(499, 301), pow_limit_bits);

    // Height 500: the timeout exception is permanently disabled.
    BOOST_CHECK_EQUAL(next_bits(500, 301), START_BITS);

    // Height 501: ordinary DGW behavior continues.
    BOOST_CHECK_EQUAL(next_bits(501, 301), START_BITS);
}

BOOST_AUTO_TEST_CASE(min_difficulty_block_does_not_poison_dgw_history)
{
    const auto test_params =
        CreateChainParams(*m_node.args, ChainType::TESTNET);
    auto consensus = test_params->GetConsensus();

    BOOST_REQUIRE(consensus.fPowAllowMinDifficultyBlocks);

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    const uint32_t pow_limit_bits =
        UintToArith256(consensus.powLimit).GetCompact();

    auto contaminated = BuildDGWChain(
        26,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    auto reference = BuildDGWChain(
        26,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    const int64_t delayed_time =
        contaminated[24].GetBlockTime() +
        consensus.nPowTargetSpacing * 2 + 1;

    contaminated[25].nTime = delayed_time;
    contaminated[25].nBits = pow_limit_bits;

    reference[25].nTime = delayed_time;
    reference[25].nBits = START_BITS;

    CBlockHeader next_block;
    next_block.nTime =
        delayed_time + consensus.nPowTargetSpacing;

    const uint32_t legacy_contaminated_next =
        GetNextWorkRequired(
            &contaminated.back(),
            &next_block,
            consensus);

    const uint32_t reference_next =
        GetNextWorkRequired(
            &reference.back(),
            &next_block,
            consensus);

    // Before activation, preserve the exact historical public-testnet
    // consensus behavior.
    BOOST_CHECK(legacy_contaminated_next != reference_next);

    const int candidate_height{
        contaminated.back().nHeight + 1};

    consensus.nMinDifficultyDGWFixHeight =
        candidate_height;

    const uint32_t fixed_contaminated_next =
        GetNextWorkRequired(
            &contaminated.back(),
            &next_block,
            consensus);

    // At activation, the delayed block's real timestamp still contributes to
    // the DGW timespan, but its exceptional powLimit target no longer poisons
    // the target average.
    BOOST_CHECK_EQUAL(fixed_contaminated_next, reference_next);
}
BOOST_AUTO_TEST_CASE(min_difficulty_dgw_fix_activation_boundary)
{
    const auto test_params =
        CreateChainParams(*m_node.args, ChainType::TESTNET);
    auto consensus = test_params->GetConsensus();

    BOOST_REQUIRE(consensus.fPowAllowMinDifficultyBlocks);
    BOOST_REQUIRE_EQUAL(consensus.nMinDifficultyDGWFixHeight, -1);

    // Exercise the historical DGW correction in isolation.
    // It is no longer scheduled for public testnet activation.
    consensus.nMinDifficultyDGWFixHeight = 1000;

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    const uint32_t pow_limit_bits =
        UintToArith256(consensus.powLimit).GetCompact();

    // Candidate height 999: the historical behavior must remain unchanged.
    auto contaminated_pre = BuildDGWChain(
        26,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    auto reference_pre = BuildDGWChain(
        26,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    for (auto& block : contaminated_pre) {
        block.nHeight += 973;
    }

    for (auto& block : reference_pre) {
        block.nHeight += 973;
    }

    BOOST_REQUIRE_EQUAL(contaminated_pre.back().nHeight, 998);

    const int64_t delayed_pre =
        contaminated_pre[24].GetBlockTime() +
        consensus.nPowTargetSpacing * 2 + 1;

    contaminated_pre[25].nTime = delayed_pre;
    contaminated_pre[25].nBits = pow_limit_bits;

    reference_pre[25].nTime = delayed_pre;
    reference_pre[25].nBits = START_BITS;

    CBlockHeader candidate_999;
    candidate_999.nTime =
        delayed_pre + consensus.nPowTargetSpacing;

    const uint32_t contaminated_999 =
        GetNextWorkRequired(
            &contaminated_pre.back(),
            &candidate_999,
            consensus);

    const uint32_t reference_999 =
        GetNextWorkRequired(
            &reference_pre.back(),
            &candidate_999,
            consensus);

    BOOST_CHECK(contaminated_999 != reference_999);

    // Candidate height 1000: the corrected rule becomes active.
    auto contaminated_post = BuildDGWChain(
        26,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    auto reference_post = BuildDGWChain(
        26,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    for (auto& block : contaminated_post) {
        block.nHeight += 974;
    }

    for (auto& block : reference_post) {
        block.nHeight += 974;
    }

    BOOST_REQUIRE_EQUAL(contaminated_post.back().nHeight, 999);

    const int64_t delayed_post =
        contaminated_post[24].GetBlockTime() +
        consensus.nPowTargetSpacing * 2 + 1;

    contaminated_post[25].nTime = delayed_post;
    contaminated_post[25].nBits = pow_limit_bits;

    reference_post[25].nTime = delayed_post;
    reference_post[25].nBits = START_BITS;

    CBlockHeader candidate_1000;
    candidate_1000.nTime =
        delayed_post + consensus.nPowTargetSpacing;

    const uint32_t contaminated_1000 =
        GetNextWorkRequired(
            &contaminated_post.back(),
            &candidate_1000,
            consensus);

    const uint32_t reference_1000 =
        GetNextWorkRequired(
            &reference_post.back(),
            &candidate_1000,
            consensus);

    BOOST_CHECK_EQUAL(contaminated_1000, reference_1000);
}

BOOST_AUTO_TEST_CASE(min_difficulty_dgw_fix_preserves_nondelayed_powlimit)
{
    const auto test_params =
        CreateChainParams(*m_node.args, ChainType::TESTNET);
    auto consensus = test_params->GetConsensus();

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    const uint32_t pow_limit_bits =
        UintToArith256(consensus.powLimit).GetCompact();

    auto blocks = BuildDGWChain(
        26,
        START_BITS,
        1'700'000'000,
        consensus.nPowTargetSpacing);

    // A powLimit target that did not result from the >2-spacing delay rule
    // must remain ordinary DGW history and must not be normalized away.
    blocks[25].nBits = pow_limit_bits;

    CBlockHeader next_block;
    next_block.nTime =
        blocks.back().GetBlockTime() +
        consensus.nPowTargetSpacing;

    consensus.nMinDifficultyDGWFixHeight =
        blocks.back().nHeight + 1;

    const uint32_t fixed_result =
        GetNextWorkRequired(
            &blocks.back(),
            &next_block,
            consensus);

    consensus.nMinDifficultyDGWFixHeight =
        blocks.back().nHeight + 2;

    const uint32_t legacy_result =
        GetNextWorkRequired(
            &blocks.back(),
            &next_block,
            consensus);

    BOOST_CHECK_EQUAL(fixed_result, legacy_result);
}

BOOST_AUTO_TEST_CASE(min_difficulty_timeout_removal_preserves_history)
{
    const auto test_params =
        CreateChainParams(*m_node.args, ChainType::TESTNET);
    const auto& consensus = test_params->GetConsensus();

    BOOST_REQUIRE_EQUAL(consensus.nMinDifficultyDisableHeight, 500);
    BOOST_REQUIRE_EQUAL(consensus.nMinDifficultyDGWFixHeight, -1);

    constexpr uint32_t START_BITS{0x1c0ffff0U};

    const uint32_t pow_limit_bits =
        UintToArith256(consensus.powLimit).GetCompact();

    auto contaminated = BuildDGWChain(
        26, START_BITS, 1'700'000'000,
        consensus.nPowTargetSpacing);

    auto reference = BuildDGWChain(
        26, START_BITS, 1'700'000'000,
        consensus.nPowTargetSpacing);

    for (auto& block : contaminated) {
        block.nHeight += 474;
    }
    for (auto& block : reference) {
        block.nHeight += 474;
    }

    BOOST_REQUIRE_EQUAL(contaminated.back().nHeight, 499);

    const int64_t delayed_time =
        contaminated[24].GetBlockTime() +
        consensus.nPowTargetSpacing * 2 + 1;

    contaminated[25].nTime = delayed_time;
    contaminated[25].nBits = pow_limit_bits;

    reference[25].nTime = delayed_time;
    reference[25].nBits = START_BITS;

    CBlockHeader candidate;
    candidate.nTime = delayed_time + 301;

    const uint32_t contaminated_result =
        GetNextWorkRequired(
            &contaminated.back(), &candidate, consensus);

    const uint32_t reference_result =
        GetNextWorkRequired(
            &reference.back(), &candidate, consensus);

    // Historical minimum-difficulty targets remain in DGW history.
    BOOST_CHECK(contaminated_result != reference_result);

    // The removed timeout must not override DGW at height 500.
    BOOST_CHECK(contaminated_result != pow_limit_bits);
}

BOOST_AUTO_TEST_CASE(regtest_no_retarget)
{
    const auto regtest_params =
        CreateChainParams(*m_node.args, ChainType::REGTEST);
    const auto& consensus = regtest_params->GetConsensus();

    constexpr uint32_t START_BITS{0x2070ffffU};

    auto blocks = BuildDGWChain(
        30,
        START_BITS,
        1'700'000'000,
        1);

    CBlockHeader next_block;
    next_block.nTime = blocks.back().GetBlockTime() + 100000;

    BOOST_CHECK(consensus.fPowNoRetargeting);

    BOOST_CHECK_EQUAL(
        GetNextWorkRequired(&blocks.back(), &next_block, consensus),
        START_BITS);
}

BOOST_AUTO_TEST_CASE(mercahash_v1_pow_bridge)
{
    // Construct a canonical CBlockHeader from the permanent incremental
    // 80-byte MercaHash-v1 input vector.
    std::array<unsigned char, mercahash::HEADER_SIZE> raw_header{};

    for (std::size_t i = 0; i < raw_header.size(); ++i) {
        raw_header[i] =
            static_cast<unsigned char>(i);
    }

    CBlockHeader header;

    SpanReader reader{
        std::span<const unsigned char>{
            raw_header.data(),
            raw_header.size()}};

    reader >> header;

    BOOST_CHECK(reader.empty());

    // Serializing the reconstructed header must reproduce exactly the same
    // canonical 80 bytes.
    std::vector<unsigned char> serialized_header;

    VectorWriter{
        serialized_header,
        0,
        header,
    };

    BOOST_REQUIRE_EQUAL(
        serialized_header.size(),
        mercahash::HEADER_SIZE);

    BOOST_CHECK_EQUAL_COLLECTIONS(
        serialized_header.begin(),
        serialized_header.end(),
        raw_header.begin(),
        raw_header.end());

    std::vector<unsigned char> scratchpad(
        mercahash::SCRATCHPAD_BYTES);

    const uint256 pow_hash =
        GetPoWHash(
            header,
            scratchpad);

    const std::vector<unsigned char> expected =
        ParseHex(
            "2321712af21502878986c0c4f21d79e1"
            "7e2281619e3958f11e3c634c9f17f7d8");

    BOOST_REQUIRE_EQUAL(
        expected.size(),
        uint256::size());

    // uint256 stores the raw MercaHash bytes exactly as produced.
    BOOST_CHECK_EQUAL_COLLECTIONS(
        pow_hash.begin(),
        pow_hash.end(),
        expected.begin(),
        expected.end());

    // Block identity remains the separate SHA256d GetHash() path.
    BOOST_CHECK(pow_hash != header.GetHash());

    // The reusable production context must produce the identical
    // MercaHash-v1 result without reallocating its scratchpad per hash.
    PoWHashContext context;

    const uint256 context_hash =
        context.GetHash(header);

    BOOST_CHECK_EQUAL_COLLECTIONS(
        context_hash.begin(),
        context_hash.end(),
        expected.begin(),
        expected.end());

    BOOST_CHECK(context_hash == pow_hash);

    // Reusing the same context must remain deterministic.
    const uint256 repeated_context_hash =
        context.GetHash(header);

    BOOST_CHECK(repeated_context_hash == context_hash);
}

BOOST_AUTO_TEST_CASE(mercahash_development_genesis_miner)
{
    static constexpr uint32_t DEV_BITS{0x207fffffU};

    constexpr uint256 dev_pow_limit{
        "7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"};

    const auto mine_genesis =
        [&](ChainType chain_type, const char* network_name) {
            const auto params{
                CreateChainParams(
                    *m_node.args,
                    chain_type)};

            CBlock genesis{
                params->GenesisBlock()};

            Consensus::Params dev_consensus{
                params->GetConsensus()};

            dev_consensus.powLimit =
                dev_pow_limit;

            genesis.nBits = DEV_BITS;
            genesis.nNonce = 0;

            PoWHashContext pow_context;

            while (!CheckProofOfWork(
                genesis,
                dev_consensus,
                pow_context,
                /*candidate_height=*/0)) {
                ++genesis.nNonce;
            }

            const uint256 pow_hash{
                pow_context.GetHash(genesis, GetPoWVersion(params->GetConsensus(), 0))};

            BOOST_TEST_MESSAGE(
                "========================================");

            BOOST_TEST_MESSAGE(
                network_name
                << " development genesis");

            BOOST_TEST_MESSAGE(
                "nTime: "
                << genesis.nTime);

            BOOST_TEST_MESSAGE(
                "nBits: "
                << strprintf("%08x", genesis.nBits));

            BOOST_TEST_MESSAGE(
                "nNonce: "
                << genesis.nNonce);

            BOOST_TEST_MESSAGE(
                "block id: "
                << genesis.GetHash().GetHex());

            BOOST_TEST_MESSAGE(
                "MercaHash: "
                << pow_hash.GetHex());

            BOOST_TEST_MESSAGE(
                "merkle root: "
                << genesis.hashMerkleRoot.GetHex());

            BOOST_REQUIRE(
                CheckProofOfWorkImpl(
                    pow_hash,
                    genesis.nBits,
                    dev_consensus));
        };

    mine_genesis(
        ChainType::MAIN,
        "mainnet");

    mine_genesis(
        ChainType::TESTNET,
        "testnet");

    mine_genesis(
        ChainType::TESTNET4,
        "testnet4");

    mine_genesis(
        ChainType::SIGNET,
        "signet");
}

BOOST_AUTO_TEST_CASE(mercahash_genesis_pow)
{
    const auto check_genesis =
        [&](ChainType chain_type, const char* network_name) {
            const auto params{
                CreateChainParams(
                    *m_node.args,
                    chain_type)};

            const CBlock& genesis{
                params->GenesisBlock()};

            PoWHashContext pow_context;

            const uint256 pow_hash{
                pow_context.GetHash(genesis, GetPoWVersion(params->GetConsensus(), 0))};

            const bool valid{
                CheckProofOfWorkImpl(
                    pow_hash,
                    genesis.nBits,
                    params->GetConsensus())};

            BOOST_TEST_MESSAGE(
                network_name
                << " genesis block id: "
                << genesis.GetHash().GetHex());

            BOOST_TEST_MESSAGE(
                network_name
                << " genesis MercaHash: "
                << pow_hash.GetHex());

            BOOST_TEST_MESSAGE(
                network_name
                << " genesis nNonce: "
                << genesis.nNonce);

            BOOST_TEST_MESSAGE(
                network_name
                << " genesis nBits: "
                << strprintf("%08x", genesis.nBits));

            BOOST_TEST_MESSAGE(
                network_name
                << " MercaHash PoW valid: "
                << (valid ? "YES" : "NO"));

            BOOST_CHECK_MESSAGE(
                valid,
                network_name
                    << " genesis does not satisfy its selected MercaHash version");
        };

    check_genesis(
        ChainType::MAIN,
        "mainnet");

    check_genesis(
        ChainType::TESTNET,
        "testnet");

    check_genesis(
        ChainType::TESTNET4,
        "testnet4");

    check_genesis(
        ChainType::SIGNET,
        "signet");

    check_genesis(
        ChainType::REGTEST,
        "regtest");
}

BOOST_AUTO_TEST_CASE(mercahash_genesis_vectors)
{
    struct GenesisVector {
        ChainType chain_type;
        const char* network_name;
        uint32_t time;
        uint32_t nonce;
        uint32_t bits;
        int32_t version;
        uint256 block_id;
        uint256 merkle_root;
        uint256 pow_hash;
    };

    const std::array<GenesisVector, 4> vectors{{
        {
            ChainType::MAIN,
            "main",
            1796101200U,
            26616U,
            0x1f00ffffU,
            1,
            uint256{"e10822155d7901d42232ed8a75eff88ab6016a8aac7805d6fa9012ccb952f3e3"},
            uint256{"b0c99eda385fbc3314f2e877cb2a563ad9d22d6dd18f80fac9653c2f65a8caa6"},
            uint256{"00006ee96f02120302d8bd2adc28827f09a27fe15c873e9aae5ea3e3be64748c"},
        },
        {
            ChainType::TESTNET,
            "testnet",
            1791352800U,
            57U,
            0x1f19bda3U,
            1,
            uint256{"b3fc707c9a89dc45d1cf6a837284b22ad2b6fd41b99af601079db9dcbeff6920"},
            uint256{"972c60904ed9f8acb6d426befd54796d2c925ced977692a749a8350928dd47bc"},
            uint256{"0016f84bc09e3d3d2adb8b233789a9696fcde50dfa692da107328284903d7054"},
        },
        {
            ChainType::SIGNET,
            "signet",
            1788566400U,
            1U,
            0x207fffffU,
            1,
            uint256{"eebe2b23469b0d91056cc9240387ba7ee601ce138160da3c508142e039e1f36b"},
            uint256{"b750c920894b9f96090f1d5de2ccfe46a1a0745ad19d46633956c4192d156cca"},
            uint256{"48039c73237474db04057290c45c574840f8561aa19e4c4e13418f9a6b9dbcc6"},
        },
        {
            ChainType::REGTEST,
            "regtest",
            1788566400U,
            1U,
            0x207fffffU,
            1,
            uint256{"8e2308efb3a16b126e69444329cc0ed81bea0596e99db1032ccd750e7028f685"},
            uint256{"f72f87b6fde6ba17583954c5c0ffec58909e4f49752ea7f125e4ecaf488ab83c"},
            uint256{"5529a31aab49396a10b4a925d923b32241d330728e5cff33d39cbc6301769d11"},
        },
    }};

    for (const auto& vector : vectors) {
        const auto params{
            CreateChainParams(*m_node.args, vector.chain_type)};

        const CBlock& genesis{
            params->GenesisBlock()};

        BOOST_TEST_CONTEXT(vector.network_name) {
            BOOST_CHECK_EQUAL(genesis.nTime, vector.time);
            BOOST_CHECK_EQUAL(genesis.nNonce, vector.nonce);
            BOOST_CHECK_EQUAL(genesis.nBits, vector.bits);
            BOOST_CHECK_EQUAL(genesis.nVersion, vector.version);
            BOOST_CHECK(genesis.hashPrevBlock.IsNull());

            BOOST_CHECK_EQUAL(genesis.GetHash(), vector.block_id);
            BOOST_CHECK_EQUAL(genesis.hashMerkleRoot, vector.merkle_root);

            PoWHashContext pow_context;
            const uint256 pow_hash{
                pow_context.GetHash(genesis, GetPoWVersion(params->GetConsensus(), 0))};

            BOOST_CHECK_EQUAL(pow_hash, vector.pow_hash);

            BOOST_CHECK(
                CheckProofOfWork(
                    genesis,
                    params->GetConsensus(),
                    pow_context,
                    /*candidate_height=*/0));

            BOOST_REQUIRE_EQUAL(genesis.vtx.size(), 1U);

            const CTransaction& coinbase{
                *genesis.vtx.front()};

            BOOST_CHECK(coinbase.IsCoinBase());
            BOOST_REQUIRE_EQUAL(coinbase.vout.size(), 1U);

            const CTxOut& output{
                coinbase.vout.front()};

            BOOST_CHECK_EQUAL(output.nValue, 50 * COIN);
            BOOST_CHECK(output.scriptPubKey.IsUnspendable());
            BOOST_REQUIRE(!output.scriptPubKey.empty());
            BOOST_CHECK_EQUAL(output.scriptPubKey[0], OP_RETURN);
        }
    }
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_negative_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    nBits = UintToArith256(consensus.powLimit).GetCompact(true);
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_overflow_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits{~0x00800000U};
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_too_easy_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 nBits_arith = UintToArith256(consensus.powLimit);
    nBits_arith *= 2;
    nBits = nBits_arith.GetCompact();
    hash = uint256{1};
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_biger_hash_than_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith = UintToArith256(consensus.powLimit);
    nBits = hash_arith.GetCompact();
    hash_arith *= 2; // hash > nBits
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_target_boundary)
{
    const auto consensus =
        CreateChainParams(*m_node.args, ChainType::REGTEST)->GetConsensus();

    const unsigned int nBits =
        UintToArith256(consensus.powLimit).GetCompact();

    arith_uint256 target;
    target.SetCompact(nBits);

    // Exact target is valid.
    BOOST_CHECK(
        CheckProofOfWork(
            ArithToUint256(target),
            nBits,
            consensus));

    // One above the exact target is invalid.
    arith_uint256 above_target = target;
    above_target += 1;

    BOOST_CHECK(
        !CheckProofOfWork(
            ArithToUint256(above_target),
            nBits,
            consensus));
}

BOOST_AUTO_TEST_CASE(CheckProofOfWork_test_zero_target)
{
    const auto consensus = CreateChainParams(*m_node.args, ChainType::MAIN)->GetConsensus();
    uint256 hash;
    unsigned int nBits;
    arith_uint256 hash_arith{0};
    nBits = hash_arith.GetCompact();
    hash = ArithToUint256(hash_arith);
    BOOST_CHECK(!CheckProofOfWork(hash, nBits, consensus));
}

BOOST_AUTO_TEST_CASE(GetBlockProofEquivalentTime_test)
{
    const auto chainParams = CreateChainParams(*m_node.args, ChainType::MAIN);
    std::vector<CBlockIndex> blocks(10000);
    for (int i = 0; i < 10000; i++) {
        blocks[i].pprev = i ? &blocks[i - 1] : nullptr;
        blocks[i].nHeight = i;
        blocks[i].nTime = 1269211443 + i * chainParams->GetConsensus().nPowTargetSpacing;
        blocks[i].nBits = 0x207fffff; /* target 0x7fffff000... */
        blocks[i].nChainWork = i ? blocks[i - 1].nChainWork + GetBlockProof(blocks[i - 1]) : arith_uint256(0);
    }

    for (int j = 0; j < 1000; j++) {
        CBlockIndex *p1 = &blocks[m_rng.randrange(10000)];
        CBlockIndex *p2 = &blocks[m_rng.randrange(10000)];
        CBlockIndex *p3 = &blocks[m_rng.randrange(10000)];

        int64_t tdiff = GetBlockProofEquivalentTime(*p1, *p2, *p3, chainParams->GetConsensus());
        BOOST_CHECK_EQUAL(tdiff, p1->GetBlockTime() - p2->GetBlockTime());
    }
}

void sanity_check_chainparams(const ArgsManager& args, ChainType chain_type)
{
    const auto chainParams = CreateChainParams(args, chain_type);
    const auto consensus = chainParams->GetConsensus();

    // hash genesis is correct
    BOOST_CHECK_EQUAL(consensus.hashGenesisBlock, chainParams->GenesisBlock().GetHash());

    // DGW's nominal window must exactly match its configured block spacing.
    BOOST_CHECK_EQUAL(
        consensus.nDGWTargetTimespan,
        consensus.nDGWPastBlocks * consensus.nPowTargetSpacing);

    // genesis nBits is positive, doesn't overflow and is lower than powLimit
    arith_uint256 pow_compact;
    bool neg, over;
    pow_compact.SetCompact(chainParams->GenesisBlock().nBits, &neg, &over);
    BOOST_CHECK(!neg && pow_compact != 0);
    BOOST_CHECK(!over);
    BOOST_CHECK(UintToArith256(consensus.powLimit) >= pow_compact);

    // DGW uses overflow-safe quotient/remainder scaling, so powLimit is not
    // artificially constrained by a target * timespan intermediate value.
    // Still verify that all retarget timing constants are internally valid.
    if (!consensus.fPowNoRetargeting) {
        BOOST_CHECK(consensus.nDGWTargetTimespan > 0);
        BOOST_CHECK(consensus.nDGWMinTimespan > 0);
        BOOST_CHECK(
            consensus.nDGWMaxTimespan >=
            consensus.nDGWMinTimespan);
    }
}

BOOST_AUTO_TEST_CASE(ChainParams_MAIN_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::MAIN);
}

BOOST_AUTO_TEST_CASE(ChainParams_REGTEST_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::REGTEST);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::TESTNET);
}

BOOST_AUTO_TEST_CASE(ChainParams_TESTNET4_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::TESTNET4);
}

BOOST_AUTO_TEST_CASE(ChainParams_SIGNET_sanity)
{
    sanity_check_chainparams(*m_node.args, ChainType::SIGNET);
}

BOOST_AUTO_TEST_SUITE_END()
