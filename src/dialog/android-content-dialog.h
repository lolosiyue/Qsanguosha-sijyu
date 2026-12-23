#ifndef QSAN_ANDROID_CONTENT_DIALOG_H
#define QSAN_ANDROID_CONTENT_DIALOG_H

#include <QCoreApplication>
#include <QDialog>
#include <QList>
#include <atomic>
#include <functional>

class AndroidContentStore;
class QNetworkAccessManager;
class QLabel;
class QListWidget;
class QPushButton;
class QProgressBar;
class QScrollArea;
class QThread;

// The store has one owner. While a worker mutates it the GUI only touches cancel.
class AndroidContentDialog : public QDialog
{
    Q_DECLARE_TR_FUNCTIONS(AndroidContentDialog)
public:
#ifdef QSAN_APPLE_MEDIA
    enum class Choice { Ready, Text, Quit };
    static Choice prepareMedia(QNetworkAccessManager *network = nullptr);
#else
    static void configure(AndroidContentStore *store);
    static bool prepareStartup(QString *error);
    static bool prepareForHome();
    static bool prepareForGame();
    static void openManager(QWidget *parent);
    explicit AndroidContentDialog(bool startup, QWidget *parent = nullptr);
    ~AndroidContentDialog() override;
    void reject() override;
private:
    void refresh();
    void revealStatus();
    void importFile(bool media, bool singleLua, bool modularPackage = false);
    void run(const std::function<bool(QString *)> &operation);
    void movePackage(int offset);
    void exportOrder();
    QString selectedPackage() const;
    bool m_startup;
    bool m_closeWhenFinished = false;
    std::atomic_bool m_cancel{false};
    QThread *m_worker = nullptr;
    QLabel *m_status;
    QScrollArea *m_bodyScroll;
    QListWidget *m_packages;
    QProgressBar *m_progress;
    QPushButton *m_continue;
    QPushButton *m_cancelButton;
    QPushButton *m_recoverButton;
    QList<QPushButton *> m_actions;
#endif
};
#endif
