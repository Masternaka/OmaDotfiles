#include "backend.h"
#include "filepicker.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace {

bool isSymlinkTo(const QString &linkPath, const QString &targetPath) {
    QFileInfo linkInfo(linkPath);
    if (!linkInfo.isSymLink())
        return false;
    const QString resolvedLink = QFileInfo(linkInfo.symLinkTarget()).canonicalFilePath();
    const QString resolvedTarget = QFileInfo(targetPath).canonicalFilePath();
    if (!resolvedLink.isEmpty() && !resolvedTarget.isEmpty())
        return resolvedLink == resolvedTarget;
    return linkInfo.symLinkTarget() == targetPath;
}

bool pathExistsOrIsSymlink(const QString &path) {
    QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

int statusSortOrder(const QString &status) {
    if (status == "modified")
        return 0;
    if (status == "conflict")
        return 1;
    if (status == "unlinked")
        return 2;
    if (status == "linked")
        return 3;
    if (status == "untracked")
        return 4;
    return 5;
}

} // namespace

Backend::Backend(const QString &homeDir,
                 const QString &configDir,
                 FilePicker *filePicker,
                 QObject *parent)
    : QObject(parent)
    , m_homeDir(homeDir.isEmpty() ? QDir::homePath() : QDir(homeDir).absolutePath())
    , m_configDir(configDir.isEmpty()
                      ? QDir(m_homeDir).filePath(".config/omadotfiles")
                      : QDir(configDir).absolutePath())
    , m_filePicker(filePicker) {
    m_repoPath = QDir(m_homeDir).filePath("dotfiles");
    loadConfig();

    if (m_filePicker) {
        connect(m_filePicker, &FilePicker::folderPicked, this, &Backend::repoFolderPicked);
        connect(m_filePicker, &FilePicker::failed, this, [this](const QString &err) {
            setStatus(err, true);
        });
    }

    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Backend::refresh);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this]() {
        rebuildWatcher();
        refresh();
    });

    refresh();
}

QList<Backend::Preset> Backend::omarchyPresets() {
    return {
        {"Hyprland", ".config/hypr", "Omarchy"},
        {"Omarchy Shell", ".config/omarchy/shell.json", "Omarchy"},
        {"Omarchy Plugins", ".config/omarchy/plugins", "Omarchy"},
        {"Omarchy Hooks", ".config/omarchy/hooks", "Omarchy"},
        {"Omarchy Themes", ".config/omarchy/themes", "Omarchy"},
        {"UWSM Env", ".config/uwsm/env.d", "Omarchy"},
        {"Foot", ".config/foot", "Terminal"},
        {"Ghostty", ".config/ghostty", "Terminal"},
        {"Alacritty", ".config/alacritty", "Terminal"},
        {"Kitty", ".config/kitty", "Terminal"},
        {"Bash", ".bashrc", "Shell"},
        {"Starship", ".config/starship.toml", "Shell"},
        {"Git", ".config/git/config", "Tools"},
        {"Tmux", ".config/tmux", "Tools"},
        {"Lazygit", ".config/lazygit", "Tools"},
        {"Btop", ".config/btop", "Tools"},
    };
}

void Backend::loadConfig() {
    QFile file(QDir(m_configDir).filePath("config.json"));
    if (!file.open(QIODevice::ReadOnly))
        return;

    const QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
    const QString savedRepo = obj.value("repoPath").toString().trimmed();
    if (!savedRepo.isEmpty())
        m_repoPath = QDir(savedRepo).absolutePath();

    m_customItems.clear();
    for (const QJsonValue &val : obj.value("customItems").toArray()) {
        const QString normalized = normalizeRelPath(val.toString());
        if (!normalized.isEmpty() && !m_customItems.contains(normalized))
            m_customItems.append(normalized);
    }
}

bool Backend::saveConfig() {
    if (!QDir().mkpath(m_configDir)) {
        setStatus(tr("Could not create configuration directory."), true);
        return false;
    }

    QJsonObject obj;
    obj.insert("repoPath", m_repoPath);
    QJsonArray custom;
    for (const QString &item : m_customItems)
        custom.append(item);
    obj.insert("customItems", custom);

    QSaveFile file(QDir(m_configDir).filePath("config.json"));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        setStatus(tr("Could not save configuration."), true);
        return false;
    }
    file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        setStatus(tr("Could not save configuration."), true);
        return false;
    }
    return true;
}

bool Backend::ensureRepoInitialized() {
    if (!QDir().mkpath(m_repoPath)) {
        setStatus(tr("Could not create repository folder: %1").arg(m_repoPath), true);
        return false;
    }
    if (!QDir(m_repoPath).exists(".git")) {
        int code = 1;
        runGitSync({"init"}, &code);
        if (code != 0) {
            setStatus(tr("Failed to initialize Git repository."), true);
            return false;
        }
    }
    return true;
}

void Backend::rebuildWatcher() {
    const QStringList dirs = m_watcher.directories();
    if (!dirs.isEmpty())
        m_watcher.removePaths(dirs);
    const QStringList files = m_watcher.files();
    if (!files.isEmpty())
        m_watcher.removePaths(files);

    if (QDir(m_repoPath).exists())
        m_watcher.addPath(m_repoPath);
    const QString gitHead = QDir(m_repoPath).filePath(".git/HEAD");
    if (QFileInfo::exists(gitHead))
        m_watcher.addPath(gitHead);
    const QString gitIndex = QDir(m_repoPath).filePath(".git/index");
    if (QFileInfo::exists(gitIndex))
        m_watcher.addPath(gitIndex);
}

QString Backend::normalizeRelPath(const QString &inputPath) const {
    QString path = inputPath.trimmed();
    if (path.isEmpty())
        return QString();

    if (path == "~")
        return QString();
    if (path.startsWith("~/"))
        path = path.mid(2);
    else if (path.startsWith(m_homeDir + "/"))
        path = path.mid(m_homeDir.size() + 1);
    else if (path.startsWith('/'))
        return QString();

    path = QDir::cleanPath(path);
    while (path.endsWith('/'))
        path.chop(1);

    if (path.isEmpty() || path == "." || path == ".." || path.startsWith("../") || path.contains("/../"))
        return QString();
    if (path == ".git" || path.startsWith(".git/"))
        return QString();

    return path;
}

QString Backend::homeFilePath(const QString &relPath) const {
    return QDir(m_homeDir).filePath(relPath);
}

QString Backend::repoFilePath(const QString &relPath) const {
    return QDir(m_repoPath).filePath(relPath);
}

QString Backend::itemStatus(const QString &relPath, const QSet<QString> &dirtyPaths) const {
    const QString homePath = homeFilePath(relPath);
    const QString repoPath = repoFilePath(relPath);
    const bool inRepo = pathExistsOrIsSymlink(repoPath);
    const bool inHome = pathExistsOrIsSymlink(homePath);

    if (inRepo) {
        if (isSymlinkTo(homePath, repoPath)) {
            for (const QString &dirty : dirtyPaths) {
                if (dirty == relPath || dirty.startsWith(relPath + "/"))
                    return "modified";
            }
            return "linked";
        }
        if (inHome)
            return "conflict";
        return "unlinked";
    }

    return inHome ? "untracked" : "missing";
}

QStringList Backend::runGitSync(const QStringList &args, int *exitCode) const {
    QProcess proc;
    proc.setWorkingDirectory(m_repoPath);
    proc.start("git", args);
    if (!proc.waitForFinished(5000)) {
        proc.kill();
        if (exitCode)
            *exitCode = -1;
        return {};
    }
    if (exitCode)
        *exitCode = proc.exitCode();
    const QString out = QString::fromUtf8(proc.readAllStandardOutput());
    return out.split('\n', Qt::SkipEmptyParts);
}

void Backend::runGitAsync(const QStringList &args,
                          const QString &successMessage,
                          const QString &failurePrefix,
                          bool refreshAfter) {
    if (m_busy)
        return;

    setBusy(true);
    m_jobLocker = std::make_unique<QEventLoopLocker>();

    auto *proc = new QProcess(this);
    proc->setWorkingDirectory(m_repoPath);
    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this, proc, successMessage, failurePrefix, refreshAfter](int code, QProcess::ExitStatus status) {
                const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
                proc->deleteLater();
                m_jobLocker.reset();
                setBusy(false);

                if (status == QProcess::NormalExit && code == 0) {
                    setStatus(successMessage, false);
                } else {
                    const QString detail = !err.isEmpty() ? err : out;
                    setStatus(detail.isEmpty() ? failurePrefix : failurePrefix + ": " + detail, true);
                }
                if (refreshAfter)
                    refresh();
            });
    connect(proc, &QProcess::errorOccurred, this, [this, proc, failurePrefix](QProcess::ProcessError) {
        if (!m_busy)
            return;
        const QString err = proc->errorString();
        proc->deleteLater();
        m_jobLocker.reset();
        setBusy(false);
        setStatus(failurePrefix + ": " + err, true);
    });

    proc->start("git", args);
}

void Backend::refresh() {
    const QString previousRelPath = selectedItem().value("relPath").toString();

    m_repoInitialized = QDir(m_repoPath).exists(".git");
    m_branchName.clear();
    m_remoteUrl.clear();
    m_dirtyCount = 0;

    QSet<QString> dirtyPaths;
    if (m_repoInitialized) {
        int code = 0;
        const QStringList branchOut = runGitSync({"rev-parse", "--abbrev-ref", "HEAD"}, &code);
        if (code == 0 && !branchOut.isEmpty())
            m_branchName = branchOut.first().trimmed();
        else
            m_branchName = "main";

        const QStringList remoteOut = runGitSync({"remote", "get-url", "origin"}, &code);
        if (code == 0 && !remoteOut.isEmpty())
            m_remoteUrl = remoteOut.first().trimmed();

        const QStringList statusLines = runGitSync({"status", "--porcelain", "-uall"}, &code);
        if (code == 0) {
            m_dirtyCount = statusLines.size();
            for (const QString &line : statusLines) {
                if (line.size() < 4)
                    continue;
                QString pathPart = line.mid(3).trimmed();
                const int arrow = pathPart.indexOf(" -> ");
                if (arrow >= 0)
                    pathPart = pathPart.mid(arrow + 4).trimmed();
                if (pathPart.startsWith('"') && pathPart.endsWith('"') && pathPart.size() >= 2)
                    pathPart = pathPart.mid(1, pathPart.size() - 2);
                dirtyPaths.insert(pathPart);
            }
        }
    }

    QVariantList list;
    QSet<QString> seen;

    for (const Preset &preset : omarchyPresets()) {
        seen.insert(preset.relPath);
        const QString status = itemStatus(preset.relPath, dirtyPaths);
        QVariantMap map;
        map.insert("name", preset.name);
        map.insert("relPath", preset.relPath);
        map.insert("category", preset.category);
        map.insert("status", status);
        map.insert("custom", false);
        map.insert("inRepo", pathExistsOrIsSymlink(repoFilePath(preset.relPath)));
        map.insert("homePath", homeFilePath(preset.relPath));
        map.insert("repoItemPath", repoFilePath(preset.relPath));
        list.append(map);
    }

    for (const QString &relPath : m_customItems) {
        if (seen.contains(relPath))
            continue;
        seen.insert(relPath);
        const QString status = itemStatus(relPath, dirtyPaths);
        QVariantMap map;
        map.insert("name", QFileInfo(relPath).fileName());
        map.insert("relPath", relPath);
        map.insert("category", "Custom");
        map.insert("status", status);
        map.insert("custom", true);
        map.insert("inRepo", pathExistsOrIsSymlink(repoFilePath(relPath)));
        map.insert("homePath", homeFilePath(relPath));
        map.insert("repoItemPath", repoFilePath(relPath));
        list.append(map);
    }

    // Auto-discover existing dotfiles already present in a cloned repository.
    if (QDir(m_repoPath).exists()) {
        auto addDiscovered = [&](const QString &relPath) {
            if (relPath.isEmpty() || seen.contains(relPath))
                return;
            seen.insert(relPath);
            const QString status = itemStatus(relPath, dirtyPaths);
            QVariantMap map;
            map.insert("name", QFileInfo(relPath).fileName());
            map.insert("relPath", relPath);
            map.insert("category", "Repo");
            map.insert("status", status);
            map.insert("custom", false);
            map.insert("inRepo", true);
            map.insert("homePath", homeFilePath(relPath));
            map.insert("repoItemPath", repoFilePath(relPath));
            list.append(map);
        };

        const QDir repoDir(m_repoPath);
        const QFileInfoList topEntries = repoDir.entryInfoList(
            QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
        for (const QFileInfo &entry : topEntries) {
            const QString name = entry.fileName();
            if (name == ".git" || name == ".gitignore" || name == "README.md" || name == "LICENSE")
                continue;
            if (name == ".config" && entry.isDir()) {
                const QDir cfgDir(entry.filePath());
                for (const QFileInfo &cfgEntry : cfgDir.entryInfoList(
                         QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot)) {
                    const QString cfgName = cfgEntry.fileName();
                    if (cfgName == "omarchy" && cfgEntry.isDir()) {
                        const QDir omarchyDir(cfgEntry.filePath());
                        for (const QFileInfo &omEntry : omarchyDir.entryInfoList(
                                 QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot)) {
                            addDiscovered(".config/omarchy/" + omEntry.fileName());
                        }
                    } else {
                        addDiscovered(".config/" + cfgName);
                    }
                }
            } else if (name.startsWith('.')) {
                addDiscovered(name);
            }
        }
    }

    std::stable_sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return statusSortOrder(a.toMap().value("status").toString())
             < statusSortOrder(b.toMap().value("status").toString());
    });

    int tracked = 0;
    for (const QVariant &v : list) {
        if (v.toMap().value("inRepo").toBool())
            ++tracked;
    }

    m_items = list;
    m_trackedCount = tracked;

    int nextIndex = m_items.isEmpty() ? -1 : 0;
    if (!previousRelPath.isEmpty()) {
        for (int i = 0; i < m_items.size(); ++i) {
            if (m_items[i].toMap().value("relPath").toString() == previousRelPath) {
                nextIndex = i;
                break;
            }
        }
    }

    rebuildWatcher();
    emit repoChanged();
    emit itemsChanged();

    m_selectedIndex = nextIndex;
    emit selectedIndexChanged();
    emit selectedItemChanged();
    updateDiffForSelected();
}

void Backend::setSelectedIndex(int index) {
    if (index < -1 || index >= m_items.size() || index == m_selectedIndex)
        return;
    m_selectedIndex = index;
    emit selectedIndexChanged();
    emit selectedItemChanged();
    updateDiffForSelected();
}

QVariantMap Backend::selectedItem() const {
    if (m_selectedIndex < 0 || m_selectedIndex >= m_items.size())
        return {};
    return m_items[m_selectedIndex].toMap();
}

void Backend::updateDiffForSelected() {
    const QVariantMap current = selectedItem();
    QString nextDiff;

    if (!current.isEmpty()) {
        const QString relPath = current.value("relPath").toString();
        const QString status = current.value("status").toString();

        if (m_repoInitialized && (status == "modified" || status == "linked")) {
            int code = 0;
            const QStringList unstaged = runGitSync({"diff", "--", relPath}, &code);
            const QStringList staged = runGitSync({"diff", "--cached", "--", relPath}, &code);
            const QStringList untracked = runGitSync({"ls-files", "--others", "--exclude-standard", "--", relPath}, &code);

            QStringList sections;
            if (!staged.isEmpty())
                sections << staged.join('\n');
            if (!unstaged.isEmpty())
                sections << unstaged.join('\n');
            if (!untracked.isEmpty()) {
                QStringList names;
                for (const QString &u : untracked)
                    names << "+ " + u;
                sections << names.join('\n');
            }
            nextDiff = sections.join("\n\n");
        }
    }

    if (nextDiff != m_diffText) {
        m_diffText = nextDiff;
        emit diffTextChanged();
    }
}

void Backend::trackItem(const QString &relPath) {
    const QString normalized = normalizeRelPath(relPath);
    if (normalized.isEmpty())
        return;
    if (!ensureRepoInitialized())
        return;

    const QString homePath = homeFilePath(normalized);
    const QString repoPath = repoFilePath(normalized);

    if (!pathExistsOrIsSymlink(homePath)) {
        setStatus(tr("File does not exist: %1").arg(homePath), true);
        return;
    }
    if (isSymlinkTo(homePath, repoPath)) {
        setStatus(tr("Already linked: %1").arg(normalized), false);
        return;
    }
    if (pathExistsOrIsSymlink(repoPath)) {
        setStatus(tr("Already present in repository: %1").arg(normalized), true);
        return;
    }

    QString err;
    if (!copyPathRecursive(homePath, repoPath, &err)) {
        setStatus(tr("Copy failed: %1").arg(err), true);
        return;
    }

    const QString tempBackup = homePath + ".omadotfiles-tmp-" + timestampSuffix();
    if (!QDir().rename(homePath, tempBackup)) {
        removePathRecursive(repoPath, nullptr);
        setStatus(tr("Could not replace original path: %1").arg(homePath), true);
        return;
    }

    if (!QFile::link(repoPath, homePath)) {
        QDir().rename(tempBackup, homePath);
        removePathRecursive(repoPath, nullptr);
        setStatus(tr("Could not create symlink: %1").arg(homePath), true);
        return;
    }

    removePathRecursive(tempBackup, nullptr);
    setStatus(tr("Tracked and linked %1").arg(normalized), false);
    refresh();
}

void Backend::untrackItem(const QString &relPath) {
    const QString normalized = normalizeRelPath(relPath);
    if (normalized.isEmpty())
        return;

    const QString homePath = homeFilePath(normalized);
    const QString repoPath = repoFilePath(normalized);

    if (!pathExistsOrIsSymlink(repoPath)) {
        setStatus(tr("Not in repository: %1").arg(normalized), true);
        return;
    }

    if (isSymlinkTo(homePath, repoPath)) {
        if (!QFile::remove(homePath)) {
            setStatus(tr("Could not remove symlink: %1").arg(homePath), true);
            return;
        }
        QString err;
        if (!copyPathRecursive(repoPath, homePath, &err)) {
            QFile::link(repoPath, homePath);
            setStatus(tr("Could not restore local copy: %1").arg(err), true);
            return;
        }
    }

    QString err;
    if (!removePathRecursive(repoPath, &err)) {
        setStatus(tr("Could not remove repository copy: %1").arg(err), true);
        return;
    }

    setStatus(tr("Untracked and restored %1").arg(normalized), false);
    refresh();
}

void Backend::deployItem(const QString &relPath) {
    const QString normalized = normalizeRelPath(relPath);
    if (normalized.isEmpty())
        return;

    const QString homePath = homeFilePath(normalized);
    const QString repoPath = repoFilePath(normalized);

    if (!pathExistsOrIsSymlink(repoPath)) {
        setStatus(tr("Not in repository: %1").arg(normalized), true);
        return;
    }
    if (isSymlinkTo(homePath, repoPath)) {
        setStatus(tr("Already linked: %1").arg(normalized), false);
        return;
    }

    QString backupPath;
    if (pathExistsOrIsSymlink(homePath)) {
        backupPath = homePath + ".bak." + timestampSuffix();
        if (!QDir().rename(homePath, backupPath)) {
            setStatus(tr("Could not back up existing path: %1").arg(homePath), true);
            return;
        }
    }

    const QString parentDir = QFileInfo(homePath).absolutePath();
    if (!QDir().mkpath(parentDir)) {
        if (!backupPath.isEmpty())
            QDir().rename(backupPath, homePath);
        setStatus(tr("Could not create parent folder: %1").arg(parentDir), true);
        return;
    }

    if (!QFile::link(repoPath, homePath)) {
        if (!backupPath.isEmpty())
            QDir().rename(backupPath, homePath);
        setStatus(tr("Could not create symlink: %1").arg(homePath), true);
        return;
    }

    if (!backupPath.isEmpty())
        setStatus(tr("Deployed %1 (backup saved to %2)").arg(normalized, QFileInfo(backupPath).fileName()), false);
    else
        setStatus(tr("Deployed %1").arg(normalized), false);
    refresh();
}

void Backend::deployAll() {
    int deployed = 0;
    int backedUp = 0;

    for (const QVariant &entry : m_items) {
        const QVariantMap map = entry.toMap();
        const QString status = map.value("status").toString();
        const QString relPath = map.value("relPath").toString();
        if (status != "unlinked" && status != "conflict")
            continue;

        const QString homePath = homeFilePath(relPath);
        const QString repoPath = repoFilePath(relPath);
        QString backupPath;
        if (pathExistsOrIsSymlink(homePath)) {
            backupPath = homePath + ".bak." + timestampSuffix();
            if (!QDir().rename(homePath, backupPath))
                continue;
            ++backedUp;
        }
        QDir().mkpath(QFileInfo(homePath).absolutePath());
        if (QFile::link(repoPath, homePath)) {
            ++deployed;
        } else if (!backupPath.isEmpty()) {
            QDir().rename(backupPath, homePath);
            --backedUp;
        }
    }

    if (deployed == 0) {
        setStatus(tr("All tracked dotfiles are already linked."), false);
    } else if (backedUp > 0) {
        setStatus(tr("Deployed %Ln dotfiles (%1 backed up)", "", deployed).arg(backedUp), false);
    } else {
        setStatus(tr("Deployed %Ln dotfiles", "", deployed), false);
    }
    refresh();
}

bool Backend::addCustomItem(const QString &inputPath) {
    const QString normalized = normalizeRelPath(inputPath);
    if (normalized.isEmpty()) {
        setStatus(tr("Enter a path inside your home folder (for example .config/nvim)."), true);
        return false;
    }
    for (const Preset &preset : omarchyPresets()) {
        if (preset.relPath == normalized) {
            setStatus(tr("Already in presets: %1").arg(normalized), false);
            return true;
        }
    }
    if (!m_customItems.contains(normalized)) {
        m_customItems.append(normalized);
        saveConfig();
    }
    refresh();
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items[i].toMap().value("relPath").toString() == normalized) {
            setSelectedIndex(i);
            break;
        }
    }
    setStatus(tr("Added %1").arg(normalized), false);
    return true;
}

void Backend::removeCustomItem(const QString &relPath) {
    if (m_customItems.removeAll(relPath) > 0) {
        saveConfig();
        setStatus(tr("Removed %1 from list").arg(relPath), false);
        refresh();
    }
}

void Backend::setRepoSettings(const QString &repoPath, const QString &remoteUrl) {
    const QString previousRepo = m_repoPath;
    QString trimmedRepo = repoPath.trimmed();
    if (trimmedRepo.startsWith("~/"))
        trimmedRepo = QDir(m_homeDir).filePath(trimmedRepo.mid(2));
    if (!trimmedRepo.isEmpty())
        m_repoPath = QDir(trimmedRepo).absolutePath();
    const bool repoSwitched = (m_repoPath != previousRepo);

    if (!ensureRepoInitialized())
        return;

    const QString trimmedRemote = remoteUrl.trimmed();
    int code = 0;
    const QStringList existing = runGitSync({"remote", "get-url", "origin"}, &code);
    if (!trimmedRemote.isEmpty()) {
        if (code == 0 && !existing.isEmpty())
            runGitSync({"remote", "set-url", "origin", trimmedRemote}, &code);
        else
            runGitSync({"remote", "add", "origin", trimmedRemote}, &code);
    } else if (!repoSwitched && code == 0 && !existing.isEmpty()) {
        // Keep an already-cloned repository's origin remote when switching to it.
        runGitSync({"remote", "remove", "origin"}, &code);
    }

    saveConfig();
    setStatus(tr("Repository settings updated."), false);
    refresh();
}

void Backend::commitChanges(const QString &message) {
    const QString trimmed = message.trimmed();
    if (trimmed.isEmpty()) {
        setStatus(tr("Enter a commit message."), true);
        return;
    }
    if (!ensureRepoInitialized())
        return;

    int code = 0;
    runGitSync({"add", "-A"}, &code);
    if (code != 0) {
        setStatus(tr("git add failed."), true);
        return;
    }

    runGitAsync({"commit", "-m", trimmed},
                tr("Changes committed."),
                tr("Commit failed"),
                true);
}

void Backend::pushRepo() {
    if (!m_repoInitialized) {
        setStatus(tr("Initialize a repository first."), true);
        return;
    }
    if (m_remoteUrl.isEmpty()) {
        setStatus(tr("Configure a Git remote URL first (press S)."), true);
        return;
    }
    runGitAsync({"push", "-u", "origin", "HEAD"},
                tr("Pushed to origin."),
                tr("Push failed"),
                true);
}

void Backend::pullRepo() {
    if (!m_repoInitialized) {
        setStatus(tr("Initialize a repository first."), true);
        return;
    }
    if (m_remoteUrl.isEmpty()) {
        setStatus(tr("Configure a Git remote URL first (press S)."), true);
        return;
    }
    runGitAsync({"pull", "--rebase"},
                tr("Pulled latest changes."),
                tr("Pull failed"),
                true);
}

void Backend::pickRepoFolder(const QString &currentPath) {
    if (!m_filePicker) {
        setStatus(tr("Could not open folder picker."), true);
        return;
    }
    QString startDir = currentPath.trimmed();
    if (startDir.startsWith("~/"))
        startDir = QDir(m_homeDir).filePath(startDir.mid(2));
    if (startDir.isEmpty() || !QDir(startDir).exists())
        startDir = QDir(m_repoPath).exists() ? m_repoPath : m_homeDir;
    m_filePicker->openFolder(tr("Choose dotfiles repository folder"), startDir);
}

void Backend::clearStatus() {
    if (!m_statusMessage.isEmpty() || m_statusError) {
        m_statusMessage.clear();
        m_statusError = false;
        emit statusChanged();
    }
}

void Backend::setStatus(const QString &message, bool isError) {
    m_statusMessage = message;
    m_statusError = isError;
    emit statusChanged();
}

void Backend::setBusy(bool busy) {
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

bool Backend::copyPathRecursive(const QString &src, const QString &dst, QString *errorOut) {
    QFileInfo srcInfo(src);
    if (srcInfo.isSymLink()) {
        QDir().mkpath(QFileInfo(dst).absolutePath());
        if (!QFile::link(srcInfo.symLinkTarget(), dst)) {
            if (errorOut)
                *errorOut = dst;
            return false;
        }
        return true;
    }

    if (srcInfo.isDir()) {
        if (!QDir().mkpath(dst)) {
            if (errorOut)
                *errorOut = dst;
            return false;
        }
        QDir srcDir(src);
        const QFileInfoList entries = srcDir.entryInfoList(
            QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        for (const QFileInfo &entry : entries) {
            if (entry.fileName() == ".git")
                continue;
            const QString childDst = QDir(dst).filePath(entry.fileName());
            if (!copyPathRecursive(entry.filePath(), childDst, errorOut))
                return false;
        }
        return true;
    }

    QDir().mkpath(QFileInfo(dst).absolutePath());
    if (!QFile::copy(src, dst)) {
        if (errorOut)
            *errorOut = dst;
        return false;
    }
    return true;
}

bool Backend::removePathRecursive(const QString &path, QString *errorOut) {
    QFileInfo info(path);
    if (info.isSymLink() || info.isFile()) {
        if (!QFile::remove(path)) {
            if (errorOut)
                *errorOut = path;
            return false;
        }
        return true;
    }
    if (info.isDir()) {
        QDir dir(path);
        if (!dir.removeRecursively()) {
            if (errorOut)
                *errorOut = path;
            return false;
        }
    }
    return true;
}

QString Backend::timestampSuffix() {
    return QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
}
