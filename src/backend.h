#pragma once

#include <QEventLoopLocker>
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

class FilePicker;
class QProcess;

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(int selectedIndex READ selectedIndex WRITE setSelectedIndex NOTIFY selectedIndexChanged)
    Q_PROPERTY(QVariantMap selectedItem READ selectedItem NOTIFY selectedItemChanged)
    Q_PROPERTY(QString diffText READ diffText NOTIFY diffTextChanged)
    Q_PROPERTY(QString repoPath READ repoPath NOTIFY repoChanged)
    Q_PROPERTY(QString remoteUrl READ remoteUrl NOTIFY repoChanged)
    Q_PROPERTY(QString branchName READ branchName NOTIFY repoChanged)
    Q_PROPERTY(bool repoInitialized READ repoInitialized NOTIFY repoChanged)
    Q_PROPERTY(int dirtyCount READ dirtyCount NOTIFY repoChanged)
    Q_PROPERTY(int trackedCount READ trackedCount NOTIFY itemsChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY itemsChanged)
    Q_PROPERTY(int selectedDeployableCount READ selectedDeployableCount NOTIFY itemsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)
    Q_PROPERTY(bool statusError READ statusError NOTIFY statusChanged)

public:
    explicit Backend(const QString &homeDir = QString(),
                     const QString &configDir = QString(),
                     FilePicker *filePicker = nullptr,
                     QObject *parent = nullptr);

    QVariantList items() const { return m_items; }
    int selectedIndex() const { return m_selectedIndex; }
    void setSelectedIndex(int index);
    QVariantMap selectedItem() const;
    QString diffText() const { return m_diffText; }
    QString repoPath() const { return m_repoPath; }
    QString remoteUrl() const { return m_remoteUrl; }
    QString branchName() const { return m_branchName; }
    bool repoInitialized() const { return m_repoInitialized; }
    int dirtyCount() const { return m_dirtyCount; }
    int trackedCount() const { return m_trackedCount; }
    int selectedCount() const { return m_selectedCount; }
    int selectedDeployableCount() const { return m_selectedDeployableCount; }
    bool busy() const { return m_busy; }
    QString statusMessage() const { return m_statusMessage; }
    bool statusError() const { return m_statusError; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void trackItem(const QString &relPath);
    Q_INVOKABLE void untrackItem(const QString &relPath);
    Q_INVOKABLE void deployItem(const QString &relPath);
    Q_INVOKABLE void replaceLocalWithRepo(const QString &relPath);
    Q_INVOKABLE void keepLocalItem(const QString &relPath);
    Q_INVOKABLE void deployAll();
    Q_INVOKABLE void deploySelected();
    Q_INVOKABLE void setItemSelected(const QString &relPath, bool selected);
    Q_INVOKABLE void toggleItemSelected(const QString &relPath);
    Q_INVOKABLE void selectAllItems();
    Q_INVOKABLE void deselectAllItems();
    Q_INVOKABLE bool addCustomItem(const QString &inputPath);
    Q_INVOKABLE void removeCustomItem(const QString &relPath);
    Q_INVOKABLE void setRepoSettings(const QString &repoPath, const QString &remoteUrl);
    Q_INVOKABLE void commitChanges(const QString &message);
    Q_INVOKABLE void pushRepo();
    Q_INVOKABLE void pullRepo();
    Q_INVOKABLE void pickRepoFolder(const QString &currentPath = QString());
    Q_INVOKABLE void clearStatus();

signals:
    void itemsChanged();
    void selectedIndexChanged();
    void selectedItemChanged();
    void diffTextChanged();
    void repoChanged();
    void busyChanged();
    void statusChanged();
    void repoFolderPicked(const QString &path);

private:
    struct Preset {
        QString name;
        QString relPath;
        QString category;
    };

    void loadConfig();
    bool saveConfig();
    bool ensureRepoInitialized();
    void rebuildWatcher();
    void updateDiffForSelected();
    void setStatus(const QString &message, bool isError = false);
    void setBusy(bool busy);

    QString normalizeRelPath(const QString &inputPath) const;
    QString homeFilePath(const QString &relPath) const;
    QString repoRelPath(const QString &relPath) const;
    QString repoFilePath(const QString &relPath) const;
    QHash<QString, QString> scanRepoEntries() const;
    QString itemStatus(const QString &relPath, const QSet<QString> &dirtyPaths) const;
    void deployEntries(bool onlySelected);
    QStringList runGitSync(const QStringList &args, int *exitCode = nullptr) const;
    void runGitAsync(const QStringList &args,
                     const QString &successMessage,
                     const QString &failurePrefix,
                     bool refreshAfter = true);

    static bool copyPathRecursive(const QString &src, const QString &dst, QString *errorOut);
    static bool removePathRecursive(const QString &path, QString *errorOut);
    static QString timestampSuffix();
    static QList<Preset> omarchyPresets();

    QString m_homeDir;
    QString m_configDir;
    QString m_repoPath;
    QString m_remoteUrl;
    QString m_branchName;
    bool m_repoInitialized = false;
    int m_dirtyCount = 0;
    int m_trackedCount = 0;
    int m_selectedCount = 0;
    int m_selectedDeployableCount = 0;
    bool m_busy = false;
    QString m_statusMessage;
    bool m_statusError = false;
    QStringList m_customItems;
    QSet<QString> m_selectedItems;
    bool m_hasSavedSelection = false;
    QHash<QString, QString> m_repoRelPaths;
    QVariantList m_items;
    int m_selectedIndex = -1;
    QString m_diffText;
    QFileSystemWatcher m_watcher;
    FilePicker *m_filePicker = nullptr;
    std::unique_ptr<QEventLoopLocker> m_jobLocker;
};
