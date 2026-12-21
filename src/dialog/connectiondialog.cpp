#include "connectiondialog.h"
#include "ui_connectiondialog.h"
#include "settings.h"
#if !defined(QSAN_XP_LEGACY)
#include "client-live-session.h"
#include "firebase-login-dialog.h"
#endif
#include "engine.h"
#include "detector.h"
#include "skin-bank.h"
#include "mainwindowserverlist.h"
#include <QFormLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>

static const int ShrinkWidth = 285;
static const int ExpandWidth = 826;

void ConnectionDialog::hideAvatarList()
{
    // isVisible() is false until the dialog is on screen, so it cannot guard
    // this hide. Skip it and the list stays in the first layout pass.
    ui->avatarList->hide();
    ui->avatarList->clear();
}

void ConnectionDialog::showAvatarList()
{
    if (ui->avatarList->isVisible()) return;
    ui->avatarList->clear();
    static QList<const General *> all_generals = Sanguosha->findChildren<const General *>();
    foreach (const General *general, all_generals) {
        QPixmap pixmap = G_ROOM_SKIN.getGeneralPixmap(general->objectName(), QSanRoomSkin::S_GENERAL_ICON_SIZE_LARGE);
		if(pixmap.width()<2 || pixmap.height()<2) continue;
		QIcon icon(pixmap);
        QString text = Sanguosha->translate(general->objectName());
        QListWidgetItem *item = new QListWidgetItem(icon, text, ui->avatarList);
        item->setData(Qt::UserRole, general->objectName());
    }
    ui->avatarList->show();
}

ConnectionDialog::ConnectionDialog(QWidget *parent)
    : QDialog(parent), ui(new Ui::ConnectionDialog)
{
    ui->setupUi(this);
    mwServerList=nullptr;
#if !defined(QSAN_XP_LEGACY)
    auto *fields = new QFormLayout;
    fields->setRowWrapPolicy(QFormLayout::WrapLongRows);
    fields->addRow(ui->nameLabel, ui->nameLineEdit);
    fields->addRow(ui->hostLabel, ui->hostComboBox);
    firebaseToken = new QLineEdit(this);
    firebaseToken->setEchoMode(QLineEdit::Password);
    firebaseToken->setMaxLength(16384);
    firebaseToken->setPlaceholderText(tr("Optional, local tunnel only"));
    if (FirebaseLoginDialog::enabled()) {
        login = new FirebaseLoginDialog(this);
        auto *button = new QPushButton(QStringLiteral("登录"), this);
        fields->addRow(QStringLiteral("Firebase"), button);
        auto logout = [this, button] {
            login->logout();
            button->setText(QStringLiteral("登录"));
            firebaseToken->setEnabled(true);
            ClientLiveSession::prepareFirebaseLogin({}, 0, {});
        };
        connect(ui->hostComboBox, &QComboBox::currentTextChanged, this, logout);
        connect(button, &QPushButton::clicked, this, [this, button, logout] {
            if (login->signedIn())
                return logout();
            if (login->exec() == QDialog::Accepted) {
                firebaseToken->clear();
                firebaseToken->setEnabled(false);
                button->setText(QStringLiteral("已登录 · 退出登录"));
            }
        });
    }
    fields->addRow(tr("Firebase ID token"), firebaseToken);
    connect(ui->hostComboBox, &QComboBox::currentTextChanged, firebaseToken, &QLineEdit::clear);
    connect(this, &QDialog::rejected, firebaseToken, &QLineEdit::clear);
    auto *body = new QVBoxLayout(ui->groupBox);
    body->addLayout(fields);
    body->addWidget(ui->avatarLabel);
    body->addWidget(ui->avatarPixmap, 0, Qt::AlignHCenter);
    for (QPushButton *button : {ui->changeAvatarButton, ui->detectLANButton,
                               ui->clearHistoryButton, ui->pushButtonFindServer})
        body->addWidget(button);
    delete ui->layoutWidget; // Its fields now belong to the form above.
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(ui->groupBox);
    layout->addWidget(ui->avatarList, 1);
    layout->addWidget(ui->reconnectionCheckBox);
    auto *actions = new QHBoxLayout;
    actions->addWidget(ui->connectButton);
    actions->addWidget(ui->cancelButton);
    layout->addLayout(actions);
#endif

    ui->nameLineEdit->setText(Config.UserName);
    ui->nameLineEdit->setMaxLength(64);

    ui->hostComboBox->addItems(Config.HistoryIPs);
    ui->hostComboBox->lineEdit()->setText(Config.HostAddress);

    ui->connectButton->setFocus();

    ui->avatarPixmap->setPixmap(G_ROOM_SKIN.getGeneralPixmap(Config.UserAvatar,
        QSanRoomSkin::S_GENERAL_ICON_SIZE_LARGE));

    hideAvatarList();

    ui->reconnectionCheckBox->setChecked(Config.value("EnableReconnection", false).toBool());

#if defined(QSAN_XP_LEGACY)
    setFixedHeight(height());
#endif
    setPreferredWidth(ShrinkWidth);
}

void ConnectionDialog::setPreferredWidth(int width)
{
#if defined(QSAN_XP_LEGACY)
    setFixedWidth(width);
#else
    // sizeHint() can be the .ui height while the stacked layout's minimum is taller.
    // Requesting the shorter size makes Windows reject the geometry and collapse the dialog.
    const QSize hint = sizeHint().expandedTo(minimumSizeHint());
    if (hint.height() < 1)
        return;
    resize(qMax(width, hint.width()), hint.height());
#endif
}

ConnectionDialog::~ConnectionDialog()
{
    delete ui;
}

void ConnectionDialog::on_connectButton_clicked()
{
    QString username = ui->nameLineEdit->text();

    if (username.isEmpty()) {
        QMessageBox::warning(this, tr("Warning"), tr("The user name can not be empty!"));
        return;
    }

#if !defined(QSAN_XP_LEGACY)
    const QString token = firebaseToken->text().trimmed();
    const QString address = ui->hostComboBox->currentText();
    const QString host = address.section(':', 0, 0);
    const quint16 port = address.contains(':') ? address.section(':', 1).toUShort()
        : Config.value("ServerPort", "9527").toString().toUShort();
    const bool authenticated = login && login->signedIn();
    if ((authenticated || !token.isEmpty()) && ((host != "127.0.0.1" && host != "localhost") || !port)) {
        QMessageBox::warning(this, tr("Firebase login"),
            QStringLiteral("请使用 127.0.0.1 或 localhost 连接本机服务器或加密隧道。"));
        return;
    }
    ClientLiveSession::prepareFirebaseLogin(host, port, token,
        authenticated ? login->provider() : ClientLiveSession::TokenProvider{});
    firebaseToken->clear();
#endif
    Config.UserName = username;
    Config.HostAddress = ui->hostComboBox->lineEdit()->text();

    Config.setValue("UserName", Config.UserName);
    Config.setValue("HostAddress", Config.HostAddress);
    Config.setValue("EnableReconnection", ui->reconnectionCheckBox->isChecked());

    accept();
}

void ConnectionDialog::on_changeAvatarButton_clicked()
{
    if (ui->avatarList->isVisible()) {
        QListWidgetItem *selected = ui->avatarList->currentItem();
        if (selected)
            on_avatarList_itemDoubleClicked(selected);
        else {
            hideAvatarList();
            setPreferredWidth(ShrinkWidth);
        }
    } else {
        showAvatarList();
        setPreferredWidth(ExpandWidth);
    }
}

void ConnectionDialog::on_avatarList_itemDoubleClicked(QListWidgetItem *item)
{
    QString general_name = item->data(Qt::UserRole).toString();
    QPixmap avatar(G_ROOM_SKIN.getGeneralPixmap(general_name, QSanRoomSkin::S_GENERAL_ICON_SIZE_LARGE));
    ui->avatarPixmap->setPixmap(avatar);
    Config.UserAvatar = general_name;
    Config.setValue("UserAvatar", general_name);
    hideAvatarList();

    setPreferredWidth(ShrinkWidth);
}

void ConnectionDialog::on_clearHistoryButton_clicked()
{
    ui->hostComboBox->clear();
    ui->hostComboBox->lineEdit()->clear();

    Config.HistoryIPs.clear();
    Config.remove("HistoryIPs");
}

void ConnectionDialog::on_detectLANButton_clicked()
{
    UdpDetectorDialog *detector_dialog = new UdpDetectorDialog(this);
    connect(detector_dialog, SIGNAL(address_chosen(QString)),
        ui->hostComboBox->lineEdit(), SLOT(setText(QString)));

    detector_dialog->exec();
}

void ConnectionDialog::setAddress(const QString &address)
{
    ui->hostComboBox->setCurrentText(address);
}

void ConnectionDialog::on_pushButtonFindServer_clicked()
{
    if(!mwServerList){
        mwServerList = new MainWindowServerList(this);
    }
    mwServerList->initWindow();
}

// -----------------------------------

UdpDetectorDialog::UdpDetectorDialog(QDialog *parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Detect available server's addresses at LAN"));
    detect_button = new QPushButton(tr("Refresh"));

    QHBoxLayout *hlayout = new QHBoxLayout;
    hlayout->addStretch();
    hlayout->addWidget(detect_button);

    list = new QListWidget;
    QVBoxLayout *layout = new QVBoxLayout;
    layout->addWidget(list);
    layout->addLayout(hlayout);

    setLayout(layout);

    detector = nullptr;
    connect(detect_button, SIGNAL(clicked()), this, SLOT(startDetection()));
    connect(list, SIGNAL(itemDoubleClicked(QListWidgetItem *)), this, SLOT(chooseAddress(QListWidgetItem *)));

    detect_button->click();
}

void UdpDetectorDialog::startDetection()
{
    list->clear();
    detect_button->setEnabled(false);

    detector = new UdpDetector;
    connect(detector, SIGNAL(detected(QString, QString)), this, SLOT(addServerAddress(QString, QString)));
    QTimer::singleShot(2000, this, SLOT(stopDetection()));

    detector->detect();
}

void UdpDetectorDialog::stopDetection()
{
    detect_button->setEnabled(true);
    detector->stop();
    delete detector;
    detector = nullptr;
}

void UdpDetectorDialog::addServerAddress(const QString &server_name, const QString &address)
{
    QString label = QString("%1 [%2]").arg(server_name).arg(address);
    QListWidgetItem *item = new QListWidgetItem(label);
    item->setData(Qt::UserRole, address);

    list->addItem(item);
}

void UdpDetectorDialog::chooseAddress(QListWidgetItem *item)
{
    accept();

    QString address = item->data(Qt::UserRole).toString();
    emit address_chosen(address);
}

