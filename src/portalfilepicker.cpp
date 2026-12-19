#include "portalfilepicker.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFile>
#include <QUrl>
#include <QUuid>

PortalFilePicker::PortalFilePicker(QObject *parent)
    : FilePicker(parent) {}

void PortalFilePicker::disconnectRequest() {
    if (m_activeRequestPath.isEmpty())
        return;
    QDBusConnection::sessionBus().disconnect(
        "org.freedesktop.portal.Desktop",
        m_activeRequestPath,
        "org.freedesktop.portal.Request",
        "Response",
        this,
        SLOT(onPortalResponse(uint,QVariantMap)));
    m_activeRequestPath.clear();
}

void PortalFilePicker::openFolder(const QString &title, const QString &currentFolder) {
    disconnectRequest();

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        emit failed(tr("Could not open folder picker."));
        return;
    }

    const QString token = "omadotfiles_" + QUuid::createUuid().toString(QUuid::Id128);
    QVariantMap options;
    options.insert("handle_token", token);
    options.insert("directory", true);
    options.insert("modal", true);

    if (!currentFolder.isEmpty() && QDir(currentFolder).exists()) {
        QByteArray folderBytes = QFile::encodeName(QDir(currentFolder).absolutePath());
        folderBytes.append('\0');
        options.insert("current_folder", folderBytes);
    }

    QDBusMessage call = QDBusMessage::createMethodCall(
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.FileChooser",
        "OpenFile");
    call << QString() << title << options;

    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher]() {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (reply.isError()) {
            emit failed(tr("Could not open folder picker."));
            return;
        }
        m_activeRequestPath = reply.value().path();
        QDBusConnection::sessionBus().connect(
            "org.freedesktop.portal.Desktop",
            m_activeRequestPath,
            "org.freedesktop.portal.Request",
            "Response",
            this,
            SLOT(onPortalResponse(uint,QVariantMap)));
    });
}

void PortalFilePicker::onPortalResponse(uint response, const QVariantMap &results) {
    disconnectRequest();
    if (response != 0)
        return;

    const QStringList uris = results.value("uris").toStringList();
    if (uris.isEmpty())
        return;

    const QString localPath = QUrl(uris.first()).toLocalFile();
    if (!localPath.isEmpty())
        emit folderPicked(localPath);
}
