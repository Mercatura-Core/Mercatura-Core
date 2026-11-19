// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <pow.h>

#include <arith_uint256.h>
#include <chain.h>
#include <crypto/mercahash.h>
#include <primitives/block.h>
#include <streams.h>
#include <uint256.h>
#include <util/check.h>

#include <array>
#include <cassert>
#include <limits>
#include <stdexcept>
#include <vector>

static bool IsDelayedMinDifficultyBlock(
    const CBlockIndex* pindex,
    const Consensus::Params& params,
    unsigned int pow_limit_bits)
{
    return params.fPowAllowMinDifficultyBlocks &&
        pindex != nullptr &&
        pindex->pprev != nullptr &&
        pindex->nBits == pow_limit_bits &&
        pindex->GetBlockTime() >
            pindex->pprev->GetBlockTime() +
                params.nPowTargetSpacing * 2;
}

static unsigned int DarkGravityWave(const CBlockIndex* pindexLast, const Consensus::Params& params)
{
    assert(pindexLast != nullptr);
    assert(params.nDGWPastBlocks > 0);
    assert(params.nDGWTargetTimespan > 0);
    assert(params.nDGWMinTimespan > 0);
    assert(params.nDGWMaxTimespan >= params.nDGWMinTimespan);

    const arith_uint256 bnPowLimit = UintToArith256(params.powLimit);
    const unsigned int nProofOfWorkLimit = bnPowLimit.GetCompact();

    const bool normalize_min_difficulty_history{
        params.nMinDifficultyDGWFixHeight >= 0 &&
        pindexLast->nHeight + 1 >= params.nMinDifficultyDGWFixHeight};

    // Keep the launch difficulty unchanged until a complete DGW window exists.
    // With a 24-block window, DGW first calculates the target for block 25.
    if (pindexLast->nHeight < params.nDGWPastBlocks) {
        return pindexLast->nBits;
    }

    const CBlockIndex* pindex = pindexLast;
    arith_uint256 bnPastTargetAvg;

    // Preserve the established DGWv3 averaging recurrence exactly.
    for (int64_t nCountBlocks = 1; nCountBlocks <= params.nDGWPastBlocks; ++nCountBlocks) {
        const CBlockIndex* pindexTarget{pindex};

        if (normalize_min_difficulty_history) {
            // A delayed minimum-difficulty block already contributes its real
            // long interval to DGW's elapsed-time calculation. Do not also
            // inject the exceptional powLimit target into the target average.
            //
            // Instead, carry forward the most recent preceding target that was
            // not itself a delayed minimum-difficulty exception.
            while (IsDelayedMinDifficultyBlock(
                pindexTarget,
                params,
                nProofOfWorkLimit)) {
                assert(pindexTarget->pprev);
                pindexTarget = pindexTarget->pprev;
            }
        }

        arith_uint256 bnTarget;
        bnTarget.SetCompact(pindexTarget->nBits);

        if (nCountBlocks == 1) {
            bnPastTargetAvg = bnTarget;
        } else {
            // Preserve the established DGW averaging recurrence exactly:
            //
            //   floor((average * n + target) / (n + 1))
            //
            // without forming the potentially overflowing average * n
            // intermediate.
            //
            // If target >= average:
            //
            //   result = average
            //          + floor((target - average) / (n + 1))
            //
            // If target < average:
            //
            //   result = average
            //          - ceil((average - target) / (n + 1))
            //
            // Both forms stay within the original target range and therefore
            // avoid 256-bit multiplication overflow.
            const uint32_t divisor{
                static_cast<uint32_t>(nCountBlocks + 1)};

            if (bnTarget >= bnPastTargetAvg) {
                arith_uint256 delta{
                    bnTarget - bnPastTargetAvg};

                delta /= divisor;
                bnPastTargetAvg += delta;
            } else {
                arith_uint256 delta{
                    bnPastTargetAvg - bnTarget};

                arith_uint256 quotient{delta};
                quotient /= divisor;

                arith_uint256 remainder_base{quotient};
                remainder_base *= divisor;

                const arith_uint256 remainder{
                    delta - remainder_base};

                if (remainder != 0) {
                    quotient += 1;
                }

                bnPastTargetAvg -= quotient;
            }
        }

        if (nCountBlocks != params.nDGWPastBlocks) {
            assert(pindex->pprev);
            pindex = pindex->pprev;
        }
    }

    // The 24 averaged difficulty targets are heights H through H-23.
    // Measure elapsed time from H back to the block immediately before
    // that target window, H-24, so the timespan contains 24 complete
    // block intervals rather than only 23.
    assert(pindex->pprev);

    const CBlockIndex* const pindexTimeStart{
        pindex->pprev};

    int64_t nActualTimespan =
        pindexLast->GetBlockTime() -
        pindexTimeStart->GetBlockTime();

    if (nActualTimespan < params.nDGWMinTimespan) {
        nActualTimespan = params.nDGWMinTimespan;
    }
    if (nActualTimespan > params.nDGWMaxTimespan) {
        nActualTimespan = params.nDGWMaxTimespan;
    }

    // Calculate:
    //
    //     floor(bnPastTargetAvg * nActualTimespan /
    //           params.nDGWTargetTimespan)
    //
    // without overflowing the fixed-width 256-bit arithmetic.
    //
    // Decompose:
    //
    //     target = quotient * target_timespan + remainder
    //
    // so the exact scaled result becomes:
    //
    //     quotient * actual_timespan
    //       + floor(remainder * actual_timespan / target_timespan)
    //
    // The remainder term is always small. Before multiplying the quotient,
    // compare against powLimit / actual_timespan so a result that would
    // exceed the consensus ceiling saturates without overflowing.
    const uint32_t target_timespan{
        static_cast<uint32_t>(params.nDGWTargetTimespan)};
    const uint32_t actual_timespan{
        static_cast<uint32_t>(nActualTimespan)};

    arith_uint256 quotient{bnPastTargetAvg};
    quotient /= target_timespan;

    arith_uint256 remainder_base{quotient};
    remainder_base *= target_timespan;

    arith_uint256 remainder{
        bnPastTargetAvg - remainder_base};

    arith_uint256 tail{remainder};
    tail *= actual_timespan;
    tail /= target_timespan;

    arith_uint256 quotient_limit{bnPowLimit};
    quotient_limit /= actual_timespan;

    if (quotient > quotient_limit) {
        return bnPowLimit.GetCompact();
    }

    quotient *= actual_timespan;

    if (tail > bnPowLimit - quotient) {
        return bnPowLimit.GetCompact();
    }

    arith_uint256 bnNew{quotient + tail};

    if (bnNew > bnPowLimit) {
        bnNew = bnPowLimit;
    }

    return bnNew.GetCompact();
}

unsigned int GetNextWorkRequired(const CBlockIndex* pindexLast, const CBlockHeader *pblock, const Consensus::Params& params)
{
    assert(pindexLast != nullptr);

    // Regtest and other no-retarget test configurations retain their current
    // difficulty so local block generation remains fast and predictable.
    if (params.fPowNoRetargeting) {
        return pindexLast->nBits;
    }

    const unsigned int nProofOfWorkLimit =
        UintToArith256(params.powLimit).GetCompact();

    // Preserve the historical delayed minimum-difficulty exception
    // until its scheduled removal height.
    const bool min_difficulty_disabled{
        params.nMinDifficultyDisableHeight >= 0 &&
        pindexLast->nHeight + 1 >= params.nMinDifficultyDisableHeight};

    if (params.fPowAllowMinDifficultyBlocks &&
        !min_difficulty_disabled &&
        pblock != nullptr &&
        pblock->GetBlockTime() >
            pindexLast->GetBlockTime() + params.nPowTargetSpacing * 2) {
        return nProofOfWorkLimit;
    }

    return DarkGravityWave(pindexLast, params);
}

uint256 GetPoWHash(
    const CBlockHeader& header,
    std::span<unsigned char> scratchpad,
    mercahash::Version version)
{
    if (scratchpad.size() != mercahash::ScratchpadBytes(version)) throw std::invalid_argument{"Wrong PoW scratchpad size"};
    std::vector<unsigned char> serialized_header;
    serialized_header.reserve(mercahash::HEADER_SIZE);

    VectorWriter{
        serialized_header,
        0,
        header,
    };

    assert(
        serialized_header.size() ==
        mercahash::HEADER_SIZE);

    std::array<unsigned char, mercahash::OUTPUT_SIZE>
        output{};

    if (version == mercahash::Version::V2) {
        mercahash::HashV2(serialized_header, scratchpad, output);
    } else {
        mercahash::HashV1(serialized_header, scratchpad, output);
    }

    // Preserve the raw MercaHash bytes exactly. uint256's span
    // constructor copies the bytes without reversing them.
    return uint256{
        std::span<const unsigned char>{output}
    };
}

mercahash::Version GetPoWVersion(const Consensus::Params& params, int64_t candidate_height)
{
    if (candidate_height < 0 || candidate_height > std::numeric_limits<int>::max() ||
        (params.nMercaHashV2Height && *params.nMercaHashV2Height < 0)) throw std::invalid_argument{"Unknown MercaHash candidate height"};
    return params.nMercaHashV2Height && candidate_height >= *params.nMercaHashV2Height
        ? mercahash::Version::V2 : mercahash::Version::V1;
}

uint256 PoWHashContext::GetHash(const CBlockHeader& header, mercahash::Version version)
{
    const auto bytes{mercahash::ScratchpadBytes(version)};
    if (m_scratchpad.size() != bytes) {
        // Release the previous version's capacity on transitions, including a
        // reorg back to V1. No permanent 128 MiB allocation for V2 workers.
        std::vector<unsigned char>(bytes).swap(m_scratchpad);
    }
    const uint256 hash{GetPoWHash(header, m_scratchpad, version)};
    ++m_hashes_computed;
    return hash;
}

bool CheckProofOfWork(const CBlockHeader& header, const Consensus::Params& params,
                      PoWHashContext& context, std::optional<int64_t> candidate_height)
{
    // An unverified peer height or an active-tip height is never a substitute.
    if ((!candidate_height && params.nMercaHashV2Height) || (candidate_height && (*candidate_height < 0 || *candidate_height > std::numeric_limits<int>::max())) ||
        (params.nMercaHashV2Height && *params.nMercaHashV2Height < 0)) return false;
    // Genesis fixtures are independently mined and must also connect/reindex
    // with their real proof in tests whose later blocks use simulated PoW.
    if (EnableFuzzDeterminism() && candidate_height != 0) {
        return (header.GetHash().data()[31] & 0x80) == 0;
    }
    const auto version{GetPoWVersion(params, candidate_height.value_or(0))};
    return CheckProofOfWorkImpl(context.GetHash(header, version), header.nBits, params);
}

// Bypasses the actual proof of work check during fuzz testing with a simplified validation checking whether
// the most significant bit of the last byte of the hash is set.
bool CheckProofOfWork(uint256 hash, unsigned int nBits, const Consensus::Params& params)
{
    if (EnableFuzzDeterminism()) return (hash.data()[31] & 0x80) == 0;
    return CheckProofOfWorkImpl(hash, nBits, params);
}

std::optional<arith_uint256> DeriveTarget(unsigned int nBits, const uint256 pow_limit)
{
    bool fNegative;
    bool fOverflow;
    arith_uint256 bnTarget;

    bnTarget.SetCompact(nBits, &fNegative, &fOverflow);

    // Check range
    if (fNegative || bnTarget == 0 || fOverflow || bnTarget > UintToArith256(pow_limit))
        return {};

    return bnTarget;
}

bool CheckProofOfWorkImpl(uint256 hash, unsigned int nBits, const Consensus::Params& params)
{
    auto bnTarget{DeriveTarget(nBits, params.powLimit)};
    if (!bnTarget) return false;

    // Check proof of work matches claimed amount
    if (UintToArith256(hash) > bnTarget)
        return false;

    return true;
}
