// Copyright (c) 2015-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/test/wallettests.h>
#include <qt/test/util.h>

#include <wallet/coincontrol.h>
#include <interfaces/chain.h>
#include <interfaces/mining.h>
#include <interfaces/node.h>
#include <key_io.h>
#include <rpc/util.h>
#include <wallet/context.h>
#include <rpc/server.h>
#include <rpc/request.h>
#include <wallet/rpc/wallet.h>
#include <mining/solo.h>
#include <policy/policy.h>
#include <qt/askpassphrasedialog.h>
#include <qt/bitcoinamountfield.h>
#include <qt/bitcoinunits.h>
#include <qt/clientmodel.h>
#include <qt/coincontroldialog.h>
#include <qt/optionsmodel.h>
#include <qt/overviewpage.h>
#include <qt/platformstyle.h>
#include <qt/qvalidatedlineedit.h>
#include <qt/receivecoinsdialog.h>
#include <qt/receiverequestdialog.h>
#include <qt/recentrequeststablemodel.h>
#include <qt/sendcoinsdialog.h>
#include <qt/sendcoinsentry.h>
#include <qt/transactiontablemodel.h>
#include <qt/transactionview.h>
#include <qt/walletmodel.h>
#include <qt/walletmodeltransaction.h>
#include <qt/walletview.h>
#include <script/solver.h>
#include <test/util/setup_common.h>
#include <validation.h>
#include <wallet/test/util.h>
#include <wallet/wallet.h>
#include <wallet/walletdb.h>
#include <wallet/spend.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <stdexcept>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QObject>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QTextEdit>
#include <QListView>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QRadioButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QTreeWidgetItemIterator>

using wallet::AddWallet;
using wallet::CWallet;
using wallet::CreateMockableWalletDatabase;
using wallet::RemoveWallet;
using wallet::WALLET_FLAG_DESCRIPTORS;
using wallet::WALLET_FLAG_DISABLE_PRIVATE_KEYS;
using wallet::WalletContext;
using wallet::WalletDescriptor;
using wallet::WalletRescanReserver;

namespace
{
//! Press "Yes" or "Cancel" buttons in modal send confirmation dialog.
void ConfirmSend(QString* text = nullptr, QMessageBox::StandardButton confirm_type = QMessageBox::Yes)
{
    QTimer::singleShot(0, [text, confirm_type]() {
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->inherits("SendConfirmationDialog")) {
                SendConfirmationDialog* dialog = qobject_cast<SendConfirmationDialog*>(widget);
                if (text) *text = dialog->text();
                QAbstractButton* button = dialog->button(confirm_type);
                button->setEnabled(true);
                button->click();
            }
        }
    });
}

//! Send coins to address and return txid.
Txid SendCoins(CWallet& wallet, SendCoinsDialog& sendCoinsDialog, const CTxDestination& address, CAmount amount, bool rbf,
                  QMessageBox::StandardButton confirm_type = QMessageBox::Yes)
{
    QVBoxLayout* entries = sendCoinsDialog.findChild<QVBoxLayout*>("entries");
    SendCoinsEntry* entry = qobject_cast<SendCoinsEntry*>(entries->itemAt(0)->widget());
    entry->findChild<QValidatedLineEdit*>("payTo")->setText(QString::fromStdString(EncodeDestination(address)));
    entry->findChild<BitcoinAmountField*>("payAmount")->setValue(amount);
    sendCoinsDialog.findChild<QFrame*>("frameFee")
        ->findChild<QFrame*>("frameFeeSelection")
        ->findChild<QCheckBox*>("optInRBF")
        ->setCheckState(rbf ? Qt::Checked : Qt::Unchecked);
    Txid txid;
    boost::signals2::scoped_connection c(wallet.NotifyTransactionChanged.connect([&txid](const Txid& hash, ChangeType status) {
        if (status == CT_NEW) txid = hash;
    }));
    ConfirmSend(/*text=*/nullptr, confirm_type);
    bool invoked = QMetaObject::invokeMethod(&sendCoinsDialog, "sendButtonClicked", Q_ARG(bool, false));
    assert(invoked);
    return txid;
}

//! Find index of txid in transaction list.
QModelIndex FindTx(const QAbstractItemModel& model, const Txid& txid)
{
    QString hash = QString::fromStdString(txid.ToString());
    int rows = model.rowCount({});
    for (int row = 0; row < rows; ++row) {
        QModelIndex index = model.index(row, 0, {});
        if (model.data(index, TransactionTableModel::TxHashRole) == hash) {
            return index;
        }
    }
    return {};
}

//! Invoke bumpfee on txid and check results.
void BumpFee(TransactionView& view, const Txid& txid, bool expectDisabled, std::string expectError, bool cancel)
{
    QTableView* table = view.findChild<QTableView*>("transactionView");
    QModelIndex index = FindTx(*table->selectionModel()->model(), txid);
    QVERIFY2(index.isValid(), "Could not find BumpFee txid");

    // Select row in table, invoke context menu, and make sure bumpfee action is
    // enabled or disabled as expected.
    QAction* action = view.findChild<QAction*>("bumpFeeAction");
    table->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    action->setEnabled(expectDisabled);
    table->customContextMenuRequested({});
    QCOMPARE(action->isEnabled(), !expectDisabled);

    action->setEnabled(true);
    QString text;
    if (expectError.empty()) {
        ConfirmSend(&text, cancel ? QMessageBox::Cancel : QMessageBox::Yes);
    } else {
        ConfirmMessage(&text, 0ms);
    }
    action->trigger();
    QVERIFY(text.indexOf(QString::fromStdString(expectError)) != -1);
}

void CompareBalance(WalletModel& walletModel, CAmount expected_balance, QLabel* balance_label_to_check)
{
    BitcoinUnit unit = walletModel.getOptionsModel()->getDisplayUnit();
    QString balanceComparison = BitcoinUnits::formatWithUnit(unit, expected_balance, false, BitcoinUnits::SeparatorStyle::ALWAYS);
    QCOMPARE(balance_label_to_check->text().trimmed(), balanceComparison);
}

// Verify the 'useAvailableBalance' functionality. With and without manually selected coins.
// Case 1: No coin control selected coins.
// 'useAvailableBalance' should fill the amount edit box with the total available balance
// Case 2: With coin control selected coins.
// 'useAvailableBalance' should fill the amount edit box with the sum of the selected coins values.
void VerifyUseAvailableBalance(SendCoinsDialog& sendCoinsDialog, const WalletModel& walletModel)
{
    // Verify first entry amount and "useAvailableBalance" button
    QVBoxLayout* entries = sendCoinsDialog.findChild<QVBoxLayout*>("entries");
    QVERIFY(entries->count() == 1); // only one entry
    SendCoinsEntry* send_entry = qobject_cast<SendCoinsEntry*>(entries->itemAt(0)->widget());
    QVERIFY(send_entry->getValue().amount == 0);
    // Now click "useAvailableBalance", check updated balance (the entire wallet balance should be set)
    Q_EMIT send_entry->useAvailableBalance(send_entry);
    QVERIFY(send_entry->getValue().amount == walletModel.getCachedBalance().balance);

    // Now manually select two coins and click on "useAvailableBalance". Then check updated balance
    // (only the sum of the selected coins should be set).
    int COINS_TO_SELECT = 2;
    auto coins = walletModel.wallet().listCoins();
    CAmount sum_selected_coins = 0;
    int selected = 0;
    QVERIFY(coins.size() == 1); // context check, coins received only on one destination
    for (const auto& [outpoint, tx_out] : coins.begin()->second) {
        sendCoinsDialog.getCoinControl()->Select(outpoint);
        sum_selected_coins += tx_out.txout.nValue;
        if (++selected == COINS_TO_SELECT) break;
    }
    QVERIFY(selected == COINS_TO_SELECT);

    // Now that we have 2 coins selected, "useAvailableBalance" should update the balance label only with
    // the sum of them.
    Q_EMIT send_entry->useAvailableBalance(send_entry);
    QVERIFY(send_entry->getValue().amount == sum_selected_coins);
}

void SyncUpWallet(const std::shared_ptr<CWallet>& wallet, interfaces::Node& node)
{
    WalletRescanReserver reserver(*wallet);
    reserver.reserve();
    CWallet::ScanResult result = wallet->ScanForWalletTransactions(Params().GetConsensus().hashGenesisBlock, /*start_height=*/0, /*max_height=*/{}, reserver, /*fUpdate=*/true, /*save_progress=*/false);
    QCOMPARE(result.status, CWallet::ScanResult::SUCCESS);
    QCOMPARE(result.last_scanned_block, WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip()->GetBlockHash()));
    QVERIFY(result.last_failed_block.IsNull());
}

std::shared_ptr<CWallet> SetupDescriptorsWallet(interfaces::Node& node, TestChain100Setup& test, bool watch_only = false)
{
    std::shared_ptr<CWallet> wallet = std::make_shared<CWallet>(node.context()->chain.get(), "", CreateMockableWalletDatabase());
    LOCK(wallet->cs_wallet);
    wallet->SetWalletFlag(WALLET_FLAG_DESCRIPTORS);
    if (watch_only) {
        wallet->SetWalletFlag(WALLET_FLAG_DISABLE_PRIVATE_KEYS);
    } else {
        wallet->SetupDescriptorScriptPubKeyMans();
        Assert(wallet->InitializeMercaturaPQWallet());
    }

    if (watch_only) {
        // Retain the inherited classical descriptor only for the explicit
        // watch-only PSBT fixture.
        FlatSigningProvider provider;
        std::string error;
        const std::string key_str{HexStr(test.coinbaseKey.GetPubKey())};
        auto descs = Parse("combo(" + key_str + ")", provider, error, /* require_checksum=*/ false);
        assert(!descs.empty());
        assert(descs.size() == 1);
        auto& desc = descs.at(0);
        WalletDescriptor w_desc(std::move(desc), 0, 0, 1, 1);
        Assert(wallet->AddWalletDescriptor(w_desc, provider, "", false));
        const PKHash dest{test.coinbaseKey.GetPubKey()};
        wallet->SetAddressBook(dest, "", wallet::AddressPurpose::RECEIVE);
    }

    wallet->SetLastBlockProcessed(
        WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Height()),
        WITH_LOCK(node.context()->chainman->GetMutex(), return node.context()->chainman->ActiveChain().Tip()->GetBlockHash()));
    SyncUpWallet(wallet, node);
    wallet->SetBroadcastTransactions(true);
    return wallet;
}

struct MiniGUI {
public:
    SendCoinsDialog sendCoinsDialog;
    TransactionView transactionView;
    OptionsModel optionsModel;
    std::unique_ptr<ClientModel> clientModel;
    std::unique_ptr<WalletModel> walletModel;

    MiniGUI(interfaces::Node& node, const PlatformStyle* platformStyle) : sendCoinsDialog(platformStyle), transactionView(platformStyle), optionsModel(node) {
        bilingual_str error;
        QVERIFY(optionsModel.Init(error));
        clientModel = std::make_unique<ClientModel>(node, &optionsModel);
    }

    void initModelForWallet(interfaces::Node& node, const std::shared_ptr<CWallet>& wallet, const PlatformStyle* platformStyle)
    {
        WalletContext& context = *node.walletLoader().context();
        AddWallet(context, wallet);
        walletModel = std::make_unique<WalletModel>(interfaces::MakeWallet(context, wallet), *clientModel, platformStyle);
        RemoveWallet(context, wallet, /* load_on_start= */ std::nullopt);
        sendCoinsDialog.setModel(walletModel.get());
        transactionView.setModel(walletModel.get());
    }

};

//! Simple qt wallet tests.
//
// Test widgets can be debugged interactively calling show() on them and
// manually running the event loop, e.g.:
//
//     sendCoinsDialog.show();
//     QEventLoop().exec();
//
// This also requires overriding the default minimal Qt platform:
//
//     QT_QPA_PLATFORM=xcb     build/bin/test_bitcoin-qt  # Linux
//     QT_QPA_PLATFORM=windows build/bin/test_bitcoin-qt  # Windows
//     QT_QPA_PLATFORM=cocoa   build/bin/test_bitcoin-qt  # macOS
void TestGUI(interfaces::Node& node, const std::shared_ptr<CWallet>& wallet)
{
    // Create widgets for sending coins and listing transactions.
    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, wallet, platformStyle.get());
    WalletModel& walletModel = *mini_gui.walletModel;
    SendCoinsDialog& sendCoinsDialog = mini_gui.sendCoinsDialog;
    TransactionView& transactionView = mini_gui.transactionView;

    // Update walletModel cached balance which will trigger an update for the 'labelBalance' QLabel.
    walletModel.pollBalanceChanged();
    // Check balance in send dialog
    CompareBalance(walletModel, walletModel.wallet().getBalance(), sendCoinsDialog.findChild<QLabel*>("labelBalance"));

    // A syntactically valid classical address must produce an understandable
    // wallet error instead of preparing a payment to disabled ownership.
    QSignalSpy payment_errors{&walletModel, &WalletModel::message};
    for (const CTxDestination& dest : std::vector<CTxDestination>{PKHash{}, WitnessV0KeyHash{}}) {
        SendCoinsRecipient recipient;
        recipient.address = QString::fromStdString(EncodeDestination(dest));
        recipient.amount = COIN;
        QVERIFY(walletModel.validateAddress(recipient.address));
        WalletModelTransaction transaction{{recipient}};
        QCOMPARE(walletModel.prepareTransaction(transaction, {}).status, WalletModel::TransactionCreationFailed);
        QVERIFY(!transaction.getWtx());
        QCOMPARE(payment_errors.count(), 1);
        QVERIFY(payment_errors.takeFirst().at(1).toString().contains("disabled classical signature authorization"));
    }

    // Check 'UseAvailableBalance' functionality
    const auto pq_recipient = [](int tag, CAmount amount, bool subtract) {
        WitnessV2MercaturaPQ dest;
        dest.begin()[0] = tag;
        SendCoinsRecipient recipient;
        recipient.address = QString::fromStdString(EncodeDestination(dest));
        recipient.amount = amount;
        recipient.fSubtractFeeFromAmount = subtract;
        return recipient;
    };
    for (bool subtract : {false, true}) {
        for (const auto& amounts : std::vector<std::vector<CAmount>>{{COIN}, {COIN, 2 * COIN}}) {
            QList<SendCoinsRecipient> recipients;
            CAmount expected{0};
            for (CAmount amount : amounts) {
                recipients.push_back(pq_recipient(recipients.size() + 1, amount, subtract));
                expected += amount;
            }
            WalletModelTransaction tx{recipients};
            QCOMPARE(walletModel.prepareTransaction(tx, {}).status, WalletModel::OK);
            QVERIFY(tx.getWtx());
            QCOMPARE(tx.getTotalTransactionAmount() + (subtract ? tx.getTransactionFee() : 0), expected);
        }
        for (const auto& [amounts, status] : std::vector<std::pair<std::vector<CAmount>, WalletModel::StatusCode>>{
                 {{0}, WalletModel::InvalidAmount}, {{-1}, WalletModel::InvalidAmount},
                 {{MAX_MONEY}, WalletModel::AmountExceedsBalance},
                 {{MAX_MONEY / 2, MAX_MONEY - MAX_MONEY / 2}, WalletModel::AmountExceedsBalance},
                 {{MAX_MONEY + 1}, WalletModel::InvalidAmount},
                 {{MAX_MONEY - 2, 3}, WalletModel::InvalidAmount},
                 {std::vector<CAmount>(10, MAX_MONEY), WalletModel::InvalidAmount}}) {
            QList<SendCoinsRecipient> recipients;
            for (CAmount amount : amounts) recipients.push_back(pq_recipient(recipients.size() + 1, amount, subtract));
            WalletModelTransaction tx{recipients};
            QCOMPARE(walletModel.prepareTransaction(tx, {}).status, status);
            QVERIFY(!tx.getWtx());
        }
    }
    {
        SendCoinsDialog excessive{platformStyle.get()};
        excessive.setModel(&walletModel);
        for (int i = 1; i <= 10; ++i) excessive.pasteEntry(pq_recipient(i, MAX_MONEY, false));
        QSignalSpy errors{&excessive, &SendCoinsDialog::message};
        QVERIFY(QMetaObject::invokeMethod(&excessive, "sendButtonClicked", Q_ARG(bool, false)));
        QCOMPARE(errors.count(), 1);
        QVERIFY(errors.first().at(1).toString().contains("monetary safety limit"));
        CoinControlDialog::payAmounts = QList<CAmount>(10, MAX_MONEY);
        auto* fee = excessive.findChild<QLabel*>("labelCoinControlFee");
        QVERIFY(fee);
        fee->setText("Not calculated");
        CoinControlDialog::updateLabels(*excessive.getCoinControl(), &walletModel, &excessive);
        QCOMPARE(fee->text(), QString{"Not calculated"});
        CoinControlDialog::payAmounts.clear();
    }

    VerifyUseAvailableBalance(sendCoinsDialog, walletModel);

    // Send two transactions, and verify they are added to transaction list.
    TransactionTableModel* transactionTableModel = walletModel.getTransactionTableModel();
    QCOMPARE(transactionTableModel->rowCount({}), 105);
    const CTxDestination external_pq_recipient{
        WitnessV2MercaturaPQ{}
    };
    Txid txid1 = SendCoins(*wallet.get(), sendCoinsDialog, external_pq_recipient, 5 * COIN, /*rbf=*/false);
    Txid txid2 = SendCoins(*wallet.get(), sendCoinsDialog, external_pq_recipient, 10 * COIN, /*rbf=*/true);
    // Transaction table model updates on a QueuedConnection, so process events to ensure it's updated.
    qApp->processEvents();
    QCOMPARE(transactionTableModel->rowCount({}), 107);
    QVERIFY(FindTx(*transactionTableModel, txid1).isValid());
    QVERIFY(FindTx(*transactionTableModel, txid2).isValid());

    // Call bumpfee. Test canceled fullrbf bump, canceled bip-125-rbf bump, passing bump, and then failing bump.
    BumpFee(transactionView, txid1, /*expectDisabled=*/false, /*expectError=*/{}, /*cancel=*/true);
    BumpFee(transactionView, txid2, /*expectDisabled=*/false, /*expectError=*/{}, /*cancel=*/true);
    BumpFee(transactionView, txid2, /*expectDisabled=*/false, /*expectError=*/{}, /*cancel=*/false);
    BumpFee(transactionView, txid2, /*expectDisabled=*/true, /*expectError=*/"already bumped", /*cancel=*/false);

    // Check current balance on OverviewPage
    OverviewPage overviewPage(platformStyle.get());
    overviewPage.setWalletModel(&walletModel);
    walletModel.pollBalanceChanged(); // Manual balance polling update
    CompareBalance(walletModel, walletModel.wallet().getBalance(), overviewPage.findChild<QLabel*>("labelBalance"));

    // Check Request Payment button
    ReceiveCoinsDialog receiveCoinsDialog(platformStyle.get());
    receiveCoinsDialog.setModel(&walletModel);
    RecentRequestsTableModel* requestTableModel = walletModel.getRecentRequestsTableModel();

    // Label input
    QLineEdit* labelInput = receiveCoinsDialog.findChild<QLineEdit*>("reqLabel");
    labelInput->setText("TEST_LABEL_1");

    // Amount input
    BitcoinAmountField* amountInput = receiveCoinsDialog.findChild<BitcoinAmountField*>("reqAmount");
    amountInput->setValue(1);

    // Message input
    QLineEdit* messageInput = receiveCoinsDialog.findChild<QLineEdit*>("reqMessage");
    messageInput->setText("TEST_MESSAGE_1");
    int initialRowCount = requestTableModel->rowCount({});
    QPushButton* requestPaymentButton = receiveCoinsDialog.findChild<QPushButton*>("receiveButton");
    requestPaymentButton->click();
    QString address;
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (widget->inherits("ReceiveRequestDialog")) {
            ReceiveRequestDialog* receiveRequestDialog = qobject_cast<ReceiveRequestDialog*>(widget);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("payment_header")->text(), QString("Payment information"));
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("uri_tag")->text(), QString("URI:"));
            QString uri = receiveRequestDialog->QObject::findChild<QLabel*>("uri_content")->text();
            QCOMPARE(uri.count("mercatura:"), 2);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("address_tag")->text(), QString("Address:"));
            QVERIFY(address.isEmpty());
            address = receiveRequestDialog->QObject::findChild<QLabel*>("address_content")->text();
            QVERIFY(!address.isEmpty());

            QCOMPARE(uri.count("amount=0.01"), 2);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("amount_tag")->text(), QString("Amount:"));
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("amount_content")->text(), QString::fromStdString("0.01 " + CURRENCY_UNIT));

            QCOMPARE(uri.count("label=TEST_LABEL_1"), 2);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("label_tag")->text(), QString("Label:"));
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("label_content")->text(), QString("TEST_LABEL_1"));

            QCOMPARE(uri.count("message=TEST_MESSAGE_1"), 2);
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("message_tag")->text(), QString("Message:"));
            QCOMPARE(receiveRequestDialog->QObject::findChild<QLabel*>("message_content")->text(), QString("TEST_MESSAGE_1"));
        }
    }

    // Clear button
    QPushButton* clearButton = receiveCoinsDialog.findChild<QPushButton*>("clearButton");
    clearButton->click();
    QCOMPARE(labelInput->text(), QString(""));
    QCOMPARE(amountInput->value(), CAmount(0));
    QCOMPARE(messageInput->text(), QString(""));

    // Check addition to history
    int currentRowCount = requestTableModel->rowCount({});
    QCOMPARE(currentRowCount, initialRowCount+1);

    // Check addition to wallet
    std::vector<std::string> requests = walletModel.wallet().getAddressReceiveRequests();
    QCOMPARE(requests.size(), size_t{1});
    RecentRequestEntry entry;
    SpanReader{MakeByteSpan(requests[0])} >> entry;
    QCOMPARE(entry.nVersion, int{1});
    QCOMPARE(entry.id, int64_t{1});
    QVERIFY(entry.date.isValid());
    QCOMPARE(entry.recipient.address, address);
    QCOMPARE(entry.recipient.label, QString{"TEST_LABEL_1"});
    QCOMPARE(entry.recipient.amount, CAmount{1});
    QCOMPARE(entry.recipient.message, QString{"TEST_MESSAGE_1"});
    QCOMPARE(entry.recipient.sPaymentRequest, std::string{});
    QCOMPARE(entry.recipient.authenticatedMerchant, QString{});

    // Check Remove button
    QTableView* table = receiveCoinsDialog.findChild<QTableView*>("recentRequestsView");
    table->selectRow(currentRowCount-1);
    QPushButton* removeRequestButton = receiveCoinsDialog.findChild<QPushButton*>("removeRequestButton");
    removeRequestButton->click();
    QCOMPARE(requestTableModel->rowCount({}), currentRowCount-1);

    // Check removal from wallet
    QCOMPARE(walletModel.wallet().getAddressReceiveRequests().size(), size_t{0});
}

void TestGUIWatchOnly(interfaces::Node& node, TestChain100Setup& test)
{
    const std::shared_ptr<CWallet>& wallet = SetupDescriptorsWallet(node, test, /*watch_only=*/true);

    // Create widgets and init models
    std::unique_ptr<const PlatformStyle> platformStyle(PlatformStyle::instantiate("other"));
    MiniGUI mini_gui(node, platformStyle.get());
    mini_gui.initModelForWallet(node, wallet, platformStyle.get());
    WalletModel& walletModel = *mini_gui.walletModel;
    SendCoinsDialog& sendCoinsDialog = mini_gui.sendCoinsDialog;

    // Update walletModel cached balance which will trigger an update for the 'labelBalance' QLabel.
    walletModel.pollBalanceChanged();
    // Check balance in send dialog
    CompareBalance(walletModel, walletModel.wallet().getBalances().balance,
                   sendCoinsDialog.findChild<QLabel*>("labelBalance"));

    // Set change address
    sendCoinsDialog.getCoinControl()->destChange = WitnessV2MercaturaPQ{};

    // Time to reject "save" PSBT dialog ('SendCoins' locks the main thread until the dialog receives the event).
    QTimer timer;
    timer.setInterval(500);
    QObject::connect(&timer, &QTimer::timeout, [&](){
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->inherits("QMessageBox") && widget->objectName().compare("psbt_copied_message") == 0) {
                QMessageBox* dialog = qobject_cast<QMessageBox*>(widget);
                QAbstractButton* button = dialog->button(QMessageBox::Discard);
                button->setEnabled(true);
                button->click();
                timer.stop();
                break;
            }
        }
    });
    timer.start(500);

    // Send tx and verify PSBT copied to the clipboard.
    SendCoins(*wallet.get(), sendCoinsDialog, WitnessV2MercaturaPQ{}, 5 * COIN, /*rbf=*/false, QMessageBox::Save);
    const std::string& psbt_string = QApplication::clipboard()->text().toStdString();
    QVERIFY(!psbt_string.empty());

    // Decode psbt
    std::optional<std::vector<unsigned char>> decoded_psbt = DecodeBase64(psbt_string);
    QVERIFY(decoded_psbt);
    PartiallySignedTransaction psbt;
    std::string err;
    QVERIFY(DecodeRawPSBT(psbt, MakeByteSpan(*decoded_psbt), err));
}

void TestGUI(interfaces::Node& node)
{
    // Set up wallet and chain with 105 blocks (5 mature blocks for spending).
    TestChain100Setup test;
    for (int i = 0; i < 5; ++i) {
        test.CreateAndProcessBlock({}, GetScriptForRawPubKey(test.coinbaseKey.GetPubKey()));
    }
    auto wallet_loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = wallet_loader.get();
    node.setContext(&test.m_node);

    // "Full" GUI tests, use descriptor wallet
    const std::shared_ptr<CWallet>& desc_wallet = SetupDescriptorsWallet(node, test);

    // Fund the full GUI wallet through Mercatura's native PQ ownership path.
    // Mine 105 blocks to one wallet-owned PQ destination so the first few
    // coinbases are mature and spendable, while preserving the historical
    // 105-row transaction-table fixture.
    auto pq_funding_destination{
        desc_wallet->GetNewDestination(
            OutputType::BECH32M,
            "qt-pq-funding")
    };
    QVERIFY(pq_funding_destination);
    QVERIFY(
        std::get_if<WitnessV2MercaturaPQ>(
            &*pq_funding_destination) != nullptr);

    for (int i = 0; i < 105; ++i) {
        test.CreateAndProcessBlock(
            {},
            GetScriptForDestination(
                *pq_funding_destination));
    }

    desc_wallet->SetLastBlockProcessed(
        WITH_LOCK(test.m_node.chainman->GetMutex(), return test.m_node.chainman->ActiveChain().Height()),
        WITH_LOCK(test.m_node.chainman->GetMutex(), return test.m_node.chainman->ActiveChain().Tip()->GetBlockHash()));
    SyncUpWallet(desc_wallet, node);

    TestGUI(node, desc_wallet);

    // Legacy watch-only wallet test
    // Verify PSBT creation.
    TestGUIWatchOnly(node, test);
}

} // namespace

void WalletTests::walletTests()
{
#ifdef Q_OS_MACOS
    if (QApplication::platformName() == "minimal") {
        // Disable for mac on "minimal" platform to avoid crashes inside the Qt
        // framework when it tries to look up unimplemented cocoa functions,
        // and fails to handle returned nulls
        // (https://bugreports.qt.io/browse/QTBUG-49686).
        qWarning() << "Skipping WalletTests on mac build with 'minimal' platform set due to Qt bugs. To run AppTests, invoke "
                      "with 'QT_QPA_PLATFORM=cocoa test_bitcoin-qt' on mac, or else use a linux or windows build.";
        return;
    }
#endif
    TestGUI(m_node);
}

void WalletTests::encryptedReceiveTests()
{
    TestChain100Setup test{ChainType::REGTEST, {.extra_args={"-mercaweaveheight=1"}}};
    auto loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = loader.get();
    m_node.setContext(&test.m_node);
    const auto wallet = SetupDescriptorsWallet(m_node, test);
    const std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
    MiniGUI gui(m_node, style.get());
    gui.initModelForWallet(m_node, wallet, style.get());
    WalletView view(gui.walletModel.get(), style.get(), nullptr);
    auto* receive = view.findChild<ReceiveCoinsDialog*>();
    QVERIFY(receive);
    auto* selector = receive->findChild<QComboBox*>("receiveAddressType");
    auto* button = receive->findChild<QPushButton*>("receiveButton");
    QVERIFY(selector && button);
    auto* requests = gui.walletModel->getRecentRequestsTableModel();
    QSignalSpy unlocks(gui.walletModel.get(), &WalletModel::requireUnlock);
    const SecureString passphrase{"qt-receive-test-passphrase"};

    const auto generate = [&](int version, bool locked) {
        selector->setCurrentIndex(version - 2);
        QVERIFY(button->isEnabled());
        const int before = requests->rowCount({});
        button->click();
        QCOMPARE(requests->rowCount({}), before + 1);
        const auto address = requests->entry(0).recipient.address;
        int actual_version;
        std::vector<unsigned char> program;
        QVERIFY(GetScriptForDestination(DecodeDestination(address.toStdString())).IsWitnessProgram(actual_version, program));
        QCOMPARE(actual_version, version);
        QCOMPARE(program.size(), size_t{32});
        QCOMPARE(wallet->IsLocked(), locked);
        if (locked) QVERIFY(!WITH_LOCK(wallet->cs_wallet, return wallet->HasMercaturaPQPlaintextSeed()));
        for (auto* request : receive->findChildren<ReceiveRequestDialog*>()) request->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::processEvents();
        QVERIFY(button->isEnabled());
    };

    for (int version : {2, 3}) generate(version, false);
    QCOMPARE(unlocks.count(), 0);
    QVERIFY(wallet->EncryptWallet(passphrase));
    QCoreApplication::processEvents();
    QVERIFY(button->isEnabled());
    // A newly opened Receive tab must also permit the locked-wallet workflow.
    ReceiveCoinsDialog locked_receive(style.get());
    locked_receive.setModel(gui.walletModel.get());
    QVERIFY(locked_receive.findChild<QPushButton*>("receiveButton")->isEnabled());

    // Drive the existing WalletView passphrase dialog, including its failure UI.
    const auto answer_unlock = [&](const QString& answer, bool cancel) {
        QTimer::singleShot(0, receive, [&, answer, cancel] {
            auto* prompt = qobject_cast<AskPassphraseDialog*>(QApplication::activeModalWidget());
            QVERIFY(prompt);
            if (!cancel) {
                prompt->findChild<QLineEdit*>("passEdit1")->setText(answer);
                if (answer == "wrong") {
                    QString error;
                    ConfirmMessage(&error, 0ms);
                    prompt->accept();
                    QVERIFY(error.contains("incorrect"));
                    QVERIFY(wallet->IsLocked());
                } else {
                    prompt->accept();
                    return;
                }
            }
            prompt->reject();
            ConfirmMessage(nullptr, 0ms);
        });
    };
    for (int version : {2, 3}) {
        selector->setCurrentIndex(version - 2);
        for (bool cancel : {true, false}) {
            const int before = requests->rowCount({});
            const int prompts = unlocks.count();
            answer_unlock("wrong", cancel);
            button->click();
            QCOMPARE(unlocks.count(), prompts + 1);
            QCOMPARE(requests->rowCount({}), before);
            QVERIFY(wallet->IsLocked());
            QVERIFY(!WITH_LOCK(wallet->cs_wallet, return wallet->HasMercaturaPQPlaintextSeed()));
        }
        const int prompts = unlocks.count();
        answer_unlock(QString::fromStdString(std::string{passphrase.begin(), passphrase.end()}), false);
        generate(version, true);
        QCOMPARE(unlocks.count(), prompts + 1);
    }
    QVERIFY(wallet->Unlock(passphrase));
    const int prompts = unlocks.count();
    for (int version : {2, 3}) generate(version, false);
    QCOMPARE(unlocks.count(), prompts);
    QVERIFY(wallet->Lock());
}

void WalletTests::mercaweaveReceiveAndSendTests()
{
    TestChain100Setup test{ChainType::REGTEST, {.extra_args={"-mercaweaveheight=101"}}};
    auto loader = interfaces::MakeWalletLoader(*test.m_node.chain, *Assert(test.m_node.args));
    test.m_node.wallet_loader = loader.get();
    m_node.setContext(&test.m_node);
    m_node.setNetworkActive(false);
    QVERIFY(!m_node.getNetworkActive());
    const auto wallet = SetupDescriptorsWallet(m_node, test);
    const std::unique_ptr<const PlatformStyle> style{PlatformStyle::instantiate("other")};
    MiniGUI gui(m_node, style.get());
    gui.initModelForWallet(m_node, wallet, style.get());
    ReceiveCoinsDialog dialog(style.get());
    dialog.setModel(gui.walletModel.get());
    auto* selector = dialog.findChild<QComboBox*>("receiveAddressType");
    auto* button = dialog.findChild<QPushButton*>("receiveButton");
    QVERIFY(selector && button);
    QCOMPARE(selector->count(), 2);
    QCOMPARE(selector->currentIndex(), 0);
    QCOMPARE(selector->itemText(0), QString{"Standard PQ — Witness v2"});
    QCOMPARE(selector->itemText(1), QString{"MercaWeave Grouped PQ — Witness v3"});
    auto* items = qobject_cast<QStandardItemModel*>(selector->model());
    auto* spending = gui.sendCoinsDialog.findChild<QComboBox*>("spendingMode");
    QVERIFY(spending && !spending->isHidden());
    QCOMPARE(spending->count(), 3);
    QCOMPARE(spending->currentIndex(), 0);
    QCOMPARE(spending->itemText(0), QString{"Automatic (Recommended)"});
    QCOMPARE(spending->itemText(1), QString{"Standard PQ — Witness v2 only"});
    QCOMPARE(spending->itemText(2), QString{"MercaWeave — Witness v3 only"});
    QVERIFY(!qobject_cast<QStandardItemModel*>(spending->model())->item(2)->isEnabled());
    spending->setCurrentIndex(2);
    QVERIFY(!gui.sendCoinsDialog.findChild<QPushButton*>("sendButton")->isEnabled());
    spending->setCurrentIndex(0);
    QVERIFY(items && !items->item(1)->isEnabled());
    QVERIFY(button->isEnabled());
    selector->setCurrentIndex(1);
    QVERIFY(!button->isEnabled());
    QVERIFY(!gui.walletModel->wallet().getNewMercaWeaveDestination("premature"));

    test.CreateAndProcessBlock({}, CScript{} << OP_TRUE);
    wallet->SetLastBlockProcessed(101, test.m_node.chainman->ActiveChain().Tip()->GetBlockHash());
    SyncUpWallet(wallet, m_node);
    QVERIFY(QMetaObject::invokeMethod(&dialog, "updateAddressTypes"));
    QVERIFY(items->item(1)->isEnabled());
    QVERIFY(button->isEnabled());
    dialog.findChild<QLineEdit*>("reqLabel")->setText("Grouped request");
    dialog.findChild<QLineEdit*>("reqMessage")->setText("Native receive workflow");
    const auto capture = qEnvironmentVariable("MERCAWEAVE_QT_CAPTURE");
    if (!capture.isEmpty()) {
        dialog.resize(800, 500);
        dialog.show();
        qApp->processEvents();
        QVERIFY(dialog.grab().save(capture));
    }
    const int before = gui.walletModel->getRecentRequestsTableModel()->rowCount({});
    button->click();
    QCOMPARE(gui.walletModel->getRecentRequestsTableModel()->rowCount({}), before + 1);
    const auto requests = gui.walletModel->wallet().getAddressReceiveRequests();
    QCOMPARE(requests.size(), size_t{1});
    RecentRequestEntry request;
    SpanReader{MakeByteSpan(requests[0])} >> request;
    QCOMPARE(request.recipient.label, QString{"Grouped request"});
    const auto destination = DecodeDestination(request.recipient.address.toStdString());
    int version;
    std::vector<unsigned char> program;
    QVERIFY(GetScriptForDestination(destination).IsWitnessProgram(version, program));
    QCOMPARE(version, 3);
    QCOMPARE(program.size(), size_t{32});
    QVERIFY(wallet->GetPQGroupRecord(GetScriptForDestination(destination)));
    bool request_shown{false};
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (auto* request_dialog = qobject_cast<ReceiveRequestDialog*>(widget)) {
            request_shown = true;
            QCOMPARE(request_dialog->findChild<QLabel*>("address_content")->text(), request.recipient.address);
            QVERIFY(QMetaObject::invokeMethod(request_dialog, "on_btnCopyAddress_clicked"));
            QCOMPARE(QApplication::clipboard()->text(), request.recipient.address);
            request_dialog->close();
        }
    }
    QVERIFY(request_shown);
    spending->setCurrentIndex(2);
    auto& chainstate = test.m_node.chainman->ActiveChainstate();
    auto* activated_tip = WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Tip());
    BlockValidationState state;
    QVERIFY(chainstate.InvalidateBlock(state, activated_tip));
    QVERIFY(chainstate.ActivateBestChain(state));
    QCOMPARE(WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Height()), 100);
    QTRY_VERIFY_WITH_TIMEOUT(!button->isEnabled(), 3000);
    QTRY_VERIFY(!qobject_cast<QStandardItemModel*>(spending->model())->item(2)->isEnabled());
    QCOMPARE(spending->currentIndex(), 2);
    QVERIFY(!gui.sendCoinsDialog.findChild<QPushButton*>("sendButton")->isEnabled());
    QCOMPARE(selector->currentIndex(), 1);
    QVERIFY(!items->item(1)->isEnabled());
    {
        LOCK(cs_main);
        chainstate.ResetBlockFailureFlags(activated_tip);
        test.m_node.chainman->RecalculateBestHeader();
    }
    BlockValidationState restored;
    QVERIFY(chainstate.ActivateBestChain(restored));
    QTRY_VERIFY_WITH_TIMEOUT(button->isEnabled(), 3000);

    QTRY_VERIFY(qobject_cast<QStandardItemModel*>(spending->model())->item(2)->isEnabled());
    spending->setCurrentIndex(0);

    // Exercise normal Qt Send with real matured native v2/v3 mining rewards.
    // No fixture capability, injected coins or classical authorization is used.
    const auto standard = wallet->GetNewDestination(OutputType::BECH32M, "qt-mixed-funding");
    const auto change = wallet->GetNewPQGroupDestination("qt-group-change", 0, 1);
    const auto other_group = wallet->GetNewPQGroupDestination("qt-other-group", 1, 0);
    QVERIFY(standard && change && other_group);
    COutPoint other_funding;
    {
        mining::SoloWorkProvider provider{interfaces::MakeMining(test.m_node, false),
            GetScriptForDestination(destination), EncodeDestination(destination), true};
        const auto job = provider.GetJob();
        QVERIFY(job && job->coinbase);
        QCOMPARE(job->height, int64_t{102});
        QVERIFY(job->coinbase->vout[0].scriptPubKey == GetScriptForDestination(destination));
    }
    bool malformed_reward_rejected{false};
    try {
        (void)mining::SoloWorkProvider{interfaces::MakeMining(test.m_node, false),
            CScript{} << OP_3 << std::vector<unsigned char>(16, 1), "", true};
    } catch (const std::runtime_error&) {
        malformed_reward_rejected = true;
    }
    QVERIFY(malformed_reward_rejected);
    std::vector<COutPoint> funding;
    CAmount available{0};
    for (int i = 0; i < 105; ++i) {
        const auto block = test.CreateAndProcessBlock({},
            GetScriptForDestination(i == 3 ? *other_group : i == 0 || i == 2 ? destination : *standard));
        if (i == 3) other_funding = COutPoint{block.vtx[0]->GetHash(), 0};
        if (i < 3) {
            funding.emplace_back(block.vtx[0]->GetHash(), 0);
            available += block.vtx[0]->vout[0].nValue;
        }
    }
    QVERIFY(available > 1000000);
    QCOMPARE(WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Height()), 206);
    wallet->SetLastBlockProcessed(206,
        WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Tip()->GetBlockHash()));
    SyncUpWallet(wallet, m_node);
    gui.walletModel->pollBalanceChanged();
    QTRY_COMPARE(gui.walletModel->getTransactionTableModel()->pendingNotificationCount(), size_t{0});
    // A cold encrypted load must republish existing grouped outputs to the
    // actual Coin Control model on unlock, without a rescan.
    const SecureString cold_passphrase{"qt-cold-index-test-passphrase"};
    {
        auto cold = std::make_shared<CWallet>(test.m_node.chain.get(), "cold-qt", wallet::DuplicateMockDatabase(wallet->GetDatabase()));
        bilingual_str error;
        std::vector<bilingual_str> warnings;
        QVERIFY(cold->PopulateWalletFromDB(error, warnings) == wallet::DBErrors::LOAD_OK);
        QVERIFY(cold->EncryptWallet(cold_passphrase));
        // This branch exercises the one-time legacy migration. Newly issued
        // and migrated wallets are checked below without erasing the certificate.
        QVERIFY(cold->GetDatabase().MakeBatch()->Erase(wallet::DBKeys::PQGROUP_MONITORING));
        cold = std::make_shared<CWallet>(test.m_node.chain.get(), "cold-qt", wallet::DuplicateMockDatabase(cold->GetDatabase()));
        QVERIFY(cold->PopulateWalletFromDB(error, warnings) == wallet::DBErrors::LOAD_OK);
        cold->SetLastBlockProcessed(206, WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Tip()->GetBlockHash()));
        MiniGUI cold_gui(m_node, style.get());
        cold_gui.initModelForWallet(m_node, cold, style.get());
        QVERIFY(cold->IsLocked());
        QVERIFY(cold_gui.walletModel->wallet().isPQGroupPending(destination));
        QVERIFY(!cold_gui.walletModel->wallet().isSpendable(destination));
        auto* cold_control = cold_gui.sendCoinsDialog.getCoinControl();
        const auto change_text = request.recipient.address;
        cold_gui.sendCoinsDialog.findChild<QLineEdit*>("lineEditCoinControlChange")->setText(change_text);
        cold_gui.sendCoinsDialog.findChild<QCheckBox*>("checkBoxCoinControlChange")->setChecked(true);
        QVERIFY(cold_gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlChangeLabel")->text().contains("Unknown change"));
        QVERIFY(!IsValidDestination(cold_control->destChange));
        const auto has_grouped_coin = [&]() {
            CoinControlDialog coins(*cold_control, cold_gui.walletModel.get(), style.get());
            auto* tree = coins.findChild<QTreeWidget*>("treeWidget");
            for (QTreeWidgetItemIterator it(tree); *it; ++it) {
                if ((*it)->text(6) == "MercaWeave (v3)") return true;
            }
            return false;
        };
        QVERIFY(!has_grouped_coin());
        {
            auto corrupt_database = wallet::DuplicateMockDatabase(cold->GetDatabase());
            {
                auto batch = corrupt_database->MakeBatch();
                wallet::PQGroupRecords records;
                QVERIFY(batch->Read(wallet::DBKeys::PQGROUP_RECORDS, records));
                records.mac[0] ^= 1;
                QVERIFY(batch->Write(wallet::DBKeys::PQGROUP_RECORDS, records));
            }
            auto corrupt_wallet = std::make_shared<CWallet>(test.m_node.chain.get(), "corrupt-qt", std::move(corrupt_database));
            QVERIFY(corrupt_wallet->PopulateWalletFromDB(error, warnings) == wallet::DBErrors::LOAD_OK);
            corrupt_wallet->SetLastBlockProcessed(206,
                WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Tip()->GetBlockHash()));
            MiniGUI corrupt_gui(m_node, style.get());
            corrupt_gui.initModelForWallet(m_node, corrupt_wallet, style.get());
            QVERIFY(!corrupt_gui.walletModel->setWalletLocked(false, SecureString{"wrong"}));
            try {
                corrupt_gui.walletModel->setWalletLocked(false, cold_passphrase);
                QFAIL("Expected PQ metadata authentication error");
            } catch (const std::runtime_error& failure) {
                QVERIFY(QString::fromUtf8(failure.what()).contains("PQ group metadata authentication failed"));
            }
            QVERIFY_EXCEPTION_THROWN(corrupt_gui.walletModel->changePassphrase(cold_passphrase, SecureString{"replacement"}), std::runtime_error);
            QVERIFY(corrupt_wallet->IsLocked());
            QVERIFY(corrupt_wallet->PQGroupAuthenticationPending());
        }
        const auto verify_authenticated_accounting = [&] {
            auto accounting_wallet = std::make_shared<CWallet>(test.m_node.chain.get(), "accounting-qt",
                wallet::DuplicateMockDatabase(cold->GetDatabase()));
            QVERIFY(accounting_wallet->PopulateWalletFromDB(error, warnings) == wallet::DBErrors::LOAD_OK);
            accounting_wallet->SetLastBlockProcessed(206,
                WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Tip()->GetBlockHash()));
            MiniGUI accounting_gui(m_node, style.get());
            accounting_gui.initModelForWallet(m_node, accounting_wallet, style.get());
            auto* accounting_control = accounting_gui.sendCoinsDialog.getCoinControl();
            accounting_gui.sendCoinsDialog.findChild<QLineEdit*>("lineEditCoinControlChange")->setText(change_text);
            accounting_gui.sendCoinsDialog.findChild<QCheckBox*>("checkBoxCoinControlChange")->setChecked(true);
            const auto has_accounting_grouped_coin = [&] {
                CoinControlDialog coins(*accounting_control, accounting_gui.walletModel.get(), style.get());
                for (QTreeWidgetItemIterator it(coins.findChild<QTreeWidget*>("treeWidget")); *it; ++it) {
                    if ((*it)->text(6) == "MercaWeave (v3)") return true;
                }
                return false;
            };
            // Keep every view alive across authentication. No polling timer,
            // new block, incoming transaction, rescan or wallet reload follows.
            OverviewPage accounting_overview(style.get());
            accounting_overview.setWalletModel(accounting_gui.walletModel.get());
            accounting_gui.walletModel->pollBalanceChanged();
            const auto pending_balance = accounting_gui.walletModel->getCachedBalance().balance;
            const auto expected_balances = gui.walletModel->wallet().getBalances();
            const auto expected_balance = expected_balances.balance;
            QVERIFY(expected_balance > pending_balance);
            CoinControlDialog open_coins(*accounting_control, accounting_gui.walletModel.get(), style.get());
            const auto open_has_grouped_coin = [&] {
                for (QTreeWidgetItemIterator it(open_coins.findChild<QTreeWidget*>("treeWidget")); *it; ++it) {
                    if ((*it)->text(6) == "MercaWeave (v3)") return true;
                }
                return false;
            };
            auto* history = accounting_gui.walletModel->getTransactionTableModel();
            QSignalSpy ownership_changed(accounting_gui.walletModel.get(), &WalletModel::ownershipChanged);
            QSignalSpy balance_changed(accounting_gui.walletModel.get(), &WalletModel::balanceChanged);
            QSignalSpy history_reset(history, &QAbstractItemModel::modelReset);
            QSignalSpy history_inserted(history, &QAbstractItemModel::rowsInserted);
            const auto authentication_tip = accounting_gui.walletModel->getLastBlockProcessed();
            const auto authentication_tx_count = accounting_gui.walletModel->wallet().getWalletTxs().size();
            QSignalSpy network_changed(accounting_gui.clientModel.get(), &ClientModel::networkActiveChanged);
            QSignalSpy blocks_changed(accounting_gui.clientModel.get(), &ClientModel::numBlocksChanged);
            QVERIFY(accounting_gui.walletModel->wallet().getBalances().authentication_pending);
            QVERIFY(!accounting_overview.findChild<QLabel*>("labelBalance")->text().contains("authentication"));
            accounting_overview.showOutOfSyncWarning(false);
            QVERIFY(!accounting_overview.findChild<QPushButton*>("labelWalletStatus")->isHidden());
            QVERIFY(!FindTx(*history, funding[0].hash).isValid());
            QVERIFY(!open_has_grouped_coin());
            QVERIFY(!accounting_wallet->Unlock(SecureString{"wrong"}));
            qApp->processEvents();
            QCOMPARE(ownership_changed.count(), 0);
            QCOMPARE(history_reset.count(), 0);
            QCOMPARE(accounting_gui.walletModel->getCachedBalance().balance, pending_balance);
            QVERIFY(!has_accounting_grouped_coin());
            QVERIFY(accounting_wallet->Unlock(cold_passphrase));
            // Relock before queued GUI notifications run: public accounting must
            // not depend on keeping the private seed available.
            QVERIFY(accounting_wallet->Lock());
            QVERIFY(accounting_wallet->IsLocked());
            QTRY_COMPARE(ownership_changed.count(), 1);
            QVERIFY(!m_node.getNetworkActive());
            QCOMPARE(network_changed.count(), 0);
            QCOMPARE(blocks_changed.count(), 0);
            QVERIFY(accounting_gui.walletModel->getLastBlockProcessed() == authentication_tip);
            QCOMPARE(accounting_gui.walletModel->wallet().getWalletTxs().size(), authentication_tx_count);
            QCOMPARE(balance_changed.count(), 1);
            QCOMPARE(history_reset.count(), 1);
            QCOMPARE(history_inserted.count(), 0);
            // Check balances and table contents independently: a balance refresh
            // must not serve as evidence that historical rows were reconstructed.
            const auto verify_balances = [&] {
                QCOMPARE(accounting_gui.walletModel->getCachedBalance().balance, expected_balance);
                CompareBalance(*accounting_gui.walletModel, expected_balance, accounting_overview.findChild<QLabel*>("labelBalance"));
                QCOMPARE(accounting_gui.walletModel->getCachedBalance().unconfirmed_balance, expected_balances.unconfirmed_balance);
                QCOMPARE(accounting_gui.walletModel->getCachedBalance().immature_balance, expected_balances.immature_balance);
                CompareBalance(*accounting_gui.walletModel, expected_balances.unconfirmed_balance, accounting_overview.findChild<QLabel*>("labelUnconfirmed"));
                CompareBalance(*accounting_gui.walletModel, expected_balances.immature_balance, accounting_overview.findChild<QLabel*>("labelImmature"));
            };
            const auto verify_history = [&] {
                const auto* source_history = gui.walletModel->getTransactionTableModel();
                QCOMPARE(history->rowCount({}), source_history->rowCount({}));
                for (int row = 0; row < source_history->rowCount({}); ++row) {
                    const auto recovered = history->index(row, 0);
                    const auto expected = source_history->index(row, 0);
                    for (const auto role : {TransactionTableModel::TxHashRole, TransactionTableModel::AmountRole, TransactionTableModel::TypeRole}) {
                        QCOMPARE(history->data(recovered, role), source_history->data(expected, role));
                    }
                }
                const auto recovered_row = FindTx(*history, funding[0].hash);
                QVERIFY(recovered_row.isValid());
                const auto source_row = FindTx(*gui.walletModel->getTransactionTableModel(), funding[0].hash);
                QVERIFY(source_row.isValid());
                QCOMPARE(history->data(recovered_row, TransactionTableModel::AmountRole),
                    gui.walletModel->getTransactionTableModel()->data(source_row, TransactionTableModel::AmountRole));
                auto* recent = accounting_overview.findChild<QListView*>("listTransactions");
                QVERIFY(recent && recent->model());
                QVERIFY(FindTx(*recent->model(), funding[0].hash).isValid());
                for (int row = 0; row < recent->model()->rowCount(); ++row) {
                    QCOMPARE(recent->isRowHidden(row), row >= 5);
                }
            };
            QVERIFY(!accounting_gui.walletModel->wallet().getBalances().authentication_pending);
            QVERIFY(accounting_gui.walletModel->wallet().getBalances().catchup_pending);
            verify_balances();
            QVERIFY(!accounting_overview.findChild<QPushButton*>("labelWalletStatus")->isHidden());
            // The snapshot refresh above needs no scan; completing recovery is
            // a separate operation and works with the private seed erased.
            for (int attempt = 0; attempt < 5 && accounting_wallet->PQGroupCatchupPending(); ++attempt) {
                accounting_wallet->CatchUpPQGroups();
            }
            QVERIFY(!accounting_wallet->PQGroupCatchupPending());
            QTRY_VERIFY(!accounting_gui.walletModel->getCachedBalance().catchup_pending);
            verify_balances();
            verify_history();
            QVERIFY(accounting_overview.findChild<QPushButton*>("labelWalletStatus")->isHidden());
            // A migrated encrypted wallet exposes the same balances, history
            // and coin control immediately on a cold locked reload.
            auto restart = std::make_shared<CWallet>(test.m_node.chain.get(), "monitoring-restart",
                wallet::DuplicateMockDatabase(accounting_wallet->GetDatabase()));
            QVERIFY(restart->PopulateWalletFromDB(error, warnings) == wallet::DBErrors::LOAD_OK);
            restart->SetLastBlockProcessed(206, authentication_tip);
            QVERIFY(restart->IsLocked());
            QVERIFY(!WITH_LOCK(restart->cs_wallet, return restart->HasMercaturaPQPlaintextSeed()));
            MiniGUI restarted_gui(m_node, style.get());
            restarted_gui.initModelForWallet(m_node, restart, style.get());
            QCOMPARE(restarted_gui.walletModel->getCachedBalance().balance, expected_balance);
            auto* restarted_history = restarted_gui.walletModel->getTransactionTableModel();
            QCOMPARE(restarted_history->rowCount({}), history->rowCount({}));
            for (int row = 0; row < history->rowCount({}); ++row) {
                for (const auto role : {TransactionTableModel::TxHashRole, TransactionTableModel::AmountRole, TransactionTableModel::TypeRole})
                    QCOMPARE(restarted_history->data(restarted_history->index(row, 0), role), history->data(history->index(row, 0), role));
            }
            QVERIFY(FindTx(*restarted_history, funding[0].hash).isValid());
            WalletContext rpc_context;
            rpc_context.chain = test.m_node.chain.get();
            rpc_context.args = test.m_node.args;
            WITH_LOCK(rpc_context.wallets_mutex, rpc_context.wallets.push_back(restart));
            CRPCTable wallet_rpc;
            for (const auto& command : wallet::GetWalletRPCCommands()) wallet_rpc.appendCommand(command.name, &command);
            if (RPCIsInWarmup(nullptr)) SetRPCWarmupFinished();
            JSONRPCRequest rpc_request;
            rpc_request.context = &rpc_context;
            rpc_request.URI = "/wallet/monitoring-restart";
            rpc_request.strMethod = "getbalances";
            rpc_request.params = UniValue{UniValue::VARR};
            const auto rpc_balances = wallet_rpc.execute(rpc_request)["mine"];
            QCOMPARE(AmountFromValue(rpc_balances["trusted"]), restarted_gui.walletModel->getCachedBalance().balance);
            QCOMPARE(AmountFromValue(rpc_balances["untrusted_pending"]), restarted_gui.walletModel->getCachedBalance().unconfirmed_balance);
            QCOMPARE(AmountFromValue(rpc_balances["immature"]), restarted_gui.walletModel->getCachedBalance().immature_balance);
            rpc_request.strMethod = "gettransaction";
            rpc_request.params.push_back(funding[0].hash.GetHex());
            const auto rpc_transaction = wallet_rpc.execute(rpc_request);
            const auto restarted_row = FindTx(*restarted_history, funding[0].hash);
            QCOMPARE(AmountFromValue(rpc_transaction["amount"]), restarted_history->data(restarted_row, TransactionTableModel::AmountRole).toLongLong());
            QVERIFY(restarted_gui.walletModel->wallet().isSpendable(destination));
            wallet::CCoinControl locked_policy;
            const auto locked_spend = restarted_gui.walletModel->wallet().createTransaction(
                std::vector<wallet::CRecipient>{{*standard, COIN, false}}, locked_policy, true, std::nullopt);
            QVERIFY(!locked_spend);
            QVERIFY(restart->IsLocked());
            CoinControlDialog restarted_coins(*accounting_control, restarted_gui.walletModel.get(), style.get());
            bool restarted_group{false};
            for (QTreeWidgetItemIterator it(restarted_coins.findChild<QTreeWidget*>("treeWidget")); *it; ++it)
                restarted_group |= (*it)->text(6) == "MercaWeave (v3)";
            QVERIFY(restarted_group);
            QVERIFY(open_has_grouped_coin());
            QVERIFY(has_accounting_grouped_coin());
            QVERIFY(accounting_control->destChange == destination);
            QVERIFY(!accounting_gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlChangeLabel")->text().contains("authenticate"));
            QVERIFY(accounting_wallet->IsLocked());
            QVERIFY(accounting_wallet->Unlock(cold_passphrase));
            QVERIFY(accounting_wallet->Lock());
            qApp->processEvents();
            const int refresh_count = ownership_changed.count();
            QVERIFY(accounting_wallet->Unlock(cold_passphrase));
            QVERIFY(accounting_wallet->Lock());
            qApp->processEvents();
            QCOMPARE(ownership_changed.count(), refresh_count);
        };
        verify_authenticated_accounting();
        QVERIFY(!cold->Unlock(SecureString{"wrong"}));
        QVERIFY(!has_grouped_coin());
        // Proceed directly to Send: unlock must revalidate the pending custom
        // change without requiring another edit. Cancel the prepared send so
        // the cloned wallet does not spend the main fixture's inputs.
        const auto unlock_handler = connect(cold_gui.walletModel.get(), &WalletModel::requireUnlock,
            &cold_gui.sendCoinsDialog, [&] { QVERIFY(cold->Unlock(cold_passphrase)); });
        QCOMPARE(SendCoins(*cold, cold_gui.sendCoinsDialog, WitnessV2MercaturaPQ{}, COIN, false, QMessageBox::Cancel), Txid{});
        disconnect(unlock_handler);
        QVERIFY(cold_control->destChange == destination);
        QVERIFY(!cold_gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlChangeLabel")->text().contains("authenticate"));
        QVERIFY(!cold_gui.walletModel->wallet().isPQGroupPending(destination));
        QVERIFY(cold_gui.walletModel->wallet().isSpendable(destination));
        QVERIFY(has_grouped_coin());
        // Foreign custom change still requires explicit confirmation.
        const auto foreign_text = QString::fromStdString(EncodeDestination(WitnessV2MercaturaPQ{}));
        for (const auto answer : {QMessageBox::Cancel, QMessageBox::Yes}) {
            bool prompted{false};
            QTimer::singleShot(0, [&] {
                auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                QVERIFY(question);
                QCOMPARE(question->defaultButton(), question->button(QMessageBox::Cancel));
                prompted = true;
                question->button(answer)->click();
            });
            QVERIFY(QMetaObject::invokeMethod(&cold_gui.sendCoinsDialog, "coinControlChangeEdited", Q_ARG(QString, foreign_text)));
            QVERIFY(prompted);
            QCOMPARE(IsValidDestination(cold_control->destChange), answer == QMessageBox::Yes);
            if (answer == QMessageBox::Yes) QVERIFY(cold_control->destChange == DecodeDestination(foreign_text.toStdString()));
        }
        cold->Lock();
        QVERIFY(has_grouped_coin());
        // A new on-chain receipt observed before authentication is deliberately
        // excluded from ownership. The worker must discover it after relocking.
        auto legacy_receipt_db = wallet::DuplicateMockDatabase(cold->GetDatabase());
        QVERIFY(legacy_receipt_db->MakeBatch()->Erase(wallet::DBKeys::PQGROUP_MONITORING));
        auto pending_wallet = std::make_shared<CWallet>(test.m_node.chain.get(), "pending-receipt-qt",
            std::move(legacy_receipt_db));
        QVERIFY(pending_wallet->PopulateWalletFromDB(error, warnings) == wallet::DBErrors::LOAD_OK);
        pending_wallet->SetLastBlockProcessed(206,
            WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Tip()->GetBlockHash()));
        auto pending_handler = test.m_node.chain->handleNotifications(pending_wallet);
        MiniGUI pending_gui(m_node, style.get());
        pending_gui.initModelForWallet(m_node, pending_wallet, style.get());
        const auto receipt_block = test.CreateAndProcessBlock({}, GetScriptForDestination(destination));
        test.m_node.chain->waitForNotificationsIfTipChanged({});
        const auto receipt_id = receipt_block.vtx[0]->GetHash();
        QVERIFY(WITH_LOCK(pending_wallet->cs_wallet, return !pending_wallet->mapWallet.contains(receipt_id)));
        auto* pending_history = pending_gui.walletModel->getTransactionTableModel();
        QSignalSpy recovered_insertions(pending_history, &QAbstractItemModel::rowsInserted);
        QVERIFY(pending_wallet->Unlock(cold_passphrase));
        QVERIFY(pending_wallet->Lock());
        wallet::GetMockableDatabase(*pending_wallet).m_pass = false;
        pending_wallet->CatchUpPQGroups();
        wallet::GetMockableDatabase(*pending_wallet).m_pass = true;
        QVERIFY(pending_wallet->PQGroupCatchupPending());
        for (int attempt = 0; attempt < 5 && pending_wallet->PQGroupCatchupPending(); ++attempt) {
            pending_wallet->CatchUpPQGroups();
        }
        QVERIFY(!pending_wallet->PQGroupCatchupPending());
        auto durable = std::make_shared<CWallet>(test.m_node.chain.get(), "durable-receipt-qt",
            wallet::DuplicateMockDatabase(pending_wallet->GetDatabase()));
        QVERIFY(durable->PopulateWalletFromDB(error, warnings) == wallet::DBErrors::LOAD_OK);
        QVERIFY(WITH_LOCK(durable->cs_wallet, return durable->mapWallet.contains(receipt_id)));
        QTRY_VERIFY(FindTx(*pending_history, receipt_id).isValid());
        QCOMPARE(recovered_insertions.count(), 0);
        QVERIFY(pending_wallet->IsLocked());
        const int recovered_rows = pending_history->rowCount({});
        pending_wallet->CatchUpPQGroups();
        qApp->processEvents();
        QCOMPARE(pending_history->rowCount({}), recovered_rows);

        // A migrated cold wallet recognizes a new real grouped reward while
        // locked, through the normal chain notification and table paths.
        durable->SetLastBlockProcessed(
            WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Height()),
            WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Tip()->GetBlockHash()));
        auto durable_handler = test.m_node.chain->handleNotifications(durable);
        MiniGUI durable_gui(m_node, style.get());
        durable_gui.initModelForWallet(m_node, durable, style.get());
        QVERIFY(durable->IsLocked());
        QVERIFY(!durable_gui.transactionView.findChild<QLabel*>("mercaweaveAccountingStatus"));
        auto* live_history = durable_gui.walletModel->getTransactionTableModel();
        QSignalSpy live_insertions(live_history, &QAbstractItemModel::rowsInserted);
        QSignalSpy automatic_progress(durable_gui.walletModel.get(), &WalletModel::showProgress);
        const auto live_block = test.CreateAndProcessBlock({}, GetScriptForDestination(destination));
        test.m_node.chain->waitForNotificationsIfTipChanged({});
        const auto live_id = live_block.vtx[0]->GetHash();
        QVERIFY(WITH_LOCK(durable->cs_wallet, return durable->mapWallet.contains(live_id)));
        QTRY_VERIFY(FindTx(*live_history, live_id).isValid());
        QCOMPARE(live_insertions.count(), 1);
        durable_gui.walletModel->pollBalanceChanged();
        QCOMPARE(durable_gui.walletModel->getCachedBalance().immature_balance,
            durable_gui.walletModel->wallet().getBalances().immature_balance);
        for (int attempt = 0; attempt < 5 && durable->PQGroupCatchupPending(); ++attempt) durable->CatchUpPQGroups();
        QVERIFY(!durable->PQGroupCatchupPending());
        qApp->processEvents();
        QCOMPARE(automatic_progress.count(), 0);
        QVERIFY(durable->IsLocked());
        QVERIFY(!WITH_LOCK(durable->cs_wallet, return durable->HasMercaturaPQPlaintextSeed()));
    }
    for (const auto mode : {wallet::PQSpendingMode::STANDARD_V2, wallet::PQSpendingMode::MERCAWEAVE_V3}) {
        wallet::CCoinControl policy;
        policy.m_spending_mode = mode;
        const auto recipient = mode == wallet::PQSpendingMode::STANDARD_V2 ? destination : *standard;
        const std::vector<wallet::CRecipient> recipients{{recipient, available / 4, false}};
        const auto result = gui.walletModel->wallet().createTransaction(recipients, policy, true, std::nullopt);
        QVERIFY(result);
        std::vector<COutPoint> points;
        for (const auto& input : result->tx->vin) points.push_back(input.prevout);
        for (const auto& coin : gui.walletModel->wallet().getCoins(points)) {
            QVERIFY(wallet::MatchesPQSpendingMode(coin.txout.scriptPubKey, mode));
        }
        QVERIFY(result->change_pos);
        QVERIFY(result->tx->vout[*result->change_pos].scriptPubKey.IsWitnessProgram(version, program));
        QCOMPARE(version, 2);
        policy.Select(mode == wallet::PQSpendingMode::STANDARD_V2 ? funding[0] : funding[1]);
        const auto conflict = gui.walletModel->wallet().createTransaction(recipients, policy, true, std::nullopt);
        QVERIFY(!conflict);
        QVERIFY(util::ErrorString(conflict).original.find("conflicts with the spending mode") != std::string::npos);
        QVERIFY(policy.HasSelected());
    }
    auto* control = gui.sendCoinsDialog.getCoinControl();
    spending->setCurrentIndex(1);
    QCOMPARE(static_cast<int>(control->m_spending_mode), static_cast<int>(wallet::PQSpendingMode::STANDARD_V2));
    {
        CoinControlDialog coins(*control, gui.walletModel.get(), style.get());
        auto* filter = coins.findChild<QComboBox*>("inputTypeFilter");
        auto* tree = coins.findChild<QTreeWidget*>("treeWidget");
        QVERIFY(filter && tree);
        filter->setCurrentIndex(0);
        bool v2_found{false}, v3_found{false};
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->text(6) == "Standard PQ (v2)") v2_found = true;
            if ((*it)->text(6) == "MercaWeave (v3)") {
                v3_found = true;
                QVERIFY(!((*it)->flags() & Qt::ItemIsUserCheckable));
                (*it)->setCheckState(0, Qt::Checked);
                QVERIFY(!control->HasSelected());
            }
        }
        QVERIFY(v2_found && v3_found);
        filter->setCurrentIndex(2);
        QVERIFY(control->m_spending_mode == wallet::PQSpendingMode::STANDARD_V2);

        // Exercise actual populated rows: type text must fit at the leftmost
        // scroll position, including larger font metrics and long translations.
        filter->setCurrentIndex(0);
        coins.show();
        const auto normal_font = tree->font();
        for (const double scale : {1.0, 1.25}) {
            auto font = normal_font;
            font.setPointSizeF(normal_font.pointSizeF() * scale);
            tree->setFont(font);
            for (const int width : {900, 1000, 1200}) {
                coins.resize(width, 500);
                for (auto* mode : {coins.findChild<QRadioButton*>("radioListMode"), coins.findChild<QRadioButton*>("radioTreeMode")}) {
                    QVERIFY(mode);
                    mode->click();
                    tree->expandAll();
                    qApp->processEvents();
                    tree->horizontalScrollBar()->setValue(0);
                    int typed_rows{0};
                    for (QTreeWidgetItemIterator it(tree); *it; ++it) {
                        if ((*it)->text(6).isEmpty()) continue;
                        ++typed_rows;
                        QVERIFY(!(*it)->toolTip(6).isEmpty());
                        const auto translated = (*it)->text(6) + QStringLiteral(" / extended authorization label");
                        (*it)->setText(6, translated);
                    }
                    QVERIFY(typed_rows > 0);
                    qApp->processEvents();
                    const auto* header = tree->header();
                    QCOMPARE(header->visualIndex(6), header->visualIndex(1) + 1);
                    // The minimal backend uses wide fixed glyph metrics. A
                    // translated label can exceed 900px by itself; size this
                    // fixture for the three leading columns, independent of
                    // their actual positions, and retain the visibility checks.
                    const int leading_width = header->sectionSize(0) + header->sectionSize(1) + header->sectionSize(6);
                    coins.resize(std::max(width, leading_width + coins.width() - tree->viewport()->width()), 500);
                    qApp->processEvents();
                    QVERIFY(header->sectionViewportPosition(6) >= 0);
                    QVERIFY(header->sectionViewportPosition(6) + header->sectionSize(6) <= tree->viewport()->width());
                    for (QTreeWidgetItemIterator it(tree); *it; ++it) {
                        if ((*it)->text(6).isEmpty()) continue;
                        QVERIFY(tree->fontMetrics().horizontalAdvance((*it)->text(6)) < header->sectionSize(6));
                    }
                }
            }
        }
        tree->setFont(normal_font);
        filter->setCurrentIndex(1);
        filter->setCurrentIndex(0);
        // Selecting, sorting, switching views and filtering must preserve the
        // same outpoints, including selections outside the visible filter.
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->text(6) == "Standard PQ (v2)") {
                (*it)->setCheckState(0, Qt::Checked);
                break;
            }
        }
        QVERIFY(control->HasSelected());
        const auto selected = control->ListSelected();
        coins.findChild<QRadioButton*>("radioListMode")->click();
        QVERIFY(QMetaObject::invokeMethod(&coins, "headerSectionClicked", Q_ARG(int, 6)));
        coins.findChild<QRadioButton*>("radioTreeMode")->click();
        filter->setCurrentIndex(2);
        QVERIFY(control->ListSelected() == selected);
        control->UnSelectAll();
    }
    // Stale selections cannot keep contributing amounts or fees.
    control->Select(COutPoint{funding[0].hash, 100000});
    control->Select(funding[0]);
    QVERIFY(gui.walletModel->wallet().lockCoin(funding[0], false));
    CoinControlDialog::updateLabels(*control, gui.walletModel.get(), &gui.sendCoinsDialog);
    QVERIFY(!control->HasSelected());
    gui.walletModel->wallet().unlockCoin(funding[0]);
    const auto previous_mode = control->m_spending_mode;
    control->m_spending_mode = wallet::PQSpendingMode::AUTOMATIC;
    // Preview and funding must use the same full-byte estimator for every
    // native combination, including a second independently authorized group.
    for (const std::vector<COutPoint>& inputs : {
            std::vector<COutPoint>{funding[1]}, {funding[0]}, {funding[0], funding[2]},
            {funding[0], other_funding}, {funding[0], funding[1]},
            {funding[0], funding[1], funding[2], other_funding}}) {
        control->UnSelectAll();
        control->m_allow_other_inputs = false;
        control->m_feerate = CFeeRate{1};
        CAmount total{0};
        for (const auto& input : inputs) {
            control->Select(input);
            total += WITH_LOCK(wallet->cs_wallet, return wallet->GetWalletTx(input.hash)->tx->vout[input.n].nValue);
        }
        for (const auto& change_dest : {CTxDestination{WitnessV2MercaturaPQ{}}, *change}) {
            control->destChange = change_dest;
            CoinControlDialog::payAmounts = {COIN};
            CoinControlDialog::updateLabels(*control, gui.walletModel.get(), &gui.sendCoinsDialog);
            const auto funded = wallet::CreateTransaction(*wallet, {{WitnessV2MercaturaPQ{}, COIN, false}}, {}, *control);
            QVERIFY2(funded.has_value(), funded ? "" : util::ErrorString(funded).original.c_str());
            const auto bytes = GetTransactionFeeSize(*funded->tx);
            QCOMPARE(gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlQuantity")->text(), QString::number(inputs.size()));
            QCOMPARE(gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlAmount")->text(), BitcoinUnits::formatWithUnit(BitcoinUnit::BTC, total));
            QCOMPARE(gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlBytes")->text().mid(1).toULongLong(), static_cast<qulonglong>(bytes));
            QCOMPARE(gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlFee")->text().mid(1), BitcoinUnits::formatWithUnit(BitcoinUnit::BTC, funded->fee));
            QCOMPARE(funded->fee, control->m_feerate->GetFee(bytes));
            for (const bool subtract_fee : {false, true}) {
                const CAmount payment = total - (subtract_fee ? 1 : funded->fee + 1);
                CoinControlDialog::payAmounts = {payment};
                CoinControlDialog::fSubtractFeeFromAmount = subtract_fee;
                CoinControlDialog::updateLabels(*control, gui.walletModel.get(), &gui.sendCoinsDialog);
                const auto suppressed = wallet::CreateTransaction(*wallet, {{WitnessV2MercaturaPQ{}, payment, subtract_fee}}, {}, *control);
                QVERIFY(suppressed.has_value());
                QVERIFY(!suppressed->change_pos);
                QCOMPARE(gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlBytes")->text().mid(1).toULongLong(), static_cast<qulonglong>(GetTransactionFeeSize(*suppressed->tx)));
                QCOMPARE(gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlFee")->text().mid(1), BitcoinUnits::formatWithUnit(BitcoinUnit::BTC, suppressed->fee));
            }
            CoinControlDialog::fSubtractFeeFromAmount = false;
        }
    }
    control->UnSelectAll();
    control->m_feerate.reset();
    control->m_spending_mode = previous_mode;
    CoinControlDialog::payAmounts.clear();
    control->destChange = CNoDestination{};
    control->Select(funding[0]);
    CoinControlDialog::updateLabels(*control, gui.walletModel.get(), &gui.sendCoinsDialog);
    QVERIFY(control->IsSelected(funding[0]));
    spending->setCurrentIndex(0);
    control->Select(funding[0]);
    control->Select(funding[1]);
    control->Select(funding[2]);
    control->m_allow_other_inputs = false;
    control->destChange = *change;
    CoinControlDialog::payAmounts = {available / 4};
    CoinControlDialog::updateLabels(*control, gui.walletModel.get(), &gui.sendCoinsDialog);
    const auto displayed_bytes = gui.sendCoinsDialog.findChild<QLabel*>("labelCoinControlBytes")->text();
    bool bytes_ok{false};
    const auto estimated_bytes = displayed_bytes.mid(1).toULongLong(&bytes_ok);
    QVERIFY(bytes_ok);
    QString send_error;
    const auto error_handler = connect(&gui.sendCoinsDialog, &SendCoinsDialog::message, &dialog,
        [&send_error](const QString&, const QString& message, unsigned int) { send_error = message; });
    const auto txid = SendCoins(*wallet, gui.sendCoinsDialog, WitnessV2MercaturaPQ{}, available / 4, false);
    disconnect(error_handler);
    QVERIFY2(txid != Txid{}, qPrintable(send_error));
    CTransactionRef sent;
    {
        LOCK(wallet->cs_wallet);
        const auto* recorded = wallet->GetWalletTx(txid);
        QVERIFY(recorded);
        sent = recorded->tx;
    }
    QCOMPARE(sent->vin.size(), size_t{3});
    control->Select(funding[0]);
    CoinControlDialog::updateLabels(*control, gui.walletModel.get(), &gui.sendCoinsDialog);
    QVERIFY(!control->IsSelected(funding[0]));
    QCOMPARE(estimated_bytes, static_cast<qulonglong>(GetTransactionFeeSize(*sent)));
    int anchors{0}, followers{0};
    bool native_input{false}, grouped_change{false};
    for (const auto& input : sent->vin) {
        if (input.prevout == funding[0] || input.prevout == funding[2]) {
            if (input.scriptWitness.stack.size() == 3) {
                QCOMPARE(input.scriptWitness.stack[0].size(), size_t{3309});
                ++anchors;
            } else {
                QCOMPARE(input.scriptWitness.stack.size(), size_t{2});
                QCOMPARE(input.scriptWitness.stack[0].size(), size_t{32});
                QCOMPARE(input.scriptWitness.stack[1].size(), size_t{4});
                ++followers;
            }
        } else {
            QVERIFY(input.prevout == funding[1]);
            QCOMPARE(input.scriptWitness.stack.size(), size_t{2});
            native_input = true;
        }
    }
    for (const auto& output : sent->vout) grouped_change |= output.scriptPubKey == GetScriptForDestination(*change);
    QCOMPARE(anchors, 1);
    QCOMPARE(followers, 1);
    QVERIFY(native_input && grouped_change);
    qApp->processEvents();
    QTRY_VERIFY(FindTx(*gui.walletModel->getTransactionTableModel(), txid).isValid());
    const auto confirmed = test.CreateAndProcessBlock({CMutableTransaction{*sent}}, GetScriptForDestination(*standard));
    QVERIFY(WITH_LOCK(cs_main, return test.m_node.chainman->ActiveChain().Tip()->GetBlockHash() == confirmed.GetHash()));

    spending->setCurrentIndex(2);
    QVERIFY(gui.walletModel->wallet().encryptWallet(SecureString{"mode-passphrase"}));
    QVERIFY(gui.walletModel->wallet().isLocked());
    QVERIFY(QMetaObject::invokeMethod(&gui.sendCoinsDialog, "updateSpendingModeAvailability"));
    QVERIFY(gui.sendCoinsDialog.findChild<QLabel*>("spendingModeStatus")->text().contains("locked"));
    {
        auto temporary = std::make_unique<WalletModel>(interfaces::MakeWallet(*m_node.walletLoader().context(), wallet),
                                                      *gui.clientModel, style.get());
        gui.sendCoinsDialog.setModel(temporary.get());
        connect(temporary.get(), &WalletModel::requireUnlock, &gui.sendCoinsDialog, [&] {
            QVERIFY(gui.walletModel->wallet().unlock(SecureString{"mode-passphrase"}));
        });
        const auto context = temporary->requestUnlock();
        QVERIFY(context.isValid());
        temporary.reset();
        QVERIFY(!context.isValid());
        QVERIFY(!gui.sendCoinsDialog.findChild<QPushButton*>("sendButton")->isEnabled());
        QVERIFY(!gui.sendCoinsDialog.findChild<QPushButton*>("pushButtonCoinControl")->isEnabled());
        // Recipient editing and Inputs must remain safe after the model dies.
        auto* entry = gui.sendCoinsDialog.findChild<SendCoinsEntry*>();
        QVERIFY(entry);
        entry->setAddress(QString::fromStdString(EncodeDestination(*standard)));
        QVERIFY(QMetaObject::invokeMethod(&gui.sendCoinsDialog, "coinControlButtonClicked"));
        QVERIFY(gui.sendCoinsDialog.findChildren<CoinControlDialog*>().empty());
    }
    QVERIFY(gui.walletModel->wallet().lock());
    {
        auto temporary = std::make_unique<WalletModel>(interfaces::MakeWallet(*m_node.walletLoader().context(), wallet),
                                                      *gui.clientModel, style.get());
        gui.sendCoinsDialog.setModel(temporary.get());
        connect(temporary.get(), &WalletModel::requireUnlock, &gui.sendCoinsDialog, [&] { temporary.reset(); });
        const auto context = temporary->requestUnlock();
        QVERIFY(!context.isValid());
        QVERIFY(!temporary);
    }
    gui.sendCoinsDialog.setModel(gui.walletModel.get());
    QVERIFY(gui.walletModel->wallet().unlock(SecureString{"mode-passphrase"}));
    QVERIFY(QMetaObject::invokeMethod(&gui.sendCoinsDialog, "updateSpendingModeAvailability"));
    QVERIFY(!gui.sendCoinsDialog.findChild<QLabel*>("spendingModeStatus")->text().contains("locked"));
    gui.sendCoinsDialog.setModel(nullptr);
    QCOMPARE(spending->currentIndex(), 2);
    QVERIFY(!gui.sendCoinsDialog.findChild<QPushButton*>("sendButton")->isEnabled());
    {
        const auto unsupported = SetupDescriptorsWallet(m_node, test, true);
        MiniGUI other(m_node, style.get());
        other.initModelForWallet(m_node, unsupported, style.get());
        gui.sendCoinsDialog.setModel(other.walletModel.get());
        QCOMPARE(spending->currentIndex(), 2);
        QVERIFY(!qobject_cast<QStandardItemModel*>(spending->model())->item(2)->isEnabled());
    }
    gui.sendCoinsDialog.setModel(gui.walletModel.get());
    QCOMPARE(spending->currentIndex(), 2);
    QVERIFY(qobject_cast<QStandardItemModel*>(spending->model())->item(2)->isEnabled());

    // Losing a wallet while the grouped option is selected must disable it
    // without silently issuing a different address type.
    dialog.setModel(nullptr);
    QCOMPARE(selector->currentIndex(), 1);
    QVERIFY(!button->isEnabled());
    QVERIFY(!items->item(1)->isEnabled());
}
