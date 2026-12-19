#pragma once

#include "filepicker.h"

#include <QString>
#include <QVariantMap>

// Opens the desktop's native folder chooser via xdg-desktop-portal over D-Bus
// so the app never falls back to Qt's non-native QFileDialog.
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);

    void openFolder(const QString &title, const QString &currentFolder) override;

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    void disconnectRequest();

    QString m_activeRequestPath;
};
