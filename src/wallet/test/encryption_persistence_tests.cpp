// Copyright (c) 2026 The Mercatura Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#include <wallet/wallet.h>

#include <chainparams.h>
#include <crypto/mercatura_pqderive.h>
#include <support/cleanse.h>

#include <interfaces/chain.h>
#include <key_io.h>
#include <rpc/protocol.h>
#include <rpc/request.h>
#include <rpc/server.h>
#include <streams.h>
#include <tinyformat.h>
#include <util/translation.h>
#include <wallet/sqlite.h>
#include <wallet/context.h>
#include <wallet/rpc/wallet.h>
#include <wallet/test/wallet_test_fixture.h>
#include <wallet/test/util.h>
#include <wallet/walletdb.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <memory>
#include <string>

namespace wallet {
namespace {

// Only this test translation unit can install faults. All successful operations
// are delegated to a real SQLite database, including commit, rollback and reload.
enum class EncryptionFault { NONE, MAKE_BATCH_THROW, BEGIN, BEGIN_THROW, WRITE, WRITE_THROW, ERASE, COMMIT, COMMIT_THROW, ABORT, ABORT_THROW, REWRITE };

struct EncryptionFaultControl {
    EncryptionFault fault{EncryptionFault::NONE};
    std::string record;
    unsigned hits{0};

    bool Fail(EncryptionFault operation, const std::string& type = {})
    {
        if (fault != operation || (!record.empty() && type != record)) return false;
        ++hits;
        fault = EncryptionFault::NONE;
        return true;
    }
};

class EncryptionFaultBatch : public DatabaseBatch
{
    std::unique_ptr<DatabaseBatch> m_inner;
    EncryptionFaultControl& m_control;

    static std::string Type(const DataStream& key)
    {
        SpanReader reader{std::span<const std::byte>{key}};
        std::string type;
        reader >> type;
        return type;
    }

    bool ReadKey(DataStream&& key, DataStream& value) override
    {
        auto cursor = m_inner->GetNewPrefixCursor(std::span<const std::byte>{key});
        DataStream actual_key;
        if (cursor->Next(actual_key, value) != DatabaseCursor::Status::MORE) return false;
        return std::equal(key.begin(), key.end(), actual_key.begin(), actual_key.end());
    }
    bool WriteKey(DataStream&& key, DataStream&& value, bool overwrite) override
    {
        // Leave the fault armed until the explicit abort after this failed write.
        if (m_control.fault == EncryptionFault::ABORT_THROW && m_control.record == Type(key)) return false;
        if (m_control.Fail(EncryptionFault::WRITE_THROW, Type(key))) throw std::runtime_error("Injected wallet write exception");
        if (m_control.Fail(EncryptionFault::WRITE, Type(key))) return false;
        return m_inner->Write(std::span<const std::byte>{key}, std::span<const std::byte>{value}, overwrite);
    }
    bool EraseKey(DataStream&& key) override
    {
        if (m_control.Fail(EncryptionFault::ERASE, Type(key))) return false;
        return m_inner->Erase(std::span<const std::byte>{key});
    }
    bool HasKey(DataStream&& key) override { return m_inner->Exists(std::span<const std::byte>{key}); }
    bool ErasePrefix(std::span<const std::byte> prefix) override { return m_inner->ErasePrefix(prefix); }

public:
    EncryptionFaultBatch(std::unique_ptr<DatabaseBatch> inner, EncryptionFaultControl& control)
        : m_inner{std::move(inner)}, m_control{control} {}
    void Close() override { m_inner->Close(); }
    std::unique_ptr<DatabaseCursor> GetNewCursor() override { return m_inner->GetNewCursor(); }
    std::unique_ptr<DatabaseCursor> GetNewPrefixCursor(std::span<const std::byte> prefix) override { return m_inner->GetNewPrefixCursor(prefix); }
    bool TxnBegin() override
    {
        if (m_control.Fail(EncryptionFault::BEGIN_THROW)) throw std::runtime_error("Injected wallet begin exception");
        return !m_control.Fail(EncryptionFault::BEGIN) && m_inner->TxnBegin();
    }
    bool TxnCommit() override
    {
        if (m_control.Fail(EncryptionFault::COMMIT_THROW)) throw std::runtime_error("Injected wallet commit exception");
        return !m_control.Fail(EncryptionFault::COMMIT) && m_inner->TxnCommit();
    }
    bool TxnAbort() override
    {
        if (m_control.Fail(EncryptionFault::ABORT_THROW, m_control.record)) throw std::runtime_error("Injected wallet abort exception");
        return !m_control.Fail(EncryptionFault::ABORT) && m_inner->TxnAbort();
    }
    bool HasActiveTxn() override { return m_inner->HasActiveTxn(); }
};

class EncryptionFaultDatabase : public WalletDatabase
{
    std::unique_ptr<WalletDatabase> m_inner;

public:
    EncryptionFaultControl control;
    explicit EncryptionFaultDatabase(std::unique_ptr<WalletDatabase> inner) : m_inner{std::move(inner)} {}
    void Open() override { m_inner->Open(); }
    void Close() override { m_inner->Close(); }
    bool Rewrite() override { return !control.Fail(EncryptionFault::REWRITE) && m_inner->Rewrite(); }
    bool Backup(const std::string& dest) const override { return m_inner->Backup(dest); }
    std::string Filename() override { return m_inner->Filename(); }
    std::vector<fs::path> Files() override { return m_inner->Files(); }
    std::string Format() override { return m_inner->Format(); }
    std::unique_ptr<DatabaseBatch> MakeBatch() override
    {
        if (control.Fail(EncryptionFault::MAKE_BATCH_THROW)) throw std::runtime_error("Injected wallet batch construction exception");
        return std::make_unique<EncryptionFaultBatch>(m_inner->MakeBatch(), control);
    }
};

std::unique_ptr<WalletDatabase> OpenEncryptionDatabase(const fs::path& path)
{
    DatabaseOptions options;
    DatabaseStatus status;
    bilingual_str error;
    auto database = MakeSQLiteDatabase(path, options, status, error);
    BOOST_REQUIRE_MESSAGE(database, error.original);
    return database;
}

const SecureString OLD_PASSPHRASE{"old-pq-encryption-test-passphrase"};
const SecureString NEW_PASSPHRASE{"new-pq-encryption-test-passphrase"};

void CheckInitialEncryptionFailure(const fs::path& path, interfaces::Chain* chain, EncryptionFault fault, const std::string& record = {})
{
    auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
    auto& control = database->control;
    auto wallet = std::make_unique<CWallet>(chain, "initial-failure", std::move(database));
    CKeyingMaterial original_seed;
    {
        LOCK(wallet->cs_wallet);
        wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
        BOOST_REQUIRE(wallet->InitializeMercaturaPQWallet());
        BOOST_REQUIRE(wallet->WithMercaturaPQMasterSeed([&](const CKeyingMaterial& seed) { original_seed = seed; return true; }));
    }
    const auto receive = wallet->GetNewMercaturaPQDestination(false);
    const auto change = wallet->GetNewMercaturaPQDestination(true);
    BOOST_REQUIRE(receive);
    BOOST_REQUIRE(change);
    CKey key;
    key.MakeNewKey(true);
    auto* descriptor = CreateDescriptor(*wallet, "wpkh(" + EncodeSecret(key) + ")", true);
    WITH_LOCK(wallet->cs_wallet, wallet->SetWalletFlag(WALLET_FLAG_BLANK_WALLET));
    control.fault = fault;
    control.record = record;
    bilingual_str encryption_error;
    BOOST_CHECK(!wallet->EncryptWallet(OLD_PASSPHRASE, &encryption_error));
    BOOST_CHECK(!encryption_error.empty());
    BOOST_CHECK_EQUAL(control.hits, 1U);
    {
        LOCK(wallet->cs_wallet);
        BOOST_CHECK(!wallet->HasEncryptionKeys());
        BOOST_CHECK_EQUAL(wallet->nMasterKeyMaxID, 0U);
        BOOST_CHECK(!wallet->HaveCryptedKeys());
        BOOST_CHECK(wallet->HasMercaturaPQPlaintextSeed());
        BOOST_CHECK(wallet->WithMercaturaPQMasterSeed([&](const CKeyingMaterial& seed) { return seed == original_seed; }));
        BOOST_CHECK_EQUAL(wallet->GetMercaturaPQKeyLocatorCount(), 2U);
        BOOST_CHECK(wallet->IsMine(*receive));
        BOOST_CHECK(wallet->IsMine(*change));
        LOCK(descriptor->cs_desc_man);
        BOOST_CHECK(descriptor->GetKey(key.GetPubKey().GetID()).has_value());
        BOOST_CHECK(!descriptor->HaveCryptedKeys());
    }
    {
        auto batch = wallet->GetDatabase().MakeBatch();
        BOOST_CHECK(!batch->Exists(std::make_pair(DBKeys::MASTER_KEY, 1U)));
        BOOST_CHECK(batch->Exists(DBKeys::MERCATURA_PQ_SEED));
        BOOST_CHECK(!batch->Exists(DBKeys::MERCATURA_PQ_CRYPTED_SEED));
    }
    wallet.reset();
    CWallet reloaded{chain, "reloaded", OpenEncryptionDatabase(path)};
    bilingual_str error;
    std::vector<bilingual_str> warnings;
    BOOST_REQUIRE(reloaded.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
    {
        LOCK(reloaded.cs_wallet);
        BOOST_CHECK(!reloaded.HasEncryptionKeys());
        BOOST_CHECK(reloaded.WithMercaturaPQMasterSeed([&](const CKeyingMaterial& seed) { return seed == original_seed; }));
        BOOST_CHECK_EQUAL(reloaded.GetMercaturaPQKeyLocatorCount(), 2U);
        BOOST_CHECK(reloaded.IsMine(*receive));
        BOOST_CHECK(reloaded.IsMine(*change));
    }
    // A confirmed rollback must leave a wallet that can be encrypted normally.
    BOOST_REQUIRE(reloaded.EncryptWallet(NEW_PASSPHRASE));
    BOOST_CHECK(reloaded.IsLocked());
    BOOST_REQUIRE(reloaded.Unlock(NEW_PASSPHRASE));
    reloaded.Lock();
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(encryption_persistence_tests, WalletTestingSetup)

BOOST_AUTO_TEST_CASE(passphrase_master_key_write_failure)
{
    const auto path = m_path_root / "passphrase-write-failure";
    auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
    auto& control = database->control;
    auto wallet = std::make_unique<CWallet>(m_node.chain.get(), "fault-wallet", std::move(database));
    {
        LOCK(wallet->cs_wallet);
        wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
        BOOST_REQUIRE(wallet->InitializeMercaturaPQWallet());
    }
    const auto receive = wallet->GetNewMercaturaPQDestination(false);
    const auto change = wallet->GetNewMercaturaPQDestination(true);
    BOOST_REQUIRE(receive);
    BOOST_REQUIRE(change);
    BOOST_REQUIRE(wallet->EncryptWallet(OLD_PASSPHRASE));

    control.fault = EncryptionFault::WRITE;
    control.record = DBKeys::MASTER_KEY;
    BOOST_CHECK(!wallet->ChangeWalletPassphrase(OLD_PASSPHRASE, NEW_PASSPHRASE));
    BOOST_CHECK_EQUAL(control.hits, 1U);
    BOOST_CHECK(wallet->IsLocked());
    BOOST_CHECK(wallet->Unlock(OLD_PASSPHRASE));
    wallet->Lock();
    BOOST_CHECK(!wallet->Unlock(NEW_PASSPHRASE));
    wallet->Lock();
    wallet.reset();

    // Closing and reopening the actual SQLite file must agree with live state.
    CWallet reloaded{m_node.chain.get(), "reloaded", OpenEncryptionDatabase(path)};
    bilingual_str error;
    std::vector<bilingual_str> warnings;
    BOOST_REQUIRE(reloaded.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
    BOOST_CHECK(reloaded.IsLocked());
    BOOST_CHECK(reloaded.Unlock(OLD_PASSPHRASE));
    reloaded.Lock();
    BOOST_CHECK(!reloaded.Unlock(NEW_PASSPHRASE));
    {
        LOCK(reloaded.cs_wallet);
        BOOST_CHECK_EQUAL(reloaded.GetMercaturaPQKeyLocatorCount(), 2U);
        BOOST_CHECK(reloaded.IsMine(*receive));
        BOOST_CHECK(reloaded.IsMine(*change));
    }
}

BOOST_AUTO_TEST_CASE(passphrase_transaction_failures)
{
    for (const auto fault : {EncryptionFault::BEGIN, EncryptionFault::COMMIT}) {
        for (const bool locked : {false, true}) {
            const auto path = m_path_root / (fault == EncryptionFault::BEGIN
                ? (locked ? "begin-locked" : "begin-unlocked")
                : (locked ? "commit-locked" : "commit-unlocked"));
            auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
            auto& control = database->control;
            CWallet wallet{m_node.chain.get(), "transaction-failure", std::move(database)};
            {
                LOCK(wallet.cs_wallet);
                wallet.SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
                BOOST_REQUIRE(wallet.InitializeMercaturaPQWallet());
            }
            BOOST_REQUIRE(wallet.EncryptWallet(OLD_PASSPHRASE));
            if (!locked) BOOST_REQUIRE(wallet.Unlock(OLD_PASSPHRASE));
            control.fault = fault;
            bilingual_str error;
            BOOST_CHECK(!wallet.ChangeWalletPassphrase(OLD_PASSPHRASE, NEW_PASSPHRASE, &error));
            BOOST_CHECK(!error.empty());
            BOOST_CHECK_EQUAL(control.hits, 1U);
            BOOST_CHECK_EQUAL(wallet.IsLocked(), locked);
            wallet.Lock();
            BOOST_CHECK(wallet.Unlock(OLD_PASSPHRASE));
            wallet.Lock();
            BOOST_CHECK(!wallet.Unlock(NEW_PASSPHRASE));
            wallet.Lock();
            CMasterKey stored;
            BOOST_REQUIRE(wallet.GetDatabase().MakeBatch()->Read(std::make_pair(DBKeys::MASTER_KEY, wallet.nMasterKeyMaxID), stored));
            LOCK(wallet.cs_wallet);
            BOOST_CHECK(stored.vchCryptedKey == wallet.mapMasterKeys.at(wallet.nMasterKeyMaxID).vchCryptedKey);
        }
    }
}

BOOST_AUTO_TEST_CASE(passphrase_rpc_failure_and_success)
{
    const auto path = m_path_root / "passphrase-rpc";
    auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
    auto& control = database->control;
    auto wallet = std::make_shared<CWallet>(m_node.chain.get(), "rpc-fault-wallet", std::move(database));
    {
        LOCK(wallet->cs_wallet);
        wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
        BOOST_REQUIRE(wallet->InitializeMercaturaPQWallet());
    }
    BOOST_REQUIRE(wallet->EncryptWallet(OLD_PASSPHRASE));
    {
        WalletContext context;
        context.chain = m_node.chain.get();
        context.args = m_node.args;
        BOOST_REQUIRE(AddWallet(context, wallet));
        JSONRPCRequest request;
        request.context = &context;
        request.strMethod = "walletpassphrasechange";
        request.params = UniValue{UniValue::VARR};
        request.params.push_back(std::string{OLD_PASSPHRASE.begin(), OLD_PASSPHRASE.end()});
        request.params.push_back(std::string{NEW_PASSPHRASE.begin(), NEW_PASSPHRASE.end()});
        if (RPCIsInWarmup(nullptr)) SetRPCWarmupFinished();
        CRPCTable rpc;
        for (const auto& command : GetWalletRPCCommands()) rpc.appendCommand(command.name, &command);
        control.fault = EncryptionFault::WRITE;
        control.record = DBKeys::MASTER_KEY;
        BOOST_CHECK_EXCEPTION(rpc.execute(request), UniValue, [](const UniValue& response) {
            const UniValue& code = response.find_value("code");
            return code.isNum() && code.getInt<int>() == RPC_DATABASE_ERROR;
        });
        BOOST_CHECK(wallet->Unlock(OLD_PASSPHRASE));
        wallet->Lock();
        BOOST_CHECK(rpc.execute(request).isNull());
        BOOST_CHECK(wallet->IsLocked());
        BOOST_CHECK(!wallet->Unlock(OLD_PASSPHRASE));
        BOOST_CHECK(wallet->Unlock(NEW_PASSPHRASE));
        wallet->Lock();
    }
    wallet.reset();
    CWallet reloaded{m_node.chain.get(), "reloaded", OpenEncryptionDatabase(path)};
    bilingual_str error;
    std::vector<bilingual_str> warnings;
    BOOST_REQUIRE(reloaded.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
    BOOST_CHECK(!reloaded.Unlock(OLD_PASSPHRASE));
    BOOST_CHECK(reloaded.Unlock(NEW_PASSPHRASE));
    reloaded.Lock();
}

BOOST_AUTO_TEST_CASE(initial_encryption_begin_failure)
{
    CheckInitialEncryptionFailure(m_path_root / "begin", m_node.chain.get(), EncryptionFault::BEGIN);
}

BOOST_AUTO_TEST_CASE(initial_encryption_master_key_write_failure)
{
    CheckInitialEncryptionFailure(m_path_root / "master-write", m_node.chain.get(), EncryptionFault::WRITE, DBKeys::MASTER_KEY);
}

BOOST_AUTO_TEST_CASE(initial_encryption_commit_failure)
{
    CheckInitialEncryptionFailure(m_path_root / "commit", m_node.chain.get(), EncryptionFault::COMMIT);
}

BOOST_AUTO_TEST_CASE(initial_encryption_seed_and_descriptor_failures)
{
    for (const auto& [fault, record] : std::vector<std::pair<EncryptionFault, std::string>>{
             {EncryptionFault::WRITE, DBKeys::MERCATURA_PQ_CRYPTED_SEED},
             {EncryptionFault::ERASE, DBKeys::MERCATURA_PQ_SEED},
             {EncryptionFault::WRITE, DBKeys::WALLETDESCRIPTORCKEY},
             {EncryptionFault::ERASE, DBKeys::WALLETDESCRIPTORKEY}}) {
        CheckInitialEncryptionFailure(m_path_root / fs::u8path(record), m_node.chain.get(), fault, record);
    }
}

BOOST_AUTO_TEST_CASE(initial_encryption_rewrite_failure)
{
    const auto path = m_path_root / "rewrite";
    auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
    auto& control = database->control;
    auto wallet = std::make_unique<CWallet>(m_node.chain.get(), "rewrite", std::move(database));
    {
        LOCK(wallet->cs_wallet);
        wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
        BOOST_REQUIRE(wallet->InitializeMercaturaPQWallet());
    }
    control.fault = EncryptionFault::REWRITE;
    bilingual_str encryption_error;
    BOOST_CHECK(!wallet->EncryptWallet(OLD_PASSPHRASE, &encryption_error));
    BOOST_CHECK(encryption_error.original.find("encryption was committed") != std::string::npos);
    BOOST_CHECK(encryption_error.original.find("encrypted and locked") != std::string::npos);
    BOOST_CHECK_EQUAL(control.hits, 1U);
    BOOST_CHECK(wallet->HasEncryptionKeys());
    BOOST_CHECK(wallet->IsLocked());
    BOOST_REQUIRE(wallet->Unlock(OLD_PASSPHRASE));
    wallet->Lock();
    wallet.reset();
    CWallet reloaded{m_node.chain.get(), "reloaded", OpenEncryptionDatabase(path)};
    bilingual_str error;
    std::vector<bilingual_str> warnings;
    BOOST_REQUIRE(reloaded.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
    BOOST_CHECK(reloaded.HasEncryptionKeys());
    BOOST_CHECK(reloaded.IsLocked());
    BOOST_CHECK(reloaded.Unlock(OLD_PASSPHRASE));
    reloaded.Lock();
}

BOOST_AUTO_TEST_CASE(initial_encryption_rpc_failure_reporting)
{
    const auto path = m_path_root / "initial-rpc";
    auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
    auto& control = database->control;
    auto wallet = std::make_shared<CWallet>(m_node.chain.get(), "initial-rpc", std::move(database));
    {
        LOCK(wallet->cs_wallet);
        wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
        BOOST_REQUIRE(wallet->InitializeMercaturaPQWallet());
    }
    WalletContext context;
    context.chain = m_node.chain.get();
    context.args = m_node.args;
    BOOST_REQUIRE(AddWallet(context, wallet));
    JSONRPCRequest request;
    request.context = &context;
    request.strMethod = "encryptwallet";
    request.params = UniValue{UniValue::VARR};
    request.params.push_back(std::string{OLD_PASSPHRASE.begin(), OLD_PASSPHRASE.end()});
    if (RPCIsInWarmup(nullptr)) SetRPCWarmupFinished();
    CRPCTable rpc;
    for (const auto& command : GetWalletRPCCommands()) rpc.appendCommand(command.name, &command);
    auto is_encryption_error = [](const UniValue& response) {
        const UniValue& code = response.find_value("code");
        return code.isNum() && code.getInt<int>() == RPC_WALLET_ENCRYPTION_FAILED;
    };
    control.fault = EncryptionFault::WRITE;
    control.record = DBKeys::MASTER_KEY;
    BOOST_CHECK_EXCEPTION(rpc.execute(request), UniValue, is_encryption_error);
    BOOST_CHECK(!wallet->HasEncryptionKeys());
    control.fault = EncryptionFault::REWRITE;
    control.record.clear();
    BOOST_CHECK_EXCEPTION(rpc.execute(request), UniValue, [&](const UniValue& response) {
        return is_encryption_error(response) && response.find_value("message").get_str().find("encryption was committed") != std::string::npos;
    });
    BOOST_CHECK(wallet->HasEncryptionKeys());
    BOOST_CHECK(wallet->IsLocked());
    BOOST_CHECK(wallet->Unlock(OLD_PASSPHRASE));
    wallet->Lock();
}

// Real native activation with disposable SQLite storage; reuse the encryption
// suite's record-specific fault injection rather than adding production hooks.
struct AddressBookSetup : TestingSetup {
    AddressBookSetup() : TestingSetup(ChainType::REGTEST, {.extra_args={"-mercaweaveheight=0"}}) {}
};

BOOST_FIXTURE_TEST_CASE(address_book_failure_preserves_issuance, AddressBookSetup)
{
    for (const bool grouped : {false, true}) {
        for (const auto& record_type : {DBKeys::PURPOSE, DBKeys::NAME}) {
            const auto path = m_path_root / fs::u8path(std::string(grouped ? "group-" : "native-") + record_type);
            auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
            auto& control = database->control;
            auto wallet = std::make_unique<CWallet>(m_node.chain.get(), "address-book", std::move(database));
            CTxDestination first_dest, failed, next_dest;
            {
                LOCK(wallet->cs_wallet);
                wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
                BOOST_REQUIRE(wallet->InitializeMercaturaPQWallet());
                const auto issue = [&]() { return grouped ? wallet->GetNewPQGroupDestination("receive") : wallet->GetNewDestination(OutputType::BECH32M, "receive"); };
                const auto first = issue();
                BOOST_REQUIRE(first);
                control.fault = EncryptionFault::WRITE;
                control.record = record_type;
                BOOST_CHECK(!issue());
                BOOST_CHECK_EQUAL(control.hits, 1U);
                const auto scripts = grouped ? wallet->GetPQGroupScripts() : wallet->GetMercaturaPQScriptPubKeys();
                BOOST_REQUIRE_EQUAL(scripts.size(), 2U);
                first_dest = *first;
                for (const auto& script : scripts) {
                    if (script != GetScriptForDestination(*first)) BOOST_REQUIRE(ExtractDestination(script, failed));
                }
                BOOST_CHECK(wallet->IsMine(failed));
                BOOST_CHECK(!wallet->FindAddressBookEntry(failed));
                // A failed update must not publish a label that was never saved.
                control.fault = EncryptionFault::WRITE;
                BOOST_CHECK(!wallet->SetAddressBook(*first, "unsaved", AddressPurpose::SEND));
                BOOST_CHECK_EQUAL(wallet->FindAddressBookEntry(*first)->GetLabel(), "receive");
                BOOST_CHECK(wallet->FindAddressBookEntry(*first)->purpose == AddressPurpose::RECEIVE);
                // Neither a failure to begin nor a failed commit may publish metadata.
                control.record.clear();
                for (const auto fault : {EncryptionFault::BEGIN, EncryptionFault::COMMIT}) {
                    control.fault = fault;
                    BOOST_CHECK(!wallet->SetAddressBook(*first, "uncommitted", AddressPurpose::SEND));
                    BOOST_CHECK_EQUAL(wallet->FindAddressBookEntry(*first)->GetLabel(), "receive");
                    BOOST_CHECK(wallet->FindAddressBookEntry(*first)->purpose == AddressPurpose::RECEIVE);
                }
                auto batch = wallet->GetDatabase().MakeBatch();
                BOOST_CHECK(!batch->Exists(std::make_pair(DBKeys::PURPOSE, EncodeDestination(failed))));
                BOOST_CHECK(!batch->Exists(std::make_pair(DBKeys::NAME, EncodeDestination(failed))));
                const auto next = issue();
                BOOST_REQUIRE(next);
                BOOST_CHECK(*next != failed && *next != *first);
                next_dest = *next;
            }
            wallet.reset();
            // Verify persisted ownership and monotonic issuance after reopening.
            CWallet reloaded{m_node.chain.get(), "reloaded-address-book", OpenEncryptionDatabase(path)};
            bilingual_str error;
            std::vector<bilingual_str> warnings;
            BOOST_REQUIRE(reloaded.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
            LOCK(reloaded.cs_wallet);
            BOOST_CHECK(reloaded.IsMine(failed));
            BOOST_CHECK(!reloaded.FindAddressBookEntry(failed, /*allow_change=*/true));
            BOOST_REQUIRE(reloaded.FindAddressBookEntry(first_dest));
            BOOST_CHECK_EQUAL(reloaded.FindAddressBookEntry(first_dest)->GetLabel(), "receive");
            BOOST_CHECK(reloaded.FindAddressBookEntry(first_dest)->purpose == AddressPurpose::RECEIVE);
            const auto after_restart = grouped ? reloaded.GetNewPQGroupDestination("receive") : reloaded.GetNewDestination(OutputType::BECH32M, "receive");
            BOOST_REQUIRE(after_restart);
            BOOST_CHECK(*after_restart != failed && *after_restart != first_dest && *after_restart != next_dest);
            BOOST_CHECK(reloaded.IsMine(next_dest));
        }
    }
}


BOOST_FIXTURE_TEST_CASE(group_monitoring_migration_is_atomic_and_public_only, AddressBookSetup)
{
    const std::vector<std::pair<EncryptionFault, std::string>> faults{
        {EncryptionFault::BEGIN, {}},
        {EncryptionFault::WRITE, DBKeys::PQGROUP_RECORDS},
        {EncryptionFault::WRITE, DBKeys::PQGROUP_MONITORING},
        {EncryptionFault::WRITE, DBKeys::FLAGS},
        {EncryptionFault::WRITE, DBKeys::PQGROUP_REQUIRED},
        {EncryptionFault::WRITE, DBKeys::MERCATURA_PQ_KEY_LOCATOR},
        {EncryptionFault::WRITE, DBKeys::MERCATURA_PQ_STATE},
        {EncryptionFault::COMMIT, {}},
    };
    for (size_t i = 0; i < faults.size(); ++i) {
        const auto path = m_path_root / fs::u8path(strprintf("monitoring-%d", i));
        auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
        auto& control = database->control;
        auto owner = std::make_unique<CWallet>(m_node.chain.get(), "group-only-monitor", std::move(database));
        {
            LOCK(owner->cs_wallet);
            owner->SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
            BOOST_REQUIRE(owner->InitializeMercaturaPQWallet());
            BOOST_CHECK_EQUAL(owner->GetMercaturaPQKeyLocatorCount(), 0U);
            // Failure during first issuance must roll back the newly reserved
            // native monitoring anchor as well as the grouped range.
            control.fault = faults[i].first;
            control.record = faults[i].second;
            BOOST_CHECK(!owner->GetNewPQGroupDestination("failed"));
            BOOST_CHECK_EQUAL(owner->GetMercaturaPQKeyLocatorCount(), 0U);
            BOOST_CHECK_EQUAL(owner->GetMercaturaPQState().next_internal_index, 0U);
            BOOST_CHECK(owner->GetPQGroupScripts().empty());
            BOOST_CHECK(!owner->GetDatabase().MakeBatch()->Exists(DBKeys::PQGROUP_MONITORING));
        }
        const auto destination = owner->GetNewPQGroupDestination("verified");
        BOOST_REQUIRE(destination);
        BOOST_REQUIRE(owner->EncryptWallet(OLD_PASSPHRASE));
        BOOST_REQUIRE(owner->GetDatabase().MakeBatch()->Erase(DBKeys::PQGROUP_MONITORING));
        owner.reset();

        auto migration_database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
        auto& migration_control = migration_database->control;
        auto legacy = std::make_unique<CWallet>(m_node.chain.get(), "legacy-monitor", std::move(migration_database));
        bilingual_str error;
        std::vector<bilingual_str> warnings;
        BOOST_REQUIRE(legacy->PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
        BOOST_CHECK(legacy->PQGroupAuthenticationPending());
        migration_control.fault = faults[i].first;
        // Migration only writes the certificate when its native anchor exists.
        migration_control.record = faults[i].first == EncryptionFault::WRITE
            ? DBKeys::PQGROUP_MONITORING : faults[i].second;
        BOOST_CHECK_THROW(legacy->Unlock(OLD_PASSPHRASE), std::runtime_error);
        BOOST_CHECK(legacy->IsLocked());
        BOOST_CHECK(!legacy->PQGroupUnlockFailed());
        BOOST_CHECK(legacy->PQGroupAuthenticationPending());
        BOOST_CHECK(!WITH_LOCK(legacy->cs_wallet, return legacy->HasMercaturaPQPlaintextSeed()));
        BOOST_CHECK(!legacy->GetDatabase().MakeBatch()->Exists(DBKeys::PQGROUP_MONITORING));
        BOOST_REQUIRE(legacy->Unlock(OLD_PASSPHRASE));
        BOOST_REQUIRE(legacy->Lock());
        legacy.reset();

        CWallet restarted(m_node.chain.get(), "migrated-monitor", OpenEncryptionDatabase(path));
        BOOST_REQUIRE(restarted.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
        BOOST_CHECK(restarted.IsLocked());
        BOOST_CHECK(!restarted.PQGroupAuthenticationPending());
        BOOST_CHECK(restarted.IsMine(*destination));
        BOOST_CHECK(!restarted.GetNewPQGroupDestination("locked"));
        LOCK(restarted.cs_wallet);
        BOOST_CHECK(!restarted.HasMercaturaPQPlaintextSeed());
        BOOST_CHECK_EQUAL(restarted.GetMercaturaPQKeyLocatorCount(), 1U);
        BOOST_CHECK_EQUAL(restarted.GetMercaturaPQState().next_internal_index, 1U);
        BOOST_CHECK(!restarted.GetDatabase().MakeBatch()->Exists(DBKeys::MERCATURA_PQ_SEED));
    }
}

// Capture every logical record, including unknown records, without exposing keys
// or seed material in test output.
static std::map<std::vector<std::byte>, std::vector<std::byte>> LogicalRecords(CWallet& wallet)
{
    auto batch = wallet.GetDatabase().MakeBatch();
    auto cursor = batch->GetNewCursor();
    DataStream key, value;
    std::map<std::vector<std::byte>, std::vector<std::byte>> records;
    while (cursor->Next(key, value) == DatabaseCursor::Status::MORE)
        records.emplace(std::vector<std::byte>{key.begin(), key.end()}, std::vector<std::byte>{value.begin(), value.end()});
    return records;
}

BOOST_FIXTURE_TEST_CASE(native_issuance_failure_is_atomic, AddressBookSetup)
{
    const std::vector<std::pair<EncryptionFault, std::string>> faults{
        {EncryptionFault::MAKE_BATCH_THROW, {}},
        {EncryptionFault::BEGIN, {}},
        {EncryptionFault::BEGIN_THROW, {}},
        {EncryptionFault::WRITE, DBKeys::MERCATURA_PQ_KEY_LOCATOR},
        {EncryptionFault::WRITE_THROW, DBKeys::MERCATURA_PQ_KEY_LOCATOR},
        {EncryptionFault::WRITE, DBKeys::MERCATURA_PQ_STATE},
        {EncryptionFault::WRITE_THROW, DBKeys::MERCATURA_PQ_STATE},
        {EncryptionFault::COMMIT, {}},
        // Inject before the real COMMIT; this does not model an ambiguous
        // exception after a successful durable commit.
        {EncryptionFault::COMMIT_THROW, {}},
        {EncryptionFault::ABORT_THROW, DBKeys::MERCATURA_PQ_STATE},
    };
    for (const bool encrypted : {false, true}) {
        for (const bool existing : {false, true}) {
            for (const bool internal : {false, true}) {
                for (size_t i = 0; i < faults.size(); ++i) {
                    const auto path = m_path_root / fs::u8path(strprintf("native-atomic-%d-%d-%d-%d", encrypted, existing, internal, i));
                    auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
                    auto& control = database->control;
                    auto owner = std::make_unique<CWallet>(m_node.chain.get(), "native-atomic", std::move(database));
                    CTxDestination issued, next, grouped;
                    std::vector<CScript> original_scripts;
                    {
                        LOCK(owner->cs_wallet);
                        owner->SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
                        BOOST_REQUIRE(owner->InitializeMercaturaPQWallet());
                        if (existing) {
                            BOOST_REQUIRE(owner->GetNewMercaturaPQDestination(false));
                            BOOST_REQUIRE(owner->GetNewMercaturaPQDestination(true));
                        }
                        if (encrypted) {
                            BOOST_REQUIRE(owner->EncryptWallet(OLD_PASSPHRASE));
                            BOOST_REQUIRE(owner->Unlock(OLD_PASSPHRASE));
                        }
                        const auto state = owner->GetMercaturaPQState();
                        original_scripts = owner->GetMercaturaPQScriptPubKeys();
                        const auto before = LogicalRecords(*owner);
                        MercaturaPQKeyCommitment commitment;
                        BOOST_REQUIRE(owner->WithMercaturaPQMasterSeed([&](const CKeyingMaterial& seed) {
                            auto child = DeriveMercaturaPQChildSeed(std::span<const unsigned char, 32>{seed.data(), 32},
                                Params().GetConsensus().hashGenesisBlock, state.account, internal ? 1 : 0,
                                internal ? state.next_internal_index : state.next_external_index);
                            if (!child) return false;
                            mercaweave::KeyPair key(*child);
                            memory_cleanse(child->data(), child->size());
                            return ComputeMercaturaPQKeyCommitmentV1(commitment, key.pk);
                        }));
                        const CTxDestination expected{WitnessV2MercaturaPQ{uint256{std::span<const unsigned char>{commitment}}}};
                        control.fault = faults[i].first;
                        control.record = faults[i].second;
                        const bool throws = control.fault == EncryptionFault::MAKE_BATCH_THROW ||
                            control.fault == EncryptionFault::BEGIN_THROW || control.fault == EncryptionFault::WRITE_THROW ||
                            control.fault == EncryptionFault::COMMIT_THROW || control.fault == EncryptionFault::ABORT_THROW;
                        if (throws) BOOST_CHECK_THROW(owner->GetNewMercaturaPQDestination(internal), std::runtime_error);
                        else BOOST_CHECK(!owner->GetNewMercaturaPQDestination(internal));
                        BOOST_CHECK_EQUAL(control.hits, 1U);
                        BOOST_CHECK(LogicalRecords(*owner) == before);
                        BOOST_CHECK(owner->GetMercaturaPQScriptPubKeys() == original_scripts);
                        BOOST_CHECK(!owner->IsMine(expected));
                        BOOST_CHECK(!owner->GetMercaturaPQKeyLocator(commitment));
                        BOOST_CHECK(owner->ValidateMercaturaPQKeyLocators());
                        BOOST_CHECK_EQUAL(owner->GetMercaturaPQState().next_external_index, state.next_external_index);
                        BOOST_CHECK_EQUAL(owner->GetMercaturaPQState().next_internal_index, state.next_internal_index);
                        BOOST_CHECK_EQUAL(owner->HasEncryptionKeys(), encrypted);
                        BOOST_CHECK(!owner->IsLocked());
                        // Retry in the same process proves the transaction and write
                        // semaphore were released, and the failed index is reusable.
                        const auto retry = owner->GetNewMercaturaPQDestination(internal);
                        BOOST_REQUIRE(retry);
                        BOOST_CHECK(*retry == expected);
                        issued = *retry;
                        const auto following = owner->GetNewMercaturaPQDestination(internal);
                        BOOST_REQUIRE(following);
                        BOOST_CHECK(*following != issued);
                        next = *following;
                        BOOST_CHECK_EQUAL(owner->GetMercaturaPQState().next_external_index, state.next_external_index + (internal ? 0U : 2U));
                        BOOST_CHECK_EQUAL(owner->GetMercaturaPQState().next_internal_index, state.next_internal_index + (internal ? 2U : 0U));
                        // A subsequent certificate must reference a durable anchor.
                        const auto group = owner->GetNewPQGroupDestination("after-native-failure");
                        BOOST_REQUIRE(group);
                        grouped = *group;
                    }
                    owner.reset();
                    CWallet reloaded(m_node.chain.get(), "native-atomic-reloaded", OpenEncryptionDatabase(path));
                    bilingual_str error;
                    std::vector<bilingual_str> warnings;
                    BOOST_REQUIRE(reloaded.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
                    LOCK(reloaded.cs_wallet);
                    BOOST_CHECK_EQUAL(reloaded.IsLocked(), encrypted);
                    BOOST_CHECK(reloaded.IsMine(issued));
                    BOOST_CHECK(reloaded.IsMine(next));
                    BOOST_CHECK(reloaded.IsMine(grouped));
                    for (const auto& script : original_scripts) BOOST_CHECK(reloaded.IsMine(script));
                    BOOST_CHECK(reloaded.ValidateMercaturaPQKeyLocators());
                    if (encrypted) BOOST_REQUIRE(reloaded.Unlock(OLD_PASSPHRASE));
                    const auto after_restart = reloaded.GetNewMercaturaPQDestination(internal);
                    BOOST_REQUIRE(after_restart);
                    BOOST_CHECK(*after_restart != issued && *after_restart != next);
                }
            }
        }
    }
}

BOOST_FIXTURE_TEST_CASE(group_plaintext_sqlite_migration_boundaries, AddressBookSetup)
{
    const std::vector<std::pair<EncryptionFault, std::string>> faults{
        {EncryptionFault::NONE, {}},
        {EncryptionFault::BEGIN, {}},
        {EncryptionFault::WRITE, DBKeys::PQGROUP_MONITORING},
        {EncryptionFault::WRITE, DBKeys::MERCATURA_PQ_KEY_LOCATOR},
        {EncryptionFault::WRITE, DBKeys::MERCATURA_PQ_STATE},
        {EncryptionFault::WRITE, DBKeys::VERSION},
        {EncryptionFault::WRITE, DBKeys::TX},
        {EncryptionFault::WRITE, DBKeys::ORDERPOSNEXT},
        {EncryptionFault::WRITE, DBKeys::FLAGS},
        {EncryptionFault::COMMIT, {}},
        {EncryptionFault::WRITE_THROW, DBKeys::PQGROUP_MONITORING},
        {EncryptionFault::WRITE_THROW, DBKeys::MERCATURA_PQ_KEY_LOCATOR},
        {EncryptionFault::WRITE_THROW, DBKeys::MERCATURA_PQ_STATE},
        {EncryptionFault::COMMIT_THROW, {}},
    };
    for (size_t i = 0; i < faults.size(); ++i) {
        const auto path = m_path_root / fs::u8path(strprintf("plaintext-monitoring-%d", i));
        CTxDestination destination;
        {
            CWallet owner(m_node.chain.get(), "legacy-plaintext", OpenEncryptionDatabase(path));
            LOCK(owner.cs_wallet);
            owner.SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET);
            BOOST_REQUIRE(owner.InitializeMercaturaPQWallet());
            const auto issued = owner.GetNewPQGroupDestination("legacy");
            BOOST_REQUIRE(issued);
            destination = *issued;
            auto batch = owner.GetDatabase().MakeBatch();
            BOOST_REQUIRE(batch->Erase(DBKeys::PQGROUP_MONITORING));
            BOOST_REQUIRE(batch->ErasePrefix((DataStream{} << DBKeys::MERCATURA_PQ_KEY_LOCATOR)));
            auto state = owner.GetMercaturaPQState();
            state.next_internal_index = 0;
            BOOST_REQUIRE(batch->Write(DBKeys::MERCATURA_PQ_STATE, state));
            BOOST_REQUIRE(batch->Write(DBKeys::VERSION, int{10000}));
            CMutableTransaction transaction;
            transaction.vin.emplace_back(COutPoint{Txid::FromUint256(uint256::ONE), 0});
            transaction.vout.emplace_back(100, GetScriptForDestination(destination));
            CWalletTx wtx{MakeTransactionRef(transaction), TxStateInactive{}};
            wtx.nOrderPos = -1;
            BOOST_REQUIRE(WalletBatch(owner.GetDatabase()).WriteTx(wtx));
        }
        auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
        auto& control = database->control;
        auto legacy = std::make_unique<CWallet>(m_node.chain.get(), "plaintext", std::move(database));
        const auto before = LogicalRecords(*legacy);
        control.fault = faults[i].first;
        control.record = faults[i].second;
        bilingual_str error;
        std::vector<bilingual_str> warnings;
        const auto result = legacy->PopulateWalletFromDB(error, warnings);
        if (faults[i].first != EncryptionFault::NONE) {
            BOOST_CHECK(result != DBErrors::LOAD_OK);
            BOOST_CHECK_EQUAL(control.hits, 1U);
            BOOST_CHECK(LogicalRecords(*legacy) == before);
            BOOST_CHECK(legacy->GetPQGroupScripts().empty());
            BOOST_CHECK_EQUAL(WITH_LOCK(legacy->cs_wallet, return legacy->GetMercaturaPQKeyLocatorCount()), 0U);
        } else {
            BOOST_REQUIRE(result == DBErrors::LOAD_OK);
            BOOST_CHECK(legacy->IsMine(destination));
        }
        legacy.reset();
        CWallet restarted(m_node.chain.get(), "restart", OpenEncryptionDatabase(path));
        BOOST_REQUIRE(restarted.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
        BOOST_CHECK(restarted.IsMine(destination));
        LOCK(restarted.cs_wallet);
        BOOST_CHECK_EQUAL(restarted.GetMercaturaPQKeyLocatorCount(), 1U);
        BOOST_CHECK_EQUAL(restarted.GetMercaturaPQState().next_internal_index, 1U);
        // No subsequent migration transaction or certificate regeneration.
        const auto after = restarted.GetNewMercaturaPQDestination(true);
        BOOST_REQUIRE(after);
        BOOST_CHECK_EQUAL(restarted.GetMercaturaPQState().next_internal_index, 2U);
    }
}

BOOST_FIXTURE_TEST_CASE(group_sqlite_authenticated_prefix_recovery, AddressBookSetup)
{
    for (int scenario = 0; scenario < 12; ++scenario) {
        const auto path = m_path_root / fs::u8path(strprintf("prefix-recovery-%d", scenario));
        CTxDestination destination;
        {
            CWallet owner(m_node.chain.get(), "prefix-owner", OpenEncryptionDatabase(path));
            LOCK(owner.cs_wallet);
            owner.SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
            BOOST_REQUIRE(owner.InitializeMercaturaPQWallet());
            BOOST_REQUIRE(owner.GetNewPQGroupDestination("first"));
            WalletBatch batch(owner.GetDatabase());
            PQGroupMonitoring certificate;
            BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Read(DBKeys::PQGROUP_MONITORING, certificate));
            auto issued = owner.GetNewPQGroupDestination("appended");
            BOOST_REQUIRE(issued);
            destination = *issued;
            if (scenario == 0) {
                for (int address = 0; address < 64; ++address) {
                    const auto rollover = owner.GetNewPQGroupDestination("rollover");
                    BOOST_REQUIRE(rollover);
                    destination = *rollover;
                }
            }
            if (scenario == 1) certificate.signature[0] ^= 1;
            if (scenario == 2) certificate.public_key[0] ^= 1;
            BOOST_REQUIRE(batch.WritePQGroupMonitoring(certificate));
            PQGroupRecords records;
            BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Read(DBKeys::PQGROUP_RECORDS, records));
            if (scenario == 3) records.mac[0] ^= 1;
            if (scenario == 4) records.genesis[0] ^= 1;
            if (scenario == 3 || scenario == 4) BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Write(DBKeys::PQGROUP_RECORDS, records));
            if (scenario == 6 || scenario == 9) {
                records.issued[scenario == 6 ? 0 : 1].nonce[0] ^= 1;
                BOOST_REQUIRE(owner.WithMercaturaPQMasterSeed([&](const CKeyingMaterial& seed) {
                    records.mac = records.Authenticate(seed);
                    return true;
                }));
                BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Write(DBKeys::PQGROUP_RECORDS, records));
            }
            if (scenario == 7) BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Erase(DBKeys::PQGROUP_REQUIRED));
            if (scenario == 8) {
                auto cursor_batch = owner.GetDatabase().MakeBatch();
                DataStream prefix;
                prefix << DBKeys::MERCATURA_PQ_KEY_LOCATOR;
                auto cursor = cursor_batch->GetNewPrefixCursor(prefix);
                DataStream key, value;
                BOOST_REQUIRE(cursor->Next(key, value) == DatabaseCursor::Status::MORE);
                cursor.reset();
                MercaturaPQKeyLocator locator;
                value >> locator;
                ++locator.index;
                auto state = owner.GetMercaturaPQState();
                ++state.next_internal_index;
                BOOST_REQUIRE(cursor_batch->Write(DBKeys::MERCATURA_PQ_STATE, state));
                DataStream encoded_locator;
                encoded_locator << locator;
                BOOST_REQUIRE(cursor_batch->Write(std::span<const std::byte>{key}, std::span<const std::byte>{encoded_locator}));
            }
            if (scenario == 10) BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Erase(DBKeys::PQGROUP_RECORDS));
            if (scenario == 11) {
                BOOST_REQUIRE(owner.EncryptWallet(OLD_PASSPHRASE));
                BOOST_REQUIRE(batch.WritePQGroupMonitoring(certificate));
            }
            if (scenario == 5) BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Write(std::make_pair(DBKeys::TX, Txid{}), uint8_t{0}));
        }
        auto wallet = std::make_unique<CWallet>(m_node.chain.get(), "recovered", OpenEncryptionDatabase(path));
        const auto before = LogicalRecords(*wallet);
        bilingual_str error;
        std::vector<bilingual_str> warnings;
        const auto result = wallet->PopulateWalletFromDB(error, warnings);
        if (scenario != 0) {
            BOOST_CHECK(result != DBErrors::LOAD_OK);
            BOOST_CHECK(LogicalRecords(*wallet) == before);
        } else {
            BOOST_REQUIRE(result == DBErrors::LOAD_OK);
            BOOST_CHECK(wallet->IsMine(destination));
            BOOST_CHECK(LogicalRecords(*wallet) != before);
            wallet.reset();
            CWallet restarted(m_node.chain.get(), "recovered-again", OpenEncryptionDatabase(path));
            const auto migrated = LogicalRecords(restarted);
            BOOST_REQUIRE(restarted.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
            BOOST_CHECK(LogicalRecords(restarted) == migrated);
            BOOST_CHECK(restarted.IsMine(destination));
        }
    }
}

BOOST_FIXTURE_TEST_CASE(group_rollback_recovery_resets_cursor_atomically, AddressBookSetup)
{
    const std::vector<EncryptionFault> faults{
        EncryptionFault::WRITE, EncryptionFault::WRITE_THROW, EncryptionFault::COMMIT,
    };
    for (size_t i = 0; i < faults.size() * 2; ++i) {
        const auto path = m_path_root / fs::u8path(strprintf("rollback-cursor-%d", i));
        CTxDestination destination;
        {
            CWallet owner(m_node.chain.get(), "cursor-owner", OpenEncryptionDatabase(path));
            LOCK(owner.cs_wallet);
            owner.SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
            BOOST_REQUIRE(owner.InitializeMercaturaPQWallet());
            BOOST_REQUIRE(owner.GetNewPQGroupDestination("certified"));
            PQGroupMonitoring certificate;
            BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Read(DBKeys::PQGROUP_MONITORING, certificate));
            const auto appended = owner.GetNewPQGroupDestination("rollback-appended");
            BOOST_REQUIRE(appended);
            destination = *appended;
            WalletBatch batch(owner.GetDatabase());
            if (i < faults.size()) {
                BOOST_REQUIRE(batch.WritePQGroupMonitoring(certificate));
            } else {
                BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Erase(DBKeys::PQGROUP_MONITORING));
            }
            CBlockLocator locator;
            locator.vHave.push_back(Params().GetConsensus().hashGenesisBlock);
            BOOST_REQUIRE(batch.WritePQGroupCatchup(locator));
        }
        auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
        auto& control = database->control;
        auto wallet = std::make_unique<CWallet>(m_node.chain.get(), "cursor-recovery", std::move(database));
        const auto before = LogicalRecords(*wallet);
        control.fault = faults[i % faults.size()];
        control.record = faults[i % faults.size()] == EncryptionFault::COMMIT ? "" : "mercaturapqgroupcatchup";
        bilingual_str error;
        std::vector<bilingual_str> warnings;
        BOOST_CHECK(wallet->PopulateWalletFromDB(error, warnings) != DBErrors::LOAD_OK);
        BOOST_CHECK_EQUAL(control.hits, 1U);
        BOOST_CHECK(LogicalRecords(*wallet) == before);
        BOOST_CHECK(wallet->GetPQGroupScripts().empty());
        wallet.reset();
        CWallet recovered(m_node.chain.get(), "cursor-retry", OpenEncryptionDatabase(path));
        BOOST_REQUIRE(recovered.PopulateWalletFromDB(error, warnings) == DBErrors::LOAD_OK);
        BOOST_CHECK(recovered.IsMine(destination));
        CBlockLocator locator;
        BOOST_REQUIRE(WalletBatch(recovered.GetDatabase()).ReadPQGroupCatchup(locator));
        BOOST_CHECK(locator.IsNull());
    }
}

BOOST_FIXTURE_TEST_CASE(group_monitoring_rejects_unpublished_native_locator, AddressBookSetup)
{
    const auto path = m_path_root / "unpublished-native-locator";
    CWallet owner(m_node.chain.get(), "unpublished-native", OpenEncryptionDatabase(path));
    LOCK(owner.cs_wallet);
    owner.SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
    BOOST_REQUIRE(owner.InitializeMercaturaPQWallet());
    MercaturaPQKeyCommitment commitment;
    BOOST_REQUIRE(owner.WithMercaturaPQMasterSeed([&](const CKeyingMaterial& seed) {
        auto child = DeriveMercaturaPQChildSeed(std::span<const unsigned char, 32>{seed.data(), 32},
            Params().GetConsensus().hashGenesisBlock, 0, 0, 0);
        if (!child) return false;
        mercaweave::KeyPair key(*child);
        memory_cleanse(child->data(), child->size());
        return ComputeMercaturaPQKeyCommitmentV1(commitment, key.pk);
    }));
    // Model an unpublished locator left in memory after a native issuance error.
    // Its key derives correctly, but the authoritative counter never advanced.
    BOOST_REQUIRE(owner.LoadMercaturaPQKeyLocator(commitment, MercaturaPQKeyLocator{0, 0, 0}));
    BOOST_CHECK(!owner.ValidateMercaturaPQKeyLocators());
    const auto before = LogicalRecords(owner);
    BOOST_CHECK(!owner.GetNewPQGroupDestination("invalid-anchor"));
    BOOST_CHECK(LogicalRecords(owner) == before);
    BOOST_CHECK(owner.GetPQGroupScripts().empty());
}

BOOST_FIXTURE_TEST_CASE(group_recovery_commit_failure_disconnects_without_wallet_lock, AddressBookSetup)
{
    const auto path = m_path_root / "recovery-commit-failure";
    {
        CWallet owner(m_node.chain.get(), "recovery-owner", OpenEncryptionDatabase(path));
        LOCK(owner.cs_wallet);
        owner.SetWalletFlag(WALLET_FLAG_DESCRIPTORS | WALLET_FLAG_BLANK_WALLET | WALLET_FLAG_LAST_HARDENED_XPUB_CACHED);
        BOOST_REQUIRE(owner.InitializeMercaturaPQWallet());
        const auto destination = owner.GetNewPQGroupDestination("legacy");
        BOOST_REQUIRE(destination);
        CMutableTransaction transaction;
        transaction.vin.emplace_back(COutPoint{Txid::FromUint256(uint256::ONE), 0});
        transaction.vout.emplace_back(100, GetScriptForDestination(*destination));
        CWalletTx wtx{MakeTransactionRef(transaction), TxStateInactive{}};
        BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Write(std::make_pair(DBKeys::TX, Txid{}), wtx));
        BOOST_REQUIRE(owner.GetDatabase().MakeBatch()->Erase(DBKeys::PQGROUP_MONITORING));
    }
    auto database = std::make_unique<EncryptionFaultDatabase>(OpenEncryptionDatabase(path));
    auto& control = database->control;
    WalletContext context;
    context.chain = m_node.chain.get();
    context.args = m_node.args;
    control.fault = EncryptionFault::COMMIT;
    bilingual_str error;
    std::vector<bilingual_str> warnings;
    auto wallet = CWallet::LoadExisting(context, "recovery-failure", std::move(database), error, warnings);
    BOOST_CHECK(!wallet);
    BOOST_CHECK(!error.empty());
    CWallet inspected(m_node.chain.get(), "recovery-inspection", OpenEncryptionDatabase(path));
    BOOST_CHECK(!inspected.GetDatabase().MakeBatch()->Exists(DBKeys::PQGROUP_MONITORING));
}

BOOST_AUTO_TEST_SUITE_END()
} // namespace wallet
