#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QSystemTrayIcon>
#include <QSettings>

QT_BEGIN_NAMESPACE
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QAction;
class QMenu;
QT_END_NAMESPACE

namespace stefanfrings {
    class HttpListener;
}
class ClaudeProxyHandler;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Called from the global message handler (any thread)
    void appendLogFromAnyThread(const QString& msg);

public slots:
    void appendLog(const QString& msg);

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onApplyRestart();
    void onTrayActivated(QSystemTrayIcon::ActivationReason reason);
    void onToggleProxy();
    void onShowWindow();
    void onQuit();

private:
    void setupUi();
    void setupTray();
    void loadConfig();
    void saveConfig();
    void startProxy();
    void stopProxy();
    void updateStatus();

    // Config fields
    QLineEdit*      m_portEdit;
    QLineEdit*      m_backendEdit;
    QLineEdit*      m_modelEdit;

    // Status
    QLabel*         m_statusLabel;
    QPushButton*    m_toggleBtn;

    // Log
    QPlainTextEdit* m_logView;

    // Tray
    QSystemTrayIcon* m_tray;
    QAction*        m_trayToggleAction;
    bool            m_trayShownHint = false;

    // Proxy objects
    ClaudeProxyHandler*         m_handler  = nullptr;
    stefanfrings::HttpListener* m_listener = nullptr;
    QString                     m_configFile;
};

// Global pointer used by the message handler installed in main.cpp
extern MainWindow* g_mainWindow;

#endif // MAINWINDOW_H
