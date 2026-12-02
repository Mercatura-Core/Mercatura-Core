// Copyright (c) 2021-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <consensus/amount.h>
#include <key.h>
#include <policy/fees/block_policy_estimator.h>
#include <policy/policy.h>
#include <psbt.h>
#include <script/solver.h>
#include <validation.h>
#include <wallet/coincontrol.h>
#include <wallet/spend.h>
#include <wallet/test/util.h>
#include <wallet/test/wallet_test_fixture.h>
#include <wallet/walletutil.h>

#include <boost/test/unit_test.hpp>
#include <limits>

namespace wallet {
BOOST_FIXTURE_TEST_SUITE(spend_tests, WalletTestingSetup)

BOOST_AUTO_TEST_CASE(preset_supplementation_input_count_growth)
{
    FastRandomContext rng;
    CoinSelectionParams params{rng};
    params.m_effective_feerate = CFeeRate{1000};
    params.m_long_term_feerate = CFeeRate{1000};
    params.min_viable_change = 1;
    CCoinControl control;
    control.m_allow_other_inputs = true;
    for (const unsigned int count : {251, 252, 253}) {
        CoinsResult preset;
        for (unsigned int i = 0; i < count; ++i) {
            // Model discounted group members while retaining their full weights.
            preset.Add(OutputType::UNKNOWN, COutput{COutPoint{Txid{}, i}, CTxOut{10000, CScript{}},
                144, 80, true, true, 0, false, CAmount{80}, 244});
        }
        for (const bool subtract_fee : {false, true}) {
            params.m_subtract_fee_outputs = subtract_fee;
            const CAmount target = *preset.GetAppropriateTotal(subtract_fee) + 100;
            for (const CAmount extra : {0, 2}) {
                CoinsResult available;
                available.Add(OutputType::UNKNOWN, COutput{COutPoint{Txid{}, count},
                    CTxOut{100 + (subtract_fee ? 0 : 5309) + extra, CScript{}},
                    144, 5309, true, true, 0, false, params.m_effective_feerate, 5432});
                LOCK(m_wallet.cs_wallet);
                const auto result = SelectCoins(m_wallet, available, preset, target, control, params);
                const bool needs_growth = count == 252 && !subtract_fee;
                BOOST_CHECK_EQUAL(result.has_value(), !needs_growth || extra == 2);
                if (result) {
                    BOOST_CHECK_EQUAL(result->GetInputSet().size(), count + 1);
                    BOOST_CHECK_EQUAL(result->GetTarget(), target + (needs_growth ? 2 : 0));
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(native_fee_size_compactsize_boundaries)
{
    const CTxOut output{COIN, GetScriptForDestination(WitnessV2MercaturaPQ{})};
    for (const size_t inputs : {1, 252, 253}) {
        for (const size_t outputs : {1, 252, 253}) {
            CMutableTransaction tx;
            tx.vin.resize(inputs);
            tx.vout.assign(outputs, output);
            for (auto& input : tx.vin) {
                input.scriptWitness.stack = {std::vector<unsigned char>(3309), std::vector<unsigned char>(1952)};
            }
            const CTransaction signed_model{tx};
            for (auto& input : tx.vin) input.scriptWitness.SetNull();
            const auto estimate = CalculateMaximumSignedTxSize(CTransaction{tx}, &m_wallet, std::vector<CTxOut>(inputs, output));
            BOOST_CHECK_EQUAL(estimate.vsize, GetTransactionFeeSize(signed_model));
            BOOST_CHECK_EQUAL(estimate.weight, GetTransactionWeight(signed_model));
        }
    }
}

BOOST_AUTO_TEST_CASE(recipient_totals_respect_monetary_limit)
{
    const CTxDestination pq{WitnessV2MercaturaPQ{}};
    const std::vector<std::pair<std::vector<CAmount>, bool>> cases{
        {{COIN}, false}, {{COIN, 2 * COIN}, false}, {{MAX_MONEY}, false},
        {{MAX_MONEY / 2, MAX_MONEY - MAX_MONEY / 2}, false},
        {{MAX_MONEY - 2, 3}, true}, {{MAX_MONEY, 2}, true},
        {{MAX_MONEY + 1}, true}, {std::vector<CAmount>(10, MAX_MONEY), true},
        {{std::numeric_limits<CAmount>::max()}, true},
    };
    for (const auto& [amounts, excessive] : cases) {
        for (bool subtract_fee : {false, true}) {
            std::vector<CRecipient> recipients;
            for (CAmount amount : amounts) recipients.push_back({pq, amount, subtract_fee});
            for (bool fund : {false, true}) {
                const auto result = fund
                    ? FundTransaction(m_wallet, CMutableTransaction{}, recipients, {}, false, {})
                    : CreateTransaction(m_wallet, recipients, {}, {}, false);
                BOOST_REQUIRE(!result); // This fixture has no spendable funds.
                BOOST_CHECK_EQUAL(util::ErrorString(result).original ==
                    "Transaction amounts exceed the monetary safety limit", excessive);
            }
        }
    }
    const auto negative{CreateTransaction(m_wallet, {{pq, COIN, false}, {pq, -1, false}}, {}, {}, false)};
    BOOST_REQUIRE(!negative);
    BOOST_CHECK_EQUAL(util::ErrorString(negative).original, "Transaction amounts must not be negative");
    const auto zero{CreateTransaction(m_wallet, {{pq, 0, false}}, {}, {}, false)};
    BOOST_REQUIRE(!zero);
    BOOST_CHECK_EQUAL(util::ErrorString(zero).original, "Transaction amount too small");
}

BOOST_AUTO_TEST_CASE(disabled_classical_outputs_are_rejected_before_funding)
{
    const auto pubkey{GenerateRandomKey().GetPubKey()};
    const CTxDestination pq{WitnessV2MercaturaPQ{}};
    const std::vector<CTxDestination> disabled{
        PKHash{pubkey}, WitnessV0KeyHash{pubkey}, PubKeyDestination{pubkey},
        CNoDestination{GetScriptForMultisig(1, {pubkey})},
        CNoDestination{GetScriptForDestination(PKHash{pubkey})},
        CNoDestination{GetScriptForDestination(WitnessV0KeyHash{pubkey})},
        CNoDestination{GetScriptForRawPubKey(pubkey)},
    };
    const auto check = [](const auto& result) {
        BOOST_REQUIRE(!result);
        BOOST_CHECK_EQUAL(util::ErrorString(result).original,
            "Recipient or change output uses disabled classical signature authorization");
    };
    for (const auto& dest : disabled) {
        const std::vector<CRecipient> recipients{{pq, COIN, false}, {dest, COIN, false}};
        for (bool sign : {false, true}) {
            check(CreateTransaction(m_wallet, {{dest, COIN, false}}, {}, {}, sign));
            check(CreateTransaction(m_wallet, recipients, {}, {}, sign));
        }
        check(FundTransaction(m_wallet, CMutableTransaction{}, recipients, {}, false, {}));
        CMutableTransaction tx;
        tx.vout.emplace_back(COIN, GetScriptForDestination(dest));
        PartiallySignedTransaction psbt{tx};
        bool complete{false};
        BOOST_CHECK(m_wallet.FillPSBT(psbt, complete, {}, true, false) == PSBTError::UNSUPPORTED);
        BOOST_CHECK(m_wallet.FillPSBT(psbt, complete, {}, false, false) != PSBTError::UNSUPPORTED);
        std::map<int, bilingual_str> errors;
        {
            LOCK(m_wallet.cs_wallet);
            BOOST_CHECK(!m_wallet.SignTransaction(tx, {}, SIGHASH_DEFAULT, errors));
        }
        BOOST_REQUIRE(errors.contains(0));
        BOOST_CHECK_EQUAL(errors.at(0).original,
            "Recipient or change output uses disabled classical signature authorization");
        if (!std::holds_alternative<CNoDestination>(dest)) {
            CCoinControl control;
            control.destChange = dest;
            check(CreateTransaction(m_wallet, {{pq, COIN, false}}, {}, control, false));
        }
    }
    // Hash wrappers and Taproot can contain non-signature spending paths.
    // Future witness versions and explicit raw scripts are not a blanket denylist.
    const CScript anyone{CScript{} << OP_TRUE};
    for (const auto& dest : std::vector<CTxDestination>{
             pq, ScriptHash{anyone}, WitnessV0ScriptHash{anyone},
             WitnessV1Taproot{XOnlyPubKey{pubkey}}, WitnessUnknown{3, std::vector<unsigned char>(32, 1)},
             WitnessUnknown{4, std::vector<unsigned char>(32, 1)}, PayToAnchor{},
             CNoDestination{anyone}, CNoDestination{CScript{} << OP_RETURN << std::vector<unsigned char>{1}}}) {
        BOOST_CHECK(!IsDisabledClassicalOutput(GetScriptForDestination(dest)));
    }
}

BOOST_AUTO_TEST_CASE(pq_spending_modes_match_native_input_scripts)
{
    const CScript v2 = CScript{} << OP_2 << std::vector<unsigned char>(32, 1);
    const CScript v3 = CScript{} << OP_3 << std::vector<unsigned char>(32, 2);
    const CScript malformed = CScript{} << OP_3 << std::vector<unsigned char>(16, 3);
    BOOST_CHECK(MatchesPQSpendingMode(v2, PQSpendingMode::AUTOMATIC));
    BOOST_CHECK(MatchesPQSpendingMode(v3, PQSpendingMode::AUTOMATIC));
    BOOST_CHECK(MatchesPQSpendingMode(v2, PQSpendingMode::STANDARD_V2));
    BOOST_CHECK(!MatchesPQSpendingMode(v3, PQSpendingMode::STANDARD_V2));
    BOOST_CHECK(MatchesPQSpendingMode(v3, PQSpendingMode::MERCAWEAVE_V3));
    BOOST_CHECK(!MatchesPQSpendingMode(v2, PQSpendingMode::MERCAWEAVE_V3));
    BOOST_CHECK(!MatchesPQSpendingMode(malformed, PQSpendingMode::MERCAWEAVE_V3));
    BOOST_CHECK(!MatchesPQSpendingMode(CScript{} << OP_TRUE, PQSpendingMode::STANDARD_V2));
}

BOOST_AUTO_TEST_CASE(max_signed_input_size_uses_external_outpoint)
{
    const CKey key{GenerateRandomKey()};
    FillableSigningProvider provider;
    BOOST_REQUIRE(provider.AddKey(key));

    const CTxOut txout{COIN, GetScriptForDestination(PKHash{key.GetPubKey()})};
    const COutPoint outpoint{Txid{}, 0};
    CCoinControl coin_control;
    coin_control.Select(outpoint).SetTxOut(txout);

    const int low_r{CalculateMaximumSignedInputSize(txout, COutPoint{}, &provider, /*can_grind_r=*/true, &coin_control)};
    const int high_r{CalculateMaximumSignedInputSize(txout, outpoint, &provider, /*can_grind_r=*/true, &coin_control)};
    BOOST_CHECK_EQUAL(high_r, low_r + 1);
}

BOOST_FIXTURE_TEST_CASE(SubtractFee, TestChain100Setup)
{
    auto wallet = CreateSyncedWallet(
        *m_node.chain,
        WITH_LOCK(
            Assert(m_node.chainman)->GetMutex(),
            return m_node.chainman->ActiveChain()),
        coinbaseKey);

    {
        LOCK(wallet->cs_wallet);

        if (!wallet->HasMercaturaPQState()) {
            BOOST_REQUIRE(
                wallet->InitializeMercaturaPQWallet());
        }
    }

    auto source_result{
        wallet->GetNewDestination(
            OutputType::BECH32,
            "pq-subtract-fee-source")
    };

    auto recipient_result{
        wallet->GetNewDestination(
            OutputType::BECH32,
            "pq-subtract-fee-recipient")
    };

    BOOST_REQUIRE(source_result);
    BOOST_REQUIRE(recipient_result);

    BOOST_REQUIRE(
        std::get_if<WitnessV2MercaturaPQ>(
            &*source_result) != nullptr);

    BOOST_REQUIRE(
        std::get_if<WitnessV2MercaturaPQ>(
            &*recipient_result) != nullptr);

    const CTxDestination source_destination{
        *source_result
    };

    const CTxDestination recipient_destination{
        *recipient_result
    };

    const CAmount spendable_coinbase_value{
        m_coinbase_txns.at(0)->vout.at(0).nValue
    };

    // Replace the inherited classical coinbase spend fixture with a
    // confirmed native Mercatura PQ output. The test below continues
    // to exercise the original subtract-fee/change economics.
    CMutableTransaction funding;
    funding.version = 2;

    funding.vout.emplace_back(
        spendable_coinbase_value,
        GetScriptForDestination(
            source_destination));

    const CTransactionRef funding_tx{
        MakeTransactionRef(
            std::move(funding))
    };

    uint256 tip_hash;
    int tip_height;

    {
        LOCK(
            Assert(m_node.chainman)
                ->GetMutex());

        const CBlockIndex* tip{
            m_node.chainman
                ->ActiveChain()
                .Tip()
        };

        BOOST_REQUIRE(tip);

        tip_hash = tip->GetBlockHash();
        tip_height = tip->nHeight;
    }

    {
        LOCK(wallet->cs_wallet);

        BOOST_REQUIRE(
            wallet->AddToWallet(
                funding_tx,
                TxStateConfirmed{
                    tip_hash,
                    tip_height,
                    /*position=*/1},
                [](CWalletTx&,
                   bool /*new_tx*/) {
                    return true;
                }) != nullptr);
    }

    const COutPoint funding_outpoint{
        funding_tx->GetHash(),
        0
    };

    // Use a higher test-only discard rate so Mercatura's coarse monetary
    // granularity leaves room between the transaction fee and minimum viable
    // change. This preserves the original subtract-fee test semantics.
    wallet->m_discard_rate = CFeeRate{20};

    // Check that a subtract-from-recipient transaction slightly less than the
    // input amount does not create a change output, and that the leftover
    // amount is paid to the recipient instead of unnecessarily to the miner.
    auto check_tx =
        [&wallet,
         spendable_coinbase_value,
         funding_outpoint,
         recipient_destination]
        (CAmount leftover_input_amount) {
            CRecipient recipient{
                recipient_destination,
                spendable_coinbase_value -
                    leftover_input_amount,
                /*subtract_fee=*/true};

            CCoinControl coin_control;

            // Force this exact native PQ UTXO so inherited classical wallet
            // fixtures cannot participate in coin selection.
            coin_control.Select(
                funding_outpoint);

            coin_control.m_allow_other_inputs =
                false;

            coin_control.m_feerate.emplace(10);
            coin_control.fOverrideFeeRate = true;

            // Mercatura change is native PQ/Bech32m rather than legacy.
            coin_control.m_change_type =
                OutputType::BECH32M;

            auto res{
                CreateTransaction(
                    *wallet,
                    {recipient},
                    /*change_pos=*/std::nullopt,
                    coin_control,
                    /*sign=*/true)
            };

            const std::string result_error{
                res
                    ? std::string{}
                    : util::ErrorString(res).original
            };

            BOOST_REQUIRE_MESSAGE(
                static_cast<bool>(res),
                result_error);

            const auto& txr = *res;

            BOOST_CHECK_EQUAL(
                txr.tx->vout.size(),
                1);

            BOOST_CHECK_EQUAL(
                txr.tx->vout[0].nValue,
                recipient.nAmount +
                    leftover_input_amount -
                    txr.fee);

            BOOST_CHECK_GT(
                txr.fee,
                0);

            return txr.fee;
        };

    // Send full input amount to recipient, check that only nonzero fee is
    // subtracted (to_reduce == fee).
    const CAmount fee{
        check_tx(0)
    };

    // Send slightly less than full input amount to recipient, check leftover
    // input amount is paid to recipient not the miner (to_reduce == fee - 1).
    BOOST_CHECK_EQUAL(
        fee,
        check_tx(1));

    // Send full input minus fee amount to recipient, check leftover input
    // amount is paid to recipient not the miner (to_reduce == 0).
    BOOST_CHECK_EQUAL(
        fee,
        check_tx(fee));

    // Send full input minus more than the fee amount to recipient, check
    // leftover input amount is paid to recipient not the miner
    // (to_reduce == -1).
    BOOST_CHECK_EQUAL(
        fee,
        check_tx(fee + 1));
}

BOOST_FIXTURE_TEST_CASE(wallet_duplicated_preset_inputs_test, TestChain100Setup)
{
    // Use a classical key unrelated to the test chain so inherited
    // Bitcoin coinbase outputs cannot participate in this fixture.
    const CKey unrelated_key{
        GenerateRandomKey()
    };

    auto wallet = CreateSyncedWallet(
        *m_node.chain,
        WITH_LOCK(
            Assert(m_node.chainman)->GetMutex(),
            return m_node.chainman->ActiveChain()),
        unrelated_key);

    {
        LOCK(wallet->cs_wallet);

        if (!wallet->HasMercaturaPQState()) {
            BOOST_REQUIRE(
                wallet->InitializeMercaturaPQWallet());
        }
    }

    // Create four genuine wallet-owned Mercatura PQ outputs.
    CMutableTransaction funding;
    funding.version = 2;

    for (int i = 0; i < 4; ++i) {
        auto destination{
            wallet->GetNewDestination(
                OutputType::BECH32,
                "pq-duplicate-input")
        };

        BOOST_REQUIRE(destination);

        BOOST_REQUIRE(
            std::get_if<WitnessV2MercaturaPQ>(
                &*destination) != nullptr);

        funding.vout.emplace_back(
            10 * COIN,
            GetScriptForDestination(
                *destination));
    }

    const CTransactionRef funding_tx{
        MakeTransactionRef(
            std::move(funding))
    };

    uint256 tip_hash;
    int tip_height;

    {
        LOCK(
            Assert(m_node.chainman)
                ->GetMutex());

        const CBlockIndex* tip{
            m_node.chainman
                ->ActiveChain()
                .Tip()
        };

        BOOST_REQUIRE(tip);

        tip_hash = tip->GetBlockHash();
        tip_height = tip->nHeight;
    }

    {
        LOCK(wallet->cs_wallet);

        BOOST_REQUIRE(
            wallet->AddToWallet(
                funding_tx,
                TxStateConfirmed{
                    tip_hash,
                    tip_height,
                    /*position=*/1},
                [](CWalletTx&,
                   bool /*new_tx*/) {
                    return true;
                }) != nullptr);
    }

    LOCK(wallet->cs_wallet);

    auto available_coins{
        AvailableCoins(*wallet)
    };

    std::vector<COutput> coins{
        available_coins.All()
    };

    // The unrelated classical descriptor owns no chain outputs, so these
    // four native PQ outputs are the complete spendable test balance.
    BOOST_REQUIRE_EQUAL(
        coins.size(),
        4U);

    // Preselect the first three UTXOs.
    std::set<COutPoint> preset_inputs{
        coins[0].outpoint,
        coins[1].outpoint,
        coins[2].outpoint
    };

    const CAmount wallet_total{
        available_coins.GetTotalAmount()
    };

    CAmount preset_total{0};

    for (const auto& outpoint :
         preset_inputs) {
        const auto wallet_tx{
            wallet->mapWallet.find(
                outpoint.hash)
        };

        BOOST_REQUIRE(
            wallet_tx !=
            wallet->mapWallet.end());

        preset_total +=
            wallet_tx->second.tx
                ->vout.at(outpoint.n)
                .nValue;
    }

    // The target exceeds the real wallet balance, but remains below the
    // incorrectly inflated balance that would result if the three preset
    // inputs were counted again by ordinary coin selection.
    const CAmount target_amount{
        wallet_total +
        preset_total / 2
    };

    BOOST_REQUIRE(
        target_amount >
        wallet_total);

    BOOST_REQUIRE(
        target_amount <
        wallet_total +
        preset_total);

    auto recipient{
        wallet->GetNewDestination(
            OutputType::BECH32,
            "pq-duplicate-recipient")
    };

    BOOST_REQUIRE(recipient);

    BOOST_REQUIRE(
        std::get_if<WitnessV2MercaturaPQ>(
            &*recipient) != nullptr);

    std::vector<CRecipient> recipients{
        {
            *recipient,
            /*nAmount=*/target_amount,
            /*fSubtractFeeFromAmount=*/true
        }
    };

    CCoinControl coin_control;
    coin_control.m_allow_other_inputs = true;

    for (const auto& outpoint :
         preset_inputs) {
        coin_control.Select(
            outpoint);
    }

    // Attempt to send more than the wallet actually owns. The wallet must
    // exclude preset inputs from the ordinary coin-selection pool and fail
    // with insufficient funds. If preset inputs are counted twice, the
    // artificially inflated balance is large enough to fund the target.

    // First case: subtract the fee from the output.
    BOOST_CHECK(
        !CreateTransaction(
            *wallet,
            recipients,
            /*change_pos=*/std::nullopt,
            coin_control));

    // Second case: do not subtract the fee from the output.
    recipients[0].fSubtractFeeFromAmount =
        false;

    BOOST_CHECK(
        !CreateTransaction(
            *wallet,
            recipients,
            /*change_pos=*/std::nullopt,
            coin_control));
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace wallet
