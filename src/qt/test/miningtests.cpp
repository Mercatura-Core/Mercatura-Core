// Copyright (c) 2026 The Mercatura Core developers
// Distributed under the MIT software license, see the accompanying file COPYING.

#include <interfaces/node.h>
#include <interfaces/wallet.h>
#include <node/kernel_notifications.h>
#include <qt/clientmodel.h>
#include <qt/miningpage.h>
#include <qt/miningsession.h>
#include <qt/optionsmodel.h>
#include <qt/platformstyle.h>
#include <qt/transactiontablemodel.h>
#include <qt/walletcontroller.h>
#include <qt/walletmodel.h>
#include <test/util/setup_common.h>
#include <util/string.h>
#include <validation.h>
#include <wallet/context.h>
#include <wallet/test/util.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>
#include <boost/signals2/connection.hpp>

#include <qt/addressbookpage.h>
#include <qt/addresstablemodel.h>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTableView>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QInputDialog>
#include <QMessageBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStandardItemModel>
#include <chainparams.h>
#include <key_io.h>
#include <wallet/mining.h>
#include <QSpinBox>
#include <QTest>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <limits>
#include <thread>

const std::function<void(const std::string&)> G_TEST_LOG_FUN{};
const std::function<std::vector<const char*>()> G_TEST_COMMAND_LINE_ARGUMENTS{};
const std::function<std::string()> G_TEST_GET_FULL_NAME{};
Q_DECLARE_METATYPE(wallet::AddressPurpose)

class MiningTests : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void pageOutlivesWalletModel()
    {
        TestingSetup setup{ChainType::REGTEST};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        bilingual_str error;
        std::vector<bilingual_str> warnings;
        auto second_wallet{wallet::CWallet::CreateNew(context, "lifetime-second", wallet::CreateMockableWalletDatabase(), wallet::WALLET_FLAG_DESCRIPTORS, error, warnings)};
        QVERIFY(second_wallet);
        QVERIFY(wallet::AddWallet(context, second_wallet));
        OptionsModel options{*node};
        QVERIFY(options.Init(error));
        auto client{std::make_unique<ClientModel>(*node, &options)};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        auto model{std::make_unique<WalletModel>(interfaces::MakeWallet(context, wallet), *client, style.get())};
        auto second_model{std::make_unique<WalletModel>(interfaces::MakeWallet(context, second_wallet), *client, style.get())};
        MiningSession session{*node, nullptr, [] { return mining::GpuDiscovery{}; }};
        MiningPage hidden{model.get()}, visible{second_model.get()};
        for (auto* page : {&hidden, &visible}) {
            page->setClientModel(client.get());
            page->setSession(&session);
        }
        hidden.hide();
        visible.show();
        auto* hidden_timer{hidden.findChild<QTimer*>(QString{}, Qt::FindDirectChildrenOnly)};
        auto* visible_timer{visible.findChild<QTimer*>(QString{}, Qt::FindDirectChildrenOnly)};
        QVERIFY(hidden_timer && visible_timer);
        QVERIFY(hidden_timer->isActive() && visible_timer->isActive());
        QVERIFY(session.start(second_model.get(), 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        const auto destination{session.stats().destination};
        // Queue a page callback before deletion, then destroy the hidden
        // model while both pages and the other wallet's miner survive.
        QVERIFY(QMetaObject::invokeMethod(&hidden, [&hidden] { hidden.setPrivacy(true); }, Qt::QueuedConnection));
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        model.reset();
        QVERIFY(!hidden_timer->isActive());
        QVERIFY(!hidden.findChild<QPushButton*>("startMining")->isEnabled());
        QVERIFY(!hidden.findChild<QPushButton*>("showMiningDestination")->isEnabled());
        QVERIFY(!hidden.findChild<QPushButton*>("newMiningDestination")->isEnabled());
        QVERIFY(!hidden.findChild<QComboBox*>("miningPayoutType")->isEnabled());
        QCoreApplication::processEvents();
        // A late timeout/session notification and programmatic control
        // activation must remain harmless even after timer disconnection.
        QVERIFY(QMetaObject::invokeMethod(hidden_timer, "timeout", Qt::DirectConnection));
        QVERIFY(QMetaObject::invokeMethod(&session, "changed", Qt::DirectConnection));
        hidden.findChild<QPushButton*>("newMiningDestination")->click();
        hidden.findChild<QPushButton*>("showMiningDestination")->click();
        hidden.setPrivacy(false);
        QVERIFY(session.stats().busy);
        QCOMPARE(session.owner(), second_model.get());
        QCOMPARE(session.stats().destination, destination);
        QVERIFY(visible_timer->isActive());
        // Also cover destruction of the currently visible wallet model.
        session.shutdown();
        QVERIFY(wallet::RemoveWallet(context, second_wallet, std::nullopt));
        second_model.reset();
        QVERIFY(!visible_timer->isActive());
        QVERIFY(!visible.findChild<QPushButton*>("startMining")->isEnabled());
        client.reset();
        hidden.setPrivacy(true);
        visible.setPrivacy(true);
        QCoreApplication::processEvents();
        setup.m_node.wallet_loader = nullptr;
    }

    void pageModalLifetime_data()
    {
        QTest::addColumn<QString>("control");
        QTest::addColumn<QString>("action");
        for (const auto& control : {QString{"newMiningDestination"}, QString{"showMiningDestination"}}) {
            for (const auto& action : {QString{"cancel-unlock"}, QString{"delete-wallet-unlock"}, QString{"delete-page-unlock"}, QString{"complete"}}) {
                QTest::newRow((control + "-" + action).toUtf8().constData()) << control << action;
            }
        }
        for (const auto& action : {QString{"delete-wallet-dialog"}, QString{"delete-page-dialog"}, QString{"cancel-dialog"}}) {
            QTest::newRow(action.toUtf8().constData()) << QString{"showMiningDestination"} << action;
        }
        for (const auto& action : {QString{"delete-wallet-error-dialog"}, QString{"delete-page-error-dialog"}}) {
            QTest::newRow(action.toUtf8().constData()) << QString{"newMiningDestination"} << action;
        }
    }

    void pageModalLifetime()
    {
        QFETCH(QString, control);
        QFETCH(QString, action);
        TestingSetup setup{ChainType::REGTEST, {.extra_args={"-mercaweaveheight=0"}}};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        const auto address{wallet->GetNewDestination(OutputType::BECH32M, "modal-existing")};
        QVERIFY(address);
        const SecureString passphrase{"qt-modal-lifetime-passphrase"};
        QVERIFY(wallet->EncryptWallet(passphrase));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        auto model{std::make_unique<WalletModel>(interfaces::MakeWallet(context, wallet), client, style.get())};
        auto page{std::make_unique<MiningPage>(model.get())};
        auto* payout{page->findChild<QComboBox*>("miningPayoutType")};
        QVERIFY(payout);
        payout->setCurrentIndex(payout->findData(1));
        const QString reward_key{QStringLiteral("mining/wallet/") + QString::fromStdString(Params().GetConsensus().hashGenesisBlock.ToString()) +
            "/" + QString::fromStdString(wallet->GetName()) + "/address"};
        QSettings{}.remove(reward_key);
        unsigned int unlocks{0};
        bool dialog_seen{false};
        bool wallet_removed{false};
        const auto remove_model = [&] {
            QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
            wallet_removed = true;
            model.reset();
        };
        QTimer modal_action;
        modal_action.setSingleShot(true);
        connect(&modal_action, &QTimer::timeout, this, [&] {
            const bool error_dialog{action.endsWith("error-dialog")};
            auto* dialog{qobject_cast<QDialog*>(QApplication::activeModalWidget())};
            dialog_seen = dialog != nullptr;
            if (!dialog) { page.reset(); return; }
            if (error_dialog) dialog_seen = qobject_cast<QMessageBox*>(dialog) != nullptr;
            else dialog_seen = qobject_cast<QInputDialog*>(dialog) != nullptr;
            if (action == "delete-page-dialog" || action == "delete-page-error-dialog") page.reset();
            else {
                if (action == "delete-wallet-dialog" || action == "delete-wallet-error-dialog") remove_model();
                if (action == "complete") dialog->accept();
                else dialog->reject();
            }
        });
        connect(model.get(), &WalletModel::requireUnlock, this, [&] {
            ++unlocks;
            if (action == "delete-wallet-unlock") remove_model();
            else if (action == "delete-page-unlock") page.reset();
            else if (action != "cancel-unlock") {
                QVERIFY(wallet->Unlock(passphrase));
                if (action.endsWith("error-dialog")) wallet::GetMockableDatabase(*wallet).m_pass = false;
                if (control == "showMiningDestination" || action.endsWith("error-dialog")) modal_action.start(0);
            }
        });
        auto* button{page->findChild<QPushButton*>(control)};
        QVERIFY(button && button->isEnabled());
        button->click();
        QCOMPARE(unlocks, 1U);
        wallet::GetMockableDatabase(*wallet).m_pass = true;
        // A surviving model must relock, including after page deletion or
        // cancellation. With the model gone the context is invalidated; only
        // this fixture retains the unloaded Core wallet, which we lock below.
        if (model || !dialog_seen) QVERIFY(wallet->IsLocked());
        else wallet->Lock();
        if (action.endsWith("dialog") || (action == "complete" && control == "showMiningDestination")) QVERIFY(dialog_seen);
        if (action == "complete") QVERIFY(!QSettings{}.value(reward_key).toString().isEmpty());
        else QVERIFY(QSettings{}.value(reward_key).toString().isEmpty());
        QCoreApplication::processEvents();
        page.reset();
        model.reset();
        if (!wallet_removed) QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        setup.m_node.wallet_loader = nullptr;
    }

    void walletNotificationContention()
    {
        TestingSetup setup{ChainType::REGTEST, {.extra_args={"-mercahashv2height=0"}}};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletModel model{interfaces::MakeWallet(context, wallet), client, style.get()};
        MiningSession session{*node};
        QElapsedTimer clock;
        clock.start();
        std::atomic<bool> entered{false}, released{false};
        std::atomic<qint64> notification_at{-1};
        // Connected after the real Qt handlers: Core queues the actual newly
        // mined transaction before this listener holds its wallet lock. This
        // models a slow wallet listener/storage operation, without a fake hash
        // provider or a sleep in the miner. The undelayed throughput test is
        // separate from this deliberately controlled contention test.
        boost::signals2::scoped_connection hold{wallet->NotifyTransactionChanged.connect([&](const Txid&, ChangeType status) {
            if (status != CT_NEW || entered.exchange(true)) return;
            AssertLockHeld(wallet->cs_wallet);
            notification_at = clock.elapsed();
            std::this_thread::sleep_for(std::chrono::seconds{2});
            released = true;
        })};
        qint64 last_tick{0}, worst_heartbeat{0}, stop_dispatch{-1}, stop_handler{-1};
        size_t pending_at_stop{0};
        QTimer heartbeat;
        heartbeat.setInterval(10);
        connect(&heartbeat, &QTimer::timeout, this, [&] {
            const auto now{clock.elapsed()};
            worst_heartbeat = std::max(worst_heartbeat, now - last_tick);
            last_tick = now;
        });
        heartbeat.start();
        QVERIFY(session.start(&model, 1));
        QTimer stopper;
        stopper.setInterval(10);
        connect(&stopper, &QTimer::timeout, this, [&] {
            const auto notified{notification_at.load()};
            if (notified < 0 || clock.elapsed() < notified + 100) return;
            stopper.stop();
            stop_dispatch = clock.elapsed() - (notified + 100);
            pending_at_stop = model.getTransactionTableModel()->pendingNotificationCount();
            const auto start{clock.elapsed()};
            session.stop();
            stop_handler = clock.elapsed() - start;
        });
        stopper.start();
        QTRY_VERIFY_WITH_TIMEOUT(stop_handler >= 0, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 5000);
        session.shutdown();
        QTRY_VERIFY_WITH_TIMEOUT(released.load(), 5000);
        wallet->chain().waitForNotifications();
        const auto transactions{model.wallet().getWalletTxs()};
        const auto count{transactions.size()};
        auto* table{model.getTransactionTableModel()};
        QTRY_COMPARE_WITH_TIMEOUT(table->rowCount({}), static_cast<int>(count), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(table->pendingNotificationCount(), size_t{0}, 5000);
        QTest::qWait(20);
        heartbeat.stop();
        qInfo().nospace() << "Wallet notification contention heartbeat_gap_ms=" << worst_heartbeat
                         << " stop_dispatch_ms=" << stop_dispatch << " stop_handler_ms=" << stop_handler
                         << " wallet_txs=" << qulonglong{count} << " model_rows=" << table->rowCount({})
                         << " stop_backlog=" << qulonglong{pending_at_stop}
                         << " accepted=" << session.stats().accepted;
        QVERIFY(entered && released);
        QVERIFY(count > 0);
        QVERIFY(pending_at_stop > 0);
        QCOMPARE(session.stats().active_workers, 0U);
        QVERIFY2(worst_heartbeat < 1000, "Wallet notification blocked the GUI for one second");
        QVERIFY2(stop_dispatch < 1000, "Stop was starved by a wallet notification");
        QVERIFY2(stop_handler < 1000, "Stop handler blocked for one second");
        // Repeated status changes must not duplicate rows, and deleting then
        // re-adding the same real transaction must retain notification order.
        const auto hash{transactions.begin()->tx->GetHash()};
        {
            LOCK(wallet->cs_wallet);
            for (int i{0}; i < 1000; ++i) wallet->NotifyTransactionChanged(hash, CT_UPDATED);
        }
        QCOMPARE(table->pendingNotificationCount(), size_t{1000});
        table->updateTransaction(QString::fromStdString(hash.GetHex()), CT_DELETED, true);
        table->updateTransaction(QString::fromStdString(hash.GetHex()), CT_NEW, true);
        QTRY_COMPARE_WITH_TIMEOUT(table->pendingNotificationCount(), size_t{0}, 5000);
        QCOMPARE(table->rowCount({}), static_cast<int>(count));
        int row{0};
        for (const auto& transaction : transactions)
            QCOMPARE(table->index(row++, 0).data(TransactionTableModel::TxHashRole).toString(), QString::fromStdString(transaction.tx->GetHash().GetHex()));
    }

    void transactionStatusChainContention()
    {
        TestingSetup setup{ChainType::REGTEST, {.extra_args={"-mercahashv2height=0"}}};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletModel model{interfaces::MakeWallet(context, wallet), client, style.get()};
        MiningSession session{*node};
        QVERIFY(session.start(&model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().accepted > 0, 10000);
        session.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 2000);
        session.shutdown();
        wallet->chain().waitForNotifications();
        auto* table{model.getTransactionTableModel()};
        QTRY_COMPARE_WITH_TIMEOUT(table->pendingNotificationCount(), size_t{0}, 5000);
        const auto transactions{model.wallet().getWalletTxs()};
        QVERIFY(!transactions.empty());
        const auto hash{transactions.begin()->tx->GetHash()};
        table->updateTransaction(QString::fromStdString(hash.GetHex()), CT_UPDATED, true);
        QTRY_COMPARE_WITH_TIMEOUT(table->pendingNotificationCount(), size_t{0}, 5000);
        QElapsedTimer clock;
        clock.start();
        qint64 last_tick{0}, worst_heartbeat{0}, callback_ms{-1};
        QTimer heartbeat;
        heartbeat.setInterval(10);
        connect(&heartbeat, &QTimer::timeout, this, [&] {
            const auto now{clock.elapsed()};
            worst_heartbeat = std::max(worst_heartbeat, now - last_tick);
            last_tick = now;
        });
        heartbeat.start();
        std::atomic<bool> holding{false}, released{false};
        std::thread holder{[&] {
            {
                LOCK(cs_main);
                holding = true;
                std::this_thread::sleep_for(std::chrono::seconds{2});
            }
            released = true;
        }};
        while (!holding) std::this_thread::yield();
        bool handled{false}, wallet_available{false}, valid_index{false};
        QTimer::singleShot(0, &model, [&] {
            const auto begin{clock.elapsed()};
            interfaces::WalletTx tx;
            wallet_available = model.wallet().tryGetWalletTx(hash, tx);
            valid_index = table->index(0, 0).isValid();
            callback_ms = clock.elapsed() - begin;
            handled = true;
        });
        while (!handled && clock.elapsed() < 5000) QTest::qWait(10);
        while (!released && clock.elapsed() < 5000) QTest::qWait(10);
        holder.join();
        QTest::qWait(20);
        heartbeat.stop();
        qInfo().nospace() << "Transaction status chain contention callback_ms=" << callback_ms
                         << " heartbeat_gap_ms=" << worst_heartbeat << " wallet_available=" << wallet_available;
        QVERIFY(handled && wallet_available && valid_index);
        QCOMPARE(session.stats().active_workers, 0U);
        QVERIFY2(callback_ms < 1000, "Status lookup waited for the chain lock");
        QVERIFY2(worst_heartbeat < 1000, "Status lookup blocked the GUI heartbeat");
    }

    void gpuWattsAndEfficiencyPresentation()
    {
        BasicTestingSetup setup{ChainType::REGTEST};
        mining::GpuStats stats;
        stats.device.name = "GPU";
        stats.hashes_per_second = 1606;
        const mining::GpuPower power{67.75, "mock"};
        QCOMPARE(MiningPage::formatGpuRate(stats, power), QString{"GPU: 1606.00 H/s · 67.75 W · 23.70 H/s/W"});
        QVERIFY(!MiningPage::formatGpuRate(stats, std::nullopt).contains("H/s/W"));
        QVERIFY(MiningPage::formatGpuRate(stats, std::nullopt).contains("telemetry unavailable"));
        QVERIFY(!MiningPage::formatGpuRate(stats, mining::GpuPower{}).contains("H/s/W"));
        stats.hashes_per_second = 0;
        QVERIFY(!MiningPage::formatGpuRate(stats, power).contains("H/s/W"));
        MiningPage page{nullptr};
        const auto rates{page.findChild<QLabel*>("miningDeviceRates")};
        QVERIFY(rates);
        QCOMPARE(rates->text(), QString{"CPU: 0.00 H/s"});
    }

    void payoutTypeAndAddressSynchronization()
    {
        TestingSetup setup{ChainType::REGTEST, {.extra_args={"-mercaweaveheight=0"}}};
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletModel model{interfaces::MakeWallet(context, wallet), client, style.get()};
        MiningSession session{*node};
        MiningPage page{&model};
        page.setClientModel(&client); page.setSession(&session);
        const QString key{QStringLiteral("mining/wallet/") + QString::fromStdString(Params().GetConsensus().hashGenesisBlock.ToString()) + "/" + QString::fromStdString(model.wallet().getWalletName()) + "/"};
        QSettings{}.remove(key);
        auto* payout{page.findChild<QComboBox*>("miningPayoutType")};
        auto* fresh{page.findChild<QPushButton*>("newMiningDestination")};
        auto* address{page.findChild<QLabel*>("miningDestination")};
        auto* start{page.findChild<QPushButton*>("startMining")};
        QCOMPARE(payout->count(), 2);
        QCOMPARE(payout->currentData().toInt(), 2);
        QVERIFY(qobject_cast<QStandardItemModel*>(payout->model())->item(payout->findData(2))->isEnabled());
        payout->setCurrentIndex(payout->findData(2));
        QVERIFY(start->isEnabled()); // Missing address can be derived at Start.
        fresh->click();
        const auto v3{address->text()};
        QVERIFY(model.wallet().isMiningMercaWeaveDestination(DecodeDestination(v3.toStdString())));
        payout->setCurrentIndex(payout->findData(1));
        QVERIFY(!start->isEnabled());
        QVERIFY(address->text() != v3);
        QCOMPARE(QSettings{}.value(key + "address").toString(), v3);
        fresh->click();
        const auto v2{address->text()};
        QVERIFY(std::holds_alternative<WitnessV2MercaturaPQ>(DecodeDestination(v2.toStdString())));
        QVERIFY(start->isEnabled());
        payout->setCurrentIndex(payout->findData(2));
        QVERIFY(!start->isEnabled());
        payout->setCurrentIndex(payout->findData(1));
        MiningPage reopened{&model};
        QCOMPARE(reopened.findChild<QComboBox*>("miningPayoutType")->currentData().toInt(), 1);
        QCOMPARE(reopened.findChild<QLabel*>("miningDestination")->text(), v2);
        QSettings{}.remove(key);
        QSettings{}.setValue(key + "payout", 0);
        QCOMPARE(MiningSession::payoutPreference(model.wallet(), key), 2);
        QCOMPARE(QSettings{}.value(key + "payoutType").toString(), QString{"v3"});
        QVERIFY(!QSettings{}.contains(key + "payout"));
        QSettings{}.remove(key);
        QSettings{}.setValue(key + "payout", 0);
        QSettings{}.setValue(key + "address", v2);
        QCOMPARE(MiningSession::payoutPreference(model.wallet(), key), 1);
        QSettings{}.remove(key);
        QSettings{}.setValue(key + "payout", 0);
        QSettings{}.setValue(key + "address", v3);
        QCOMPARE(MiningSession::payoutPreference(model.wallet(), key), 2);
        for (int legacy : {1, 2}) {
            QSettings{}.remove(key);
            QSettings{}.setValue(key + "payout", legacy);
            QCOMPARE(MiningSession::payoutPreference(model.wallet(), key), legacy);
            QCOMPARE(MiningSession::payoutPreference(model.wallet(), key), legacy);
        }
        QSettings{}.remove(key);
        session.shutdown();
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        setup.m_node.wallet_loader = nullptr;
    }

    void unrestrictedV2CapacityControls()
    {
        TestingSetup setup{ChainType::REGTEST, {.extra_args={"-mercahashv2height=0"}}};
        auto node{interfaces::MakeNode(setup.m_node)};
        std::atomic<uint64_t> available{24ULL << 30};
        MiningSession session{*node, nullptr, [&] {
            mining::GpuDevice device;
            device.id = "cuda:0"; device.name = "Simulated V2 device"; device.supported = true;
            device.total_memory = device.available_memory = device.max_allocation = available;
            mining::GpuDiscovery result; result.devices.push_back(device); return result;
        }};
        MiningPage page{nullptr}; page.setSession(&session);
        auto* hardware{page.findChild<QComboBox*>("miningHardware")};
        auto* mode{page.findChild<QComboBox*>("gpuContextMode")};
        auto* contexts{page.findChild<QDoubleSpinBox*>("gpuContextsV2")};
        auto* devices{page.findChild<QListWidget*>("gpuDevices")};
        auto* memory{page.findChild<QLabel*>("gpuMemoryStatus")};
        auto* refresh{page.findChild<QPushButton*>("refreshGpuDevices")};
        QVERIFY(hardware && mode && contexts && devices && memory && refresh);
        hardware->setCurrentIndex(1);
        QTRY_COMPARE(devices->count(), 1);
        QVERIFY(contexts->maximum() > 1024);
        QCOMPARE(mode->currentIndex(), 0);
        QVERIFY(!contexts->isEnabled());
        QVERIFY(mode->isHidden());
        QVERIFY(contexts->isHidden());
        QVERIFY(!memory->text().contains("scratchpads"));
        available = UINT64_MAX;
        refresh->click();
        QTRY_COMPARE(contexts->maximum(), double{std::numeric_limits<unsigned int>::max()});
        QVERIFY(!session.stats().busy);
        mining::GpuStats stats;
        stats.device.pow_version = mercahash::Version::V2;
        stats.contexts = 325; stats.estimated_contexts = 512;
        stats.batch_contexts = 128; stats.active_contexts = 17;
        stats.budget.maximum_contexts = 512;
        stats.memory_bytes = uint64_t{325} * ((16ULL << 20) + 240);
        QCOMPARE(MiningPage::formatGpuContexts(stats), QString{"Automatic: 512 selected, 325 allocated, 17 executing (up to 128 per batch; resource maximum 512)"});
    }
    void liveSoloResponsiveness_data()
    {
        QTest::addColumn<unsigned int>("workers");
        QTest::addColumn<int>("activation");
        for (const int activation : {-1, 0, 20}) {
            for (const unsigned int count : {1U, 2U, 6U}) {
                const auto name{QString{"height-%1-workers-%2"}.arg(activation).arg(count).toLatin1()};
                QTest::newRow(name.constData()) << count << activation;
            }
        }
    }

    void liveSoloResponsiveness()
    {
        QFETCH(unsigned int, workers);
        QFETCH(int, activation);
        if (workers > mining::DetectWorkerLimits().maximum) {
            QSKIP("Worker count exceeds this host's actual CPU/memory budget");
        }
        QSettings settings;
        settings.remove("mining/cpuWorkers");
        const std::string schedule{"-mercahashv2height=" + util::ToString(activation)};
        TestingSetup setup{ChainType::REGTEST, {.extra_args={schedule.c_str()}}};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletModel model{interfaces::MakeWallet(context, wallet), client, style.get()};
        MiningSession session{*node};
        MiningPage page{&model};
        page.setClientModel(&client);
        page.setSession(&session);
        auto* start{page.findChild<QPushButton*>("startMining")};
        auto* stop{page.findChild<QPushButton*>("stopMining")};
        auto* selection{page.findChild<QSpinBox*>("manualWorkers")};
        auto* published{page.findChild<QLabel*>("miningSessionStatistics")};
        QVERIFY(start && stop && selection && published);
        selection->setValue(static_cast<int>(workers));
        QCOMPARE(selection->value(), static_cast<int>(workers));
        page.show();
        QCoreApplication::processEvents();
        QElapsedTimer clock;
        clock.start();
        qint64 last_tick{0}, worst_heartbeat{0};
        QTimer heartbeat;
        heartbeat.setInterval(10);
        connect(&heartbeat, &QTimer::timeout, this, [&] {
            const auto now{clock.elapsed()};
            worst_heartbeat = std::max(worst_heartbeat, now - last_tick);
            last_tick = now;
        });
        heartbeat.start();
        uint64_t last_hashes{0};
        unsigned int publications{0};
        QString last_text;
        qint64 last_publication{0}, worst_publication_gap{0};
        QObject observer;
        connect(&session, &MiningSession::changed, &observer, [&] {
            const auto current{session.stats()};
            if (current.hashes > last_hashes && published->text() != last_text) {
                if (last_hashes > 0) worst_publication_gap = std::max(worst_publication_gap, clock.elapsed() - last_publication);
                last_hashes = current.hashes;
                last_text = published->text();
                last_publication = clock.elapsed();
                ++publications;
            }
        });
        // Real SoloWorkProvider, authoritative MercaHash, consensus validation,
        // wallet notifications and MiningPage. No hash/provider test double.
        for (unsigned int cycle{0}; cycle < 3; ++cycle) {
            last_hashes = 0;
            publications = 0;
            last_text.clear();
            worst_publication_gap = 0;
            const auto begin{clock.elapsed()};
            start->click();
            QTRY_VERIFY_WITH_TIMEOUT(session.stats().accepted >= (activation == 20 && cycle == 0 ? 22U : 2U) && clock.elapsed() - begin >= 2000, 20000);
            QVERIFY(publications >= 2);
            QVERIFY(!published->text().isEmpty());
            QVERIFY(session.stats().hashes_per_second_10s > 0);
            bool handled{false};
            qint64 dispatch_ms{0}, handler_ms{0}, request_at{0};
            std::chrono::milliseconds request_elapsed{0};
            const auto due{clock.elapsed() + 100};
            QTimer::singleShot(100, &session, [&] {
                request_at = clock.elapsed();
                dispatch_ms = request_at - due;
                request_elapsed = session.stats().session_elapsed;
                stop->click();
                handler_ms = clock.elapsed() - request_at;
                handled = true;
            });
            QTRY_VERIFY_WITH_TIMEOUT(handled, 2000);
            QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 2000);
            const auto observed_ms{clock.elapsed() - request_at};
            const auto final{session.stats()};
            // The controller freezes session_elapsed only after joining its
            // workers. Qt's later polling observation includes event dispatch
            // and queued wallet updates, not additional worker retirement.
            const auto stopped_ms{(final.session_elapsed - request_elapsed).count()};
            QCOMPARE(final.active_workers, 0U);
            QCOMPARE(final.rejected, uint64_t{0});
            if (activation >= 0) QCOMPARE(final.pow_version, mercahash::Version::V2);
            qInfo().nospace() << "Live Solo activation=" << activation << " workers=" << workers << " cycle=" << cycle
                << " accepted=" << final.accepted << " hashes=" << final.hashes
                << " elapsed_ms=" << final.session_elapsed.count() << " rate_hps=" << final.hashes_per_second_session
                << " stop_dispatch_ms=" << dispatch_ms << " stop_handler_ms=" << handler_ms
                << " stop_finished_ms=" << stopped_ms << " stop_observed_ms=" << observed_ms << " heartbeat_gap_ms=" << worst_heartbeat
                << " publication_gap_ms=" << worst_publication_gap;
            QVERIFY2(dispatch_ms < 1000, "Stop timer dispatch exceeded one second");
            QVERIFY2(handler_ms < 1000, "Stop handler blocked the Qt thread for one second");
            QVERIFY2(stopped_ms >= 0 && stopped_ms < 1000,
                qPrintable(QString{"Workers did not stop within one second of the Qt handler: finished=%1ms, observed=%2ms"}.arg(stopped_ms).arg(observed_ms)));
            QVERIFY2(worst_publication_gap < 1500, "Statistics publication stalled during accepted-block turnover");
            QTest::qWait(50);
            QCOMPARE(session.stats().accepted, final.accepted);
            QTRY_VERIFY_WITH_TIMEOUT(start->isEnabled(), 1000);
        }
        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 10000);
        const auto shutting_down{clock.elapsed()};
        session.shutdown();
        const auto shutdown_ms{clock.elapsed() - shutting_down};
        QTest::qWait(20);
        heartbeat.stop();
        qInfo().nospace() << "Live Solo activation=" << activation << " workers=" << workers << " session_shutdown_ms=" << shutdown_ms
            << " heartbeat_gap_ms=" << worst_heartbeat;
        QVERIFY(!session.stats().busy);
        QCOMPARE(session.stats().active_workers, 0U);
        QVERIFY2(shutdown_ms < 1000, "MiningSession shutdown exceeded one second");
        QVERIFY2(worst_heartbeat < 1000, "Qt event-loop heartbeat stalled for one second");
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        setup.m_node.wallet_loader = nullptr;
        settings.remove("mining/cpuWorkers");
    }

    void actualGpuContextsAfterFallback()
    {
        mining::GpuStats small, large;
        small.contexts = 39; small.estimated_contexts = 43;
        small.memory_bytes = 39ULL * (128ULL << 20);
        large.contexts = 181; large.estimated_contexts = 181;
        large.memory_bytes = 181ULL * (128ULL << 20);
        QCOMPARE(MiningPage::formatGpuContexts(small), QString{"Automatic: 39 contexts active (43 estimated; adjusted for available VRAM)"});
        QCOMPARE(MiningPage::formatGpuContexts(large), QString{"Automatic: 181 contexts active"});
        small.automatic = false;
        QCOMPARE(MiningPage::formatGpuContexts(small), QString{"Manual: 39 contexts active"});
        small.memory_bytes = 0;
        QCOMPARE(MiningPage::formatGpuContexts(small), QString{"No contexts active"});
        QCOMPARE(MiningPage::formatGpuContexts(large), QString{"Automatic: 181 contexts active"});
    }
    void maximumAutomaticAndReducedManualGpuContexts()
    {
        TestingSetup setup{ChainType::REGTEST};
        auto node{interfaces::MakeNode(setup.m_node)};
        std::atomic<uint64_t> free_cuda{6ULL << 30};
        MiningSession session{*node, nullptr, [&] {
            mining::GpuDiscovery result;
            mining::GpuDevice cuda{mining::GpuVendor::NVIDIA_CUDA};
            cuda.id = "cuda:0"; cuda.name = "Simulated CUDA"; cuda.supported = true;
            cuda.total_memory = 80ULL << 30;
            cuda.available_memory = free_cuda;
            cuda.max_allocation = free_cuda;
            mining::GpuDevice amd{mining::GpuVendor::AMD_OPENCL};
            amd.id = "opencl:0"; amd.name = "Simulated AMD"; amd.supported = true;
            amd.total_memory = 16ULL << 30;
            amd.available_memory = UINT64_MAX; // Never interpret this as CUDA free VRAM.
            amd.max_allocation = 1ULL << 30;
            mining::GpuDevice large{mining::GpuVendor::NVIDIA_CUDA};
            large.id = "cuda:1"; large.name = "Simulated large CUDA"; large.supported = true;
            large.total_memory = large.available_memory = large.max_allocation = 24ULL << 30;
            auto integrated{amd}; integrated.id = "opencl:1"; integrated.dedicated = false;
            result.devices = {cuda, amd, large, integrated};
            return result;
        }};
        MiningPage page{nullptr};
        page.setSession(&session);
        auto* hardware{page.findChild<QComboBox*>("miningHardware")};
        auto* mode{page.findChild<QComboBox*>("gpuContextMode")};
        auto* contexts{page.findChild<QSpinBox*>("gpuContexts")};
        auto* devices{page.findChild<QListWidget*>("gpuDevices")};
        auto* all{page.findChild<QCheckBox*>("automaticGpuDevices")};
        auto* memory{page.findChild<QLabel*>("gpuMemoryStatus")};
        auto* refresh{page.findChild<QPushButton*>("refreshGpuDevices")};
        QVERIFY(hardware && mode && contexts && devices && all && memory && refresh);
        hardware->setCurrentIndex(1);
        QTRY_COMPARE(devices->count(), 3);
        QCOMPARE(mode->currentIndex(), 0); // Maximum safe automatic on every new page.
        QVERIFY(!contexts->isEnabled());
        QCOMPARE(contexts->maximum(), 8); // Only the Manual field uses the tightest allocation limit.
        QVERIFY(mode->isHidden());
        QVERIFY(contexts->isHidden());
        QVERIFY(!memory->text().contains("scratchpads"));
        all->setChecked(false);
        devices->item(1)->setCheckState(Qt::Unchecked);
        QCOMPARE(devices->item(0)->checkState(), Qt::Checked);
        QCOMPARE(devices->item(2)->checkState(), Qt::Checked);
        const auto rescan = [&] {
            const auto revision{session.gpuDiscoverySnapshot()->revision};
            refresh->click();
            QTRY_VERIFY(session.gpuDiscoverySnapshot() && session.gpuDiscoverySnapshot()->revision > revision);
        };
        mining::GpuDevice cuda{mining::GpuVendor::NVIDIA_CUDA};
        cuda.available_memory = cuda.max_allocation = 6ULL << 30;
        const auto budget{mining::CalculateGpuBudget(cuda)};
        QCOMPARE(budget.contexts, 43U);
        QVERIFY(budget.headroom_bytes >= budget.reserved_bytes);
        mining::GpuDevice amd{mining::GpuVendor::AMD_OPENCL};
        amd.total_memory = 16ULL << 30; amd.available_memory = UINT64_MAX; amd.max_allocation = 1ULL << 30;
        QCOMPARE(mining::CalculateGpuBudget(amd).contexts, 8U);
        free_cuda = 5200ULL << 20;
        rescan();
        QTRY_COMPARE(contexts->maximum(), 36);
        QCOMPARE(devices->item(1)->checkState(), Qt::Unchecked);
        free_cuda = 0;
        devices->item(2)->setCheckState(Qt::Unchecked);
        rescan();
        QTRY_VERIFY(memory->text().contains("cannot fit"));
        QVERIFY(!page.findChild<QPushButton*>("startMining")->isEnabled());
        devices->item(2)->setCheckState(Qt::Checked);
        QVERIFY(!memory->text().contains("cannot fit"));
        devices->item(2)->setCheckState(Qt::Unchecked);
        free_cuda = 80ULL << 30;
        rescan();
        QTRY_COMPARE(contexts->maximum(), static_cast<int>(mining::MAX_GPU_CONTEXTS));
        QVERIFY(!session.stats().busy);
    }

    void hardwareAwareManualWorkerSelection()
    {
        QSettings settings;
        settings.remove("mining/cpuWorkers");
        unsigned int cpus{192};
        uint64_t memory{uint64_t{256} << 30};
        const auto limits{[&] { return mining::CalculateWorkerLimits(cpus, memory); }};
        {
            MiningPage page{nullptr, nullptr, limits};
            auto* workers{page.findChild<QSpinBox*>("manualWorkers")};
            QVERIFY(workers);
            QVERIFY(!page.findChild<QCheckBox*>("automaticWorkers"));
            QCOMPARE(workers->minimum(), 1);
            for (const unsigned int count : {8U, 12U, 16U, 32U, 64U, 192U}) {
                cpus = count;
                page.setPrivacy(false); // Refresh the same idle page, without restarting it.
                QCOMPARE(workers->maximum(), static_cast<int>(count));
                workers->setValue(count);
                QCOMPARE(workers->value(), static_cast<int>(count));
                QCOMPARE(settings.value("mining/cpuWorkers").toInt(), static_cast<int>(count));
            }
            cpus = 4;
            page.setPrivacy(false);
            QCOMPARE(workers->maximum(), 4);
            QCOMPARE(workers->value(), 4);
            QCOMPARE(settings.value("mining/cpuWorkers").toInt(), 192); // A clamp is not a manual preference change.
            memory = uint64_t{512} << 20;
            page.setPrivacy(false);
            QCOMPARE(workers->value(), 1);
            QVERIFY(!workers->isEnabled());
            QVERIFY(!page.findChild<QPushButton*>("startMining")->isEnabled());
        }
        memory = uint64_t{256} << 30;
        cpus = 64;
        {
            MiningPage reopened{nullptr, nullptr, limits};
            auto* workers{reopened.findChild<QSpinBox*>("manualWorkers")};
            QCOMPARE(workers->value(), 64); // Persisted 192 is safely clamped after changed hardware.
            workers->setValue(7);
        }
        {
            MiningPage reopened{nullptr, nullptr, limits};
            QCOMPARE(reopened.findChild<QSpinBox*>("manualWorkers")->value(), 7);
        }
        cpus = std::numeric_limits<unsigned int>::max();
        memory = std::numeric_limits<uint64_t>::max();
        settings.setValue("mining/cpuWorkers", qulonglong{std::numeric_limits<unsigned int>::max()});
        MiningPage extreme{nullptr, nullptr, limits};
        QCOMPARE(extreme.findChild<QSpinBox*>("manualWorkers")->maximum(), std::numeric_limits<int>::max());
        QCOMPARE(extreme.findChild<QSpinBox*>("manualWorkers")->value(), std::numeric_limits<int>::max());
        settings.remove("mining/cpuWorkers");
    }

    void combinedWorkerSelectionReservesHostVerifiers()
    {
        TestingSetup setup{ChainType::REGTEST};
        auto node{interfaces::MakeNode(setup.m_node)};
        MiningSession session{*node, nullptr, [] {
            mining::GpuDiscovery result;
            mining::GpuDevice device{mining::GpuVendor::AMD_OPENCL};
            device.id = "opencl:0";
            device.name = "Simulated AMD";
            device.supported = true;
            result.devices.push_back(std::move(device));
            return result;
        }};
        QSettings{}.setValue("mining/cpuWorkers", 3);
        MiningPage page{nullptr, nullptr, [] { return mining::CalculateWorkerLimits(12, uint64_t{1} << 30); }};
        page.setSession(&session);
        auto* workers{page.findChild<QSpinBox*>("manualWorkers")};
        auto* hardware{page.findChild<QComboBox*>("miningHardware")};
        QCOMPARE(workers->maximum(), 3);
        QTRY_COMPARE(page.findChild<QListWidget*>("gpuDevices")->count(), 1);
        QVERIFY(page.findChild<QCheckBox*>("automaticGpuDevices")->isChecked());
        hardware->setCurrentIndex(2);
        QCOMPARE(workers->maximum(), 2);
        QCOMPARE(workers->value(), 2);
        QCOMPARE(QSettings{}.value("mining/cpuWorkers").toInt(), 3);
        QVERIFY(!session.stats().busy); // Device discovery and page loading never mine.
        hardware->setCurrentIndex(0);
        QCOMPARE(workers->maximum(), 3);
        QSettings{}.remove("mining/cpuWorkers");
    }

    void manualWorkersPersistAndRuntimeFormatting()
    {
        QSettings settings;
        settings.setValue("mining/cpuWorkers", 100000);
        {
            MiningPage page{nullptr};
            auto* workers{page.findChild<QSpinBox*>("manualWorkers")};
            QVERIFY(workers);
            QCOMPARE(workers->value(), workers->maximum());
            workers->setValue(1);
        }
        MiningPage reopened{nullptr};
        QCOMPARE(reopened.findChild<QSpinBox*>("manualWorkers")->value(), 1);
        settings.setValue("mining/cpuWorkers", -4);
        MiningPage clamped{nullptr};
        QCOMPARE(clamped.findChild<QSpinBox*>("manualWorkers")->value(), 1);
        settings.remove("mining/cpuWorkers");
        QCOMPARE(MiningPage::formatRuntime(0), QString{"00:00:00"});
        QCOMPARE(MiningPage::formatRuntime(3661), QString{"01:01:01"});
        QCOMPARE(MiningPage::formatRuntime(86400), QString{"1 d 00:00:00"});
        QCOMPARE(MiningPage::formatRuntime(100 * 86400 + 3661), QString{"100 d 01:01:01"});
    }

    void pickaxeFollowsPaletteAtHighDpi()
    {
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        const auto previous{QApplication::palette()};
        for (const auto color : {QColor{Qt::black}, QColor{Qt::white}}) {
            auto palette{previous};
            palette.setColor(QPalette::WindowText, color);
            QApplication::setPalette(palette);
            const auto icon{style->SingleColorIcon(":/icons/mining")};
            QVERIFY(!icon.isNull());
            for (const auto size : {24, 48, 96}) {
                const auto pixels{icon.pixmap(size, size).toImage()};
                QVERIFY(!pixels.isNull());
                bool found{false};
                for (int x{0}; x < pixels.width(); ++x)
                    for (int y{0}; y < pixels.height(); ++y)
                        if (pixels.pixelColor(x, y).alpha() > 200) {
                            QCOMPARE(pixels.pixelColor(x, y).rgb(), color.rgb());
                            found = true;
                        }
                QVERIFY(found);
            }
        }
        QApplication::setPalette(previous);
    }

    void missingWalletUnlockCancellationAndNodeShutdown()
    {
        TestingSetup setup{ChainType::REGTEST};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        SecureString passphrase;
        passphrase.assign("qt-solo-shutdown-passphrase");
        QVERIFY(wallet->EncryptWallet(passphrase));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletModel model{interfaces::MakeWallet(context, wallet), client, style.get()};
        MiningSession session{*node};
        MiningPage empty{nullptr};
        empty.setClientModel(&client);
        empty.setSession(&session);
        QVERIFY(!empty.findChild<QPushButton*>("startMining")->isEnabled());
        QVERIFY(empty.findChild<QLabel*>("miningStatus")->text().contains("unavailable"));
        QVERIFY(!session.start(nullptr, 1));
        unsigned int prompts{0};
        const auto cancelled_prompt{connect(&model, &WalletModel::requireUnlock, this, [&] { ++prompts; })};
        QVERIFY(session.start(&model, 1));
        QTRY_COMPARE_WITH_TIMEOUT(prompts, 1U, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 10000);
        QVERIFY(session.stats().state == mining::MiningState::FAILED);
        QCOMPARE(session.stats().hashes, uint64_t{0});
        QVERIFY(wallet->IsLocked());
        disconnect(cancelled_prompt);
        const auto successful_prompt{connect(&model, &WalletModel::requireUnlock, this, [&] { ++prompts; QVERIFY(wallet->Unlock(passphrase)); })};
        QVERIFY(session.start(&model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(wallet->IsLocked(), 10000);
        QCOMPARE(prompts, 2U);
        node->startShutdown();
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 10000);
        QCOMPARE(session.stats().active_workers, 0U);
        QVERIFY(!session.start(&model, 1));
        disconnect(successful_prompt);
        session.shutdown();
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        setup.m_node.wallet_loader = nullptr;
    }

    void sharedDeviceDiscoveryRefresh()
    {
        TestingSetup setup{ChainType::REGTEST};
        auto node{interfaces::MakeNode(setup.m_node)};
        std::atomic<unsigned int> scans{0};
        MiningSession session{*node, nullptr, [&] {
            mining::GpuDiscovery result;
            const auto scan{++scans};
            if (scan < 3) {
                mining::GpuDevice device{scan == 1 ? mining::GpuVendor::NVIDIA_CUDA : mining::GpuVendor::AMD_OPENCL};
                device.id = scan == 1 ? "cuda:0" : "opencl:0";
                device.name = scan == 1 ? "Simulated NVIDIA" : "Simulated AMD";
                device.supported = scan == 1;
                result.devices.push_back(std::move(device));
            }
            return result;
        }};
        MiningPage first{nullptr};
        MiningPage second{nullptr};
        first.setSession(&session);
        second.setSession(&session);
        auto* first_devices{first.findChild<QListWidget*>("gpuDevices")};
        auto* second_devices{second.findChild<QListWidget*>("gpuDevices")};
        auto* refresh{first.findChild<QPushButton*>("refreshGpuDevices")};
        auto* hardware{first.findChild<QComboBox*>("miningHardware")};
        QVERIFY(first_devices && second_devices && refresh && hardware);
        hardware->setCurrentIndex(1);
        QTRY_COMPARE(first_devices->count(), 1);
        QTRY_COMPARE(second_devices->count(), 1);
        QCOMPARE(first_devices->item(0)->data(Qt::UserRole).toString(), QString{"cuda:0"});
        QCOMPARE(second_devices->item(0)->data(Qt::UserRole).toString(), QString{"cuda:0"});
        QVERIFY(second_devices->item(0)->flags() & Qt::ItemIsEnabled);
        const auto original{session.gpuDiscoverySnapshot()};
        QVERIFY(original);
        QVERIFY(refresh->isEnabled());
        refresh->click();
        QTRY_VERIFY(session.gpuDiscoverySnapshot() && session.gpuDiscoverySnapshot()->revision > original->revision);
        QTRY_COMPARE(first_devices->item(0)->data(Qt::UserRole).toString(), QString{"opencl:0"});
        // The other wallet page must reload the shared snapshot even when the
        // discovery completes between timer ticks and it never sees an empty one.
        QTRY_COMPARE(second_devices->item(0)->data(Qt::UserRole).toString(), QString{"opencl:0"});
        QVERIFY(!(second_devices->item(0)->flags() & Qt::ItemIsEnabled));
        refresh->click();
        QTRY_COMPARE(first_devices->count(), 0);
        QTRY_COMPARE(second_devices->count(), 0);
        QCOMPARE(scans.load(), 3U);
    }

    void soloWalletAndPageLifecycle()
    {
        TestingSetup setup{ChainType::REGTEST};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        SecureString passphrase;
        passphrase.assign("qt-solo-creation-passphrase");
        QVERIFY(wallet->EncryptWallet(passphrase));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletModel model{interfaces::MakeWallet(context, wallet), client, style.get()};
        unsigned int unlocks{0};
        connect(&model, &WalletModel::requireUnlock, this, [&] { ++unlocks; QVERIFY(wallet->Unlock(passphrase)); });
        MiningSession session{*node};
        MiningPage page{&model};
        page.setClientModel(&client);
        page.setSession(&session);
        auto* start{page.findChild<QPushButton*>("startMining")};
        auto* stop{page.findChild<QPushButton*>("stopMining")};
        auto* payout{page.findChild<QComboBox*>("miningPayoutType")};
        QVERIFY(payout);
        QCOMPARE(payout->count(), 2);
        QCOMPARE(payout->currentData().toInt(), 1);
        const QString reward_key{QStringLiteral("mining/wallet/") + QString::fromStdString(Params().GetConsensus().hashGenesisBlock.ToString()) + "/" + QString::fromStdString(model.wallet().getWalletName()) + "/"};
        QSettings{}.remove(reward_key);
        QSettings{}.setValue(reward_key + "payout", 0);
        QCOMPARE(MiningSession::payoutPreference(model.wallet(), reward_key), 1);
        QVERIFY(!qobject_cast<QStandardItemModel*>(payout->model())->item(payout->findData(2))->isEnabled());
        payout->setCurrentIndex(payout->findData(2)); // A persisted unavailable preference stays explicit.
        QVERIFY(!start->isEnabled());
        QVERIFY(page.findChild<QLabel*>("miningStatus")->text().contains("unavailable"));
        payout->setCurrentIndex(0);
        QVERIFY(start && stop);
        QVERIFY(!page.findChild<QComboBox*>("miningMode"));
        QVERIFY(!page.findChild<QCheckBox*>("automaticWorkers"));
        QVERIFY(!page.findChild<QLineEdit*>("poolHost"));
        auto* hardware{page.findChild<QComboBox*>("miningHardware")};
        QVERIFY(hardware); QCOMPARE(hardware->currentIndex(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(session.gpuDiscovery().has_value(), 10000);
        const auto discovery{session.gpuDiscovery()};
        const bool compatible{std::any_of(discovery->devices.begin(), discovery->devices.end(), [](const auto& device) { return device.supported; })};
        hardware->setCurrentIndex(1);
        if (!compatible) QVERIFY(!start->isEnabled());
        hardware->setCurrentIndex(0);
        QVERIFY(!session.stats().busy);
        page.resize(640, 480);
        page.show();
        QCoreApplication::processEvents();
        auto* scroll{page.findChild<QScrollArea*>()};
        QVERIFY(scroll);
        QVERIFY(scroll->widget()->minimumSizeHint().width() <= scroll->viewport()->width());
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        QVERIFY(page.rect().contains(start->mapTo(&page, QPoint{0, 0})));
        QVERIFY(page.rect().contains(stop->mapTo(&page, QPoint{0, 0})));
        if (const auto directory{qEnvironmentVariable("MERCATURA_UI_CAPTURE")}; !directory.isEmpty()) {
            QVERIFY(page.grab().save(directory + "/solo-page.png"));
        }
        QVERIFY(start->isEnabled());
        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().destination.empty(), 30000);
        QCOMPARE(unlocks, 1U);
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        QVERIFY(session.stats().destination.starts_with("mcrt1z"));
        QTRY_VERIFY_WITH_TIMEOUT(wallet->IsLocked(), 10000);
        const auto address{session.stats().destination};
        QTRY_COMPARE(page.findChild<QLabel*>("miningDestination")->text(), QString::fromStdString(address));
        QCoreApplication::processEvents();
        QVERIFY(scroll->widget()->minimumSizeHint().width() <= scroll->viewport()->width());
        QCOMPARE(scroll->horizontalScrollBar()->maximum(), 0);
        auto* copy{page.findChild<QPushButton*>("copyMiningDestination")};
        auto* show{page.findChild<QPushButton*>("showMiningDestination")};
        QVERIFY(copy && show && copy->isEnabled() && !show->isEnabled());
        copy->click();
        QCOMPARE(QApplication::clipboard()->text(), QString::fromStdString(address));
        AddressBookPage book{style.get(), AddressBookPage::ForEditing, AddressBookPage::ReceivingTab};
        book.setModel(model.getAddressTableModel());
        book.selectAddress(QString::fromStdString(address));
        auto* table{book.findChild<QTableView*>("tableView")};
        QVERIFY(table);
        QCOMPARE(table->selectionModel()->selectedRows(AddressTableModel::Address).size(), 1);
        QCOMPARE(table->selectionModel()->selectedRows(AddressTableModel::Address).front().data(Qt::EditRole).toString(), QString::fromStdString(address));
        page.setPrivacy(true);
        QCOMPARE(page.findChild<QLabel*>("miningDestination")->text(), QString{"(hidden)"});
        QVERIFY(!page.findChild<QPushButton*>("copyMiningDestination")->isEnabled());
        QVERIFY(!page.findChild<QPushButton*>("showMiningDestination")->isEnabled());
        page.setPrivacy(false);
        QVERIFY(!hardware->isEnabled());
        stop->click();
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 10000);
        QCOMPARE(session.stats().active_workers, 0U);
        QVERIFY(session.start(&model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().destination == address, 10000);
        QCOMPARE(unlocks, 1U);
        QVERIFY(wallet->IsLocked());
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        session.walletUnloaded(&model);
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!session.owner(), 10000);
        QVERIFY(wallet::AddWallet(context, wallet));
        QVERIFY(session.start(&model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().destination == address, 10000);
        QCOMPARE(unlocks, 1U);
        session.shutdown();
        QVERIFY(!session.stats().busy);
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        setup.m_node.wallet_loader = nullptr;
    }
    void controllerDefersWalletDestruction()
    {
        TestingSetup setup{ChainType::REGTEST};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletController controller{client, style.get(), nullptr};
        QPointer<WalletModel> model{controller.getOrCreateWallet(interfaces::MakeWallet(context, wallet))};
        auto* session{controller.miningSession()};
        QVERIFY(session->start(model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session->stats().hashes > 0, 30000);
        bool stopped_before_destruction{false};
        connect(model, &QObject::destroyed, this, [&] { stopped_before_destruction = !session->stats().busy; });
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        QTRY_VERIFY_WITH_TIMEOUT(!model, 30000);
        QVERIFY(stopped_before_destruction);
        QCOMPARE(session->stats().active_workers, 0U);
        setup.m_node.wallet_loader = nullptr;
    }

    void encryptedAddressCreation()
    {
        TestingSetup setup{ChainType::REGTEST};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet::AddWallet(context, wallet));
        SecureString passphrase;
        passphrase.assign("qt-mining-creation-passphrase");
        QVERIFY(wallet->EncryptWallet(passphrase));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletModel model{interfaces::MakeWallet(context, wallet), client, style.get()};
        unsigned int unlocks{0};
        connect(&model, &WalletModel::requireUnlock, this, [&] {
            ++unlocks;
            QVERIFY(wallet->Unlock(passphrase));
        });
        std::atomic<unsigned int> telemetry_calls{0};
        MiningSession session{*node, nullptr, [] {
            mining::GpuDevice gpu; gpu.id = "mock"; gpu.uuid = "mock";
            return mining::GpuDiscovery{{gpu}, {}};
        }, [&](const auto&) -> std::optional<mining::GpuPower> {
            ++telemetry_calls;
            throw std::runtime_error{"Mock sensor failure"};
        }};
        QVERIFY(session.start(&model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        QTRY_VERIFY_WITH_TIMEOUT(telemetry_calls.load() > 0, 5000);
        QVERIFY(session.stats().busy);
        QCOMPARE(unlocks, 1U);
        QTRY_VERIFY_WITH_TIMEOUT(wallet->IsLocked(), 10000);
        session.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 30000);
        QVERIFY(session.start(&model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        QCOMPARE(unlocks, 1U); // Locked reuse must never ask again.
        session.shutdown();
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        setup.m_node.wallet_loader = nullptr;
    }

    void pageLifecycle()
    {
        TestingSetup setup{ChainType::REGTEST};
        setup.m_node.notifications->setChainstateLoaded(true);
        auto node{interfaces::MakeNode(setup.m_node)};
        auto loader{interfaces::MakeWalletLoader(*setup.m_node.chain, setup.m_args)};
        setup.m_node.wallet_loader = loader.get();
        auto& context{*loader->context()};
        auto wallet{wallet::TestCreateWallet(wallet::CreateMockableWalletDatabase(), context, wallet::WALLET_FLAG_DESCRIPTORS)};
        QVERIFY(wallet);
        QVERIFY(wallet::AddWallet(context, wallet));
        OptionsModel options{*node};
        bilingual_str error;
        QVERIFY(options.Init(error));
        ClientModel client{*node, &options};
        std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
        WalletModel model{interfaces::MakeWallet(context, wallet), client, style.get()};
        std::vector<bilingual_str> warnings;
        auto second_wallet{wallet::CWallet::CreateNew(context, "second", wallet::CreateMockableWalletDatabase(), wallet::WALLET_FLAG_DESCRIPTORS, error, warnings)};
        QVERIFY(second_wallet);
        QVERIFY(wallet::AddWallet(context, second_wallet));
        WalletModel second_model{interfaces::MakeWallet(context, second_wallet), client, style.get()};
        MiningSession session{*node};
        MiningPage page{&model};
        page.setClientModel(&client);
        page.setSession(&session);
        auto* start{page.findChild<QPushButton*>("startMining")};
        auto* stop{page.findChild<QPushButton*>("stopMining")};
        QVERIFY(start && stop);
        QVERIFY(start->isEnabled());
        QVERIFY(!stop->isEnabled());
        QCOMPARE(session.stats().hashes, uint64_t{0});
        QVERIFY(!session.stats().busy); // Loading a page must never start mining.
        start->click();
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        QVERIFY(!start->isEnabled());
        QVERIFY(stop->isEnabled());
        QVERIFY(!session.start(&model, 1)); // No duplicate fleet.
        QVERIFY(!session.start(&second_model, 1)); // Across wallets too.
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().accepted > 0, 120000);
        auto* address{page.findChild<QLabel*>("miningDestination")};
        QVERIFY(address);
        const auto first_destination{session.stats().destination};
        QVERIFY(!first_destination.empty());
        stop->click();
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 30000);
        QCOMPARE(session.stats().active_workers, 0U);
        QVERIFY(session.start(&second_model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        QVERIFY(session.stats().destination != first_destination);
        session.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 30000);
        SecureString passphrase;
        passphrase.assign("qt-mining-test-passphrase");
        QVERIFY(wallet->EncryptWallet(passphrase));
        QVERIFY(wallet->IsLocked());
        QVERIFY(session.start(&model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        QCOMPARE(session.stats().destination, first_destination);
        QVERIFY(wallet->IsLocked()); // Persisted payout needs no unlock.
        QVERIFY(wallet::RemoveWallet(context, second_wallet, std::nullopt));
        session.walletUnloaded(&second_model);
        QVERIFY(session.stats().busy); // Unrelated wallet unload leaves it running.
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        session.walletUnloaded(&model);
        QTRY_VERIFY_WITH_TIMEOUT(!session.stats().busy, 30000);
        QCOMPARE(session.stats().active_workers, 0U);
        QTRY_VERIFY_WITH_TIMEOUT(!session.owner(), 10000);
        QVERIFY(wallet::AddWallet(context, wallet));
        QVERIFY(session.start(&model, 1));
        QTRY_VERIFY_WITH_TIMEOUT(session.stats().hashes > 0, 30000);
        session.shutdown();
        QVERIFY(!session.stats().busy);
        QCOMPARE(session.stats().active_workers, 0U);
        QVERIFY(!session.start(&model, 1));
        QVERIFY(wallet::RemoveWallet(context, wallet, std::nullopt));
        setup.m_node.wallet_loader = nullptr;
    }
};

int main(int argc, char* argv[])
{
#ifndef WIN32
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "minimal");
#endif
    QApplication app{argc, argv};
    QCoreApplication::setOrganizationName("MercaturaMiningTests");
    QCoreApplication::setApplicationName("MercaturaMiningTests");
    QSettings settings;
    settings.clear();
    qRegisterMetaType<wallet::AddressPurpose>();
    MiningTests tests;
    const int result{QTest::qExec(&tests, argc, argv)};
    settings.clear();
    return result;
}
#include <miningtests.moc>
