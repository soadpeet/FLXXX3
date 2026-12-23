// AI disclaimer: this file was written autonomously by an AI agent (Claude).

#include "util/flxlogbundle.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSysInfo>

#include "qml/qmlproductproxy.h"

namespace mixxx {

namespace {

// Mail and messengers take files of this size without trouble.
constexpr qint64 kMaxBytes = 8 * 1024 * 1024;
constexpr qint64 kMaxBytesPerLog = 2 * 1024 * 1024;

/// The file; a long one: its start and its end.
QByteArray readLog(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    if (file.size() <= kMaxBytesPerLog) {
        return file.readAll();
    }
    QByteArray text = file.read(kMaxBytesPerLog / 4);
    text += "\n[... shortened ...]\n";
    file.seek(file.size() - kMaxBytesPerLog * 3 / 4);
    return text + file.readAll();
}

/// Not everybody who gets the log needs to know the name of the Windows user.
void hideUserFolder(QByteArray* pText) {
    const QString home = QDir::homePath();
    if (home.size() < 4) {
        return;
    }
    QString native = QDir::toNativeSeparators(home);
    for (const QString& path : {home, native, QString(native).replace("\\", "\\\\")}) {
        pText->replace(path.toUtf8(), "~");
        pText->replace(path.toLocal8Bit(), "~");
    }
}

#ifdef Q_OS_WIN
QByteArray windowsCrashes() {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(QStringLiteral("wevtutil.exe"),
            {QStringLiteral("qe"),
                    QStringLiteral("Application"),
                    QStringLiteral("/q:*[System[(EventID=1000 or EventID=1002)] and "
                                   "EventData[Data='FLXXX3.exe' or Data='mixxx.exe']]"),
                    QStringLiteral("/c:10"),
                    QStringLiteral("/rd:true"),
                    QStringLiteral("/f:xml")});
    if (!process.waitForFinished(4000)) {
        process.kill();
        process.waitForFinished(500);
        return "could not be read\n";
    }
    const QList<QByteArray> events = process.readAll().replace("\r", "").split('\n');
    QByteArray text;
    for (const QByteArray& event : events) {
        // Only time and data: no computer name, no user id.
        const qsizetype time = event.indexOf("SystemTime='");
        const qsizetype data = event.indexOf("<EventData>");
        if (time >= 0 && data >= 0) {
            text += event.mid(time + 12, 19) + " UTC " + event.mid(data) + "\n";
        }
    }
    return text.isEmpty() ? QByteArray("none\n") : text;
}
#endif

} // namespace

QString writeLogBundle(const QString& logFilePath) {
    const QDir folder = QFileInfo(logFilePath).absoluteDir();
    const QString logName = QFileInfo(logFilePath).fileName();

    // Newest first until it is full.
    QList<QByteArray> logs;
    qint64 size = 0;
    for (int i = 0; i < 200 && size < kMaxBytes; ++i) {
        const QString path = folder.filePath(
                i == 0 ? logName : logName + QStringLiteral(".") + QString::number(i));
        const QFileInfo info(path);
        if (!info.exists()) {
            break;
        }
        QByteArray text = "\n===== LOG " + info.fileName().toUtf8() + " | " +
                info.lastModified().toString(Qt::ISODate).toUtf8() + " =====\n" + readLog(path);
        size += text.size();
        logs.prepend(text);
    }

    QByteArray text = "FLXXX3 log | version " + qml::QmlProductProxy::version().toUtf8() + " | " +
            QSysInfo::prettyProductName().toUtf8() + " | " +
            QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8() + "\n";
    text += "\n===== CRASHES =====\n";
#ifdef Q_OS_WIN
    text += windowsCrashes();
#else
    const QByteArray crash = readLog(folder.filePath(QStringLiteral("crash.txt")));
    text += crash.isEmpty() ? QByteArray("none\n") : crash;
#endif
    for (const QByteArray& log : std::as_const(logs)) {
        text += log;
    }
    hideUserFolder(&text);

    // Only the newest one is kept.
    const QStringList old = folder.entryList({QStringLiteral("FLXXX3-log-*.txt")}, QDir::Files);
    for (const QString& name : old) {
        QFile::remove(folder.filePath(name));
    }
    const QString path = folder.filePath(QStringLiteral("FLXXX3-log-") +
            QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd-HHmm")) +
            QStringLiteral(".txt"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size()) {
        return QString();
    }
    return path;
}

} // namespace mixxx
