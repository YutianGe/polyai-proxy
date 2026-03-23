#include "mainwindow.h"
#include "claudeproxyhandler.h"
#include "httplistener.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QVBoxLayout>
#include <QDateTime>
#include <QScrollBar>

using namespace stefanfrings;

MainWindow* g_mainWindow = nullptr;

// ---------------------------------------------------------------------------
MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    g_mainWindow = this;

    // Locate config.ini next to the executable
    m_configFile = QDir(QApplication::applicationDirPath()).filePath("config.ini");
    if (!QFile::exists(m_configFile))
        m_configFile = "config.ini";

    setupUi();
    setupTray();
    loadConfig();
    startProxy();
}

MainWindow::~MainWindow()
{
    stopProxy();
    g_mainWindow = nullptr;
}

// ---------------------------------------------------------------------------
void MainWindow::setupUi()
{
    setWindowTitle("PolyAI Proxy");
    setMinimumWidth(480);

    QWidget* central = new QWidget(this);
    setCentralWidget(central);
    QVBoxLayout* root = new QVBoxLayout(central);
    root->setSpacing(8);
    root->setContentsMargins(10, 10, 10, 10);
    // --- Status bar ---
    QHBoxLayout* statusRow = new QHBoxLayout();
    QLabel* statusPrefix = new QLabel("状态:");
    m_statusLabel = new QLabel("● 已停止");
    m_statusLabel->setStyleSheet("color: red; font-weight: bold;");
    m_toggleBtn = new QPushButton("启动代理");
    statusRow->addWidget(statusPrefix);
    statusRow->addWidget(m_statusLabel);
    statusRow->addStretch();
    statusRow->addWidget(m_toggleBtn);
    root->addLayout(statusRow);
    connect(m_toggleBtn, &QPushButton::clicked, this, &MainWindow::onToggleProxy);

    // --- Config group ---
    QGroupBox* cfgGroup = new QGroupBox("配置");
    QVBoxLayout* cfgLayout = new QVBoxLayout(cfgGroup);

    auto makeRow = [&](const QString& label, QLineEdit*& edit, const QString& placeholder) {
        QHBoxLayout* row = new QHBoxLayout();
        QLabel* lbl = new QLabel(label);
        lbl->setFixedWidth(80);
        edit = new QLineEdit();
        edit->setPlaceholderText(placeholder);
        row->addWidget(lbl);
        row->addWidget(edit);
        cfgLayout->addLayout(row);
    };

    makeRow("监听端口:",  m_portEdit,    "8080");
    makeRow("后端地址:",  m_backendEdit, "http://localhost:11434");
    makeRow("默认模型:",  m_modelEdit,   "qwen2.5-72b-instruct");

    QPushButton* applyBtn = new QPushButton("应用并重启代理");
    cfgLayout->addWidget(applyBtn, 0, Qt::AlignRight);
    connect(applyBtn, &QPushButton::clicked, this, &MainWindow::onApplyRestart);
    root->addWidget(cfgGroup);

    // --- Log group ---
    QGroupBox* logGroup = new QGroupBox("请求日志");
    QVBoxLayout* logLayout = new QVBoxLayout(logGroup);
    m_logView = new QPlainTextEdit();
    m_logView->setReadOnly(true);
    m_logView->setMaximumBlockCount(2000);
    m_logView->setFont(QFont("Consolas", 9));
    QPushButton* clearBtn = new QPushButton("清空日志");
    clearBtn->setFixedWidth(80);
    connect(clearBtn, &QPushButton::clicked, m_logView, &QPlainTextEdit::clear);
    QHBoxLayout* logBtnRow = new QHBoxLayout();
    logBtnRow->addStretch();
    logBtnRow->addWidget(clearBtn);
    logLayout->addWidget(m_logView);
    logLayout->addLayout(logBtnRow);
    root->addWidget(logGroup, 1);
}

// ---------------------------------------------------------------------------
void MainWindow::setupTray()
{
    m_tray = new QSystemTrayIcon(QApplication::style()->standardIcon(
        QStyle::SP_ComputerIcon), this);
    m_tray->setToolTip("PolyAI Proxy");

    QMenu* menu = new QMenu(this);
    QAction* showAct = menu->addAction("显示主窗口");
    connect(showAct, &QAction::triggered, this, &MainWindow::onShowWindow);
    menu->addSeparator();
    m_trayToggleAction = menu->addAction("停止代理");
    connect(m_trayToggleAction, &QAction::triggered, this, &MainWindow::onToggleProxy);
    menu->addSeparator();
    QAction* quitAct = menu->addAction("退出");
    connect(quitAct, &QAction::triggered, this, &MainWindow::onQuit);

    m_tray->setContextMenu(menu);
    connect(m_tray, &QSystemTrayIcon::activated, this, &MainWindow::onTrayActivated);
    m_tray->show();
}

// ---------------------------------------------------------------------------
void MainWindow::loadConfig()
{
    QSettings s(m_configFile, QSettings::IniFormat);
    m_portEdit->setText(s.value("listener/port", "8080").toString());
    m_backendEdit->setText(s.value("openai/api_base", "http://localhost:11434").toString());
    m_modelEdit->setText(s.value("openai/default_model", "qwen2.5-72b-instruct").toString());
}

void MainWindow::saveConfig()
{
    QSettings s(m_configFile, QSettings::IniFormat);
    s.setValue("listener/port",          m_portEdit->text().trimmed());
    s.setValue("openai/api_base",        m_backendEdit->text().trimmed());
    s.setValue("openai/default_model",   m_modelEdit->text().trimmed());
    s.sync();
}

// ---------------------------------------------------------------------------
void MainWindow::startProxy()
{
    if (m_listener) return;

    QSettings* listenerSettings = new QSettings(m_configFile, QSettings::IniFormat, this);
    listenerSettings->beginGroup("listener");
    QSettings* proxySettings = new QSettings(m_configFile, QSettings::IniFormat, this);

    m_handler  = new ClaudeProxyHandler(proxySettings, this);
    m_listener = new HttpListener(listenerSettings, m_handler, this);

    if (!m_listener->isListening()) {
        appendLog("[错误] 无法启动监听，请检查端口是否被占用");
        delete m_listener; m_listener = nullptr;
        delete m_handler;  m_handler  = nullptr;
        delete listenerSettings;
        delete proxySettings;
    }
    updateStatus();
}

void MainWindow::stopProxy()
{
    if (m_listener) { delete m_listener; m_listener = nullptr; }
    if (m_handler)  { delete m_handler;  m_handler  = nullptr; }
    // Clean up orphaned child QSettings
    for (QObject* child : children()) {
        if (QSettings* s = qobject_cast<QSettings*>(child)) s->deleteLater();
    }
    updateStatus();
}

void MainWindow::updateStatus()
{
    bool running = (m_listener != nullptr);
    if (running) {
        QString port = m_portEdit->text().trimmed();
        m_statusLabel->setText(QString("● 运行中  端口: %1").arg(port));
        m_statusLabel->setStyleSheet("color: green; font-weight: bold;");
        m_toggleBtn->setText("停止代理");
        if (m_trayToggleAction) m_trayToggleAction->setText("停止代理");
        m_tray->setToolTip(QString("PolyAI Proxy — 运行中 :%1").arg(port));
    } else {
        m_statusLabel->setText("● 已停止");
        m_statusLabel->setStyleSheet("color: red; font-weight: bold;");
        m_toggleBtn->setText("启动代理");
        if (m_trayToggleAction) m_trayToggleAction->setText("启动代理");
        m_tray->setToolTip("PolyAI Proxy — 已停止");
    }
}

// ---------------------------------------------------------------------------
void MainWindow::appendLogFromAnyThread(const QString& msg)
{
    // Safe to call from any thread; uses queued connection via invokeMethod
    QMetaObject::invokeMethod(this, "appendLog", Qt::QueuedConnection,
                              Q_ARG(QString, msg));
}

void MainWindow::appendLog(const QString& msg)
{
    QString line = QDateTime::currentDateTime().toString("hh:mm:ss") + "  " + msg;
    m_logView->appendPlainText(line);
    m_logView->verticalScrollBar()->setValue(m_logView->verticalScrollBar()->maximum());
}

// ---------------------------------------------------------------------------
void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_tray->isVisible()) {
        hide();
        event->ignore();
        if (!m_trayShownHint) {
            m_tray->showMessage("PolyAI Proxy",
                "程序已最小化到系统托盘，双击图标可重新显示。",
                QSystemTrayIcon::Information, 2000);
            m_trayShownHint = true;
        }
    }
}

// ---------------------------------------------------------------------------
void MainWindow::onApplyRestart()
{
    saveConfig();
    stopProxy();
    startProxy();
    appendLog("[配置] 已应用新配置并重启代理");
}

void MainWindow::onToggleProxy()
{
    if (m_listener) {
        stopProxy();
        appendLog("[代理] 已停止");
    } else {
        startProxy();
        if (m_listener)
            appendLog("[代理] 已启动");
    }
}

void MainWindow::onTrayActivated(QSystemTrayIcon::ActivationReason reason)
{
    if (reason == QSystemTrayIcon::DoubleClick)
        onShowWindow();
}

void MainWindow::onShowWindow()
{
    showNormal();
    raise();
    activateWindow();
}

void MainWindow::onQuit()
{
    stopProxy();
    QApplication::quit();
}



