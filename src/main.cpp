#include <QApplication>
#include <QDir>
#include <QFile>
#include <QDebug>
#include "mainwindow.h"

// Global message handler: forwards Qt log messages to the GUI log view.
// Called from any thread, so we use appendLogFromAnyThread (invokeMethod/queued).
static void guiMessageHandler(QtMsgType type, const QMessageLogContext& /*ctx*/, const QString& msg)
{
    QString prefix;
    switch (type) {
        case QtDebugMsg:    prefix = "[debug] ";    break;
        case QtInfoMsg:     prefix = "";             break;
        case QtWarningMsg:  prefix = "[warn]  ";    break;
        case QtCriticalMsg: prefix = "[error] ";    break;
        case QtFatalMsg:    prefix = "[fatal] ";    break;
    }
    if (g_mainWindow)
        g_mainWindow->appendLogFromAnyThread(prefix + msg);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName("polyai-proxy");
    app.setApplicationVersion("1.0");
    app.setQuitOnLastWindowClosed(false); // keep alive in tray

    qInstallMessageHandler(guiMessageHandler);

    MainWindow w;
    w.show();

    return app.exec();
}
