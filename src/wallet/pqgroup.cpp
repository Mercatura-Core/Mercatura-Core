// Copyright (c) 2026 The Mercatura Core developers
// Distributed under the MIT software license, see the accompanying file COPYING.
#include <wallet/pqgroup.h>
#include <wallet/coincontrol.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>
#include <chainparams.h>
#include <crypto/hmac_sha3_384.h>
#include <crypto/mercatura_pqderive.h>
#include <random.h>
#include <consensus/mercaweave.h>
#include <interfaces/chain.h>
#include <script/pqgroup_psbt.h>
#include <support/cleanse.h>
#include <util/strencodings.h>

#include <limits>

namespace wallet {
std::shared_ptr<const mercaweave::IsolatedExecution> CWallet::PQGroupExecution() const
{
    AssertLockHeld(cs_wallet);
    if (m_group_execution) return m_group_execution; // Guarded in-process fixtures only.
    if (!Params().GetConsensus().nMercaWeaveHeight || !m_chain) return {};
    const auto height = m_chain->getHeight();
    return height ? mercaweave::IsolatedExecution::ForConsensus(Params().GetConsensus(), *height) : nullptr;
}

bool CWallet::MercaWeaveAvailable() const
{
    LOCK(cs_wallet);
    return HasMercaturaPQState() && !IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS) && bool(PQGroupExecution());
}

bool CWallet::MercaWeaveActive() const
{
    LOCK(cs_wallet);
    return bool(PQGroupExecution());
}

util::Result<CTxDestination> CWallet::GetNewPQGroupDestination(
    const std::string& label, uint32_t account, uint8_t purpose)
{
    LOCK(cs_wallet);
    if (!MercaWeaveAvailable()) return util::Error{Untranslated("MercaWeave is unavailable: activation and authenticated wallet support are required")};
    if (IsLocked()) return util::Error{Untranslated("Unlock the wallet before deriving a grouped PQ address")};
    const auto record = IssuePQGroupAddress(account, purpose);
    if (!record) return util::Error{Untranslated("Unable to issue grouped PQ address: invalid purpose, exhausted range, or database failure")};
    CTxDestination destination;
    if (!ExtractDestination(record->Script(m_pq_group_records->genesis), destination)) {
        return util::Error{Untranslated("Invalid grouped PQ destination")};
    }
    if (purpose != 1 && !SetAddressBook(destination, label, AddressPurpose::RECEIVE)) {
        return util::Error{Untranslated("Address issued, but saving its address book entry failed; the address will not be reused")};
    }
    return destination;
}

namespace {
using namespace mercaweave;
constexpr std::string_view MONITORING_CONTEXT{"Mercatura/PQGroupMonitoring/v1"};
struct Wipe { void* data; size_t size; ~Wipe() { memory_cleanse(data,size); } };
B32 Network()
{
    B32 value;
    const auto& hash = Params().GetConsensus().hashGenesisBlock;
    std::copy(hash.begin(),hash.end(),value.begin()); return value;
}
PQGroupRecord DeriveRecord(std::span<const unsigned char> seed, B32 genesis,
                           uint32_t account, uint8_t purpose, uint32_t group, uint32_t address)
{
    if (seed.size() != 32) throw Failure(Error::Context);
    B32 master; std::copy(seed.begin(),seed.end(),master.begin()); Wipe clean_master{master.data(),master.size()};
    auto child = Derive(master,genesis,account,purpose,group); Wipe clean_child{child.data(),child.size()};
    mercaweave::KeyPair key(child);
    return {account,purpose,group,address,key.pk,Derive(master,genesis,account,purpose,group,address)};
}
}
bool CWallet::LoadPQGroupMonitoring(const PQGroupMonitoring& monitoring)
{
    AssertLockHeld(cs_wallet);
    if (m_pq_group_monitoring || monitoring.version != 1) return false;
    m_pq_group_monitoring = monitoring;
    return true;
}

bool CWallet::VerifyPQGroupMonitoring(const PQGroupRecords& records) const
{
    AssertLockHeld(cs_wallet);
    if (!m_pq_group_monitoring || m_pq_group_monitoring->version != 1) return false;
    const auto& certificate = *m_pq_group_monitoring;
    MercaturaPQKeyCommitment commitment;
    if (!ComputeMercaturaPQKeyCommitmentV1(commitment, certificate.public_key) ||
        !HasMercaturaPQKeyCommitment(commitment)) return false;
    const auto message = mercaweave::SerializeBytes(records);
    return mercatura_mldsa65_verify(certificate.signature.data(), certificate.signature.size(),
        message.data(), message.size(), reinterpret_cast<const unsigned char*>(MONITORING_CONTEXT.data()),
        MONITORING_CONTEXT.size(), certificate.public_key.data(), certificate.public_key.size()) == 1;
}

bool CWallet::PersistPQGroupMonitoring(const PQGroupRecords& records, const CKeyingMaterial& seed)
{
    AssertLockHeld(cs_wallet);
    if (seed.size() != 32 || !m_mercatura_pq_state) return false;
    // Reuse an independently stored native PQ public commitment as the trust
    // anchor. Group-only wallets reserve one internal native key atomically.
    auto locators = m_mercatura_pq_key_locators;
    auto state = *m_mercatura_pq_state;
    const bool reserve_anchor = locators.empty();
    if (reserve_anchor && state.next_internal_index == std::numeric_limits<uint32_t>::max()) return false;
    const MercaturaPQKeyLocator locator = reserve_anchor
        ? MercaturaPQKeyLocator{state.account, 1, state.next_internal_index}
        : locators.begin()->second;
    auto child = DeriveMercaturaPQChildSeed(std::span<const unsigned char, 32>{seed.data(), 32},
        Params().GetConsensus().hashGenesisBlock, locator.account, locator.branch, locator.index);
    if (!child) return false;
    Wipe clean_child{child->data(), child->size()};
    mercaweave::KeyPair key(*child);
    MercaturaPQKeyCommitment commitment;
    if (!ComputeMercaturaPQKeyCommitmentV1(commitment, key.pk)) return false;
    if (reserve_anchor) {
        locators.emplace(commitment, locator);
        ++state.next_internal_index;
    } else if (commitment != locators.begin()->first) {
        return false;
    }
    PQGroupMonitoring certificate;
    certificate.public_key = key.pk;
    const auto message = mercaweave::SerializeBytes(records);
    mercaweave::B32 randomness;
    Wipe clean_randomness{randomness.data(), randomness.size()};
    GetStrongRandBytes(randomness);
    if (mercatura_mldsa65_sign(certificate.signature.data(), certificate.signature.size(),
        message.data(), message.size(), reinterpret_cast<const unsigned char*>(MONITORING_CONTEXT.data()),
        MONITORING_CONTEXT.size(), randomness.data(), randomness.size(), key.sk.data(), key.sk.size()) != 1) return false;
    WalletBatch batch(GetDatabase());
    if (!batch.TxnBegin()) return false;
    const auto flags = GetWalletFlags() | WALLET_FLAG_MERCAWEAVE;
    if (!batch.WriteWalletFlags(flags) || !batch.WritePQGroupRecords(records) ||
        !batch.WritePQGroupMonitoring(certificate) ||
        (reserve_anchor && (!batch.WriteMercaturaPQKeyLocator(commitment, locator) ||
                            !batch.WriteMercaturaPQState(state))) || !batch.TxnCommit()) {
        batch.TxnAbort();
        return false;
    }
    m_wallet_flags = flags;
    m_mercatura_pq_key_locators.swap(locators);
    m_mercatura_pq_state = state;
    m_pq_group_monitoring = certificate;
    return true;
}

bool PQGroupRecords::StructurallyValid() const
{
    if (version != 1 || derivation != 1 || issued.size() > MAX_RECORDS) return false;
    std::map<std::pair<uint32_t,uint8_t>,uint32_t> next;
    std::set<CScript> scripts;
    for (const auto& record : issued) {
        if (record.purpose > 2 || record.address >= 64) return false;
        auto& sequence = next[{record.account,record.purpose}];
        if (record.group != sequence / 64 || record.address != sequence % 64 ||
            !scripts.insert(record.Script(genesis)).second) return false;
        ++sequence;
    }
    return true;
}
mercaweave::H48 PQGroupRecords::Authenticate(std::span<const unsigned char> seed) const
{
    static constexpr std::string_view records_authentication_domain{"Mercatura/PQGroupCWalletRecords/v1"};
    mercaweave::Writer metadata;
    metadata << version << derivation << genesis << issued;
    mercaweave::H48 result;
    CHMAC_SHA3_384(seed.data(),seed.size())
        .Write({reinterpret_cast<const unsigned char*>(records_authentication_domain.data()),records_authentication_domain.size()})
        .Write(metadata.bytes).Finalize(result);
    return result;
}
bool CWallet::AuthenticatePQGroups(const CKeyingMaterial& seed)
{
    AssertLockHeld(cs_wallet);
    if (!m_pq_group_records) return true;
    decltype(m_pq_group_index) staged_index;
    const auto& records = *m_pq_group_records;
    if ((m_group_execution && records.genesis != m_group_execution->Genesis()) ||
        records.genesis != Network() || !records.StructurallyValid() || seed.size() != 32 ||
        !TimingResistantEqual(records.Authenticate(seed),records.mac)) return false;
    try {
        for (size_t i = 0; i < records.issued.size(); ++i) {
            const auto& record = records.issued[i];
            if (DeriveRecord(seed,records.genesis,record.account,record.purpose,record.group,record.address) != record)
                return false;
            staged_index.emplace(record.Script(records.genesis),i);
        }
    } catch (const mercaweave::Failure&) { return false; }
    // Only a successful seed/MAC/derivation check may establish durable public
    // monitoring. Never sign or repair arbitrary loaded metadata.
    if (!m_pq_group_monitoring && !PersistPQGroupMonitoring(records, seed))
        throw std::runtime_error("Unable to persist PQ group public monitoring migration; wallet remains locked.");
    if (!VerifyPQGroupMonitoring(records)) return false;
    // Public monitoring never replaces private authority: independently bind
    // the certificate's native signer back to this decrypted seed on unlock.
    MercaturaPQKeyCommitment signer;
    if (!ComputeMercaturaPQKeyCommitmentV1(signer, m_pq_group_monitoring->public_key)) return false;
    const auto locator = GetMercaturaPQKeyLocator(signer);
    if (!locator) return false;
    auto child = DeriveMercaturaPQChildSeed(std::span<const unsigned char, 32>{seed.data(), 32},
        Params().GetConsensus().hashGenesisBlock, locator->account, locator->branch, locator->index);
    if (!child) return false;
    Wipe clean_child{child->data(), child->size()};
    mercaweave::KeyPair key(*child);
    if (key.pk != m_pq_group_monitoring->public_key) return false;
    // Ownership and the output index are published together under cs_wallet.
    // Retain the previous state if refreshing outputs throws (e.g. allocation).
    auto previous_txos = m_txos;
    const bool previously_verified = m_pq_group_verified;
    m_pq_group_index.swap(staged_index);
    m_pq_group_verified = true;
    try {
        RefreshAllTXOs();
    } catch (...) {
        // RefreshAllTXOs only inserts; remove any entries added before failure.
        std::erase_if(m_txos, [&](const auto& entry) { return !previous_txos.contains(entry.first); });
        m_pq_group_index.swap(staged_index);
        m_pq_group_verified = previously_verified;
        throw;
    }
    MarkDirty();
    // Publish only after authentication and output indexing have committed.
    // Relocking retains this public ownership; repeated unlocks need no refresh.
    if (!previously_verified) NotifyOwnershipChanged();
    return true;
}
bool CWallet::LoadPQGroupRecords(const PQGroupRecords& records)
{
    AssertLockHeld(cs_wallet);
    if ((!m_group_execution && !IsWalletFlagSet(WALLET_FLAG_MERCAWEAVE)) || m_pq_group_records || !records.StructurallyValid() ||
        (m_group_execution && records.genesis != m_group_execution->Genesis()) || records.genesis != Network() ||
        !HasMercaturaPQState()) return false;
    m_pq_group_records = records;
    // A missing legacy cursor requires recovery from activation, not the
    // ordinary wallet tip, which may have advanced past unrecognized deposits.
    WalletBatch batch(GetDatabase());
    CBlockLocator locator;
    if (batch.ReadPQGroupCatchup(locator)) m_pq_group_catchup_locator = std::move(locator);
    m_pq_group_catchup_pending = true;
    // The record contains issued ranges, not a trustworthy creation timestamp.
    // A conservative birthday preserves rescan recovery of every known range.
    MaybeUpdateBirthTime(0);
    if (!m_mercatura_pq_master_seed.empty()) return AuthenticatePQGroups(m_mercatura_pq_master_seed);
    if (m_pq_group_monitoring) {
        if (!VerifyPQGroupMonitoring(records)) return false;
        for (size_t i = 0; i < records.issued.size(); ++i)
            m_pq_group_index.emplace(records.issued[i].Script(records.genesis), i);
        m_pq_group_verified = true;
    }
    // Legacy encrypted wallets migrate once on successful ordinary unlock.
    // Subsequent locked startups verify the public certificate before tx load.
    return true;
}
std::optional<PQGroupRecord> CWallet::IssuePQGroupAddress(uint32_t account, uint8_t purpose)
{
    LOCK(cs_wallet);
    const auto execution = PQGroupExecution();
    if (!execution || execution->Genesis() != Network() || purpose > 2 ||
        IsWalletFlagSet(WALLET_FLAG_DISABLE_PRIVATE_KEYS) || m_mercatura_pq_master_seed.size() != 32) return {};
    if (m_pq_group_records && !m_pq_group_verified) return {};
    PQGroupRecords staged = m_pq_group_records.value_or(PQGroupRecords{});
    staged.genesis = Network();
    if (staged.issued.size() >= PQGroupRecords::MAX_RECORDS) return {};
    uint32_t sequence{0};
    for (const auto& record : staged.issued) if (record.account == account && record.purpose == purpose) ++sequence;
    auto record = DeriveRecord(m_mercatura_pq_master_seed,staged.genesis,account,purpose,sequence / 64,sequence % 64);
    staged.issued.push_back(record);
    staged.mac = staged.Authenticate(m_mercatura_pq_master_seed);
    // Allocate the complete public index before committing durable metadata.
    // A failed allocation must not leave a committed issued record without its
    // in-memory ownership entry, or consume an address while returning failure.
    auto staged_index = m_pq_group_index;
    if (!staged_index.emplace(record.Script(staged.genesis),staged.issued.size()-1).second) return {};
    if (!PersistPQGroupMonitoring(staged, m_mercatura_pq_master_seed)) return {};
    m_pq_group_records = std::move(staged);
    m_pq_group_index.swap(staged_index);
    m_pq_group_verified = true;
    MaybeUpdateBirthTime(GetTime());
    return record;
}
std::optional<PQGroupRecord> CWallet::GetPQGroupRecord(const CScript& script) const
{
    LOCK(cs_wallet);
    if (!m_pq_group_verified || !m_pq_group_records || m_pq_group_records->genesis != Network() ||
        (m_group_execution && m_group_execution->Genesis() != m_pq_group_records->genesis)) return {};
    const auto found = m_pq_group_index.find(script);
    return found == m_pq_group_index.end() ? std::nullopt : std::optional{m_pq_group_records->issued[found->second]};
}
bool CWallet::PQGroupAuthenticationPending() const
{
    LOCK(cs_wallet);
    return m_pq_group_records.has_value() && !m_pq_group_verified;
}
bool CWallet::PQGroupCatchupPending() const
{
    LOCK(cs_wallet);
    return m_pq_group_catchup_pending;
}
bool CWallet::PQGroupUnlockFailed() const
{
    LOCK(cs_wallet);
    return m_pq_group_unlock_failed;
}
std::string CWallet::PQGroupCatchupError() const
{
    LOCK(cs_wallet);
    return m_pq_group_catchup_error;
}

bool CWallet::IsPQGroupPending(const CScript& script) const
{
    LOCK(cs_wallet);
    if (m_pq_group_verified || !m_pq_group_records) return false;
    for (const auto& record : m_pq_group_records->issued) {
        if (record.Script(m_pq_group_records->genesis) == script) return true;
    }
    return false;
}
std::vector<CScript> CWallet::GetPQGroupScripts() const
{
    LOCK(cs_wallet);
    std::vector<CScript> result;
    if (m_pq_group_verified && m_pq_group_records && m_pq_group_records->genesis == Network() &&
        (!m_group_execution || m_group_execution->Genesis() == m_pq_group_records->genesis))
        for (const auto& [script,index] : m_pq_group_index) result.push_back(script);
    return result;
}
std::optional<mercaweave::Sizes> CWallet::EstimatePQGroupTransaction(
    const CTransaction& tx, const std::vector<CTxOut>& spent, const CCoinControl* coin_control) const
{
    LOCK(cs_wallet);
    if (!PQGroupExecution() || tx.vin.size() != spent.size()) return {};
    CMutableTransaction model(tx);
    std::map<mercaweave::PublicKey,uint32_t> anchors;
    bool grouped{false};
    for (uint32_t i = 0; i < spent.size(); ++i) {
        int version; mercaweave::Bytes program;
        if (!spent[i].scriptPubKey.IsWitnessProgram(version,program) || program.size() != 32) return {};
        model.vin[i].scriptSig.clear();
        if (version == 3) {
            const auto record = GetPQGroupRecord(spent[i].scriptPubKey);
            if (!record) return {};
            grouped = true;
            const auto [anchor,first] = anchors.emplace(record->pk,i);
            if (first) model.vin[i].scriptWitness.stack = {mercaweave::Bytes(3309),
                mercaweave::Bytes(record->pk.begin(),record->pk.end()),mercaweave::Bytes(record->nonce.begin(),record->nonce.end())};
            else { mercaweave::Writer ref; ref << anchor->second;
                model.vin[i].scriptWitness.stack = {mercaweave::Bytes(record->nonce.begin(),record->nonce.end()),ref.bytes}; }
        } else if (version == 2) model.vin[i].scriptWitness.stack = {mercaweave::Bytes(3309),mercaweave::Bytes(1952)};
        else return {};
    }
    if (!grouped) return {};
    try {
        mercaweave::Reconstruct(model,spent);
        auto sizes = mercaweave::Measure(model);
        if (coin_control) {
            for (const auto& input : model.vin) {
                if (const auto weight = coin_control->GetInputWeight(input.prevout)) {
                    const int64_t base = GetSerializeSize(input);
                    const int64_t witness = GetSerializeSize(input.scriptWitness.stack);
                    // Keep the known native satisfaction as a floor. An override
                    // has no byte/witness split, so budget it as full fee bytes.
                    sizes.fee_bytes += std::max<int64_t>(0, *weight - base - witness);
                    sizes.weight += std::max<int64_t>(0, *weight - base * WITNESS_SCALE_FACTOR - witness);
                }
            }
        }
        return sizes;
    }
    catch (const mercaweave::Failure&) { return {}; }
}
} // namespace wallet
