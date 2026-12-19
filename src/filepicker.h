#pragma once

#include <QObject>
#include <QString>

class FilePicker : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;
    ~FilePicker() override = default;

    virtual void openFolder(const QString &title, const QString &currentFolder) = 0;

signals:
    void folderPicked(const QString &path);
    void failed(const QString &error);
};
